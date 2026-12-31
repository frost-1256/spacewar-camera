// SPDX-License-Identifier: MIT
//
// Qualcomm SPMI PMIC arbiter, version 5: the register map, APID discovery and single transactions, for one
// peripheral. The same method as in EpiHaptics, where it runs on the phone. See PM8350C_FLASH_SPEC.md, section 1.
//
// Io maps nothing but the pages it is asked for:
//   uint32_t Core32(offset), Cnfg32(offset)
//   bool MapObserver(apid), bool MapChannel(apid)
//   uint32_t Obs32(reg), void ObsWrite32(reg, value)
//   uint32_t Chan32(reg), void ChanWrite32(reg, value)
//   void Lock(), void Unlock()      one transaction, also from the watchdog at DISPATCH_LEVEL
//   void StallUs(us)
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "cam_soc_profile.hxx"

namespace epi {
namespace flash {

// Physical addresses from the device tree of the phone, qcom,spmi@c440000.
inline constexpr uint64_t kCorePhys = cam::kActiveCamSocProfile.flash.spmiCoreBase;
inline constexpr uint64_t kChnlsPhys = cam::kActiveCamSocProfile.flash.spmiChnlsBase;
inline constexpr uint64_t kObsrvrPhys = cam::kActiveCamSocProfile.flash.spmiObsrvrBase;
inline constexpr uint64_t kCnfgPhys = cam::kActiveCamSocProfile.flash.spmiCnfgBase;
inline constexpr uint32_t kCoreSize = cam::kActiveCamSocProfile.flash.spmiCoreSize;
inline constexpr uint32_t kEe = cam::kActiveCamSocProfile.flash.spmiEe; // qcom,ee: the application processor

inline constexpr uint32_t kCoreVersion = 0x000;
inline constexpr uint32_t kCoreApidMap = 0x900;             // + 4 * APID
inline constexpr uint32_t kCnfgOwner = 0x700;               // + 4 * APID
inline constexpr uint32_t kMaxApids = (kCoreSize - kCoreApidMap) / 4;
static_assert(kMaxApids == 512, "APID map");

constexpr bool IsVersion5(uint32_t version) { return version >> 28 == 5; }
constexpr uint32_t MapPpid(uint32_t word) { return word >> 8 & 0xFFF; }
constexpr uint32_t OwnerEe(uint32_t word) { return word & 7; }
constexpr uint32_t ObserverOffset(uint32_t apid) { return kEe * 0x10000 + apid * 0x80; }
constexpr uint32_t ChannelOffset(uint32_t apid) { return apid * 0x10000; }

// Registers of a channel, the same in obsrvr and chnls.
enum ChannelReg : uint32_t { kRegCmd = 0x00, kRegStatus = 0x08, kRegWdata0 = 0x10, kRegWdata1 = 0x14, kRegRdata0 = 0x18, kRegRdata1 = 0x1C };
inline constexpr uint32_t kStatusDone = 1, kStatusFailure = 2, kStatusDenied = 4, kStatusDropped = 8;
inline constexpr uint32_t kStatusDead = 0xFFFFFFFF;         // nothing answers
enum Opcode : uint32_t { kOpExtWriteLong = 0, kOpExtReadLong = 1 };
inline constexpr uint32_t kMaxTransfer = 8;
inline constexpr uint32_t kPollLimitUs = 1000;

constexpr uint32_t Command(Opcode opcode, uint32_t reg, uint32_t bytes)
{
    return static_cast<uint32_t>(opcode) << 27 | (reg & 0xFF) << 4 | ((bytes - 1) & 7);
}

enum class SpmiStatus : uint32_t { Ok, Refused, NotMapped, Busy, Timeout, Failure, Denied, Dropped, BadStatus };

inline constexpr uint32_t kNoApid = 0xFFFFFFFF;
struct Peripheral {
    uint32_t MapEntries = 0;        // APIDs that lead to this peripheral
    uint32_t OwnedEntries = 0;      // of these, the ones that EE 0 may write
    uint32_t Apid = kNoApid;        // the owned one if there is one, otherwise the first
    uint32_t Owner = kNoApid;       // EE of Apid
};

struct SpmiCounters { uint32_t Reads, Writes, Errors; };

template <class Io>
class SpmiArb {
public:
    explicit SpmiArb(Io& io) : io_(io) {}

    uint32_t ReadVersion() { return io_.Core32(kCoreVersion); }

    // Only reads core and cnfg. The caller has checked the version.
    Peripheral Discover(uint32_t ppid)
    {
        Peripheral p;
        for (uint32_t apid = 0; apid < kMaxApids; ++apid) {
            const uint32_t word = io_.Core32(kCoreApidMap + 4 * apid);
            if (word == 0 || word == kStatusDead || MapPpid(word) != ppid) continue;
            const uint32_t owner = OwnerEe(io_.Cnfg32(kCnfgOwner + 4 * apid));
            ++p.MapEntries;
            if (owner == kEe) ++p.OwnedEntries;
            if (p.Apid == kNoApid || (owner == kEe && p.Owner != kEe)) {
                p.Apid = apid;
                p.Owner = owner;
            }
        }
        return p;
    }

