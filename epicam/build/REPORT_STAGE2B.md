# EpiCam 1.0.0.7, stage 2b

Independent open-source camera platform driver and tool for the Nothing Phone (1), based on reverse engineering and the published
Linux kernel sources. **1.0.0.6 has taken the first sharp picture with the front camera. 1.0.0.7 adds both rear cameras. It is built, signed
and tested on the PC only; nothing of it has run on the phone yet, and no rear camera has streamed so far** (only their chip IDs were read).

## What 1.0.0.6 found on the phone

| Command | Result |
|---|---|
| `mmu-check --test-map` | OK, `taken back: OK`, device address `0x00100000` |
| `capture front ... --use-smmu --enable-tbu --enable-tbu-clks --ife0-gdsc` | **`capture: OK`, `teardown: OK`.** No SMMU fault, no violation, guards intact, all 4,976,640 bytes written |
| header page | exactly 16 bytes changed, offsets 0 to 0xF: `00 F8 D0 65 F2 12 00 00 ...` |
| pixels | min 61, max 264, mean 90.9, deviation 38.5; by position 84.4 99.7 / 99.9 79.7 |
| picture | sharp, no shifted lines, no noise lines (looked at as `rggb`) |

## The 16 bytes

- **Where:** at device address 0. 1.0.0.5 left out the place of a failure if it was 0, and the place was missing in the output. Any other
  offset would have been printed. The mapping also started at device address 0.
- **From:** the header address of write master 0 (`0x0ACC620C`). In 1.0.0.6 it pointed to a page of its own, and the 16 bytes arrived there. This is
  proven now. The first eight look like a 64-bit counter; what they mean is not known.
- **The resets of 1.0.0.3 and 1.0.0.4** are very probably the same 16 bytes at physical address 0. That was not tried on its own, because a try would be
  another reset.

What the other drivers do with these two registers:

| Source | `0x220C` | `0x2210` |
|---|---|---|
| Linux, `cam_vfe_lite16x.h` | `header_addr` | `header_cfg` |
| Linux, `cam_vfe_bus_ver2.c` | declared in the header file, **never written** | never written |
| Windows, `qccamisp7325.sys` | offset `0x0C` is stored in its table (RVA 1A0EC), **no code reads that entry** | the same (1A0F8) |

`0x2080` is another register (`addr_sync_frame_hdr`); Linux and EpiCam write 0 there. So neither driver sets a header address. **If their register
is 0 as well, their first buffer at device address 0 would get the same 16 bytes.** This cannot be decided from the code. EpiCam sets the
address to a page of its own.

## Artifacts

| File | SHA-256 |
|---|---|
| `driver\EpiCam.sys` (ARM64) | `1409095fb04c57e79572949323d66a227a51922d990d05542068795d0cc07ba2` |
| `driver\EpiCam.inf` | `6480ce64f8da3b87ed5db5fae24645948f311dfe3046c8755a8615d15af44992` |
| `driver\epicam.cat` | `2fb67cb2bf1070aef4e4b139869e5d3a5243015c5c23b9542db6e259b3d838b4` |
| `epicam.exe` (ARM64) | `1b4436ac57204ba4be85351ed980f98b886ffcb390a84358b26cee9f6ba7ce27` |

`/W4 /WX` 0 warnings, code analysis 0 warnings, 20519 instructions in `EpiCam.sys` with 0 floating-point, `infverif /w` and `inf2cat`
clean. Test certificate from `%CERT%`, no thumbprint in the sources.

## What is new

**Both rear cameras**, through the same CSID, VFE and write master as the front camera:

| | front IMX471 | ultrawide S5KJN1 | wide IMX766 |
|---|---|---|---|
| control bus | CCI0 master 0 | CCI1 master 0 | CCI1 master 1 |
| PHY | CSIPHY0, 4 lanes D-PHY | CSIPHY2, 4 lanes D-PHY | CSIPHY3, 3 trios C-PHY |
| settle count | 0x15 | 0x1B | 0x1A |
| `RX_CFG0` | `0x00032103` | `0x00232103` | `0x01302102` |
| mode | 2304 x 1728, 30 fps | 2032 x 1536, 30.07 fps | 2048 x 1152, 30.02 fps |
| register writes (init + mode) | 54 + 58 | 35 + 277 | 737 + 128 |
| bytes per line, per frame | 2880, 4,976,640 | 2540, 3,901,440 | 2560, 2,949,120 |
| `--exposure`, `--gain` | 1..0x6EC, 0..0x3C0 | 1..0x1030, 0x20..0x200 | 1..0x840, 0..0x3C0 |

- The register tables are generated from the sensor module files of the phone, and `rx_test` compares every row with them again. The C-PHY tables were
  compared with the bytes of `camera.ko`.
