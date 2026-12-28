# Spacewar • Stage 2 camera bring-up

Static engineering handoff for Nothing Phone (1), SM7325/Yupik. No device access, register writes or captures. Hex values throughout for addresses, register contents and IRQ numbers unless marked decimal. **Observed** means bytes, disassembly or DT/AML. **Reference** means downstream source semantics. **Proposed** denotes the porting plan. No inference of current rail, clock, IOMMU or module state from a firmware image.

**Recommended order** — start with front CCI0 master 0, no AF, one image stream, D-PHY. Validate all IDs independently with only one sensor out of reset. For capture use front → PHY0 → Lite0 CSID → Lite0 VFE RDI0/WM0, single ISP, no crop, no ISP processing. This pairing is a proposed test using the v36 windows. Never start DMA until the device-visible mapping and owner are established. Wide needs C-PHY. UW has an unusual VAF step and indirect writes.

## 1 · Probe contract

Observed in stock-rom/vx/lib64/camera/com.qti.sensormodule.abra_*.bin and silicium/Mu-Silicium/Resources/DTBs/spacewar.dts (D below). Numbering is independent for slot, CCI, master, MCLK and PHY.

|module / slot|CCI.master / physical pair|SDA,SCL GPIO decimal|MCLK / GPIO|PHY|7-bit / wire W,R|16-bit register → two bytes BE|mask in file|
|---|---|---|---|---|---|---|---|
|QTech IMX766 wide 0|1.1 / 3|75,76|3 / 67|3|10 / 20,21|0016 → 07 66|FFFFFFFF|
|QTech S5KJN1 UW 2|1.0 / 2|73,74|2 / 66|2|2D / 5A,5B|0000 → 38 E1|FFFF|
|QTech or Truly IMX471 front 1|0.0 / 0|69,70|0 / 64|0|1A / 34,35|0016 → 04 71|FFFF|

D 24013–24164, 24167–24254, 24343–24414. Physical pair numbers follow CCI_I2C_DATA/CLK labels and master order. Use the 7-bit SID in CCI. Probe reads are two bytes on **all** modules. Mode writes use 16-bit addresses, Sony 8-bit data and Samsung 16-bit data with explicit exceptions below. WHOAMI never distinguishes the two front vendors. Root words 7–13 are slave, 2, 2, ID register, expected, mask, 3. No module-level slave or frequency override populated. Treat frequency selection separately from these raw fields. Use the DT standard timing for a conservative initial read, then test faster profiles.

### TLMM and sequencing

D pinctrl@f000000 length 1000000, D 14270ff, 14707ff. Local silicium/los-kernel-full/drivers/pinctrl/qcom/pinctrl-yupik.c:20–61,1624–1642. CTL = 0F100000 + decimal GPIO × 1000h, IO = CTL+4. RMW mux at bit 2 (func 1 cam_mclk or cci_i2c, 0 GPIO), pull at 0, drive at 6, OE bit 9. IO bit 1 latch, bit 0 sense. Set latch before GPIO OE. Use active 2 mA, bias disabled on MCLK, pull-up on CCI, peripheral function ownership. Preserve unrelated bits and restore previous states. Trust GPIO array indices and clock IDs 5C/60/62 over CAMIF_MCLK label strings. Rails are GPIO enables where listed, not programmable millivolt values.

|slot|RESET|VANA|VDIG|VIO shared|extra|actuator VAF|
|---|---:|---:|---:|---:|---|---|
|0|78|79|108|49|CUSTOM1 72|96|
|2|77|68|50|49|none|71|
|1|20|none|35|49|CUSTOM2 43|none|

Decimal GPIO. VAF fixed regulators D 24256–24279, 26359–26387, active high, 1800000 µV, enable ramp delay 10 µs. They belong to actuator nodes. No explicit sensor VAF supply or gpio-vaf on slot 2. Do **not** infer that CUSTOM2 is VANA or that the UW VAF record necessarily drives 71. Check actuator ownership before enabling it. Share/refcount 49. Do not pulse it under another consumer.

**Exact order** from powerSetting triples. + / − are asserted high / low for GPIO, clock enable / disable for M. Parentheses give delay **after** step in milliseconds, omitted = 0. M = 19,200,000 Hz. R reset, A VANA, D VDIG, I VIO, F VAF request, X1/X2 custom. Preserve order even where reset precedes clock. No synthetic reset pulse is part of the Sony tables.

|slot|up|down|
|---|---|---|
|0|X1+ A+ D+ I+(1) R+ M+(2)|R− M− I− D− A− X1−|
|2|R−(1) I+ F+ D+(1) A+(1) R+(1) M+(10)|M−(1) R−(1) A−(1) D−(1) F− I−|
|1 both|X2+ D+ I+(1) M+ R+(1)|M− R−(1) I− D− X2−|

Reference cam_sensor_cmn_header.h enum msm_camera_power_seq_type and cam_sensor_util.c:2086–2243,2413–2509. Types decimal M=0,A=1,D=2,I=3,F=4,R=8,X1=10,X2=11. Regulator GPIO levels follow direction even when config=0 on up or 1 on down. RESET/custom use config literally. Raw config for A,D,I is 0 on Sony, 1 on Samsung up, 0 down. F config=1 in **both** Samsung directions. Delay fields are minima (kernel allows +1 ms here). Sensor cam_clk-supply is Titan GDSC. Hold it across the complete sequence including CCI.

## 2 · Binary reproduction

The ELF plugins export GetSensorLibraryAPIs (three QTech, AArch64 branch stubs) and GetEEPROMLibraryAPIs (P24C128E rear, P24C64F both front). No GetSensorDriverData export in those plugins. Module strings name AK7377 on wide, DW9800W on UW. No separate actuator/OIS filename in this camera directory. Wide oisName empty, UW points to an empty string. D has no dedicated OIS node. These observations establish neither OIS absence nor a requirement for lens commands. Leave calibration, EEPROM, AF and flash out of 2a.

Parameter Parser V3.0.1. Absolute **file offsets** below, counts decimal. SHA-256 prefixes bind these recipes to the inspected files. The symbol ID is not a byte offset. Some payloads alias and many are unaligned. Do not cast directly to aligned structs.

|suffix|bytes / SHA prefix|sensorDriverData|up/down|resolutionData / selected zero-based index|laneAssign|init regSetting × count|mode regSetting × count|on / off|
|---|---|---|---|---|---|---|---|---|
|qtech_imx766_wide|429652 / 726ee646351afb95|544BC|54C45/54C8D|54CF1 / 3|685DE|60E3E ×737|59139 ×128|60B02/60B2E|
|qtech_s5kjn1_uw|327829 / 377ffdaa9d363979|400FC|40883/408D7|40943 / 4|4F765|4EE0C ×35|4BFEB ×277|4EBE8/4EC14|
|qtech_imx471_front|64306 / 6f67b4fbf55ea1ec|C574|CC0A/CC46|CC9E / 1|F862|EBDB ×54|D896 ×58|EB2B/EB57|
|truly_imx471_front|62086 / dcd3b6ef573860a1|BE74|C50A/C546|C59E / 1|EFB6|E4D3 ×54|D18E ×58|E423/E44F|

