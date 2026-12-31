// SPDX-License-Identifier: MIT
// Epinephrine Camera (Akatsuki Project) - Declarative SoC / board hardware profile table.
// Shared across EpiCam (C11 core + C++17 driver), EpiCamAvs (C++17 AVStream), and EpiFlash (C++17).
// Zero WDK headers, zero floating-point, host-test-safe.
// Matches the declarative SocProfile pattern of epi_soc_profile.hxx and spacewar-venus venus_regs.hxx.
#pragma once

#include <stdint.h>

// Single-source SM7325 (Kodiak / Nothing Phone (1) "spacewar") hardware constants [LIVE-VERIFIED].
// Used by both the C++17 constexpr CamSocProfile table and the C11 epicam core compile-time initializers.
#define CAM_SOC_SM7325_ID                   1u
#define CAM_SOC_SM7325_NAME                 "SM7325"

// Titan / GCC / TLMM / SMMU MMIO bases and sizes
#define CAM_SOC_SM7325_GCC_BASE             0x00126000u
#define CAM_SOC_SM7325_GCC_SIZE             0x1000u
#define CAM_SOC_SM7325_GCC_DIAG_SIZE        0x2000u
#define CAM_SOC_SM7325_VOTE_BASE            0x0017D000u
#define CAM_SOC_SM7325_NOC_RCG_BASE         0x00109000u
#define CAM_SOC_SM7325_CAMCC_BASE           0x0AD00000u
#define CAM_SOC_SM7325_CAMCC_SIZE           0x10000u
#define CAM_SOC_SM7325_TLMM_BASE            0x0F100000u
#define CAM_SOC_SM7325_TLMM_SIZE            0x6D000u
#define CAM_SOC_SM7325_CPAS_BASE            0x0AC40000u
#define CAM_SOC_SM7325_CCI_BASE             0x0AC4A000u
#define CAM_SOC_SM7325_CCI_STRIDE           0x1000u
#define CAM_SOC_SM7325_CCI0_BASE            0x0AC4A000u
#define CAM_SOC_SM7325_CCI1_BASE            0x0AC4B000u
#define CAM_SOC_SM7325_CSIPHY_BASE          0x0ACE0000u
#define CAM_SOC_SM7325_CSIPHY_STRIDE        0x2000u
#define CAM_SOC_SM7325_CSIPHY_SIZE          0x2000u
#define CAM_SOC_SM7325_CSIPHY0_BASE         0x0ACE0000u
#define CAM_SOC_SM7325_CSIPHY2_BASE         0x0ACE4000u
#define CAM_SOC_SM7325_CSIPHY3_BASE         0x0ACE6000u
#define CAM_SOC_SM7325_VFE_LITE0_BASE       0x0ACC4000u
#define CAM_SOC_SM7325_VFE_LITE0_SIZE       0x5000u
#define CAM_SOC_SM7325_CSID_LITE0_OFF       0x4000u
#define CAM_SOC_SM7325_CSID_LITE0_BASE      0x0ACC8000u
#define CAM_SOC_SM7325_VFE_WM0_OFF          0x2200u
#define CAM_SOC_SM7325_VFE_WM0_BASE         0x0ACC6200u
#define CAM_SOC_SM7325_CAMNOC_BASE          0x0AC9F000u
#define CAM_SOC_SM7325_CAMNOC_SIZE          0x8000u
#define CAM_SOC_SM7325_REFGEN_BASE          0x088E7000u
#define CAM_SOC_SM7325_TCU_BASE             0x151DA000u
#define CAM_SOC_SM7325_SMMU_BASE            0x15000000u
#define CAM_SOC_SM7325_SMMU_SIZE            0x100000u
#define CAM_SOC_SM7325_SMMU_CAMERA_BANK     19u
#define CAM_SOC_SM7325_SMMU_CAMERA_CLIENT   1u
#define CAM_SOC_SM7325_SENSOR_COUNT         3u

