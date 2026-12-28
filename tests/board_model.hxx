// SPDX-License-Identifier: MIT
//
// The PMIC arbiter (version 5) and the flash LED block of the PM8350C at their physical addresses.
// The numbers here are written out again on purpose: they must not come from the code under test.
// Everything that the driver must never do fails right here.
// Address, owner, ID and revision are from the phone. How the block reacts to its timer is an assumption.
#pragma once
#include "check.hxx"
#include <cstdint>
#include <cstring>
#include <map>
#include <utility>
#include <vector>

struct Board {
    static constexpr uint64_t kCore = 0x0C440000, kCnfg = 0x0C40A000, kObs = 0x0E600000, kChn = 0x0C600000;
    static constexpr uint32_t kApid = 152;

    uint64_t Now = 1000000;
    uint32_t Version = 0x50020000;
    uint32_t Map[512] = {}, Owner[512] = {};
    uint8_t Regs[256] = {};
    // Behaviour
    uint32_t Latency = 3;                                   // us until DONE
    uint32_t FailReads = 0, FailWrites = 0;                 // status bits of the next commands, 0: fine
    bool HangReads = false, HangWrites = false;
    int HangWriteAfter = -1;                                // counts down with every write
    uint32_t JunkStatus = 0;
    int Stuck = -1;                                         // this register ignores writes
    bool WritesForbidden = false;
    struct Fault { uint32_t Reg = 0; uint8_t Bits = 0; } OnModule, OnLight;     // appears when that is switched on
    // What happened
    uint32_t MmioReads = 0, MmioWrites = 0, SpmiReads = 0, SpmiWrites = 0, Starts = 0;
    std::vector<std::pair<uint32_t, uint8_t>> Log;
    uint64_t OnSince = 0, LastOnUs = 0;
    uint32_t LedUa = 0, TimerMs = 0;                        // of the last light

    struct Channel { uint32_t Reg[8] = {}; uint64_t DoneAt = 0; uint32_t Result = 0; bool Hung = false; };
    std::map<uint64_t, Channel> Channels;

    Board()
    {
        // Neighbours and an unused entry.
        for (uint32_t i = 0; i < 300; ++i) { Map[i] = (0x100 + i) << 8; Owner[i] = i % 4; }
        Map[7] = 0;
        Map[8] = 0xAEEu << 8;       Owner[8] = 0;           // slave 10, the same low bits
        Map[0xEE] = 0x3EEu << 8;    Owner[0xEE] = 0;        // another slave, the same peripheral
        Map[kApid] = 0x2EEu << 8 | 1u << 24;  Owner[kApid] = 0;
        for (uint32_t i = 0; i < 256; ++i) Regs[i] = static_cast<uint8_t>(i * 7 + 3);   // nobody may rely on the rest
        const uint8_t head[] = {0x01, 0x00, 0x00, 0x00, 0x18, 0x07, 0x00, 0x00, 0x5A, 0x00};
        memcpy(Regs, head, 10);
        Regs[0x10] = 0x18;                                  // finished ramps are no fault
        for (int c = 0; c < 4; ++c) {
            Regs[0x3E + c] = 0x13;
            Regs[0x42 + c] = 0x9F;                          // bit 7 is nobody's business
            Regs[0x4A + c] = 0x8D;                          // strobe by the GPIO
        }
        Regs[0x46] = 0;
        Regs[0x49] = 0xA5;
        Regs[0x4E] = 0x50;
    }

    bool Switched() const { return (Regs[0x46] & 0x80) != 0 && (Regs[0x4E] & 0x0F) != 0; }
    bool LightOn() const { return Switched() && (TimerMs == 0 || Now - OnSince < TimerMs * 1000ull); }
    bool Dark() const { return Regs[0x46] == 0 && Regs[0x4E] == 0x50; }
    bool Tidy() const
    {
        bool tidy = Dark() && (Regs[0x49] & 0xF6) == 0xA4;
        for (int c = 0; c < 4; ++c) tidy = tidy && Regs[0x42 + c] == 0x80 && (Regs[0x3E + c] & 0x80) == 0 && Regs[0x4A + c] == 0x89;
        return tidy;
    }
    void Advance(uint64_t us) { Now += us; }

