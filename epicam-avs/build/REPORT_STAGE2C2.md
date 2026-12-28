# EpiCamAvs 1.0.0.2 · Stage 2c-2 · 2026-12-28

**ARM64 test package for Nothing Phone (1), SM7325.** This revision was built and verified offline. No phone changes or Git commits. The coordinator reports that 1.0.0.1 streamed and switched all three cameras in Windows Camera, recorded video, focused, drove torch and flash, and saved a uniformly lit flash photo without a crash or SMMU fault. The reported issues were sideways output, intermittent first shutter and slow, dim startup.

## What changed in 1.0.0.2

* Every pin now advertises and accepts only **1280×720 NV12 at 30 fps**. All sensors use 0° in the miniport. PLD rotation stays zero with front and back panels distinguished. The reported 720×1280 rear JPEGs had EXIF orientation 6 on pixels already corrected to portrait. Removing the driver transpose leaves posture correction to Windows. [Microsoft orientation guidance](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/camera-device-orientation) recommends landscape output on portrait-primary devices. The [CameraStarterKit rotation helper](https://github.com/microsoft/Windows-universal-samples/blob/main/Samples/CameraStarterKit/cs/CameraRotationHelper.cs) uses a portrait offset and reverses rotation for mirrored front preview. This supports testing 0° first. A sideways front preview alone cannot establish the direction of the saved front file rotation. If Windows applies 270° CW to front, 0° is correct. If it applies 90° CW to front, 180° in the driver would be required for the measured 270° mount. Test preview and saved files separately before changing this.
* Still SET accepts zero to clear or any mode containing the trigger bit, including 0x0C. An owned PAUSE or RUN pin can arm. The first eligible frame is retained in a separate NV12 buffer until RUN and a queued IRP. Still pointer arrival wakes the ISP thread independently of new SOFs. A new request can replace an unconsumed trigger after two seconds. The WDK and [AVSCamera sensor simulation](https://github.com/microsoft/Windows-driver-samples/blob/main/avstream/avscamera/sys/SensorSimulation.cpp) distinguish a software Trigger and IndependentImagePin (advertised mask 0x48) from external hardware trigger enable, which is not implemented. [PHOTOMODE](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/ksproperty-cameracontrol-extended-photomode) GET returns the image pin, normal mode, zero history and async capability. SET additionally tolerates filter scope and signals completion without requesting a photo.
* Group hold programs 2× analog gain and initial lines 0x06EC, 0x0820 and 0x0F00 before stream-on. Live AE targets Y=238 with deadband 220–255, half damping near target and a 0.5–2× product correction outside it. AE continues through AF when outside 188–288. Continuous focus starts after five frames. Optional digital boost was omitted to keep the existing ISP transfer and highlight behavior. The synthetic exposure test covers a dark scene reaching the target band within five updates. Real sensor latency and indoor appearance still need measurement.

## Package and reproducibility

From spacewar-camera in PowerShell, with EWDK 10.0.28000.0 at H: and the test key in CurrentUser\My, run these commands individually and require exit code zero.

~~~powershell
$env:EWDK = 'H:'
$env:CERT = '<SHA-1 thumbprint of your test certificate>'
.\epicam-avs\src\build_epicam_avs.cmd
.\epicam-avs\tests\build_host_tests.cmd
$env:EPI_SENSOR_FILES = (Resolve-Path ..\stock-rom\vx\lib64\camera).Path
.\epicam\tests\build_host_tests.cmd
~~~

The final build log ends in BUILD_OK. MSVC /kernel /W4 /WX passed with zero warnings. The PE Machine is AA64, file version 1.0.0.2. Dumpbin showed ks.sys imports including KsInitializeDriver and KsCreateFilterFactory. check_no_fp.py found **22,654 instructions, 0 floating-point arithmetic instructions and 424 referencing SIMD registers**. InfVerif /w /v returned INF is VALID. Inf2Cat passed without errors or warnings for 10_CO_ARM64, 10_NI_ARM64 and 10_GE_ARM64.

SignTool signed the SYS before catalog generation, then signed the CAT with SHA-256. SignedCms.CheckSignature(true) verified the embedded SYS signature and CAT signature and both signer thumbprints matched CERT. The test root is untrusted on this build host. This cryptographic signature check does not establish chain trust or guarantee Windows Code Integrity acceptance on the target. The INF is catalog-covered. Keep the PDB on the debugging host.

| File in build\driver | SHA-256 |
|---|---|
| EpiCamAvs.sys | 6704EC47D1BA0900AF06D0DFFAE55CC3C35D99B0487FE99E2A9EC0C9D024551D |
| EpiCamAvs.inf | 9A56C2683126B267699C52A210E0BEB2CBBB47F69898A597F39913C908EF5189 |
| epicamavs.cat | DA62DF3643765F86E2F8D4B415F9BD0FCA9DED8D8CCF13F35422350D7B470A2F |

## Implementation and limits

* One root Camera device publishes Front, Rear Wide and Rear Ultrawide with stable reference GUIDs and three categories per filter. The camera symbolic link gets the 20-byte PLD before publication. Panel is 0x24 front and 0x2C rear with rotation zero. Enumeration and property GETs do not start hardware. Pin ACQUIRE reserves the shared engine, PAUSE starts it, RUN delivers frames. A second sensor is busy until the last owner stops. There is one instance per pin ID on the active camera.
* PollThread drives the existing CCI, Lite0 and CB19 path from a high-resolution timer. The nonpaged ring uses IOVA 0x00100000 for the header and 0x00120000 + slot × 0x520000 for WM0. DONE plus subsequent SOF and register update establish displacement. A slot held by IspThread is excluded from queue selection. A poll gap of 32 ms, ambiguous sequence, bus fault or SMMU fault stops capture. IspThread skips stale work, renders one shared landscape frame, and copies to locked KS clones. Presentation timestamps use the sampled SOF with the pin clock when available. Stop drains both threads, parks the lens, resets hardware and releases the mapping if quiet. A failed reset or unmap retains the DMA allocation and blocks reuse. Reboot after quarantine.
* Both clock checks now wait up to 2 ms for the clock-off mask to clear. The 3A loop uses a central meter, bounded integration, neutral-sample Q12 smoothing and group hold with release attempted even after write failure. Exposure limits come from the selected modes, 0x06EC, 0x0840 and 0x1030 lines. Manual exposure is log2 seconds, -14 to -5. Manual gain is Q8, 256 to 4096 on front (16×) and 256 to 8192 on rear (32×). The legacy diagnostic ABI and register limits remain unchanged.
* Local stock QTech sensor libraries under stock-rom/vx/lib64/camera were checked separately from the register tables. IMX471 at 0x395C–3978 uses floor(1024 × (1 − 1/g)), capped at 960. IMX766 at 0x3A2C–3A50 uses floor(16384 × (1 − 1/g)), with stock limit 16128 at 0x73D8. S5KJN1 at 0x3960 uses floor(32 × g), stock limit 2048 at 0x63D0. The corresponding live register limits are 960, 15872 and 1024. Sony gets high then low bytes, Samsung gets words. Group-hold timing while streaming still requires device verification.
* Rear AF validates both EEPROM reads at 0x92 and 0x94. Invalid calibration fails rear startup before lens travel. The search measures central green edge energy in 200-unit steps and refines in 40-unit steps. Two displaced frames are ignored after motion. Continuous AF waits for initial metering and retriggers after six significant contrast changes. Manual Kelvin uses an approximate 2500–8000 K curve. Neither that curve nor scene-change thresholds have been calibrated on this phone.
* Normal PHOTOMODE is pin 2. A separate VIDEO_CONTROL trigger requests one still without interrupting preview. Rear torch requires a prepared engine. A software-timed 300 mA, 150 ms pulse is requested on ON or dark AUTO (meter below 75), with the next qualifying SOF at least 34 ms after a successful request. EpiFlash owns the safety timer. Missing or busy flash can give an unlit photo. Hardware flash sync, banding, external torch contention and cooldown behavior remain hardware tests. Avoid simultaneous use of the standalone light client.
* AVStream references used for review include [factory creation](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/nf-ks-kscreatefilterfactory), [device mutex ownership](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/device-mutex-in-avstream) and [stream pointer cloning](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ks/nf-ks-ksstreampointerclone). The host tests exercise portable policies, simulated MMIO/CCI/DMA, mocked IOCTL construction and static INF/descriptor consistency. They do not execute ks.sys, kernel scheduling, PnP, real EpiFlash IO or FrameServer.

## Verification results

See build.log, tests.log and regression.log in this directory. The new ASan suite passed 12,720,291 checks covering landscape acceptance, portrait rejection, trigger modes, rearm timing, gain ceilings, startup writes, AE convergence and size queries, PLD bytes, ownership and fan-out policy, mode validation, mocked light requests, synthetic focus convergence and hysteresis, the three sensor paths, 1,750 µs clock transients, slot protection, group-hold failure, cancellation, parking and restoration. The interface checker matched three reference GUIDs, all nine registrations, names, proxy, categories and publication order.

The release benchmark passed 144 checks. Median microseconds over five runs per configuration on x64 /O2, old scalar oracle → tiled integer implementation, comparing every NV12 byte on deterministic pseudorandom RAW10.

| Camera | 0° | 90° | 180° | 270° |
|---|---:|---:|---:|---:|
| Front | 16584 → 8998 | 16496 → 9389 | 16452 → 8762 | 16867 → 9406 |
| Rear Wide | 17036 → 7830 | 16932 → 7401 | 16802 → 8037 | 15964 → 9333 |
| Rear Ultrawide | 16398 → 9224 | 16504 → 9997 | 19681 → 11135 | 18821 → 10612 |

The earlier 38–42 ms figure was not reproduced in this release configuration. The measured comparison used both implementations under the same compiler flags. ASan timings for the new converter ranged from 43.3 to 50.2 ms in the regression run. **ARM64 below 20 ms and sustained 30 fps through AVStream remain unverified**.

All ten original ASan suites passed **347,434,323 checks**. The optional stock module comparisons matched both front suppliers and both rear sensors.

| Suite | Checks |
|---|---:|
| clock_test | 2,524,891 |
| diag_test | 26,872 |
| probe_test | 5,283,739 |
| driver_test | 53,885,613 |
| cli_test | 132 |
| tool_test | 27,213,308 |
| rx_test | 203,867,434 |
| raw_test | 8,875 |
| stage_test | 39,416,993 |
| isp_test | 15,206,466 |

## Phone installation and rollback

Use only the prepared Windows 11 ARM64 Nothing Phone (1) lab target with the matching test certificate, test-signing configuration, working qcsmmu7325 provider and recovery access. Keep EpiFlash 1.0.0.2 installed for light tests. Copy the three hashed package files to C:\EpiCamAvs and an ARM64 WDK DevCon to C:\Tools\devcon.exe. Close all camera clients. Never run the diagnostic driver or any other camera driver against these resources concurrently.

In elevated PowerShell on the phone run each block separately. Stop on a mismatch or error. If a restart is required, restart and recheck device state before proceeding.

~~~powershell
Set-Location C:\EpiCamAvs
Get-FileHash .\EpiCamAvs.sys,.\EpiCamAvs.inf,.\epicamavs.cat -Algorithm SHA256
function Get-CameraRoot([string]$id) {
    Get-CimInstance Win32_PnPEntity | Where-Object { $_.HardwareID -contains $id }
}
$old = @(Get-CameraRoot 'ROOT\EPICAM')
if ($old.Count -ne 1) { throw 'Inspect diagnostic devnodes before continuing' }
pnputil /disable-device "$($old[0].PNPDeviceID)"
$old = @(Get-CameraRoot 'ROOT\EPICAM')
if ($old.Count -ne 1 -or $old[0].ConfigManagerErrorCode -ne 22) { throw 'EpiCam must be disabled' }
sc.exe query EpiCam
sc.exe query EpiFlash
~~~

Require the old diagnostic service to be stopped. For first install only, create exactly one root node. [DevCon install](https://learn.microsoft.com/en-us/windows-hardware/drivers/devtest/devcon-install) creates another node each time. Use the update branch on a subsequent package change.

~~~powershell
$new = @(Get-CameraRoot 'ROOT\EPICAMAVS')
if ($new.Count -eq 0) {
    & C:\Tools\devcon.exe install C:\EpiCamAvs\EpiCamAvs.inf 'ROOT\EPICAMAVS'
} elseif ($new.Count -eq 1) {
    & C:\Tools\devcon.exe update C:\EpiCamAvs\EpiCamAvs.inf 'ROOT\EPICAMAVS'
} else { throw 'Duplicate camera nodes' }
$new = @(Get-CameraRoot 'ROOT\EPICAMAVS')
if ($new.Count -ne 1 -or $new[0].ConfigManagerErrorCode -ne 0) { throw 'Check Device Manager and setupapi.dev.log' }
pnputil /enum-devices /instanceid "$($new[0].PNPDeviceID)" /drivers /interfaces
sc.exe query EpiCamAvs
devmgmt.msc
Start-Process 'ms-settings:privacy-webcam'
~~~

Confirm one healthy Cameras-class devnode named Nothing Phone (1) Cameras with version 1.0.0.2. It should publish three camera interfaces, each with separate video and capture registrations. Confirm camera access for Windows Camera and desktop apps. Inspect %windir%\inf\setupapi.dev.log and the CodeIntegrity Operational log on failure. Do not bypass policy to resolve a signature error.

## Live acceptance checklist

1. With kernel debugging available, load the matching PDB and enable IHVDRIVER information messages in WinDbg with **ed nt!Kd_IHVDRIVER_Mask 0xf**. Record the original mask first and restore it after testing. Capture the EpiCamAvs summary when the last pin closes. Check quiet=1, kept=0, teardown=0, unmap=0, head=0, tail=0, gfsr=0, no CB19 fault bits and parked=1 on both rears. A cancellation at shutdown can report result=2. Stop on unexpected faults, failure to park, a hung stream or quarantine. Reboot before any further driver change if DMA state is uncertain.
2. Launch Camera with **Start-Process 'microsoft.windows.camera:'**. During preview run **Get-Service FrameServer** and **Get-WinEvent -ListLog '*CameraFrameServer*'**. Inspect any available channel with **Get-WinEvent -LogName '<channel>' -MaxEvents 30**. Confirm no repeated service restart, black output or initialization error.
3. Cycle **Nothing Phone (1) Front → Rear Wide → Rear Ultrawide → Front** ten times. Identify each by covering the lens. Point each sensor at an asymmetric chart with TOP and LEFT labels. Verify upright preview and EXIF-aware JPEG display in portrait and both landscape postures. Inspect the raw pixel dimensions and EXIF orientation of each saved JPEG, particularly front. Confirm the intended total portrait corrections of front 270° CW and both rears 90° CW. Verify captured files independently of preview mirroring. Use a Media Foundation or KS test client to select 1280×720 NV12 at interval 333333 on each pin. Check 1,382,400 bytes, monotonic PTS, correct chroma and no unexpected rotation. Check OBS and a browser camera selector.
4. Run preview for 60 seconds per sensor with motion and changing lighting. Record video and take still photos during preview. Try the first shutter immediately after opening each camera with flash off, then repeat after AF settles. Check one saved file per trigger and no preview halt. With a KS client trigger while paused, transition to RUN, delay the buffer and verify delivery. Exercise mode 0, 8 and 12, then withhold the buffer for over two seconds and re-arm. Compare first-frame brightness and the first five frames under fixed indoor lighting. Test simultaneous preview, capture and still with one camera. Open a different sensor concurrently through direct KS and expect device busy. Stop all streams, then verify switching succeeds. Compare delivered cadence to 30 fps and inspect avg_us, peak_us and skipped on shutdown.
5. Test exposure AUTO then manual -7 and -5, Q8 gain 256 and 512, brightness ±25 and manual Kelvin 3000 and 6500, then restore AUTO. Rear manual 0, 500 and 1000 should traverse the measured range. The supplied sample at 500 corresponds to Wide 1941 and UW 478. Test AUTO completion, continuous near/far reacquisition, LOCK and cancellation. Check focus state events with a KS control client if Camera hides the controls. Front must omit AF and light controls.
6. Rear torch ON then OFF should produce 150 mA and extinguish on close. Try flash OFF, ON and AUTO in bright and dim scenes. Verify a bounded pulse, uniform saved rows, preview continuity and cooldown. With all pins closed, repeat without EpiFlash available to verify unlit capture. Sleep and resume during preview, reopen Camera and check all three sensors. Repeat during torch and AF movement. Confirm no lingering light, stale buffers, bugchecks or SMMU faults.
7. To roll back after a clean stop, close clients, wait for teardown and run the commands below. Keep the diagnostic driver disabled until the new service has stopped and the node is disabled. [PnPUtil syntax](https://learn.microsoft.com/en-us/windows-hardware/drivers/devtest/pnputil-command-syntax) covers instance-specific control.

~~~powershell
$new = @(Get-CameraRoot 'ROOT\EPICAMAVS')
if ($new.Count -ne 1) { throw 'Inspect camera nodes' }
pnputil /disable-device "$($new[0].PNPDeviceID)"
if ((Get-CameraRoot 'ROOT\EPICAMAVS').ConfigManagerErrorCode -ne 22) { throw 'AVStream still enabled' }
sc.exe query EpiCamAvs
# Only after confirming STOPPED and successful quiescence
$old = @(Get-CameraRoot 'ROOT\EPICAM')
if ($old.Count -ne 1) { throw 'Inspect diagnostic nodes' }
pnputil /enable-device "$($old[0].PNPDeviceID)"
~~~