// PM8350C Flash LED & SPMI arbiter v5
#define CAM_SOC_SM7325_SPMI_CORE_BASE       0x0C440000u
#define CAM_SOC_SM7325_SPMI_CHNLS_BASE      0x0C600000u
#define CAM_SOC_SM7325_SPMI_OBSRVR_BASE     0x0E600000u
#define CAM_SOC_SM7325_SPMI_CNFG_BASE       0x0C40A000u
#define CAM_SOC_SM7325_SPMI_CORE_SIZE       0x1100u
#define CAM_SOC_SM7325_SPMI_EE              0u
#define CAM_SOC_SM7325_FLASH_SPMI_SID       2u
#define CAM_SOC_SM7325_FLASH_PERIPH_BASE    0xEE00u
#define CAM_SOC_SM7325_FLASH_PPID           0x2EEu
#define CAM_SOC_SM7325_FLASH_EXPECTED_ID    0x1807u
#define CAM_SOC_SM7325_FLASH_CHANNELS       4u
#define CAM_SOC_SM7325_FLASH_LED_CHANNELS   0x09u
#define CAM_SOC_SM7325_FLASH_TORCH_MAX_MA   300u
#define CAM_SOC_SM7325_FLASH_MIN_MA         100u
#define CAM_SOC_SM7325_FLASH_MAX_MA         1000u
#define CAM_SOC_SM7325_FLASH_MIN_MS         10u
#define CAM_SOC_SM7325_FLASH_MAX_MS         500u

#define CAM_SOC_NO_GPIO                     0xFFFFFFFFu

#ifdef __cplusplus

namespace epi {
namespace cam {

enum CamSocId : uint32_t {
    kCamSocUnknown = 0u,
    kCamSocSm7325  = CAM_SOC_SM7325_ID,  // Qualcomm SM7325 (Kodiak) - Nothing Phone (1) "spacewar" [LIVE-VERIFIED]
};

constexpr uint32_t kCamMaxSensors = 3u;

struct CamSensorDescriptor {
    const char* name;
    uint32_t    slot;
    uint32_t    cciBus;
    uint32_t    cciMaster;
    uint32_t    i2cAddr7;
    uint32_t    idReg;
    uint32_t    chipId;
    uint32_t    csiphyIndex;
    uint32_t    isCphy;
    uint32_t    rxCfg0;
    uint32_t    mclkRcg;
    uint32_t    mclkBranch;
    uint32_t    phytimerRcg;
    uint32_t    phytimerBranch;
    uint32_t    phyBranch;
    uint32_t    eepromSid;
    uint32_t    hasVcm;
    uint32_t    vcmSid;
    uint32_t    vcmMaxDac;
    uint32_t    vcmStep;
    uint32_t    vcmVafGpio;
    uint32_t    vcmEnableDelayUs;
    uint32_t    vcmPostActiveDelayUs;
    uint32_t    vcmActiveReg;
    uint32_t    vcmActiveVal;
    uint32_t    vcmPosReg;
    uint32_t    vcmPosShift;
};

struct CamFlashDescriptor {
    uint64_t spmiCoreBase;
    uint64_t spmiChnlsBase;
    uint64_t spmiObsrvrBase;
    uint64_t spmiCnfgBase;
    uint32_t spmiCoreSize;
    uint32_t spmiEe;
    uint32_t spmiSid;
    uint32_t periphBase;
    uint32_t ppid;
    uint16_t expectedId;
    uint32_t channels;
    uint8_t  ledChannels;
    uint32_t torchMaxMa;
    uint32_t flashMinMa;
    uint32_t flashMaxMa;
    uint32_t flashMinMs;
    uint32_t flashMaxMs;
};

struct CamSocProfile {
    // Identity
    uint32_t    socId;
    const char* socName;
    uint8_t     referenceOnly;          // 0 = verified on live HW, 1 = reference only

    // Titan / GCC / TLMM MMIO bases & sizes
    uint32_t    gccBase;
    uint32_t    gccSize;
    uint32_t    gccDiagSize;
    uint32_t    voteBase;
    uint32_t    nocRcgBase;
    uint32_t    camccBase;
    uint32_t    camccSize;
    uint32_t    tlmmBase;
    uint32_t    tlmmSize;
    uint32_t    cpasBase;
    uint32_t    cciBase;
    uint32_t    cciStride;
    uint32_t    cci0Base;
    uint32_t    cci1Base;
    uint32_t    csiphyBase;
    uint32_t    csiphyStride;
    uint32_t    csiphySize;
    uint32_t    csiphy0Base;
    uint32_t    csiphy2Base;
    uint32_t    csiphy3Base;
    uint32_t    vfeLite0Base;
    uint32_t    vfeLite0Size;
    uint32_t    csidLite0Offset;
    uint32_t    csidLite0Base;
    uint32_t    vfeWm0Offset;
    uint32_t    vfeWm0Base;
    uint32_t    camnocBase;
    uint32_t    camnocSize;
    uint32_t    refgenBase;
    uint32_t    tcuBase;

