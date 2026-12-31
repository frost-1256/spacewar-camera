// SPDX-License-Identifier: MIT
//
// Addresses and bits of the SM7325 blocks that EpiCam touches. Sources: src/CAMERA_STAGE2_SPEC.md and the
// Linux files that are named there (gcc-yupik.c, camcc-yupik.c, clk-alpha-pll.c, clk-rcg2.c, clk-branch.c,
// gdsc-regulator.c, pinctrl-yupik.c, cam_cci_*.c, arm-smmu.h).
#pragma once
#include <stdint.h>
#include "../../../src/core/cam_soc_profile.hxx"

#define EPC_BIT(n) (1u << (n))

// Physical windows (sourced from cam_soc_profile.hxx)
#define EPC_GCC_PHYS            CAM_SOC_SM7325_GCC_BASE         // GCC 0x00100000 + 0x26000
#define EPC_GCC_SIZE            CAM_SOC_SM7325_GCC_SIZE         // camera
#define EPC_GCC_DIAG_SIZE       CAM_SOC_SM7325_GCC_DIAG_SIZE    // camera and display, read-only
#define EPC_VOTE_PHYS           CAM_SOC_SM7325_VOTE_BASE        // GCC page with the votes for the translation units
#define EPC_NOC_RCG_PHYS        CAM_SOC_SM7325_NOC_RCG_BASE     // GCC page with the clock sources of the multimedia fabric, read-only
#define EPC_CAMCC_PHYS          CAM_SOC_SM7325_CAMCC_BASE
#define EPC_CAMCC_SIZE          CAM_SOC_SM7325_CAMCC_SIZE
#define EPC_TLMM_PHYS           CAM_SOC_SM7325_TLMM_BASE
#define EPC_TLMM_SIZE           CAM_SOC_SM7325_TLMM_SIZE        // GPIO 0..108
#define EPC_CPAS_PHYS           CAM_SOC_SM7325_CPAS_BASE
#define EPC_CCI_PHYS(n)         (CAM_SOC_SM7325_CCI_BASE + CAM_SOC_SM7325_CCI_STRIDE * (n))
#define EPC_PHY_PHYS(n)         (CAM_SOC_SM7325_CSIPHY_BASE + CAM_SOC_SM7325_CSIPHY_STRIDE * (n))   // CSIPHY
#define EPC_PHY_SIZE            CAM_SOC_SM7325_CSIPHY_SIZE
#define EPC_VFE_PHYS            CAM_SOC_SM7325_VFE_LITE0_BASE   // IFE Lite 0, with its CSID at +0x4000
#define EPC_VFE_SIZE            CAM_SOC_SM7325_VFE_LITE0_SIZE
#define EPC_CSID_PHYS           (EPC_VFE_PHYS + CAM_SOC_SM7325_CSID_LITE0_OFF)
#define EPC_CAMNOC_PHYS         CAM_SOC_SM7325_CAMNOC_BASE
#define EPC_CAMNOC_SIZE         CAM_SOC_SM7325_CAMNOC_SIZE      // as far as the ACPI tables claim it
#define EPC_REFGEN_PHYS         CAM_SOC_SM7325_REFGEN_BASE
#define EPC_TCU_PHYS            CAM_SOC_SM7325_TCU_BASE         // status of the translation units, only on request
#define EPC_SMMU_PHYS           CAM_SOC_SM7325_SMMU_BASE
#define EPC_SMMU_SIZE           CAM_SOC_SM7325_SMMU_SIZE
#define EPC_PAGE                0x1000u

// GCC
#define EPC_GCC_CAMERA_AHB      (EPC_GCC_PHYS + 0x04)
#define EPC_GCC_CAMERA_HF_AXI   (EPC_GCC_PHYS + 0x10)
#define EPC_GCC_CAMERA_SF_AXI   (EPC_GCC_PHYS + 0x1C)
#define EPC_GCC_CAMERA_XO       (EPC_GCC_PHYS + 0x28)
#define EPC_GCC_DISP_AHB        (EPC_GCC_PHYS + 0x1004)
#define EPC_GCC_DISP_XO         (EPC_GCC_PHYS + 0x101C)