- Two records of the ultrawide sensor (`0x0000` and `0x6F12`) carry two values behind one address. They go out as one transfer.
- **Lines of the ultrawide camera:** 2540 is no multiple of 16, so the write master may fill up each line. `capture` accepts both, prints how many bytes
  arrived per line, and `epicam.exe` takes the line stride for the picture from the end of the written data. The `.raw` file has the lines as they arrived.
- Only the PHY and the PHY timer of the chosen camera are switched on, and only its registers can be written.

**Commands**

| | |
|---|---|
| `rx-check [front\|wide\|uw]` | front if left out |
| `capture <front\|wide\|uw> ...` | |
| `dma-dry`, `arm-dry` `[front\|wide\|uw]` | the same, front if left out |
| `--awb` | with `--bmp`: red, green and blue get the same mean, before the stretch to 99.5 % and the sRGB curve. The `.raw` file does not change |
| `diag` | also timer and clock of CSIPHY2 and CSIPHY3 |

**Defect found and fixed before it could do harm:** the probe option for GPIO71 (supply of the ultrawide actuator) and `--exposure` used the same bit.
A capture of the ultrawide camera with `--exposure` would have switched GPIO71. It has a bit of its own now, and no capture can write that pin.

The trace has room for 2048 entries now, because the wide sensor alone takes 865. `rx-check` waits up to 400 ms instead of 250 ms for frames.

**Safety rules**

- DMA only starts if address and SMMU fit together. Physical address: CB19 must not translate. Mapped address: CB19 must translate, have a
  table, and no global fault may be pending. This is checked again directly before the start.
- If CB19 translates already, it belongs to another driver, and nothing is touched (`SMMU_BUSY`).
- Without proof that the write master has stopped, not one call is made to take the mapping back. Memory, mapping, clocks and power stay,
  and everything but `diag` is refused until the restart. The same if a call to take something back fails.
- `FSR`, `FAR`, `FSYNR0` of CB19 and `CBFRSYNRA19` (`0x1500144C`) are in the report before and after. `qcsmmu7325.sys` handles faults itself and
  may clear them first, so zeros do not prove that there was no fault.

## The interface of qcsmmu7325.sys

Every slot was read in the disassembly of `qcsmmu7325.sys` (SHA-256 `52c04baa7fc3...`) and compared with the calls in `qccamavs7325.sys`
(`e0ac3a35e91b...`). There is no public description, so another version of the driver may differ: size, version and tag are checked first.

| Offset | RVA | |
|---|---|---|
| `+0x18` | 7800 | `void Dereference(Context)` |
| `+0x28` | 36450 | `NTSTATUS SetState(Context, BOOLEAN)`, counts |
| `+0x30` | 366D0 | `NTSTATUS GetContextBankConfig(Context, ULONG client, out)` |
| `+0x50`, `+0x58` | 368B0, 369F0 | `void* VcmCreate(u64 start, u64 size, ULONG flags)`, **without context**; `NTSTATUS VcmFree(vcm)` |
| `+0x60`, `+0x78` | 36B20, 36F00 | `void* VcmReserve(vcm, u64 size, ULONG flags)`; `NTSTATUS VcmUnreserve(reservation)` |
| `+0x90`, `+0x98` | 372A0, 37520 | `NTSTATUS VcmBack(reservation, PMDL)`; `NTSTATUS VcmUnBack(reservation)` |
| `+0xA0`, `+0xA8` | 37650, 37790 | `void* VcmAssoc(vcm, bank handle, ULONG flags)`; `NTSTATUS VcmDisassoc(association)` |
| `+0xB0`, `+0xB8` | 378C0, 379F0 | `NTSTATUS VcmActivate(association)`; `NTSTATUS VcmDeactivate(association)` |
| `+0xC0` | 37B20 | `u64 VcmGetDevAddr(reservation)`, 1 after a failure |
| `+0x180` | 39690 | `BOOLEAN IsIommu(void)`, 0 here |

Two points that are easy to get wrong:

- The answer of `GetContextBankConfig` is **0x128 bytes** (the "128" in the spec is hex). A buffer of 128 bytes would be overrun: the provider
  clears 0x128 bytes. Records have 0x18 bytes: bank +0, handle +8, flags +0x10.
- `VcmDeactivate` only clears `SCTLR.M`. **`TTBR0` and `TCR` stay different from before** and point to an empty table. So "clean" here means
  that stage 1 is off again, not that all registers are equal. For the same reason `TTBR0 != 0` alone does not mean that the bank is in use.

## Host tests (x64, AddressSanitizer)

All eight pass: `clock_test`, `diag_test`, `probe_test`, `driver_test`, `cli_test`, `tool_test`, `rx_test`, `raw_test`.
`mutation_check.py`: 635 of 635 deliberate bugs noticed. New: all three register tables against the files of the phone; packets with two values; queue 0
of master 1 with its own done and error bits; the complete C-PHY sequence with its waits; lines of 2540, 2544 and 2560 bytes, also with a filling
that is not written; white balance.

