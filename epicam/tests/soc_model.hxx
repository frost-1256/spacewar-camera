// SPDX-License-Identifier: MIT
//
// Model of the SM7325 blocks that EpiCam touches. It ends the test where the chip would crash or misbehave: access
// to a gated block, a PLL that is reconfigured or cut off while something runs from it, a glitch on a supply.
// All numbers are written down here once more, independent of src/core.
#pragma once
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <vector>
#include "check.hxx"

struct Event { uint64_t Time; int What; int Level; };       // What: GPIO, or kMclk + n, Level: 0, 1, or kFloat
constexpr int kFloat = -1, kMclk = 1000;
struct SensorWrite { uint32_t Address, Value, Bytes; };
struct Access { uint64_t Time; uint32_t Address, Value; };

struct RcgModel { uint32_t Base; int Source; uint32_t Cfg = 0, M = 0, N = 0, D = 0; bool Pending = false; std::vector<uint32_t> Branches; };
struct CciModel {
    std::map<uint32_t, uint32_t> R;
    uint32_t Status0 = 0, Status1 = 0;
    std::vector<uint32_t> Queue[2];                         // queue 1 of each master
    std::vector<uint32_t> WriteQueue[2];                    // queue 0 of each master
    std::vector<uint32_t> Fifo[2];
    uint64_t DoneAt = 0; uint32_t DoneBits = 0;
    bool FullResetArmed = false;
    int Resets = 0, MasterResets = 0, Halts = 0, Starts = 0;
    std::vector<uint32_t> Sent;                             // words of the last start
    uint32_t LastStart = 0;
};

struct CcRegisters {
    std::vector<uint32_t> V = std::vector<uint32_t>(0x4000);
    uint32_t& operator[](uint32_t o) { CHECK(o < 0x10000 && o % 4 == 0); return V[o / 4]; }
    uint32_t at(uint32_t o) const { CHECK(o < 0x10000 && o % 4 == 0); return V[o / 4]; }
};

// The three cameras: 0 front, 1 wide, 2 ultrawide
struct CameraModel {
    uint32_t Phy, PhyClock, TimerClock, Timer;              // Timer: index in Soc::Rcg
    uint32_t RxCfg0, Lines, LineBytes, Settle;
    std::vector<std::pair<uint32_t, uint32_t>> Mode;        // bytes that the sensor must hold when it streams
    uint32_t InitWrites, ModeWrites;
};
inline const CameraModel kCameras[3] = {
    {0x0ACE0000, 0xE0C8, 0xE0C4, 8, 0x00032103, 1728, 2880, 0x15,
     {{0x0342, 0x0A}, {0x0343, 0}, {0x0340, 6}, {0x0341, 0xFE}, {0x034C, 9}, {0x034D, 0}, {0x034E, 6}, {0x034F, 0xC0}, {0x0112, 0xA}, {0x0114, 3}, {0x0136, 0x13}, {0xB048, 1}, {0x3F15, 0}}, 54, 58},
    {0x0ACE6000, 0xE138, 0xE134, 12, 0x01302102, 1152, 2560, 0x1A,
     {{0x0342, 0x67}, {0x0343, 0x50}, {0x0340, 8}, {0x0341, 0x50}, {0x034C, 8}, {0x034D, 0}, {0x034E, 4}, {0x034F, 0x80}, {0x0112, 0xA}, {0x0114, 2}}, 737, 128},
    {0x0ACE4000, 0xE110, 0xE10C, 11, 0x00232103, 1536, 2540, 0x1B,
     {{0x0342, 0x12}, {0x0343, 0xB0}, {0x0340, 0x10}, {0x0341, 0x38}, {0x034C, 7}, {0x034D, 0xF0}, {0x034E, 6}, {0x034F, 0}, {0x0114, 3}, {0x0115, 1}, {0x011A, 0}, {0x011B, 1}}, 35, 277},
};

// The other modes: what the sensor must hold, the size of a frame with filled lines, and from one slot to the next
struct ModeModel { int Camera; uint32_t Stock, Width, Lines, Settle, LineLength, FrameLength, Writes, Period, Pitch, Room; bool Fast; };
inline const ModeModel kModes[] = {
    {0, 2, 2304, 1296, 0x15, 2560, 1360, 58, 33311, 2880, 0x390000, false},
    {0, 0, 4608, 3456, 0x11, 5120, 3512, 58, 33333, 5760, 0x1300000, true},
    {1, 5, 3840, 2160, 0x1A, 31232, 2276, 128, 33223, 4800, 0x9F0000, false},
    {1, 1, 4096, 3072, 0x1A, 15616, 3180, 128, 33223, 5120, 0xF00000, true},
    {1, 4, 4096, 2304, 0x1A, 15616, 3736, 128, 16611, 5120, 0xB40000, true},
    {1, 6, 2048, 1152, 0x1A, 8816, 3320, 128, 8333, 2560, 0x2D0000, true},
    {1, 0, 8192, 6144, 0x21, 11552, 6314, 124, 41667, 10240, 0x3C00000, true},
    {2, 2, 4080, 2296, 0x1B, 6016, 3092, 277, 33333, 5104, 0xB30000, true},
    {2, 1, 4080, 3072, 0x1B, 5888, 3156, 277, 33333, 5104, 0xF00000, true},
    {2, 3, 3840, 2160, 0x1A, 4096, 2274, 277, 16664, 4800, 0x9F0000, true},
    {2, 0, 8160, 6144, 0x1B, 8688, 6400, 277, 66667, 10208, 0x3BD0000, true},
};

struct Soc {
    int Camera = 0;                                         // the only one that may be set up and stream
    const ModeModel* Mode = nullptr;                        // instead of the default mode of the camera
    bool Axi400 = false;
    CameraModel Other;
    const CameraModel& Cam() const { return Mode ? Other : kCameras[Camera]; }
    void Use(const ModeModel& m)
    {
        Mode = &m;
        Camera = m.Camera;
        Other = kCameras[Camera];
        Other.Lines = m.Lines;
        Other.LineBytes = m.Width / 4 * 5;
        Other.Settle = m.Settle;
        Other.ModeWrites = m.Writes;
        const uint32_t pairs[][2] = {{0x0342, m.LineLength}, {0x0340, m.FrameLength}, {0x034C, m.Width}, {0x034E, m.Lines}};
        Other.Mode.clear();
        for (const auto& p : pairs) { Other.Mode.push_back({p[0], p[1] >> 8}); Other.Mode.push_back({p[0] + 1, p[1] & 255}); }
        Stride = m.Pitch;
    }
    bool Fast() const { return Mode && Mode->Fast; }
    uint32_t SlotRoom() const { return Mode ? Mode->Room : 0x500000; }
    uint32_t SlotStride() const { return SlotRoom() + 0x20000; }
    uint64_t Now = 1000000;
    std::map<uint32_t, uint32_t> Gcc, Tlmm, Smmu;           // by offset
    CcRegisters Cc;
    std::vector<Access> Writes;
    std::vector<Event> Events;
    uint32_t Reads = 0, CamccReads = 0, BlockReads = 0;
    RcgModel Rcg[13] = {{0x7058, 2}, {0xC0E0, 2}, {0xC0FC, 2}, {0xE000, 5}, {0xE038, 5}, {0xE054, 5}, {0xC124, 2}, {0xA064, 2}, {0xE0AC, 2}, {0xC004, 3}, {0xC020, 2}, {0xE0F4, 2}, {0xE11C, 2}};
    CciModel Cci[2];
    uint64_t GdscAt = 0, Pll0At = 0, Pll2At = 0, BypassAt = 0;
    bool Pcal = false, Pll0Calibrating = false;