// Votes (GDSC layout), and the status registers that belong to them
#define EPC_VOTE_HF0            (EPC_VOTE_PHYS + 0x50)
#define EPC_VOTE_SF0            (EPC_VOTE_PHYS + 0x54)
#define EPC_VOTE_HF1            (EPC_VOTE_PHYS + 0x58)
#define EPC_VOTE_MDP0           (EPC_VOTE_PHYS + 0x78)
#define EPC_VOTE_TCU            (EPC_VOTE_PHYS + 0x68)

// Clocks of the same units (CBCR). Everybody on this processor votes with the same bit 0.
#define EPC_MMU_CLK_SF0         (EPC_VOTE_PHYS + 0x14)
#define EPC_MMU_CLK_HF0         (EPC_VOTE_PHYS + 0x18)
#define EPC_MMU_CLK_HF1         (EPC_VOTE_PHYS + 0x1C)
#define EPC_MMU_CLK_ALL         (EPC_VOTE_PHYS + 0x28)
#define EPC_MMU_CLK_TCU         (EPC_VOTE_PHYS + 0x2C)
#define EPC_GCC_RT_THROTTLE     (EPC_GCC_PHYS + 0x18)
#define EPC_GCC_QMIP_RT         (EPC_GCC_PHYS + 0x0C)
#define EPC_MMU_CLK_NOT_ON      0xD0000000u     // none of these bits: it runs
#define EPC_NOC_RCG_HF          (EPC_NOC_RCG_PHYS + 0x3C)
#define EPC_NOC_RCG_HF_MDP      (EPC_NOC_RCG_PHYS + 0x16C)
#define EPC_TBU_STATUS(n)       (EPC_TCU_PHYS + 0x210u + 8u * (n))

// Branch clocks (CBCR)
#define EPC_CLK_ENABLE          EPC_BIT(0)
#define EPC_CLK_HW_CTL          EPC_BIT(1)      // hardware stops the clock between accesses: CLK_OFF says nothing
#define EPC_CLK_OFF             EPC_BIT(31)

// CAMCC, offsets
#define EPC_CC(offset)          (EPC_CAMCC_PHYS + (offset))
#define EPC_CC_PLL0             0x0000u
#define EPC_CC_PLL2             0x2000u
#define EPC_CC_GDSC             0xC194u         // cam_cc_titan_top_gdsc
#define EPC_CC_IFE0_GDSC        0xA004u         // cam_cc_ife_0_gdsc
#define EPC_CC_GDSC_CLK         0xC1BCu         // cam_cc_gdsc_clk, CLK_IS_CRITICAL in camcc-yupik.c
#define EPC_CC_CPAS_AHB         0xC11Cu
#define EPC_CC_CORE_AHB         0xC1A0u
#define EPC_CC_CCI0             0xC0F8u
#define EPC_CC_CCI1             0xC114u
#define EPC_CC_MCLK0            0xE018u
#define EPC_CC_MCLK2            0xE050u
#define EPC_CC_MCLK3            0xE06Cu

// GDSC
#define EPC_GDSC_SW_COLLAPSE    EPC_BIT(0)
#define EPC_GDSC_HW_CONTROL     EPC_BIT(1)
#define EPC_GDSC_PWR_ON         EPC_BIT(31)

// PLL, bits of MODE
#define EPC_PLL_OUTCTRL         EPC_BIT(0)
#define EPC_PLL_BYPASSNL        EPC_BIT(1)
#define EPC_PLL_RESET_N         EPC_BIT(2)
#define EPC_PLL_VOTE_FSM        EPC_BIT(20)
#define EPC_PLL_UPDATE_BYPASS   EPC_BIT(23)
#define EPC_PLL_PCAL_DONE       EPC_BIT(27)     // Lucid
#define EPC_PLL_FREQ_LOCK       EPC_BIT(29)     // Zonda in CFA mode
#define EPC_PLL_ACTIVE          EPC_BIT(30)     // FSM mode
#define EPC_PLL_LOCK_DET        EPC_BIT(31)
#define EPC_PLL_STAY_IN_CFA     EPC_BIT(16)     // Zonda TEST_CTL