    bool OpenObserver(uint32_t apid)
    {
        obsStuck_ = false;
        return apid < kMaxApids && io_.MapObserver(apid);
    }
    bool OpenChannel(uint32_t apid)
    {
        chanStuck_ = false;
        return apid < kMaxApids && io_.MapChannel(apid);
    }

    // Writes need this. It is only given while the light is on or about to be.
    void AllowWrites(bool allow) { allowed_ = allow; }
    bool WritesAllowed() const { return allowed_; }

    // An SPMI read. The command goes to the observer channel, which cannot write to the PMIC.
    SpmiStatus Read(uint32_t reg, uint8_t* data, uint32_t bytes)
    {
        if (!Fits(reg, bytes)) return SpmiStatus::Refused;
        io_.Lock();
        SpmiStatus status = Settle(false, false);
        if (status == SpmiStatus::Ok) {
            io_.ObsWrite32(kRegCmd, Command(kOpExtReadLong, reg, bytes));
            status = Wait(false);
        }
        if (status == SpmiStatus::Ok) {
            Unpack(io_.Obs32(kRegRdata0), data, bytes < 4 ? bytes : 4);
            if (bytes > 4) Unpack(io_.Obs32(kRegRdata1), data + 4, bytes - 4);
        }
        ++counters_.Reads;
        if (status != SpmiStatus::Ok) ++counters_.Errors;
        io_.Unlock();
        return status;
    }

    // An SPMI write of one byte, as in the stock driver. veto runs under the bus lock, just before the transaction.
    // force: also try when an earlier transaction never finished (switching off).
    template <class Veto>
    SpmiStatus Write(uint32_t reg, uint8_t value, bool force, Veto veto)
    {
        if (!Fits(reg, 1)) return SpmiStatus::Refused;
        io_.Lock();
        SpmiStatus status = SpmiStatus::Refused;
        if (allowed_ && !veto()) status = WriteLocked(reg, value, force);
        if (status != SpmiStatus::Ok) ++counters_.Errors;
        io_.Unlock();
        return status;
    }
    // While Windows crashes: nothing else runs any more, and somebody may hold the lock for ever.
    SpmiStatus WriteInCrash(uint32_t reg, uint8_t value) { return allowed_ ? WriteLocked(reg, value, true) : SpmiStatus::Refused; }

    const SpmiCounters& Counters() const { return counters_; }

private:
    static bool Fits(uint32_t reg, uint32_t bytes) { return bytes >= 1 && bytes <= kMaxTransfer && reg <= 0xFF && reg + bytes <= 0x100; }
    static void Unpack(uint32_t word, uint8_t* data, uint32_t bytes)
    {
        for (uint32_t i = 0; i < bytes; ++i) data[i] = static_cast<uint8_t>(word >> 8 * i);
    }
    SpmiStatus WriteLocked(uint32_t reg, uint8_t value, bool force)
    {
        SpmiStatus status = Settle(true, force);
        if (status == SpmiStatus::Ok) {
            io_.ChanWrite32(kRegWdata0, value);
            io_.ChanWrite32(kRegCmd, Command(kOpExtWriteLong, reg, 1));
            status = Wait(true);
            ++counters_.Writes;
        }
        return status;
    }
    uint32_t Status(bool channel) { return channel ? io_.Chan32(kRegStatus) : io_.Obs32(kRegStatus); }

    // The arbiter has no busy bit. A channel is idle unless our last command on it never reported DONE.
    SpmiStatus Settle(bool channel, bool force)
    {
        const uint32_t raw = Status(channel);
        if (raw == kStatusDead) return SpmiStatus::BadStatus;
        bool& stuck = channel ? chanStuck_ : obsStuck_;
        if (!stuck || (raw & kStatusDone) != 0 || Wait(channel) != SpmiStatus::Timeout || force) {
            stuck = false;
            return SpmiStatus::Ok;
        }
        return SpmiStatus::Busy;
    }
    SpmiStatus Wait(bool channel)
    {
        for (uint32_t us = 0; us <= kPollLimitUs; ++us) {
            const uint32_t raw = Status(channel);
            if (raw == kStatusDead) return SpmiStatus::BadStatus;
            if ((raw & kStatusDone) != 0) {
                if ((raw & kStatusDenied) != 0) return SpmiStatus::Denied;
                if ((raw & kStatusFailure) != 0) return SpmiStatus::Failure;
                if ((raw & kStatusDropped) != 0) return SpmiStatus::Dropped;
                return SpmiStatus::Ok;
            }
            io_.StallUs(1);
        }
        (channel ? chanStuck_ : obsStuck_) = true;
        return SpmiStatus::Timeout;
    }

    Io& io_;
    bool allowed_ = false;
    bool obsStuck_ = false, chanStuck_ = false;
    SpmiCounters counters_ = {};
};

} // namespace flash
} // namespace epi
