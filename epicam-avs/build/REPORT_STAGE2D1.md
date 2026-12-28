# Stage 2d-1 · EpiCamAvs 1.0.0.3 and EpiCam 1.0.1.0 · 2026-12-28

Both ARM64 packages are built and test-signed. Everything below was checked on the host only: no phone access, no Git commits.

**Read first**

1. **A 10x light step settles in 18 to 25 frames (0.6 to 0.8 s), not in 12.** The required two-frame wait allows one write every three frames, so 12 frames hold four writes, and 1.65^4 is only 7.4. I kept the requested control law. Steps of 0.6x and 1.6x settle in 9 to 10 frames. Nothing overshoots.
2. **The fast modes run above the voltage that EpiCam can guarantee.** In `camcc-yupik.c` the 600 MHz IFE Lite clock is only allowed at `VDD_NOMINAL`. EpiCam has no CX vote. The live-proven 400 MHz needs only `VDD_LOW`, as do the new 400 MHz CSID and CPHY_RX rates.
3. **CAMNOC stays at 150 MHz by default.** The only faster PLL0 rate is 400 MHz, which also needs `VDD_NOMINAL`. The peak load of 1.74 GB/s is below 150 MHz x 16 bytes = 2.4 GB/s (16 bytes per clock is an assumption). `--camnoc-400` allows an A/B test if a fast mode overflows.
4. **An autofocus sweep now takes about 85 frames (2.8 s)**, up from about 1.5 s, because of the requested three passes.

## 1. AE flicker

**Cause.** A write made while frame N is evaluated shows up in frame N+3 at the latest in this driver, because N+1 is already being exposed. Version 1.0.0.2 corrected on every frame, so it applied the same correction two or three times and then swung back.

**Fix** (`epicam_3a.c`)

- `AeWait = 2` after each write, after stream start and after a flash freeze.
- Adjusting starts at Y < 192 or Y > 260 and stops inside 208 to 244. The target is 225.
- Half of the way per write, limited to 166/256 to 422/256. Exposure lines rise first and gain falls first, so they do not work against each other.
- No write if the register codes stay the same.
- White balance waits for settled exposure, ignores Y < 16 and Y > 850, and has a dead band of 48.

**Simulation**, per sensor, with the real gain codes and a delay of 2 and 3 frames:

| Scene | Frames to final brightness | Writes |
|---|---:|---:|
| Steady, and noise from Y 193 to 259 | 0 | 0 |
| Light x 0.6 / x 1.6 | 9 to 10 | 3 |
| Light x 0.1 | 18 to 19 | 6 |
| Light x 10 | 24 to 25 | 8 |
| Start of stream at Y 40 | 15 to 16 | 5 |
| Start of stream, clipped | 24 to 25 | 8 |

Brightness was monotonic in every run, with no reversal and no write after settling. Mains-light banding is a different effect and is not addressed.

## 2. Changes from the live reports

**Autofocus.** Three passes: step 100 over the full range, step 25 within ±100, step 8 within ±24. The score is the squared green gradient in both directions over the central 40 %, divided by squared brightness. AE holds still during a sweep while Y is 80 to 500. A sweep starts only after AE has stopped moving. In simulation, with ±15 % light drift, noise and contrast loss, the result was at most 8 units from the peak.

**Camera stops showing video.** The cause on the phone is not known. These weak points were fixed:

- A poll gap over 32 ms no longer ends the stream. The driver drops the unclear frames and picks up again using register-update events. Tested with gaps of 32.5 to 400 ms on all sensors. Bus errors, overflow and SMMU faults still end it.
- The driver is only blocked until reboot if DMA is not proven quiet, the mapping is stuck, or the unmap failed.
- After a stream failure the engine restarts by itself, at most three times in a row. The next open also replaces a failed engine.
- Sleep: open pins are kept, and streaming restarts after D0 with up to four attempts.
- Threads now use kernel handles. Before, a handle made in one process could be waited on or closed from another.

The restart, sleep and handle changes are kernel code that the host tests do not execute. The resync relies on the write master staying in its old slot when no new address is queued. If it does not, a guard check ends the stream.

## 3. ISP and formats

`epc_isp_render_band` renders any even output size from a centered crop, integer only. Positions are nearest-neighbor with a bilinear 3x3 demosaic, so upscaling adds no detail. Three helper threads and the ISP thread render four bands. The bands match a single-threaded render byte for byte, and 1280x720 still matches the frozen reference.

| x64 release, median | One thread | Four threads |
|---|---:|---:|
| 1280x720 | 6.8 to 8.0 ms | 2.4 to 2.5 ms |
| 1920x1080 | 13.4 to 15.0 ms | 4.1 to 4.8 ms |