    // Power switches of the translation units: HF0, SF0, HF1, MDP0
    std::map<uint32_t, uint32_t> Votes = {{0x50, 0x0022F001}, {0x54, 0x0022F001}, {0x58, 0x0022F001}, {0x78, 0x0022F000}, {0x68, 0x0022F000}};
    uint32_t VoteOthers = 0, FailVote = 0, IgnoreVote = 0;  // VoteOthers: offset that somebody else keeps on
    uint64_t VoteAt = 0;
    bool VotesAllowed = false, Ife0Allowed = false;
    bool TbuOn(uint32_t o) { return ((Votes[o] & 1) == 0 && FailVote != o && Now >= VoteAt) || VoteOthers == o; }

    // Clocks of the translation units, in the same page: SF0, HF0, HF1, all, TCU
    std::map<uint32_t, uint32_t> MmuClk = {{0x14, 0x100}, {0x18, 0x200}, {0x1C, 0x300}, {0x28, 0x400}, {0x2C, 0x500}};
    uint32_t MmuClkOthers = 0, FailMmuClk = 0;              // offsets: somebody on another processor votes for it; it never starts
    std::map<uint32_t, uint64_t> MmuClkAt;
    bool MmuClksAllowed = false, NeedMmuClks = false;       // NeedMmuClks: a frame hangs the phone without them
    bool MmuClkOn(uint32_t o) { return ((MmuClk[o] & 1) != 0 && FailMmuClk != o && Now >= MmuClkAt[o]) || MmuClkOthers == o; }

    // Receiver
    std::map<uint32_t, uint32_t> Phy, Csid, Vfe, Camnoc, Sensor;
    uint32_t Refgen = 0x10001;
    std::vector<Access> PhyWrites;
    std::vector<SensorWrite> SensorWrites;
    std::vector<uint64_t> SensorTimes;                      // when each of them was started
    bool ReceiverAllowed = false;                           // queue 0, PHY, CSID, VFE: never in stage 2a
    bool CaptureAllowed = false;                            // write master
    bool Streaming = false, Active = false, Halted = true, Updated = false, Wm = false;
    uint64_t NextSof = 0, FrameEnd = 0, CsidDoneAt = 0, VfeDoneAt = 0, WmDoneAt = 0, FrameTime = 0, DoneDelay = 0;
    uint64_t RupAt = 0;
    unsigned RupDelay = 0;
    uint32_t PostHaltIrq = 0, HideRdi = 0;
    bool Late = false;                                      // the driver may miss a frame: without a new address the old slot is used again
    bool Ring = false, SuppressRup = false, RepeatPixels = false;
    bool Updating = true;                                   // this frame took a new address
    uint32_t Repeats = 0, Latched = 0, Pending = 0, EepromReads = 0, LensNack = 0;
    uint32_t QscReads=0, QscWrites=0, QscFault=0;
    static uint8_t FactoryByte(uint32_t i) { return static_cast<uint8_t>(i*19+i/256+13); }
    uint32_t Eeprom[4] = {0x345, 0x123, 0x345, 0x123};
    std::vector<uint32_t> Lens, LatchedFrames;
    std::vector<uint64_t> LensTimes;
    uint32_t Frames = 0, Written = 0, Packets = 0, LastFrame = 0;          // Frames: sent by the sensor
    uint8_t* DmaHost = nullptr;
    uint32_t DmaPhysical = 0, DmaSize = 0;                 // the address as the write master sees it
    bool DmaTranslated = false;                             // that address only exists in the bank of the camera
    bool ArmOnly = false;                                   // arm-dry: no sensor, no open input
    uint32_t ArmBusError = 0;                               // the write master complains as soon as it runs
    bool FailPhyLink = false, FailVfe = false, FailVfeReset = false, FailCsidReset = false, NoHalt = false, NoDone = false, LostEnd = false, FailWrite = false, Constant = false;
    bool FailIfe0 = false;
    bool FillWritten = true;                                // Stride: bytes from line to line, 0: no gaps; are the gaps written?
    bool NoMeasure = false, FailVfeResetLater = false;
    uint32_t HeaderBytes = 16, StrayAt = 0;                 // what goes to the header address with each frame; a write elsewhere in the buffer
    uint32_t Overrun = 0, Underrun = 0, Stride = 0, VfeError = 0, BusError = 0, IgnoreSensor = 0, NackWriteAt = 0, VfeVersion = 0x10060000, CsidVersion = 0x10070000;
    std::function<void()> OnFrame;                          // after each frame that was written

    // Faults
    bool WritesForbidden = false, FailGdsc = false, FailGdscOff = false, FailPll0 = false, FailPll2 = false, FailCciReset = false, Hang = false, FailLoad = false;
    uint32_t FailBranch = 0, StuckOn = 0, FailRcg = 0, FailGcc = 0, IgnoreGcc = 0;
    bool XoStatusStuck = false, CamccDead = false;
    bool StuckLate = false;
    uint32_t ErrorBits = 0, Words = 1, CciVersion = 0x10020008;
    int SensorsPresent = 7;
    uint32_t Ids[3] = {0x0471, 0x0766, 0x38E1};
    int CancelAt = 0, CancelCalls = 0;                      // from the n-th question on

    Soc()
    {
        Gcc = {{0x04, 0}, {0x10, 0x80000002}, {0x1C, 0x80000002}, {0x28, 0}, {0x0C, 0x80000002}, {0x18, 0}, {0x1004, 0x8000000B}, {0x101C, 1}};
        Cc[0xC194] = 0x0022F001;                            // collapsed, with wait counts that must survive
        Cc[0xC1BC] = 1;
        Cc[0xA004] = 0x0022F001;                            // IFE 0
        Rcg[0].Branches = {0xC11C, 0xC1A0, 0xC0D8};
        Rcg[6].Branches = {0xC140};
        Rcg[7].Branches = {0xE0C8, 0xC040, 0xE110, 0xE138};
        Rcg[11].Branches = {0xE10C};
        Rcg[12].Branches = {0xE134};
        Rcg[8].Branches = {0xE0C4};
        Rcg[9].Branches = {0xC01C};
        Rcg[10].Branches = {0xC038};
        for (uint32_t o : {0x3630, 0x3634, 0x3638, 0x3640, 0x3648}) Camnoc[o] = 0x11110000 + o;
        Rcg[1].Branches = {0xC0F8};
        Rcg[2].Branches = {0xC114};
        Rcg[3].Branches = {0xE018};
        Rcg[4].Branches = {0xE050};
        Rcg[5].Branches = {0xE06C};
        for (uint32_t gpio : {20, 35, 43, 49, 50, 64, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 96, 108}) {
            Tlmm[gpio * 0x1000] = 0x00000881;               // GPIO input, pull-down, 6 mA, and a bit that is not ours
            Tlmm[gpio * 0x1000 + 4] = 0;
        }
        Tlmm[49 * 0x1000 + 4] = 2;                          // an old latch, output off: must never reach the pin
    }

    // As version 1.0.0.1 found the phone: hardware gates the bus clock, the shared VIO is on, the CCI lines are high.
    void Phone()
    {
        Gcc[0x04] = 0x0000000A;
        Gcc[0x10] = Gcc[0x1C] = 0x00000220;
        Tlmm[49 * 0x1000] = 0x203;
        Tlmm[49 * 0x1000 + 4] = 2;
        for (uint32_t gpio : {50u, 79u}) Tlmm[gpio * 0x1000] = 0x3;
        const uint32_t smmu[][2] = {{0, 0x00200402}, {0x20, 0x4C017E4B}, {0x24, 0x6000003D}, {0x800 + 4 * 19, 0x84E00800}, {0xC00 + 4 * 19, 0x13},
                                    {0x1000 + 4 * 19, 0x00010000}, {0x1800 + 4 * 19, 1}, {0x93000, 0x01B3E316}, {0x93058, 0x400}};
        for (const auto& r : smmu) Smmu[r[0]] = r[1];
    }