    // MMIO --------------------------------------------------------------------------------------
    uint32_t Read32(uint64_t pa)
    {
        ++MmioReads;
        CHECK(pa % 4 == 0);
        if (pa >= kCore && pa < kCore + 0x1100) {
            const uint32_t off = static_cast<uint32_t>(pa - kCore);
            if (off == 0) return Version;
            CHECK(off >= 0x900);
            CHECK(Version >> 28 == 5);                      // the map of another version is somewhere else
            return Map[(off - 0x900) / 4];
        }
        if (pa >= kCnfg && pa < kCnfg + 0x1000) {
            const uint32_t off = static_cast<uint32_t>(pa - kCnfg);
            CHECK(off >= 0x700 && off < 0x700 + 512 * 4);
            return 0xABCD0 << 4 | Owner[(off - 0x700) / 4];
        }
        Channel& c = Channels[Base(pa)];
        const uint32_t reg = static_cast<uint32_t>(pa & 0x7F);
        CHECK(reg < 0x20);
        if (reg == 0x08) {
            if (JunkStatus) return JunkStatus;
            return c.Hung || Now < c.DoneAt ? 0 : c.Result;
        }
        return c.Reg[reg / 4];
    }
    void Write32(uint64_t pa, uint32_t value)
    {
        ++MmioWrites;
        CHECK(pa % 4 == 0);
        Channel& c = Channels[Base(pa)];
        const uint32_t reg = static_cast<uint32_t>(pa & 0x7F);
        CHECK(reg == 0 || reg == 0x10);
        c.Reg[reg / 4] = value;
        if (reg != 0) return;
        CHECK(c.Hung || Now >= c.DoneAt);                   // no command while the last one is running
        Execute(c, pa >= kObs, pa, value);
    }

private:
    static uint64_t Base(uint64_t pa)
    {
        if (pa >= kObs && pa < kObs + 0x10000) return pa & ~0x7Full;    // window of EE 0
        CHECK(pa >= kChn && pa < kChn + 0x2000000);
        CHECK((pa & 0xFFFF) < 0x20);
        return pa & ~0xFFFFull;
    }
    void Execute(Channel& c, bool observer, uint64_t pa, uint32_t command)
    {
        const uint32_t apid = static_cast<uint32_t>(observer ? (pa - kObs) / 0x80 : (pa - kChn) / 0x10000);
        CHECK(apid < 512 && (Map[apid] >> 8 & 0xFFF) == 0x2EE);         // nobody else's channel
        const uint32_t opcode = command >> 27, reg = command >> 4 & 0xFF, bytes = (command & 7) + 1;
        CHECK((command & 0x07FFF008) == 0);
        CHECK(reg + bytes <= 256);
        c.DoneAt = Now + Latency;
        c.Hung = false;
        if (observer) {
            CHECK(opcode == 1);                             // a read, whatever else happens
            ++SpmiReads;
            c.Hung = HangReads;
            c.Result = 1 | FailReads;
            if (c.Result != 1 || c.Hung) return;
            uint8_t data[8] = {};
            for (uint32_t i = 0; i < bytes; ++i) data[i] = Get(reg + i);
            memcpy(&c.Reg[6], data, 8);
            return;
        }
        CHECK(opcode == 0 && bytes == 1 && Owner[apid] == 0);
        CHECK(!WritesForbidden);
        CHECK((reg >= 0x3E && reg <= 0x46) || (reg >= 0x49 && reg <= 0x4E));
        ++SpmiWrites;
        if (HangWriteAfter >= 0 && HangWriteAfter-- == 0) HangWrites = true;
        c.Hung = HangWrites;
        c.Result = 1 | FailWrites;
        if (c.Result != 1 || c.Hung) return;
        Log.push_back({reg, static_cast<uint8_t>(c.Reg[4])});
        Put(reg, static_cast<uint8_t>(c.Reg[4]));
    }
    uint8_t Get(uint32_t reg)
    {
        if (reg == 0x09 && Switched() && !LightOn()) return 0x55;       // the timers have expired
        return Regs[reg];
    }
    void Put(uint32_t reg, uint8_t value)
    {
        const bool before = Switched(), module = (Regs[0x46] & 0x80) != 0;
        if (static_cast<int>(reg) == Stuck) return;
        Regs[reg] = value;
        if (reg == 0x46) CHECK(value == 0 || value == 0x80);
        if (reg == 0x4E) CHECK((value & 0xF0) == 0x50 && ((value & 0x0F) == 0 || (value & 0x0F) == 0x09));      // nothing is connected to 1 and 2
        if (before) CHECK(reg == 0x46 || reg == 0x4E || !Switched());   // nothing is changed under a light
        if (!module && (Regs[0x46] & 0x80) != 0) {
            CHECK((Regs[0x4E] & 0x0F) == 0);                // the module first, then the channels
            Regs[OnModule.Reg] |= OnModule.Bits;
        }
        if (!before && Switched()) Started();
        if (before && !Switched()) LastOnUs = Now - OnSince;
    }
    void Started()
    {
        ++Starts;
        OnSince = Now;
        LedUa = 0;
        const uint8_t timer = Regs[0x3E];
        TimerMs = (timer & 0x80) != 0 ? ((timer & 0x7F) + 1) * 10 : 0;
        uint32_t ua[4];
        for (int c = 0; c < 4; ++c) {
            ua[c] = ((Regs[0x42 + c] & 0x7F) + 1) * ((Regs[0x49] >> c & 1) != 0 ? 5000 : 12500);
            CHECK(Regs[0x3E + c] == (c == 0 || c == 3 ? timer : 0));
            CHECK((Regs[0x4A + c] & 0x74) == 0);            // by software, no trigger
        }
        CHECK(ua[0] == ua[3] && Regs[0x43] == 0x80 && Regs[0x44] == 0x80);
        LedUa = ua[0] + ua[3];
        CHECK(TimerMs == 0 ? LedUa <= 300000 : LedUa <= 1000000 && TimerMs <= 550);
        Regs[OnLight.Reg] |= OnLight.Bits;
    }
};
