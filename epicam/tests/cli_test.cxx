// SPDX-License-Identifier: MIT
#include "check.hxx"
#include "../src/cli/cli_logic.hxx"
#include <string>
#include <vector>
using namespace epi::cam::cli;

static Request P(std::vector<const char*> a) { return Parse(static_cast<int>(a.size()), a.data()); }

int main()
{
    CHECK(P({"af-cal","wide"}).Sensors == 2 && P({"af-cal","uw"}).Sensors == 4 && P({"af-cal","all"}).Sensors == 6);
    CHECK(P({"af-cal","front"}).What == Verb::Usage && P({"af-cal","all","--trace"}).What == Verb::Usage);
    const auto focused = P({"capture","wide","--focus","500"});
    CHECK(focused.What == Verb::Capture && !focused.RawPath && focused.Capture.Focus == 500);
    CHECK(P({"capture","front","x","--focus","0"}).What == Verb::Usage);
    CHECK(P({"capture","wide","x","--focus","1001"}).What == Verb::Usage);
    CHECK(P({"capture","wide","x","--focus","2","--focus-dac","120"}).What == Verb::Usage);
    CHECK(P({"capture","uw","x","--focus","0"}).Capture.Flags == (EPC_RING_PATH | EPC_CAPTURE_FOCUS));
    CHECK(P({"capture","wide","x","--focus-dac","0x3FA"}).Capture.Focus == 1018);
    CHECK(P({"ring-test","front"}).Capture.Frames == 8 && P({"ring-test","front"}).Capture.Flags == (EPC_RING_PATH | EPC_CAPTURE_RING));
    CHECK(P({"ring-test","wide","--frames","0"}).What == Verb::Usage && P({"ring-test","uw","--frames","61"}).What == Verb::Usage);
    CHECK(P({"ring-test","uw","--rotate","45"}).What == Verb::Usage && P({"ring-test","front","--focus","100"}).What == Verb::Usage);
    CHECK(P({"ring-test","wide","--raw","--bmp","x"}).What == Verb::Usage);
    const Request ring = P({"ring-test","uw","--rotate","270","--frames","60","--bench-isp","--focus","500","--raw","a","--nv12","b","--bmp","c"});
    CHECK(ring.What == Verb::Ring && ring.Capture.Rotate == 270 && ring.Capture.Frames == 60 && ring.Capture.Focus == 500);
    CHECK(ring.Capture.Flags == (EPC_RING_PATH | EPC_CAPTURE_RING | EPC_CAPTURE_ISP | EPC_CAPTURE_FOCUS));
    CHECK(*ring.RawPath == 'a' && *ring.Nv12Path == 'b' && *ring.BmpPath == 'c');
    CHECK(P({}).What == Verb::Usage && P({"dia"}).What == Verb::Usage && P({"diag", "x"}).What == Verb::Usage && P({"clock-check", "--trace"}).What == Verb::Usage);
    CHECK(P({"diag"}).What == Verb::Diag && P({"clock-check"}).What == Verb::ClockCheck);
    CHECK(P({"probe"}).What == Verb::Usage && P({"probe", "rear"}).What == Verb::Usage);
    Request r = P({"probe", "front"});
    CHECK(r.What == Verb::Probe && r.Sensors == 1 && r.Repeat == 1 && r.Flags == 0 && !r.Trace);
    CHECK(P({"probe", "wide"}).Sensors == 2 && P({"probe", "uw"}).Sensors == 4 && P({"probe", "all"}).Sensors == 7);
    CHECK(P({"probe", "uw"}).Flags == 0);                   // GPIO71 only on request
    r = P({"probe", "all", "--repeat", "10", "--uw-vaf-gpio71", "--trace"});
    CHECK(r.What == Verb::Probe && r.Repeat == 10 && r.Flags == EPC_FLAG_UW_VAF71 && r.Trace);
    CHECK(FlagsFor(r, EPC_UW) == EPC_FLAG_UW_VAF71 && FlagsFor(r, EPC_FRONT) == 0 && FlagsFor(r, EPC_WIDE) == 0);
    CHECK(P({"probe", "front", "--uw-vaf-gpio71"}).What == Verb::Usage);
    for (const char* n : {"0", "11", "-1", "1x", "", " 1", "4294967297"}) CHECK(P({"probe", "uw", "--repeat", n}).What == Verb::Usage);
    CHECK(P({"probe", "uw", "--repeat"}).What == Verb::Usage);

    r = P({"rx-check"});
    CHECK(r.What == Verb::RxCheck && !r.Trace && P({"rx-check", "--trace"}).Trace && P({"rx-check", "--repeat", "2"}).What == Verb::Usage && P({"rx-check", "front", "wide"}).What == Verb::Usage && P({"rx-check", "rear"}).What == Verb::Usage && r.Camera == 0 && P({"rx-check", "front"}).Camera == 0 && P({"rx-check", "wide", "--trace"}).Camera == 1 && P({"rx-check", "uw"}).Camera == 2 && P({"diag", "uw"}).What == Verb::Usage);
    r = P({"capture", "front", "a.raw"});
    CHECK(r.What == Verb::Capture && std::string(r.RawPath) == "a.raw" && !r.BmpPath && r.Bayer == 0 && !r.AllBayer && r.Capture.Skip == 0 && r.Capture.Flags == 0);
    CHECK(P({"capture", "front", "a", "--enable-tbu", "--ife0-gdsc", "--vfe-cgc"}).Capture.Flags == (EPC_CAPTURE_TBU | EPC_CAPTURE_IFE0 | EPC_CAPTURE_CGC));
    CHECK(P({"tbu-check"}).What == Verb::TbuCheck && P({"tbu-check", "x"}).What == Verb::Usage && P({"diag", "--tbu-status"}).TbuStatus && !P({"diag"}).TbuStatus && P({"rx-check", "--tbu-status"}).What == Verb::Usage);
    r = P({"dma-dry"});
    CHECK(r.What == Verb::DmaDry && r.Capture.Flags == EPC_CAPTURE_DRY && r.Capture.Skip == 0);
    r = P({"dma-dry", "--enable-tbu", "--camnoc-qos", "--trace"});
    CHECK(r.What == Verb::DmaDry && r.Capture.Flags == (EPC_CAPTURE_DRY | EPC_CAPTURE_TBU | EPC_CAPTURE_QOS) && r.Trace && P({"dma-dry", "--skip", "1"}).What == Verb::Usage);
    r = P({"arm-dry", "--use-smmu", "--enable-tbu-clks", "--trace"});
    CHECK(r.What == Verb::ArmDry && r.Capture.Flags == (EPC_CAPTURE_ARM | EPC_CAPTURE_SMMU | EPC_CAPTURE_TBU_CLKS) && r.Trace && P({"arm-dry"}).Capture.Flags == 0x200 && P({"arm-dry", "--use-smmu"}).Capture.Flags == 0x300 && P({"arm-dry", "x"}).What == Verb::Usage);
    CHECK(P({"capture", "front", "a", "--use-smmu", "--enable-tbu-clks"}).Capture.Flags == 0x180 && P({"dma-dry", "--use-smmu", "--enable-tbu-clks"}).Capture.Flags == 0x1C0);
    CHECK(P({"mmu-check"}).What == Verb::MmuCheck && !P({"mmu-check"}).TestMap && P({"mmu-check", "--test-map"}).TestMap && P({"mmu-check", "x"}).What == Verb::Usage && P({"tbu-check", "--test-map"}).What == Verb::Usage);
    CHECK(std::string(VoteText(0x221)) == "voted, runs" && std::string(VoteText(0x220)) == "NOT voted here, runs" && std::string(VoteText(0xFFFFFFFF)) == "no answer");
    CHECK(std::string(VoteText(0x40000001)) == "voted, but does NOT run" && std::string(VoteText(0x80000000)) == "NOT voted, does NOT run");
    CHECK(IsSmmuStatus(EPC_SMMU_NO_PROVIDER) && IsSmmuStatus(EPC_SMMU_STATE) && !IsSmmuStatus(EPC_MMU_CLOCK_OFF) && !IsSmmuStatus(EPC_STATUS_COUNT));
    CHECK(std::string(StatusText(EPC_SMMU_STATE)) == "SMMU_STATE" && std::string(StatusText(EPC_MMU_CLOCK_OFF)) == "MMU_CLOCK_OFF" && std::string(StatusText(EPC_SMMU_BUSY)) == "SMMU_BUSY");
    CHECK(std::string(SmmuStepText(EPC_M_BACK)) == "VcmBack" && std::string(SmmuStepText(EPC_M_AFTER)) == "look at the bank afterwards" && std::string(SmmuStepText(99)) == "?");
    const uint8_t bytes[18] = {0, 1, 0xAB, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 0xFF, 0x10};
    CHECK(HexBytes(bytes, 3) == "00 01 AB" && HexBytes(bytes, 18) == "00 01 AB 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F  FF 10" && HexBytes(bytes, 0).empty());
    const std::string places[] = {PlaceText(0), PlaceText(0xFFFF), PlaceText(0x10000), PlaceText(0x1FFFF), PlaceText(0x20000), PlaceText(0x51FFFF), PlaceText(0x520000)};
    CHECK(places[0] == "header page" && places[1] == "header page" && places[2] == "head guard" && places[3] == "head guard" && places[4] == "frame" && places[5] == "frame" && places[6] == "tail guard");
    char rate[80];
    RateText(0x80000001, 0x305, rate);
    CHECK(std::string(rate) == "source 3, divided by 3.0, root OFF, update pending");
    RateText(0, 0x104, rate);
    CHECK(std::string(rate) == "source 1, divided by 2.5, root on");
    RateText(0, 0, rate);
    CHECK(std::string(rate) == "source 0, divided by 1.0, root on");
    CHECK(std::string(PowerText(0x0022F001)) == "OFF" && std::string(PowerText(0x8022F000)) == "on" && std::string(PowerText(0xFFFFFFFF)) == "no answer");
    CHECK(strstr(PowerText(0x8022F001), "somebody else") && strstr(PowerText(0x0022F000), "wanted"));
    r = P({"capture", "front", "a.raw", "--bmp", "a.bmp", "--skip", "10", "--exposure", "0x06EC", "--gain", "960", "--bayer", "gbrg", "--camnoc-qos", "--trace"});
    CHECK(r.What == Verb::Capture && std::string(r.BmpPath) == "a.bmp" && r.Capture.Skip == 10 && r.Capture.Exposure == 0x6EC && r.Capture.Gain == 960 && r.Bayer == 3 && r.Trace);
    CHECK(r.Capture.Flags == (EPC_CAPTURE_EXPOSURE | EPC_CAPTURE_GAIN | EPC_CAPTURE_QOS));
    CHECK(P({"capture", "front", "a.raw", "--exposure", "16"}).Capture.Flags == EPC_CAPTURE_EXPOSURE && P({"capture", "front", "a.raw", "--gain", "0"}).Capture.Flags == EPC_CAPTURE_GAIN);
    CHECK(P({"capture", "front", "a.raw", "--bmp", "b", "--all-bayer"}).AllBayer && P({"capture", "front", "a.raw", "--all-bayer"}).What == Verb::Usage);
    const std::vector<std::vector<const char*>> bad = {{"capture"}, {"capture", "front"}, {"capture", "rear", "a"}, {"capture", "front", "a", "--awb"}, {"capture", "uw", "a", "--gain", "0x1F"}, {"capture", "uw", "a", "--gain", "0x201"}, {"capture", "uw", "a", "--exposure", "0x1031"}, {"capture", "wide", "a", "--exposure", "0x841"}, {"capture", "wide", "a", "--gain", "0x3C1"}, {"dma-dry", "--trace", "uw"}, {"capture", "front", "--bmp", "a"}, {"capture", "front", "a", "--bmp"},
        {"capture", "front", "a", "--skip", "11"}, {"capture", "front", "a", "--exposure", "0"}, {"capture", "front", "a", "--exposure", "0x6ED"}, {"capture", "front", "a", "--gain", "0x3C1"},
        {"capture", "front", "a", "--bayer", "rgbg"}, {"capture", "front", "a", "b"}, {"capture", "front", "a", "--exposure", "0x"}, {"capture", "front", "a", "--exposure", "12z"}, {"capture", "front", ""}};
    for (const auto& b : bad) CHECK(P(b).What == Verb::Usage);
    r = P({"capture", "uw", "a", "--bmp", "b", "--awb", "--exposure", "0x1030", "--gain", "0x200"});
    CHECK(r.What == Verb::Capture && r.Awb && r.Capture.Sensor == 2 && r.Capture.Exposure == 0x1030 && r.Capture.Gain == 0x200 && P({"capture", "uw", "a", "--gain", "0x20"}).Capture.Gain == 0x20);
    r = P({"capture", "wide", "a", "--exposure", "0x840", "--gain", "0x3C0"});
    CHECK(r.Capture.Sensor == 1 && r.Capture.Exposure == 0x840 && r.Capture.Gain == 0x3C0 && !r.Awb && P({"capture", "front", "a"}).Capture.Sensor == 0);
    CHECK(P({"dma-dry", "wide"}).Capture.Sensor == 1 && P({"arm-dry", "uw", "--use-smmu"}).Capture.Sensor == 2 && P({"arm-dry", "--use-smmu"}).Capture.Sensor == 0);
    CHECK((EPC_FLAG_UW_VAF71 & EPC_CAPTURE_FLAGS) == 0);
    CHECK(BayerPath("C:\\x.y\\photo.bmp", "rggb") == "C:\\x.y\\photo_rggb.bmp" && BayerPath("C:\\x.y\\photo", "bggr") == "C:\\x.y\\photo_bggr" && BayerPath("p.bmp", "gbrg") == "p_gbrg.bmp");
    CHECK(std::string(StatusText(EPC_DMA_BLOCKED)) == "DMA_BLOCKED" && std::string(StatusText(EPC_BUFFER_BAD)) == "BUFFER_BAD" && std::string(StatusText(EPC_TBU_OFF)) == "TBU_OFF" && std::string(StatusText(EPC_SENSOR_SETUP)) == "SENSOR_SETUP");
    CHECK(std::string(StepText(EPC_S_STREAM_ON)) == "STREAM ON" && std::string(StepText(EPC_S_ARMED)) == "write master armed, no picture is sent" && std::string(StepText(EPC_S_QOS)) == "CAMNOC QoS" && std::string(StepText(EPC_S_STREAM_OFF)) == "STREAM OFF");
    CHECK(std::string(StatusText(EPC_POWER_PREREQ_FAILED)) == "POWER_PREREQ_FAILED" && std::string(StatusText(EPC_CCI_NACK)) == "CCI_NACK");
    CHECK(std::string(StatusText(EPC_ID_MISMATCH)) == "ID_MISMATCH" && std::string(StatusText(EPC_NOT_RUN)) == "NOT_RUN" && std::string(StatusText(99)) == "?");
    CHECK(std::string(StepText(EPC_S_FAILED)) == "FAILED" && std::string(StepText(EPC_S_TEARDOWN)) == "TEARDOWN" && std::string(StepText(99)) == "?");
    CHECK(std::string(RoleText(EPC_ROLE_SCL)) == "SCL" && std::string(RoleText(EPC_ROLE_VAF)) == "VAF");

    // Modes. Without the option, and with the number of the default, nothing changes.
    const uint32_t path = EPC_RING_PATH;
    CHECK(P({"modes"}).What == Verb::Modes && P({"modes", "x"}).What == Verb::Usage && P({"rx-check", "wide"}).Mode == 0 && P({"rx-check", "wide", "--mode", "3"}).Mode == 0);
    r = P({"rx-check", "uw", "--mode", "0", "--trace"});
    CHECK(r.What == Verb::RxCheck && r.Camera == 2 && r.Mode == 1 && r.Trace && P({"rx-check", "--mode", "2"}).Mode == 3);
    for (const char* n : {"2", "7", "8", "99", "100", "-1", "x", ""}) CHECK(P({"rx-check", "wide", "--mode", n}).What == Verb::Usage);
    CHECK(P({"rx-check", "wide", "--mode"}).What == Verb::Usage && P({"probe", "wide", "--mode", "5"}).What == Verb::Usage && P({"dma-dry", "wide", "--mode", "5"}).What == Verb::Usage);
    r = P({"capture", "wide", "a", "--exposure", "0x187A", "--mode", "0"});
    CHECK(r.What == Verb::Capture && r.Capture.Mode == 1 && r.Capture.Flags == (path | EPC_CAPTURE_EXPOSURE) && P({"capture", "wide", "a", "--exposure", "0x187B", "--mode", "0"}).What == Verb::Usage);
    r = P({"capture", "front", "a", "--mode", "1"});
    CHECK(r.What == Verb::Capture && r.Capture.Mode == 0 && r.Capture.Flags == 0 && P({"capture", "front", "a", "--mode", "3"}).What == Verb::Usage && P({"capture", "front", "a", "--mode"}).What == Verb::Usage);
    r = P({"ring-test", "wide", "--mode", "6", "--frames", "60", "--camnoc-400"});
    CHECK(r.What == Verb::Ring && r.Capture.Mode == 7 && r.Capture.Frames == 60 && r.Capture.Flags == (path | EPC_CAPTURE_RING | EPC_CAPTURE_AXI400));
    CHECK(P({"ring-test", "wide", "--mode", "0"}).What == Verb::Usage && P({"ring-test", "uw", "--mode", "0"}).What == Verb::Usage && P({"ring-test", "front", "--mode", "0"}).What == Verb::Ring);
    CHECK(P({"ring-test", "wide", "--mode", "5", "--camnoc-400"}).What == Verb::Usage && P({"ring-test", "wide", "--camnoc-400"}).What == Verb::Usage && P({"ring-test", "uw", "--mode", "3"}).Capture.Mode == 4);
    CHECK(ModeLine(1).find("wide  3*  2048 x 1152   30.02 fps  C-PHY") == 0 && ModeLine(8).find("120.00 fps") != std::string::npos && ModeLine(13).find("no: too large") != std::string::npos);
    CHECK(std::string(PlaceText(0x3C1FFFF, 9)) == "frame" && std::string(PlaceText(0x3C20000, 9)) == "tail guard");

    char name[48], pin[80], line[96];
    StepLine(EPC_S_RCG, EPC_RCG_COUNT + 1, line);
    CHECK(std::string(line) == "rate: ife_lite_0_clk_src 600 MHz");
    StepLine(EPC_S_RCG, EPC_RCG_COUNT + EPC_FAST_RCG_COUNT, line);
    CHECK(std::string(line) == "rate: ?");
    const struct { uint32_t Address; const char* Name; } names[] = {
        {0x00126004, "gcc_camera_ahb"}, {0x0AD0C194, "titan_top_gdsc"}, {0x0F114000, "GPIO20 CTL (front RESET)"}, {0x0F16C004, "GPIO108 IO (wide VDIG)"},
        {0x0AC40004, "CPAS+0x004"}, {0x0AC4A004, "CCI0 RESET"}, {0x0AC4BC0C, "CCI1 IRQ_STATUS0"}, {0x0AC4B610, "CCI1 master 1 queue 1 LOAD"},
        {0x0AC4A404, "CCI0 master 0 queue 1 COUNT"}, {0x0AC4A118, "CCI0 master 0 FIFO"}, {0x0AC4A100, "CCI0+0x100"}, {0x12345678, "0x12345678"}, {0x0017D02C, "mmu_tcu_clk"}, {0x0017D068, "tcu_gdsc"}, {0x0ACC8208, "CSID+0x0208"}, {0x0ACC6214, "VFE+0x2214"}, {0x0ACE0814, "CSIPHY0+0x0814"}, {0x0ACE4814, "CSIPHY2+0x0814"}, {0x0ACE6144, "CSIPHY3+0x0144"}, {0x0AD0E10C, "csi2phytimer_clk"}, {0x0AD0E138, "csiphy3_clk"}, {0x0AD0C01C, "ife_lite_0_clk"},
    };
    for (const auto& n : names) { AddressName(n.Address, name); CHECK(std::string(name) == n.Name); }
    PinText(0x000002C7, 3, pin);
    CHECK(std::string(pin) == "func 1, pull-up, 8 mA, OE 1, out 1, in 1");
    PinText(0x00000001, 0, pin);
    CHECK(std::string(pin) == "func 0, pull-down, 2 mA, OE 0, out 0, in 0");
    StepLine(EPC_S_FAILED, EPC_CCI_NACK, line);
    CHECK(std::string(line) == "FAILED: CCI_NACK");
    StepLine(EPC_S_RAIL_HELD, 49, line);
    CHECK(std::string(line).find("GPIO49") != std::string::npos);
    StepLine(EPC_S_BRANCH, 99, line);
    StepLine(EPC_S_GDSC_UP, 0x0017D058, line);
    CHECK(std::string(line) == "power switch: tbu_hf1_gdsc");

    static epc_smmu s;
    const struct { uint32_t Verdict; const char* Text; } verdicts[] = {{EPC_DMA_BYPASS, "BYPASS"}, {EPC_DMA_TRANSLATE, "TRANSLATE_CB11 (STAGE1_DISABLED_BYPASS)"}, {EPC_DMA_FAULT, "FAULT"},
        {EPC_DMA_UNMAPPED, "UNMAPPED_DEFAULT_USFCFG=1"}, {EPC_DMA_MIXED, "MIXED"}, {EPC_DMA_UNKNOWN, "UNKNOWN"}};
    s.VerdictBank = 11;
    s.VerdictStage = EPC_STAGE1_ACTIVE;
    s.Verdict = EPC_DMA_TRANSLATE;
    DmaVerdict(s, name);
    CHECK(std::string(name) == "TRANSLATE_CB11 (STAGE1_ACTIVE)" && strstr(DmaMeaning(s), "through the owner") != nullptr);
    s.VerdictBank = 127;                                    // the longest one fits
    s.VerdictStage = EPC_STAGE2_DISABLED_BYPASS;
    DmaVerdict(s, name);
    CHECK(std::string(name) == "TRANSLATE_CB127 (STAGE2_DISABLED_BYPASS)");
    s.VerdictBank = 11;
    s.VerdictStage = EPC_STAGE1_DISABLED_BYPASS;
    CHECK(strstr(DmaMeaning(s), "physical") != nullptr);
    CHECK(std::string(BankTypeText(0x00010000)) == "S1_BYPASS_S2" && std::string(BankTypeText(0x00030000)) == "NESTED" && std::string(BankTypeText(0)) == "S2");
    CHECK(std::string(GateText(0x8000000B)) == "enabled, gated by hardware while idle" && std::string(GateText(0x8000000A)) == "off");
    CHECK(std::string(GateText(0x80000001)) == "enabled but OFF" && std::string(GateText(1)) == "running" && std::string(GateText(0)) == "running, not enabled by software");
    StepLine(EPC_S_HW_GATED, 0x8000000B, line);
    CHECK(std::string(line) == "HW_CTL active, CLK_OFF expected at idle: 0x8000000B");
    StepLine(EPC_S_XO_NOT_SEEN, 0x80000001, line);
    CHECK(std::string(line).find("0x80000001") != std::string::npos);
    s.Usfcfg = 1;
    for (const auto& v : verdicts) { s.Verdict = v.Verdict; DmaVerdict(s, name); CHECK(std::string(name) == v.Text && *DmaMeaning(s) != 0); }
    s.Verdict = EPC_DMA_UNMAPPED;
    CHECK(strstr(DmaMeaning(s), "fault") != nullptr);
    s.Usfcfg = 0;
    DmaVerdict(s, name);
    CHECK(std::string(name) == "UNMAPPED_DEFAULT_USFCFG=0" && strstr(DmaMeaning(s), "untranslated") != nullptr);
    printf("cli_test: %d checks\n", g_checks);
    return 0;
}
