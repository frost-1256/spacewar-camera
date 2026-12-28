// SPDX-License-Identifier: MIT
//
// epicam.exe: camera platform of the Nothing Phone (1) through \\.\EpiCam. Independent open-source tool based on
// reverse engineering.
// Exit codes: 0 success, 1 the request itself failed, 2 wrong usage, 3 the hardware did not do what it should.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>
#include "../driver/epicam_ioctl.h"
#include "cli_logic.hxx"
#include "raw_image.hxx"
#include <string>

using namespace epi::cam::cli;

namespace {

HANDLE g_device = INVALID_HANDLE_VALUE;

int Usage()
{
    fputs("EpiCam 1.0.1.0\n"
          "epicam modes                        every mode of the sensors for --mode; needs no driver\n"
          "epicam af-cal wide|uw|all           read factory focus endpoints twice, no lens power\n"
          "epicam ring-test front|wide|uw [--frames 1..60] [--bench-isp] [--raw FILE] [--bmp FILE] [--nv12 FILE]\n"
          "                 [--rotate 0|90|180|270] [--trace] [path options]\n"
          "rx-check, capture and ring-test: [--mode N], a number of epicam modes. Without it the default mode, as always.\n"
          "                 Every other mode automatically uses SMMU, both TBU votes, MMU clocks and IFE0\n"
          "rear capture (out.raw optional with focus) and ring-test: [--focus 0..1000 | --focus-dac N] (factory-clamped)\n"
          "ring-test and focused capture automatically use SMMU, both TBU votes, MMU clocks and IFE0\n"
          "epicam diag [--tbu-status]           clocks, pins, CAMCC, CPAS, CCI, SMMU; only reads\n"
          "epicam tbu-check                     power of both translation units for the camera on and back; nothing else\n"
          "epicam mmu-check [--test-map]        who owns the SMMU bank of the camera; --test-map: map 64 KiB and take it back, no DMA\n"
          "epicam dma-dry [front|wide|uw] [path options] [--trace]\n"
          "                                     everything a capture does, but the write master is never started\n"
          "epicam arm-dry [front|wide|uw] [path options] [--trace]\n"
          "                                     starts the write master for 5 ms, but no picture is sent to it\n"
          "epicam clock-check                   camera clocks and Titan GDSC on, versions, all back off; no sensor power\n"
          "epicam probe <front|wide|uw|all> [--repeat 1..10] [--uw-vaf-gpio71] [--trace]\n"
          "                                     power for one sensor at a time, read its chip ID, power off\n"
          "epicam rx-check [front|wide|uw] [--trace]\n"
          "                                     stream for a moment, watch PHY, CSID and VFE; no DMA\n"
          "epicam capture <front|wide|uw> <out.raw> [--bmp <out.bmp>] [--skip 0..10] [--exposure N] [--gain N]\n"
          "               [--bayer rggb|bggr|grbg|gbrg | --all-bayer] [--awb] [path options] [--trace]\n"
          "                                     one frame, MIPI RAW10; --all-bayer writes four BMP files, --awb equalizes the colors\n"
          "                                     front 2304 x 1728, exposure 1..0x6EC, gain 0..0x3C0\n"
          "                                     wide  2048 x 1152, exposure 1..0x840, gain 0..0x3C0\n"
          "                                     uw    2032 x 1536, exposure 1..0x1030, gain 0x20..0x200\n"
          "path options, all off by default:\n"
          "  --use-smmu        map the buffer through qcsmmu7325.sys, as Windows does it, instead of using physical addresses\n"
          "  --enable-tbu      power for the translation units; without it nothing is captured if they are off\n"
          "  --enable-tbu-clks votes for the clocks of both translation units and of the SMMU core\n"
          "  --ife0-gdsc       also power for IFE 0, --vfe-cgc: VFE+0x3C = 3, both as Windows does it\n"
          "  --camnoc-qos      priorities of the camera fabric\n"
          "  --camnoc-400      camera fabric at 400 instead of 150 MHz, only for modes with an IFE clock of 600 MHz\n"
          "other options:\n"
          "  --tbu-status      also read 0x151DA210 and 0x151DA218\n"
          "  --uw-vaf-gpio71   also switch GPIO71, the supply of the ultrawide's actuator (off by default)\n"
          "  --trace           print every register write, also after success\n", stderr);
    return 2;
}

bool Send(DWORD code, void* in, DWORD inSize, void* out, DWORD outSize)
{
    DWORD written = 0;
    if (!DeviceIoControl(g_device, code, in, inSize, out, outSize, &written, nullptr)) fprintf(stderr, "epicam: request failed, error %lu\n", GetLastError());
    else if (written != outSize || *static_cast<const uint32_t*>(out) != EPC_VERSION) fprintf(stderr, "epicam: EpiCam.sys has another version than epicam.exe\n");
    else return true;
    return false;
}

void PrintFailure(const char* what, const epc_failure& f, uint32_t profile = EPC_FRONT)
{
    printf("%s: %s", what, StatusText(f.Status));
    if (IsSmmuStatus(f.Status)) {
        printf(" at %s, 0x%08X", SmmuStepText(f.Address), f.Value);
    } else if (f.Status == EPC_GUARD_BROKEN) {          // offset 0 counts too
        printf(" at offset 0x%08X of the buffer (%s), %u bytes", f.Address, PlaceText(f.Address, profile), f.Value);
    } else if (f.Address != 0) {
        char name[48];
        AddressName(f.Address, name);
        printf(" at %s [0x%08X] = 0x%08X", name, f.Address, f.Value);
    }
    printf("\n");
    const char* hint = Hint(f.Status);
    if (*hint != 0) printf("  %s\n", hint);
}

void PrintTrace(const epc_trace& trace)
{
    const uint32_t stored = trace.Count < EPC_TRACE_MAX ? trace.Count : EPC_TRACE_MAX;
    printf("\ntrace, %u entries (microseconds)\n", trace.Count);
    for (uint32_t i = 0; i < stored; ++i) {
        const epc_trace_entry& e = trace.Entry[i];
        char name[48], line[96];
        AddressName(e.Address, name);
        printf("%8u  ", e.TimeUs);
        switch (e.Op) {
        case EPC_T_WRITE: printf("  W    0x%08X = 0x%08X  %s\n", e.Address, e.Value, name); break;
        case EPC_T_READ: printf("  R    0x%08X = 0x%08X  %s\n", e.Address, e.Value, name); break;
        case EPC_T_POLL_OK: printf("  ok   0x%08X = 0x%08X  %s\n", e.Address, e.Value, name); break;
        case EPC_T_POLL_TIMEOUT: printf("  LATE 0x%08X = 0x%08X  %s\n", e.Address, e.Value, name); break;
        case EPC_T_VCM: printf("  VCM  reg=%02X data=%04X word=%u\n", e.Address, e.Value & 0xFFFF, e.Value >> 16); break;
        case EPC_T_SENSOR: printf("  I2C  0x%04X = 0x%02X\n", e.Address, e.Value); break;
        case EPC_T_DELAY: printf("  wait %u us\n", e.Value); break;
        case EPC_T_STEP: StepLine(e.Address, e.Value, line); printf("%s\n", line); break;
        default: printf("  ?\n"); break;
        }
    }
    if (trace.Count > stored) printf("          %u more did not fit\n", trace.Count - stored);
}

void PrintBlock(const char* name, const epc_block& b, unsigned versions)
{
    printf("%-6s ", name);
    if (b.Read == 0) printf("SKIPPED (clock/gdsc off)\n");
    else if (versions == 2) printf("camera version 0x%08X, CPAS version 0x%08X\n", b.Version[0], b.Version[1]);
    else printf("version 0x%08X\n", b.Version[0]);
}

void PrintSmmu(const epc_smmu& s)
{
    printf("\nAPPS SMMU\n  CR0 0x%08X (CLIENTPD %u, USFCFG %u, EXIDENABLE %u)\n", s.Cr0, s.Cr0 & 1, s.Usfcfg, s.Cr0 >> 3 & 1);
    for (unsigned i = 0; i < 8; ++i) printf("  IDR%u 0x%08X%s", i, s.Idr[i], i % 4 == 3 ? "\n" : "");
    printf("  GFSR 0x%08X, GFSYNR 0x%08X 0x%08X 0x%08X\n", s.Gfsr, s.Gfsynr[0], s.Gfsynr[1], s.Gfsynr[2]);
    if (s.Readable == 0) {
        printf("  ID registers make no sense, stream table not read\n");
        return;
    }
    printf("  %u stream match registers, %u context banks, page size 0x%X, NUMPAGENDXB %u, context banks at +0x%X\n", s.StreamCount, s.BankCount, s.PageSize,
           s.PageIndexBits, s.BankBase);
    printf("  %u valid stream match registers\n", s.ValidCount);
    for (unsigned n = 0; n < s.StreamCount && n < EPC_SMR_MAX; ++n)
        if (s.Smr[n] != 0 || s.S2cr[n] != 0) printf("    SMR%-3u 0x%08X  S2CR 0x%08X\n", n, s.Smr[n], s.S2cr[n]);
    printf("  camera streams (0x800..0x8E0 and 0xC00..0xCE0: IFE; 0x2000..: AVS0 and JPGE)\n");
    for (const epc_stream& t : s.Stream) {
        printf("    SID 0x%04X  %s", t.Sid, TypeText(t.Type));
        if (t.Matches != 0) printf("  SMR%u 0x%08X  S2CR 0x%08X", t.Index, t.Smr, t.S2cr);
        if (t.Matches > 1) printf("  CONFLICT, %u matches", t.Matches);
        if (t.Matches != 0 && t.Type == EPC_TRANSLATE) {
            printf("  CB%u", t.Bank);
            if (t.BankRead != 0)
                printf(" CBAR 0x%08X (%s) CBA2R 0x%08X SCTLR 0x%08X (M %u) TTBR0 0x%08X%08X TCR 0x%08X FSR 0x%08X  %s", t.Cbar, BankTypeText(t.Cbar), t.Cba2r, t.Sctlr,
                       t.Sctlr & 1, t.Ttbr0High, t.Ttbr0Low, t.Tcr, t.Fsr, StageText(t.Stage));
            else printf(" out of range, not read");
        }
        printf("\n");
    }
}

int Diag(const Request& request)
{
    static epc_diag d;
    epc_diag_request in = {request.TbuStatus ? EPC_DIAG_TBU_STATUS : 0u};
    if (!Send(IOCTL_EPICAM_DIAG, &in, sizeof(in), &d, sizeof(d))) return 1;
    printf("GCC clocks (display only to compare)\n");
    for (unsigned i = 0; i < EPC_GCC_COUNT; ++i)
        printf("  %-20s 0x%08X  CLK_ENABLE %u HW_CTL %u CLK_OFF %u  %s\n", epc_gcc_table[i].Name, d.Gcc[i], d.Gcc[i] & 1, d.Gcc[i] >> 1 & 1, d.Gcc[i] >> 31, GateText(d.Gcc[i]));
    printf("\npower switches of the translation units (GCC)\n");
    for (unsigned i = 0; i < EPC_VOTE_COUNT; ++i) printf("  0x%08X %-14s 0x%08X  %s\n", epc_vote_table[i].Offset, epc_vote_table[i].Name, d.Vote[i], PowerText(d.Vote[i]));
    if (d.TbuStatusRead != 0) printf("  status HF0 [0x%08X] 0x%08X, HF1 [0x%08X] 0x%08X\n", EPC_TBU_STATUS(0), d.TbuStatus[0], EPC_TBU_STATUS(1), d.TbuStatus[1]);
    printf("\nclocks of the translation units and of the way to memory (GCC)\n");
    for (unsigned i = 0; i < EPC_MMU_CLK_COUNT; ++i)
        printf("  0x%08X %-20s 0x%08X  vote %u, hw_on %u: %s\n", epc_mmu_clk_table[i].Offset, epc_mmu_clk_table[i].Name, d.MmuClk[i], d.MmuClk[i] & 1, (d.MmuClk[i] & EPC_MMU_CLK_NOT_ON) == 0 ? 1u : 0u,
               VoteText(d.MmuClk[i]));
    for (unsigned i = 0; i < EPC_NOC_RCG_COUNT; ++i) {
        char rate[80];
        RateText(d.NocRcg[i][0], d.NocRcg[i][1], rate);
        printf("  0x%08X %-20s CMD 0x%08X CFG 0x%08X  %s\n", epc_noc_rcg_table[i].Offset, epc_noc_rcg_table[i].Name, d.NocRcg[i][0], d.NocRcg[i][1], rate);
    }
    printf("\nCAMCC\n");
    if (d.CamccRead == 0) {
        printf("  CAMCC_GATED: camera_ahb is off, no register read\n");
    } else {
        printf("  Titan GDSC: SW_COLLAPSE %u, HW_CONTROL %u, PWR_ON %u\n", d.Camcc[0] & 1, d.Camcc[0] >> 1 & 1, d.Camcc[0] >> 31);
        for (unsigned i = 0; i < EPC_CAMCC_COUNT; ++i) {
            printf("  +0x%04X %-24s 0x%08X", epc_camcc_table[i].Offset, epc_camcc_table[i].Name, d.Camcc[i]);
            for (const epc_branch& b : epc_branch_table)
                if (b.Offset == epc_camcc_table[i].Offset) printf("  %s", GateText(d.Camcc[i]));
            printf("\n");
        }
    }
    printf("\nTLMM\n");
    for (unsigned i = 0; i < EPC_TLMM_COUNT; ++i) {
        char pin[80];
        PinText(d.TlmmCtl[i], d.TlmmIo[i], pin);
        printf("  GPIO%-3u %-18s CTL 0x%08X IO 0x%08X  %s\n", epc_tlmm_table[i].Gpio, epc_tlmm_table[i].Name, d.TlmmCtl[i], d.TlmmIo[i], pin);
    }
    printf("\n");
    PrintBlock("CPAS", d.Cpas, 2);
    PrintBlock("CCI0", d.Cci[0], 1);
    PrintBlock("CCI1", d.Cci[1], 1);
    PrintSmmu(d.Smmu);
    char verdict[48];
    DmaVerdict(d.Smmu, verdict);
    printf("\nStage 2b DMA verdict: %s\n  %s\n", verdict, DmaMeaning(d.Smmu));
    return 0;
}

int ClockCheck()
{
    static epc_clock_report r;
    if (!Send(IOCTL_EPICAM_CLOCK_CHECK, nullptr, 0, &r, sizeof(r))) return 1;
    PrintTrace(r.Trace);
    printf("\nregisters                          before     ready      after\n");
    printf("  %-32s 0x%08X 0x%08X 0x%08X\n", "gcc_camera_ahb", r.GccBefore[0], r.GccReady[0], r.GccAfter[0]);
    printf("  %-32s 0x%08X 0x%08X 0x%08X\n", "gcc_camera_xo", r.GccBefore[1], r.GccReady[1], r.GccAfter[1]);
    for (unsigned i = 0; i < EPC_CAMCC_COUNT && r.CamccValid != 0; ++i) {
        const uint32_t* const sets[] = {r.Before, r.Ready, r.After};
        printf("  +0x%04X %-24s", epc_camcc_table[i].Offset, epc_camcc_table[i].Name);
        for (unsigned k = 0; k < 3; ++k) {
            if ((r.CamccValid >> k & 1) != 0) printf(" 0x%08X", sets[k][i]);
            else printf(" ----------");
        }
        printf("\n");
    }
    printf("\nswitched on by EpiCam: 0x%08X\n", r.Owned);
    PrintBlock("CPAS", r.Cpas, 2);
    PrintBlock("CCI0", r.Cci[0], 1);
    PrintBlock("CCI1", r.Cci[1], 1);
    PrintFailure("\nclock-check", r.Result);
    PrintFailure("teardown", r.Teardown);
    return r.Result.Status == EPC_OK && r.Teardown.Status == EPC_OK ? 0 : 3;
}

int TbuCheck()
{
    static epc_tbu_report r;
    if (!Send(IOCTL_EPICAM_TBU_CHECK, nullptr, 0, &r, sizeof(r))) return 1;
    PrintTrace(r.Trace);
    printf("\n                  before     on         after\n");
    for (unsigned i = 0; i < EPC_VOTE_COUNT; ++i)
        printf("  %-14s  0x%08X 0x%08X 0x%08X  %s -> %s -> %s\n", epc_vote_table[i].Name, r.Before[i], r.Ready[i], r.After[i], PowerText(r.Before[i]), PowerText(r.Ready[i]),
               PowerText(r.After[i]));
    printf("switched by EpiCam: %s%s%s\n", (r.Owned & EPC_OWN_TBU_HF0) != 0 ? "HF0 " : "", (r.Owned & EPC_OWN_TBU_HF1) != 0 ? "HF1" : "", r.Owned == 0 ? "nothing, both were on" : "");
    PrintFailure("\ntbu-check", r.Result);
    PrintFailure("teardown", r.Teardown);
    return r.Result.Status == EPC_OK && r.Teardown.Status == EPC_OK ? 0 : 3;
}

void PrintBank(const char* when, const epc_bank_state& b)
{
    printf("CB%u %-8s %s, SCTLR 0x%08X (M %u, a fault %s), TTBR0 0x%08X%08X, TCR 0x%08X, CBAR 0x%08X\n", b.Bank, when, StageText(b.Stage), b.Sctlr, b.Sctlr & 1, (b.Sctlr & EPC_SCTLR_CFCFG) != 0 ? "stalls" : "ends the access", b.Ttbr0High, b.Ttbr0Low, b.Tcr, b.Cbar);
    printf("              FSR 0x%08X, FAR 0x%08X%08X, FSYNR0 0x%08X, CBFRSYNRA 0x%08X, GFSR 0x%08X\n", b.Fsr, b.FarHigh, b.FarLow, b.Fsynr0, b.Cbfrsynra, b.Gfsr);
}

void PrintProvider(const epc_smmu_provider& p)
{
    printf("interfaces     %u\n", p.Links);
    for (unsigned i = 0; i < p.Links && i < EPC_LINK_MAX; ++i) printf("  %s%.*s\n", i == 0 ? "used: " : "      ", static_cast<int>(EPC_LINK_BYTES), p.Link[i]);
    if (p.Size == 0) return;
    printf("provider       size 0x%X, version %u, tag 0x%08X, %s\n", p.Size, p.Version, p.Tag, p.IsIommu != 0 ? "qciommu" : "qcsmmu");
    printf("camera banks   %u\n", p.RecordCount);
    for (unsigned i = 0; i < p.RecordCount && i < EPC_SMMU_RECORDS; ++i)
        printf("  CB%-3u handle %s, flags 0x%08X%s\n", p.Record[i].Bank, p.Record[i].HasHandle != 0 ? "present" : "MISSING", p.Record[i].Flags, p.Record[i].Bank == EPC_CAMERA_BANK ? "   <-- IFE" : "");
}

void PrintMapping(const epc_smmu_mapping& m)
{
    if (m.Length == 0) return;
    printf("mapping        last good step: %s\n", SmmuStepText(m.Step));
    if (m.Step >= EPC_M_BACK) printf("               0x%X bytes at device address 0x%08X%08X\n", m.Length, m.AddressHigh, m.AddressLow);
    PrintBank("before", m.Before);
    if (m.Step >= EPC_M_ADDRESS) PrintBank("mapped", m.Mapped);
    if (m.After.Bank != 0) PrintBank("after", m.After);
    for (unsigned i = 0; i < EPC_MMU_CLK_VOTES; ++i)
        printf("%-14s 0x%08X -> 0x%08X -> 0x%08X\n", epc_mmu_clk_table[i].Name, m.MmuClkBefore[i], m.MmuClkMapped[i], m.MmuClkAfter[i]);
    if (m.Kept != 0) printf("NOT EVERYTHING COULD BE TAKEN BACK. Memory and mapping stay until the restart\n");
}

int MmuCheck(const Request& request)
{
    static epc_mmu_report r;
    epc_mmu_request in = {request.TestMap ? EPC_MMU_TEST_MAP : 0u};
    if (!Send(IOCTL_EPICAM_MMU_CHECK, &in, sizeof(in), &r, sizeof(r))) return 1;
    PrintProvider(r.Provider);
    PrintMapping(r.Mapping);
    PrintFailure("\nmmu-check", r.Provider.Result);
    if (!request.TestMap || r.Provider.Result.Status != EPC_OK) return r.Provider.Result.Status == EPC_OK ? 0 : 3;
    PrintFailure("test-map", r.Mapping.Result);
    PrintFailure("taken back", r.Mapping.Unwind);
    return r.Mapping.Result.Status == EPC_OK && r.Mapping.Unwind.Status == EPC_OK ? 0 : 3;
}

int ProbeOne(unsigned sensor, const Request& request)
{
    static epc_probe_report r;
    epc_probe_request in = {sensor, request.Repeat, FlagsFor(request, sensor)};
    const epc_sensor_info& info = epc_sensor_table[sensor];
    printf("%s (slot %u): CCI%u master %u, address 0x%02X, register 0x%04X\n", info.Name, info.Slot, info.Cci, info.Master, info.Sid, info.IdRegister);
    if (!Send(IOCTL_EPICAM_PROBE, &in, sizeof(in), &r, sizeof(r))) return 1;
    const bool good = r.Passed == r.Requested;
    if (!good || request.Trace) {
        PrintTrace(r.Trace);
        printf("\npins of cycle %u: before | while powered | after\n", r.TracedCycle + 1);
        for (unsigned i = 0; i < r.PinCount && i < EPC_PIN_MAX; ++i) {
            const epc_pin& p = r.Pin[i];
            char before[80], on[80], after[80];
            PinText(p.BeforeCtl, p.BeforeIo, before);
            PinText(p.OnCtl, p.OnIo, on);
            PinText(p.AfterCtl, p.AfterIo, after);
            printf("  GPIO%-3u %-6s %s\n                 %s\n                 %s\n", p.Gpio, RoleText(p.Role), before, on, after);
        }
        printf("\n");
    }
    for (unsigned i = 0; i < r.Cycles && i < EPC_REPEAT_MAX; ++i) {
        const epc_cycle& c = r.Cycle[i];
        char label[32];
        snprintf(label, sizeof(label), "cycle %u", i + 1);
        PrintFailure(label, c.Result);
        printf("  ID 0x%04X (expected 0x%04X), FIFO 0x%08X, IRQ 0x%08X 0x%08X, level %u, CCI version 0x%08X, %u us\n", c.Id, r.Expected, c.Fifo, c.Irq0, c.Irq1,
               c.Level, c.CciVersion, c.DurationUs);
        if (c.Result.Status >= EPC_CCI_QUEUE && c.Result.Status <= EPC_CCI_FIFO)
            printf("  queue: exec %u, count %u, command 0x%08X, report 0x%08X\n", c.QueueExec, c.QueueCount, c.QueueCommand, c.QueueReport);
        for (unsigned p = 0; p < r.PinCount && p < EPC_PIN_MAX; ++p)
            if ((c.HeldPins >> p & 1) != 0) printf("  GPIO%u (%s) was already on and was not switched\n", r.Pin[p].Gpio, RoleText(r.Pin[p].Role));
        if (c.Teardown.Status != EPC_OK) PrintFailure("  TEARDOWN", c.Teardown);
    }
    printf("%s: %u of %u passed\n\n", info.Name, r.Passed, r.Requested);
    return good ? 0 : 3;
}

int Probe(const Request& request)
{
    int result = 0;
    for (unsigned sensor = 0; sensor < EPC_SENSOR_COUNT; ++sensor) {
        if ((request.Sensors >> sensor & 1) == 0) continue;
        const int one = ProbeOne(sensor, request);
        if (one == 1) return 1;
        if (one != 0) result = one;
    }
    return result;
}

void PrintGate(const char* when, const epc_gate& g)
{
    epc_smmu s = {};
    s.Verdict = g.Verdict;
    s.VerdictBank = g.Bank.Bank;
    s.VerdictStage = g.Bank.Stage;
    s.Usfcfg = g.Cr0 >> 10 & 1;
    char verdict[48];
    DmaVerdict(s, verdict);
    PrintBank(when, g.Bank);
    printf("              %s: %s\n", verdict, g.Allowed != 0 ? "DMA allowed" : "DMA NOT ALLOWED");
}

void PrintBits(const char* name, uint32_t value, const BitText* texts, size_t count)
{
    printf("%-14s 0x%08X", name, value);
    for (size_t i = 0; i < count; ++i)
        if ((value & texts[i].Bits) != 0) printf("  %s", texts[i].Text);
    printf("\n");
}

const epc_format& FormatOf(const epc_receiver_report& r) { return epc_format_table[r.Profile < EPC_PROFILE_COUNT ? r.Profile : 0]; }

void PrintReceiver(const epc_receiver_report& r)
{
    const uint32_t frameBytes = FormatOf(r).LineBytes * FormatOf(r).Height;
    printf("camera         %s\n", epc_sensor_table[r.Camera < EPC_SENSOR_COUNT ? r.Camera : 0].Name);
    if (r.Profile < EPC_PROFILE_COUNT) printf("mode           %s\n", ModeLine(r.Profile).c_str());
    PrintGate("before", r.GateBefore);
    if (r.GateArmed.Bank.Bank != 0) PrintGate("armed", r.GateArmed);
    PrintGate("after", r.GateAfter);
    printf("versions       VFE 0x%08X, bus 0x%08X, CSID 0x%08X, CCI 0x%08X; refgen 0x%08X -> 0x%08X\n", r.VfeVersion, r.BusVersion, r.CsidVersion, r.Sensor.CciVersion,
           r.RefgenBefore, r.RefgenReady);
    if (r.Capture != 0) {
        for (unsigned i = 0; i < 2; ++i)
            printf("%-14s 0x%08X -> 0x%08X -> 0x%08X  %s\n", epc_vote_table[i].Name, r.TbuBefore[i], r.TbuReady[i], r.TbuAfter[i],
                   r.TbuReady[i] != 0 ? PowerText(r.TbuReady[i]) : PowerText(r.TbuBefore[i]));
        for (unsigned i = 0; i < EPC_MMU_CLK_VOTES; ++i)
            printf("%-15s 0x%08X -> 0x%08X -> 0x%08X  %s\n", epc_mmu_clk_table[i].Name, r.MmuClkBefore[i], r.MmuClkReady[i], r.MmuClkAfter[i],
                   VoteText(r.MmuClkReady[i] != 0 ? r.MmuClkReady[i] : r.MmuClkBefore[i]));
        if ((r.Flags & EPC_CAPTURE_IFE0) != 0) printf("ife_0_gdsc     0x%08X -> 0x%08X\n", r.Ife0Before, r.Ife0Ready);
        if ((r.Flags & EPC_CAPTURE_CGC) != 0) printf("VFE+0x3C       was 0x%08X\n", r.Cgc);
    }
    printf("sensor         ID 0x%04X, line length %u, frame length %u, %u x %u\n", r.Sensor.Id, r.Mode[0], r.Mode[1], r.Mode[2], r.Mode[3]);
    if (r.Streamed == 0) printf("               never streamed\n");
    if (r.Streamed == 0 && r.DmaArmed == 0) return;
    printf("PHY status    ");
    for (uint32_t p : r.PhyIrq) printf(" %02X", p);
    printf("\n");
    PrintBits("CSID RX", r.RxIrq, kRxBits, ARRAYSIZE(kRxBits));
    PrintBits("CSID RDI0", r.RdiIrq, kRdiBits, ARRAYSIZE(kRdiBits));
    PrintBits("VFE status 0", r.VfeIrq0, kVfeBits, ARRAYSIZE(kVfeBits));
    printf("VFE status 1   0x%08X%s, violation 0x%08X\n", r.VfeIrq1, (r.VfeIrq1 & EPC_VFE_ERRORS1) != 0 ? "  RDI OVERFLOW" : "", r.Violation);
    printf("frames         CSID %u starts, %u ends; VFE %u starts, %u updates; %u written\n", r.RdiSof, r.RdiEof, r.VfeSof, r.VfeUpdate, r.FramesDone);
    printf("first (us)     CSID start %u, end %u, VFE start %u, written %u, last written %u\n", r.FirstRdiSofUs, r.FirstRdiEofUs, r.FirstVfeSofUs, r.FirstDoneUs, r.LastDoneUs);
    printf("measured       0x%08X (%u lines, %u per line), blanking 0x%08X 0x%08X\n", r.Measure[0], r.Measure[0] >> 16, r.Measure[0] & 0xFFFF, r.Measure[1], r.Measure[2]);
    printf("checksums      RDI 0x%08X 0x%08X 0x%08X 0x%08X, lanes 0x%08X 0x%08X 0x%08X 0x%08X\n", r.RdiMisr[0], r.RdiMisr[1], r.RdiMisr[2], r.RdiMisr[3], r.LaneMisr[0],
           r.LaneMisr[1], r.LaneMisr[2], r.LaneMisr[3]);
    printf("packets        %u, corrected headers %u, wrong checksums %u\n", r.RxPackets, r.RxEcc, r.RxCrc);
    printf("stopped        halted %u, VFE reset %u, CSID reset %u\n", r.Halted, r.VfeResetDone, r.CsidResetDone);
    if (r.Capture == 0) return;
    printf("write master   status 0x%08X 0x%08X, bus 0x%08X 0x%08X 0x%08X, composite 0x%08X 0x%08X\n", r.WmStatus[0], r.WmStatus[1], r.BusIrq[0], r.BusIrq[1], r.BusIrq[2],
           r.CompError, r.CompOverwrite);
    if (r.DmaArmed == 0 && (r.Flags & EPC_CAPTURE_DRY) == 0) return;
    printf("buffer         frame at 0x%08X (%s), %s\n", r.FrameAddress, (r.Flags & EPC_CAPTURE_SMMU) != 0 ? "mapped by the SMMU" : "physical", r.DmaArmed == 0 ? "write master never started, buffer freed" : r.Quiet != 0 ? "hardware stopped, buffer freed" : "HARDWARE NOT PROVEN TO BE STOPPED: buffer, clocks and power kept");
    if (r.Quiet == 0) return;
    const epc_frame_check& c = r.Frame;
    printf("header page    at 0x%08X, %u bytes changed", r.HeaderAddress, c.HeaderChanged);
    if (c.HeaderChanged != 0) printf(", offsets 0x%X to 0x%X", c.HeaderFirst, c.HeaderLast);
    printf("\n               %s\n", HexBytes(c.Header, sizeof(c.Header)).c_str());
    printf("guards         %s (head %u, tail %u bytes changed)\n", c.HeadBad + c.TailBad == 0 ? "intact" : "BROKEN", c.HeadBad, c.TailBad);
    if (c.HeadBad + c.TailBad != 0)
        printf("               FirstBad 0x%08X (%s, address 0x%08X), LastBad 0x%08X (%s)\n               %s\n", c.FirstBad, PlaceText(c.FirstBad, r.Profile < EPC_PROFILE_COUNT ? r.Profile : 0), r.HeaderAddress + c.FirstBad, c.LastBad,
               PlaceText(c.LastBad, r.Profile < EPC_PROFILE_COUNT ? r.Profile : 0), HexBytes(c.BadBytes, sizeof(c.BadBytes)).c_str());
    printf("written        up to byte %u of %u, %.3f %% of the frame overwritten%s\n", r.Frame.WrittenEnd, frameBytes,
           100.0 - 100.0 * r.Frame.UntouchedWords / (frameBytes / 8), r.Frame.Constant != 0 ? ", CONSTANT" : "");
    printf("               %u.%02u bytes per line, a line without filling has %u\n", r.Frame.WrittenEnd / FormatOf(r).Height,
           r.Frame.WrittenEnd % FormatOf(r).Height * 100 / FormatOf(r).Height, FormatOf(r).LineBytes);
}

int Verdict(const char* name, const epc_receiver_report& r)
{
    char label[32];
    snprintf(label, sizeof(label), "\n%s", name);
    PrintFailure(label, r.Result, r.Profile < EPC_PROFILE_COUNT ? r.Profile : 0);
    PrintFailure("teardown", r.Teardown);
    return r.Result.Status == EPC_OK && r.Teardown.Status == EPC_OK ? 0 : 3;
}

int RxCheck(const Request& request)
{
    static epc_receiver_report r;
    epc_receiver_request in = {request.Camera, request.Mode};
    if (!Send(IOCTL_EPICAM_RECEIVER_CHECK, &in, sizeof(in), &r, sizeof(r))) return 1;
    if (request.Trace || r.Result.Status != EPC_OK || r.Teardown.Status != EPC_OK) PrintTrace(r.Trace);
    printf("\n");
    PrintReceiver(r);
    return Verdict("rx-check", r);
}

bool WriteFileBytes(const std::string& path, const void* data, size_t size)
{
    FILE* file = nullptr;
    if (fopen_s(&file, path.c_str(), "wb") != 0 || !file) {
        fprintf(stderr, "epicam: cannot create %s\n", path.c_str());
        return false;
    }
    const bool written = fwrite(data, 1, size, file) == size;
    const bool ok = fclose(file) == 0 && written;
    if (ok) printf("%s: %zu bytes\n", path.c_str(), size);
    else fprintf(stderr, "epicam: cannot write %s\n", path.c_str());
    return ok;
}

// With --use-smmu. False: there was no usable mapping, so the camera was not touched and there is nothing else to print.
bool PrintSmmuUse(const epc_receiver_report& r)
{
    if ((r.Flags & EPC_CAPTURE_SMMU) == 0) return true;
    PrintProvider(r.Provider);
    PrintMapping(r.Mapping);
    return r.Provider.Result.Status == EPC_OK && r.Mapping.Result.Status == EPC_OK;
}

int ArmDry(const Request& request)
{
    std::vector<uint8_t> output(EPC_CAPTURE_OUTPUT);
    epc_capture_request in = request.Capture;
    if (!Send(IOCTL_EPICAM_CAPTURE, &in, sizeof(in), output.data(), EPC_CAPTURE_OUTPUT)) return 1;
    const epc_receiver_report& r = *reinterpret_cast<const epc_receiver_report*>(output.data());
    if (request.Trace || r.Result.Status != EPC_OK || r.Teardown.Status != EPC_OK) PrintTrace(r.Trace);
    printf("\n");
    if (PrintSmmuUse(r)) PrintReceiver(r);
    return Verdict("arm-dry", r);
}

int DmaDry(const Request& request)
{
    std::vector<uint8_t> output(EPC_CAPTURE_OUTPUT);
    epc_capture_request in = request.Capture;
    if (!Send(IOCTL_EPICAM_CAPTURE, &in, sizeof(in), output.data(), EPC_CAPTURE_OUTPUT)) return 1;
    const epc_receiver_report& r = *reinterpret_cast<const epc_receiver_report*>(output.data());
    if (request.Trace || r.Result.Status != EPC_OK || r.Teardown.Status != EPC_OK) PrintTrace(r.Trace);
    printf("\n");
    if (PrintSmmuUse(r)) PrintReceiver(r);
    const int result = Verdict("dma-dry", r);
    if (result != 0) return result;
    const size_t good = static_cast<size_t>(std::count(output.begin() + EPC_CAPTURE_HEADER, output.end(), static_cast<uint8_t>(EPC_SENTINEL_BYTE)));
    printf("transfer: %zu of %u bytes of the pattern arrived\n", good, EPC_FRAME_MAX);
    return good == EPC_FRAME_MAX ? 0 : 3;
}

void PrintAf(const epc_af& a)
{
    printf("EEPROM SID 0x%02X, %u reads, %s\n", a.Sid, a.Reads, a.Valid ? "PASS" : "INVALID");
    printf("  0092 [%02X %02X] [%02X %02X] af_macro=%u\n", a.Macro & 255, a.Macro >> 8, a.MacroAgain & 255, a.MacroAgain >> 8, a.Macro);
    printf("  0094 [%02X %02X] [%02X %02X] af_infinity=%u\n", a.Infinity & 255, a.Infinity >> 8, a.InfinityAgain & 255, a.InfinityAgain >> 8, a.Infinity);
    if (a.Positioned) printf("  af_target_dac=%u parked=%u last=%u\n", a.TargetDac, a.Parked, a.CurrentDac);
}

int AfCal(const Request& request)
{
    int result = 0;
    for (uint32_t sensor = EPC_WIDE; sensor <= EPC_UW; ++sensor) {
        if (!(request.Sensors & (1u << sensor))) continue;
        epc_receiver_request in = {sensor, 0};
        epc_af_report out = {};
        if (!Send(IOCTL_EPICAM_AF_CAL, &in, sizeof(in), &out, sizeof(out))) return 1;
        printf("%s ", sensor == EPC_WIDE ? "wide" : "uw");
        PrintAf(out.Af);
        PrintFailure("af-cal", out.Result);
        PrintFailure("teardown", out.Teardown);
        if (!out.Af.Valid || out.Result.Status || out.Teardown.Status) result = 3;
    }
    return result;
}

std::vector<uint8_t> Nv12Bmp(const uint8_t* image, uint32_t w, uint32_t h)
{
    std::vector<uint8_t> bgr(size_t{w} * h * 3);
    const auto clip = [](int v) { return static_cast<uint8_t>(std::clamp((v + 128) / 256, 0, 255)); };
    for (uint32_t y = 0; y < h; ++y) for (uint32_t x = 0; x < w; ++x) {
        const uint32_t i = y * w + x, p = w * h + (y / 2) * w + (x & ~1u);
        const int l = 298 * (image[i] - 16), u = image[p] - 128, v = image[p + 1] - 128;
        bgr[3*i] = clip(l + 516*u);
        bgr[3*i+1] = clip(l - 100*u - 208*v);
        bgr[3*i+2] = clip(l + 409*v);
    }
    return epi::cam::raw::MakeBmp(bgr, w, h);
}

int RingTest(const Request& request)
{
    epc_capture_request in = request.Capture;
    const uint32_t profile = epc_profile_of(in.Sensor, in.Mode);
    const uint32_t frameEnd = EPC_CAPTURE_HEADER + epc_output_frame(profile);
    std::vector<uint8_t> output(frameEnd + EPC_NV12_BYTES);
    if (!Send(IOCTL_EPICAM_CAPTURE, &in, sizeof(in), output.data(), static_cast<DWORD>(output.size()))) return 1;
    const auto& r = *reinterpret_cast<const epc_receiver_report*>(output.data());
    const auto& ring = r.Ring;
    if (request.Trace || r.Result.Status || r.Teardown.Status) PrintTrace(r.Trace);
    if (PrintSmmuUse(r)) PrintReceiver(r);
    if (r.Af.Sid) PrintAf(r.Af);
    if (ring.Count > EPC_RING_MAX) return 3;
    for (uint32_t i = 0; i < ring.Count; ++i) {
        const auto& f = ring.Frame[i];
        printf("%2u %c SOF=%u DONE=%u us delta=%.3f ms hash=%08X meanY=%u\n", i+1, 'A'+static_cast<int>(f.Slot),
               f.SofUs, f.DoneUs, i ? (f.DoneUs - ring.Frame[i-1].DoneUs) / 1000.0 : 0.0, f.Hash, f.Mean);
    }
    const uint32_t span = ring.Count > 1 ? ring.Frame[ring.Count-1].DoneUs - ring.Frame[0].DoneUs : 0;
    printf("frames=%u/%u fps=%.2f max_poll=%u us drops=%u duplicates=%u overflow=%u GFSR=%08X FSR=%08X\n",
           ring.Count, ring.Requested, span ? (ring.Count-1)*1000000.0/span : 0.0, ring.MaxPollUs, ring.Drops, ring.Duplicates,
           (r.RdiIrq & EPC_RDI_IRQ_OVERFLOW) ? 1u : 0u, r.GateAfter.Bank.Gfsr, r.GateAfter.Bank.Fsr);
    for (uint32_t i = 0; i < EPC_SLOT_COUNT; ++i)
        printf("  %c guard errors head=%u tail=%u\n", 'A'+static_cast<int>(i), ring.HeadBad[i], ring.TailBad[i]);
    const int status = Verdict("ring-test", r);
    if (status || !r.FrameValid) return status ? status : 3;
    printf("meter RGB=%u/%u/%u Y=%u next lines=%u gain=%u Q12=%u/%u/%u\n", ring.Meter.R, ring.Meter.G, ring.Meter.B,
           ring.Meter.Y, ring.Next.Lines, ring.Next.Gain, ring.Next.Red, ring.Next.Green, ring.Next.Blue);
    if (request.RawPath && !WriteFileBytes(request.RawPath, output.data()+EPC_CAPTURE_HEADER, size_t{epc_raw_pitch(profile)}*epc_format_table[profile].Height)) return 1;
    if (in.Flags & EPC_CAPTURE_ISP) {
        if (!((ring.Width == 1280 && ring.Height == 720) || (ring.Width == 720 && ring.Height == 1280))) return 3;
        printf("ISP final frame NV12 %ux%u BT.601 limited, %u CW, %.3f ms\n", ring.Width, ring.Height, in.Rotate, ring.IspUs/1000.0);
        const auto* nv12 = output.data()+frameEnd;
        if (request.Nv12Path && !WriteFileBytes(request.Nv12Path, nv12, EPC_NV12_BYTES)) return 1;
        if (request.BmpPath) {
            const auto bmp = Nv12Bmp(nv12, ring.Width, ring.Height);
            if (!WriteFileBytes(request.BmpPath, bmp.data(), bmp.size())) return 1;
        }
    }
    return 0;
}

int Capture(const Request& request)
{
    using namespace epi::cam;
    epc_capture_request in = request.Capture;
    const uint32_t room = epc_output_frame(epc_profile_of(in.Sensor, in.Mode));
    std::vector<uint8_t> output(EPC_CAPTURE_HEADER + size_t{room});
    if (!Send(IOCTL_EPICAM_CAPTURE, &in, sizeof(in), output.data(), static_cast<DWORD>(output.size()))) return 1;
    const epc_receiver_report& r = *reinterpret_cast<const epc_receiver_report*>(output.data());
    if (request.Trace || r.Result.Status != EPC_OK || r.Teardown.Status != EPC_OK) PrintTrace(r.Trace);
    printf("\n");
    if (PrintSmmuUse(r)) PrintReceiver(r);
    if (r.Af.Sid) PrintAf(r.Af);
    bool files = true;
    if (r.FrameValid != 0) {
        const uint8_t* const frame = output.data() + EPC_CAPTURE_HEADER;
        const epc_format& f = FormatOf(r);
        const uint32_t stride = raw::RowStride(r.Frame.WrittenEnd, f.Height, f.LineBytes, room);
        printf("line stride    %u bytes%s\n", stride, stride == f.LineBytes ? ", no filling" : ", each line is filled up");
        const std::vector<uint16_t> pixels = raw::Unpack(frame, f.Width, f.Height, stride);
        const raw::Statistics s = raw::Measure(pixels, f.Width);
        printf("pixels         min %u, max %u, mean %.1f, deviation %.1f; by position %.1f %.1f / %.1f %.1f\n", s.Min, s.Max, s.Mean, s.Deviation, s.Channel[0], s.Channel[1],
               s.Channel[2], s.Channel[3]);
        if (request.RawPath) files = WriteFileBytes(request.RawPath, frame, size_t{stride} * f.Height);
        for (int b = 0; b < 4 && request.BmpPath; ++b) {
            if (!request.AllBayer && b != request.Bayer) continue;
            const std::string path = request.AllBayer ? BayerPath(request.BmpPath, raw::kBayerNames[b]) : request.BmpPath;
            const raw::Bayer bayer = static_cast<raw::Bayer>(b);
            raw::Gains gains;
            if (request.Awb) {
                gains = raw::GrayWorld(pixels, f.Width, bayer);
                printf("white balance  %s: red %.2f, green %.2f, blue %.2f\n", raw::kBayerNames[b], gains.Of[0], gains.Of[1], gains.Of[2]);
            }
            const std::vector<uint8_t> bmp = raw::MakeBmp(raw::Develop(request.Awb ? raw::Balance(pixels, f.Width, bayer, gains) : pixels, f.Width, f.Height, bayer), f.Width, f.Height);
            files = WriteFileBytes(path, bmp.data(), bmp.size()) && files;
        }
        if (request.BmpPath && !request.AllBayer) printf("wrong colors? --all-bayer writes all four color orders\n");
    }
    const int result = Verdict("capture", r);
    return files ? result : 1;
}

} // namespace

