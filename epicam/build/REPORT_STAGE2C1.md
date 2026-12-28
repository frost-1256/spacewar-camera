# EpiCam 1.0.0.9 · Stage 2c-1 · 2026-12-28

**ARM64 host-validated test package for the Nothing Phone (1).** Version 1.0.0.9 has not run on the phone. Verify wide focus, repeated handoffs, cadence and ARM64 conversion time on hardware. Use the matching CLI and driver together because the capture request and report layouts changed. AVStream and EpiFlash integration belong to 2c-2.

## Changes from 1.0.0.8

Reported live results for 1.0.0.8 showed wide I=407/M=3475 and UW I=401/M=555. UW reached 478 at 500 and parked at 401. Front A/B hashes 19953C55 and 9FDBB07F were distinct at 30.42 fps. The extra CSID start (3 starts, 2 ends) caused a false RING_SEQUENCE after two successful writes. Incoming CSID events can continue until stream-off. Require at least N CSID starts and ends, exactly N VFE starts, updates and WM0 completions, and retain the error, guard and quiescence gates.

The wide active command ACKed, then the first position transaction NACKed on CCI1.1 (IRQ 20000000). Wide now waits 10 ms after that ACK in addition to the existing 10,010 us supply delay. This is a timing experiment. The trace cannot distinguish readiness from another cause of NACK. No retry, split write, extra reset or bus speed change was introduced. VCM trace entries precede each transfer and identify register, data and word flag. At infinity expect reg=02 data=0000 word=0 followed by reg=00 data=1970 word=1 (wire 00 19 70). If a NACK persists retain the trace and stop before further focus tests.

### Timing and packet evidence

