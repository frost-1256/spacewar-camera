// SPDX-License-Identifier: MIT
//
// Registers of the PM8350C flash LED block, the current and timer codes, and the limits.
// See PM8350C_FLASH_SPEC.md, sections 2 to 4.
#pragma once
#include "spmi_arb.hxx"

namespace epi {
namespace flash {

inline constexpr uint32_t kPpid = cam::kActiveCamSocProfile.flash.ppid;             // slave 2, peripheral 0xEE
inline constexpr uint32_t kBase = cam::kActiveCamSocProfile.flash.periphBase;
inline constexpr uint16_t kExpectedId = cam::kActiveCamSocProfile.flash.expectedId; // PERPH_TYPE << 8 | PERPH_SUBTYPE
inline constexpr uint32_t kChannels = cam::kActiveCamSocProfile.flash.channels;

namespace reg {
inline constexpr uint32_t kRevision1 = 0x00, kRevision2 = 0x01, kType = 0x04, kSubtype = 0x05;
inline constexpr uint32_t kStatus1 = 0x06, kStatus2 = 0x07, kStatus3 = 0x09, kIntRtStatus = 0x10;
inline constexpr uint32_t kTimer = 0x3E, kTarget = 0x42;    // + channel
inline constexpr uint32_t kModuleEnable = 0x46, kResolution = 0x49, kStrobe = 0x4A /* + channel */, kChannelEnable = 0x4E;
}
inline constexpr uint8_t kModuleOn = 0x80;
inline constexpr uint8_t kAllChannels = 0x0F;
// The phone has one LED, on channels 0 and 3. On 1 and 2 there is nothing: switched on, they report an open circuit.
inline constexpr uint8_t kLedChannels = cam::kActiveCamSocProfile.flash.ledChannels;
constexpr bool HasLed(uint32_t channel) { return (kLedChannels >> channel & 1) != 0; }
inline constexpr uint8_t kTimerOn = 0x80, kTargetMask = 0x7F;
inline constexpr uint8_t kStrobeMask = 0x74;                // trigger configuration 6:4, bit 2: strobe by the GPIO
inline constexpr uint8_t kFine = kLedChannels;              // RESOLUTION, one bit per channel: 5 mA instead of 12.5 mA

// STATUS1 | STATUS2 << 8 | STATUS3 << 16 | INT_RT_STS << 24. Every bit of the three registers closes the gate,
// also those without a known name. Of the interrupts only bit 0 is a fault; 3 and 4 report finished ramps.
inline constexpr uint32_t kFaultMask = 0x01FFFFFF;

// The only registers that this driver ever writes; and never a channel without an LED.
constexpr bool WriteListed(uint32_t r, uint8_t value)
{
    if (r == reg::kChannelEnable) return (value & kAllChannels & ~kLedChannels) == 0;
    return (r >= reg::kTimer && r <= reg::kModuleEnable) || (r >= reg::kResolution && r < reg::kChannelEnable);
}
// Writes that make light possible. They are refused once the backstop has fired.
constexpr bool Drives(uint32_t r, uint8_t value)
{
    return (r == reg::kModuleEnable && value != 0) || (r == reg::kChannelEnable && (value & kAllChannels) != 0);
}

// Limits for the current of the LED, the sum of its two channels.
inline constexpr uint32_t kTorchMaxMa = cam::kActiveCamSocProfile.flash.torchMaxMa;
inline constexpr uint32_t kFlashMinMa = cam::kActiveCamSocProfile.flash.flashMinMa;
inline constexpr uint32_t kFlashMaxMa = cam::kActiveCamSocProfile.flash.flashMaxMa;
inline constexpr uint32_t kFlashMinMs = cam::kActiveCamSocProfile.flash.flashMinMs;
inline constexpr uint32_t kFlashMaxMs = cam::kActiveCamSocProfile.flash.flashMaxMs;
inline constexpr uint32_t kTimerMaxMs = 1280, kTimerStepMs = 10;    // qcom,duration-ms
inline constexpr uint32_t kTimerMarginMs = 50;              // the hardware timer only ends what the driver did not
inline constexpr uint32_t kTorchLimitMs = 600000;
inline constexpr uint32_t kFlashRestFactor = 4;             // rest after a flash, in pulse lengths: 200 mA on average

enum class Mode : uint32_t { Off, Torch, Flash };

struct Plan {
    Mode What = Mode::Off;
    uint8_t Target = 0;                                     // ITARGET of each channel: steps - 1
    uint32_t OnMs = 0;                                      // the driver switches off after this time
    uint8_t Timer = 0;                                      // SAFETY_TIMER of each channel, 0: off
};

// 5 mA or 12.5 mA per step and channel, two channels: 10 mA or 25 mA for the LED.
constexpr uint32_t LedStepMa(Mode mode) { return mode == Mode::Torch ? 10 : 25; }
constexpr uint32_t LedMa(const Plan& plan) { return plan.What == Mode::Off ? 0 : (plan.Target + 1u) * LedStepMa(plan.What); }
constexpr uint8_t EncodeTimer(uint32_t ms) { return static_cast<uint8_t>(kTimerOn | ((ms + kTimerStepMs - 1) / kTimerStepMs - 1)); }
constexpr uint32_t TimerMs(uint8_t code) { return (code & kTimerOn) == 0 ? 0 : ((code & 0x7Fu) + 1) * kTimerStepMs; }
static_assert(EncodeTimer(kTimerMaxMs) == 0xFF && EncodeTimer(10) == 0x80 && TimerMs(0xFF) == kTimerMaxMs, "timer");
static_assert(kFlashMaxMs + kTimerMarginMs <= kTimerMaxMs, "timer");

constexpr bool MakeTorch(uint32_t ma, Plan* plan)
{
    if (ma < 1 || ma > kTorchMaxMa) return false;
    const uint32_t steps = ma / LedStepMa(Mode::Torch);
    *plan = {Mode::Torch, static_cast<uint8_t>(steps > 0 ? steps - 1 : 0), kTorchLimitMs, 0};
    return true;
}
constexpr bool MakeFlash(uint32_t ma, uint32_t ms, Plan* plan)
{
    if (ma < kFlashMinMa || ma > kFlashMaxMa || ms < kFlashMinMs || ms > kFlashMaxMs) return false;
    *plan = {Mode::Flash, static_cast<uint8_t>(ma / LedStepMa(Mode::Flash) - 1), ms, EncodeTimer(ms + kTimerMarginMs)};
    return true;
}

// The hardware layer does not trust the plan.
constexpr bool WithinLimits(const Plan& plan)
{
    if (plan.What == Mode::Torch) return LedMa(plan) <= kTorchMaxMa && plan.Timer == 0 && plan.OnMs <= kTorchLimitMs;
    return plan.What == Mode::Flash && LedMa(plan) <= kFlashMaxMa && plan.OnMs >= 1 && plan.OnMs <= kFlashMaxMs && TimerMs(plan.Timer) > plan.OnMs &&
           TimerMs(plan.Timer) <= kFlashMaxMs + kTimerMarginMs;
}

} // namespace flash
} // namespace epi
