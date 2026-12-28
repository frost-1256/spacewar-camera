# SPDX-License-Identifier: MIT
"""Puts deliberate bugs into copies of the sources and expects a host test to notice each one.

    python mutation_check.py [NAME | A-B] [--jobs N]     one at a time and at idle priority by default; needs the EWDK, like build_host_tests.cmd; only the bugs for the
                                              test NAME, or those with the numbers A to B
"""
import concurrent.futures
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
ARB, REG, HW, DRV, CLI = ("src/core/spmi_arb.hxx", "src/core/pm8350c_flash.hxx", "src/core/flash_hw.hxx", "src/driver/driver.cxx",
                          "src/cli/cli_logic.hxx")
BUS, LED, DRIVER, TOOL = "spmi_test", "flash_test", "driver_test", "cli_test"
MUTATIONS = [
    # Arbiter: map, ownership, transactions
    (ARB, "version >> 28 == 5", "version >> 28 >= 5", BUS),
    (ARB, "io_.Core32(kCoreApidMap + 4 * apid)", "io_.Core32(kCoreApidMap + 4 * (apid ^ 1))", BUS),
    (ARB, "kCnfgOwner = 0x700", "kCnfgOwner = 0x704", BUS),
    (ARB, "word >> 8 & 0xFFF", "word >> 8 & 0x7FF", BUS),
    (ARB, "return word & 7;", "return word & 3;", LED),
    (ARB, "apid * 0x80; }", "apid * 0x100; }", DRIVER),
    (ARB, "return apid * 0x10000; }", "return apid * 0x1000; }", DRIVER),
    (ARB, "apid < kMaxApids; ++apid", "apid < kMaxApids - 1; ++apid", BUS),
    (ARB, " || (owner == kEe && p.Owner != kEe)", "", BUS),
    (ARB, "word == kStatusDead || ", "", BUS),
    (ARB, "<< 27 |", "<< 28 |", BUS),
    (ARB, "(bytes - 1) & 7", "bytes & 7", BUS),
    (ARB, "reg + bytes <= 0x100", "reg + bytes <= 0x101", BUS),
    (ARB, "allowed_ && !veto()", "!veto()", BUS),
    (ARB, "allowed_ && !veto()", "allowed_", LED),
    (ARB, "return allowed_ ? WriteLocked(reg, value, true) : SpmiStatus::Refused;", "return WriteLocked(reg, value, true);", BUS),
    (ARB, "if ((raw & kStatusDenied) != 0) return SpmiStatus::Denied;", "", BUS),
    (ARB, "if ((raw & kStatusFailure) != 0) return SpmiStatus::Failure;", "", BUS),
    (ARB, "if ((raw & kStatusDropped) != 0) return SpmiStatus::Dropped;", "", BUS),
    (ARB, "kPollLimitUs = 1000", "kPollLimitUs = 5000", BUS),
    (ARB, "obsStuck_) = true;", "obsStuck_) = false;", BUS),
    (ARB, "!= SpmiStatus::Timeout || force)", "!= SpmiStatus::Timeout)", BUS),
    (ARB, "return SpmiStatus::BadStatus;\n        bool& stuck", "{}\n        bool& stuck", BUS),
    # Registers, codes, limits
    (REG, "kPpid = 0x2EE", "kPpid = 0x3EE", LED),
    (REG, "kExpectedId = 0x1807", "kExpectedId = 0x1804", LED),
    (REG, "kStatus3 = 0x09", "kStatus3 = 0x08", LED),
    (REG, "kTimer = 0x3E, kTarget = 0x42", "kTimer = 0x40, kTarget = 0x43", LED),
    (REG, "kResolution = 0x49", "kResolution = 0x48", LED),
    (REG, "kStrobeMask = 0x74", "kStrobeMask = 0x70", LED),
    (REG, "kTargetMask = 0x7F", "kTargetMask = 0xFF", LED),
    (REG, "kFaultMask = 0x01FFFFFF", "kFaultMask = 0x01FF7FFF", LED),
    (REG, "kFaultMask = 0x01FFFFFF", "kFaultMask = 0x00FFFFFF", LED),
    (REG, "kFaultMask = 0x01FFFFFF", "kFaultMask = 0x1FFFFFFF", LED),
    (REG, "r <= reg::kModuleEnable) ||", "r <= reg::kModuleEnable + 1) ||", LED),
    (REG, "|| (r == reg::kChannelEnable && (value & kAllChannels) != 0)", "", LED),
    (REG, "kTorchMaxMa = 300", "kTorchMaxMa = 310", LED),
    (REG, "kFlashMaxMa = 1000", "kFlashMaxMa = 1025", LED),
    (REG, "kFlashMinMa = 100", "kFlashMinMa = 90", LED),
    (REG, "kFlashMaxMs = 500", "kFlashMaxMs = 510", LED),
    (REG, "kTimerMarginMs = 50", "kTimerMarginMs = 60", LED),
    (REG, "kFlashRestFactor = 4", "kFlashRestFactor = 3", LED),
    (REG, "? 10 : 25; }", "? 25 : 10; }", LED),
    (REG, "(ms + kTimerStepMs - 1) / kTimerStepMs", "ms / kTimerStepMs", LED),
    (REG, "steps > 0 ? steps - 1 : 0", "steps", LED),
    (REG, "TimerMs(plan.Timer) > plan.OnMs", "true", LED),
    (REG, "LedMa(plan) <= kFlashMaxMa && plan.OnMs >= 1", "plan.OnMs >= 1", LED),
    (REG, "return LedMa(plan) <= kTorchMaxMa && plan.Timer == 0", "return plan.Timer == 0", LED),
    (REG, "&& plan.OnMs <= kTorchLimitMs", "", LED),
    # Gate
    (HW, "else CloseGate(Inspect());", "else { CloseGate(Inspect()); arb_.AllowWrites(true); (void)arb_.OpenChannel(found_.Apid); }", LED),
    (HW, "found_.OwnedEntries == 0 ? kBlockOwner : ", "", LED),
    (HW, "found_.OwnedEntries > 1 ? kBlockAmbiguous : 0u", "0u", LED),
    (HW, "if (id_ != kExpectedId) blocked |= kBlockId;", "", LED),
    (HW, "if (live_.Fault != 0) blocked |= kBlockFault;", "", LED),
    (HW, "if ((live_.ModuleEnable & kModuleOn) != 0 || ", "if (", LED),
    (HW, " || (live_.ChannelEnable & kAllChannels) != 0) blocked |=", ") blocked |=", LED),
    (HW, "if (!IsVersion5(version_)) return kBlockVersion;", "", LED),
    (HW, "if (Probe(nullptr) != 0) return Fail(HwError::Gate);", "if (blocked_ != 0 && Probe(nullptr) != 0) return Fail(HwError::Gate);", LED),
    (HW, "if ((blocked & ~kPassing) != 0) return", "if (false) return", LED),
    (HW, "if ((blocked & ~kPassing) != 0) return", "if (blocked != 0) return", LED),
    (HW, "if ((blocked & kBlockInUse) == 0) return true;", "", LED),
    (HW, "if (!WriteListed(r, value)) return", "if (WriteListed(r, value)) return", LED),
    # Light on and off
    (HW, "if (!WithinLimits(plan)) return Fail(HwError::Limit);", "", LED),
    (HW, "plan.What == Mode::Flash && now < restUntilUs_", "false", LED),
    (HW, "plan.What == Mode::Flash && now < restUntilUs_", "now < restUntilUs_", LED),
    (HW, "if (armed_ && !Stop()) return error_;", "", LED),
    (HW, "(void)io_.Exchange(&killed_, 0);", "", LED),
    (HW, "&& killed_ != 0; }), r);", "&& false; }), r);", LED),
    (HW, "return ok ? HwError::None : HwError::Readback;", "return HwError::None;", LED),
    (HW, "live_.Timer[c] == TimerOf(c) &&", "", LED),
    (HW, "&& (live_.Target[c] & kTargetMask) == TargetOf(c);", ";", LED),
    (HW, "ok = (live_.Resolution & kFine) == resolution;", "ok = true;", LED),
    (HW, "ok && (live_.Strobe[c] & kStrobeMask) == 0", "ok", LED),
    (HW, "bool ok = Update(reg::kResolution, kFine, resolution);", "bool ok = Update(reg::kResolution, 0xFF, resolution);", LED),
    (HW, "if (error == HwError::None) error = Settled();", "", LED),
    (HW, "return error == HwError::None ? Settled() : error;", "return error;", LED),
    (HW, "(1 + kFlashRestFactor)", "kFlashRestFactor", LED),
    (HW, "enableHigh_ | kLedChannels", "kLedChannels", LED),
    (HW, "enableHigh_ | kLedChannels", "enableHigh_ | 0x01", LED),
    (HW, "(enable & kAllChannels) == 0 &&", "", LED),
    (HW, "&&\n                  (on & kModuleOn) == 0;", ";", LED),
    (HW, "(void)Update(reg::kTarget + c, kTargetMask, 0);", "", LED),
    (HW, "(void)Update(reg::kTimer + c, kTimerOn, 0);", "", LED),
    (HW, "        armed_ = false;\n        arb_.AllowWrites(false);\n", "        armed_ = false;\n", LED),
    (HW, "else if (live_.Fault != 0) error = HwError::Fault;", "", LED),
    (HW, "if (!ReadLive()) error = HwError::Bus;", "if (!ReadLive()) error = HwError::None;", LED),
    (HW, "(live_.ChannelEnable & kAllChannels) != kLedChannels ||", "", LED),
    (HW, "attempt < kStopAttempts && armed_; ++attempt", "attempt < 0; ++attempt", LED),
    (HW, "if (error != HwError::None) {\n            if (!Stop()) return error_;", "if (error != HwError::None) {", LED),
    # Only channels 0 and 3
    (REG, "kLedChannels = 0x09", "kLedChannels = 0x0F", LED),
    (REG, "kLedChannels = 0x09", "kLedChannels = 0x06", LED),
    (REG, "if (r == reg::kChannelEnable) return (value & kAllChannels & ~kLedChannels) == 0;", "if (r == reg::kChannelEnable) return true;", LED),
    (HW, "HasLed(channel) ? plan_.Timer : static_cast<uint8_t>(0)", "plan_.Timer", LED),
    (HW, "HasLed(channel) ? plan_.Target : static_cast<uint8_t>(0)", "plan_.Target", LED),
    (HW, "enableHigh_ | kLedChannels", "enableHigh_ | kAllChannels", LED),
    # Driver and watchdog
    (DRV, "        ArmBackstop(context, BackstopMs(plan));\n", "", DRIVER),
    (DRV, "? kTorchBackstopMs : plan.OnMs", "? 60000 : plan.OnMs", DRIVER),
    (DRV, "            ArmBackstop(context, kTorchBackstopMs);\n", "", DRIVER),
    (DRV, "tick < context->DeadlineUs ? tick : context->DeadlineUs", "tick", DRIVER),
    (DRV, "            KeepWatching(context);\n        } else {\n            AfterStop", "        } else {\n            AfterStop", DRIVER),
    (DRV, "context->Hw.Kill();\n    InterlockedIncrement", "InterlockedIncrement", DRIVER),
    (DRV, "if (context->Io.NowUs() >= context->DeadlineUs)", "if (true)", DRIVER),
    (DRV, "if (context->Io.NowUs() >= context->DeadlineUs)", "if (false)", DRIVER),
    (DRV, "        ArmWatchTimer(context, context->Io.NowUs() + kStopRetryMs * 1000);\n", "", DRIVER),
    (DRV, "if (!context->Hw.Stop()) context->Hw.Kill();", "", DRIVER),
    (DRV, "    (void)WdfTimerStop(context->WatchTimer, TRUE);      // its callback needs HwLock\n", "", DRIVER),
    (DRV, "    context->Io.Unmap();\n", "", DRIVER),
    (DRV, "    context->Hw.PowerDown(); ", "    ", DRIVER),
    (DRV, "HwError error = context->Hw.Check(plan);", "HwError error = HwError::None;", DRIVER),
    (DRV, "(A;;GRGW;;;IU)\"", "(A;;GRGW;;;WD)\"", DRIVER),
    (DRV, "(A;;GRGW;;;IU)\"", "\"", DRIVER),
    (DRV, "attributes.ExecutionLevel = WdfExecutionLevelPassive;\n    status = WdfTimerCreate", "status = WdfTimerCreate", DRIVER),
    (DRV, "MapPages(kCorePhys, kCoreBytes, PAGE_READONLY)", "MapPages(kCorePhys, kCoreBytes, PAGE_READWRITE)", DRIVER),
    (DRV, "    context->Hw.PowerUp();", "    context->Hw.PowerUp(); (void)context->Hw.Probe(nullptr);", DRIVER),
    (DRV, "*static_cast<const ULONG*>(Value) != 0) return", "*static_cast<const ULONG*>(Value) == 0) return", DRIVER),
    (DRV, "!IsEqualGUID(*Setting, GUID_CONSOLE_DISPLAY_STATE) ||", "", DRIVER),
    (DRV, "static_cast<DeviceContext*>(Buffer)->Hw.Panic();", "(void)Buffer;", DRIVER),
    (DRV, "    if (context->CrashRegistered) (void)KeDeregisterBugCheckCallback(&context->Crash);\n", "", DRIVER),
    (DRV, "MakeFlash(in.CurrentMa, in.DurationMs, &plan)", "MakeFlash(in.DurationMs, in.CurrentMa, &plan)", DRIVER),
    # Command line
    (CLI, "0, EPIFLASH_TORCH_MAX_MA, &r.Ma", "0, 500, &r.Ma", TOOL),
    (CLI, "return next == argc ? r : usage;", "return r;", TOOL),
    (CLI, "return result >= low;", "return true;", TOOL),
    (CLI, "r.What = r.Ma == 0 ? Verb::Off : Verb::Torch;", "r.What = Verb::Torch;", TOOL),
    (CLI, "blocked == 0 ? \"SAFE", "blocked != 0 ? \"SAFE", TOOL),
    (CLI, "? 50u : 125u", "? 125u : 50u", TOOL),
]

