// SPDX-License-Identifier: MIT
//
// epicam.exe without the device: command line and texts. Tested on the host.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "../core/epicam_core.h"

namespace epi::cam::cli {

enum class Verb { Usage, Diag, ClockCheck, Probe, RxCheck, Capture, TbuCheck, DmaDry, ArmDry, MmuCheck, AfCal, Ring, Modes };
struct Request {
    Verb What = Verb::Usage;
    unsigned Sensors = 0;                       // bit = epc_sensor
    unsigned Repeat = 1;
    unsigned Flags = 0;
    bool Trace = false;
    const char* RawPath = nullptr;
    const char* BmpPath = nullptr;
    int Bayer = 0;                              // epi::cam::raw::Bayer
    bool AllBayer = false;
    bool Awb = false;
    unsigned Camera = EPC_FRONT;                // rx-check
    uint32_t Mode = 0;                          // rx-check; as in epc_capture_request
    epc_capture_request Capture = {0, 0, 0, 0, EPC_FRONT, 0, 0, 0, 0};
    const char* Nv12Path = nullptr;
    bool TbuStatus = false;
    bool TestMap = false;
};

// 0xNNNN or decimal
inline bool Value(const char* text, unsigned low, unsigned high, uint32_t* value)
{
    if (*text < '0' || *text > '9') return false;
    char* end = nullptr;
    const unsigned long v = strtoul(text, &end, text[0] == '0' && (text[1] == 'x' || text[1] == 'X') ? 16 : 10);
    if (*end != 0 || v < low || v > high) return false;
    *value = static_cast<uint32_t>(v);
    return true;
}

inline bool Number(const char* text, unsigned low, unsigned high, unsigned* value)
{
    if (*text < '0' || *text > '9') return false;
    char* end = nullptr;
    const unsigned long v = strtoul(text, &end, 10);
    if (*end != 0 || v < low || v > high) return false;
    *value = static_cast<unsigned>(v);
    return true;
}

inline bool SensorName(const char* text, uint32_t* sensor)
{
    static const char* const names[EPC_SENSOR_COUNT] = {"front", "wide", "uw"};
    for (uint32_t i = 0; i < EPC_SENSOR_COUNT; ++i)
        if (strcmp(text, names[i]) == 0) { *sensor = i; return true; }
    return false;
}

// Switches for both dry runs and the capture.
inline bool PathFlag(const char* text, uint32_t* flags)
{
    static const struct { const char* Text; uint32_t Flag; } names[] = {
        {"--enable-tbu", EPC_CAPTURE_TBU}, {"--ife0-gdsc", EPC_CAPTURE_IFE0}, {"--vfe-cgc", EPC_CAPTURE_CGC}, {"--camnoc-qos", EPC_CAPTURE_QOS},
        {"--enable-tbu-clks", EPC_CAPTURE_TBU_CLKS}, {"--use-smmu", EPC_CAPTURE_SMMU}, {"--camnoc-400", EPC_CAPTURE_AXI400}};
    for (const auto& n : names)
        if (strcmp(text, n.Text) == 0) { *flags |= n.Flag; return true; }
    return false;
}

inline Request ParseDry(int argc, const char* const* argv, Verb what, uint32_t flag)
{
    Request r;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--trace") == 0) r.Trace = true;
        else if (i == 1 && SensorName(argv[i], &r.Capture.Sensor)) {}
        else if (!PathFlag(argv[i], &r.Capture.Flags)) return Request();
    }
    r.What = what;
    r.Capture.Flags |= flag;
    return r;
}

// The number is the one of the stock camera files. Other modes than the default need the whole mapped path.
inline bool ModeOption(uint32_t sensor, const char* key, const char* arg, uint32_t* mode, uint32_t* flags)
{
    uint32_t stock = 0;
    if (strcmp(key, "--mode") != 0 || *mode != 0 || !Value(arg, 0, 99, &stock)) return false;
    const uint32_t profile = epc_profile_of(sensor, stock + 1);
    if (profile == EPC_PROFILE_COUNT) return false;
    if (profile < EPC_SENSOR_COUNT) return true;                // the default, named: the same request as without the option
    *mode = stock + 1;
    if (flags) *flags |= EPC_RING_PATH;
    return true;
}

inline bool FocusOption(epc_capture_request& q, const char* key, const char* arg)
{
    const bool raw = strcmp(key, "--focus-dac") == 0;
    if ((!raw && strcmp(key, "--focus") != 0) || q.Sensor == EPC_FRONT || (q.Flags & EPC_FOCUS_FLAGS)) return false;
    if (!Value(arg, 0, raw ? 65535u : 1000u, &q.Focus)) return false;
    q.Flags |= EPC_RING_PATH | (raw ? EPC_CAPTURE_DAC : EPC_CAPTURE_FOCUS);
    return true;
}

