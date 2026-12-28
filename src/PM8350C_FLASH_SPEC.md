# PM8350C flash LED over the SPMI PMIC arbiter

What EpiFlash relies on, where it comes from, and what is still open. EpiFlash is an independent open-source
driver based on reverse engineering; it contains no Qualcomm code. The identity and the wiring were settled on the phone
with version 1.0.0.1. Version 1.0.0.2 has not run there yet; section 7 lists what is open.

| Tag | Source |
|---|---|
| DTS | `spacewar.dts`, device tree of the phone: `qcom,flash_led@ee00`, `qcom,camera-flash@0` and `@2` |
| KO | stock module `leds-qti-flash.ko` (5.4.274), disassembled; offsets below are in its `.text` |
| SRC | published GPL source of the same driver (LineageOS `android_kernel_nothing_sm7325`), read for register names; the offsets were checked against KO |
| QCP | `qcpmic7325.sys`, the Windows PMIC driver, disassembled; offsets are RVAs |
| QCF | `qccamflash7325.sys`, the Windows camera flash driver, disassembled |
| UP | Linux mainline `leds-qcom-flash.c`, 4-channel variant |
| HAP | EpiHaptics: the same arbiter, live on this phone |
| LIVE | EpiFlash 1.0.0.1 on a Nothing Phone (1), 2026-12-28: probe with 38 reads and 0 writes, then `torch 10`, `torch 50`, `flash 100 50`, `flash 300 100`; 262 reads, 66 writes, 0 bus errors in all |

## 1. Address and arbiter

- PM8350C is slave (USID) 2, the peripheral is 0xEE00 (DTS): **PPID 0x2EE**.
- Arbiter 0x50020000 (LIVE), version 5. The regions, the APID map, the owner table, the channel registers and the
  transactions are the ones of [EpiHaptics](../../spacewar-haptics/src/PM8350B_HAPTICS_SPEC.md), section 1:
  APID map at `0x0C440900 + 4 * APID`, owner (EE) at `0x0C40A700 + 4 * APID`, reads through
  `0x0E600000 + APID * 0x80`, writes through `0x0C600000 + APID * 0x10000`.
- An SPMI read needs an MMIO write of its command to the observer channel, which cannot write to the PMIC.
  "Read-only" means: no SPMI write. The write channel is not even mapped before the first light.
- LIVE: **APID 152, owner EE 0** (APPS); one APID leads to the PPID. The driver looks it up every time.

## 2. Registers (offset from 0xEE00)

| Offset | Register | Bits | Evidence |
|---|---|---|---|
| 0x00, 0x01 | REVISION1, 2 | LIVE: 0x01, 0x00 (revision 0.1) | KO reads 0x00 (0x1464) |
| 0x04 | PERPH_TYPE | **0x18** | LIVE; UP. KO never reads it |
| 0x05 | PERPH_SUBTYPE | **0x07**: 4 channels | LIVE; KO compares with 7 (0x5B8, 0x7E0); UP |
| 0x06 | STATUS1 | 2i: channel i shorted. 2i+1: channel i open | KO reads it on an interrupt. UP: 2i. QCP 0x29864 separates both. LIVE: 0x28 with nothing on channels 1 and 2 |
| 0x07 | STATUS2 | 5 OTST1, 4 OTST2, 0 VPH_PWR low | KO tests 5 and 4 (0x640); SRC, UP; QCP 0x29A84 |
| | | 6 BOB thermal overload, 3 and 2 BOB current limit, 1 BCL battery current | UP; QCP reads 6 |
| 0x08 | ? | | |
| 0x09 | STATUS3 | 2i: safety timer of channel i expired | UP |
| 0x0C..0x0E | ? | | QCP reads them as status (0x29B68) |
| 0x10 | INT_RT_STS | 0 fault, 3 all ramped down, 4 all ramped up | KO, SRC; DTS interrupts 0, 3, 4. LIVE: bit 0 came with STATUS1 = 0x28 |
| 0x3E + i | SAFETY_TIMER | 7 on, 6:0 length | KO 0x1DB8, 0x27D8; QCP 0x28584; UP |
| 0x42 + i | ITARGET | 6:0 current | KO 0x1CDC; QCP 0x28948; UP |
| 0x46 | MODULE_ENABLE | 7 on. KO writes 0x80 and 0x00 | KO 0x20EC, 0x2268; QCP 0x29634; UP |
| 0x49 | IRESOLUTION | i: 1 = 5 mA, 0 = 12.5 mA per step | KO 0x1C9C; QCP table 0x33CB8; UP |
| 0x4A + i | STROBE_CTRL | 6:4 trigger configuration, 2 strobe by GPIO, 1 edge, 0 active high | KO mask 0x74 (0x14E8); QCP masks 0x70 and 0x07; UP |
| 0x4E | CHANNEL_ENABLE | i: channel on, the strobe by software | KO 0x2170; QCP 0x29754; UP |
| 0x65 | MITIGATION_SW | 0 LMH mitigation | KO 0x2148, only after a query of the battery |
| 0x78, 0x7A | THERMAL_OTST2, OTST1 | 2:0 threshold. LIVE: 0x31, 0x11 | KO 0x608, 0x5E4 |
| 0xED | TORCH_CLAMP | 6:0, a current code. LIVE: 0x27 | UP only |