Run this read-only Python from workspace root. It follows references, checks the selected write schema, and emits ordered data including delays. Output tuples contain register, data list, bytes per datum, operation code, µs. Keep repeated addresses. Optional zero-length records can alias real payloads.

```python
from pathlib import Path
import struct as s
for f in sorted(Path('stock-rom/vx/lib64/camera').glob('com.qti.sensormodule.abra_*.bin')):
    b=f.read_bytes()
    def u(i): return s.unpack_from('<I',b,i)[0]
    assert b.startswith(b'QTI Chromatix Header') and u(28)==len(b)
    assert u(172)==204 and u(176)%56==0
    T={}
    for i in range(u(172),u(172)+u(176),56):
        k=u(i)
        name=b[i+4:i+36].split(b'\0')[0].decode()
        a=u(184)+u(i+48)
        size=u(i+52)
        assert a+size<=len(b) and k not in T
        T[k]=(name,a,b[a:a+size])
    def words(k,n):
        name,a,h=T[k]
        assert name==n and len(h)%4==0
        return tuple(x for x, in s.iter_unpack('<I',h))
    def one(n):
        k,=[k for k,v in T.items() if v[0]==n]
        return k
    def regs(k,count):
        v=words(k,'regSetting')
        assert len(v)==count*10
        for i in range(0,len(v),10):
            has,slave,reg,num,ref,aw,dw,op,have_delay,dr=v[i:i+10]
            vals=words(ref,'registerData')
            delay,=words(dr,'delayUs')
            assert (has,aw,have_delay)==(0,2,1) and len(vals)==num
            assert dw in (1,2) and (op,num) in [(0,1),(1,2)]
            yield reg,vals,dw,op,delay
    root=words(1,'sensorDriverData')
    print(f.name,root[7:14])
    for i in (14,16):
        v=words(root[i+1],'powerSetting')
        assert len(v)==root[i]*3
        print(list(zip(v[::3],v[1::3],v[2::3])))
    idx={0x471:1,0x766:3,0x38e1:4}[root[11]]
    r=words(one('resolutionData'),'resolutionData')[49*idx:49*(idx+1)]
    print(r[:25],words(r[2],'streamConfiguration'))
    ver,count,k=words(one('initSettings'),'initSettings')
    for label,key,total in [('init',k,count),('mode',r[24],r[23]),
                            ('on',root[83],1),('off',root[85],1),
                            ('hold',root[87],1),('release',root[89],1)]:
        rows=list(regs(key,total))
        print(label,hex(T[key][1]),len(rows),rows)
```

Verified all four including hold/release. The two front versions have identical decoded sequences in all six selected arrays. All four stream on via **0100 ← 0103 as one 16-bit data write**, off via 0100 ← 00 byte. Preserve the 03 byte at 0101 when reasoning about orientation. Hold/release 0104 byte 01/00. Op 0 is a single write. The only selected op 1 records are UW init, address 0000 payload 0003 38E1 and 6F12 payload 0100 7017. Preserve each as a single multi-value transaction with one start address, MSB first. UW init 6010=0001 waits 5000 µs and 6226=0001 waits 10000 µs. Preserve 6028 bank, 602A pointer, repeated 6F12 port order. Never issue init writes in a WHOAMI-only probe.

### Selected modes

resolutionData stride 196 bytes. Zero-based u32 words 0 format code, 1 stream count, 2 stream ID, 3/4 line/frame, 7 output pixel clock, 8/9 binning, 10–11 little-endian double FPS, 16 lane count, 19 settle, 20 three-phase flag, 23/24 array count/ID. Each streamConfiguration is 8 words (VC, DT, x, y, width, height, bits, role). All primary streams VC0 DT 2B RAW10. Decimal timing and sizes.

|slot|image / bin / fps|line × frame|output pixels/s|link and laneAssign|settle count|secondary|bytes/line × lines|
|---|---|---|---:|---|---:|---|---|
|1|2304×1728 / 2×2 / 30|2560 × 1790|129536000|4 D-PHY 3210|21|none|2880 × 1728|
|0|2048×1152 / 4×4 / 30.02|26448 × 2128|211766400|3 C-PHY 0210|26|VC0 DT30 2048×288|2560 × 1152|
|2|2032×1536 / 4×4 / 30.07|4784 × 4152|322560000|4 D-PHY 3210|27|VC1 DT30 512×768|2540 × 1536|

Packet DT in hex. Ignore secondary DT in RDI filter. VC/DT miss indications on those packets alone do not prove link failure. Lane nibble 0 first. D-PHY 0,1,2,3 plus clock, C-PHY 0,1,2 trios. 0114=03,02,0301 respectively in table order. Verify 0342,0340,034C,034E after mode write. Sony pairs MSB first, Samsung words. Root words 22/27 identify 0202 coarse integration and 0204 analog gain. Sony 020E digital. Initial 0202/0204/020E front 06EC/0000/0100, wide 0820/0000/0100. UW 0202=0100, no 0204 in selected mode, no populated digitalGlobalGainAddr. Preserve defaults initially.

**HAL corroboration** — stock-rom/vx/lib64/hw/camera.qcom.so AArch64 VA A24D58–A24E38. Expanded mode stride 1E0h. Loads +6C count, multiplies by 200000000, stores at command +8. cam_csiphy_core.c:882–884 divides by exactly that constant. Use the table count directly, no ns conversion. HAL uses +28 output clock P, first stream +18 bits, +5C lanes L, and dynamic percentage p at settings +40F4. Command +10h data rate = floor((P + trunc(P × p × 0.01)) × bits / L). Double 0.01 at 1AB660. Nominal p=0 gives 323840000, 705888000, 806400000 bits/s per lane or trio respectively. These are HAL inputs, not measured frequencies. The corresponding D-PHY DDR half-rates would be 161.92 and 403.20 MHz if p=0. No validated physical link frequency or runtime margin. Do not derive P from line × frame × FPS. Format codes are 0 Sony, 1 Samsung. **Effective Bayer order remains open** without the CamX enum translation and orientation verification. Preserve mosaic unchanged and verify parity with a red/blue target before declaring media subtype.

## 3 · Power domain and clocks