inline Request ParseRing(int argc, const char* const* argv)
{
    Request r;
    if (argc < 2 || !SensorName(argv[1], &r.Capture.Sensor)) return Request();
    r.What = Verb::Ring;
    r.Capture.Flags = EPC_CAPTURE_RING | EPC_RING_PATH;
    r.Capture.Frames = 8;
    for (int i = 2; i < argc; ++i) {
        const char* key = argv[i];
        if (strcmp(key, "--trace") == 0) { r.Trace = true; continue; }
        if (strcmp(key, "--bench-isp") == 0) { r.Capture.Flags |= EPC_CAPTURE_ISP; continue; }
        if (PathFlag(key, &r.Capture.Flags)) continue;
        if (++i >= argc || !argv[i][0] || argv[i][0] == '-') return Request();
        if (strcmp(key, "--raw") == 0) r.RawPath = argv[i];
        else if (strcmp(key, "--bmp") == 0) r.BmpPath = argv[i];
        else if (strcmp(key, "--nv12") == 0) r.Nv12Path = argv[i];
        else if (strcmp(key, "--frames") == 0) {
            if (!Value(argv[i], 1, EPC_RING_MAX, &r.Capture.Frames)) return Request();
        } else if (strcmp(key, "--rotate") == 0) {
            if (!Value(argv[i], 0, 270, &r.Capture.Rotate) || r.Capture.Rotate % 90) return Request();
            r.Capture.Flags |= EPC_CAPTURE_ISP;
        } else if (!ModeOption(r.Capture.Sensor, key, argv[i], &r.Capture.Mode, &r.Capture.Flags) && !FocusOption(r.Capture, key, argv[i])) return Request();
    }
    if (r.BmpPath || r.Nv12Path) r.Capture.Flags |= EPC_CAPTURE_ISP;
    return epc_capture_request_fits(&r.Capture) ? r : Request();
}

inline Request ParseCapture(int argc, const char* const* argv)
{
    static const char* const bayer[] = {"rggb", "bggr", "grbg", "gbrg"};
    const Request usage;
    Request r;
    if (argc < 3 || !SensorName(argv[1], &r.Capture.Sensor) || argv[2][0] == 0) return usage;
    r.What = Verb::Capture;
    // First, because the limits of the exposure depend on it
    for (int i = 2; i + 1 < argc; ++i)
        if (strcmp(argv[i], "--mode") == 0 && !ModeOption(r.Capture.Sensor, argv[i], argv[i + 1], &r.Capture.Mode, &r.Capture.Flags)) return usage;
    const epc_format& format = epc_format_table[epc_profile_of(r.Capture.Sensor, r.Capture.Mode)];
    if (argv[2][0] != '-') r.RawPath = argv[2];
    for (int i = r.RawPath ? 3 : 2; i < argc; ++i) {
        const char* const next = i + 1 < argc ? argv[i + 1] : nullptr;
        if (strcmp(argv[i], "--trace") == 0) r.Trace = true;
        else if (strcmp(argv[i], "--all-bayer") == 0) r.AllBayer = true;
        else if (strcmp(argv[i], "--awb") == 0) r.Awb = true;
        else if (PathFlag(argv[i], &r.Capture.Flags)) {}
        else if (!next) return usage;
        else if (strcmp(argv[i], "--mode") == 0) ++i;
        else if (FocusOption(r.Capture, argv[i], next)) ++i;
        else if (strcmp(argv[i], "--bmp") == 0 && next[0] != '-' && next[0] != 0) { r.BmpPath = next; ++i; }
        else if (strcmp(argv[i], "--skip") == 0 && Value(next, 0, EPC_SKIP_MAX, &r.Capture.Skip)) ++i;
        else if (strcmp(argv[i], "--exposure") == 0 && Value(next, 1, format.ExposureMax, &r.Capture.Exposure)) { r.Capture.Flags |= EPC_CAPTURE_EXPOSURE; ++i; }
        else if (strcmp(argv[i], "--gain") == 0 && Value(next, format.GainMin, format.GainMax, &r.Capture.Gain)) { r.Capture.Flags |= EPC_CAPTURE_GAIN; ++i; }
        else if (strcmp(argv[i], "--bayer") == 0) {
            int k = 0;
            while (k < 4 && strcmp(next, bayer[k]) != 0) ++k;
            if (k == 4) return usage;
            r.Bayer = k;
            ++i;
        } else return usage;
    }
    if (!r.RawPath && !(r.Capture.Flags & EPC_FOCUS_FLAGS)) return usage;
    return ((r.AllBayer || r.Awb) && !r.BmpPath) || !epc_capture_request_fits(&r.Capture) ? usage : r;
}