int main(int argc, char** argv)
{
    const Request request = Parse(argc - 1, argv + 1);
    if (request.What == Verb::Usage) return Usage();
    if (request.What == Verb::Modes) {
        for (uint32_t s = 0; s < EPC_SENSOR_COUNT; ++s)
            for (uint32_t p = 0; p < EPC_PROFILE_COUNT; ++p)
                if (epc_mode_table[p].Sensor == s) printf("%s\n", ModeLine(p).c_str());
        printf("* default\n");
        return 0;
    }
    g_device = CreateFileW(EPICAM_USER_PATH, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (g_device == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        fprintf(stderr, "epicam: cannot open \\\\.\\EpiCam, error %lu%s\n", error,
                error == ERROR_ACCESS_DENIED ? " (only for administrators and the user at the device)" : error == ERROR_FILE_NOT_FOUND ? " (driver not started)" : "");
        return 1;
    }
    switch (request.What) {
    case Verb::Diag: return Diag(request);
    case Verb::TbuCheck: return TbuCheck();
    case Verb::MmuCheck: return MmuCheck(request);
    case Verb::DmaDry: return DmaDry(request);
    case Verb::ArmDry: return ArmDry(request);
    case Verb::ClockCheck: return ClockCheck();
    case Verb::Probe: return Probe(request);
    case Verb::RxCheck: return RxCheck(request);
    case Verb::AfCal: return AfCal(request);
    case Verb::Ring: return RingTest(request);
    case Verb::Capture: return Capture(request);
    default: return Usage();
    }
}