// PLL, offsets: common, Lucid, Zonda
#define EPC_PLL_MODE            0x00u
#define EPC_PLL_L               0x04u
#define EPC_PLL_USER            0x0Cu
#define EPC_LUCID_CAL_L         0x08u
#define EPC_LUCID_USER_U        0x10u
#define EPC_LUCID_CONFIG        0x18u
#define EPC_LUCID_CONFIG_U      0x1Cu
#define EPC_LUCID_CONFIG_U1     0x20u
#define EPC_LUCID_TEST          0x24u
#define EPC_LUCID_OPMODE        0x38u
#define EPC_LUCID_ALPHA         0x40u
#define EPC_ZONDA_ALPHA         0x08u
#define EPC_ZONDA_CONFIG        0x10u
#define EPC_ZONDA_CONFIG_U      0x14u
#define EPC_ZONDA_CONFIG_U1     0x18u
#define EPC_ZONDA_TEST          0x1Cu
#define EPC_ZONDA_OPMODE        0x28u

// RCG, offsets from CMD
#define EPC_RCG_CFG             0x04u
#define EPC_RCG_M               0x08u
#define EPC_RCG_N               0x0Cu
#define EPC_RCG_D               0x10u
#define EPC_RCG_UPDATE          EPC_BIT(0)
#define EPC_RCG_ROOT_EN         EPC_BIT(1)
#define EPC_RCG_DIRTY           0xF0u
#define EPC_RCG_ROOT_OFF        EPC_BIT(31)
#define EPC_RCG_SRC_MASK        0x700u
#define EPC_RCG_DUAL_EDGE       0x2000u
#define EPC_RCG_CFG_MASK        0x10371Fu       // HID, source, mode, hardware control
#define EPC_RCG_CFG_XO          0x0001u         // bi_tcxo / 1

// TLMM
#define EPC_TLMM_CTL(gpio)      (EPC_TLMM_PHYS + 0x1000u * (gpio))
#define EPC_TLMM_IO(gpio)       (EPC_TLMM_CTL(gpio) + 4u)
#define EPC_CTL_PULL            0x003u          // 0 none, 1 down, 2 keeper, 3 up
#define EPC_CTL_FUNC            0x03Cu
#define EPC_CTL_DRIVE           0x1C0u          // 0 is 2 mA
#define EPC_CTL_OE              0x200u
#define EPC_IO_IN               0x1u
#define EPC_IO_OUT              0x2u
#define EPC_PULL_NONE           0u
#define EPC_PULL_UP             3u

// CCI
#define EPC_CCI_RESET           0x004u
#define EPC_CCI_START           0x008u
#define EPC_CCI_HALT            0x034u
#define EPC_CCI_MASTER(m)       (0x100u + 0x100u * (m))
#define EPC_CCI_M_SCL           0x00u
#define EPC_CCI_M_SDA0          0x04u
#define EPC_CCI_M_SDA1          0x08u
#define EPC_CCI_M_SDA2          0x0Cu
#define EPC_CCI_M_MISC          0x10u
#define EPC_CCI_M_FIFO          0x18u
#define EPC_CCI_M_LEVEL         0x1Cu
#define EPC_CCI_M_THRESHOLD     0x20u
#define EPC_CCI_QUEUE(m, q)     (0x300u + 0x200u * (m) + 0x100u * (q))
#define EPC_CCI_Q_EXEC          0x00u
#define EPC_CCI_Q_COUNT         0x04u
#define EPC_CCI_Q_COMMAND       0x08u
#define EPC_CCI_Q_REPORT        0x0Cu
#define EPC_CCI_Q_LOAD          0x10u
#define EPC_CCI_IRQ_APPLY       0xC00u
#define EPC_CCI_IRQ_MASK0       0xC04u
#define EPC_CCI_IRQ_CLEAR0      0xC08u
#define EPC_CCI_IRQ_STATUS0     0xC0Cu
#define EPC_CCI_IRQ_MASK1       0xC10u
#define EPC_CCI_IRQ_CLEAR1      0xC14u
#define EPC_CCI_IRQ_STATUS1     0xC18u
#define EPC_CCI_RESET_ALL       0x0F73F3F7u
#define EPC_CCI_IRQ_ALL0        0x7FFF7FF7u
#define EPC_CCI_IRQ_ALL1        0x00110000u
#define EPC_CCI_RESET_DONE      EPC_BIT(24)
#define EPC_CCI_FIFO_THRESHOLD  0x30u
#define EPC_CCI_VERSION_1_2_9   0x10020009u     // has no threshold registers

