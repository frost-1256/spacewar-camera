# EpiCam 1.0.0.2, stage 2a (current version: REPORT_STAGE2B.md)

Independent open-source camera platform driver and tool for the Nothing Phone (1), based on reverse engineering and the published
Linux kernel sources. **Version 1.0.0.1 has run on the phone: `diag` and `clock-check`, no blue screen, clean teardown. Version 1.0.0.2 is
built, signed and tested on the PC only. No sensor has been powered yet.**

## What 1.0.0.1 found on the phone

**Clocks.** All four camera clocks of the GCC are off at idle. `gcc_camera_ahb` reads `0x8000000A`: `HW_CTL` (bit 1) is set, so the hardware
stops the clock between accesses and `CLK_OFF` stays 1. `clock-check` waited 20 ms for `CLK_OFF`, reported `POWER_PREREQ_FAILED` and
undid its one write. That was a wrong criterion in EpiCam, not a missing power vote: `gcc-yupik.c:3607-3608` sets bit 0 of
`+0x26004` and `+0x26028` and never looks at `CLK_OFF`. CAMCC, GDSC and PLLs have not been reached yet, so nothing is known about them.

**Pins.** All 22 have `func 0`.

| Pins | State | Meaning for the probe |
|---|---|---|
| GPIO49, shared VIO | output, high | already on. EpiCam never switches it, the step `I+` / `I-` is left out and the tool says so |
| GPIO50 (ultrawide VDIG), GPIO79 (wide VANA) | input, pull-up, reads 1 | the enable line is already high at idle, so these supplies are probably on. The probe drives them low only during its power-down and then gives them back |
| CCI lines | input, read 1 | pulled up from outside, the buses are free |
| resets | input, pull-down, 0 | sensors are held in reset |

**SMMU.** `CR0 0x00200402` (`CLIENTPD 0`, `USFCFG 1`), 75 stream match registers, 61 context banks, `GFSR 0`. All 16 IFE streams match SMR19
(`0x84E00800`) and go to CB19 with `SCTLR 0x01B3E316`, `TTBR0 0`, `TCR 0`, `FSR 0x400`. Bit 0 of `SCTLR` is 0: stage 1 does not translate.
Bit 10 of `FSR` is not one of the fault bits in `arm-smmu.h`.

This looks like the bypass emulation of the mainline Linux driver (`arm-smmu-qcom.c`, `bypass_quirk`): some Qualcomm firmware turns a
`BYPASS` in S2CR into `FAULT`, so Linux points such streams to a bank with `CBAR.TYPE 1` and `SCTLR 0`. Whether CB19 is the same thing
depends on `CBAR19`, which 1.0.0.2 reads.

## What is new in 1.0.0.2

- `gcc_camera_ahb`: bit 0 is set and read back, 50 us pause. With `HW_CTL` the trace says `HW_CTL active, CLK_OFF expected at idle` and
  it goes on. Without `HW_CTL`, `CLK_OFF` still has to clear.
- `gcc_camera_xo`: bit 0 is set and read back, then up to 2 ms for `CLK_OFF`. If it stays, the trace has a `WARNING` and it goes on.
- Before the first write to CAMCC the trace shows `gdsc_clk` (`+0xC1BC`) and `titan_top_gdsc` (`+0xC194`). If the GDSC reads
  `0xFFFFFFFF`, it stops there with `BLOCK_SILENT`.
- `diag` shows `gcc_disp_ahb` and `gcc_disp_xo` next to the camera clocks, and `HW_CTL` of each. These two are only read.
- `diag` reads `CBAR` and `CBA2R` of every matched bank. The verdict names the stage: `TRANSLATE_CB19 (STAGE1_DISABLED_BYPASS)` or
  `(STAGE1_ACTIVE)`; other bank types have their own names.
- `diag` also reads CAMCC if the bus clock is enabled with `HW_CTL`, by the same rule as `clock-check`.
- `epicam.exe` refuses to work with an `EpiCam.sys` of another version. **Replace both files.**

## Artifacts