// Without the program name.
inline Request Parse(int argc, const char* const* argv)
{
    const Request usage;
    Request r;
    if (argc < 1) return usage;
    if (strcmp(argv[0], "ring-test") == 0) return ParseRing(argc, argv);
    if (strcmp(argv[0], "af-cal") == 0 && argc == 2) {
        if (strcmp(argv[1], "all") == 0) r.Sensors = 6;
        else if (SensorName(argv[1], &r.Camera) && r.Camera != EPC_FRONT) r.Sensors = 1u << r.Camera;
        else return usage;
        r.What = Verb::AfCal;
        return r;
    }
    if (strcmp(argv[0], "capture") == 0) return ParseCapture(argc, argv);
    if (strcmp(argv[0], "dma-dry") == 0) return ParseDry(argc, argv, Verb::DmaDry, EPC_CAPTURE_DRY);
    if (strcmp(argv[0], "arm-dry") == 0) return ParseDry(argc, argv, Verb::ArmDry, EPC_CAPTURE_ARM);
    int next = 1;
    if (strcmp(argv[0], "modes") == 0) r.What = Verb::Modes;
    else if (strcmp(argv[0], "diag") == 0) r.What = Verb::Diag;
    else if (strcmp(argv[0], "clock-check") == 0) r.What = Verb::ClockCheck;
    else if (strcmp(argv[0], "rx-check") == 0) r.What = Verb::RxCheck;
    else if (strcmp(argv[0], "tbu-check") == 0) r.What = Verb::TbuCheck;
    else if (strcmp(argv[0], "mmu-check") == 0) r.What = Verb::MmuCheck;
    else if (strcmp(argv[0], "probe") == 0 && argc >= 2) {
        r.What = Verb::Probe;
        if (strcmp(argv[1], "front") == 0) r.Sensors = 1u << EPC_FRONT;
        else if (strcmp(argv[1], "wide") == 0) r.Sensors = 1u << EPC_WIDE;
        else if (strcmp(argv[1], "uw") == 0) r.Sensors = 1u << EPC_UW;
        else if (strcmp(argv[1], "all") == 0) r.Sensors = (1u << EPC_SENSOR_COUNT) - 1;
        else return usage;
        next = 2;
    } else {
        return usage;
    }
    for (; next < argc; ++next) {
        if (r.What == Verb::Diag && strcmp(argv[next], "--tbu-status") == 0) {
            r.TbuStatus = true;
            continue;
        }
        if (r.What == Verb::MmuCheck && strcmp(argv[next], "--test-map") == 0) {
            r.TestMap = true;
            continue;
        }
        if (r.What == Verb::RxCheck && next == 1 && SensorName(argv[next], &r.Camera)) continue;
        if (r.What == Verb::RxCheck && strcmp(argv[next], "--trace") == 0) {
            r.Trace = true;
            continue;
        }
        if (r.What == Verb::RxCheck && next + 1 < argc && ModeOption(r.Camera, argv[next], argv[next + 1], &r.Mode, nullptr)) {
            ++next;
            continue;
        }
        if (r.What != Verb::Probe) return usage;
        if (strcmp(argv[next], "--trace") == 0) r.Trace = true;
        else if (strcmp(argv[next], "--uw-vaf-gpio71") == 0 && (r.Sensors & 1u << EPC_UW) != 0) r.Flags |= EPC_FLAG_UW_VAF71;
        else if (strcmp(argv[next], "--repeat") == 0 && next + 1 < argc && Number(argv[next + 1], 1, EPC_REPEAT_MAX, &r.Repeat)) ++next;
        else return usage;
    }
    return r;
}

inline unsigned FlagsFor(const Request& r, unsigned sensor) { return sensor == EPC_UW ? r.Flags : 0; }

inline const char* StatusText(uint32_t status)
{
    static const char* const texts[] = {
        "OK", "BAD_REQUEST", "CANCELLED", "WRITE_REFUSED", "POWER_PREREQ_FAILED", "PLL_FOREIGN", "PLL_LOCK_TIMEOUT", "RCG_TIMEOUT", "BRANCH_TIMEOUT",
        "CLOCK_BUSY", "BLOCK_SILENT", "PIN_BUSY", "CCI_RESET_TIMEOUT", "CCI_QUEUE", "CCI_NACK", "CCI_ERROR", "CCI_TIMEOUT", "CCI_FIFO", "ID_MISMATCH",
        "TEARDOWN_FAILED", "NOT_RUN", "SENSOR_SETUP", "RECEIVER_RESET", "RX_NO_SOF", "RX_NO_EOF", "RX_NO_DATA", "RX_NO_VFE", "DMA_BLOCKED", "DMA_TIMEOUT",
        "DMA_ERROR", "GUARD_BROKEN", "FRAME_EMPTY", "NOT_QUIET", "BUFFER_BAD", "TBU_OFF",
        "MMU_CLOCK_OFF", "SMMU_NO_PROVIDER", "SMMU_IS_IOMMU", "SMMU_NO_BANK", "SMMU_BUSY", "SMMU_CALL", "SMMU_ADDRESS", "SMMU_STATE", "AF_CAL_INVALID", "RING_SEQUENCE", "RING_STALE",
    };
    static_assert(sizeof(texts) / sizeof(texts[0]) == EPC_STATUS_COUNT, "texts");
    return status < EPC_STATUS_COUNT ? texts[status] : "?";
}

