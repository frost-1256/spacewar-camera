// SPDX-License-Identifier: MIT
//
// The PM8350C flash LED block: the read-only probe, the write gate, light on and off.
//
// Nothing is written to the PMIC before a probe has found everything as expected, and it is repeated before every
// light. The write channel is not even mapped before that. Everything except Kill() and Panic() is called at
// PASSIVE_LEVEL under one lock. Kill() is the backstop: it may interrupt anything between two bus transactions.
//
// Io: see spmi_arb.hxx, and in addition
//   bool MapArbiter()               core and cnfg, for reading
//   uint64_t NowUs()
//   uint32_t Exchange(volatile uint32_t*, value)
#pragma once
#include "pm8350c_flash.hxx"

namespace epi {
namespace flash {

enum class HwError : uint32_t { None, NotPowered, Gate, Bus, Readback, Fault, WentOff, StopFailed, Limit, Rest, Killed };

// Why the gate is closed. The numbers are part of the interface.
enum GateBlock : uint32_t {
    kBlockNotProbed = 0x0001,
    kBlockMap = 0x0002,
    kBlockVersion = 0x0004,
    kBlockNoApid = 0x0008,
    kBlockOwner = 0x0010,
    kBlockAmbiguous = 0x0020,
    kBlockRead = 0x0040,
    kBlockId = 0x0080,
    kBlockFault = 0x0100,
    kBlockInUse = 0x0200,
    kBlockReverse = 0x0400u,
};
// With one of these alone, a light that is on may still be switched off.
inline constexpr uint32_t kPassing = kBlockFault | kBlockInUse;

struct RegisterDump {
    uint32_t Valid;                         // bit n: registers 8n..8n+7 were read
    uint8_t Data[256];
};

struct LiveRegisters {
    bool Valid;
    uint32_t Fault;                         // see kFaultMask
    uint8_t Timer[kChannels], Target[kChannels];
    uint8_t ModuleEnable, Resolution, Strobe[kChannels], ChannelEnable;
};

template <class Io>
class FlashHw {
public:
    explicit FlashHw(Io& io) : io_(io), arb_(io) {}

    // A new D0 period. Forgets everything that was found; no hardware access.
    void PowerUp()
    {
        powered_ = true;
        CloseGate(kBlockNotProbed);
    }
    void PowerDown()
    {
        CloseGate(kBlockNotProbed);
        powered_ = armed_ = false;          // whatever could be done has been done
        live_ = {};
    }

    // Reads only, whatever it finds. dump may be null.
    uint32_t Probe(RegisterDump* dump)
    {
        // While the light is on, the gate stays as it is: it is needed to switch it off.
        if (armed_) (void)ReadLive();
        else CloseGate(Inspect());
        if (dump) Dump(dump);
        return blocked_;
    }

    // The limits, without hardware access. The light that is on is not disturbed.
    HwError Check(const Plan& plan)
    {
        waitUs_ = 0;
        if (!powered_) return Fail(HwError::NotPowered);
        if (!WithinLimits(plan)) return Fail(HwError::Limit);
        const uint64_t now = io_.NowUs();
        if (plan.What == Mode::Flash && now < restUntilUs_) {
            waitUs_ = restUntilUs_ - now;
            return Fail(HwError::Rest);
        }
        return HwError::None;
    }

    // Switches the light on. The caller arms the backstop before and the timer after this call.
    HwError Light(const Plan& plan)
    {
        const HwError check = Check(plan);
        if (check != HwError::None) return check;
        if (armed_ && !Stop()) return error_;
        if (Probe(nullptr) != 0) return Fail(HwError::Gate);
        if (!OpenGate()) return Fail(HwError::Gate);
        (void)io_.Exchange(&killed_, 0);
        plan_ = plan;
        HwError error = Prepare();
        if (error == HwError::None) error = Fire();
        if (error != HwError::None) {
            if (!Stop()) return error_;
            return Fail(error);
        }
        ++lights_;
        return error_ = HwError::None;
    }

