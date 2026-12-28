# EpiCamAvs 1.0.0.7 — Stage 2d-3

Windows 11 ARM64 test package in build/driver. Host verified on 2026-12-28. No phone access, commits or mutation suite.

## Device evidence and correction

On 1.0.0.5 the phone saved a sharp 8192×6144 JPEG with credible colours but broad colour patches and a fine grid. Quad decoding in 1.0.0.6 produced strong magenta and a 4×4 grid. This comparison supports on-sensor remosaic. Version 1.0.0.7 restores standard BGGR on wide profile 9 and programs factory shading data. Whether QSC eliminates the patches still needs a phone check.

| Sensor Mode 0 | capability | RemosaicTypeInfo | Controller evidence | RDI decoding |
|---|---|---|---|---|
| IMX766 8192×6144 | 4 (409) | 1 (408) | 0900/01/02 = 00/11/0A, 3200/01 = 00/00, 32D6 = 01 | BGGR, profile 9 |
| IMX471 4608×3456 | 4 (208) | 0 (207) | Both QTech and Truly have 0900/01/02 = 00/11/0A, modes 1/2 use 01/22/08 | Quad BGGR, profile 4 |
| S5KJN1 8160×6144 | 4 (878) | 0 (877) | 0900 = 0111, Mode 1 = 0122 | Quad GBRG, profile 13 |

Parentheses identify QTI symbol keys. camera.qcom.so at 0xA0D188–0xA0D1B0 sets capability 4 and type 0 for the software remosaic override. The generator checks both fields. In the six extracted wide tables only stock 0 sets 32D6=01. Stocks 1, 3, 4, 5, 6 set 00. Init sets 32D2=01. No 0B00 write was found in the extracted IMX766 tables. No additional enable bits were guessed.

## Factory QSC contract

- In stock-rom/vx/lib64/camera/com.qti.sensormodule.abra_qtech_imx766_wide.bin, EEPROMDriverData symbol 3 references regSetting 6011. Symbols 6012–6014 give slave 0xA0 (7-bit 0x50), read length 0x4000 from zero and zero delay. Bytes 964–975 of symbol 3 hold enabled=1, byte order selector 1 and one setting. At +976 the reference is 6041. QSCSettings bytes are 30 1e 00 00 ff 00 00 00 00 00 00 00 00 c8 00 0c 00 00. This decodes to offset 0x1E30, mask 0xFF, shift 0, register 0xC800 and count 0xC00. The contiguous mapping is **EEPROM 0x1E30–0x2A2F to IMX766 0xC800–0xD3FF**, 3072 bytes. SPCSettings 6029 is zero.
- In hw/camera.qcom.so, FormatQSCData at 0xA2CCB8 reads enabled at +0x528, count at +0x530, array at +0x538 and sums lengths at entry +0x10. The loop at 0xA2D114–0xA2D204 computes source width from mask, adds index to the 16-bit register base at +0xC, calls 0xA2EBF8 to extract each value and advances the source by one byte for mask FF. Address/data widths at +0x540 correspond to 2/1. No separate QSC flag or checksum appears on this path.
- In com.qti.eeprom.abra_qtech_p24c128e_imx766_eeprom.so the API thunk 0x40A8 branches to 0x3BF8. The two callbacks at 0x4098 and 0x40A0 lead to 0x3920 (flag 0x39A4 for fields at 0x399A) and 0x39C8 (packed shading data from 0xD0 and file output from 0x2B00). Neither supplies a QSC validity check. The 0x39A4 byte is unrelated. com.qti.sensor.abra_qtech_imx766_wide.so exports its API at 0x5158 → 0x4DC0 with callbacks 0x3920, 0x3E20, 0x4538, 0x4C90 and 0x4D98. No alternate QSC upload contract was found there.
- IMX471 and S5KJN1 have disabled QSC and zero QSCSettings/SPCSettings in the inspected QTech modules. Front custom crosstalk offset/length/valid offset are 0xC90/0x230/0xEC0. UW tuples in hex are XTC A70/DAE/181F, SensorXTC 1820/300/1B21, PDXTC 1B22/FA0/2AC3 and SWGGC 2AC4/272/2E93. The CHI override contains DumpCrosstalkDataToFile and DumpUWCrosstalkDataToFile and remosaic calibration file paths. No verified sensor register destination was identified for these custom blocks or a separate wide LRC upload. They remain untouched.