inline const char* StepText(uint32_t step)
{
    static const char* const texts[] = {
        "?", "GCC clock on", "power switch", "PLL0 cold start", "PLL2 cold start", "rate", "branch on", "PLL already runs, left alone", "read versions", "TEARDOWN",
        "sensor power up", "sensor power down", "supply was already on, left alone", "VAF step left out", "CCI reset and timing", "CCI read", "CCI halt and reset",
        "pins back", "FAILED", "HW_CTL active, CLK_OFF expected at idle", "WARNING: CLK_OFF of the crystal did not clear, going on like Linux",
        "CAMCC before the first write", "receiver clocks on", "refgen was off", "sensor mode", "CSIPHY", "CSID", "VFE", "write master 0", "STREAM ON",
        "first frame starts", "frame written", "halt at the end of this frame", "STREAM OFF", "receiver off", "CAMNOC QoS", "translation units on",
        "NOT QUIET: clocks and power switches stay on", "clocks of the translation units on", "write master armed, no picture is sent",
    };
    static_assert(sizeof(texts) / sizeof(texts[0]) == EPC_STEP_COUNT, "texts");
    return step < EPC_STEP_COUNT ? texts[step] : "?";
}

// Failures of the client of qcsmmu.sys name a step instead of a register.
inline bool IsSmmuStatus(uint32_t status) { return status >= EPC_SMMU_NO_PROVIDER && status <= EPC_SMMU_STATE; }

inline const char* SmmuStepText(uint32_t step)
{
    static const char* const texts[] = {
        "nothing", "IoGetDeviceInterfaces", "IoGetDeviceObjectPointer", "IRP_MN_QUERY_INTERFACE", "check of the interface", "GetContextBankConfig", "look at the bank before",
        "VcmCreate", "VcmAssoc", "SetState(TRUE)", "VcmActivate", "VcmReserve", "VcmBack", "VcmGetDevAddr", "look at the bank while mapped",
        "VcmUnBack", "VcmUnreserve", "VcmDeactivate", "SetState(FALSE)", "VcmDisassoc", "VcmFree", "look at the bank afterwards",
    };
    static_assert(sizeof(texts) / sizeof(texts[0]) == EPC_M_COUNT, "texts");
    return step < EPC_M_COUNT ? texts[step] : "?";
}

inline const char* RoleText(uint32_t role)
{
    static const char* const texts[] = {"MCLK", "RESET", "VANA", "VDIG", "VIO", "CUSTOM", "VAF", "SDA", "SCL"};
    static_assert(sizeof(texts) / sizeof(texts[0]) == EPC_ROLE_COUNT, "texts");
    return role < EPC_ROLE_COUNT ? texts[role] : "?";
}

inline void AddressName(uint32_t address, char (&out)[48]);

inline void StepLine(uint32_t step, uint32_t value, char (&out)[96])
{
    switch (step) {
    case EPC_S_RCG: snprintf(out, sizeof(out), "%s: %s", StepText(step), value < EPC_RCG_COUNT ? epc_rcg_table[value].Name :
             value - EPC_RCG_COUNT < EPC_FAST_RCG_COUNT ? epc_fast_rcg_table[value - EPC_RCG_COUNT].Rcg.Name : "?"); break;
    case EPC_S_BRANCH: snprintf(out, sizeof(out), "%s: %s", StepText(step), value < EPC_BR_COUNT ? epc_branch_table[value].Name : "?"); break;
    case EPC_S_FAILED: snprintf(out, sizeof(out), "%s: %s", StepText(step), StatusText(value)); break;
    case EPC_S_GDSC_UP: {
        char name[48];
        AddressName(value, name);
        snprintf(out, sizeof(out), "%s: %s", StepText(step), name);
        break;
    }
    case EPC_S_HW_GATED: case EPC_S_XO_NOT_SEEN: snprintf(out, sizeof(out), "%s: 0x%08X", StepText(step), value); break;
    case EPC_S_RAIL_HELD: case EPC_S_VAF_SKIPPED: snprintf(out, sizeof(out), "%s: GPIO%u", StepText(step), value); break;
    default: snprintf(out, sizeof(out), "%s", StepText(step)); break;
    }
}