// SMMU-500
#define EPC_SMMU_CR0            0x00u
#define EPC_SMMU_IDR(n)         (0x20u + 4u * (n))
#define EPC_SMMU_GFSR           0x48u
#define EPC_SMMU_GFSYNR(n)      (0x50u + 4u * (n))
#define EPC_SMMU_SMR(n)         (0x800u + 4u * (n))
#define EPC_SMMU_S2CR(n)        (0xC00u + 4u * (n))
#define EPC_CR0_CLIENTPD        EPC_BIT(0)
#define EPC_CR0_EXIDENABLE      EPC_BIT(3)
#define EPC_CR0_USFCFG          EPC_BIT(10)
#define EPC_IDR0_SMS            EPC_BIT(27)
#define EPC_SMR_VALID           EPC_BIT(31)
#define EPC_S2CR_EXIDVALID      EPC_BIT(10)
#define EPC_GR1_CBAR(n)         (4u * (n))      // in the second page
#define EPC_GR1_CBA2R(n)        (0x800u + 4u * (n))
#define EPC_GR1_CBFRSYNRA(n)    (0x400u + 4u * (n))
#define EPC_SCTLR_M             EPC_BIT(0)
#define EPC_SCTLR_CFCFG         EPC_BIT(7)      // a fault stalls the access instead of ending it
#define EPC_CB_SCTLR            0x00u
#define EPC_CB_TTBR0            0x20u
#define EPC_CB_TCR              0x30u
#define EPC_CB_FSR              0x58u
#define EPC_CB_FAR              0x60u
#define EPC_CB_FSYNR0           0x68u

// CSIPHY 1.2.1
#define EPC_PHY_IRQ_COMMAND     0x828u
#define EPC_PHY_IRQ_CLEAR(n)    (0x858u + 4u * (n))
#define EPC_PHY_IRQ_STATUS(n)   (0x8B0u + 4u * (n))
#define EPC_PHY_IRQS            11u

// CSID of IFE Lite 0 (cam_ife_csid_lite17x.h)
#define EPC_CSID_STROBE         0x010u
#define EPC_CSID_RX_STATUS      0x020u          // group: status, mask, clear, set
#define EPC_CSID_RX_MASK        0x024u
#define EPC_CSID_RX_CLEAR       0x028u
#define EPC_CSID_RDI_STATUS(n)  (0x030u + 0x10u * (n))
#define EPC_CSID_RDI_MASK(n)    (0x034u + 0x10u * (n))
#define EPC_CSID_RDI_CLEAR(n)   (0x038u + 0x10u * (n))
#define EPC_CSID_TOP_STATUS     0x070u
#define EPC_CSID_TOP_MASK       0x074u
#define EPC_CSID_TOP_CLEAR      0x078u
#define EPC_CSID_IRQ_COMMAND    0x080u
#define EPC_CSID_RX_CFG0        0x100u
#define EPC_CSID_RX_CFG1        0x104u
#define EPC_CSID_LANE_MISR(n)   (0x150u + 4u * (n))
#define EPC_CSID_RX_PACKETS     0x160u
#define EPC_CSID_RX_ECC         0x164u
#define EPC_CSID_RX_CRC         0x168u
#define EPC_CSID_RDI(n)         (0x200u + 0x100u * (n))
#define EPC_RDI_CFG0            0x00u
#define EPC_RDI_CFG1            0x04u
#define EPC_RDI_CTRL            0x08u
#define EPC_RDI_DROP_PATTERN    0x0Cu
#define EPC_RDI_DROP_PERIOD     0x10u
#define EPC_RDI_IRQ_PATTERN     0x14u
#define EPC_RDI_IRQ_PERIOD      0x18u
#define EPC_RDI_PIX_PATTERN     0x24u
#define EPC_RDI_PIX_PERIOD      0x28u
#define EPC_RDI_LINE_PATTERN    0x2Cu
#define EPC_RDI_LINE_PERIOD     0x30u
#define EPC_RDI_STATUS          0x50u
#define EPC_RDI_MISR(n)         (0x54u + 4u * (n))
#define EPC_RDI_MEASURE(n)      (0x78u + 4u * (n))
#define EPC_RDI_HALT_FRAME      0u
#define EPC_RDI_RESUME          1u
#define EPC_RDI_HALT_NOW        2u
#define EPC_RDI_HALTED          1u              // in STATUS
#define EPC_RDI_IRQ_OVERFLOW    EPC_BIT(2)
#define EPC_RDI_IRQ_EOF         EPC_BIT(9)
#define EPC_RDI_IRQ_SOF         EPC_BIT(12)
#define EPC_CSID_RX_ERRORS      0x05BFB800u     // cam_ife_csid_csi2_irq_ctrl without the reset bit
#define EPC_CSID_RX_ALL         0x0FFFFFFFu
#define EPC_CSID_RDI_ALL        0x7FFFu