D 1103–1113, 9162–9220, 23883–24012, 24622–24838, 24990–25020. GCC 00100000 length 1F0000, CAMCC 0AD00000 length 10000. **Titan Top actual reg 0AD0C194 length 4**, despite node name @ad0c120. Full IFE0/1/2 additional GDSCs at CAMCC+A004/B004/B070, length 4. Lite and CCI require Titan only per supply lists. CX phandle 24 = pm8350c_s2_level parent of Titan and full IFE. MX 27 = pm8350c_s10_level. D 2616,2686. Both have Linux proxy votes. CAMCC lists CX/MX, no direct MMCX supply. This is no evidence Windows has sufficient standing votes. Obtain platform power/clock ownership and CX/MX and interconnect votes before accessing gated blocks. Do not program RPMh addresses by analogy. If unavailable log a power prerequisite failure, not a sensor NACK.

Reference sequence for an exclusively owned, quiescent block (qcom GCC, GDSC, PLL, RCG2 sources linked below). Use ordered MMIO, readback and bounded waits. Only release acquired votes.

1. gcc-yupik.c:3601ff keeps GCC+26004 camera AHB and +26028 XO bit 0 on. Camera HF/SF AXI +26010/+2601C bit 0 for fabric. D CPAS requests GCC clocks 0D/0E. Ensure cfg_ahb accessible. For software GDSC clear SW_COLLAPSE bit 0, poll power-on bit 31 per gdsc-regulator.c. Preserve retention, do not override hardware control. Check rails and access before even reading child MMIO.
2. Validate PLLs before selecting them. CAMCC PLL0 Lucid at +0000 1200 MHz, EVEN 600, ODD 400. L+04=3E CAL+08=44 ALPHA+40=8000, USER+0C/+10=3101/805, CFG+18/+1C/+20=20485699/2261/329A299C. PLL2 Zonda +2000 EARLY 1440 MHz L+04=4B ALPHA+08=0 USER+0C=301 CFG+10/+14/+18=08200800/05022011/08000000. Relative to PLL. MODE+00 OUTCTRL bit0, BYPASSNL bit1, RESET_N bit2, LOCK bit31. OPMODE Lucid+38 Zonda+28. Cold setup must follow clk-alpha-pll.c configure and prepare paths including calibration, FSM/vote detection and lock. Zonda direct enable raises BYPASSNL, barrier and 1 µs, RESET_N, RUN=1, waits lock (TEST+1C bit16 CFA uses frequency lock bit29), USER low nibble F then OUTCTRL. Do not reconfigure live shared PLLs.
3. RCG offsets below are CMD. CFG+4 low five HID bits = 2×divider−1, source select at 8, dual edge 2<<12 for fractional. M/N/D +8/+C/+10 low 8 bits = m, ~(n−m), ~clamp(n,m,2(n−m)). RMW CMD bit0 UPDATE and poll self-clear before opening branch CBCR bit0. Check halt per branch type. CCI 37.5 MHz PLL0 EVEN /16 CFG 021F. MCLK **PLL2 EARLY /1 ×1/75** CFG 2501, M/N/D 01/B5/B4. No XO shortcut assumed. Cross-check measured MCLK. Slow AHB 80 MHz PLL0 EVEN /7.5 CFG 020E, CAMNOC 150 MHz /4 CFG 0207, PHY timer and RX 300 MHz /2 CFG 0203. These match D lowsvs. CPAS includes CPAS AHB, ICP AHB and ICP clock. D declares CAMNOC bus width 32 decimal and margin 20%, min IB 3000000000. Interconnect programming remains platform-owned.
4. D Lite lowsvs IFE 320 MHz requires PLL6 ODD, CSID 300 MHz. SVS IFE/CSID 400/400 MHz can use PLL0 ODD with corresponding voltage vote. Full lowest 380/300 MHz uses PLL3/4/5 EVEN for IFE. Enable matching IFE, AXI where present, CSID, CPHY_RX, PHY timer and PHY branches. No independent slow/fast AHB branch assumed.

### CAMCC offset inventory

All offsets checked against stock camcc-yupik.ko ELF symbols (RCG u32 +0, branch +4). Names omit cam_cc_. Source lines show rate Hz / parent / divider / m / n from camcc-yupik.c. Map 0/1/3 selectors XO=0 PLL0 MAIN/EVEN/ODD=1/2/3, PLL6 EVEN=5, map1 PLL6 MAIN=4, map3 PLL6 ODD=6. Map2 PLL2 EARLY=5. Maps 4/5/6 select respective PLL3/4/5 EVEN=6. A dash means parent not extracted.