    // ---- clocks ----
    // CLK_OFF of a clock with HW_CTL is set between two accesses, so always when software looks.
    uint32_t ReadGcc(uint32_t o) { return Off(GccOn(o) && (Gcc[o] & 2) == 0 && !(o == 0x28 && XoStatusStuck), Gcc[o]); }
    static uint32_t Off(bool running, uint32_t v) { return running ? v & 0x7FFFFFFF : v | 0x80000000; }
    bool GccOn(uint32_t o) { return ((Gcc[o] & 1) != 0 && FailGcc != o) || StuckOn == o; }
    bool GdscClkOn() { return (Cc[0xC1BC] & 1) != 0; }
    bool Powered() { return ((Cc[0xC194] & 1) == 0 && GdscClkOn() && GccOn(0x28) && !FailGdsc && Now >= GdscAt) || FailGdscOff; }
    uint32_t Pll0Mode() const { return Cc.at(0); }
    bool Pll0Locked() { return (Cc[0x38] & 1) != 0 && (Cc[0] & 4) != 0 && !FailPll0 && Now >= Pll0At; }
    bool Pll2Locked() { return (Cc[0x2028] & 1) != 0 && (Cc[0x2000] & 6) == 6 && !FailPll2 && Now >= Pll2At; }
    bool Pll0Out() { return Pll0Locked() && !Pll0Calibrating && (Cc[0] & 1) != 0 && (Cc[0xC] & 0xF07) == 0x107; }
    bool Pll2Out() { return Pll2Locked() && (Cc[0x2000] & 1) != 0 && (Cc[0x200C] & 0xF) == 0xF; }
    bool SourceOn(uint32_t cfg)
    {
        const uint32_t s = cfg >> 8 & 7;
        return s == 0 || ((s == 1 || s == 2) && Pll0Out()) || (s == 3 && Pll0Out() && (Cc[0xC] & 0xF000) == 0x3000) || (s == 5 && Pll2Out());
    }
    RcgModel* RcgAt(uint32_t o) { for (auto& r : Rcg) if (o >= r.Base && o <= r.Base + 0x10) return &r; return nullptr; }
    RcgModel* RcgOfBranch(uint32_t o) { for (auto& r : Rcg) for (uint32_t b : r.Branches) if (b == o) return &r; return nullptr; }
    static bool XoBranch(uint32_t o) { return o == 0xC148 || o == 0xC0D0; }                        // no RCG of ours
    bool IsBranch(uint32_t o) { return XoBranch(o) || RcgOfBranch(o); }
    bool BranchOn(uint32_t o) { return ((Cc[o] & 1) != 0 && Powered() && FailBranch != o && (XoBranch(o) || SourceOn(RcgOfBranch(o)->Cfg))) || StuckOn == o; }
    bool RootOn(const RcgModel& r)
    {
        bool on = (Cc[r.Base] & 2) != 0;
        for (uint32_t b : r.Branches) on = on || (Cc[b] & 1) != 0;
        return on && SourceOn(r.Cfg);
    }
    bool UsedBy(uint32_t source)
    {
        for (auto& r : Rcg) if (((r.Cfg >> 8 & 7) == source || (source == 2 && ((r.Cfg >> 8 & 7) == 1 || (r.Cfg >> 8 & 7) == 3))) && RootOn(r)) return true;
        return false;
    }
    bool MclkGood(int n)                                    // 1440 MHz / 1 * 1 / 75
    {
        const RcgModel& r = Rcg[3 + n];
        return BranchOn(r.Branches[0]) && r.Cfg == 0x2501 && r.M == 1 && r.N == 0xB5 && r.D == 0xB4 && Cc[0x2004] == 0x4B && Cc[0x2008] == 0;
    }
    bool CciClockGood(int n) { return BranchOn(Rcg[1 + n].Branches[0]) && Rcg[1 + n].Cfg == 0x021F && Cc[4] == 0x3E && Cc[0x40] == 0x8000; }

    uint32_t ReadCc(uint32_t o)
    {
        const uint32_t v = Cc[o];
        if (o == 0xC194) return Powered() ? v | 0x80000000 : v & 0x7FFFFFFF;
        if (o == 0xC1BC) return Off(GdscClkOn(), v);
        if (o == 0xA004) return (v & 1) == 0 && Powered() && !FailIfe0 ? v | 0x80000000 : v & 0x7FFFFFFF;
        if (o == 0) return (v & ~0x88000000u) | (Pll0Locked() ? 0x80000000 : 0) | (Pcal || Pll0Locked() ? 0x08000000 : 0);
        if (o == 0x2000) {
            const uint32_t lock = (Cc[0x201C] & 0x10000) != 0 ? 0x20000000 : 0x80000000;
            return (v & ~0xA0000000u) | (Pll2Locked() ? lock : 0);
        }
        if (IsBranch(o)) return Off(BranchOn(o), v);
        if (RcgModel* r = RcgAt(o); r && o == r->Base) {
            uint32_t cmd = v & 2;
            if (r->Pending) {
                if (RootOn(*r) && SourceOn(Cc[o + 4]) && FailRcg != o) {
                    r->Cfg = Cc[o + 4] & 0x371F; r->M = Cc[o + 8] & 0xFF; r->N = Cc[o + 0xC] & 0xFF; r->D = Cc[o + 0x10] & 0xFF;
                    r->Pending = false;
                } else cmd |= 1;
            }
            if ((Cc[o + 4] & 0x371F) != r->Cfg) cmd |= 0x10;             // dirty
            if ((r->Cfg & 0x3000) != 0 && ((Cc[o + 8] & 0xFF) != r->M || (Cc[o + 0xC] & 0xFF) != r->N || (Cc[o + 0x10] & 0xFF) != r->D)) cmd |= 0x40;
            return RootOn(*r) ? cmd : cmd | 0x80000000;
        }
        return v;
    }

    void WriteCc(uint32_t o, uint32_t v)
    {
        const uint32_t old = Cc[o];
        if (o == 0xC194) {
            CHECK(((old ^ v) & 0x7FFFFFFE) == 0);           // only SW_COLLAPSE
            CHECK((old & 2) == 0);                          // not under hardware control
            if ((v & 1) != 0) for (auto& r : Rcg) for (uint32_t b : r.Branches) CHECK(!BranchOn(b) || StuckOn == b);
            if ((old & 1) != 0 && (v & 1) == 0) GdscAt = Now + 20;
        } else if (o < 0x1000) {
            const bool run = (Cc[0x38] & 1) != 0;
            if (o != 0 && o != 0x38 && o != 0xC) CHECK(!run);                       // no change of a running PLL
            if (o == 0xC && run) CHECK((v & ~7u) == (old & ~7u));
            if (o == 0x38 && (v & 1) == 0 && Pll0Out()) CHECK(!UsedBy(2));
            if (o == 0 && (v & 1) == 0 && Pll0Out()) CHECK(!UsedBy(2));
            if (o == 0x38 && (v & 1) != 0) {
                CHECK((Cc[0] & 0x800005) == 0x800004);      // latch bypassed, out of reset, output off
                CHECK(Cc[4] == 0x3E && Cc[8] == 0x44 && Cc[0x40] == 0x8000 && Cc[0x18] == 0x20485699 && Cc[0x1C] == 0x2261 && Cc[0x20] == 0x329A299C);
                CHECK((Cc[0xC] & ~7u) == 0x3100 && Cc[0x10] == 0x805);
                Pll0Calibrating = !Pcal;                    // the first run only calibrates
                Pll0At = Now + 30;
            }
            if (o == 0x38 && (v & 1) == 0 && Pll0Locked()) Pcal = true;
            if (o == 0 && (v & 1) != 0 && (old & 1) == 0) CHECK(Pll0Locked() && (Cc[0xC] & 7) == 7);
        } else if (o >= 0x2000 && o < 0x3000) {
            const bool run = (Cc[0x2028] & 1) != 0;
            if (o != 0x2000 && o != 0x2028 && o != 0x200C) CHECK(!run);
            if ((o == 0x2028 && (v & 1) == 0) || (o == 0x2000 && (v & 7) != 7)) CHECK(!Pll2Out() || !UsedBy(5));
            if (o == 0x2000 && (v & 2) != 0 && (old & 2) == 0) BypassAt = Now;
            if (o == 0x2028 && (v & 1) != 0) {
                CHECK((Cc[0x2000] & 7) == 6 && Now > BypassAt);
                CHECK(Cc[0x2004] == 0x4B && Cc[0x2008] == 0 && Cc[0x2010] == 0x08200800 && Cc[0x2014] == 0x05022011 && Cc[0x2018] == 0x08000000 && (Cc[0x200C] & ~0xFu) == 0x300);
                Pll2At = Now + 30;
            }
            if (o == 0x2000 && (v & 1) != 0 && (old & 1) == 0) CHECK(Pll2Locked() && (Cc[0x200C] & 0xF) == 0xF);
        } else if (RcgModel* r = RcgAt(o)) {
            if (o == r->Base) {
                if ((v & 1) != 0) r->Pending = true;
                v &= 2;
            } else {
                for (uint32_t b : r->Branches) CHECK(!BranchOn(b) || StuckLate);    // no new rate under a running clock
                CHECK(!r->Pending || FailRcg == r->Base);
            }
        } else if (IsBranch(o)) {
            CHECK(((old ^ v) & 0x7FFFFFFE) == 0);
            const int n = o == 0xE018 ? 0 : o == 0xE050 ? 1 : o == 0xE06C ? 2 : -1;
            const bool before = BranchOn(o);
            Cc[o] = v & 0x7FFFFFFF;
            if (n >= 0 && before != BranchOn(o)) Events.push_back({Now, kMclk + n, BranchOn(o) ? 1 : 0});
            return;
        } else if (o == 0xA004) {
            CHECK(Ife0Allowed && ((old ^ v) & 0x7FFFFFFE) == 0 && Powered());
            if ((v & 1) != 0) CHECK(!Wm);
            else CHECK(!BranchOn(0xC01C));                  // before the clocks of IFE Lite 0
        } else {
            CHECK(o == 0xC1BC && ((old ^ v) & 0x7FFFFFFE) == 0);
            if ((v & 1) == 0) CHECK((Cc[0xC194] & 1) != 0);     // the GDSC needs it
        }
        Cc[o] = o == 0xC194 || o == 0xC1BC || o == 0xA004 ? v & 0x7FFFFFFF : v;
    }