The model knows only what the specification says about the rear cameras. **C-PHY has never run in EpiCam before.**

## On the phone

Administrator PowerShell, **both** new files in `C:\epicam`. Close every camera app and save open work before every step. After each step wait a
few seconds, so that the output is on the disk. **Stop at the first result that is not as described and send the output.** The two rear cameras do
not depend on each other: if `rx-check uw` fails, steps 4 and 5 are still worth a try.

1. The front camera must work as before:

   ```
   cd C:\epicam
   .\devcon.exe update .\EpiCam.inf ROOT\EPICAM
   .\epicam.exe diag > d1.txt
   .\epicam.exe capture front f1.raw --bmp f1.bmp --awb --skip 5 --use-smmu --enable-tbu --enable-tbu-clks --ife0-gdsc > c1.txt
   ```

2. Ultrawide, no DMA:

   ```
   .\epicam.exe rx-check uw > r2.txt
   ```

   Good: `rx-check: OK`, `teardown: OK`, `1536 lines, 2540 per line`, no `WRONG-CHECKSUM`. `other-data-types (harmless)` is the autofocus data.

3. Only if step 2 was good:

   ```
   .\epicam.exe capture uw u1.raw --bmp u1.bmp --all-bayer --awb --skip 5 --use-smmu --enable-tbu --enable-tbu-clks --ife0-gdsc > c3.txt
   ```

   Look at `bytes per line` and `line stride`. A slanted picture means that the stride is wrong; the `.raw` file is still good then.

4. Wide, no DMA:

   ```
   .\epicam.exe rx-check wide > r4.txt
   ```

   Good: `rx-check: OK`, `teardown: OK`, `1152 lines, 2560 per line`. The start takes about half a second longer because of the 865 register writes.

5. Only if step 4 was good:

   ```
   .\epicam.exe capture wide w1.raw --bmp w1.bmp --all-bayer --awb --skip 5 --use-smmu --enable-tbu --enable-tbu-clks --ife0-gdsc > c5.txt
   ```

| Result | What it means |
|---|---|
| `SENSOR_SETUP` | the sensor did not take its mode; the output names the register |
| `CCI_NACK` in the middle | one register write was refused; the trace shows which |
| `RX_NO_SOF`, lane bits present | the PHY sees something, the CSID does not understand it: settle count, or order of the lanes |
| `RX_NO_SOF`, no lane bits | nothing arrives: sensor, PHY supply or PHY clock |
| `WRONG-CHECKSUM`, `BROKEN-HEADER` | settle count |
| `FRAME_EMPTY` | shorter than a frame without filling; see `written up to` |
| `GUARD_BROKEN`, `NOT_QUIET`, reset | restart the phone, do not repeat |

Rear pictures may be out of focus: the actuators get no command and, for the ultrawide camera, no supply.

**Do not capture without `--use-smmu`.** The header address is fixed there too, but nobody has tried it since.

## Known risks

- The supplies of CSIPHY2 and CSIPHY3 are not switched by EpiCam. It relies on them being on, as with CSIPHY0.
- **The votes for clocks and power are shared by all drivers on this processor.** If another driver votes for the same clock while EpiCam holds its own vote,
  EpiCam takes both back at the end. The time for that is about one second. With `--use-smmu` the power management votes for the SMMU core before EpiCam
  looks, which avoids this for `mmu_tcu_clk`. Do not start anything else during a capture.
- EpiCam registers no fault handler at `qcsmmu7325.sys`. No path from a fault to a bug check was found in its disassembly, but that search was not complete.
- `qcsmmu7325.sys` gives the bank to whoever asks. If the Windows camera driver starts at the same time, both would use CB19.

## Where this differs from the Linux driver or from earlier instructions

1. The halt is ordered while the last frame is running, so the next frame cannot overwrite the picture.
2. `sw_reset` (`+0x2008`) of the bus is not written, because no source gives a value. The finished global reset `0x3F9F` is the proof of the stop.
3. The tail guard is 5 MiB + 64 KiB, because the write master has no length limit.
4. `icp_ahb_clk` and `icp_clk` are switched on too, as the CPAS node of the device tree lists them.
5. The switch-off of a translation unit or of its clock is not checked: somebody else may keep it on.
6. The check after `--test-map` accepts a changed `TTBR0` and `TCR`, see above.
7. If a call to take the mapping back fails, EpiCam stops there instead of trying the remaining calls.

## Still open

- Everything about the rear cameras that only the phone can show: C-PHY, lane order, settle counts, line stride of the ultrawide camera.
- Color order of all three sensors. For the front camera `rggb` looks right.
- Autofocus. The stream ID that write master 0 really uses. The meaning of the 16 header bytes.
- The memory bandwidth vote (CAMNOC_HF to EBI1): not needed for single frames of the front camera, unknown for a continuous stream.
