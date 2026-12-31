// SPDX-License-Identifier: MIT
//
// Host unit tests for CamSocProfile table, lookup, and SM7325 camera/SMMU/flash constants.
#include "check.hxx"
#include "../src/core/cam_soc_profile.hxx"
#include "../src/core/pm8350c_flash.hxx"
#include "../src/core/spmi_arb.hxx"
#include "../epicam/src/core/epicam_core.h"

#include <cstring>

using namespace epi::cam;

// Compile-time checks for active profile and lookup.
static_assert(kSocProfileCount >= 1u, "at least one profile");
static_assert(kActiveCamSocProfile.socId == kCamSocSm7325, "SM7325 active");
static_assert(FindSocProfile(kCamSocUnknown) == nullptr, "unknown -> null");
static_assert(FindSocProfile(0xDEADu) == nullptr, "invalid -> null");
static_assert(FindSocProfile(kCamSocSm7325) == &kSocProfileSm7325, "SM7325 lookup");
static_assert(&kActiveCamSocProfile == &kSocProfileSm7325, "active points to SM7325");

// Verify C11 macro / enum alignment with C++ constexpr CamSocProfile.
static_assert(kActiveCamSocProfile.gccBase == EPC_GCC_PHYS);
static_assert(kActiveCamSocProfile.camccBase == EPC_CAMCC_PHYS);
static_assert(kActiveCamSocProfile.cci0Base == EPC_CCI_PHYS(0));
static_assert(kActiveCamSocProfile.cci1Base == EPC_CCI_PHYS(1));
static_assert(kActiveCamSocProfile.csiphy0Base == EPC_PHY_PHYS(0));
static_assert(kActiveCamSocProfile.csiphy2Base == EPC_PHY_PHYS(2));
static_assert(kActiveCamSocProfile.csiphy3Base == EPC_PHY_PHYS(3));
static_assert(kActiveCamSocProfile.vfeLite0Base == EPC_VFE_PHYS);
static_assert(kActiveCamSocProfile.csidLite0Base == EPC_CSID_PHYS);
static_assert(kActiveCamSocProfile.vfeWm0Base == EPC_VFE_PHYS + EPC_WM_STATUS(0));
static_assert(kActiveCamSocProfile.smmuBase == EPC_SMMU_PHYS);
static_assert(kActiveCamSocProfile.smmuCameraBank == EPC_CAMERA_BANK);
static_assert(kActiveCamSocProfile.smmuCameraClientId == EPC_SMMU_CLIENT);

// Verify sensor clock indices match epicam_core.h enums.
static_assert(kActiveCamSocProfile.sensors[EPC_FRONT].mclkRcg == EPC_RCG_MCLK0);
static_assert(kActiveCamSocProfile.sensors[EPC_FRONT].mclkBranch == EPC_BR_MCLK0);
static_assert(kActiveCamSocProfile.sensors[EPC_FRONT].phytimerRcg == EPC_RCG_PHYTIMER);
static_assert(kActiveCamSocProfile.sensors[EPC_FRONT].phytimerBranch == EPC_BR_PHYTIMER);
static_assert(kActiveCamSocProfile.sensors[EPC_FRONT].phyBranch == EPC_BR_CSIPHY0);

static_assert(kActiveCamSocProfile.sensors[EPC_WIDE].mclkRcg == EPC_RCG_MCLK3);
static_assert(kActiveCamSocProfile.sensors[EPC_WIDE].mclkBranch == EPC_BR_MCLK3);
static_assert(kActiveCamSocProfile.sensors[EPC_WIDE].phytimerRcg == EPC_RCG_PHYTIMER3);
static_assert(kActiveCamSocProfile.sensors[EPC_WIDE].phytimerBranch == EPC_BR_PHYTIMER3);
static_assert(kActiveCamSocProfile.sensors[EPC_WIDE].phyBranch == EPC_BR_CSIPHY3);