    // ---- pins ----
    uint32_t Ctl(int gpio) { return Tlmm[gpio * 0x1000]; }
    uint32_t Latch(int gpio) { return Tlmm[gpio * 0x1000 + 4] >> 1 & 1; }
    int Level(int gpio) { return (Ctl(gpio) & 0x23C) == 0x200 ? static_cast<int>(Latch(gpio)) : kFloat; }
    bool Function1(int gpio, uint32_t pull) { return (Ctl(gpio) & 0x1FF) == (4 | pull); }
    void WriteTlmm(uint32_t o, uint32_t v)
    {
        const int gpio = static_cast<int>(o / 0x1000);
        CHECK(Tlmm.count(o) == 1);
        const int before = Level(gpio);
        if ((o & 0xFFF) == 0) CHECK(((Tlmm[o] ^ v) & ~0x3FFu) == 0);                // the other bits are not ours
        else CHECK(((Tlmm[o] ^ v) & ~3u) == 0);
        Tlmm[o] = (o & 0xFFF) == 0 ? v : v & 2;
        if (Level(gpio) != before) Events.push_back({Now, gpio, Level(gpio)});
    }

    // ---- sensors: 0 front, 1 wide, 2 ultrawide ----
    bool SensorAlive(int s)
    {
        static const std::vector<int> high[3] = {{43, 35, 49, 20}, {72, 79, 108, 49, 78}, {49, 50, 68, 77}};
        static const int mclk[3] = {0, 2, 1}, pin[3] = {64, 67, 66};
        for (int gpio : high[s]) if (Level(gpio) != 1) return false;
        return MclkGood(mclk[s]) && Function1(pin[s], 0) && (SensorsPresent >> s & 1) != 0;
    }

    // ---- CCI ----
    void CciTick(CciModel& c)
    {
        if (c.DoneAt != 0 && Now >= c.DoneAt) { c.Status0 |= c.DoneBits; c.DoneAt = 0; }
    }
    void CciLater(CciModel& c, uint32_t bits, uint64_t us) { c.DoneAt = Now + us; c.DoneBits = bits; }
    uint32_t ReadCci(int n, uint32_t o)
    {
        CciModel& c = Cci[n];
        CciTick(c);
        if (o == 0) return CciVersion;
        if (o == 0xC0C) return c.Status0;
        if (o == 0x304 || o == 0x504) return static_cast<uint32_t>(c.WriteQueue[o == 0x304 ? 0 : 1].size());
        if (o == 0xC18) return c.Status1;
        for (int m = 0; m < 2; ++m) {
            if (o == 0x118u + 0x100 * m) {
                CHECK(!c.Fifo[m].empty());
                const uint32_t v = c.Fifo[m].front();
                c.Fifo[m].erase(c.Fifo[m].begin());
                return v;
            }
            if (o == 0x11Cu + 0x100 * m) return static_cast<uint32_t>(c.Fifo[m].size());
            if (o == 0x404u + 0x200 * m) return static_cast<uint32_t>(c.Queue[m].size());
        }
        return c.R[o];
    }
    void WriteCci(int n, uint32_t o, uint32_t v)
    {
        CciModel& c = Cci[n];
        CciTick(c);
        const uint32_t mine = Camera == 1 ? 0x500 : 0x300;  // queue 0 is for writes to a sensor, and only to the one that is meant
        CHECK(!((o >= 0x300 && o < 0x400) || (o >= 0x500 && o < 0x600)) || (ReceiverAllowed && n == (Camera == 0 ? 0 : 1) && o >= mine && o < mine + 0x100));
        const bool resetting = c.DoneAt != 0 && c.DoneBits == 0x01000000 && !FailCciReset;
        CHECK(!resetting || o == 0xC08 || o == 0xC14 || o == 0xC00);                // nothing else while the reset runs
        c.R[o] = v;
        if (o == 0x04) {
            if (v == 0x0F73F3F7) { c.FullResetArmed = true; return; }
            const bool full = v == 1;
            CHECK(full ? c.FullResetArmed : v == 0x3F1 || v == 0x3F001);
            if (full) { ++c.Resets; const uint32_t keep = c.Status0; c = CciModel{{}, keep, 0, {}, {}, {}, 0, 0, false, c.Resets, c.MasterResets, c.Halts, c.Starts, c.Sent, c.LastStart}; }
            else { ++c.MasterResets; CHECK(c.Halts != 0); c.WriteQueue[v == 0x3F1 ? 0 : 1].clear(); c.Queue[v == 0x3F1 ? 0 : 1].clear(); }
            if (!FailCciReset) CciLater(c, 0x01000000, 20);
        } else if (o == 0x34) {
            ++c.Halts;
            CciLater(c, v == 1 ? 0x02000000 : 0x04000000, 20);
        } else if (o == 0xC00) {
            CHECK(v == 1);
            c.Status0 &= ~c.R[0xC08];
            c.Status1 &= ~c.R[0xC14];
        } else if (o == 0x410 || o == 0x610) {
            if (!FailLoad) c.Queue[o == 0x410 ? 0 : 1].push_back(v);
        } else if (o == 0x310 || o == 0x510) {
            c.WriteQueue[o == 0x310 ? 0 : 1].push_back(v);
        } else if (o == 0x08) {
            if (v == 1 || v == 4) StartWrite(n, v == 1 ? 0 : 1);
            else Start(n, v);
        }
    }
    void Start(int n, uint32_t v)
    {
        CciModel& c = Cci[n];
        CHECK(v == 2 || v == 8);
        const int m = v == 2 ? 0 : 1;
        const uint32_t base = 0x100 + 0x100 * m;
        ++c.Starts;
        c.LastStart = v;
        CHECK(c.R[0x400 + 0x200 * m] == c.Queue[m].size() && c.Queue[m].size() == 5);
        CHECK(c.R[0xC04] == 0x7FFF7FF7 && c.R[0xC10] == 0x00110000);
        CHECK(c.R[base] == 0x00C900AE && c.R[base + 4] == 0x00CC00E7 && c.R[base + 8] == 0x001600A2 && c.R[base + 0xC] == 0xE3 && c.R[base + 0x10] == 0x63);
        CHECK(CciVersion == 0x10020009 ? c.R.count(base + 0x20) == 0 : c.R[base + 0x20] == 0x30);
        CHECK(CciClockGood(n));
        c.Sent = c.Queue[m];
        c.Queue[m].clear();
        const int s = n == 0 ? 0 : m == 1 ? 1 : 2;
        CHECK(!(n == 0 && m == 1));                         // nobody there
        static const int pins[3][2] = {{69, 70}, {75, 76}, {73, 74}};
        CHECK(Function1(pins[s][0], 3) && Function1(pins[s][1], 3));
        static const uint32_t sid[3] = {0x1A, 0x10, 0x2D};
        if (Hang) return;
        const uint32_t shift = m == 0 ? 0 : 12;
        if (ErrorBits != 0) { CciLater(c, ErrorBits, 300); return; }
        if (c.Sent[0] == (s == 1 ? 0x501u : s == 2 ? 0x511u : 0x521u)) {
            if (s==1 && c.Sent[3]==0x20A) {
                const uint32_t addr=0x1E30+(QscReads%96)*32;
                CHECK(Level(49)==1 && c.Sent[1]==6 && c.Sent[4]==7 && !Streaming);
                CHECK(c.Sent[2]==(0x2Bu | (addr&0xFF00u) | ((addr&255)<<16)));
                uint32_t data=0xA1;
                for (unsigned i=0;i<32;++i) {
                    unsigned byte=QscFault==1 ? 255u : FactoryByte(addr-0x1E30+i);
                    if (QscFault==2 && QscReads==191 && i==31) byte^=1;
                    data|=byte<<(8*((i+1)%4));
                    if (i%4==2) { c.Fifo[m].push_back(data); data=0; }
                }
                c.Fifo[m].push_back(data);
                ++QscReads;
                CciLater(c,1u<<shift,400);
                return;
            }
            CHECK(Level(49) == 1 && c.Sent[1] == 6 && c.Sent[2] == ((EepromReads & 1) ? 0x94002Bu : 0x92002Bu));
            CHECK(c.Sent[3] == 0x2A && c.Sent[4] == 7);
            const uint32_t word = Eeprom[EepromReads++ % 4];
            for (uint32_t i = 0; i < Words; ++i) c.Fifo[m].push_back(0xEE000001u | ((c.Sent[0] >> 4) << 1) | word << 8);
            CciLater(c, 1u << shift, 400);
            return;
        }
        if (!SensorAlive(s) || (c.Sent[0] >> 4 & 0x7F) != sid[s]) { CciLater(c, m == 0 ? 0x10000000 : 0x40000000, 200); return; }
        const uint32_t reg = (c.Sent[2] >> 8 & 0xFF) << 8 | (c.Sent[2] >> 16 & 0xFF);
        const uint32_t value = reg == (s == 2 ? 0x0000u : 0x0016u) ? Ids[s] : (Sensor[reg] & 0xFF) << 8 | (Sensor[reg + 1] & 0xFF);
        for (uint32_t i = 0; i < Words; ++i) c.Fifo[m].push_back(sid[s] << 1 | 1 | (value >> 8) << 8 | (value & 0xFF) << 16 | 0xEE000000);
        CciLater(c, 1u << shift, 400);
    }