```text
camnoc_axi_clk_src           0xc124 map3 19200000/P_BI_TCXO/1/0/0 150000000/PLL0_OUT_EVEN/4/0/0 240000000/PLL6_OUT_EVEN/2/0/0 320000000/PLL6_OUT_ODD/1/0/0 400000000/PLL0_OUT_MAIN/3/0/0 480000000/PLL6_OUT_EVEN/1/0/0
cci_0_clk_src                0xc0e0 map0 19200000/P_BI_TCXO/1/0/0 37500000/PLL0_OUT_EVEN/16/0/0
cci_1_clk_src                0xc0fc map0 19200000/P_BI_TCXO/1/0/0 37500000/PLL0_OUT_EVEN/16/0/0
cphy_rx_clk_src              0xa064 map1 19200000/P_BI_TCXO/1/0/0 300000000/PLL0_OUT_EVEN/2/0/0 400000000/PLL0_OUT_EVEN/1.5/0/0
csi0phytimer_clk_src         0xe0ac map0 19200000/P_BI_TCXO/1/0/0 300000000/PLL0_OUT_EVEN/2/0/0
csi1phytimer_clk_src         0xe0d0 map0 19200000/P_BI_TCXO/1/0/0 300000000/PLL0_OUT_EVEN/2/0/0
csi2phytimer_clk_src         0xe0f4 map0 19200000/P_BI_TCXO/1/0/0 300000000/PLL0_OUT_EVEN/2/0/0
csi3phytimer_clk_src         0xe11c map0 19200000/P_BI_TCXO/1/0/0 300000000/PLL0_OUT_EVEN/2/0/0
csi4phytimer_clk_src         0xe140 map0 19200000/P_BI_TCXO/1/0/0 300000000/PLL0_OUT_EVEN/2/0/0
fast_ahb_clk_src             0x703c map0 19200000/P_BI_TCXO/1/0/0 50000000/PLL0_OUT_EVEN/12/0/0 100000000/PLL0_OUT_EVEN/6/0/0 200000000/PLL0_OUT_EVEN/3/0/0 300000000/PLL0_OUT_MAIN/4/0/0 400000000/PLL0_OUT_MAIN/3/0/0
icp_clk_src                  0xc0b8 map0 19200000/P_BI_TCXO/1/0/0 400000000/PLL0_OUT_ODD/1/0/0 480000000/PLL6_OUT_EVEN/1/0/0 600000000/PLL0_OUT_MAIN/2/0/0
ife_0_clk_src                0xa010 map4 19200000/P_BI_TCXO/1/0/0 380000000/PLL3_OUT_EVEN/1/0/0 510000000/PLL3_OUT_EVEN/1/0/0 637000000/PLL3_OUT_EVEN/1/0/0 760000000/PLL3_OUT_EVEN/1/0/0
ife_0_csid_clk_src           0xa03c map1 19200000/P_BI_TCXO/1/0/0 75000000/PLL0_OUT_EVEN/8/0/0 300000000/PLL0_OUT_EVEN/2/0/0 400000000/PLL0_OUT_EVEN/1.5/0/0
ife_1_clk_src                0xb010 map5 19200000/P_BI_TCXO/1/0/0 380000000/PLL4_OUT_EVEN/1/0/0 510000000/PLL4_OUT_EVEN/1/0/0 637000000/PLL4_OUT_EVEN/1/0/0 760000000/PLL4_OUT_EVEN/1/0/0
ife_1_csid_clk_src           0xb03c map1 19200000/P_BI_TCXO/1/0/0 75000000/PLL0_OUT_EVEN/8/0/0 300000000/PLL0_OUT_EVEN/2/0/0 400000000/PLL0_OUT_EVEN/1.5/0/0
ife_2_clk_src                0xb07c map6 19200000/P_BI_TCXO/1/0/0 380000000/PLL5_OUT_EVEN/1/0/0 510000000/PLL5_OUT_EVEN/1/0/0 637000000/PLL5_OUT_EVEN/1/0/0 760000000/PLL5_OUT_EVEN/1/0/0
ife_2_csid_clk_src           0xb0a8 map1 19200000/P_BI_TCXO/1/0/0 75000000/PLL0_OUT_EVEN/8/0/0 300000000/PLL0_OUT_EVEN/2/0/0 400000000/PLL0_OUT_EVEN/1.5/0/0
ife_lite_0_clk_src           0xc004 map3 19200000/P_BI_TCXO/1/0/0 320000000/PLL6_OUT_ODD/1/0/0 400000000/PLL0_OUT_ODD/1/0/0 480000000/PLL6_OUT_EVEN/1/0/0 600000000/PLL0_OUT_MAIN/2/0/0
ife_lite_0_csid_clk_src      0xc020 map1 19200000/P_BI_TCXO/1/0/0 75000000/PLL0_OUT_EVEN/8/0/0 300000000/PLL0_OUT_EVEN/2/0/0 400000000/PLL0_OUT_EVEN/1.5/0/0
ife_lite_1_clk_src           0xc048 map3 19200000/P_BI_TCXO/1/0/0 320000000/PLL6_OUT_ODD/1/0/0 400000000/PLL0_OUT_ODD/1/0/0 480000000/PLL6_OUT_EVEN/1/0/0 600000000/PLL0_OUT_MAIN/2/0/0
ife_lite_1_csid_clk_src      0xc064 map1 19200000/P_BI_TCXO/1/0/0 75000000/PLL0_OUT_EVEN/8/0/0 300000000/PLL0_OUT_EVEN/2/0/0 400000000/PLL0_OUT_EVEN/1.5/0/0
mclk0_clk_src                0xe000 map2 19200000/PLL2_OUT_EARLY/1/1/75 24000000/PLL2_OUT_EARLY/10/1/6 34285714/PLL2_OUT_EARLY/2/1/21
mclk2_clk_src                0xe038 map2 19200000/PLL2_OUT_EARLY/1/1/75 24000000/PLL2_OUT_EARLY/10/1/6 34285714/PLL2_OUT_EARLY/2/1/21
mclk3_clk_src                0xe054 map2 19200000/PLL2_OUT_EARLY/1/1/75 24000000/PLL2_OUT_EARLY/10/1/6 34285714/PLL2_OUT_EARLY/2/1/21
slow_ahb_clk_src             0x7058 map0 19200000/P_BI_TCXO/1/0/0 80000000/PLL0_OUT_EVEN/7.5/0/0
xo_clk_src                   0xc1a4 map9 19200000/P_BI_TCXO/1/0/0
bps_ahb_clk                  0x7070 slow_ahb_clk_src
camnoc_axi_clk               0xc140 camnoc_axi_clk_src
camnoc_dcd_xo_clk            0xc148 xo_clk_src
cci_0_clk                    0xc0f8 cci_0_clk_src
cci_1_clk                    0xc114 cci_1_clk_src
core_ahb_clk                 0xc1a0 slow_ahb_clk_src
cpas_ahb_clk                 0xc11c slow_ahb_clk_src
csi0phytimer_clk             0xe0c4 csi0phytimer_clk_src
csi1phytimer_clk             0xe0e8 csi1phytimer_clk_src
csi2phytimer_clk             0xe10c csi2phytimer_clk_src
csi3phytimer_clk             0xe134 csi3phytimer_clk_src
csi4phytimer_clk             0xe158 csi4phytimer_clk_src
csiphy0_clk                  0xe0c8 cphy_rx_clk_src
csiphy1_clk                  0xe0ec cphy_rx_clk_src
csiphy2_clk                  0xe110 cphy_rx_clk_src
csiphy3_clk                  0xe138 cphy_rx_clk_src
csiphy4_clk                  0xe15c cphy_rx_clk_src
icp_ahb_clk                  0xc0d8 slow_ahb_clk_src
icp_clk                      0xc0d0 icp_clk_src
ife_0_axi_clk                0xa080 camnoc_axi_clk_src
ife_0_clk                    0xa028 ife_0_clk_src
ife_0_cphy_rx_clk            0xa07c cphy_rx_clk_src
ife_0_csid_clk               0xa054 ife_0_csid_clk_src
ife_0_dsp_clk                0xa038 ife_0_clk_src
ife_1_axi_clk                0xb068 camnoc_axi_clk_src
ife_1_clk                    0xb028 ife_1_clk_src
ife_1_cphy_rx_clk            0xb064 cphy_rx_clk_src
ife_1_csid_clk               0xb054 ife_1_csid_clk_src
ife_1_dsp_clk                0xb038 ife_1_clk_src
ife_2_axi_clk                0xb0d4 camnoc_axi_clk_src
ife_2_clk                    0xb094 ife_2_clk_src
ife_2_cphy_rx_clk            0xb0d0 cphy_rx_clk_src
ife_2_csid_clk               0xb0c0 ife_2_csid_clk_src
ife_2_dsp_clk                0xb0a4 ife_2_clk_src
ife_lite_0_clk               0xc01c ife_lite_0_clk_src
ife_lite_0_cphy_rx_clk       0xc040 cphy_rx_clk_src
ife_lite_0_csid_clk          0xc038 ife_lite_0_csid_clk_src
ife_lite_1_clk               0xc060 ife_lite_1_clk_src
ife_lite_1_cphy_rx_clk       0xc084 cphy_rx_clk_src
ife_lite_1_csid_clk          0xc07c ife_lite_1_csid_clk_src
ipe_0_ahb_clk                0x8040 slow_ahb_clk_src
mclk0_clk                    0xe018 mclk0_clk_src
mclk2_clk                    0xe050 mclk2_clk_src
mclk3_clk                    0xe06c mclk3_clk_src
```