inline void AddressName(uint32_t address, char (&out)[48])
{
    for (const epc_register& r : epc_gcc_table)
        if (r.Offset == address) { snprintf(out, sizeof(out), "%s", r.Name); return; }
    for (const epc_register& r : epc_vote_table)
        if (r.Offset == address) { snprintf(out, sizeof(out), "%s", r.Name); return; }
    for (const epc_register& r : epc_mmu_clk_table)
        if (r.Offset == address) { snprintf(out, sizeof(out), "%s", r.Name); return; }
    for (const epc_register& r : epc_camcc_table)
        if (EPC_CC(r.Offset) == address) { snprintf(out, sizeof(out), "%s", r.Name); return; }
    for (const epc_gpio& g : epc_tlmm_table) {
        if (EPC_TLMM_CTL(g.Gpio) == address) { snprintf(out, sizeof(out), "GPIO%u CTL (%s)", g.Gpio, g.Name); return; }
        if (EPC_TLMM_IO(g.Gpio) == address) { snprintf(out, sizeof(out), "GPIO%u IO (%s)", g.Gpio, g.Name); return; }
    }
    if (address >= EPC_CPAS_PHYS && address < EPC_CPAS_PHYS + EPC_PAGE) { snprintf(out, sizeof(out), "CPAS+0x%03X", address - EPC_CPAS_PHYS); return; }
    for (unsigned n = 0; n < 2; ++n) {
        if (address < EPC_CCI_PHYS(n) || address >= EPC_CCI_PHYS(n) + EPC_PAGE) continue;
        static const struct { uint32_t Offset; const char* Name; } names[] = {
            {0, "VERSION"}, {EPC_CCI_RESET, "RESET"}, {EPC_CCI_START, "START"}, {EPC_CCI_HALT, "HALT"}, {EPC_CCI_IRQ_APPLY, "IRQ_APPLY"},
            {EPC_CCI_IRQ_MASK0, "IRQ_MASK0"}, {EPC_CCI_IRQ_CLEAR0, "IRQ_CLEAR0"}, {EPC_CCI_IRQ_STATUS0, "IRQ_STATUS0"},
            {EPC_CCI_IRQ_MASK1, "IRQ_MASK1"}, {EPC_CCI_IRQ_CLEAR1, "IRQ_CLEAR1"}, {EPC_CCI_IRQ_STATUS1, "IRQ_STATUS1"},
        };
        const uint32_t offset = address - EPC_CCI_PHYS(n);
        for (const auto& name : names)
            if (name.Offset == offset) { snprintf(out, sizeof(out), "CCI%u %s", n, name.Name); return; }
        for (unsigned m = 0; m < 2; ++m) {
            if (offset == EPC_CCI_QUEUE(m, 1) + EPC_CCI_Q_LOAD) { snprintf(out, sizeof(out), "CCI%u master %u queue 1 LOAD", n, m); return; }
            if (offset == EPC_CCI_QUEUE(m, 1) + EPC_CCI_Q_EXEC) { snprintf(out, sizeof(out), "CCI%u master %u queue 1 EXEC", n, m); return; }
            if (offset == EPC_CCI_QUEUE(m, 1) + EPC_CCI_Q_COUNT) { snprintf(out, sizeof(out), "CCI%u master %u queue 1 COUNT", n, m); return; }
            if (offset == EPC_CCI_MASTER(m) + EPC_CCI_M_FIFO) { snprintf(out, sizeof(out), "CCI%u master %u FIFO", n, m); return; }
            if (offset == EPC_CCI_MASTER(m) + EPC_CCI_M_LEVEL) { snprintf(out, sizeof(out), "CCI%u master %u FIFO level", n, m); return; }
        }
        snprintf(out, sizeof(out), "CCI%u+0x%03X", n, offset);
        return;
    }
    static const struct { uint32_t Base, Size; const char* Name; } blocks[] = {
        {EPC_CSID_PHYS, 0x1000, "CSID"}, {EPC_VFE_PHYS, 0x4000, "VFE"}, {EPC_PHY_PHYS(0), EPC_PHY_SIZE, "CSIPHY0"}, {EPC_PHY_PHYS(2), EPC_PHY_SIZE, "CSIPHY2"},
        {EPC_PHY_PHYS(3), EPC_PHY_SIZE, "CSIPHY3"}, {EPC_CAMNOC_PHYS, EPC_CAMNOC_SIZE, "CAMNOC"},
        {EPC_REFGEN_PHYS, EPC_PAGE, "refgen"}, {EPC_SMMU_PHYS, EPC_SMMU_SIZE, "SMMU"},
    };
    for (const auto& b : blocks)
        if (address >= b.Base && address - b.Base < b.Size) { snprintf(out, sizeof(out), "%s+0x%04X", b.Name, address - b.Base); return; }
    snprintf(out, sizeof(out), "0x%08X", address);
}

