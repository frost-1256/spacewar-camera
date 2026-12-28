// SPDX-License-Identifier: MIT
#include "epicam_core.h"

const struct epc_register epc_gcc_table[EPC_GCC_COUNT] = {
    {EPC_GCC_CAMERA_AHB, "gcc_camera_ahb"},
    {EPC_GCC_CAMERA_HF_AXI, "gcc_camera_hf_axi"},
    {EPC_GCC_CAMERA_SF_AXI, "gcc_camera_sf_axi"},
    {EPC_GCC_CAMERA_XO, "gcc_camera_xo"},
    {EPC_GCC_DISP_AHB, "gcc_disp_ahb"},
    {EPC_GCC_DISP_XO, "gcc_disp_xo"},
};

const struct epc_register epc_vote_table[EPC_VOTE_COUNT] = {
    {EPC_VOTE_HF0, "tbu_hf0_gdsc"},             // streams 0x800..0xBFF
    {EPC_VOTE_HF1, "tbu_hf1_gdsc"},             // streams 0xC00..0xFFF
    {EPC_VOTE_SF0, "tbu_sf0_gdsc"},
    {EPC_VOTE_MDP0, "tbu_mdp0_gdsc"},           // display, to compare with
    {EPC_VOTE_TCU, "tcu_gdsc"},
};

const struct epc_register epc_mmu_clk_table[EPC_MMU_CLK_COUNT] = {
    {EPC_MMU_CLK_HF0, "mmu_tbu_hf0_clk"}, {EPC_MMU_CLK_HF1, "mmu_tbu_hf1_clk"}, {EPC_MMU_CLK_TCU, "mmu_tcu_clk"}, {EPC_MMU_CLK_SF0, "mmu_tbu_sf0_clk"},
    {EPC_MMU_CLK_ALL, "all_smmu_mmu_clk"}, {EPC_GCC_RT_THROTTLE, "titan_rt_throttle"}, {EPC_GCC_QMIP_RT, "qmip_camera_rt_ahb"},
};

const struct epc_register epc_noc_rcg_table[EPC_NOC_RCG_COUNT] = {
    {EPC_NOC_RCG_HF, "mmnoc_hf_qx"},            // the camera
    {EPC_NOC_RCG_HF_MDP, "mmnoc_hf_mdp_qx"},    // display, to compare with
};

