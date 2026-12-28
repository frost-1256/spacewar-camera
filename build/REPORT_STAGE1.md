# EpiFlash 1.0.0.2, stage 1

Version 1.0.0.1 ran on the phone and showed how the LED is wired. 1.0.0.2 uses only the two channels that have an LED. It has been
built and tested on the PC only: **the phone has not run 1.0.0.2 yet.** Nothing was committed.

## The phone (1.0.0.1, 2026-12-28)

`ACPI\QCOM0A27` (Qualcomm camera flash): not present.

`probe`: 38 reads, 0 writes, 0 errors, `SAFE_TO_DRIVE`.

| | |
|---|---|
| Arbiter | 0x50020000 (v5) |
| PPID 0x2EE | APID 152, owner EE0, 1 mapped, 1 owned |
| Type / subtype, revision | 0x18 / 0x07, 0.1 |
| STATUS1, 2, 3, INT_RT_STS | 0x00 |
| TORCH_CLAMP | 0x27 |
| THERMAL_OTST2_CFG1, OTST1_CFG1 | 0x31, 0x11 |

`torch 10`, `torch 50`, `flash 100 50` and `flash 300 100`: every attempt ended with STATUS1 = 0x28 and the fault interrupt. That is an open
circuit on channels 1 and 2. Channels 0 and 3 had no fault. The driver switched off each time, and the fault was gone.
262 reads, 66 writes, 0 bus errors in all.

**So the phone has one LED, on channels 0 and 3.** The second one of the design, on channels 1 and 2, is not there.

## What changed

1. CHANNEL_ENABLE is 0x09 instead of 0x0F. The driver refuses to write any value with bit 1 or 2 to this register.
2. Channels 1 and 2 get ITARGET 0, SAFETY_TIMER 0 and the strobe by software, read back like the rest.
3. "mA" is the current of the one LED, split equally between channels 0 and 3: steps of 10 mA up to 300 for the torch, of 25 mA
   up to 1000 for a flash. The total is therefore half of what 1.0.0.1 would have used.
4. If channel 1 or 2 is on while the torch is on, the driver switches off.
5. `status` marks channels 1 and 2 as `no LED, never used`. The interface has not changed.

**One difference from the task:** of INT_RT_STS only bit 0, the fault, has to be 0. Bits 3 and 4 mean "finished ramping down / up".
Bit 4 is expected with every light, so demanding 0x00 would probably end each one. STATUS1, 2 and 3 have to be 0x00 in full.

## Files

| SHA-256 | File |
|---|---|
| `e6501bca321cfb9e72e2e594700c3cd50c22f70f75aa5483494a04099e2e1dd4` | `build/driver/EpiFlash.sys` |
| `c92841b681e1acaa8e1c7734a65176995101317f5b2f7c0ddec7e763c793db3e` | `build/driver/EpiFlash.inf` |
| `0d5478b35d1cab9b2921f3ed65dbf18b57deac8bf2260f80620bcfa6b132659d` | `build/driver/epiflash.cat` |
| `423bc3cb36ea09576f24506e89fe6eca54e7258d01b233699e3be13f5e08a2ce` | `build/epiflash.exe` |

## Results

| Check | Result |
|---|---|
| Build, ARM64, `/W4 /WX`, WDF 1.31 | 0 warnings, 0 errors |
| Code analysis (`build_epiflash.cmd analyze`) | 0 warnings |
| Floating point in `EpiFlash.sys` | 0 of 5075 instructions |
| `infverif /w /v`, `inf2cat` | valid; no errors, no warnings |
| `spmi_test` | passed, 35178 checks |
| `flash_test` | passed, 3445150 checks |
| `driver_test` | passed, 2872681 checks |
| `cli_test` | passed, 62 checks |
| `mutation_check.py` | 124 of 124 deliberate bugs noticed |

All host tests run with AddressSanitizer. The model now has the APID, owner, ID and revision of the phone, and fails any test that
switches on channel 1 or 2. How the block reacts to its own timer is still an assumption.

## On the phone

Administrator PowerShell, the new files in `C:\epiflash`.

1. Update, then check again without writing:

   ```
   cd C:\epiflash
   .\epiflash.exe off
   .\devcon.exe update .\EpiFlash.inf ROOT\EPIFLASH
   .\epiflash.exe probe
   ```

   Expected: `SAFE_TO_DRIVE`, `0 writes`. **With `BLOCKED`, stop here.**

2. First light. The LED faces away from everybody, and the display stays on:

   ```
   .\epiflash.exe torch 10
   .\epiflash.exe status
   .\epiflash.exe torch off
   .\epiflash.exe status
   ```

   First `status`: TORCH, 10 mA, `channels on: 0x9`, STATUS1 0x00, no faults. After `off`: module off, channels 0x0. If STATUS1 is not
   0x00, stop and send the output.

3. One after the other, with `status` in between: `torch 50`, `torch 150`, `torch 300` for a minute, `torch off`. Feel the phone.
   Then `torch 50`, switch the display off: the light has to go out.

4. Flash, battery above 50 %, at least two seconds between two flashes:

   ```
   .\epiflash.exe flash 100 50
   .\epiflash.exe status
   .\epiflash.exe flash 300 100
   .\epiflash.exe flash 1000 50
   .\epiflash.exe status
   ```

   `status`: off by time, `0 by the watchdog`, no faults.

5. `torch 50`, then `.\devcon.exe disable ROOT\EPIFLASH`: the light has to go out. `devcon enable` afterwards.

If anything is wrong: `.\epiflash.exe off`, then `.\devcon.exe remove ROOT\EPIFLASH`. If the light stays on, switch the phone off with
the power key.

## Decisions to know about

| | |
|---|---|
| `off` with a fault bit set | Allowed if the light is on, because refusing would leave it on. Never with a wrong owner or ID |
| Any status bit | No light at all, instead of a lower current as in the stock driver |
| Torch | Ends after 10 minutes, and when the display goes off (Modern Standby never powers the device down) |
| Flash | PMIC timer: length + 50 ms, at most 550 ms. Rest: 4 times the length |
| Thermal thresholds | Not changed: the `.ko` and mainline contradict each other about REVISION1 = 1 |

## Open risks

1. A status bit that stays set after a flash would keep the gate closed until it is understood.
2. If the phone hangs without a bug check, nothing ends a torch before a power-off.
3. Heat: the thermal status uses the thresholds of the firmware.
4. The battery is not looked at, except through the VPH_PWR and BCL status bits.

`README.md` still says that nothing has run on a phone, and that currents are "per LED". It was outside of this task.