## 4 · CCI transaction engine

CCI0 0AC4A000 SPI 1CC, CCI1 0AC4B000 SPI 10F, each 1000 bytes hex. D 24013–24100,24167–24254. Reference cam_cci_hwreg.h, cam_cci_dev.h:234ff, cam_cci_soc.c:9–190, cam_cci_core.c:110–121,665–694,751–921,1030–1092,1303–1425. Stock camera.ko cam_cci_init_master+BC..+E4 confirms full and partial reset literals.

* VERSION 00, RESET 04, START 08, HALT_REQ 34. Global IRQ apply C00=1. Mask/clear/status bank0 C04/C08/C0C, bank1 C10/C14/C18. First exclusive init writes 0F73F3F7 then 1 to RESET, awaits bank0 bit24. Already active controller uses master reset 3F1 or 3F001 only with ownership. Reference installs masks 7FFF7FF7 and 00110000 and clears those bits, then global apply. On each IRQ snapshot both, clear observed bits, apply. Never race ISR and poller.
* M = 100 + 100×master. M+00 SCL high:low, +04 setup stop:start, +08 hold data:start (each pair 16:16), +0C buffer, +10 stretch<<8 | readhold<<4 | spike. +18 FIFO pop, +1C word level, +20 threshold=30. DT values at 37.5 MHz in that order below.

|profile|+00|+04|+08|+0C|+10|
|---|---|---|---|---|---|
|standard|00C900AE|00CC00E7|001600A2|E3|63|
|fast|00260038|00280028|00160023|3E|63|
|custom|00260038|00280028|00160023|3E|163|
|fast plus|00100016|00110012|0010000F|18|33|

* Q=300+200×master+100×queue. Q+00 EXEC_WORD_CNT, +04 CUR_WORD_CNT, +08 CUR_CMD, +0C REPORT_STATUS, +10 LOAD_DATA. Serialize per master, require empty queue, write each word to same LOAD port, verify current count equals submitted words, copy count to EXEC, barrier, START=1<<(2×master+queue). Use small transactions, stay within even the smaller 64/16 decimal Q0/Q1 capacities.
* Read Q1 five words in order. SET_PARAM=1|(sid7<<4)|(retries<<16)|(id_map<<18), LOCK=6, WRITE_DISABLE_P=2B|(reg_hi<<8)|(reg_lo<<16), READ=0A|(byte_count<<4), UNLOCK=7. With retries and map zero, front [1A1,6,16002B,2A,7] START=2, wide [101,6,16002B,2A,7] START=8, UW [2D1,6,2B,2A,7] START=2. Repeated start, no STOP between register and read.
* Await bank0 RD_DONE 1/1000 for master 0/1. Expect floor(N/4)+1 words including a leading SID byte. Drain little-endian bytes, discard only first byte, keep N. For N=2, ID=((word>>8)&FF)<<8 | ((word>>16)&FF). For longer burst drain as threshold bank1 10000/100000 fires, resume per cam_cci_core.c:1091–1190, handle final RD_DONE, count total. Prefer bounded short reads for probe.
* Write Q0 SET_PARAM, LOCK, packet words, UNLOCK, REPORT=308|(report_id<<4) with 4-bit ID. Packet bytes [09|(payload_len<<4),reg_hi,reg_lo,data...] with payload_len counting address and data only, pack low byte first into u32s and zero-pad last. Keep payload ≤10 decimal. E.g. stream-on bytes 49 01 00 01 03 → words 01000149,00000003. Use one packet per record, wait Q0 report 10/10000, then apply record delay. No coalescing across delays or indirect port writes.
* Reject bank0 errors 18000EE6/60EE6000 including Q0/Q1 NACK bits 27/28 or 29/30 decimal. Q1 report masks 100/100000. HALT_REQ=1<<master, halt ACK 02000000/04000000, reset affected owned master, replay timing and clear IRQs. Use bounded timeouts, e.g. proposed 50 ms for a short transfer, no unbounded retries. Log raw status, FIFO level, queue registers and clock status before recovery. Do not reset a shared active master. Stage 2a passes on repeatable exact IDs after independent power cycles and clean shutdown, no init writes.

## 5 · Receiver and fabric

MMIO and **DT SPI** in hex, add 20h for GIC INTID on this platform. Use translated OS resources. D 23883–24012, 24622–24838, 24990ff. Linux resources overlap by design. CSID is inside its VFE window at +4000. Do not claim that page twice.

|block|base / length / SPI|paired VFE base / length / SPI|D cam_hw_pid|
|---|---|---|---|
|PHY0|0ACE0000 / 2000 / 1DD| | |
|PHY2|0ACE4000 / 2000 / 1DF| | |
|PHY3|0ACE6000 / 2000 / 1C0| | |
|CSID0|0ACB3000 / 1000 / 1D0|0ACAF000 / 5200 / 1D1|18,08|
|CSID1|0ACBA000 / 1000 / 1D2|0ACB6000 / 5200 / 1D3|19,09|
|CSID2|0ACC1000 / 1000 / 280|0ACBD000 / 5200 / 281|03,0A|
|Lite0 index 3|0ACC8000 / 1000 / 1D4|0ACC4000 / 5000 / 1D5|0B|
|Lite1 index 4|0ACCF000 / 1000 / 167|0ACCB000 / 5000 / 168|0C|

**CPAS** top 0AC40000/1000, CAMNOC 0AC9F000/10000 SPI 1CB. Read camera and CPAS versions at top+0/+4 (cam_cpastop_hw.c:267–275), verify Titan165 CPAS100 before applying cpastop_v165_100.h. CAMNOC SBM enable/status/flag clear 2240/2248/2280. RDI write port shared across IFE0–4 offsets/values from lines 252–325: 3630=55554433,3634=66666666,3638=1030 (urgency field mask 1FF0 shift 4),3640=FFFFFF00,3648=000F,4808=2,4820=07070707,4824=07070707. Coordinate with platform QoS owner. These values alone cannot establish fabric bandwidth or unlock access.

**PHY supplies** D 16923–16931,23890–23905 and peers. Titan, shared refgen 088E7000/84 (Kona variant RMW +80 bit0=1, 5 µs ramp per DT, drivers/regulator/refgen.c), PM7325 L6 1.2–1.26 V and PM8350C L10 0.9–1.05 V, loads 54000 and 96400 µA. Hold votes, enable PHY clocks, reset before setup, release in reverse after quiescence. Avoid disabling shared refgen.