LIVE, idle after the boot: STATUS1, STATUS2, STATUS3 and INT_RT_STS are 0x00, and the module is off.

QCP also writes 0x4F..0x53 (headroom), 0x55, 0x63, 0x64, 0x66 and 0x67. EpiFlash only shows these.

## 3. Channels, currents, timer

**The block is made for two LEDs with two channels each: 0 with 3, and 1 with 2.** Two independent sources agree:

- DTS: `led_switch_0` has the mask 0x09, `led_switch_1` 0x06, both with `symmetry-en`. The cameras use `flash_0`,
  `flash_1`, `torch_0`, `torch_1` and `led_switch_2` (0x0F). KO (0x1F00, 0x24B0) then goes through the two smaller
  masks and gives every channel of a mask the average: the current for LED 0 is split between channels 0 and 3.
- QCP 0x21D50: the partner of LED 0 is channel 3, that of LED 1 channel 2. 0x28950 halves the code and writes it to both.

**The phone has only LED 0, on channels 0 and 3** (LIVE). Version 1.0.0.1 switched on all four channels. Every time STATUS1 became
0x28, open circuit on channels 1 and 2, and never anything on 0 and 3. The light was switched off at once, and the
fault was gone with the module off. The device tree describes LED 1 all the same. By the code, the stock driver switches
it on, too, and only reads the fault.

So since 1.0.0.2 CHANNEL_ENABLE is 0x09. Channels 1 and 2 get SAFETY_TIMER 0, ITARGET 0 and the strobe by software, and the
driver refuses to write any CHANNEL_ENABLE with bit 1 or 2. "mA" means the current of the LED, the sum of both channels.

**Current** (KO 0x1D48): code = round(mA * 1000 / ires_ua) - 1, with ires_ua 5000 (up to 640 mA per channel) or 12500
(up to 1500 mA). DTS sets 12500 for flash and torch.

| | Step per channel | Step of the LED | Code of the maximum |
|---|---|---|---|
| Torch | 5 mA, as UP does; KO supports it too | 10 mA | 300 mA: 150 per channel, code 29 |
| Flash | 12.5 mA | 25 mA | 1000 mA: 500 per channel, code 39 |

Values are rounded down (below 10 mA: up to 10). The resolution is written before the current, and everything is read
back before the light goes on.

**Safety timer** (KO 0x27D8): 0x80 | (ms / 10 - 1), 10..1280 ms. KO uses it for flashes only: a torch has bit 7
cleared (0x14A0) and no hardware limit.

## 4. Limits

| | Limit | Stock, for comparison |
|---|---|---|
| Torch | 300 mA, 10 minutes | 500 mA per `torch` node (DTS), no time limit |
| Flash | 1000 mA, 10..500 ms | 1500 mA per `flash` node (DTS), at most 2000 mA in total (KO 0xA34), 1280 ms |
| Rest after a flash | 4 times its length | none |

The rest keeps the average of repeated flashes at 200 mA, below the torch limit. It is an own rule, not a measurement.
The timer of the PMIC is set to the length + 50 ms, rounded up to 10: at most 550 ms.