## CCI timing and safety

Only the AVStream wide full-resolution shot loads QSC, after init and before the mode table. Per epicam/src/CAMERA_STAGE2_SPEC.md lines 224–228, Q1 reads 32 bytes plus one SID in nine FIFO words, 96 packets per pass. Two identical, nonconstant passes are required before caching for the engine lifetime. Uniform or mismatched contents suppress upload and replace the table's 32D6 value with 00. This local sanity check cannot detect repeatable corruption of nonuniform data. CCI errors or cancellation abort the shot through normal teardown. No EEPROM writes are issued.

Every sensor restart needs a fresh SRAM upload. Q0 sends 384 packets with two address bytes and eight data bytes, seven queue words including LOCK, UNLOCK and REPORT. The existing CCI timing is standard speed. At 100 kHz the approximate wire minima are 622 ms for two reads and 380 ms per upload, before scheduling and transaction overhead. At 400 kHz upload alone would take about 95 ms. No speed change was made. The host model fixes transaction delay at 400 µs, so its 76.8/153.6 ms read/upload results are functional test values only. Check the EpiCamAvs QSC valid, read_us and upload_us debug line on device. Cached reads should show zero.

## Capture lifecycle

Full still sizes come last and contribute no continuous-mode requirement. The existing four-slot default DMA ring is 25.5625 MiB. Wide uses stock 3 and UW stock 4 unless video requests another mode. No private 50 MP NV12 allocation during preview. KS can independently allocate output memory.

The trigger saves exposure time via frame length and period, gain, Q12 WB, brightness, flash, meter and DAC. With a running image pin and KS destination, the poller waits for the held slot, stops preview and releases CB19 before mapping a single slot at 0x00100000. Group hold sets exposure and gain before stream-on. The lens settles another 20 ms. Flash ON or AUTO below 75 requests 300 mA for 150 ms. Skip one frame and halt at the second boundary. Check quiet, two completions, guards, CRC and SMMU status before unmapping. Eight threads render sixteen bands into temporary NV12. Free RAW, copy to KS, free NV12 and resume preview with saved settings. Unsafe DMA or failed unmapping retains affected resources until reboot.

| Shot buffers | DMA bytes | NV12 bytes | Combined MiB | Prior x64 ASan render, same phases (1.0.0.5) |
|---|---:|---:|---:|---:|
| Wide | 65,208,320 | 75,497,472 | 134.19 | 371.368 ms |
| UW | 65,011,712 | 75,202,560 | 133.72 | 545.798 ms |

Excludes KS buffers, existing preview caches, MDLs, thread overhead and the 3084-byte calibration cache. Preview pauses through capture and development. Host timing excludes QSC and cannot predict phone shutter latency.

## Profiles

V2 ordinal Pin0 preview, Pin1 capture and Pin2 image follow the KS descriptors. Qualcomm's sample swaps capture and image. See [Microsoft V2 design](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/camera-profile-v2-detailed-design-for-ihvs-and-oems). All image formats use nominal 30 fps.

| Camera | Profile | Preview and capture unless specified | Image |
|---|---|---|---|
| Front | Legacy 0, BalancedVideoAndPhoto 0 | 1080/720p30 | 4608×3456, 2304×1728, 1080p, 720p |
| Front | HighQualityPhoto 0 | 1080/720p30 preview only | All front |
| Wide | Legacy 0 | 4K30, 1080/720p30/60/120 | 8192×6144, 4096×3072, 4K, 1080p, 720p |
| Wide | BalancedVideoAndPhoto 0 | 4K30, 1080/720p30/60/120 | Wide below 50 MP |
| Wide | HighQualityPhoto 0 | 1080/720p30 preview only | 8192×6144, 4096×3072, 4K |
| Wide | HighFrameRate 0 / 1 | 1080/720p120 / 60 respectively | Off |
| UW | Legacy 0 | 4K30, 1080/720p30/60 | 8160×6144, 4080×3072, 4K, 2032×1536, 1080p, 720p |
| UW | BalancedVideoAndPhoto 0 | Same | UW below 50 MP |
| UW | HighQualityPhoto 0 | 1080/720p30 preview only | 8160×6144, 4080×3072, 4K |
| UW | HighFrameRate 0 | 1080/720p60 | Off |