### CSIPHY v1.2.1 stock table

Extracted from camera.ko ELF names below, little-endian four u32 per entry (offset,value,delay µs,type), lane row stride 43 entries, active lengths D=20 ×5 and C=33 ×3. Reference cam_csiphy_core.c:108–122,247–300,641–718,790–940. Ordered 32-bit writes. Reset row writes literal including 814=00. Common row only, replace starred value with D5 D-PHY or 2A C-PHY. Three-character values ending D or C mean **first two digits only**, conditional D or C. +n is post-delay µs. SKIP means omit. LO/HI = low/high byte of settle count (front 15h, UW 1Bh, wide 1Ah). Apply reset, common, exactly one lane family in row order, C-PHY delta if needed, IRQ row. Keep duplicate writes.

```text
csiphy_reset_reg_1_2_1
814=00*+5 818=00 81C=00 800=01+1 800=00
csiphy_common_reg_1_2_1
814=D5* 818=01 81C=02D 81C=52C 800=03+1 800=02D 800=0EC
csiphy_2ph_v1_2_1_reg
030=00 900=05 908=10 904=00 904=07 004=0C 02C=01 034=07 010=02 01C=08 03C=B8 008=LO 000=8D 00C=00SKIP 038=FE 014=80 028=00SKIP 024=00SKIP 800=02 884=01
730=00 C80=05 C88=10 C84=00 C84=07 704=0C 72C=01 734=07 710=02 71C=08 73C=B8 708=LO 700=80 70C=A5 738=1F 714=80 728=04 724=00SKIP 800=02 884=01
230=00 A00=05 A08=10 A04=00 A04=07 204=0C 22C=01 234=07 210=02 21C=08 23C=B8 208=LO 200=8D 20C=00SKIP 238=FE 214=80 228=00SKIP 224=00SKIP 800=02 884=01
430=00 B00=05 B08=10 B04=00 B04=07 404=0C 42C=01 434=07 410=02 41C=08 43C=B8 408=LO 400=8D 40C=00SKIP 438=FE 414=80 428=00SKIP 424=00SKIP 800=02 884=01
630=00 C00=05 C08=10 C04=00 C04=07 604=0C 62C=01 634=07 610=02 61C=08 63C=B8 608=LO 600=8D 60C=00SKIP 638=FE 614=80 628=00SKIP 624=00SKIP 800=02 884=01
csiphy_3ph_v1_2_1_reg
990=00 994=00 998=00 990=08 994=08 998=1A 98C=AF+1 15C=46 168=A0 104=06 10C=LO 108=HI 114=20 150=00 188=00 18C=7F 190=7F 118=3E 11C=41 120=41 124=7F 128=00 12C=00 160=02 1CC=41 1DC=50 984=20 988=05 980=60 9AC=35 9B0=01 800=0E 884=01
A90=00 A94=00 A98=00 A90=08 A94=08 A98=1A A8C=AF+1 35C=46 368=A0 304=06 30C=LO 308=HI 314=20 350=00 388=00 38C=7F 390=7F 318=3E 31C=41 320=41 324=7F 328=00 32C=00 360=02 3CC=41 3DC=50 A84=20 A88=05 A80=60 AAC=35 AB0=01 800=0E 884=01
B90=00 B94=00 B98=00 B90=08 B94=08 B98=1A B8C=AF+1 55C=46 568=A0 504=06 50C=LO 508=HI 514=20 550=00 588=00 58C=7F 590=7F 518=3E 51C=41 520=41 524=7F 528=00 52C=00 560=02 5CC=41 5DC=50 B84=20 B88=05 B80=60 BAC=35 BB0=01 800=0E 884=01
csiphy_irq_reg_1_2_1
82C=FF 830=FF 834=FB 838=FF 83C=7F 840=FF 844=FF 848=EF 84C=FF 850=FF 854=FF
```

C-PHY delta mandatory after base table. data_rate_delta_table_1_2_1 and cam_csiphy_1_2_1_hwreg.h:393ff. Select first inclusive bandwidth ≥ HAL command rate. For each trio i=0,1,2 add 200h×i to 144/164/16C. Up to 5.70e9 write 32/0B/25. Up to 7.98e9 B2/33/1D then 9B4+100h×i=03 delay 1 µs. Up to 10.26e9 B2/33/25 then same last offset=02 delay 1 µs. Higher unverified. Nominal wide uses first. IRQ status 8B0+4i, clear 858+4i for i=0..10 decimal, global command 828. Snapshot before clear.

### CSID

Reference cam_ife_csid17x.c:48–50 aliases csid165_204 to 175_200 (stock relocation at cam_ife_csid165_204_hw_info+0 targets 6D480, cam_ife_csid_175_200_reg_offset). Lite165 uses lite_17x. Both use ordered writes, offsets relative to CSID. See cam_ife_csid_core.c:481–555,1890–1908,2602–2762,3095ff,3790ff.

1. VERSION 00. IRQ groups status/mask/clear/set +0/+4/+8/+C at TOP 70, RX 20, RDI0 full 40 or Lite 30, next RDI +10. IRQ_CMD 80=1 commits clears. Full IPP/PPP groups 30/A0. Mask paths and clear pending including RX 0FFFFFFF, RDI full FFFF or Lite 7FFF. RX_CFG1 104=80, preload RDI CFG0=2 for all (full 3, Lite 4), full IPP/PPP 200/700=1. For each reset clear TOP bit0 and commit. SW strobe 10=1 then unmask TOP bit0 and commit, await status bit0. HW unmask and commit before strobe 10=1E, await same. Ack each. Independent path reset +40=7F, wait path IRQ bit1.
2. RX_CFG0 100=(lanes−1)|(laneAssign<<4)|(phyIndex<<20)|(threePhase<<24). Proposed direct lane configuration front 00032103, UW 00232103, wide 01302102. Confirm route and lane order on hardware. RX_CFG1 104=41 (MISR+ECC, low VC). RX reset strobe 110. Log RX errors separately from RDI.
3. RDI base B full 300 or Lite 200 plus 100 per index. For CID0 VC0 DT2B packed pass-through, no RPP/crop/drop, CFG0 B+00 = (CID<<27)|(VC<<22)|(DT<<16)|(F<<12)|7 = 002BF007. CFG1 +04=2 post-IRQ timestamp. Set pattern/period pairs +0C/10, +14/18, +24/28, +2C/30 to 0/1. CTRL +08=0 halt, then CFG0 |= 80000000. Status +50, MISR +54..60, measures +78..80, SOF +90/+94. Observe path IRQ bit12 input SOF, 9 input EOF, 4/3 subsampled SOF/EOF, 2 FIFO overflow. Unmask events and errors before start. CTRL=1 resumes at frame boundary only after sink ready. CTRL=0 halt at boundary, 2 immediate for recovery.

