# spacewar-camera

Independent open-source 3-camera AVStream and PM8350C Flash/Torch driver stack for the Nothing Phone (1) (`spacewar`, Qualcomm SM7325) on Windows 11 ARM64 (22H2 & 26H2 `26300.10253`). Based on reverse engineering; not affiliated with Nothing or Qualcomm.

## Components

| Component | Version | Hardware ID | Role |
|---|---:|---|---|
| `EpiFlash.sys` + `epiflash.exe` | `1.0.0.3` | `ROOT\EPIFLASH` | PM8350C Flash/Torch driver (`SPMI` PPID `0x2EE`, APID `152`). Torch `10–300 mA` (10 min & display-off shutoff), flash `100–1000 mA` (`10–500 ms` HW timer), and kernel boost interlock with `EpiPort`. |
| `EpiCamAvs.sys` | `1.0.0.9` | `ROOT\EPICAMAVS` | Windows 11 AVStream (`ks.sys`) 3-camera driver (`IMX471`, `IMX766`, `S5KJN1`) with Windows Camera Flash/Torch integration and sleep/resume recovery. |
| `EpiCam.sys` + `epicam.exe` | `1.0.1.0` | `ROOT\EPICAM` | Bring-up & raw capture CLI (`diag`, `clock-check`, `probe`, `af-cal`, `rx-check`, `capture`, `ring-test`, `modes`) across all 14 sensor modes. |

`EpiCamAvs.sys` runs an 8-thread 16-band pure-integer ISP (`0` FP instructions) with damped flicker-free AE, 3-pass VCM autofocus (`AK7377` / `DW9800W` + EEPROM calibration), factory QSC / Quad-Bayer full-resolution photo demosaic, and upright portrait/landscape rotation.

## Cameras & Modes (`EpiCamAvs 1.0.0.9`)

| Camera | Sensor / Link | AF / EEPROM | Video & Photo Modes |
|---|---|---|---|
| Front | Sony `IMX471` (16 MP, 4L D-PHY, `BGGR`) | Fixed focus / `P24C64F` (`0x52`) | Video: `1080p30`, `720p30` · Photo: `16 MP` (`4608×3456`), `4 MP`, `1080p`, `720p` |
| Rear Wide | Sony `IMX766` (50 MP, 3-trio C-PHY, `BGGR`) | `AK7377` (`0x0C`, GPIO96) / `P24C128E` (`0x50`, QSC `0x1E30`) | Video: `4K30`, `1080p60/30`, `720p60/30`, `1080p120` & `720p120` (`HighFrameRate`) · Photo: `50 MP` (`8192×6144`), `12.5 MP`, `4K`, `1080p`, `720p` |
| Rear Ultrawide | Samsung `S5KJN1` (50 MP, 4L D-PHY, `GBRG`) | `DW9800W` (`0x0C`, GPIO71) / `P24C128E` (`0x51`) | Video: `4K30`, `1080p60/30`, `720p60/30` · Photo: `50 MP` (`8160×6144`), `12.5 MP`, `4K`, `3.1 MP`, `1080p`, `720p` |

> **120 fps note:** `1280×720@120` and `1920×1080@120` are published under `KSCAMERAPROFILE_HighFrameRate` for Media Foundation / OBS capture apps; the inbox Windows 11 Camera UI caps its own video dropdown at 60 fps.

## Repository Layout

- `src/`, `tests/` — `EpiFlash.sys` + `epiflash.exe`, [PM8350C_FLASH_SPEC.md](src/PM8350C_FLASH_SPEC.md), [epiflash_ioctl.h](src/epiflash_ioctl.h)
- `epicam/src/`, `epicam/tests/` — Portable camera core (`epicam_core`), `EpiCam.sys`, `epicam.exe`, [CAMERA_STAGE2_SPEC.md](epicam/src/CAMERA_STAGE2_SPEC.md), [CAMERA_STAGE2C_AF_AVSTREAM_SPEC.md](epicam/src/CAMERA_STAGE2C_AF_AVSTREAM_SPEC.md)
- `epicam-avs/src/`, `epicam-avs/tests/` — `EpiCamAvs.sys` native AVStream 3-camera driver

## Safety & Prerequisites

- Requires Windows 11 ARM64 on Nothing Phone (1) with test signing enabled and stock `qcsmmu7325.sys` running (`CB19` Stage-1 mapping).
- **Never enable `EpiCam.sys` (`ROOT\EPICAM`) and `EpiCamAvs.sys` (`ROOT\EPICAMAVS`) at the same time** — both claim Titan Lite0, CCI, and `CB19`.
- **Never run `EpiFlash.sys` alongside `qccamflash7325.sys`**, and never look directly into the LEDs.

## Build (Windows + EWDK `10.0.28000.0`)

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

## License

MIT — see [LICENSE](LICENSE).