    // SMMU-500 camera context bank
    uint32_t    smmuBase;
    uint32_t    smmuSize;
    uint32_t    smmuCameraBank;
    uint32_t    smmuCameraClientId;

    // Sensor descriptors (Front IMX471, Rear Wide IMX766, Rear UW S5KJN1)
    uint32_t            sensorCount;
    CamSensorDescriptor sensors[kCamMaxSensors];

    // PM8350C Flash SPMI descriptor
    CamFlashDescriptor  flash;
};

// ---- SM7325 (Kodiak) / Nothing Phone (1) "spacewar" - LIVE-VERIFIED ----
constexpr CamSocProfile kSocProfileSm7325 = {
    kCamSocSm7325,
    CAM_SOC_SM7325_NAME,
    0u,

    CAM_SOC_SM7325_GCC_BASE,
    CAM_SOC_SM7325_GCC_SIZE,
    CAM_SOC_SM7325_GCC_DIAG_SIZE,
    CAM_SOC_SM7325_VOTE_BASE,
    CAM_SOC_SM7325_NOC_RCG_BASE,
    CAM_SOC_SM7325_CAMCC_BASE,
    CAM_SOC_SM7325_CAMCC_SIZE,
    CAM_SOC_SM7325_TLMM_BASE,
    CAM_SOC_SM7325_TLMM_SIZE,
    CAM_SOC_SM7325_CPAS_BASE,
    CAM_SOC_SM7325_CCI_BASE,
    CAM_SOC_SM7325_CCI_STRIDE,
    CAM_SOC_SM7325_CCI0_BASE,
    CAM_SOC_SM7325_CCI1_BASE,
    CAM_SOC_SM7325_CSIPHY_BASE,
    CAM_SOC_SM7325_CSIPHY_STRIDE,
    CAM_SOC_SM7325_CSIPHY_SIZE,
    CAM_SOC_SM7325_CSIPHY0_BASE,
    CAM_SOC_SM7325_CSIPHY2_BASE,
    CAM_SOC_SM7325_CSIPHY3_BASE,
    CAM_SOC_SM7325_VFE_LITE0_BASE,
    CAM_SOC_SM7325_VFE_LITE0_SIZE,
    CAM_SOC_SM7325_CSID_LITE0_OFF,
    CAM_SOC_SM7325_CSID_LITE0_BASE,
    CAM_SOC_SM7325_VFE_WM0_OFF,
    CAM_SOC_SM7325_VFE_WM0_BASE,
    CAM_SOC_SM7325_CAMNOC_BASE,
    CAM_SOC_SM7325_CAMNOC_SIZE,
    CAM_SOC_SM7325_REFGEN_BASE,
    CAM_SOC_SM7325_TCU_BASE,

    CAM_SOC_SM7325_SMMU_BASE,
    CAM_SOC_SM7325_SMMU_SIZE,
    CAM_SOC_SM7325_SMMU_CAMERA_BANK,
    CAM_SOC_SM7325_SMMU_CAMERA_CLIENT,

    CAM_SOC_SM7325_SENSOR_COUNT,
    {
        // Front IMX471 (CCI0.0, D-PHY CSIPHY0, no VCM AF actuator)
        {
            "front IMX471", 1u, 0u, 0u, 0x1Au, 0x0016u, 0x0471u,
            0u, 0u, 0x00032103u,
            3u, 4u, 8u, 11u, 12u,
            0x52u, 0u, 0u, 0u, 0u, CAM_SOC_NO_GPIO, 0u, 0u, 0u, 0u, 0u, 0u,
        },
        // Rear Wide IMX766 (CCI1.1, C-PHY CSIPHY3, AK7377 VCM SID 0x0C, VAF GPIO96)
        {
            "rear wide IMX766", 0u, 1u, 1u, 0x10u, 0x0016u, 0x0766u,
            3u, 1u, 0x01302102u,
            5u, 6u, 12u, 18u, 19u,
            0x50u, 1u, 0x0Cu, 4095u, 32u, 96u, 10010u, 10000u, 2u, 0u, 0u, 4u,
        },
        // Rear Ultrawide S5KJN1 (CCI1.0, D-PHY CSIPHY2, DW9800W VCM SID 0x0C, VAF GPIO71)
        {
            "rear ultrawide S5KJN1", 2u, 1u, 0u, 0x2Du, 0x0000u, 0x38E1u,
            2u, 0u, 0x00232103u,
            4u, 5u, 11u, 16u, 17u,
            0x51u, 1u, 0x0Cu, 1023u, 8u, 71u, 1010u, 0u, 2u, 2u, 3u, 0u,
        },
    },

    {
        CAM_SOC_SM7325_SPMI_CORE_BASE,
        CAM_SOC_SM7325_SPMI_CHNLS_BASE,
        CAM_SOC_SM7325_SPMI_OBSRVR_BASE,
        CAM_SOC_SM7325_SPMI_CNFG_BASE,
        CAM_SOC_SM7325_SPMI_CORE_SIZE,
        CAM_SOC_SM7325_SPMI_EE,
        CAM_SOC_SM7325_FLASH_SPMI_SID,
        CAM_SOC_SM7325_FLASH_PERIPH_BASE,
        CAM_SOC_SM7325_FLASH_PPID,
        CAM_SOC_SM7325_FLASH_EXPECTED_ID,
        CAM_SOC_SM7325_FLASH_CHANNELS,
        CAM_SOC_SM7325_FLASH_LED_CHANNELS,
        CAM_SOC_SM7325_FLASH_TORCH_MAX_MA,
        CAM_SOC_SM7325_FLASH_MIN_MA,
        CAM_SOC_SM7325_FLASH_MAX_MA,
        CAM_SOC_SM7325_FLASH_MIN_MS,
        CAM_SOC_SM7325_FLASH_MAX_MS,
    },
};

constexpr const CamSocProfile* kSocProfiles[] = {
    &kSocProfileSm7325,
};

constexpr uint32_t kSocProfileCount = static_cast<uint32_t>(sizeof(kSocProfiles) / sizeof(kSocProfiles[0]));

constexpr const CamSocProfile* FindSocProfile(uint32_t socId) noexcept
{
    if (socId == kCamSocUnknown) return nullptr;
    for (uint32_t i = 0; i < kSocProfileCount; ++i) {
        if (kSocProfiles[i]->socId == socId) return kSocProfiles[i];
    }
    return nullptr;
}

constexpr const CamSocProfile& kActiveCamSocProfile = kSocProfileSm7325;

} // namespace cam
} // namespace epi

