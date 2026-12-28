# Stage 2d-2 · EpiCamAvs 1.0.0.4 · 2026-12-28

The ARM64 package is built and test-signed. It was checked on the host only: 1.0.0.4 has not run on the phone, and there are no Git commits. `EpiCam` 1.0.1.0 was not rebuilt; its live-proven files are untouched.

**Read first**

1. **ARM64 speed decides whether 4K30, 1080p60 and 720p120 are smooth.** A 4K frame takes 13 to 14 ms on this PC with eight threads and has 33 ms on the phone. If the phone is slower than that, frames are skipped; the stream does not stop. Read `avg_us` and `skipped` (section 5).
2. **Opening a pin that needs a larger or faster sensor mode restarts the sensor.** Pins that already stream pause briefly and torch goes off. The mode is chosen from all connected pins, so this only happens if a pin is connected later.
3. **A 12.5 MP photo beside 60 or 120 fps video is scaled up** from the video mode (cropped to 4:3 first). No sensor mode has both, and the rate takes priority as ordered. The same applies to a 4K photo beside 120 fps.
4. **The preview may stall for a few frames during a 12.5 or 16 MP photo**, because the same threads develop the photo (19 to 23 ms on this PC).

## 1. Formats

All are NV12, not rotated, PLD rotation 0. Each camera has its own pin descriptors.

| Camera | Preview and Capture | Photo |
|---|---|---|
| Front | 1920x1080 and 1280x720 at 30 | 4608x3456, 2304x1728, 1920x1080, 1280x720 |
| Rear Wide | 3840x2160 at 30; 1920x1080 at 60, 30; 1280x720 at 120, 60, 30 | 4096x3072, 3840x2160, 1920x1080, 1280x720 |
| Rear Ultrawide | 3840x2160 at 30; 1920x1080 at 60, 30; 1280x720 at 60, 30 | 4080x3072, 3840x2160, 2032x1536, 1920x1080, 1280x720 |

1080p30 stays first in every list, so apps that take the default do not get 4K. Frame intervals are 333333, 166667 and 83333, with a tolerance of 100 (10 µs).

## 2. Sensor mode

| Camera | Connected pins ask for | Stock mode |
|---|---|---|
| Front | larger than 2304x1728 | 0 (4608x3456) |
| | larger than 1920x1080 | 1 (2304x1728) |
| | otherwise | 2 (2304x1296) |
| Wide | 120 fps | 6 (2048x1152, 120 fps) |
| | 60 fps | 4 (4096x2304, 60 fps) |
| | higher than 2160 lines | 1 (4096x3072) |
| | larger than 2048x1152 | 5 (3840x2160) |
| | otherwise | 3 (2048x1152) |
| Ultrawide | 60 fps | 3 (3840x2160, 60 fps) |
| | higher than 2296 lines | 1 (4080x3072) |
| | larger than 2032x1536 | 2 (4080x2296) |
| | otherwise | 4 (2032x1536) |

A running mode stays if it covers the new needs. It does not switch down until the last pin stops.

## 3. What changed

- **Ring:** the size comes from `epc_layout_of` for the selected mode, as in EpiCam 1.0.1.0. The largest is Front mode 0, about 82 MiB.
- **Picture memory:** allocated per size when a pin needs it, up to 23.9 MB each. A pending photo has its own copy. Large photo sizes are only rendered after a trigger.
- **Slower pins:** a 30 fps pin beside 60 or 120 fps gets every second or fourth sensor frame.
- **ISP:** eight threads share 16 bands, and fast cores take more bands than slow ones. Version 1.0.0.3 used four fixed bands.
- **Poll timer:** 0.5 ms for 60 and 120 fps, 1 ms otherwise.
- **Exposure:** limits come from the selected mode. Ultrawide starts at 80 % of its limit in every mode. Manual exposure keeps the same time when the mode changes.
- **Autofocus:** the wait after a lens move is a time (about 67 ms), so 4 frames at 60 fps and 8 at 120 fps.
- **Front mode 0:** the stock file says 24 fps, the phone measured 30.00. The shared mode table now uses 30, because the limit for a missed frame was too long (40 ms). The next EpiCam build will pick this up.

## 4. Verification