    // One register write to the sensor: SET_PARAM, LOCK, packet, UNLOCK, REPORT.
    void StartWrite(int n, int m)
    {
        CHECK(n == (Camera == 0 ? 0 : 1) && m == (Camera == 1 ? 1 : 0));
        CciModel& c = Cci[n];
        const std::vector<uint32_t> w = c.WriteQueue[m];
        c.WriteQueue[m].clear();
        ++c.Starts;
        CHECK(c.R[0x300 + 0x200 * m] == w.size() && w.size() >= 5 && c.R[0xC04] == 0x7FFF7FF7 && CciClockGood(n));
        static const uint32_t slave[3] = {0x1A1, 0x101, 0x2D1};
        if (w[0] == 0xC1) {
            CHECK(n == 1 && Level(49) == 1 && Level(m ? 96 : 71) == 1 && EepromReads >= 4);
            CHECK(w.size() == 5 && w[1] == 6 && w[3] == 7 && w[4] == 0x308);
            Lens.push_back(w[2]);
            LensTimes.push_back(Now);
            CciLater(c, LensNack == Lens.size() ? (m ? 0x20000000 : 0x08000000) : (m ? 0x10000 : 0x10), 400);
            return;
        }
        CHECK(w[0] == slave[Camera] && w[1] == 6 && w[w.size() - 2] == 7 && w.back() == 0x308);
        const uint32_t payload = w[2] >> 4 & 0xF;
        if (payload==10) {
            CHECK(Camera==1 && !Streaming && SensorAlive(Camera) && w.size()==7 && (w[2]&255)==0xA9);
            const uint32_t addr=((w[2]>>8&255)<<8)|(w[2]>>16&255);
            CHECK(addr==0xC800+QscWrites*8 && addr<0xD400 && !(w[4]>>24));
            for (unsigned j=0;j<8;++j) {
                const unsigned value=(w[2+(j+3)/4]>>(8*((j+3)%4)))&255;
                CHECK(value==FactoryByte(addr-0xC800+j));
                Sensor[addr+j]=value;
            }
            ++QscWrites;
            CciLater(c,0x10000,400);
            return;
        }
        CHECK((w[2] & 0xF) == 9 && (payload == 3 || payload == 4 || payload == 6) && w.size() == (payload == 3 ? 5u : 6u));
        SensorWrite s = {(w[2] >> 8 & 0xFF) << 8 | (w[2] >> 16 & 0xFF), w[2] >> 24, payload - 2};
        if (payload == 4) { CHECK((w[3] & 0xFFFFFF00) == 0); s.Value = s.Value << 8 | (w[3] & 0xFF); }
        if (payload == 6) { CHECK((w[3] & 0xFF000000) == 0); s.Value = s.Value << 24 | (w[3] & 0xFF) << 16 | (w[3] & 0xFF00) | (w[3] >> 16 & 0xFF); }
        SensorWrites.push_back(s);
        SensorTimes.push_back(Now);
        static const int pins[3][2] = {{69, 70}, {75, 76}, {73, 74}};
        CHECK(Function1(pins[Camera][0], 3) && Function1(pins[Camera][1], 3));
        if (Hang) return;
        if (!SensorAlive(Camera) || NackWriteAt == SensorWrites.size()) { CciLater(c, m == 0 ? 0x08000000 : 0x20000000, 200); return; }
        CciLater(c, m == 0 ? 0x10 : 0x10000, 400);
        if (IgnoreSensor == s.Address) return;
        if (s.Bytes == 4) return;                           // two values behind one address: nothing here reads them back
        if (s.Bytes == 2) { Sensor[s.Address] = s.Value >> 8; Sensor[s.Address + 1] = s.Value & 0xFF; }
        else Sensor[s.Address] = s.Value;
        if (s.Address != 0x0100) return;
        if ((Sensor[0x0100] & 1) != 0) {
            CHECK(!Streaming && !ArmOnly && s.Bytes == 2 && s.Value == 0x0103);
            Streaming = true;
            NextSof = Now + 12000;
        } else Streaming = false;                           // a frame that has begun still ends
    }