const struct epc_register epc_camcc_table[EPC_CAMCC_COUNT] = {
    {EPC_CC_GDSC, "titan_top_gdsc"},
    {EPC_CC_GDSC_CLK, "gdsc_clk"},
    {0xC1A4, "xo_clk_src CMD"},
    {0xC1A8, "xo_clk_src CFG"},
    {EPC_CC_PLL0 + EPC_PLL_MODE, "pll0 MODE"},
    {EPC_CC_PLL0 + EPC_PLL_L, "pll0 L"},
    {EPC_CC_PLL0 + EPC_LUCID_CAL_L, "pll0 CAL_L"},
    {EPC_CC_PLL0 + EPC_PLL_USER, "pll0 USER_CTL"},
    {EPC_CC_PLL0 + EPC_LUCID_USER_U, "pll0 USER_CTL_U"},
    {EPC_CC_PLL0 + EPC_LUCID_CONFIG, "pll0 CONFIG_CTL"},
    {EPC_CC_PLL0 + EPC_LUCID_CONFIG_U, "pll0 CONFIG_CTL_U"},
    {EPC_CC_PLL0 + EPC_LUCID_CONFIG_U1, "pll0 CONFIG_CTL_U1"},
    {EPC_CC_PLL0 + EPC_LUCID_TEST, "pll0 TEST_CTL"},
    {EPC_CC_PLL0 + 0x30, "pll0 STATUS"},
    {EPC_CC_PLL0 + EPC_LUCID_OPMODE, "pll0 OPMODE"},
    {EPC_CC_PLL0 + EPC_LUCID_ALPHA, "pll0 ALPHA"},
    {EPC_CC_PLL2 + EPC_PLL_MODE, "pll2 MODE"},
    {EPC_CC_PLL2 + EPC_PLL_L, "pll2 L"},
    {EPC_CC_PLL2 + EPC_ZONDA_ALPHA, "pll2 ALPHA"},
    {EPC_CC_PLL2 + EPC_PLL_USER, "pll2 USER_CTL"},
    {EPC_CC_PLL2 + EPC_ZONDA_CONFIG, "pll2 CONFIG_CTL"},
    {EPC_CC_PLL2 + EPC_ZONDA_CONFIG_U, "pll2 CONFIG_CTL_U"},
    {EPC_CC_PLL2 + EPC_ZONDA_CONFIG_U1, "pll2 CONFIG_CTL_U1"},
    {EPC_CC_PLL2 + EPC_ZONDA_TEST, "pll2 TEST_CTL"},
    {EPC_CC_PLL2 + EPC_ZONDA_OPMODE, "pll2 OPMODE"},
    {EPC_CC_PLL2 + 0x38, "pll2 STATUS"},
    {0x7058, "slow_ahb_clk_src CMD"},
    {0x705C, "slow_ahb_clk_src CFG"},
    {EPC_CC_CPAS_AHB, "cpas_ahb_clk"},
    {EPC_CC_CORE_AHB, "core_ahb_clk"},
    {0xC0E0, "cci_0_clk_src CMD"},
    {0xC0E4, "cci_0_clk_src CFG"},
    {EPC_CC_CCI0, "cci_0_clk"},
    {0xC0FC, "cci_1_clk_src CMD"},
    {0xC100, "cci_1_clk_src CFG"},
    {EPC_CC_CCI1, "cci_1_clk"},
    {0xE000, "mclk0_clk_src CMD"},
    {0xE004, "mclk0_clk_src CFG"},
    {0xE008, "mclk0_clk_src M"},
    {0xE00C, "mclk0_clk_src N"},
    {0xE010, "mclk0_clk_src D"},
    {EPC_CC_MCLK0, "mclk0_clk"},
    {0xE038, "mclk2_clk_src CMD"},
    {0xE03C, "mclk2_clk_src CFG"},
    {0xE040, "mclk2_clk_src M"},
    {0xE044, "mclk2_clk_src N"},
    {0xE048, "mclk2_clk_src D"},
    {EPC_CC_MCLK2, "mclk2_clk"},
    {0xE054, "mclk3_clk_src CMD"},
    {0xE058, "mclk3_clk_src CFG"},
    {0xE05C, "mclk3_clk_src M"},
    {0xE060, "mclk3_clk_src N"},
    {0xE064, "mclk3_clk_src D"},
    {EPC_CC_MCLK3, "mclk3_clk"},
    {0xC124, "camnoc_axi_clk_src CMD"},
    {0xC128, "camnoc_axi_clk_src CFG"},
    {0xC140, "camnoc_axi_clk"},
    {0xC148, "camnoc_dcd_xo_clk"},
    {0xC0D8, "icp_ahb_clk"},
    {0xC0D0, "icp_clk"},
    {0xE0AC, "csi0phytimer_clk_src CMD"},
    {0xE0B0, "csi0phytimer_clk_src CFG"},
    {0xE0C4, "csi0phytimer_clk"},
    {0xA064, "cphy_rx_clk_src CMD"},
    {0xA068, "cphy_rx_clk_src CFG"},
    {0xE0C8, "csiphy0_clk"},
    {0xC040, "ife_lite_0_cphy_rx_clk"},
    {0xC004, "ife_lite_0_clk_src CMD"},
    {0xC008, "ife_lite_0_clk_src CFG"},
    {0xC01C, "ife_lite_0_clk"},
    {0xC020, "ife_lite_0_csid_clk_src CMD"},
    {0xC024, "ife_lite_0_csid_clk_src CFG"},
    {0xC038, "ife_lite_0_csid_clk"},
    {0xE0F4, "csi2phytimer_clk_src CMD"},
    {0xE0F8, "csi2phytimer_clk_src CFG"},
    {0xE10C, "csi2phytimer_clk"},
    {0xE110, "csiphy2_clk"},
    {0xE11C, "csi3phytimer_clk_src CMD"},
    {0xE120, "csi3phytimer_clk_src CFG"},
    {0xE134, "csi3phytimer_clk"},
    {0xE138, "csiphy3_clk"},
    {EPC_CC_IFE0_GDSC, "ife_0_gdsc"},
};