    // Off at once and read back: first the channels, then the module. false: it may still be on, try again.
    bool Stop()
    {
        if (!armed_) return true;
        uint32_t fault = 0;
        if (ReadFault(&fault) && fault != 0) lastFault_ = fault;
        bool off = false;
        for (uint32_t attempt = 0; attempt < kStopAttempts && !off; ++attempt) {
            const bool channels = Put(reg::kChannelEnable, enableHigh_, true);
            const bool module = Put(reg::kModuleEnable, 0, true);
            uint8_t enable = 0xFF, on = 0xFF;
            off = channels && module && Get(reg::kChannelEnable, &enable) && Get(reg::kModuleEnable, &on) && (enable & kAllChannels) == 0 &&
                  (on & kModuleOn) == 0;
        }
        if (!off) {
            (void)Fail(HwError::StopFailed);
            return false;
        }
        // The light is off. The rest leaves the block as the stock driver does.
        for (uint32_t c = 0; c < kChannels; ++c) {
            (void)Update(reg::kTarget + c, kTargetMask, 0);
            (void)Update(reg::kTimer + c, kTimerOn, 0);
        }
        (void)ReadLive();
        armed_ = false;
        arb_.AllowWrites(false);
        return true;
    }

    // Asked for by the user: also switches off what somebody else or an earlier driver left on. Nothing is written
    // if there is nothing to switch off, or if this is not surely the flash block of EE 0.
    bool StopAlways()
    {
        if (!powered_) return Fail(HwError::NotPowered) == HwError::None;
        if (!armed_) {
            const uint32_t blocked = Probe(nullptr);
            if ((blocked & ~kPassing) != 0) return Fail(HwError::Gate) == HwError::None;
            error_ = HwError::None;
            if ((blocked & kBlockInUse) == 0) return true;
            if (!OpenGate()) return Fail(HwError::Gate) == HwError::None;
            plan_ = {};
        }
        error_ = HwError::None;
        return Stop();
    }

    // Supervision of the torch: a fault, a bus error or a channel that went off by itself ends it.
    // true: the light is still on, and all is well.
    bool Watch()
    {
        if (!armed_) return false;
        HwError error = HwError::None;
        if (!ReadLive()) error = HwError::Bus;
        else if (live_.Fault != 0) error = HwError::Fault;
        else if ((live_.ChannelEnable & kAllChannels) != kLedChannels || (live_.ModuleEnable & kModuleOn) == 0) error = HwError::WentOff;
        if (error == HwError::None) return true;
        if (Stop()) (void)Fail(error);
        return false;
    }

    // Backstop, up to DISPATCH_LEVEL, without the lock of the other functions. After this no light gets on
    // until the next Light().
    void Kill()
    {
        (void)io_.Exchange(&killed_, 1);
        for (uint32_t attempt = 0; attempt < kStopAttempts; ++attempt) {
            const bool channels = arb_.Write(reg::kChannelEnable, enableHigh_, true, [] { return false; }) == SpmiStatus::Ok;
            const bool module = arb_.Write(reg::kModuleEnable, 0, true, [] { return false; }) == SpmiStatus::Ok;
            if (channels && module) return;
        }
    }
    // Windows is crashing: any IRQL, no lock.
    void Panic()
    {
        for (uint32_t attempt = 0; attempt < kStopAttempts && armed_; ++attempt) {
            const bool channels = arb_.WriteInCrash(reg::kChannelEnable, enableHigh_) == SpmiStatus::Ok;
            const bool module = arb_.WriteInCrash(reg::kModuleEnable, 0) == SpmiStatus::Ok;
            if (channels && module) return;
        }
    }

    bool Powered() const { return powered_; }
    bool Armed() const { return armed_; }
    const Plan& Current() const { return plan_; }
    uint32_t Blocked() const { return blocked_; }
    uint32_t Version() const { return version_; }
    const Peripheral& Found() const { return found_; }
    uint16_t Id() const { return id_; }
    uint16_t Revision() const { return revision_; }
    const LiveRegisters& Live() const { return live_; }
    HwError LastError() const { return error_; }
    SpmiStatus LastBusError() const { return busError_; }
    uint32_t LastBusRegister() const { return busRegister_; }
    uint32_t LastFault() const { return lastFault_; }
    uint32_t Lights() const { return lights_; }
    uint64_t StartUs() const { return startUs_; }
    uint32_t RetryMs() const { return waitUs_ == 0 ? 0 : static_cast<uint32_t>(waitUs_ / 1000 + 1); }
    const SpmiCounters& BusCounters() const { return arb_.Counters(); }

private:
    static constexpr uint32_t kStopAttempts = 3;
    static constexpr uint32_t kSettleUs = 500;      // before the fault registers are looked at