Media Foundation enumerated the wide high-rate formats on the phone. Windows Camera was reported to filter above 60 fps. The INF retains the 1.0.0.6 profile matrix.

## Host verification

- ARM64 /W4 /WX build passed. Version resource 1.0.0.7. check_no_fp counted 28,537 instructions, zero FP and 464 using SIMD registers. InfVerif /w /v reported INF is VALID. Inf2Cat reported no errors or warnings. See build.log.
- SYS and CAT signed via supplied CERT environment variable. CMS signature-only checks passed and signer thumbprints matched. The host does not trust the test root. No trust stores changed.
- tests/check_interfaces.py passed all 118 MTF entries across 12 profiles. EPI_PART=qsc with tests/build_host_tests.cmd. An initial /WX test compile caught a bool/integer comparison, corrected before relinking with the freshly compiled ASan core. Measured total for both attempts was 19.98 s. See qsc.log. The successful run passed 9,132,857 checks in 1.8 s including policy, a complete two-frame shot, byte-exact Q1 and Q0 traffic, cached reupload, erased EEPROM and last-byte mismatch. Extra cases intentionally inject lens NACK after mode programming to stop early. The full stage3 suite was not repeated. Host tests exclude physical hardware, WDK scheduling, KS delivery and actual provider calls.

## Phone checklist

1. Verify test certificate trust and 1.0.0.7 on all three cameras. Capture wide twice in one session. Expect valid=1, nonzero upload_us each time and zero second read_us. Compare an evenly lit white surface, text and a colour chart at 1:1 to both prior versions.
2. Check two completed frames, zero CRC, intact guards, no SMMU faults, successful unmap and preview resumption. Measure shutter latency and memory release. Exercise cancellation, low memory, flash, sleep and reopen.
3. Verify front 16 MP and UW 50 MP phase and colour. Check automatic WB, AE and focus recovery. Use Media Foundation or OBS for 720p120 and 1080p120. Check distinct timestamps and sustained rate.

## SHA-256

```text
528D4EF1EBAB08EB2B54A03B52B70BAE7D91081D7E4417B89204B8F993152A7C  EpiCamAvs.sys
CA2A23488DA7BCACAE32F9BE94B1F1DD08BBA0ED4D86372273242C073CA585E1  EpiCamAvs.inf
9DA6294C463A37F46F14F90D6BB8E7B3AA454BE7F41A718B201B9398B6DBE1FF  epicamavs.cat
6F67B4FBF55EA1ECF27A2EBA705A2468CA9E76AC76C05CCAEDD0F60A4CF9AF4F  com.qti.sensormodule.abra_qtech_imx471_front.bin
726EE646351AFB952ACC7A3828404AED94A4B92CA13E10463C5A28BF182EA794  com.qti.sensormodule.abra_qtech_imx766_wide.bin
377FFDAA9D3639793E17783D9A153F67CE06DDB3E0F85292030AB9E0228587A3  com.qti.sensormodule.abra_qtech_s5kjn1_uw.bin
DCD3B6EF573860A1165217B387A6B8E8D5AFB68EA7F113F6FE4FEF052D483279  com.qti.sensormodule.abra_truly_imx471_front.bin
1AF9CA1BDF8AD4A3E0C39F54E128C27B01CD6FDBC098C274F4330C13E67357E3  com.qti.eeprom.abra_qtech_p24c128e_imx766_eeprom.so
54D1118070FBFD43643917D827BE6743207F46309A2CD5DB148EAD14F8D83508  com.qti.sensor.abra_qtech_imx766_wide.so
15AC843686823F3F31BB73FD810E6F8008E0AE5890FABE3751DB04A2059239D4  camera.qcom.so
```