#else // C11 bridge for epicam/src/core/*.c

struct cam_sensor_descriptor {
    const char* Name;
    uint32_t    Slot, CciBus, CciMaster, I2cAddr7, IdReg, ChipId;
    uint32_t    CsiphyIndex, IsCphy, RxCfg0;
    uint32_t    MclkRcg, MclkBranch, PhytimerRcg, PhytimerBranch, PhyBranch;
    uint32_t    EepromSid, HasVcm, VcmSid, VcmMaxDac, VcmStep, VcmVafGpio;
    uint32_t    VcmEnableDelayUs, VcmPostActiveDelayUs, VcmActiveReg, VcmActiveVal, VcmPosReg, VcmPosShift;
};

struct cam_soc_profile {
    uint32_t    SocId;
    const char* SocName;
    uint8_t     ReferenceOnly;
    uint32_t    GccBase, GccSize, GccDiagSize, VoteBase, NocRcgBase;
    uint32_t    CamccBase, CamccSize, TlmmBase, TlmmSize, CpasBase;
    uint32_t    CciBase, CciStride, Cci0Base, Cci1Base;
    uint32_t    CsiphyBase, CsiphyStride, CsiphySize, Csiphy0Base, Csiphy2Base, Csiphy3Base;
    uint32_t    VfeLite0Base, VfeLite0Size, CsidLite0Offset, CsidLite0Base, VfeWm0Offset, VfeWm0Base;
    uint32_t    CamnocBase, CamnocSize, RefgenBase, TcuBase;
    uint32_t    SmmuBase, SmmuSize, SmmuCameraBank, SmmuCameraClientId;
    uint32_t    SensorCount;
    struct cam_sensor_descriptor Sensors[CAM_SOC_SM7325_SENSOR_COUNT];
};