inline void PinText(uint32_t ctl, uint32_t io, char (&out)[80])
{
    static const char* const pulls[] = {"no pull", "pull-down", "keeper", "pull-up"};
    const unsigned function = (ctl & EPC_CTL_FUNC) >> 2;
    snprintf(out, sizeof(out), "func %u, %s, %u mA, OE %u, out %u, in %u", function, pulls[ctl & EPC_CTL_PULL], 2 * (((ctl & EPC_CTL_DRIVE) >> 6) + 1),
             (ctl & EPC_CTL_OE) != 0 ? 1u : 0u, (io & EPC_IO_OUT) != 0 ? 1u : 0u, (io & EPC_IO_IN) != 0 ? 1u : 0u);
}

inline const char* StageText(uint32_t stage)
{
    static const char* const texts[] = {"BANK_NOT_READ", "STAGE1_ACTIVE", "STAGE1_DISABLED_BYPASS", "STAGE1_ACTIVE_NESTED", "STAGE1_DISABLED_NESTED",
                                        "STAGE2_ACTIVE", "STAGE2_DISABLED_BYPASS", "STAGE2_FAULT"};
    return stage < 8 ? texts[stage] : "?";
}

inline const char* BankTypeText(uint32_t cbar)
{
    static const char* const texts[] = {"S2", "S1_BYPASS_S2", "S1_FAULT_S2", "NESTED"};
    return texts[cbar >> 16 & 3];
}

inline const char* PowerText(uint32_t gdsc)
{
    if (gdsc == 0xFFFFFFFF) return "no answer";
    if ((gdsc & EPC_GDSC_PWR_ON) == 0) return (gdsc & EPC_GDSC_SW_COLLAPSE) != 0 ? "OFF" : "OFF although it is wanted on";
    return (gdsc & EPC_GDSC_SW_COLLAPSE) != 0 ? "on, but only through somebody else's vote" : "on";
}

// As qcpep7325.sys decides it: bit 0 is the vote, none of the bits 31, 30, 28 means that the clock runs.
inline const char* VoteText(uint32_t cbcr)
{
    const bool vote = (cbcr & EPC_CLK_ENABLE) != 0;
    if (cbcr == 0xFFFFFFFF) return "no answer";
    if ((cbcr & EPC_MMU_CLK_NOT_ON) == 0) return vote ? "voted, runs" : "NOT voted here, runs";
    return vote ? "voted, but does NOT run" : "NOT voted, does NOT run";
}

inline void RateText(uint32_t cmd, uint32_t cfg, char (&out)[80])
{
    const unsigned half = (cfg & 0x1F) == 0 ? 2 : (cfg & 0x1F) + 1;             // twice the divider
    snprintf(out, sizeof(out), "source %u, divided by %u.%u, root %s%s", cfg >> 8 & 7, half / 2, half % 2 * 5, (cmd & EPC_RCG_ROOT_OFF) != 0 ? "OFF" : "on",
             (cmd & EPC_RCG_UPDATE) != 0 ? ", update pending" : "");
}

inline std::string HexBytes(const uint8_t* bytes, size_t count)
{
    std::string text;
    for (size_t i = 0; i < count; ++i) {
        char one[4];
        snprintf(one, sizeof(one), "%02X", bytes[i]);
        text += (i == 0 ? "" : i % 16 == 0 ? "  " : " ") + std::string(one);
    }
    return text;
}

// Where in the buffer of a capture
inline const char* PlaceText(uint32_t offset, uint32_t profile = EPC_FRONT)
{
    epc_layout layout;
    epc_layout_of(profile, 0, &layout);
    return offset < EPC_HEADER_SIZE ? "header page" : offset < EPC_FRAME_OFFSET ? "head guard" : offset < EPC_FRAME_OFFSET + layout.Room ? "frame" : "tail guard";
}