const struct epc_gpio epc_tlmm_table[EPC_TLMM_COUNT] = {
    {20, "front RESET"},
    {35, "front VDIG"},
    {43, "front CUSTOM2"},
    {49, "shared VIO"},
    {50, "uw VDIG"},
    {64, "MCLK0 front"},
    {66, "MCLK2 uw"},
    {67, "MCLK3 wide"},
    {68, "uw VANA"},
    {69, "CCI0.0 SDA front"},
    {70, "CCI0.0 SCL front"},
    {71, "uw actuator VAF"},
    {72, "wide CUSTOM1"},
    {73, "CCI1.0 SDA uw"},
    {74, "CCI1.0 SCL uw"},
    {75, "CCI1.1 SDA wide"},
    {76, "CCI1.1 SCL wide"},
    {77, "uw RESET"},
    {78, "wide RESET"},
    {79, "wide VANA"},
    {96, "wide actuator VAF"},
    {108, "wide VDIG"},
};

// Stream IDs of the IORT (specification, section 6): both IFE blocks, AVS0, JPGE.
const uint32_t epc_stream_table[EPC_STREAM_COUNT] = {
    0x800, 0x820, 0x840, 0x860, 0x880, 0x8A0, 0x8C0, 0x8E0, 0xC00, 0xC20, 0xC40, 0xC60, 0xC80, 0xCA0, 0xCC0, 0xCE0,
    0x2000, 0x2020, 0x2040, 0x2062, 0x2080, 0x20A0, 0x20C0, 0x20E0, 0x2100, 0x2120, 0x2140,
};

// Source: 2 is PLL0_OUT_EVEN (600 MHz), 3 is PLL0_OUT_ODD (400 MHz), 5 is PLL2_OUT_EARLY (1440 MHz).
const struct epc_rcg epc_rcg_table[EPC_RCG_COUNT] = {
    {0x7058, 2, 14, 0, 0, "slow_ahb_clk_src 80 MHz"},           // / 7.5
    {0xC0E0, 2, 31, 0, 0, "cci_0_clk_src 37.5 MHz"},            // / 16
    {0xC0FC, 2, 31, 0, 0, "cci_1_clk_src 37.5 MHz"},
    {0xE000, 5, 1, 1, 75, "mclk0_clk_src 19.2 MHz"},            // / 1 * 1 / 75
    {0xE038, 5, 1, 1, 75, "mclk2_clk_src 19.2 MHz"},
    {0xE054, 5, 1, 1, 75, "mclk3_clk_src 19.2 MHz"},
    {0xC124, 2, 7, 0, 0, "camnoc_axi_clk_src 150 MHz"},         // / 4
    {0xA064, 2, 3, 0, 0, "cphy_rx_clk_src 300 MHz"},            // / 2
    {0xE0AC, 2, 3, 0, 0, "csi0phytimer_clk_src 300 MHz"},
    {0xC004, 3, 1, 0, 0, "ife_lite_0_clk_src 400 MHz"},         // / 1
    {0xC020, 2, 3, 0, 0, "ife_lite_0_csid_clk_src 300 MHz"},
    {0xE0F4, 2, 3, 0, 0, "csi2phytimer_clk_src 300 MHz"},
    {0xE11C, 2, 3, 0, 0, "csi3phytimer_clk_src 300 MHz"},
};

// Source 1 is PLL0_OUT_MAIN (1200 MHz). camcc-yupik.c allows the 400 MHz of CPHY_RX and CSID from VDD_LOW on, like the 400 MHz of
// the IFE above, but 600 MHz of the IFE and 400 MHz of CAMNOC only at VDD_NOMINAL. EpiCam cannot vote for that voltage.
const struct epc_fast_rcg epc_fast_rcg_table[EPC_FAST_RCG_COUNT] = {
    {EPC_RCG_CPHY_RX, {0xA064, 2, 2, 0, 0, "cphy_rx_clk_src 400 MHz"}},             // / 1.5
    {EPC_RCG_LITE0, {0xC004, 1, 3, 0, 0, "ife_lite_0_clk_src 600 MHz"}},            // / 2
    {EPC_RCG_LITE0_CSID, {0xC020, 2, 2, 0, 0, "ife_lite_0_csid_clk_src 400 MHz"}},
    {EPC_RCG_CAMNOC, {0xC124, 1, 5, 0, 0, "camnoc_axi_clk_src 400 MHz"}},           // / 3, only with EPC_CAPTURE_AXI400
};