    // ---- receiver ----
    bool PhyGood()
    {
        if (Camera == 1) {
            const uint32_t trio[][2] = {{0x814, 0x2A}, {0x818, 1}, {0x81C, 0x52}, {0x800, 0x0E}, {0x884, 1}, {0x98C, 0xAF}, {0xA8C, 0xAF}, {0xB8C, 0xAF}, {0x10C, Cam().Settle}, {0x30C, Cam().Settle}, {0x50C, Cam().Settle},
                                        {0x144, 0x32}, {0x344, 0x32}, {0x544, 0x32}, {0x164, 0x0B}, {0x364, 0x0B}, {0x564, 0x0B}, {0x16C, 0x25}, {0x36C, 0x25}, {0x56C, 0x25}, {0xBB0, 1}};
            for (const auto& w : trio) if (Phy.count(w[0]) == 0 || Phy[w[0]] != w[1]) return false;
            return LinkGood();
        }
        const uint32_t lo = Cam().Settle;
        const uint32_t want[][2] = {{0x814, 0xD5}, {0x818, 1}, {0x81C, 2}, {0x800, 2}, {0x884, 1}, {0x008, lo}, {0x708, lo}, {0x208, lo}, {0x408, lo}, {0x608, lo},
                                    {0x000, 0x8D}, {0x700, 0x80}, {0x70C, 0xA5}, {0x600, 0x8D}, {0x738, 0x1F}, {0x638, 0xFE}};
        for (const auto& w : want) if (Phy.count(w[0]) == 0 || Phy[w[0]] != w[1]) return false;
        return LinkGood();
    }
    bool PhyClocks() { return BranchOn(Cam().PhyClock) && BranchOn(Cam().TimerClock); }
    bool LinkGood() { return !FailPhyLink && (Refgen & 1) != 0 && PhyClocks() && Rcg[7].Cfg == (Fast() ? 0x0202u : 0x0203u) && Rcg[Cam().Timer].Cfg == 0x0203; }
    void NeedLite() { CHECK(ReceiverAllowed && GccOn(4) && Powered() && BranchOn(0xC11C) && BranchOn(0xC1A0) && BranchOn(0xC01C) && BranchOn(0xC038) && BranchOn(0xC040)); }
    bool FabricGood() { return (Gcc[0x10] & 1) != 0 && (Gcc[0x1C] & 1) != 0 && BranchOn(0xC140) && BranchOn(0xC148) && BranchOn(0xC0D8) && Rcg[6].Cfg == (Axi400 ? 0x0105u : 0x0207u); }
    bool CsidGood()
    {
        const uint32_t want[][2] = {{0x100, Cam().RxCfg0}, {0x104, 0x41}, {0x200, 0x802BF007}, {0x204, 2}, {0x20C, 0}, {0x210, 1}, {0x214, 0}, {0x218, 1}, {0x224, 0}, {0x228, 1}, {0x22C, 0}, {0x230, 1}};
        for (const auto& w : want) if (Csid.count(w[0]) == 0 || Csid[w[0]] != w[1]) { printf("CSID+0x%X is 0x%X\n", w[0], Csid[w[0]]); return false; }
        return Rcg[9].Cfg == (Fast() ? 0x0103u : 0x0301u) && Rcg[10].Cfg == (Fast() ? 0x0202u : 0x0203u);
    }
    bool ModeGood()
    {
        for (const auto& w : Cam().Mode) if (Sensor[w.first] != w.second) { printf("sensor 0x%X is 0x%X\n", w.first, Sensor[w.first]); return false; }
        return true;
    }
    static uint8_t FrameByte(uint32_t frame, uint32_t i) { return static_cast<uint8_t>(i * 7 + i / 2880 * 3 + frame * 31); }
    uint32_t ExpectedInc() const { return Cam().Lines * (Ring ? (Cam().LineBytes + 15) / 16 * 16 : Cam().LineBytes); }
    void WriteFrame()
    {
        const uint32_t want[][2] = {{0x2208, 3}, {0x2210, 0}, {0x2218, 0}, {0x221C, 0xFF01}, {0x2220, 0}, {0x2224, 0}, {0x2228, 0xFF01}, {0x2248, 0}, {0x224C, 1}, {0x2250, 0},
                                    {0x2254, 1}, {0x2258, ExpectedInc()}, {0x225C, 0xF}, {0x2080, 0}, {0x200C, 0xFFFFF}, {0x211C, 0}, {0x2084, 0xFFFFFF}};
        for (const auto& w : want) { if (Vfe.count(w[0]) == 0 || Vfe[w[0]] != w[1]) printf("VFE+0x%X is 0x%X\n", w[0], Vfe[w[0]]); CHECK(Vfe.count(w[0]) == 1 && Vfe[w[0]] == w[1]); }
        CHECK(TbuOn(0x50) && TbuOn(0x58));                  // here the phone hangs
        CHECK(!NeedMmuClks || (MmuClkOn(0x18) && MmuClkOn(0x1C) && MmuClkOn(0x2C)));
        CHECK(CaptureAllowed && !ArmOnly && FabricGood() && ((Smmu[0x93000] & 1) != 0) == DmaTranslated);
        const uint32_t line = Cam().LineBytes, lines = Cam().Lines, stride = Stride != 0 ? Stride : line;
        const uint32_t bytes = lines * stride - Underrun + Overrun, at = Ring ? Latched : Vfe[0x2214];
        CHECK(DmaHost);                                     // the buffer was freed too early
        CHECK(at % 4096 == 0 && (Late ? (at - DmaPhysical - 0x20000) % SlotStride() == 0 : at == DmaPhysical + 0x20000 + (Ring ? Written % 4 * SlotStride() : 0)) && at - DmaPhysical + bytes <= DmaSize);
        uint8_t* const to = DmaHost + (at - DmaPhysical);
        for (uint32_t i = 0; i < bytes; ++i) {
            if (i % stride < line || i >= lines * stride) to[i] = Constant ? 0x33 : FrameByte(RepeatPixels ? 1 : Frames, i / stride * line + i % stride);
            else if (FillWritten) to[i] = 0;
        }
        const uint32_t header = Vfe[0x220C];                // 0, or anything else outside of the buffer: a reset, or a fault
        CHECK(header == DmaPhysical && Vfe.count(0x220C) == 1);
        for (uint32_t i = 0; i < HeaderBytes; ++i) DmaHost[header - DmaPhysical + i] = static_cast<uint8_t>(0xC0 + i);
        for (uint32_t i = 0; StrayAt != 0 && i < 16; ++i) DmaHost[StrayAt + i] = static_cast<uint8_t>(0x10 + i);
        ++Written;
        LastFrame = Frames;
        if (!NoDone) WmDoneAt = FrameTime + DoneDelay;
        if (OnFrame) OnFrame();
    }
    // Everything that happens up to now, in order.
    void Tick()
    {
        if (Ring && Halted && Written && !(Csid[0x30] & 0x200) && PostHaltIrq) {
            Csid[0x30] |= PostHaltIrq;
            PostHaltIrq = 0;
        }
        if (RupAt && Now >= RupAt) { Vfe[0x6C] |= 0x20; RupAt = 0; }
        if (Streaming && !SensorAlive(Camera)) { Streaming = false; FrameEnd = 0; }          // without power it just stops
        if (CsidDoneAt != 0 && Now >= CsidDoneAt && Csid[0x74] == 1) { Csid[0x70] |= 1; CsidDoneAt = 0; }     // only what the mask lets through
        if (VfeDoneAt != 0 && Now >= VfeDoneAt) { Vfe[0x6C] |= 0x80000000; VfeDoneAt = 0; }
        for (;;) {
            if (WmDoneAt != 0 && Now >= WmDoneAt) { Vfe[0x2060] |= 1; Vfe[0x6C] |= 0x200; WmDoneAt = 0; }
            if (FrameEnd != 0 && Now >= FrameEnd) {
                FrameTime = FrameEnd;
                FrameEnd = 0;
                if (Active && !LostEnd) {
                    Csid[0x30] |= 0x200;
                    Csid[0x20] |= 0x0F;
                    if (!NoMeasure) { Csid[0x278] = Cam().Lines << 16 | Cam().LineBytes; Csid[0x254] = 0x12345678 + Frames; }
                    if (Wm) WriteFrame();
                    if (Csid[0x208] == 0 && !NoHalt) { Active = false; Halted = true; }
                }
            } else if (Streaming && Now >= NextSof) {
                ++Frames;
                FrameEnd = NextSof + (Mode ? Mode->Period - 1100 : 32200);
                NextSof += Mode ? Mode->Period : 33350;
                if (!PhyGood()) continue;
                Packets += 1730;
                Csid[0x20] |= 0xF0;
                Csid[0x160] = Packets;
                if (Csid[0x208] != 1 && !Active) continue;
                CHECK(CsidGood() && ModeGood());
                Active = true;
                Halted = false;
                Csid[0x30] |= 0x1000;
                if (Ring) {
                    CHECK(Pending || Late);
                    if (Pending) Latched = Pending; else ++Repeats;
                    LatchedFrames.push_back(Latched);
                    Updating = Pending != 0;
                    Pending = 0;
                }
                Wm = Updated && Vfe[0x2208] == 3;
                if (Updated && !FailVfe) {
                    Vfe[0x6C] |= 0x08000000;
                    if (!SuppressRup && !RupDelay && Updating) Vfe[0x6C] |= 0x20;
                    if (!SuppressRup && RupDelay && Updating) RupAt = Now + RupDelay;
                }
                Vfe[0x70] |= VfeError;
                Vfe[0x205C] |= BusError;
            } else break;
        }
    }
    uint32_t ReadReceiver(uint32_t a)
    {
        Tick();
        if (InPhy(a)) { CHECK(ReceiverAllowed && GccOn(4) && Powered() && PhyClocks()); return a == Cam().Phy + 0x8B0 && Active ? 1 : 0; }
        if (a >= 0x0AC9F000 && a < 0x0ACA7000) { CHECK(ReceiverAllowed && FabricGood() && Camnoc.count(a - 0x0AC9F000) == 1); return Camnoc[a - 0x0AC9F000]; }
        NeedLite();
        if (a >= 0x0ACC8000) {
            const uint32_t o = a - 0x0ACC8000;
            if (o == 0) return CsidVersion;
            if (o == 0x250) return Halted ? 1 : 0;
            if (Ring && o == 0x30) return Csid[o] & ~HideRdi;
            return Csid[o];
        }
        const uint32_t o = a - 0x0ACC4000;
        if (o == 0) return VfeVersion;
        if (o == 0x2000) return 0x20060000;
        return Vfe[o];
    }
    void WriteReceiver(uint32_t a, uint32_t v)
    {
        Tick();
        if (InPhy(a)) {
            CHECK(ReceiverAllowed && GccOn(4) && Powered() && PhyClocks());
            PhyWrites.push_back({Now, a - Cam().Phy, v});
            Phy[a - Cam().Phy] = v;
            return;
        }
        if (a >= 0x0AC9F000 && a < 0x0ACA7000) { CHECK(CaptureAllowed && FabricGood() && Camnoc.count(a - 0x0AC9F000) == 1); Camnoc[a - 0x0AC9F000] = v; return; }
        NeedLite();
        if (a >= 0x0ACC8000) {
            const uint32_t o = a - 0x0ACC8000;
            if (o == 0x10) {
                CHECK(v == 1 || v == 0x1E);
                Active = false;
                Halted = true;
                if (v == 1) Csid.clear();
                else CHECK(Csid[0x74] == 1);
                if (!FailCsidReset) CsidDoneAt = Now + 20;
            } else if (o == 0x80) {
                CHECK(v == 1);
                Csid[0x20] &= ~Csid[0x28]; Csid[0x30] &= ~Csid[0x38]; Csid[0x70] &= ~Csid[0x78];
                Csid[0x28] = Csid[0x38] = Csid[0x78] = 0;
            } else {
                Csid[o] = v;
                if (o == 0x208 && v == 0 && (!Active || FrameEnd == 0) && !NoHalt) { Active = false; Halted = true; }      // between two frames: at once
                if (o == 0x208 && v == 1) { CHECK(!ArmOnly); Halted = false; }
                if (o == 0x208 && v == 2) { Active = false; Halted = !NoHalt; }
            }
            return;
        }
        const uint32_t o = a - 0x0ACC4000;
        CHECK(o < 0x2000 || CaptureAllowed);
        if (o == 0x18) {
            CHECK(v == 0x3F9F && (Vfe[0x5C] & 0x80000000) != 0);
            Vfe.clear();
            Updated = Wm = false;
            if (FailVfeReset) return;
            VfeDoneAt = Now + 20;
            if (FailVfeResetLater) FailVfeReset = true;
        } else if (o == 0x58) {
            Vfe[0x6C] &= ~Vfe[0x64]; Vfe[0x70] &= ~Vfe[0x68];
            Vfe[0x64] = Vfe[0x68] = 0;
        } else if (o == 0x2068) {
            for (uint32_t i = 0; i < 12; i += 4) { Vfe[0x205C + i] &= ~Vfe[0x2050 + i]; Vfe[0x2050 + i] = 0; }
        } else if (o == 0x4AC) {
            CHECK(v == 2 && !ArmOnly);
            if (Ring) {
                CHECK(!Pending && Vfe[0x2208] == 3);
                Pending = Vfe[0x2214];
            }
            Updated = true;
        } else {
            Vfe[o] = v;
            if (o == 0x2208 && v == 0) Wm = false;
            if (o == 0x2208 && v == 3) { CHECK(CaptureAllowed && DmaHost && (Ring || (Halted && Vfe[0x2214] == DmaPhysical + 0x20000)) && Vfe[0x220C] == DmaPhysical && Vfe[0x2258] == ExpectedInc()); Vfe[0x205C] |= ArmBusError; }
        }
    }
    bool InPhy(uint32_t a) const { return a >= Cam().Phy && a < Cam().Phy + 0x2000; }      // any other PHY is an unknown address
    bool InReceiver(uint32_t a) const { return InPhy(a) || (a >= 0x0AC9F000 && a < 0x0ACA7000) || (a >= 0x0ACC4000 && a < 0x0ACC9000); }
    bool DmaPossible() { Tick(); return Wm && (Active || Streaming) && Csid[0x208] == 1; }