ARM64 speed is unknown until `avg_us` is read on the phone.

| Pin | NV12 at 30 fps, no rotation |
|---|---|
| Preview, Capture | 1920x1080, 1280x720 |
| Image | the same, plus 2304x1728 (Front) and 2032x1536 (Ultrawide) |

Each pin has its own size, and each active size is rendered once per frame. The allocator framing is set to the exact frame size per pin with `KsEdit`.

## 4. Sensor modes in EpiCam 1.0.1.0

All 14 tables match the stock `.bin` files in every register, value, width and delay (both front suppliers). `*` marks the unchanged default.

| Sensor | Mode | Size | fps | Settle | Pixel clock (MHz) | IFE / CSID, CPHY (MHz) | Frame bytes | Ring test |
|---|---|---|---:|---:|---:|---|---:|---|
| Front | 1* | 2304x1728 | 30.00 | 21 | 129.5 | 400 / 300 | 4,976,640 | yes |
| Front | 2 | 2304x1296 | 30.02 | 21 | 98.3 | 400 / 300 | 3,732,480 | yes |
| Front | 0 | 4608x3456 | 24.00 | 17 | 512.5 | 600 / 400 | 19,906,560 | yes |
| Wide | 3* | 2048x1152 | 30.02 | 26 | 211.8 | 400 / 300 | 2,949,120 | yes |
| Wide | 5 | 3840x2160 | 30.10 | 26 | 380.9 | 400 / 300 | 10,368,000 | yes |
| Wide | 1 | 4096x3072 | 30.10 | 26 | 676.3 | 600 / 400 | 15,728,640 | yes |
| Wide | 4 | 4096x2304 | 60.20 | 26 | 1352.7 | 600 / 400 | 11,796,480 | yes |
| Wide | 6 | 2048x1152 | 120.00 | 26 | 1388.8 | 600 / 400 | 2,949,120 | yes |
| Wide | 0 | 8192x6144 | 24.00 | 33 | 1352.8 | 600 / 400 | 62,914,560 | refused |
| UW | 4* | 2032x1536 | 30.07 | 27 | 322.6 | 400 / 300 | 3,907,584 | yes |
| UW | 2 | 4080x2296 | 30.00 | 27 | 491.5 | 600 / 400 | 11,718,784 | yes |
| UW | 1 | 4080x3072 | 30.00 | 27 | 542.7 | 600 / 400 | 15,679,488 | yes |
| UW | 3 | 3840x2160 | 60.01 | 26 | 696.3 | 600 / 400 | 10,368,000 | yes |
| UW | 0 | 8160x6144 | 15.00 | 27 | 558.4 | 600 / 400 | 62,717,952 | refused |

- **C-PHY rate table:** every Wide mode stays below 5.7 Gbit/s per trio (highest 4.63), so the proven rate settings apply to all.
- **UW mode 1:** the stock file names timing 5910 x 3158, but its registers set 5888 x 3156. EpiCam checks the register values.
- **Buffers:** sized per mode. Only the 50 MP ring exceeds the 160 MiB limit. Modes other than the defaults always go through the SMMU mapping.
- **Mode number in the IOCTL** is stock number + 1, so a missing value means the default and never the 50 MP mode 0.
- **Not known:** pixel clocks above 600 MHz need more than one pixel per IFE clock, so watch for overflow. The color order of the new modes is assumed. The 50 MP and 16 MP modes may deliver quad-Bayer data.

## 5. Verification

- Both builds: `/W4 /WX` with no warnings, 0 floating-point instructions (24,495 and 24,087 checked), `INF is VALID`, Inf2Cat clean. All signatures carry the requested certificate. Its root is not trusted on this PC, so Windows reports `UnknownError` here.
- All ten EpiCam ASan suites passed. Afterwards one redundant clock check was removed; `rx_test` and `cli_test` were repeated, the other eight were not.
- The EpiCamAvs suite passed (448 million checks). Parts whose tests were strengthened afterwards (policy, focus, bands, late) were repeated and passed.
- Mutation check: 734 of 735 deliberate bugs are noticed, combined over several runs. The survivor is the condition `step<=part` in `resync()`: no test shows that it is needed.