static_assert(kActiveCamSocProfile.sensors[EPC_UW].mclkRcg == EPC_RCG_MCLK2);
static_assert(kActiveCamSocProfile.sensors[EPC_UW].mclkBranch == EPC_BR_MCLK2);
static_assert(kActiveCamSocProfile.sensors[EPC_UW].phytimerRcg == EPC_RCG_PHYTIMER2);
static_assert(kActiveCamSocProfile.sensors[EPC_UW].phytimerBranch == EPC_BR_PHYTIMER2);
static_assert(kActiveCamSocProfile.sensors[EPC_UW].phyBranch == EPC_BR_CSIPHY2);

static void TestLookup()
{
    CHECK(FindSocProfile(kCamSocUnknown) == nullptr);
    CHECK(FindSocProfile(12345u) == nullptr);
    const CamSocProfile* p = FindSocProfile(kCamSocSm7325);
    CHECK(p != nullptr);
    CHECK(p == &kSocProfileSm7325);
    CHECK(p == &kActiveCamSocProfile);
    CHECK(p->socId == kCamSocSm7325);
    CHECK(std::strcmp(p->socName, "SM7325") == 0);
    CHECK(p->referenceOnly == 0u);
    CHECK(kSocProfileCount == 1u);
    CHECK(kSocProfiles[0] == &kSocProfileSm7325);
}

static void TestTitanAndSmmu()
{
    const auto& p = kActiveCamSocProfile;
    CHECK(p.gccBase == 0x00126000u && p.gccSize == 0x1000u && p.gccDiagSize == 0x2000u);
    CHECK(p.voteBase == 0x0017D000u && p.nocRcgBase == 0x00109000u);
    CHECK(p.camccBase == 0x0AD00000u && p.camccSize == 0x10000u);
    CHECK(p.tlmmBase == 0x0F100000u && p.tlmmSize == 0x6D000u);
    CHECK(p.cpasBase == 0x0AC40000u);
    CHECK(p.cci0Base == 0x0AC4A000u && p.cci1Base == 0x0AC4B000u && p.cciStride == 0x1000u);
    CHECK(p.csiphy0Base == 0x0ACE0000u && p.csiphy2Base == 0x0ACE4000u && p.csiphy3Base == 0x0ACE6000u);
    CHECK(p.vfeLite0Base == 0x0ACC4000u && p.vfeLite0Size == 0x5000u);
    CHECK(p.csidLite0Offset == 0x4000u && p.csidLite0Base == 0x0ACC8000u);
    CHECK(p.vfeWm0Offset == 0x2200u && p.vfeWm0Base == 0x0ACC6200u);
    CHECK(p.camnocBase == 0x0AC9F000u && p.camnocSize == 0x8000u);
    CHECK(p.refgenBase == 0x088E7000u && p.tcuBase == 0x151DA000u);
    CHECK(p.smmuBase == 0x15000000u && p.smmuSize == 0x100000u);
    CHECK(p.smmuCameraBank == 19u && p.smmuCameraClientId == 1u);
}