    // ---- bus ----
    bool InCci(uint32_t a) const { return a >= 0x0AC4A000 && a < 0x0AC4C000; }
    void NeedCci(uint32_t a)
    {
        const int n = a >= 0x0AC4B000 ? 1 : 0;
        CHECK(GccOn(4) && Powered() && BranchOn(0xC11C) && BranchOn(0xC1A0) && BranchOn(n == 0 ? 0xC0F8 : 0xC114));     // else: external abort
    }
    uint32_t Read32(uint32_t a)
    {
        CHECK(++Reads < 30000000);
        CHECK(a % 4 == 0);
        if (a >= 0x00126000 && a < 0x00128000) { const uint32_t o = a - 0x00126000; CHECK(Gcc.count(o) == 1); return ReadGcc(o); }
        if (a >= 0x0AD00000 && a < 0x0AD10000) { CHECK(GccOn(4)); ++CamccReads; return CamccDead ? 0xFFFFFFFF : ReadCc(a & 0xFFFF); }
        if (a == 0x0AC40000 || a == 0x0AC40004) { CHECK(GccOn(4) && Powered() && BranchOn(0xC11C)); ++BlockReads; return a == 0x0AC40000 ? CpasVersion : 0x10000000; }
        if (InReceiver(a)) return ReadReceiver(a);
        if (a == 0x088E7080) return Refgen;
        if (a >= 0x0017D000 && a < 0x0017E000) { const uint32_t o = a & 0xFFF; if (MmuClk.count(o) == 1) return MmuClkOn(o) ? MmuClk[o] : MmuClk[o] | 0x80000000; CHECK(Votes.count(o) == 1); return TbuOn(o) ? Votes[o] | 0x80000000 : Votes[o] & 0x7FFFFFFF; }
        if (a == 0x0010903C || a == 0x00109040 || a == 0x0010916C || a == 0x00109170) return NocRcg[(a >> 8 & 1) * 2 + ((a & 0xF) == 0 ? 1 : 0)];
        if (a == 0x151DA210 || a == 0x151DA218) { ++TcuReads; return 0x00010000 | (a & 0xFF); }
        if (InCci(a)) { NeedCci(a); ++BlockReads; return ReadCci(a >= 0x0AC4B000 ? 1 : 0, a & 0xFFF); }
        if (a >= 0x0F100000 && a < 0x0F16D000) {
            const uint32_t o = a - 0x0F100000;
            CHECK(Tlmm.count(o) == 1);
            if ((o & 4) == 0) return Tlmm[o];
            const int level = Level(static_cast<int>(o / 0x1000));
            return Tlmm[o] | (level == 1 ? 1 : 0);
        }
        if (a >= 0x15000000 && a < 0x15100000) { SmmuReads.push_back(a - 0x15000000); const auto it = Smmu.find(a - 0x15000000); return it == Smmu.end() ? 0 : it->second; }
        printf("read of 0x%08X\n", a);
        CHECK(!"address");
        return 0;
    }
    void Write32(uint32_t a, uint32_t v)
    {
        CHECK(!WritesForbidden && a % 4 == 0 && Writes.size() < 300000);               // a loop without an end
        Writes.push_back({Now, a, v});
        if (InReceiver(a)) WriteReceiver(a, v);
        else if (a == 0x0017D050 || a == 0x0017D058) {
            const uint32_t o = a & 0xFFF;
            CHECK(VotesAllowed && ((Votes[o] ^ v) & 0x7FFFFFFE) == 0 && (Votes[o] & 2) == 0);
            if ((v & 1) != 0) { Tick(); CHECK(!Wm); }       // never under a write master
            if ((v & 1) == 0) VoteAt = Now + 80;
            if (IgnoreVote != o) Votes[o] = v & 0x7FFFFFFF;
        }
        else if (a == 0x0017D018 || a == 0x0017D01C || a == 0x0017D02C) {
            const uint32_t o = a & 0xFFF;
            CHECK(MmuClksAllowed && ((MmuClk[o] ^ v) & 0x7FFFFFFE) == 0);
            if ((v & 1) != 0) { CHECK((MmuClk[o] & 1) == 0); MmuClkAt[o] = Now + 40; }     // a vote that is there already is not repeated
            else { Tick(); CHECK(!Wm && Vfe[0x2208] != 3 && TbuOn(0x50)); }             // never under a write master, and before the power goes
            MmuClk[o] = v & 0x7FFFFFFF;
        }
        else if (a == 0x088E7080) { CHECK(ReceiverAllowed && v == (Refgen | 1)); Refgen = v; }
        else if (a == 0x00126004 || a == 0x00126028 || ((a == 0x00126010 || a == 0x0012601C) && ReceiverAllowed)) {
            const uint32_t o = a & 0xFFF;
            CHECK(((Gcc[o] ^ v) & 0x7FFFFFFE) == 0);
            if (o == 4 && (v & 1) == 0) CHECK((Cc[0xC194] & 1) != 0 || GdscForeign);      // the block goes first
            if (IgnoreGcc != o) Gcc[o] = v & 0x7FFFFFFF;
        } else if (a >= 0x0AD00000 && a < 0x0AD10000) { CHECK(GccOn(4)); WriteCc(a & 0xFFFF, v); }
        else if (InCci(a)) { NeedCci(a); WriteCci(a >= 0x0AC4B000 ? 1 : 0, a & 0xFFF, v); }
        else if (a >= 0x0F100000 && a < 0x0F16D000) WriteTlmm(a - 0x0F100000, v);
        else { printf("write of 0x%08X\n", a); CHECK(!"address"); }
    }
    uint32_t CpasVersion = 0x00010605;
    bool GdscForeign = false;
    std::vector<uint32_t> SmmuReads;
    std::vector<Access> Syncs;                              // Address: from the device, Value: register writes so far
    // What qcsmmu.sys leaves in the bank of the camera while something is mapped
    void MapBank(bool on)
    {
        Smmu[0x93000] = on ? Smmu[0x93000] | 1 : Smmu[0x93000] & ~1u;
        Smmu[0x93020] = on ? 0x7654000 : 0x1230000;             // afterwards an empty table stays
        Smmu[0x93024] = 0x00140000;                             // only an ASID
        Smmu[0x93030] = 0x12345;
    }
    int TcuReads = 0;
    uint32_t NocRcg[4] = {0, 0x305, 0x80000000, 0x107};
    void Advance(uint32_t us) { Now += us; if (ReceiverAllowed) Tick(); CHECK(Now < 60000000); }         // a wait without an end
    bool Cancelled() { ++CancelCalls; return CancelAt != 0 && CancelCalls >= CancelAt; }

