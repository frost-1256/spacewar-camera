// SPDX-License-Identifier: MIT
//
// Arguments and texts of epiflash.exe, without I/O. epiflash_ioctl.h has to be included first.
#pragma once
#include <stdio.h>
#include <string.h>

namespace epi {
namespace flash {
namespace cli {

enum class Verb { Usage, Probe, Status, Off, Torch, Flash };

struct Request {
    Verb What;
    unsigned Ma;            // for the LED: channels 0 and 3 together
    unsigned Ms;
};
inline constexpr unsigned kDefaultFlashMs = 100;

// Decimal digits only.
inline bool ParseNumber(const char* text, unsigned low, unsigned high, unsigned* value)
{
    if (!text || !*text) return false;
    unsigned result = 0;
    for (; *text; ++text) {
        if (*text < '0' || *text > '9') return false;
        result = result * 10 + static_cast<unsigned>(*text - '0');
        if (result > high) return false;
    }
    *value = result;
    return result >= low;
}

// argv without the program name. Anything that is not understood completely is Usage: the light must not go on
// because of a typing mistake.
inline Request Parse(int argc, const char* const* argv)
{
    const Request usage = {Verb::Usage, 0, 0};
    Request r = usage;
    if (argc < 1) return usage;
    const char* verb = argv[0];
    int next = 1;
    if (strcmp(verb, "probe") == 0) r.What = Verb::Probe;
    else if (strcmp(verb, "status") == 0) r.What = Verb::Status;
    else if (strcmp(verb, "off") == 0) r.What = Verb::Off;
    else if (strcmp(verb, "torch") == 0) {
        if (argc < 2) return usage;
        if (strcmp(argv[1], "off") != 0 && !ParseNumber(argv[1], 0, EPIFLASH_TORCH_MAX_MA, &r.Ma)) return usage;
        r.What = r.Ma == 0 ? Verb::Off : Verb::Torch;
        next = 2;
    } else if (strcmp(verb, "flash") == 0) {
        if (argc < 2 || !ParseNumber(argv[1], EPIFLASH_FLASH_MIN_MA, EPIFLASH_FLASH_MAX_MA, &r.Ma)) return usage;
        r.What = Verb::Flash;
        r.Ms = kDefaultFlashMs;
        next = 2;
        if (argc > 2) {
            if (!ParseNumber(argv[2], EPIFLASH_FLASH_MIN_MS, EPIFLASH_FLASH_MAX_MS, &r.Ms)) return usage;
            next = 3;
        }
    }
    return next == argc ? r : usage;
}

struct BitText { unsigned Bit; const char* Text; };
inline constexpr BitText kBlockTexts[] = {
    {EPIFLASH_BLOCK_NOT_PROBED, "the device is not powered"},
    {EPIFLASH_BLOCK_MAP, "registers of the arbiter could not be mapped"},
    {EPIFLASH_BLOCK_VERSION, "the PMIC arbiter is not version 5"},
    {EPIFLASH_BLOCK_NO_APID, "PPID 0x2EE has no APID"},
    {EPIFLASH_BLOCK_OWNER, "PPID 0x2EE is not owned by EE 0 (APPS)"},
    {EPIFLASH_BLOCK_AMBIGUOUS, "PPID 0x2EE has several APIDs that belong to EE 0"},
    {EPIFLASH_BLOCK_READ, "the peripheral could not be read"},
    {EPIFLASH_BLOCK_ID, "the peripheral does not have the ID of the PM8350C flash LED block (0x18/0x07)"},
    {EPIFLASH_BLOCK_FAULT, "a fault bit is set, see the fault registers"},
    {EPIFLASH_BLOCK_REVERSE, "reverse wireless charging was active at the last check"},
    {EPIFLASH_BLOCK_IN_USE, "the module or a channel is on already ('epiflash torch off' ends that)"},
};
// STATUS1 | STATUS2 << 8 | STATUS3 << 16 | INT_RT_STS << 24
inline constexpr BitText kFaultTexts[] = {
    {0x00000001, "short circuit, channel 0"}, {0x00000002, "open circuit, channel 0"},
    {0x00000004, "short circuit, channel 1"}, {0x00000008, "open circuit, channel 1"},
    {0x00000010, "short circuit, channel 2"}, {0x00000020, "open circuit, channel 2"},
    {0x00000040, "short circuit, channel 3"}, {0x00000080, "open circuit, channel 3"},
    {0x00000100, "VPH_PWR low"}, {0x00000200, "battery current limit (BCL)"},
    {0x00000400, "current limit of the BOB converter, stage 1"}, {0x00000800, "current limit of the BOB converter, stage 2"},
    {0x00001000, "over-temperature, threshold 2"}, {0x00002000, "over-temperature, threshold 1"},
    {0x00004000, "thermal overload of the BOB converter"}, {0x00008000, "STATUS2 bit 7, unknown"},
    {0x00010000, "safety timer expired, channel 0"}, {0x00020000, "STATUS3 bit 1, unknown"},
    {0x00040000, "safety timer expired, channel 1"}, {0x00080000, "STATUS3 bit 3, unknown"},
    {0x00100000, "safety timer expired, channel 2"}, {0x00200000, "STATUS3 bit 5, unknown"},
    {0x00400000, "safety timer expired, channel 3"}, {0x00800000, "STATUS3 bit 7, unknown"},
    {0x01000000, "fault interrupt (INT_RT_STS bit 0)"},
};
inline const char* Verdict(unsigned blocked) { return blocked == 0 ? "SAFE_TO_DRIVE" : "BLOCKED"; }

inline const char* ErrorText(unsigned error)
{
    static constexpr const char* kTexts[] = {
        "none", "the device is not powered", "the write gate is closed", "SPMI", "a register did not keep its value", "a fault was reported, the light is off",
        "the light went off by itself", "THE LIGHT COULD NOT BE SWITCHED OFF", "out of the limits", "the LED has to rest", "stopped by the watchdog"};
    return error < sizeof(kTexts) / sizeof(kTexts[0]) ? kTexts[error] : "?";
}
inline const char* BusText(unsigned status)
{
    static constexpr const char* kTexts[] = {"none", "refused by the driver", "not mapped", "busy", "timeout", "failure", "denied", "dropped", "bad status"};
    return status < sizeof(kTexts) / sizeof(kTexts[0]) ? kTexts[status] : "?";
}
inline const char* ModeText(unsigned mode) { return mode == EPIFLASH_MODE_TORCH ? "TORCH" : mode == EPIFLASH_MODE_FLASH ? "FLASH" : "off"; }

// Current of one channel in units of 0.1 mA, from ITARGET and RESOLUTION.
inline unsigned ChannelTenthMa(unsigned channel, unsigned target, unsigned resolution)
{
    return ((target & 0x7F) + 1) * ((resolution >> channel & 1) != 0 ? 50u : 125u);
}
// The phone has no LED on channels 1 and 2.
inline bool HasLed(unsigned channel) { return channel == 0 || channel == 3; }
// 0: the safety timer is off.
inline unsigned TimerMs(unsigned timer) { return (timer & 0x80) == 0 ? 0 : ((timer & 0x7F) + 1) * 10; }

struct RegisterName { unsigned Offset; const char* Name; };
inline constexpr RegisterName kKeyRegisters[] = {
    {0x00, "REVISION1"}, {0x01, "REVISION2"}, {0x04, "PERPH_TYPE"}, {0x05, "PERPH_SUBTYPE"}, {0x06, "STATUS1"}, {0x07, "STATUS2"}, {0x08, "(status?)"}, {0x09, "STATUS3"},
    {0x0C, "(read by qcpmic)"}, {0x0D, "(read by qcpmic)"}, {0x0E, "(read by qcpmic)"}, {0x0F, "(read by qcpmic)"}, {0x10, "INT_RT_STS"},
    {0x3E, "SAFETY_TIMER0"}, {0x3F, "SAFETY_TIMER1"}, {0x40, "SAFETY_TIMER2"}, {0x41, "SAFETY_TIMER3"},
    {0x42, "ITARGET0"}, {0x43, "ITARGET1"}, {0x44, "ITARGET2"}, {0x45, "ITARGET3"}, {0x46, "MODULE_ENABLE"}, {0x49, "IRESOLUTION"},
    {0x4A, "STROBE_CTRL0"}, {0x4B, "STROBE_CTRL1"}, {0x4C, "STROBE_CTRL2"}, {0x4D, "STROBE_CTRL3"}, {0x4E, "CHANNEL_ENABLE"},
    {0x4F, "(headroom, common)"}, {0x50, "(headroom 0)"}, {0x51, "(headroom 1)"}, {0x52, "(headroom 2)"}, {0x53, "(headroom 3)"}, {0x55, "(ramp?)"},
    {0x63, "(mitigation)"}, {0x64, "(mitigation)"}, {0x65, "MITIGATION_SW"}, {0x66, "(mitigation)"}, {0x67, "(mitigation)"}, {0x70, "(unknown)"},
    {0x78, "THERMAL_OTST2_CFG1"}, {0x7A, "THERMAL_OTST1_CFG1"}, {0xED, "TORCH_CLAMP"},
};

// 16 registers as text; "--" for what could not be read.
inline void FormatRow(const unsigned char* registers, unsigned valid, unsigned row, char (&line)[64])
{
    int n = snprintf(line, sizeof(line), "%02X:", row * 16);
    for (unsigned i = row * 16; i < row * 16 + 16; ++i)
        n += (valid >> (i / 8) & 1) != 0 ? snprintf(line + n, sizeof(line) - static_cast<size_t>(n), " %02X", registers[i])
                                         : snprintf(line + n, sizeof(line) - static_cast<size_t>(n), " --");
}

} // namespace cli
} // namespace flash
} // namespace epi