| File | SHA-256 |
|---|---|
| `driver\EpiCam.sys` (ARM64) | `ee646a8cb1deb8520b9181b41e7877718e142937b1968f732902e4b9b642672f` |
| `driver\EpiCam.inf` | `4588ac6f369e82290720222ba57bc35bc2d1d1e1224cee212c70a2d3e9489ff3` |
| `driver\epicam.cat` | `6425fd5dbd81961e20e36ef234ae055e2b61b156cba26c5b3207f6b64f661d63` |
| `epicam.exe` (ARM64) | `3ec964464a144534c973f57a302fcd74f56cf27fb17989c7d85ca5758c8b25f6` |

| Check | Result |
|---|---|
| Compiler and linker, `/W4 /WX` | 0 warnings; compiler code analysis (`build_epicam.cmd analyze`) also 0 |
| Floating point in `EpiCam.sys` | 9631 instructions, 0 floating-point; no `_fltused` |
| `infverif /w`, `inf2cat` | valid, no errors, no warnings |
| Signature | test certificate from `%CERT%`; no thumbprint in the sources. Its root is not trusted on the build PC, so `signtool verify` complains there |

## Host tests (x64, AddressSanitizer)

| Test | Checks | What |
|---|---:|---|
| `clock_test` | 2373579 | rates, cold start, running PLLs, bus clock with `HW_CTL`, faults, cancel at every point |
| `diag_test` | 13745 | no write at all, closed gates, SMMU and context bank decoding, verdicts |
| `probe_test` | 5187200 | power sequences and delays, packets, errors, pin restore, cancel at every point |
| `driver_test` | 195161 | `driver.cxx` on KMDF fakes: mappings, buffers, cancel, leaving D0 |
| `cli_test`, `tool_test` | 95429 | command line, texts, exit codes, whole tool against the model |
| `mutation_check.py` | 282 of 282 | deliberate bugs noticed |

The tests run against a model of the chip written from the same documents as the driver. They prove the order and the values, not that
the silicon behaves like the model. The state that 1.0.0.1 found on the phone is now one of the start states. Most of the checks are repeated register comparisons after every fault and cancel point.

## Where this differs from the task text

1. **`cam_cc_gdsc_clk` (CAMCC+0xC1BC) added.** The specification does not have it, but `camcc-yupik.c` marks it `CLK_IS_CRITICAL`: it
   clocks the state machine of the GDSC. `diag` shows it, `clock-check` switches it on if it is off, and back.
2. **`core_ahb_clk`: `CLK_OFF` is shown but not required.** Linux does not poll it either (`BRANCH_HALT_DELAY`).
3. **After the teardown the PLLs are off, in standby, but keep the configuration written to them**, as in Linux. All other registers go
   back to their old value. An RCG that used another PLL before is parked on the crystal, because that PLL may be off.
4. **EpiCam refuses instead of taking over**: `PLL_FOREIGN` (a PLL runs with other settings), `CLOCK_BUSY` (a CCI clock runs at another
   rate, or a sensor clock is enabled already), `PIN_BUSY` (a pin is muxed to another peripheral).
5. **A supply pin that is already driven high is never switched**, for example the shared VIO on GPIO49. The probe names it.
6. **Pins that were inputs get their control register back first, then the latch.** The other order would put an old latch value on a
   supply for a moment. Pins that were outputs: latch first, as asked.
7. The slave byte in front of the ID is printed in the FIFO word but not compared, because its format is not documented.

`diag` maps every page read-only. `probe` can only write the LOAD port of CCI queue 1. Queue 0, which carries register writes to a
sensor, is not in the list of allowed addresses.

## On the phone

Administrator PowerShell, files in `C:\epicam` together with `devcon.exe` (ARM64). Save open work: a wrong assumption about a gated or
protected register ends in a blue screen. Go on to the next step only if the one before is good.

1. Replace both files. Loading the driver touches no hardware.

   ```
   cd C:\epicam
   .\devcon.exe update .\EpiCam.inf ROOT\EPICAM
   ```