    size_t WritesTo(uint32_t a) const { size_t n = 0; for (const auto& w : Writes) n += w.Address == a; return n; }
    size_t WritesIn(uint32_t low, uint32_t high) const { size_t n = 0; for (const auto& w : Writes) n += w.Address >= low && w.Address < high; return n; }

    // Clocks that somebody else runs, exactly as EpiCam would set them up.
    void ForeignClocks()
    {
        Gcc[4] = Gcc[0x28] = 1;
        Cc[0xC194] &= ~1u;
        GdscForeign = true;
        const uint32_t p0[][2] = {{4, 0x3E}, {8, 0x44}, {0x40, 0x8000}, {0x18, 0x20485699}, {0x1C, 0x2261}, {0x20, 0x329A299C}, {0xC, 0x3107}, {0x10, 0x805}, {0x38, 1}, {0, 0x800005}};
        for (const auto& p : p0) Cc[p[0]] = p[1];
        const uint32_t p2[][2] = {{4, 0x4B}, {0x10, 0x08200800}, {0x14, 0x05022011}, {0x18, 0x08000000}, {0xC, 0x30F}, {0x28, 1}, {0, 7}};
        for (const auto& p : p2) Cc[0x2000 + p[0]] = p[1];
        Pcal = true;
    }
    void ForeignRate(int rcg, uint32_t cfg) { Rcg[rcg].Cfg = cfg; Cc[Rcg[rcg].Base + 4] = cfg; }
};

// State that has to be the same afterwards.
struct Before {
    std::map<uint32_t, uint32_t> Gcc, Tlmm, Camnoc, Votes, MmuClk;
    CcRegisters Cc;
    explicit Before(Soc& s) : Gcc(s.Gcc), Tlmm(s.Tlmm), Camnoc(s.Camnoc), Votes(s.Votes), MmuClk(s.MmuClk), Cc(s.Cc) {}
    void CheckRestored(Soc& s) const
    {
        CHECK(Gcc == s.Gcc && Tlmm == s.Tlmm && Camnoc == s.Camnoc && Votes == s.Votes && MmuClk == s.MmuClk);
        for (uint32_t o = 0; o < 0x10000; o += 4) {
            const uint32_t v = Cc.V[o / 4];
            const bool pll0 = o < 0x1000, pll2 = o >= 0x2000 && o < 0x3000;
            if (!pll0 && !pll2) { if (v != s.Cc[o]) printf("CAMCC+0x%X: 0x%X, before 0x%X\n", o, s.Cc[o], v); CHECK(v == s.Cc[o]); }
        }
        if ((Cc.at(0x38) & 1) == 0) CHECK((s.Cc[0x38] & 1) == 0 && (s.Cc[0] & 1) == 0 && (s.Cc[0xC] & 7) == 0);
        else for (uint32_t o = 0; o < 0x1000; o += 4) CHECK(Cc.at(o) == s.Cc[o]);
        if ((Cc.at(0x2028) & 1) == 0) CHECK((s.Cc[0x2028] & 1) == 0 && (s.Cc[0x2000] & 7) == 0 && (s.Cc[0x200C] & 0xF) == 0);
        else for (uint32_t o = 0x2000; o < 0x3000; o += 4) CHECK(Cc.at(o) == s.Cc[o]);
        for (auto& r : s.Rcg) CHECK(!r.Pending && (s.Cc[r.Base] & 2) == (Cc.at(r.Base) & 2));
    }
};