// VFE of IFE Lite 0 (cam_vfe_lite16x.h)
#define EPC_VFE_RESET           0x0018u
#define EPC_VFE_CGC             0x003Cu         // bus_cgc_ovd
#define EPC_VFE_IRQ_COMMAND     0x0058u
#define EPC_VFE_IRQ_MASK0       0x005Cu
#define EPC_VFE_IRQ_MASK1       0x0060u
#define EPC_VFE_IRQ_CLEAR0      0x0064u
#define EPC_VFE_IRQ_CLEAR1      0x0068u
#define EPC_VFE_IRQ_STATUS0     0x006Cu
#define EPC_VFE_IRQ_STATUS1     0x0070u
#define EPC_VFE_VIOLATION       0x007Cu
#define EPC_VFE_UPDATE          0x04ACu
#define EPC_VFE_RESET_ALL       0x3F9Fu
#define EPC_VFE_RESET_DONE      EPC_BIT(31)
#define EPC_VFE_RDI0_SOF        0x08000000u
#define EPC_VFE_RDI0_UPDATE     0x20u
#define EPC_VFE_BUS_WRITE       0x200u
#define EPC_VFE_ERRORS1         0x3Cu
#define EPC_VFE_UPDATE_RDI0     2u

// Its bus with write master 0
#define EPC_BUS_VERSION         0x2000u
#define EPC_BUS_CGC             0x200Cu
#define EPC_BUS_IRQ_MASK(n)     (0x2044u + 4u * (n))
#define EPC_BUS_IRQ_CLEAR(n)    (0x2050u + 4u * (n))
#define EPC_BUS_IRQ_STATUS(n)   (0x205Cu + 4u * (n))
#define EPC_BUS_IRQ_COMMAND     0x2068u
#define EPC_BUS_COMP_ERROR      0x206Cu
#define EPC_BUS_COMP_OVERWRITE  0x2070u
#define EPC_BUS_FRAME_HEADER    0x2080u
#define EPC_BUS_NO_SYNC         0x2084u
#define EPC_BUS_TEST            0x211Cu
#define EPC_BUS_ERRORS0         0x7800u
#define EPC_BUS_ERRORS2         0x40u
#define EPC_BUS_WM0_DONE        1u              // in bank 1
#define EPC_WM_STATUS(n)        (0x2200u + 4u * (n))
#define EPC_WM_CFG              0x2208u
#define EPC_WM_HEADER_ADDRESS   0x220Cu
#define EPC_WM_HEADER_CFG       0x2210u
#define EPC_WM_ADDRESS          0x2214u
#define EPC_WM_OFFSET           0x2218u
#define EPC_WM_WIDTH            0x221Cu
#define EPC_WM_HEIGHT           0x2220u
#define EPC_WM_PACKER           0x2224u
#define EPC_WM_STRIDE           0x2228u
#define EPC_WM_IRQ_PERIOD       0x2248u
#define EPC_WM_IRQ_PATTERN      0x224Cu
#define EPC_WM_DROP_PERIOD      0x2250u
#define EPC_WM_DROP_PATTERN     0x2254u
#define EPC_WM_FRAME_INC        0x2258u
#define EPC_WM_BURST            0x225Cu
#define EPC_WM_FRAME_BASED      3u

#define EPC_REFGEN_CTRL5        (EPC_REFGEN_PHYS + 0x80u)
#define EPC_CB_FAULTS           0xC00001FEu     // FSR_FAULT of arm-smmu.h
