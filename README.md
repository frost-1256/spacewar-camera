# spacewar-camera

Independent open-source **3-camera AVStream & PM8350C Flash/Torch** driver stack for the **Nothing Phone (1) (`spacewar`, Qualcomm SM7325)** running Windows 11 ARM64, based on reverse engineering. Not affiliated with Nothing or Qualcomm.

## Live-Proven Components (Windows 11 ARM64 22H2 & 26H2 `26300.10253`)

| Component | Version | Hardware ID | Role & Live Hardware Status |
|---|---:|---|---|
| **`EpiFlash.sys`** + `epiflash.exe` | `1.0.0.3` | `ROOT\EPIFLASH` | PM8350C Flash LED driver (`SPMI` PPID `0x2EE`, APID `152`, LED 0 = ch 0+3 `CHANNEL_ENABLE=0x09`). Torch `10–300 mA` (10 min & display-off auto-shutoff), flash strobe `100–1000 mA` (`10–500 ms` HW safety timer), and kernel-level reverse-charging boost interlock with `EpiPort`. **Live-proven.** |
| **`EpiCamAvs.sys`** | `1.0.0.9` | `ROOT\EPICAMAVS` | Native Windows 11 AVStream (`ks.sys`) 3-camera driver (`Front IMX471`, `Rear Wide IMX766`, `Rear Ultrawide S5KJN1`). 8-thread 16-band integer ISP (0 FP), zero-flicker damped AE, 3-pass precision AF (`AK7377` / `DW9800W` + EEPROM cal), still-photo green-tint and shutter-focus-blur fixes (`1.0.0.9`), factory QSC 50 MP (`8192×6144`), Quad-Bayer 50 MP UW (`8160×6144`) & 16 MP Front (`4608×3456`), 4K 30 fps, 1080p 60 fps, 720p/1080p 120 fps (`HighFrameRate` profile), native Windows Camera Flash/Torch via `\Device\EpiFlash`, upright portrait/landscape orientation, sleep/resume recovery. **Live-proven in Windows 11 Camera.** |
| **`EpiCam.sys`** + `epicam.exe` | `1.0.1.0` | `ROOT\EPICAM` | Diagnostic & bring-up driver/CLI (`diag`, `clock-check`, `probe`, `af-cal`, `rx-check`, `capture`, `ring-test`, `modes`). Live-proven across all 3 cameras and all 14 stock sensor modes (including 4K 60 fps, 120.23 fps, and 50 MP raw capture). **Do not run concurrently with `EpiCamAvs.sys`.** |

## Cameras & Modes (Live-Proven on Nothing Phone (1))

| Camera | Sensor / Link | AF / EEPROM | Windows Camera Video & Photo Modes (`EpiCamAvs 1.0.0.9`) |
|---|---|---|---|
| **Nothing Phone (1) Front** | Sony `IMX471` (16 MP, 4L D-PHY, `BGGR`) | Fixed focus / `P24C64F` (`0x52`) | Video: `1080p30`, `720p30` · Photo: **`16 MP`** (`4608×3456`, Quad-Bayer), `4 MP`, `1080p`, `720p` |
| **Nothing Phone (1) Rear Wide** | Sony `IMX766` (50 MP, 3-trio C-PHY, `BGGR`) | `AK7377` (`0x0C`, GPIO96) / `P24C128E` (`0x50`, QSC at `0x1E30`) | Video: **`4K30`**, **`1080p60`**, `1080p30`, `720p60`, `720p30` + **`1080p120` / `720p120`** (`HighFrameRate`) · Photo: **`50 MP`** (`8192×6144`, factory QSC), **`12.5 MP`**, `4K`, `1080p`, `720p` |
| **Nothing Phone (1) Rear Ultrawide** | Samsung `S5KJN1` (50 MP, 4L D-PHY, `GBRG`) | `DW9800W` (`0x0C`, GPIO71) / `P24C128E` (`0x51`) | Video: **`4K30`**, **`1080p60`**, `1080p30`, `720p60`, `720p30` · Photo: **`50 MP`** (`8160×6144`, Quad-Bayer), **`12.5 MP`**, `4K`, `3.1 MP`, `1080p`, `720p` |

> **Note on 120 fps in Windows 11:** `EpiCamAvs` exposes `1280×720@120` and `1920×1080@120` via `KSCAMERAPROFILE_HighFrameRate` (verified via `MediaCapture.FindAllVideoProfiles`), usable by Media Foundation / OBS / high-frame-rate capture apps. The built-in Windows 11 Camera UI currently caps its own Video quality dropdown at 60 fps.

## Repository Layout

- `src/`, `tests/`, `build/REPORT_STAGE1.md` — `EpiFlash.sys` + `epiflash.exe` + [PM8350C_FLASH_SPEC.md](src/PM8350C_FLASH_SPEC.md) + [epiflash_ioctl.h](src/epiflash_ioctl.h)
- `epicam/src/`, `epicam/tests/`, `epicam/build/REPORT_STAGE2*.md` — Shared portable camera core (`epicam_core`), `EpiCam.sys`, `epicam.exe`, [CAMERA_STAGE2_SPEC.md](epicam/src/CAMERA_STAGE2_SPEC.md), [CAMERA_STAGE2C_AF_AVSTREAM_SPEC.md](epicam/src/CAMERA_STAGE2C_AF_AVSTREAM_SPEC.md)
- `epicam-avs/src/`, `epicam-avs/tests/`, `epicam-avs/build/REPORT_STAGE2*.md` — `EpiCamAvs.sys` native Windows 11 AVStream 3-camera driver

## Safety & Prerequisites

- Requires Windows 11 ARM64 on Nothing Phone (1) with test signing enabled and the stock `qcsmmu7325.sys` MMUI provider running (`CB19` Stage-1 mapping).
- **Never run `EpiCam.sys` (`ROOT\EPICAM`) and `EpiCamAvs.sys` (`ROOT\EPICAMAVS`) enabled at the same time** — both own Titan Lite0 / CCI / `CB19`.
- **Never run `EpiFlash.sys` alongside `qccamflash7325.sys`**, and never look directly into the LEDs.

## Build (Windows + EWDK 10.0.28000.0)

```powershell
$env:EWDK = 'H:'
$env:CERT = '<SHA-1 thumbprint of your CurrentUser\My test-signing certificate>'

# 1. Flashlight / Flash driver + CLI
.\src\build_epiflash.cmd
.\tests\build_host_tests.cmd

# 2. Diagnostic camera driver + CLI
.\epicam\src\build_epicam.cmd
.\epicam\tests\build_host_tests.cmd

# 3. Native Windows 11 AVStream 3-camera driver
.\epicam-avs\src\build_epicam_avs.cmd
.\epicam-avs\tests\build_host_tests.cmd
```

All three ARM64 kernel drivers compile under `/W4 /WX` with 0 warnings, 0 floating-point instructions (`check_no_fp.py`), valid INFs (`InfVerif /w`), and clean catalogs (`Inf2Cat`).

## License

MIT — see [LICENSE](LICENSE).