// core_ahb_clk is BRANCH_HALT_DELAY in camcc-yupik.c: its CLK_OFF bit is no criterion.
const struct epc_branch epc_branch_table[EPC_BR_COUNT] = {
    {EPC_CC_CPAS_AHB, EPC_RCG_SLOW_AHB, 0, "cpas_ahb_clk"},
    {EPC_CC_CORE_AHB, EPC_RCG_SLOW_AHB, 1, "core_ahb_clk"},
    {EPC_CC_CCI0, EPC_RCG_CCI0, 0, "cci_0_clk"},
    {EPC_CC_CCI1, EPC_RCG_CCI1, 0, "cci_1_clk"},
    {EPC_CC_MCLK0, EPC_RCG_MCLK0, 0, "mclk0_clk"},
    {EPC_CC_MCLK2, EPC_RCG_MCLK2, 0, "mclk2_clk"},
    {EPC_CC_MCLK3, EPC_RCG_MCLK3, 0, "mclk3_clk"},
    {0xC140, EPC_RCG_CAMNOC, 0, "camnoc_axi_clk"},
    {0xC148, EPC_NO_RCG, 0, "camnoc_dcd_xo_clk"},               // crystal
    {0xC0D8, EPC_RCG_SLOW_AHB, 0, "icp_ahb_clk"},               // the CPAS node of the device tree wants both ICP clocks
    {0xC0D0, EPC_NO_RCG, 1, "icp_clk"},                         // at whatever rate it has, so only shown
    {0xE0C4, EPC_RCG_PHYTIMER, 0, "csi0phytimer_clk"},
    {0xE0C8, EPC_RCG_CPHY_RX, 0, "csiphy0_clk"},
    {0xC040, EPC_RCG_CPHY_RX, 0, "ife_lite_0_cphy_rx_clk"},
    {0xC01C, EPC_RCG_LITE0, 0, "ife_lite_0_clk"},
    {0xC038, EPC_RCG_LITE0_CSID, 0, "ife_lite_0_csid_clk"},
    {0xE10C, EPC_RCG_PHYTIMER2, 0, "csi2phytimer_clk"},
    {0xE110, EPC_RCG_CPHY_RX, 0, "csiphy2_clk"},
    {0xE134, EPC_RCG_PHYTIMER3, 0, "csi3phytimer_clk"},
    {0xE138, EPC_RCG_CPHY_RX, 0, "csiphy3_clk"},
};

