// SPDX-License-Identifier: MIT
//
// epiflash.exe: the rear flash LED through \\.\EpiFlash.
// Exit codes: 0 success, 1 failure, 2 wrong usage, 3 probe: BLOCKED.
#include <windows.h>
#include <winioctl.h>
#include "../epiflash_ioctl.h"
#include "cli_logic.hxx"

using namespace epi::flash::cli;

namespace {

HANDLE g_device = INVALID_HANDLE_VALUE;

int Usage()
{
    fputs("epiflash probe                       read-only check of the hardware, SAFE_TO_DRIVE or BLOCKED\n"
          "epiflash status                      state of the light, faults and counters, read-only\n"
          "epiflash torch <0..300 mA | off>     light until 'torch off', for at most 10 minutes\n"
          "epiflash flash <100..1000 mA> [10..500 ms]   one flash, 100 ms if not given\n"
          "epiflash off                         the same as 'torch off'\n"
          "Never look into the LED.\n", stderr);
    return 2;
}

bool Send(DWORD code, void* in, DWORD inSize, void* out, DWORD outSize, DWORD* error)
{
    DWORD written = 0;
    const bool ok = DeviceIoControl(g_device, code, in, inSize, out, outSize, &written, nullptr) != 0;
    *error = ok ? 0 : GetLastError();
    return ok && written == outSize;
}

void PrintBits(ULONG value, const BitText* texts, size_t count)
{
    for (size_t i = 0; i < count; ++i)
        if ((value & texts[i].Bit) != 0) printf("  - %s\n", texts[i].Text);
}
void PrintBlocked(ULONG blocked) { PrintBits(blocked, kBlockTexts, ARRAYSIZE(kBlockTexts)); }
void PrintFault(const char* name, ULONG fault)
{
    printf("%s STATUS1 0x%02lX, STATUS2 0x%02lX, STATUS3 0x%02lX, INT_RT_STS bit 0: %lu\n", name, fault & 0xFF, fault >> 8 & 0xFF, fault >> 16 & 0xFF, fault >> 24);
    PrintBits(fault, kFaultTexts, ARRAYSIZE(kFaultTexts));
}

void PrintStatus(const EPIFLASH_STATUS& s)
{
    printf("light           %s", ModeText(s.Mode));
    if (s.Mode != EPIFLASH_MODE_OFF) printf(", %lu mA, %lu ms left", s.CurrentMa, s.RemainingMs);
    printf("%s\n", (s.Flags & EPIFLASH_FLAG_POWERED) != 0 ? "" : " (device not powered)");
    printf("PMIC arbiter    0x%08lX%s\n", s.ArbiterVersion, s.ArbiterVersion >> 28 == 5 ? " (v5)" : "");
    printf("flash LED block PPID 0x%03lX ", s.Ppid);
    if (s.Apid == EPIFLASH_NO_APID) printf("not found\n");
    else {
        printf("APID %lu, owner EE%lu (%lu mapped, %lu owned)\n", s.Apid, s.Owner, s.MapEntries, s.OwnedEntries);
        printf("                type 0x%02lX subtype 0x%02lX (", s.Id >> 8, s.Id & 0xFF);
        if (s.Id == s.ExpectedId) printf("as expected");
        else printf("EXPECTED 0x%02lX 0x%02lX", s.ExpectedId >> 8, s.ExpectedId & 0xFF);
        printf("), revision %lu.%lu\n", s.Revision >> 8, s.Revision & 0xFF);
    }
    if ((s.Flags & EPIFLASH_FLAG_LIVE) != 0) {
        printf("module          %s, channels on: 0x%X\n", (s.ModuleEnable & 0x80) != 0 ? "on" : "off", s.ChannelEnable & 0xFu);
        for (unsigned c = 0; c < EPIFLASH_CHANNELS; ++c) {
            const unsigned tenth = ChannelTenthMa(c, s.Target[c], s.Resolution), ms = TimerMs(s.Timer[c]);
            printf("channel %u       %s, set to %u.%u mA, safety timer ", c, (s.ChannelEnable >> c & 1) != 0 ? "ON " : "off", tenth / 10, tenth % 10);
            if (ms == 0) printf("off");
            else printf("%u ms", ms);
            printf(", strobe 0x%02X%s\n", s.Strobe[c], HasLed(c) ? "" : " (no LED, never used)");
        }
        PrintFault("faults now     ", s.Fault);
    } else {
        printf("registers       not read\n");
    }
    if (s.LastFault != 0) PrintFault("last fault     ", s.LastFault);
    printf("last error      %s\nlast bus error  %s", ErrorText(s.LastError), BusText(s.LastBusError));
    if (s.LastBusError != 0) printf(" at 0x%04lX", s.LastBusRegister);
    printf("\nswitched on     %lu times; off %lu by time, %lu on request, %lu by faults, %lu with the display, %lu by the watchdog\n", s.Lights, s.TimedStops,
           s.RequestedStops, s.FaultStops, s.PowerStops, s.WatchdogStops);
    printf("SPMI            %lu reads, %lu writes, %lu errors\n", s.BusReads, s.BusWrites, s.BusErrors);
}
void PrintVerdict(const EPIFLASH_STATUS& s)
{
    printf("Verdict: %s\n", Verdict(s.Blocked));
    PrintBlocked(s.Blocked);
}

int Fail(DWORD error)
{
    EPIFLASH_STATUS s = {};
    DWORD ignored = 0;
    fprintf(stderr, "epiflash: request failed, error %lu\n", error);
    if (!Send(IOCTL_EPIFLASH_STATUS, nullptr, 0, &s, sizeof(s), &ignored)) return 1;
    fprintf(stderr, "last error: %s\n", ErrorText(s.LastError));
    if (error == ERROR_BUSY) fprintf(stderr, "try again in %lu ms\n", s.RetryMs);
    if (error == ERROR_IO_DEVICE && s.LastFault != 0) PrintFault("last fault     ", s.LastFault);
    if (error == ERROR_ACCESS_DENIED) {
        if (s.Fault != 0) PrintFault("faults now     ", s.Fault);
        PrintVerdict(s);
    }
    return 1;
}

int Probe()
{
    static EPIFLASH_PROBE_RESULT r;
    DWORD error = 0;
    if (!Send(IOCTL_EPIFLASH_PROBE, nullptr, 0, &r, sizeof(r), &error)) return Fail(error);
    PrintStatus(r.Status);
    printf("\nkey registers (names in brackets: meaning not certain)\n");
    for (const RegisterName& name : kKeyRegisters)
        if ((r.Valid >> (name.Offset / 8) & 1) != 0) printf("  0xEE%02X  %-20s 0x%02X\n", name.Offset, name.Name, r.Registers[name.Offset]);
    printf("\nall registers\n");
    for (unsigned row = 0; row < 16; ++row) {
        char line[64];
        FormatRow(r.Registers, r.Valid, row, line);
        printf("  %s\n", line);
    }
    printf("\n");
    PrintVerdict(r.Status);
    return r.Status.Blocked == 0 ? 0 : 3;
}

} // namespace