* In stock com.qti.sensormodule.abra_qtech_imx766_wide.bin, record 17A5 at 688BB writes byte 00 to 02. Reference 17A8 explicitly names delayUs and resolves to 64 00 00 00 at 5CDC5, decimal 100 microseconds. The power record at 6887F separately encodes 10. RegisterParam at 68897 encodes one address byte, two data bytes, register zero and shift four. camera.qcom.so at 8CD9E0-8CDA00 copies widths and register and shifts the DAC by the field at +20 hex. UW at 4FFA8 uses register 03 and shift zero. Both use SID 0C. Stock frequency enums differ (wide 3, UW 1). EpiCam uses the same standard-mode timing on both masters, about 100 kHz from 37.5 MHz.
* The [AK7377 Linux RFC](https://patchew.org/linux/20251009-ak7377-driver-v1-0-29e4f6e16ed3%40fairphone.com/20251009-ak7377-driver-v1-2-29e4f6e16ed3%40fairphone.com/) agrees on registers, active code, shift, 10 ms power delay and 1 ms motion delay. The [AK7375 implementation](https://github.com/torvalds/linux/blob/master/drivers/media/i2c/ak7375.c) sends both position bytes in one transfer. Neither establishes a minimum 10 ms post-ACK delay for this module.

## Quick phone verification

Run each line separately from the directory containing the new CLI after loading the matching test driver. Stop on a nonzero exit or failed teardown. Use a stationary far chart for focus comparison and a moving subject for the ring.

~~~powershell
.\epicam.exe af-cal all
.\epicam.exe capture wide --focus 0 --trace
.\epicam.exe capture wide --focus 500 --trace
.\epicam.exe ring-test front --frames 2 --trace
.\epicam.exe ring-test front --frames 10 --bench-isp
.\epicam.exe ring-test uw --frames 10 --bench-isp
.\epicam.exe ring-test wide --frames 10 --bench-isp
~~~

For the first address handoff, a shorter run with `--frames 2 --trace` and then `--frames 4 --trace` can isolate a latch failure before wrap. To save comparable pictures and a rotated final frame, use these variants.

~~~powershell
.\epicam.exe capture wide far.raw --focus 0 --bmp far.bmp --bayer bggr
.\epicam.exe capture wide mid.raw --focus 500 --bmp mid.bmp --bayer bggr
.\epicam.exe ring-test uw --frames 10 --bench-isp --focus 500 --rotate 90 --raw uw.raw --bmp uw.bmp --nv12 uw.nv12
~~~

* Require PASS and two identical pairs of raw bytes per rear. Macro is LE16 at 0092 and infinity is LE16 at 0094. Reject erased, equal, unstable or out-of-range endpoints. A bus failure reports the CCI error. Invalid values report AF_CAL_INVALID. Neither case should enable VAF.
* Expect target I at 0 and signed-rounded midpoint at 500, then parked=1 and last=I. Optional `--focus-dac N` accepts unsigned 16-bit requests and clamps to the measured interval. Wide uses GPIO96 and 32-code steps, UW uses GPIO71 and 8-code steps. Compare sharpness before trying larger excursions.
* Require A B C D A B C D A B, ten SOF/RUP/DONE events, clean halt and teardown, changing hashes, zero drops, duplicates, overflows, guard errors and SMMU faults. Inspect DONE deltas near 33.3 ms and measured fps near 30. A successful command alone does not certify frame rate. Keep the trace on failure. If DMA is preserved because idle could not be established, restart before any further camera test.

## Implementation and limits

The passive KMDF request holds the existing hardware lock. Calibration uses only Q1 with explicit SIDs on CCI1. Focus uses one-byte register Q0 writes to SID 0C after validating the endpoints. The park path runs before sensor power-down, including after cancellation. The original sensor transactions remain separate.

The CB19 region starts at 0x00100000. WM0 keeps the dedicated 64 KiB header there. A starts at 0x00120000 and the slot spacing is 0x520000. The engine polls with a 1 ms high-resolution one-shot timer and checks cancellation on each iteration. It queues one update after both SOF and RUP, halts at the last accepted frame and samples only after DONE and displacement or halt. Slot MDLs synchronize cache before CPU reads. A full sync and all guard checks follow quiescence. The hash is sparse FNV-1a over active bytes. Mean Y is central, black-subtracted linear luma. These checks cannot prove every payload byte changed. Sticky hardware indications can coalesce. A long poll gap or ambiguous sequence aborts the run.

| Sensor | CFA | RAW10 pitch | FRAME_INC |
|---|---|---:|---:|
| Front | BGGR | 2880 | 0x4BF000 |
| Wide | BGGR | 2560 | 0x2D0000 |
| UW | GBRG | 2544 | 0x3BA000 |

The final frame is converted after streaming stops. The fixed-point core subtracts 64, interpolates Bayer samples, applies Q12 gains and the sRGB LUT, and writes limited-range BT.601 NV12 with averaged 2×2 chroma. The 16:9 crop becomes 1280×720 or 720×1280 at 90/270 degrees clockwise. RAW stays sensor-native with padding. NV12 is 1,382,400 bytes. The meter proposes bounded exposure, gain and white balance for the next frame. Only the software WB is used for preview. No closed-loop sensor writes occur. Compare the reported conversion time with 33.33 ms before committing to live conversion.

## Build and signatures

`src\build_epicam.cmd` with the requested CERT environment variable and EWDK 10.0.28000.0 produced BUILD_OK. ARM64 /W4 /WX, no warnings. `check_no_fp.py` counted 23,620 instructions, 0 floating-point and 413 using SIMD registers. InfVerif /w passed. Inf2Cat reported no errors or warnings.

SYS, EXE and CAT use the SHA-256 test signature from the configured `$env:CERT` test certificate. SignedCms.CheckSignature(true) passed for all three. SignTool /pa cannot establish trust because the self-signed spacewar test root is untrusted on this host. No trust stores were changed. The INF is covered by the catalog.

| File under build | SHA-256 |
|---|---|
| driver/EpiCam.sys | 7E153E9D0A70B961A2519C764885F735F3D5F59C282AD90FBC7085A5E2A84EF0 |
| driver/EpiCam.inf | F8E8052C6F2FCAEB481EF86F4A949CF09DB4A4E3651D8BE53F445B0785F75548 |
| driver/epicam.cat | 949B35F1CC407D42D90A3C594BBDB4C8439E42FB358159AA992433EB396E054F |
| epicam.exe | 1D8C0F43C1A00D154C35469188E1B06641CE0C3F3F4FAB61D71D9C0AD3B8E831 |

## Host verification

All 10 x64 ASan suites passed with 316,593,049 assertions including repeated per-pixel and register checks. The optional external ROM table comparison was skipped because EPI_SENSOR_FILES was unset. The full mutation_check.py --jobs 10 run detected 676/676 mutations (100%), including six new cases for extra and missing CSID events, a shortened wide wake delay and missing VCM trace data. Tests model both 3/2 and 3/3 CSID counts with two VFE frames and inject a first-position NACK.

| Suite | Checks |
|---|---:|
| clock_test | 2,524,891 |
| diag_test | 26,872 |
| probe_test | 5,283,739 |
| driver_test | 53,891,013 |
| cli_test | 132 |
| tool_test | 27,213,956 |
| rx_test | 173,010,041 |
| raw_test | 8,875 |
| stage_test | 39,427,073 |
| isp_test | 15,206,457 |

Concurrent with mutations, one x64 ASan conversion took 65.201 ms front, 57.277 ms wide and 64.368 ms UW. Measure ARM64 separately with --bench-isp.