### VFE RDI0 → WM0

Reference cam_vfe.c:68, cam_vfe_lite16x.h:14–190 and cam_vfe165_160.h:196–235,315–329,430–475. Both stock vfe16x_bus_hw_info and vfe165_160_bus_hw_info at symbol +60h contain the same 17 WM0 offsets. See cam_vfe_bus_ver2.c:1187–1203,1431–1445,3259–3353,3421–3461,3805–3859. Offsets below are **VFE-relative**, no extra 2000 bias.

* VERSION/CAP 00/04, global reset 18. cam_vfe_top_ver2.c:538–557 masks to bit31 at 5C and writes 3F9F for HW+regs or 3F87 HW. Await bit31 at 6C, clear 64, global 58=1. Top mask 5C/60, clear 64/68, status 6C/70. RDI0 SOF 08000000, update 20, bus WR 200 in status0. Watch status1 errors including mask 3C. REG_UPDATE 4AC write 2 for RDI0, 4/8 for RDI1/2. Confirm event, not just readback.
* Bus version/cap/reset/CGC 2000/2004/2008/200C. Bus masks 2044/48/4C, clear 2050/54/58, status 205C/60/64, apply 2068=1. WM0 done bank1 bit0, unmask at 2048 and enable top bus route. Capture 206C/2070 composite errors. Reference bus init 2080=0, 200C=FFFFF, 211C=0, 2084=FFFFFF (24 client no-sync). Full debug cfg 226C=82. Lite lacks that named field, never translate an absent offset into a write at zero.
* WM0 status 2200/04, cfg 2208, header addr/cfg 220C/2210, image IOVA 2214, offset 2218. Use non-UBWC. **MIPI RAW10 is frame-based**, width 221C=FF01, height 2220=0, packer 2224=0, stride 2228=FF01, burst 225C=F. Buffer update explicitly excludes WM<3 from ordinary stride override. IRQ subsample period/pattern 2248/224C and frame drop period/pattern 2250/2254 come from HFR configuration. Proposed every-frame 0/1 for each pair, verify with counters. Do not confuse these with CSID patterns. 2258 frame increment = allocated plane stride × slice height. Enqueue one 32-bit DMA logical address at 2214 for period 0, set 2258 and 2208=3, barrier then RDI update. Source writes period+1 addresses for HFR. No buffer length guard is implied by FF01.
* First use mapped, page-aligned, padded buffers below 4 GiB **IOVA**, allow extra headroom, guard pages and cache synchronization via DMA framework. Example front minimum 4,976,640 bytes, wide 2,949,120, UW 3,901,440. Do not assume UW tight line packing across bus beats. Inspect actual row boundaries. Keep spare buffers mapped through shutdown. Stop sensor and halt CSID, drain bus and IRQs, disable WM, verify quiescence before unmap. On timeout retain mappings until reset confirms no writer.

## 6 · Windows ownership, SIDs and hard stop conditions

**D 19281–19297,24417–24443**. apps-smmu qcom,qsmmu-v500 15000000/100000, TCU 151DA000/20, skip-init, three-level. cam_smmu/msm_cam_smmu_ife phandle target 1A, 16 tuples SID 800..8E0 and C00..CE0 step 20, each with second cell 4E0. Preserve cells as encoded, do not treat 4E0 as a bank number. IO region start 100000 length FFE00000, end exclusive FFF00000. Linux requests a shared IFE DMA domain, non-fatal faults, stall-disable. No static CB number. PID and CCI SID are distinct from SMMU SID.

**v36 direct AML decode.** silicium/uefi-v36-release/Mu-spacewar-v36-release.bin SHA prefix cf7259c191e21732. Decode LZMA-alone from decimal offset 57504. In expanded bytes DSDT 437248h length 81277 decimal and IORT 45C620h (decimal 4572704) length 135Ah both checksum zero. DSDT OEM table SDM7280. Below are AML declarations, not proof of active Windows bindings. HIDs have QCOM prefix, each camera _STA returns 0F in inspected image.

|device / HID|v36 evidence|
|---|---|
|CAMP 0A32|_HID at DSDT+11488, depends PEP0 PMIC PML0 ARPC NSP0. CPAS top, CAMNOC **8000** length, CCI0/1. IRQs 1EC,12F,1EB. Respect shorter Windows CAMNOC length.|
|CAMS 0A26, CAMF 0A06, CAMI 0A99, CAMT 0ACE, CAMU 0ACF|_HIDs +11529..1198D. Sensor placeholders depend on MPCS. Do not equate all five to populated sensors.|
|MPCS 0A98, FLSH 0A27, JPGE 0A33|MPCS +11AFA depends CAMP, PHY0..4 2000 each, GIC 1FD,1FE,1FF,1E0,9A.|
|VFE0 0A25|+11C44 depends MMU0 PEP0 CAMP. Includes 0ACC4000/5000 and 0ACCB000/5000 covering both Lite CSIDs. Full IFE windows absent from this _CRS. No CAMCC range here.|
|GPU0.AVS0|_ADR 24321, AVStream child. Check its DMA association before binding a standalone driver.|

silicium/woa-kodiak/Drivers/Camera INF matches Platform, FrontSensor, AuxiliarySensor, Flash, ISP, MIPICSI, JPEGEncoder to 0A32/06/99/27/25/98/33 respectively. No explicit lowercase cam_cc_* or gcc_camera_* clock strings found in these camera SYS files (ASCII and UTF-16LE search) or camera AML block. No proof of a working spacewar sensor miniport, PEP vote sequence or automatic clock enable. Coordinate with loaded drivers. Reserve GPIO, CAMCC and other missing resources via platform integration.

**IORT is decisive for attribution.** Revision 0, 18 nodes decimal, first at 30h. At IORT+10D8 named component \_SB.GPU0.AVS0 has 25 mappings with NumIds=0, flags=0, output reference 30h → SMMU 15000000. Input 01030000..03 → 2000,2020,2040,2062. **01030004..0B → 800,820,840,860,880,8A0,8C0,8E0. 0103000C..13 → C00,C20,C40,C60,C80,CA0,CC0,CE0.** 01030014..18 → 2080,20A0,2140,2100,2120. No corresponding VFE0 named component. JPGE has separate 20C0/20E0. Reproduce by reading node count/offset at IORT+36/+40 decimal, walking <BHBIII> headers by length, name at +29 decimal for type 1, mappings <5I> at node+mappingOffset.

**No bypass assumption.** Neither static table resolves live SMR/S2CR, CB, stage or firmware policy. Use the correct Windows DMA adapter/domain for these streams and verify device logical addresses, active matching entries, fault reporting and permissions under platform ownership. Treat translation as required until proven otherwise. Another device's physical allocation or DMA handle is insufficient. Never globally alter SMMU or steal a CB. Without mapping proof, leave WM disabled and stop at receiver diagnostics.