    HwError Fail(HwError error) { return error_ = error; }
    void CloseGate(uint32_t blocked)
    {
        blocked_ = blocked;
        arb_.AllowWrites(false);
    }
    // The only place where writes become possible. The caller has just probed.
    bool OpenGate()
    {
        if (!arb_.OpenChannel(found_.Apid)) {
            blocked_ |= kBlockMap;
            return false;
        }
        armed_ = true;                              // from here on something may have to be undone
        arb_.AllowWrites(true);
        return true;
    }

    // Bus access ------------------------------------------------------------------------------
    bool Note(SpmiStatus status, uint32_t r)
    {
        if (status == SpmiStatus::Ok) return true;
        busError_ = status;
        busRegister_ = kBase + r;
        return false;
    }
    bool GetN(uint32_t r, uint8_t* data, uint32_t bytes) { return Note(arb_.Read(r, data, bytes), r); }
    bool Get(uint32_t r, uint8_t* value) { return GetN(r, value, 1); }
    bool Put(uint32_t r, uint8_t value, bool force = false)
    {
        if (!WriteListed(r, value)) return Note(SpmiStatus::Refused, r);
        return Note(arb_.Write(r, value, force, [&] { return Drives(r, value) && killed_ != 0; }), r);
    }
    bool Update(uint32_t r, uint8_t mask, uint8_t value)
    {
        uint8_t now = 0;
        if (!Get(r, &now)) return false;
        const uint8_t wanted = static_cast<uint8_t>((now & ~mask) | value);
        return wanted == now || Put(r, wanted);
    }

    bool ReadFault(uint32_t* fault)
    {
        uint8_t status[4], interrupts = 0;          // from STATUS1 to STATUS3; 0x08 between them is unknown
        if (!GetN(reg::kStatus1, status, 4) || !Get(reg::kIntRtStatus, &interrupts)) return false;
        *fault = (status[0] | static_cast<uint32_t>(status[reg::kStatus2 - reg::kStatus1]) << 8 |
                  static_cast<uint32_t>(status[reg::kStatus3 - reg::kStatus1]) << 16 | static_cast<uint32_t>(interrupts) << 24) & kFaultMask;
        return true;
    }
    bool ReadLive()
    {
        live_ = {};
        uint8_t a[8], b[8];
        if (!ReadFault(&live_.Fault) || !GetN(reg::kTimer, a, 8) || !GetN(reg::kModuleEnable, b, 8) || !Get(reg::kChannelEnable, &live_.ChannelEnable)) return false;
        for (uint32_t c = 0; c < kChannels; ++c) {
            live_.Timer[c] = a[c];
            live_.Target[c] = a[reg::kTarget - reg::kTimer + c];
            live_.Strobe[c] = b[reg::kStrobe - reg::kModuleEnable + c];
        }
        live_.ModuleEnable = b[0];
        live_.Resolution = b[reg::kResolution - reg::kModuleEnable];
        live_.Valid = true;
        return true;
    }

    // Gate ------------------------------------------------------------------------------------
    uint32_t Inspect()
    {
        version_ = 0;
        found_ = {};
        id_ = revision_ = 0;
        live_ = {};
        readable_ = false;
        if (!powered_) return kBlockNotProbed;
        if (!io_.MapArbiter()) return kBlockMap;
        version_ = arb_.ReadVersion();
        if (!IsVersion5(version_)) return kBlockVersion;
        found_ = arb_.Discover(kPpid);
        if (found_.MapEntries == 0) return kBlockNoApid;
        uint32_t blocked = found_.OwnedEntries == 0 ? kBlockOwner : found_.OwnedEntries > 1 ? kBlockAmbiguous : 0u;
        // Any EE may read, so the rest is still shown if somebody else owns it.
        if (!arb_.OpenObserver(found_.Apid)) return blocked | kBlockMap;
        uint8_t head[8];
        if (!GetN(0, head, 8)) return blocked | kBlockRead;
        readable_ = true;
        id_ = static_cast<uint16_t>(head[reg::kType] << 8 | head[reg::kSubtype]);
        revision_ = static_cast<uint16_t>(head[reg::kRevision2] << 8 | head[reg::kRevision1]);
        if (id_ != kExpectedId) blocked |= kBlockId;
        if (!ReadLive()) return blocked | kBlockRead;
        enableHigh_ = static_cast<uint8_t>(live_.ChannelEnable & ~kAllChannels);
        if (live_.Fault != 0) blocked |= kBlockFault;
        if ((live_.ModuleEnable & kModuleOn) != 0 || (live_.ChannelEnable & kAllChannels) != 0) blocked |= kBlockInUse;
        return blocked;
    }
    void Dump(RegisterDump* dump)
    {
        *dump = {};
        if (!readable_) return;
        for (uint32_t block = 0; block < 32; ++block)
            if (GetN(block * 8, dump->Data + block * 8, 8)) dump->Valid |= 1u << block;
    }