| File | SHA-256 |
|---|---|
| EpiCam.sys | 091fe143f46d9df72d7e8b5f5713f45adc5dbdaf327d46a515ac686c7198cdb4 |
| EpiCam.inf | 37adeb1895c34f7ac8437b0f6c9c9a0957cbacceb77caa6cca418db9fb47d873 |
| epicam.cat | a0ef9aa26d6c66de14d0a50e4db3ce43e3453fc2221b5030d47cf19184449e3e |
| epicam.exe | 0f6e791f308bd162ce61665ab682075f13ca099fcb83640f83b16c7e361ef65b |
| EpiCamAvs.sys | a392b0cc4949c2a8a87e734c7754aeed7017793beb10ac04cd6753f47e6ee415 |
| EpiCamAvs.inf | 8c1d04ef5d5d687fbf62492640ab18c9da8cd0311eea4543d46610c22c51306d |
| epicamavs.cat | a5c8db6887077cc9da67c6b87cbbf8660ccbeb696847e56650254bf7b254ea4b |

## 6. Phone runbook

Elevated PowerShell. Copy the three EpiCamAvs files to `C:\EpiCamAvs`, and the EpiCam files with `epicam.exe` to `C:\EpiCam`. Only one of the two drivers may be enabled at a time.

### A. EpiCamAvs 1.0.0.3

~~~powershell
Get-FileHash C:\EpiCamAvs\* -Algorithm SHA256
function Node([string]$id) { Get-CimInstance Win32_PnPEntity | Where-Object { $_.HardwareID -contains $id } }
if ((Node 'ROOT\EPICAM').ConfigManagerErrorCode -ne 22) { throw 'Disable EpiCam first' }
& C:\Tools\devcon.exe update C:\EpiCamAvs\EpiCamAvs.inf 'ROOT\EPICAMAVS'
(Node 'ROOT\EPICAMAVS').ConfigManagerErrorCode      # must be 0; restart if asked to
Start-Process 'microsoft.windows.camera:'
~~~

1. **Flicker:** on each camera, move between a lamp and a dark corner, then hold still for 30 s. Expect one smooth change and then no movement.
2. **1080p:** choose 1080p 30 fps, record 60 s on each camera, and take photos while previewing. Check size, colors and upright orientation.
3. **4:3 photos:** try 2304x1728 on Front and 2032x1536 on Ultrawide.
4. **Autofocus:** compare a near and a far object with the best manual focus.
5. **Endurance:** preview for 30 minutes with other load, then switch cameras ten times.
6. **Sleep:** sleep and resume with the camera open. The picture should return within about 3 s.
7. In WinDbg (`ed nt!Kd_IHVDRIVER_Mask 0xf`), read the line printed when the camera closes: `avg_us` below 33000, `quiet=1`, `kept=0`, `head=0`, `tail=0`, `gfsr=0`. `gaps` counts recovered poll gaps. If a stream failed, `result`, `at` and `value` say why.

### B. EpiCam 1.0.1.0, optional

~~~powershell
pnputil /disable-device "$((Node 'ROOT\EPICAMAVS').PNPDeviceID)"
if ((Node 'ROOT\EPICAMAVS').ConfigManagerErrorCode -ne 22) { throw 'EpiCamAvs is still enabled' }
pnputil /enable-device "$((Node 'ROOT\EPICAM').PNPDeviceID)"
& C:\Tools\devcon.exe update C:\EpiCam\EpiCam.inf 'ROOT\EPICAM'
Set-Location C:\EpiCam
.\epicam.exe modes
.\epicam.exe ring-test wide --frames 30              # the proven default first
~~~

For each mode run these in order, and go on only after exit code 0:

~~~powershell
.\epicam.exe rx-check wide --mode 5
.\epicam.exe capture wide w5.raw --mode 5 --bmp w5.bmp --all-bayer
.\epicam.exe ring-test wide --mode 5 --frames 60
~~~

| Order | Modes | Why here |
|---|---|---|
| 1 | front 2, wide 5 | proven clocks, only size and timing are new |
| 2 | uw 2, uw 1, front 0 | first use of 600 MHz |
| 3 | wide 1, uw 3 | more bandwidth |
| 4 | wide 4, wide 6 | 4K60 and 120 fps, highest rates |
| 5 | uw 0, wide 0 | 50 MP, `rx-check` and `capture` only |

- **Pass:** `OK`, guards intact, `overflow=0`, `GFSR=00000000`, `drops=0`, and an fps value close to the table.
- **Overflow or DMA_ERROR in a fast mode:** repeat once with `--camnoc-400`. If it still fails, the likely limits are CX voltage or IFE Lite throughput.
- **NOT_QUIET or GUARD_BROKEN:** restart the phone before anything else.
- **Afterwards:** disable `ROOT\EPICAM`, then enable `ROOT\EPICAMAVS`.