int main(int argc, char** argv)
{
    const Request request = Parse(argc - 1, argv + 1);
    if (request.What == Verb::Usage) return Usage();
    g_device = CreateFileW(EPIFLASH_USER_PATH, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (g_device == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        fprintf(stderr, "epiflash: cannot open \\\\.\\EpiFlash, error %lu%s\n", error,
                error == ERROR_ACCESS_DENIED ? " (only for the user at the device)" : error == ERROR_FILE_NOT_FOUND ? " (driver not started)" : "");
        return 1;
    }
    DWORD error = 0;
    EPIFLASH_STATUS s = {};
    switch (request.What) {
    case Verb::Probe: return Probe();
    case Verb::Status:
        if (!Send(IOCTL_EPIFLASH_STATUS, nullptr, 0, &s, sizeof(s), &error)) return Fail(error);
        PrintStatus(s);
        PrintVerdict(s);
        return 0;
    case Verb::Off:
        if (!Send(IOCTL_EPIFLASH_OFF, nullptr, 0, nullptr, 0, &error)) return Fail(error);
        printf("off\n");
        return 0;
    case Verb::Torch: {
        EPIFLASH_TORCH in = {request.Ma};
        if (!Send(IOCTL_EPIFLASH_TORCH, &in, sizeof(in), nullptr, 0, &error)) return Fail(error);
        if (!Send(IOCTL_EPIFLASH_STATUS, nullptr, 0, &s, sizeof(s), &error)) return Fail(error);
        printf("%s, %lu mA, for at most %lu s\n", ModeText(s.Mode), s.CurrentMa, (s.RemainingMs + 999) / 1000);
        return s.Mode == EPIFLASH_MODE_TORCH ? 0 : 1;
    }
    case Verb::Flash: {
        EPIFLASH_FLASH in = {request.Ma, request.Ms};
        if (!Send(IOCTL_EPIFLASH_FLASH, &in, sizeof(in), nullptr, 0, &error)) return Fail(error);
        printf("flash, %u ms\n", request.Ms);
        return 0;
    }
    default: return Usage();
    }
}