static const struct cam_soc_profile g_cam_soc_sm7325 = {
    CAM_SOC_SM7325_ID,
    CAM_SOC_SM7325_NAME,
    0u,
    CAM_SOC_SM7325_GCC_BASE, CAM_SOC_SM7325_GCC_SIZE, CAM_SOC_SM7325_GCC_DIAG_SIZE,
    CAM_SOC_SM7325_VOTE_BASE, CAM_SOC_SM7325_NOC_RCG_BASE,
    CAM_SOC_SM7325_CAMCC_BASE, CAM_SOC_SM7325_CAMCC_SIZE,
    CAM_SOC_SM7325_TLMM_BASE, CAM_SOC_SM7325_TLMM_SIZE,
    CAM_SOC_SM7325_CPAS_BASE,
    CAM_SOC_SM7325_CCI_BASE, CAM_SOC_SM7325_CCI_STRIDE, CAM_SOC_SM7325_CCI0_BASE, CAM_SOC_SM7325_CCI1_BASE,
    CAM_SOC_SM7325_CSIPHY_BASE, CAM_SOC_SM7325_CSIPHY_STRIDE, CAM_SOC_SM7325_CSIPHY_SIZE,
    CAM_SOC_SM7325_CSIPHY0_BASE, CAM_SOC_SM7325_CSIPHY2_BASE, CAM_SOC_SM7325_CSIPHY3_BASE,
    CAM_SOC_SM7325_VFE_LITE0_BASE, CAM_SOC_SM7325_VFE_LITE0_SIZE,
    CAM_SOC_SM7325_CSID_LITE0_OFF, CAM_SOC_SM7325_CSID_LITE0_BASE,
    CAM_SOC_SM7325_VFE_WM0_OFF, CAM_SOC_SM7325_VFE_WM0_BASE,
    CAM_SOC_SM7325_CAMNOC_BASE, CAM_SOC_SM7325_CAMNOC_SIZE,
    CAM_SOC_SM7325_REFGEN_BASE, CAM_SOC_SM7325_TCU_BASE,
    CAM_SOC_SM7325_SMMU_BASE, CAM_SOC_SM7325_SMMU_SIZE,
    CAM_SOC_SM7325_SMMU_CAMERA_BANK, CAM_SOC_SM7325_SMMU_CAMERA_CLIENT,
    CAM_SOC_SM7325_SENSOR_COUNT,
    {
        { "front IMX471", 1u, 0u, 0u, 0x1Au, 0x0016u, 0x0471u, 0u, 0u, 0x00032103u, 3u, 4u, 8u, 11u, 12u, 0x52u, 0u, 0u, 0u, 0u, CAM_SOC_NO_GPIO, 0u, 0u, 0u, 0u, 0u, 0u },
        { "rear wide IMX766", 0u, 1u, 1u, 0x10u, 0x0016u, 0x0766u, 3u, 1u, 0x01302102u, 5u, 6u, 12u, 18u, 19u, 0x50u, 1u, 0x0Cu, 4095u, 32u, 96u, 10010u, 10000u, 2u, 0u, 0u, 4u },
        { "rear ultrawide S5KJN1", 2u, 1u, 0u, 0x2Du, 0x0000u, 0x38E1u, 2u, 0u, 0x00232103u, 4u, 5u, 11u, 16u, 17u, 0x51u, 1u, 0x0Cu, 1023u, 8u, 71u, 1010u, 0u, 2u, 2u, 3u, 0u },
    },
};

static const struct cam_soc_profile* const g_cam_active_soc_profile = &g_cam_soc_sm7325;

#endif // __cplusplus