inline std::string ModeLine(uint32_t profile)
{
    static const char* const names[] = {"front", "wide", "uw"};
    const epc_mode_info& m = epc_mode_table[profile];
    const epc_format& f = epc_format_table[profile];
    epc_layout one, ring;
    epc_layout_of(profile, 0, &one);
    epc_layout_of(profile, 1, &ring);
    char line[200];
    snprintf(line, sizeof(line), "%-5s %u%s  %4u x %4u  %6.2f fps  %s  settle %2u  %7.1f Mpixel/s  %8u bytes  IFE %u MHz  capture %5.1f MiB  ring %s", names[m.Sensor], m.Stock,
             profile < EPC_SENSOR_COUNT ? "*" : " ", f.Width, f.Height, 1e6 / m.FrameUs, m.Sensor == EPC_WIDE ? "C-PHY 3 trios" : "D-PHY 4 lanes", m.Settle, m.PixelClock / 1e6,
             epc_raw_pitch(profile) * f.Height, epc_profile_fast(profile) ? 600u : 400u, one.Size / 1048576.0,
             ring.Size > EPC_POOL_LIMIT ? "no: too large" : "yes");
    return line;
}

// CLK_OFF of a clock with HW_CTL is set whenever nobody uses the bus.
inline const char* GateText(uint32_t cbcr)
{
    const bool enabled = (cbcr & EPC_CLK_ENABLE) != 0;
    if ((cbcr & EPC_CLK_OFF) == 0) return enabled ? "running" : "running, not enabled by software";
    if (!enabled) return "off";
    return (cbcr & EPC_CLK_HW_CTL) != 0 ? "enabled, gated by hardware while idle" : "enabled but OFF";
}

inline void DmaVerdict(const epc_smmu& s, char (&out)[48])
{
    switch (s.Verdict) {
    case EPC_DMA_BYPASS: snprintf(out, sizeof(out), "BYPASS"); break;
    case EPC_DMA_TRANSLATE: snprintf(out, sizeof(out), "TRANSLATE_CB%u (%s)", s.VerdictBank, StageText(s.VerdictStage)); break;
    case EPC_DMA_FAULT: snprintf(out, sizeof(out), "FAULT"); break;
    case EPC_DMA_UNMAPPED: snprintf(out, sizeof(out), "UNMAPPED_DEFAULT_USFCFG=%u", s.Usfcfg); break;
    case EPC_DMA_MIXED: snprintf(out, sizeof(out), "MIXED"); break;
    case EPC_DMA_SMMU_OFF: snprintf(out, sizeof(out), "SMMU_CLIENTPD (whole SMMU in bypass)"); break;
    default: snprintf(out, sizeof(out), "UNKNOWN"); break;
    }
}

inline const char* DmaMeaning(const epc_smmu& s)
{
    switch (s.Verdict) {
    case EPC_DMA_BYPASS: case EPC_DMA_SMMU_OFF: return "device addresses are physical addresses; stage 2b still needs buffers below 4 GiB and guard pages";
    case EPC_DMA_TRANSLATE:
        switch (s.VerdictStage) {
        case EPC_STAGE1_DISABLED_BYPASS: case EPC_STAGE2_DISABLED_BYPASS:
            return "the bank does not translate: device addresses should be physical addresses, as long as its owner leaves it like that";
        case EPC_STAGE1_DISABLED_NESTED: return "stage 1 is off, but a stage 2 bank follows: that one decides";
        case EPC_STAGE2_FAULT: return "DMA is refused by stage 2; keep the write master off";
        default: return "the bank translates; stage 2b must map its buffers through the owner of that bank";
        }
    case EPC_DMA_FAULT: return "DMA is refused; stage 2b needs a mapping first, keep the write master off";
    case EPC_DMA_UNMAPPED:
        return s.Usfcfg != 0 ? "streams without a mapping fault; stage 2b needs a mapping first, keep the write master off"
                             : "streams without a mapping pass untranslated, as far as these registers tell";
    case EPC_DMA_MIXED: return "the IFE streams differ, see the table; choose the IFE by its stream";
    default: return "no statement possible, keep the write master off";
    }
}

inline const char* TypeText(uint32_t type)
{
    static const char* const texts[] = {"TRANSLATE", "BYPASS", "FAULT", "RESERVED", "UNMAPPED"};
    return type < 5 ? texts[type] : "?";
}

struct BitText { uint32_t Bits; const char* Text; };
inline constexpr BitText kRxBits[] = {
    {0x10, "lane0-start"}, {0x20, "lane1-start"}, {0x40, "lane2-start"}, {0x80, "lane3-start"}, {0x01, "lane0-end"}, {0x02, "lane1-end"}, {0x04, "lane2-end"},
    {0x08, "lane3-end"}, {1u << 14, "header-corrected"}, {0xFu << 15, "LANE-OVERFLOW"}, {1u << 19, "WRONG-CHECKSUM"}, {1u << 20, "BROKEN-HEADER"},
    {1u << 21, "MAPPED-VC-DT"}, {1u << 22, "other-data-types (harmless)"}, {1u << 23, "UNDERFLOW"}, {1u << 24, "UNBOUNDED-FRAME"},
};
inline constexpr BitText kRdiBits[] = {{EPC_RDI_IRQ_SOF, "start"}, {EPC_RDI_IRQ_EOF, "end"}, {EPC_RDI_IRQ_OVERFLOW, "OVERFLOW"}, {1u << 13, "PIXEL-COUNT"}, {1u << 14, "LINE-COUNT"}};
inline constexpr BitText kVfeBits[] = {{EPC_VFE_RDI0_SOF, "RDI0-start"}, {EPC_VFE_RDI0_UPDATE, "RDI0-update"}, {EPC_VFE_BUS_WRITE, "bus"}};