    // Light -----------------------------------------------------------------------------------
    // A channel without an LED gets no timer and the lowest code, and it is never switched on.
    uint8_t TimerOf(uint32_t channel) const { return HasLed(channel) ? plan_.Timer : static_cast<uint8_t>(0); }
    uint8_t TargetOf(uint32_t channel) const { return HasLed(channel) ? plan_.Target : static_cast<uint8_t>(0); }
    HwError Prepare()
    {
        const uint8_t resolution = plan_.What == Mode::Torch ? kFine : static_cast<uint8_t>(0);
        // The resolution before the current, so that a code never means more than intended.
        bool ok = Update(reg::kResolution, kFine, resolution);
        for (uint32_t c = 0; ok && c < kChannels; ++c)
            ok = Update(reg::kStrobe + c, kStrobeMask, 0) && Put(reg::kTimer + c, TimerOf(c)) && Update(reg::kTarget + c, kTargetMask, TargetOf(c));
        if (!ok || !ReadLive()) return HwError::Bus;
        ok = (live_.Resolution & kFine) == resolution;
        for (uint32_t c = 0; c < kChannels; ++c)
            ok = ok && (live_.Strobe[c] & kStrobeMask) == 0 && live_.Timer[c] == TimerOf(c) && (live_.Target[c] & kTargetMask) == TargetOf(c);
        return ok ? HwError::None : HwError::Readback;
    }
    HwError Fire()
    {
        // The module on, the channels still off: a problem may show before there is any light.
        HwError error = Switch(reg::kModuleEnable, kModuleOn);
        if (error == HwError::None) error = Settled();
        if (error != HwError::None) return error;
        // Before the strobe: if it reports an error, it may have worked all the same.
        startUs_ = io_.NowUs();
        if (plan_.What == Mode::Flash) restUntilUs_ = startUs_ + plan_.OnMs * (1 + kFlashRestFactor) * 1000ull;
        error = Switch(reg::kChannelEnable, static_cast<uint8_t>(enableHigh_ | kLedChannels));
        return error == HwError::None ? Settled() : error;
    }
    HwError Switch(uint32_t r, uint8_t value) { return Put(r, value) ? HwError::None : killed_ != 0 ? HwError::Killed : HwError::Bus; }
    HwError Settled()
    {
        for (uint32_t us = 0; us < kSettleUs; us += 50) io_.StallUs(50);
        uint32_t fault = 0;
        if (!ReadFault(&fault)) return HwError::Bus;
        if (fault == 0) return HwError::None;
        lastFault_ = fault;
        return HwError::Fault;
    }

    Io& io_;
    SpmiArb<Io> arb_;
    bool powered_ = false;
    volatile bool armed_ = false;                   // the block may be switched on, and writes are allowed
    bool readable_ = false;
    volatile uint32_t killed_ = 0;
    Plan plan_;
    uint8_t enableHigh_ = 0;                        // bits 7:4 of CHANNEL_ENABLE, unknown, left alone
    uint32_t blocked_ = kBlockNotProbed;
    uint32_t version_ = 0;
    Peripheral found_;
    uint16_t id_ = 0, revision_ = 0;
    LiveRegisters live_ = {};
    HwError error_ = HwError::None;
    SpmiStatus busError_ = SpmiStatus::Ok;
    uint32_t busRegister_ = 0, lastFault_ = 0, lights_ = 0;
    uint64_t startUs_ = 0, restUntilUs_ = 0, waitUs_ = 0;
};

} // namespace flash
} // namespace epi