**Derating.** With OTST2 or OTST1, KO reduces the sum of all channels to 500 or 200 mA (KO 0x1538: 2000, 200, 500; DTS
`thermal-derate-current = <200 500>`), and it calculates another limit from the battery. EpiFlash is stricter and simpler: with any
status bit set there is no light at all.
KO also lowers both thresholds before it looks at the status. EpiFlash does not, because the sources contradict each other: for
REVISION1 = 1, which is what the phone has, KO writes 0 to 0x7A and otherwise 3; UP does the opposite. So a warm LED may be noticed later than by the stock driver.

**The battery is not looked at,** except through VPH_PWR low and BCL in STATUS2. A flash of 1000 mA with an almost
empty or cold battery can make the phone switch off.

## 5. Gate and sequences

**Gate.** Checked again before every light: arbiter version 5; exactly one APID of EE 0 for PPID 0x2EE; type 0x18, subtype 0x07;
STATUS1, STATUS2, STATUS3 all zero, including unknown bits; INT_RT_STS bit 0 clear; module and all four channels off.
The same bits are looked at while the light is on. Bits 3 and 4 of INT_RT_STS are left out on purpose: they only say that
the current has finished ramping down or up, which is normal.

**On**
1. IRESOLUTION. For each channel: STROBE_CTRL bits 6:4 and 2 = 0, SAFETY_TIMER, ITARGET (both 0 for channels 1 and 2). Read all back.
2. MODULE_ENABLE = 0x80; after 500 us the faults, still without light.
3. CHANNEL_ENABLE 3:0 = 0x9; after 500 us the faults again.

**Off**: CHANNEL_ENABLE 3:0 = 0, MODULE_ENABLE = 0, both read back, up to three times. Then ITARGET = 0 and the timers off, as KO
leaves the block (0x2390).

**What ends a light**

| | |
|---|---|
| WatchTimer (passive level) | the end of a flash, 10 minutes of torch; looks at the torch every 500 ms and ends it on any fault |
| Backstop (dispatch level) | 400 ms after a flash should have ended; 3 s after the torch was last looked at. No light until the next request |
| Safety timer of the PMIC | flash only |
| Display off | the torch, too: with Modern Standby the device never leaves D0 |
| Sleep, shutdown, disable, removal | `EvtDeviceD0Exit` |
| Crash of Windows | bug check callback, two writes without a lock |

If the phone hangs without a bug check, nothing ends a torch before the PMIC is reset.

**Off with a closed gate.** `off` writes only if the light is on. It is allowed with a fault or a light that somebody
else has left on, because leaving it on would be worse, but never if the owner or the ID is wrong.

## 6. The Windows camera flash driver

- QCF contains no register addresses. It sends requests to the PMIC driver: 0x802F0FB0 (current of two LEDs in mA, 0x5990), 0x802F0FAC
  (safety timer, 1270 ms, 0x5BB8), 0x802F0FC8 (strobe, 0x5B0C). QCP does the register accesses.
- **0x80090FD8** (0x4E6C) goes to another driver, with 8 bytes in and 4 out. By the debug texts it asks the battery
  side for the highest current that is available. If that fails, QCF uses 200 mA (0x51E0). EpiFlash does not use it.
- The DSDT has `FLSH` (`QCOM0A27`), but no such device was present on the phone (LIVE). **If QCF is installed, do not use the camera flash and EpiFlash
  together**: both would write the same SPMI channel. `IN_USE` notices a light that is on, not a race.
- `qcspmi` drives the same arbiter on other channels, as with EpiHaptics. No interrupt is touched.
- `hw-strobe-gpios` (PM8350C GPIO 1) is not touched either. The strobe is switched to software.

## 7. Open questions

Settled by the first probe: APID, owner, type, subtype, revision, no status bit set when idle, module off after the boot. TORCH_CLAMP 0x27 is the code
39: 500 mA per channel in steps of 12.5 mA, the torch maximum of DTS, or 200 mA in steps of 5 mA as in UP. The torch of EpiFlash uses at most code 29, 150 mA, so
it is below the clamp either way.

1. With 0x09, STATUS1 should stay 0. This follows from the clean channels 0 and 3, but nobody has seen it yet.
2. Does a STATUS3 bit stay set after the timer of the PMIC has ended a flash, and what clears it?
3. How warm does the phone get with 300 mA for 10 minutes?
4. Does Android's camera flash still work after a warm reboot from Windows?