// photo.bmp -> photo_rggb.bmp
inline std::string BayerPath(const std::string& path, const char* name)
{
    const size_t slash = path.find_last_of("\\/"), dot = path.rfind('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return path + "_" + name;
    return path.substr(0, dot) + "_" + name + path.substr(dot);
}

// What to look at if a probe fails.
inline const char* Hint(uint32_t status)
{
    switch (status) {
    case EPC_POWER_PREREQ_FAILED: return "no power or clock for the camera block: CX/MX votes, GCC and GDSC readback; this says nothing about the sensor";
    case EPC_PLL_LOCK_TIMEOUT: return "the PLL does not lock: probably the MX/CX voltage is too low without a vote";
    case EPC_PLL_FOREIGN: case EPC_CLOCK_BUSY: return "somebody else uses this clock; nothing was changed";
    case EPC_PIN_BUSY: return "a pin is muxed to another peripheral; nothing was switched";
    case EPC_CCI_NACK: return "the controller works and nobody answers: check the pin table (supplies, SDA, SCL), then try the next sensor";
    case EPC_CCI_TIMEOUT: return "no end of the transfer: SDA or SCL held low, or no CCI clock; see 'in' of SDA and SCL";
    case EPC_ID_MISMATCH: return "0xFFFF or 0x0000: reset, VIO or MCLK; anything else: another module";
    case EPC_SENSOR_SETUP: return "the sensor did not take the mode: see the register that was read back";
    case EPC_RECEIVER_RESET: return "a receiver block does not finish its reset: one of its clocks is missing";
    case EPC_RX_NO_SOF: return "nothing arrives at the CSID: look at the packets and the start bits of the lanes in RX, then at the PHY";
    case EPC_RX_NO_EOF: return "frames start but do not end: transmission errors, or the wrong number of lanes";
    case EPC_RX_NO_VFE: return "the CSID sees frames, the VFE does not: VFE clock or register update";
    case EPC_FRAME_EMPTY: return "the frame was not written to its end, or every pixel has the same value";
    case EPC_DMA_BLOCKED: return "the state of the SMMU does not fit the address of the buffer; no picture was sent to the write master";
    case EPC_DMA_TIMEOUT: return "frames arrive, but the write master does not finish one: AXI clocks, CAMNOC, its configuration";
    case EPC_DMA_ERROR: return "the frame may have holes; try --camnoc-qos";
    case EPC_GUARD_BROKEN: return "the hardware wrote outside of the frame. Restart the phone before anything else";
    case EPC_NOT_QUIET: return "no proof that the hardware has stopped writing. Buffer, clocks and power stay as they are. Restart the phone";
    case EPC_MMU_CLOCK_OFF: return "the vote for a clock of the translation units has no effect; no DMA was started";
    case EPC_SMMU_NO_PROVIDER: return "qcsmmu7325.sys does not hand out the interface that EpiCam knows. Nothing was changed";
    case EPC_SMMU_IS_IOMMU: return "qciommu.sys owns the SMMU here. EpiCam cannot map through it. Nothing was changed";
    case EPC_SMMU_NO_BANK: return "qcsmmu7325.sys has no usable bank 19 for the camera. Nothing was changed";
    case EPC_SMMU_BUSY: return "bank 19 translates already: another driver uses it. Close every camera app; nothing was changed";
    case EPC_SMMU_CALL: return "a call to qcsmmu7325.sys failed at this step; no camera DMA was started because of it";
    case EPC_SMMU_ADDRESS: return "the device address is outside of 32 bits or not on a page; no DMA was started";
    case EPC_AF_CAL_INVALID: return "EEPROM endpoints are inconsistent or out of range";
    case EPC_RING_SEQUENCE: return "unexpected SOF, update or completion";
    case EPC_RING_STALE: return "consecutive frame samples are identical";
    case EPC_SMMU_STATE: return "the registers of bank 19 do not show the expected state at this step";
    case EPC_TBU_OFF: return "a translation unit on the way to memory has no power. No DMA was started, because that can hang the phone: use --enable-tbu";
    default: return "";
    }
}

} // namespace epi::cam::cli