def build_environment():
    """The variables that the EWDK sets, once for all tests."""
    ewdk = os.environ.get("EWDK", "H:")
    script = f'call "{ewdk}\\BuildEnv\\SetupBuildEnv.cmd" amd64 >nul 2>&1 & set'
    result = subprocess.run(f'cmd /d /c "{script}"', capture_output=True, text=True, errors="replace", stdin=subprocess.DEVNULL,
                            creationflags=subprocess.IDLE_PRIORITY_CLASS)
    env = dict(line.split("=", 1) for line in result.stdout.splitlines() if "=" in line[1:] and not line.startswith("="))
    return {**env, "EPI_BUILD_ENV": "1", "_CL_": "/WX-"}    # a bug may cause a warning


def run(index):
    path, old, new, test = MUTATIONS[index]
    with tempfile.TemporaryDirectory(prefix=f"epiflash_{index}_", ignore_cleanup_errors=True) as work:
        for part in ("src", "tests"):
            shutil.copytree(ROOT / part, pathlib.Path(work) / part)
        target = pathlib.Path(work) / path
        text = target.read_text(encoding="utf-8")
        if text.count(old) < 1:
            return index, "PATTERN NOT FOUND"
        target.write_text(text.replace(old, new, 1), encoding="utf-8")
        try:
            result = subprocess.run(["cmd", "/c", str(pathlib.Path(work) / "tests" / "build_host_tests.cmd"), test],
                                    env=ENVIRONMENT, stdin=subprocess.DEVNULL,
                                    capture_output=True, text=True, errors="replace", timeout=300, creationflags=subprocess.IDLE_PRIORITY_CLASS)
        except subprocess.TimeoutExpired:
            return index, "noticed (timeout)"
        if result.returncode == 0:
            return index, "SURVIVED"
        lines = [l for l in (result.stdout + result.stderr).splitlines() if "FAIL" in l or "error" in l or "ERROR: AddressSanitizer" in l]
        if not lines:                       # for example killed from outside: that proves nothing
            return index, f"NO REASON GIVEN, exit code {result.returncode}"
        if any(": error C" in l or "fatal error" in l for l in lines):
            return index, "DOES NOT COMPILE: " + lines[0][-120:]
        return index, "noticed: " + lines[0].split("\\")[-1]


def main():
    global ENVIRONMENT
    ENVIRONMENT = build_environment()
    arguments = sys.argv[1:]
    jobs = 1
    if "--jobs" in arguments:
        at = arguments.index("--jobs")
        jobs = int(arguments[at + 1])
        del arguments[at:at + 2]
    only = arguments[0] if arguments else ""
    if only and only[0].isdigit():
        first, last = (int(n) for n in only.split("-"))
        chosen = [i for i in range(len(MUTATIONS)) if first <= i + 1 <= last]
    else:
        chosen = [i for i, m in enumerate(MUTATIONS) if not only or m[3] == only]
    bad = 0
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        for index, outcome in pool.map(run, chosen):
            path, old, _, _ = MUTATIONS[index]
            if not outcome.startswith("noticed"):
                bad += 1
            print(f"{index + 1:2} {path.split('/')[-1]:15} {' '.join(old.split())[:60]:60} {outcome}", flush=True)
    print(f"{len(chosen) - bad} of {len(chosen)} deliberate bugs noticed")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
