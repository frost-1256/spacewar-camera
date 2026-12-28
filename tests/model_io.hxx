// SPDX-License-Identifier: MIT
//
// The Io of the core headers on the board model.
#pragma once
#include "board_model.hxx"
#include "../src/core/flash_hw.hxx"
#include <functional>

struct ModelIo {
    Board& B;
    int Locked = 0;
    bool FailArbiter = false, FailObserver = false, FailChannel = false, Crashing = false;
    uint32_t Obs = ~0u, Chn = ~0u;
    std::function<void()> BetweenTransactions;

    explicit ModelIo(Board& b) : B(b) {}
    bool MapArbiter() { return !FailArbiter; }
    bool MapObserver(uint32_t apid) { Obs = apid; return !FailObserver; }
    bool MapChannel(uint32_t apid) { CHECK(!B.WritesForbidden && B.Owner[apid] == 0); Chn = apid; return !FailChannel; }
    uint32_t Core32(uint32_t offset) { return B.Read32(Board::kCore + offset); }
    uint32_t Cnfg32(uint32_t offset) { return B.Read32(Board::kCnfg + offset); }
    uint64_t ObsPa(uint32_t reg) const { CHECK(Locked == 1 && Obs < 512); return Board::kObs + Obs * 0x80ull + reg; }
    uint64_t ChnPa(uint32_t reg) const { CHECK((Locked == 1 || Crashing) && Chn < 512); return Board::kChn + Chn * 0x10000ull + reg; }
    uint32_t Obs32(uint32_t reg) { return B.Read32(ObsPa(reg)); }
    uint32_t Chan32(uint32_t reg) { return B.Read32(ChnPa(reg)); }
    void ObsWrite32(uint32_t reg, uint32_t value) { B.Write32(ObsPa(reg), value); }
    void ChanWrite32(uint32_t reg, uint32_t value) { B.Write32(ChnPa(reg), value); }
    void Lock() { CHECK(Locked == 0); Locked = 1; }
    void Unlock()
    {
        CHECK(Locked == 1);
        Locked = 0;
        if (BetweenTransactions) BetweenTransactions();
    }
    void StallUs(uint32_t us) { B.Advance(us); }
    uint64_t NowUs() { return B.Now; }
    uint32_t Exchange(volatile uint32_t* p, uint32_t value) { const uint32_t old = *p; *p = value; return old; }
};