- Build: `/W4 /WX` with no warnings, 24,991 instructions with 0 floating-point, `INF is VALID`, Inf2Cat clean. SYS and CAT carry the requested certificate. No thumbprint is in the sources.
- EpiCamAvs ASan tests passed: format lists and intersection rules, the mode table above, ring sizes, frame rates, all nine non-default modes from start to clean stop, poll gaps at 30 and 120 fps, and byte-equal bands for every format.
- The test programs run for about 14 s (10 s ASan, 4 s benchmark). With compiling the script takes 28 s.
- All ten EpiCam suites were run once because the shared mode table changed. All passed.
- No mutation check, as ordered. Pin restarts, threads and KS calls are not executed by the host tests.

| Benchmark, x64 release, median | Mode | One thread | Eight threads |
|---|---:|---:|---:|
| Wide 3840x2160 at 30 | 5 | 56.1 ms | 13.3 ms |
| Wide 1920x1080 at 60 | 4 | 18.7 ms | 4.6 ms |
| Wide 1280x720 at 120 | 6 | 7.4 ms | 2.0 ms |
| Wide 1920x1080 at 30 | 3 | 14.7 ms | 3.2 ms |
| Wide 4096x3072 photo | 1 | 101.2 ms | 19.0 ms |
| Ultrawide 3840x2160 at 30 | 2 | 69.6 ms | 13.8 ms |
| Ultrawide 1920x1080 at 60 | 3 | 22.5 ms | 4.5 ms |
| Ultrawide 4080x3072 photo | 1 | 101.9 ms | 19.7 ms |
| Front 4608x3456 photo | 0 | 114.7 ms | 22.7 ms |

| File | SHA-256 |
|---|---|
| EpiCamAvs.sys | baa67826f36f33d5fa13b1854e7293ca1dd2b0b7b7e19b0f039a8c4c11ad829b |
| EpiCamAvs.inf | 34add17226aa7ad96bfd361e22e1d76d66b4b20f88b98532355214fb835f7824 |
| epicamavs.cat | 8e9055857778c39c2ca84063abe48dcd8ad83ba45eab4a5a2f846a7172ce3a0d |

## 5. Phone runbook

Keep the 1.0.0.3 package for rollback. In elevated PowerShell, with the three files in `C:\EpiCamAvs`:

~~~powershell
Get-FileHash C:\EpiCamAvs\* -Algorithm SHA256
function Node([string]$id) { Get-CimInstance Win32_PnPEntity | Where-Object { $_.HardwareID -contains $id } }
if ((Node 'ROOT\EPICAM').ConfigManagerErrorCode -ne 22) { throw 'Disable EpiCam first' }
& C:\Tools\devcon.exe update C:\EpiCamAvs\EpiCamAvs.inf 'ROOT\EPICAMAVS'
(Node 'ROOT\EPICAMAVS').ConfigManagerErrorCode      # must be 0; restart if asked to
Start-Process 'microsoft.windows.camera:'
~~~

1. **Default:** open each camera at 1080p30. It must look as in 1.0.0.3.
2. **Photos:** take 16 MP on Front and 12.5 MP on both rears. Check pixel size, color, orientation, and that the preview continues.
3. **Colors at 16 MP:** if there is a grid pattern or wrong color, the mode delivers quad-Bayer data. Use 2304x1728 and report it.
4. **Video:** record 30 s each of 1080p60, 720p120 and 4K30 on Wide, then 1080p60 and 4K30 on Ultrawide. Check the real frame rate of the files.
5. **Switching:** change resolution and camera ten times, once with torch on.
6. **Heat:** record 4K30 for 5 minutes and watch for falling frame rate.
7. In WinDbg (`ed nt!Kd_IHVDRIVER_Mask 0xf`), read the line printed when the camera closes:

| Field | Expected |
|---|---|
| `mode` | the stock mode from section 2 |
| `avg_us` | below 33000 at 30 fps, 16600 at 60, 8300 at 120 |
| `skipped`, `gaps` | close to 0 |
| `quiet`, `kept`, `head`, `tail`, `gfsr` | 1, 0, 0, 0, 0 |

If `avg_us` is too high for 4K30, the next step is a faster path for unscaled pictures.