static void TestSensors()
{
    const auto& p = kActiveCamSocProfile;
    CHECK(p.sensorCount == 3u && p.sensorCount == EPC_SENSOR_COUNT);

    // Front IMX471
    const auto& front = p.sensors[EPC_FRONT];
    CHECK(std::strcmp(front.name, "front IMX471") == 0);
    CHECK(front.slot == 1u && front.cciBus == 0u && front.cciMaster == 0u);
    CHECK(front.i2cAddr7 == 0x1Au && front.idReg == 0x0016u && front.chipId == 0x0471u);
    CHECK(front.csiphyIndex == 0u && front.isCphy == 0u && front.rxCfg0 == 0x00032103u);
    CHECK(front.eepromSid == 0x52u && front.hasVcm == 0u && front.vcmVafGpio == EPC_NO_GPIO);

    // Rear Wide IMX766
    const auto& wide = p.sensors[EPC_WIDE];
    CHECK(std::strcmp(wide.name, "rear wide IMX766") == 0);
    CHECK(wide.slot == 0u && wide.cciBus == 1u && wide.cciMaster == 1u);
    CHECK(wide.i2cAddr7 == 0x10u && wide.idReg == 0x0016u && wide.chipId == 0x0766u);
    CHECK(wide.csiphyIndex == 3u && wide.isCphy == 1u && wide.rxCfg0 == 0x01302102u);
    CHECK(wide.eepromSid == 0x50u && wide.hasVcm == 1u && wide.vcmSid == 0x0Cu);
    CHECK(wide.vcmMaxDac == 4095u && wide.vcmStep == 32u && wide.vcmVafGpio == 96u);
    CHECK(wide.vcmEnableDelayUs == 10010u && wide.vcmPostActiveDelayUs == 10000u);
    CHECK(wide.vcmActiveReg == 2u && wide.vcmActiveVal == 0u && wide.vcmPosReg == 0u && wide.vcmPosShift == 4u);

    // Rear UW S5KJN1
    const auto& uw = p.sensors[EPC_UW];
    CHECK(std::strcmp(uw.name, "rear ultrawide S5KJN1") == 0);
    CHECK(uw.slot == 2u && uw.cciBus == 1u && uw.cciMaster == 0u);
    CHECK(uw.i2cAddr7 == 0x2Du && uw.idReg == 0x0000u && uw.chipId == 0x38E1u);
    CHECK(uw.csiphyIndex == 2u && uw.isCphy == 0u && uw.rxCfg0 == 0x00232103u);
    CHECK(uw.eepromSid == 0x51u && uw.hasVcm == 1u && uw.vcmSid == 0x0Cu);
    CHECK(uw.vcmMaxDac == 1023u && uw.vcmStep == 8u && uw.vcmVafGpio == 71u);
    CHECK(uw.vcmEnableDelayUs == 1010u && uw.vcmPostActiveDelayUs == 0u);
    CHECK(uw.vcmActiveReg == 2u && uw.vcmActiveVal == 2u && uw.vcmPosReg == 3u && uw.vcmPosShift == 0u);
}

static void TestFlash()
{
    const auto& f = kActiveCamSocProfile.flash;
    CHECK(f.spmiCoreBase == 0x0C440000u && epi::flash::kCorePhys == f.spmiCoreBase);
    CHECK(f.spmiChnlsBase == 0x0C600000u && epi::flash::kChnlsPhys == f.spmiChnlsBase);
    CHECK(f.spmiObsrvrBase == 0x0E600000u && epi::flash::kObsrvrPhys == f.spmiObsrvrBase);
    CHECK(f.spmiCnfgBase == 0x0C40A000u && epi::flash::kCnfgPhys == f.spmiCnfgBase);
    CHECK(f.spmiCoreSize == 0x1100u && epi::flash::kCoreSize == f.spmiCoreSize);
    CHECK(f.spmiEe == 0u && epi::flash::kEe == f.spmiEe);
    CHECK(f.spmiSid == 2u && f.periphBase == 0xEE00u && f.ppid == 0x2EEu);
    CHECK(((f.spmiSid << 8) | (f.periphBase >> 8)) == f.ppid);
    CHECK(epi::flash::kPpid == f.ppid && epi::flash::kBase == f.periphBase);
    CHECK(f.expectedId == 0x1807u && epi::flash::kExpectedId == f.expectedId);
    CHECK(f.channels == 4u && epi::flash::kChannels == f.channels);
    CHECK(f.ledChannels == 0x09u && epi::flash::kLedChannels == f.ledChannels);
    CHECK(f.torchMaxMa == 300u && epi::flash::kTorchMaxMa == f.torchMaxMa);
    CHECK(f.flashMinMa == 100u && epi::flash::kFlashMinMa == f.flashMinMa);
    CHECK(f.flashMaxMa == 1000u && epi::flash::kFlashMaxMa == f.flashMaxMa);
    CHECK(f.flashMinMs == 10u && epi::flash::kFlashMinMs == f.flashMinMs);
    CHECK(f.flashMaxMs == 500u && epi::flash::kFlashMaxMs == f.flashMaxMs);
}

int main()
{
    TestLookup();
    TestTitanAndSmmu();
    TestSensors();
    TestFlash();
    std::printf("PASS: cam_soc_profile_test (%d checks)\n", g_checks);
    return 0;
}