#define M EPC_ROLE_MCLK
#define R EPC_ROLE_RESET
#define A EPC_ROLE_VANA
#define D EPC_ROLE_VDIG
#define I EPC_ROLE_VIO
#define X EPC_ROLE_CUSTOM
#define F EPC_ROLE_VAF
const struct epc_sensor_info epc_sensor_table[EPC_SENSOR_COUNT] = {
    {
        "front IMX471", 1, 0, 0, 0x1A, 0x0016, 0x0471, EPC_RCG_MCLK0, EPC_BR_MCLK0,
        // MCLK RESET VANA VDIG VIO CUSTOM VAF SDA SCL
        {64, 20, EPC_NO_GPIO, 35, 49, 43, EPC_NO_GPIO, 69, 70},
        5, 5,
        {{X, 1, 0}, {D, 1, 0}, {I, 1, 1}, {M, 1, 0}, {R, 1, 1}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}},
        {{M, 0, 0}, {R, 0, 1}, {I, 0, 0}, {D, 0, 0}, {X, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}},
    },
    {
        "rear wide IMX766", 0, 1, 1, 0x10, 0x0016, 0x0766, EPC_RCG_MCLK3, EPC_BR_MCLK3,
        {67, 78, 79, 108, 49, 72, EPC_NO_GPIO, 75, 76},
        6, 6,
        {{X, 1, 0}, {A, 1, 0}, {D, 1, 0}, {I, 1, 1}, {R, 1, 0}, {M, 1, 2}, {0, 0, 0}, {0, 0, 0}},
        {{R, 0, 0}, {M, 0, 0}, {I, 0, 0}, {D, 0, 0}, {A, 0, 0}, {X, 0, 0}, {0, 0, 0}, {0, 0, 0}},
    },
    {
        "rear ultrawide S5KJN1", 2, 1, 0, 0x2D, 0x0000, 0x38E1, EPC_RCG_MCLK2, EPC_BR_MCLK2,
        {66, 77, 68, 50, 49, EPC_NO_GPIO, 71, 73, 74},
        7, 6,
        {{R, 0, 1}, {I, 1, 0}, {F, 1, 0}, {D, 1, 1}, {A, 1, 1}, {R, 1, 1}, {M, 1, 10}, {0, 0, 0}},
        {{M, 0, 1}, {R, 0, 1}, {A, 0, 1}, {D, 0, 1}, {F, 0, 0}, {I, 0, 0}, {0, 0, 0}, {0, 0, 0}},
    },
};
#undef M
#undef R
#undef A
#undef D
#undef I
#undef X
#undef F

#include "epicam_modes.c"

// ---------------------------------------------------------------------------------------
// What follows from a mode
// ---------------------------------------------------------------------------------------
uint32_t epc_profile_of(uint32_t sensor, uint32_t mode)
{
    uint32_t i;
    if (sensor >= EPC_SENSOR_COUNT) return EPC_PROFILE_COUNT;
    if (mode == 0) return sensor;
    for (i = 0; i < EPC_PROFILE_COUNT; ++i)
        if (epc_mode_table[i].Sensor == sensor && epc_mode_table[i].Stock == mode - 1) return i;
    return EPC_PROFILE_COUNT;
}

int epc_profile_fast(uint32_t profile) { return epc_mode_table[profile].PixelClock > EPC_SLOW_PIXELS; }

// The write master fills every line up to 16 bytes.
uint32_t epc_raw_pitch(uint32_t profile) { return (epc_format_table[profile].LineBytes + 15u) & ~15u; }

void epc_layout_of(uint32_t profile, int ring, struct epc_layout* out)
{
    const int other = profile >= EPC_SENSOR_COUNT;
    out->Room = other ? (epc_raw_pitch(profile) * epc_format_table[profile].Height + 0xFFFFu) & ~0xFFFFu : EPC_ROOM_SIZE;
    out->Stride = out->Room + 2u * EPC_GUARD_SIZE;
    out->Tail = other ? EPC_GUARD_SIZE + EPC_RUNWAY_SIZE : EPC_TAIL_SIZE;
    out->Slots = ring ? EPC_SLOT_COUNT : 1u;
    out->Size = EPC_FRAME_OFFSET + out->Room + out->Tail + (out->Slots - 1u) * out->Stride;
}

int epc_capture_request_fits(const struct epc_capture_request* q)
{
    const uint32_t profile = epc_profile_of(q->Sensor, q->Mode);
    struct epc_layout layout;
    if (profile == EPC_PROFILE_COUNT) return 0;
    if ((q->Flags & EPC_CAPTURE_AXI400) && !epc_profile_fast(profile)) return 0;
    if (profile < EPC_SENSOR_COUNT) return 1;
    epc_layout_of(profile, (q->Flags & EPC_CAPTURE_RING) != 0, &layout);
    return (q->Flags & EPC_RING_PATH) == EPC_RING_PATH && !(q->Flags & (EPC_CAPTURE_DRY | EPC_CAPTURE_ARM)) && layout.Size <= EPC_POOL_LIMIT;
}

uint32_t epc_output_frame(uint32_t profile)
{
    struct epc_layout layout;
    if (profile < EPC_SENSOR_COUNT) return EPC_FRAME_MAX;
    epc_layout_of(profile, 0, &layout);
    return layout.Room;
}