2. Read only:

   ```
   .\epicam.exe diag > diag1.txt
   ```

   Look at two things. `gcc_disp_ahb` shows how a bus clock looks that is in use: bit 0 set and `CLK_OFF 1` would confirm that `CLK_OFF`
   means nothing with `HW_CTL`. The last lines show `CBAR` of CB19 and the DMA verdict. **A blue screen here:** do not repeat it, send the dump. The likely places are the SMMU context banks
   and the pins.

3. Clocks, without power for a sensor:

   ```
   .\epicam.exe clock-check > clock1.txt
   .\epicam.exe diag > diag2.txt
   ```

   Good: `clock-check: OK`, `teardown: OK`, plausible versions of CPAS, CCI0 and CCI1, and in `diag2.txt` the same GCC, GDSC, branch and
   pin values as in `diag1.txt`.

   | Result | Meaning |
   |---|---|
   | blue screen or hang | the first read of CAMCC got no answer: the bus clock was not usable after all. Do not repeat, send the dump |
   | `POWER_PREREQ_FAILED` at `titan_top_gdsc` | the GDSC does not come up: no crystal (see the `WARNING`), `gdsc_clk` off, or a missing CX vote. **Do not probe** |
   | `POWER_PREREQ_FAILED` at `gcc_camera_*` | the enable bit does not stick: the register is protected. **Do not probe** |
   | `PLL_LOCK_TIMEOUT` | EpiCam has no CX/MX vote. PLL0 at 1200 MHz needs `VDD_LOW_L1` on MX in Linux, its calibration about 1300 MHz |
   | `BLOCK_SILENT` | clocks run, but the block does not answer |

4. One sensor at a time, front first:

   ```
   .\epicam.exe probe front --trace > front.txt
   .\epicam.exe probe front --repeat 10
   .\epicam.exe probe wide --trace > wide.txt
   .\epicam.exe probe wide --repeat 10
   .\epicam.exe probe uw --trace > uw.txt
   .\epicam.exe probe uw --repeat 10
   ```

   Good: IDs `0x0471`, `0x0766`, `0x38E1`, each 10 of 10. The exit code is 0, or 3 if the hardware did not do what it should.

   | Result | Look at |
   |---|---|
   | `CCI_NACK` | the pin table: supplies `out 1, in 1`; SDA and SCL `in 1`. If only the ultrawide does not answer, try `--uw-vaf-gpio71` once |
   | `CCI_TIMEOUT` | SDA or SCL `in 0`: the bus is held low |
   | `ID_MISMATCH` with 0xFFFF or 0x0000 | reset, VIO, MCLK |
   | any `TEARDOWN` line | stop, restart the phone, send the output |

5. `.\epicam.exe diag > diag3.txt`: the pins as in `diag1.txt`. Remove with `.\devcon.exe remove ROOT\EPICAM`.

## What decides stage 2b

1. **Sensors:** repeatable IDs, 10 of 10, with a clean teardown. Only sensors that pass go on.
2. **Power:** `clock-check` works without own CX/MX votes. That covers CCI rates only; IFE, PHY and memory traffic need more.
3. **DMA:** the verdict of `diag` over the 16 IFE streams.

   | Verdict | Stage 2b |
   |---|---|
   | `BYPASS` | device addresses are physical; buffers below 4 GiB with guard pages |
   | `TRANSLATE_CB<n> (STAGE1_DISABLED_BYPASS)` | the bank does not translate: device addresses should be physical. Read it again right before the first DMA, its owner can change it |
   | `TRANSLATE_CB<n> (STAGE1_ACTIVE)` | buffers have to be mapped through the owner of that context bank |
   | `TRANSLATE_CB<n> (STAGE1_DISABLED_NESTED)`, `(STAGE2_...)` | stage 2 decides; find out more first |
   | `UNMAPPED_DEFAULT_USFCFG=1`, `FAULT` | DMA faults; a mapping is needed first, the write master stays off |
   | `UNMAPPED_DEFAULT_USFCFG=0` | passes untranslated as far as these registers tell; confirm before the first DMA |
   | `MIXED`, `UNKNOWN` | decide by the table of streams |

   The hypervisor may show Windows other SMMU registers than the hardware uses. The verdict is a strong hint, no proof.