## 7 · Proposed acceptance trace

1. Record device owners, power votes, accessible clock readbacks and GPIO snapshots. Start CCI and one power sequence. Log selected SID, ID bytes, retry and NACK status, repeat after teardown. On all-FF/00 verify reset, shared VIO and MCLK before changing addresses.
2. After ID success, write init then mode with sensor stopped. Check dimensions and timing. Acquire PHY and fabric rails, clocks and DMA mappings. Reset PHY/CSID/VFE, configure RX and halted RDI, prepare WM and IRQs, issue update then resume RDI and stream on last. Do not wait for a frame-dependent event before stream on.
3. Timestamp PHY status, RX errors, RDI SOF/EOF, VFE update/SOF and bus done, SMMU faults. Proposed timeout 250 ms after stream on. If PHY silent inspect pin power and rate. If RX active but no RDI inspect VC/DT/phase and PHY selection. If RDI active but no WM completion inspect route, update, IRQ masks, address and faults.
4. Stop promptly, synchronize DMA and check guard integrity. Verify payload changes across two captures and exposure changes, unpack four RAW10 pixels from five bytes (high eight in bytes 0..3, corresponding low two from byte 4 at shifts 0,2,4,6). Reject untouched sentinel, constant data or IRQ alone as proof. Confirm row pitch and Bayer phase. Power down per table, release votes last.

**Still open for hardware** — effective CFA, physical link rates and margin, UW AF wiring action, actual module population, clock and QoS ownership, live SID routing and bank, HFR values and packed stride. The static register plan translates the downstream driver into a proposed single-frame path. No cold-boot or capture validation was performed.

## Evidence index

Local report silicium/review-camera-spec/report_camera.md used for topology, verified against D and silicium/research-dts/los-kernel/arch/arm64/boot/dts/vendor/qcom/camera/{abra-camera-sensor,yupik-camera}.dtsi. Stock stock-rom/vx/lib/modules/5.4-gki/camera.ko SHA prefix 6dfd67339272922e, camcc-yupik.ko 4a9b1699484b0dc1, HAL 15ac843686823f3f. Downstream sources below supply field meanings and execution order where local checkout is sparse. They are reference code, not assumed identical builds. Line numbers refer to inspected lineage-24.0 snapshot.

- [cpastop_v165_100.h](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_cpas/cpas_top/cpastop_v165_100.h)
- [cam_ife_csid175_200.h](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_isp/isp_hw_mgr/isp_hw/ife_csid_hw/cam_ife_csid175_200.h)
- [cam_ife_csid17x.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_isp/isp_hw_mgr/isp_hw/ife_csid_hw/cam_ife_csid17x.c)
- [cam_ife_csid_core.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_isp/isp_hw_mgr/isp_hw/ife_csid_hw/cam_ife_csid_core.c)
- [cam_ife_csid_lite17x.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_isp/isp_hw_mgr/isp_hw/ife_csid_hw/cam_ife_csid_lite17x.c)
- [cam_ife_csid_lite17x.h](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_isp/isp_hw_mgr/isp_hw/ife_csid_hw/cam_ife_csid_lite17x.h)
- [cam_vfe165_160.h](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_isp/isp_hw_mgr/isp_hw/vfe_hw/vfe17x/cam_vfe165_160.h)
- [cam_vfe_lite16x.h](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_isp/isp_hw_mgr/isp_hw/vfe_hw/vfe17x/cam_vfe_lite16x.h)
- [cam_vfe_bus_ver2.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_isp/isp_hw_mgr/isp_hw/vfe_hw/vfe_bus/cam_vfe_bus_ver2.c)
- [cam_vfe_camif_lite_ver2.h](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_isp/isp_hw_mgr/isp_hw/vfe_hw/vfe_top/cam_vfe_camif_lite_ver2.h)
- [cam_vfe_camif_lite_ver3.h](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_isp/isp_hw_mgr/isp_hw/vfe_hw/vfe_top/cam_vfe_camif_lite_ver3.h)
- [cam_vfe_rdi.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_isp/isp_hw_mgr/isp_hw/vfe_hw/vfe_top/cam_vfe_rdi.c)
- [cam_cci_core.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_sensor_module/cam_cci/cam_cci_core.c)
- [cam_cci_dev.h](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_sensor_module/cam_cci/cam_cci_dev.h)
- [cam_cci_hwreg.h](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_sensor_module/cam_cci/cam_cci_hwreg.h)
- [cam_csiphy_core.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_sensor_module/cam_csiphy/cam_csiphy_core.c)
- [cam_csiphy_1_2_1_hwreg.h](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_sensor_module/cam_csiphy/include/cam_csiphy_1_2_1_hwreg.h)
- [cam_sensor_util.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_sensor_module/cam_sensor_utils/cam_sensor_util.c)
- [camcc-yupik.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/drivers/clk/qcom/camcc-yupik.c)
- [cam_cpastop_hw.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_cpas/cpas_top/cam_cpastop_hw.c)
- [cam_ife_csid_core.h](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_isp/isp_hw_mgr/isp_hw/ife_csid_hw/cam_ife_csid_core.h)
- [cam_ife_csid_hw_intf.h](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_isp/isp_hw_mgr/isp_hw/include/cam_ife_csid_hw_intf.h)
- [cam_vfe.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_isp/isp_hw_mgr/isp_hw/vfe_hw/vfe17x/cam_vfe.c)
- [cam_vfe_top_ver2.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_isp/isp_hw_mgr/isp_hw/vfe_hw/vfe_top/cam_vfe_top_ver2.c)
- [cam_csiphy_dev.h](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_sensor_module/cam_csiphy/cam_csiphy_dev.h)
- [cam_sensor_cmn_header.h](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_sensor_module/cam_sensor_utils/cam_sensor_cmn_header.h)
- [clk-rcg2.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/drivers/clk/qcom/clk-rcg2.c)
- [clk-alpha-pll.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/drivers/clk/qcom/clk-alpha-pll.c)
- [gcc-yupik.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/drivers/clk/qcom/gcc-yupik.c)
- [gdsc-regulator.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/drivers/clk/qcom/gdsc-regulator.c)
- [refgen.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/drivers/regulator/refgen.c)
- [cam_cci_soc.c](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_sensor_module/cam_cci/cam_cci_soc.c)
- [cam_vfe_bus_ver2.h](https://github.com/LineageOS/android_kernel_nothing_sm7325/blob/lineage-24.0/techpack/camera/drivers/cam_isp/isp_hw_mgr/isp_hw/vfe_hw/vfe_bus/cam_vfe_bus_ver2.h)
