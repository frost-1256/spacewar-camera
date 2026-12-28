// SPDX-License-Identifier: MIT
//
// epicam rx-check, dma-dry, arm-dry and capture: sensor -> its CSIPHY -> CSID of IFE Lite 0 -> VFE RDI0 -> (capture only) write
// master 0. The order of the register writes is that of the Linux camera driver. Everything is polled.
//
// Way down, on every path: sensor off, CSID halted, write master off, VFE and CSID reset, PHY off, sensor power, clocks.
// Only a finished reset of the VFE counts as proof that the write master does not write any more. Without that proof the
// clocks, the translation units and the buffer stay as they are.
#include "epicam_internal.h"

#define RESET_US        100000u
#define RX_TIME_US      400000u
#define FRAME_US        300000u
#define HALT_US         100000u
#define RX_POLL_US      100u

#define CSID(offset)    (EPC_CSID_PHYS + (offset))
#define RDI0(offset)    CSID(EPC_CSID_RDI(0) + (offset))
#define VFE(offset)     (EPC_VFE_PHYS + (offset))
#define CAMNOC(offset)  (EPC_CAMNOC_PHYS + (offset))

struct register_value { uint32_t Offset, Value; };

static const struct epc_receiver_info* path_of(const struct epc_core* core) { return &epc_receiver_table[core->Sensor]; }
static uint32_t phy_at(const struct epc_core* core, uint32_t offset) { return EPC_PHY_PHYS(path_of(core)->Phy) + offset; }
static uint32_t frame_bytes(uint32_t profile) { return epc_format_table[profile].LineBytes * epc_format_table[profile].Height; }

// Nine frames without progress, twelve for three whole ones. Never less than what the default modes were proven with.
static uint32_t frame_timeout(const struct epc_core* core)
{
    const uint32_t us = 9 * epc_mode_table[core->Profile].FrameUs;
    return us > FRAME_US ? us : FRAME_US;
}
static uint32_t rx_timeout(const struct epc_core* core)
{
    const uint32_t us = 12 * epc_mode_table[core->Profile].FrameUs;
    return us > RX_TIME_US ? us : RX_TIME_US;
}

// RDI write port, cpastop_v165_100.h. The three QOSGEN registers depend on a fuse there and are left alone.
#define QOS_COUNT 5
static const struct register_value qos_table[QOS_COUNT] = {{0x3630, 0x55554433}, {0x3634, 0x66666666}, {0x3638, 0x1030}, {0x3640, 0xFFFFFF00}, {0x3648, 0x000F}};



// ---------------------------------------------------------------------------------------
// What may be written in addition to clocks, pins and CCI
// ---------------------------------------------------------------------------------------
static int phy_has(const struct epc_phy_register* table, uint32_t count, uint32_t offset)
{
    uint32_t i;
    for (i = 0; i < count; ++i)
        if (table[i].Offset == offset) return 1;
    return 0;
}

int epc_receiver_may_write(enum epc_mode mode, uint32_t sensor, uint32_t flags, uint32_t address)
{
    static const uint16_t csid[] = {EPC_CSID_STROBE, EPC_CSID_RX_MASK, EPC_CSID_RX_CLEAR, EPC_CSID_RDI_MASK(0), EPC_CSID_RDI_CLEAR(0), EPC_CSID_RDI_MASK(1),
        EPC_CSID_RDI_CLEAR(1), EPC_CSID_RDI_MASK(2), EPC_CSID_RDI_CLEAR(2), EPC_CSID_RDI_MASK(3), EPC_CSID_RDI_CLEAR(3), EPC_CSID_TOP_MASK, EPC_CSID_TOP_CLEAR,
        EPC_CSID_IRQ_COMMAND, EPC_CSID_RX_CFG0, EPC_CSID_RX_CFG1, 0x200, 0x204, 0x208, 0x20C, 0x210, 0x214, 0x218, 0x224, 0x228, 0x22C, 0x230, 0x300, 0x400, 0x500};
    static const uint16_t vfe[] = {EPC_VFE_RESET, EPC_VFE_IRQ_COMMAND, EPC_VFE_IRQ_MASK0, EPC_VFE_IRQ_MASK1, EPC_VFE_IRQ_CLEAR0, EPC_VFE_IRQ_CLEAR1, EPC_VFE_UPDATE};
    static const uint16_t bus[] = {EPC_BUS_CGC, EPC_BUS_IRQ_MASK(0), EPC_BUS_IRQ_MASK(1), EPC_BUS_IRQ_MASK(2), EPC_BUS_IRQ_CLEAR(0), EPC_BUS_IRQ_CLEAR(1),
        EPC_BUS_IRQ_CLEAR(2), EPC_BUS_IRQ_COMMAND, EPC_BUS_FRAME_HEADER, EPC_BUS_NO_SYNC, EPC_BUS_TEST, EPC_WM_HEADER_ADDRESS, EPC_WM_HEADER_CFG,
        EPC_WM_OFFSET, EPC_WM_WIDTH, EPC_WM_HEIGHT, EPC_WM_PACKER, EPC_WM_STRIDE, EPC_WM_IRQ_PERIOD, EPC_WM_IRQ_PATTERN, EPC_WM_DROP_PERIOD,
        EPC_WM_DROP_PATTERN, EPC_WM_BURST};
    static const uint16_t arm[] = {EPC_WM_ADDRESS, EPC_WM_FRAME_INC, EPC_WM_CFG};
    const int capture = mode == EPC_MODE_CAPTURE || mode == EPC_MODE_DRY || mode == EPC_MODE_ARM;
    const struct epc_receiver_info* info = &epc_receiver_table[sensor];
    uint32_t i;
    if (address == VFE(EPC_VFE_UPDATE) && mode == EPC_MODE_ARM) return 0;       // without it no input reaches the write master
    if (address == EPC_GCC_CAMERA_HF_AXI || address == EPC_GCC_CAMERA_SF_AXI || address == EPC_REFGEN_CTRL5) return 1;
    if (address >= EPC_PHY_PHYS(info->Phy) && address < EPC_PHY_PHYS(info->Phy) + EPC_PHY_SIZE) {
        const uint32_t offset = address - EPC_PHY_PHYS(info->Phy);
        for (i = 0; i < EPC_PHY_IRQS; ++i)
            if (offset == EPC_PHY_IRQ_CLEAR(i)) return 1;
        if (offset == EPC_PHY_IRQ_COMMAND || phy_has(epc_phy_common, 5, offset) || phy_has(epc_phy_irq, EPC_PHY_IRQS, offset)) return 1;
        if (info->CPhy) return phy_has(epc_phy_trios, EPC_PHY_TRIO_REGISTERS, offset) || phy_has(epc_phy_rate_3ph, 9, offset);
        return phy_has(epc_phy_lanes, EPC_PHY_LANE_REGISTERS, offset);
    }
    for (i = 0; i < sizeof(csid) / sizeof(csid[0]); ++i)
        if (address == CSID(csid[i])) return 1;
    for (i = 0; i < sizeof(vfe) / sizeof(vfe[0]); ++i)
        if (address == VFE(vfe[i])) return 1;
    for (i = 0; i < sizeof(bus) / sizeof(bus[0]) && capture; ++i)               // no write master without a capture
        if (address == VFE(bus[i])) return 1;
    for (i = 0; i < sizeof(arm) / sizeof(arm[0]) && (mode == EPC_MODE_CAPTURE || mode == EPC_MODE_ARM); ++i)
        if (address == VFE(arm[i])) return 1;
    if (address == EPC_VOTE_HF0 || address == EPC_VOTE_HF1) return capture && (flags & EPC_CAPTURE_TBU) != 0;
    if (address == EPC_MMU_CLK_HF0 || address == EPC_MMU_CLK_HF1 || address == EPC_MMU_CLK_TCU) return capture && (flags & EPC_CAPTURE_TBU_CLKS) != 0;
    if (address == EPC_CC(EPC_CC_IFE0_GDSC)) return capture && (flags & EPC_CAPTURE_IFE0) != 0;
    if (address == VFE(EPC_VFE_CGC)) return capture && (flags & EPC_CAPTURE_CGC) != 0;
    for (i = 0; i < QOS_COUNT && capture && (flags & EPC_CAPTURE_QOS) != 0; ++i)
        if (address == CAMNOC(qos_table[i].Offset)) return 1;
    return 0;
}

// ---------------------------------------------------------------------------------------
// Sensor
// ---------------------------------------------------------------------------------------
static int write_sensor(struct receiver* r, const struct epc_sensor_register* table, uint32_t count)
{
    uint32_t i;
    for (i = 0; i < count; ++i) {
        int status = epc_check(r->Core);
        if (status == EPC_OK) status = epc_cci_write(r->Core, &r->Out->Sensor, &table[i]);
        if (status != EPC_OK) return status;
    }
    return EPC_OK;
}

static int set_mode(struct receiver* r, const struct epc_capture_request* request, const struct epc_still* still)
{
    const struct epc_receiver_info* info = path_of(r->Core);
    const struct epc_format* format = &epc_format_table[r->Core->Profile];
    const struct epc_mode_info* mode = &epc_mode_table[r->Core->Profile];
    const struct epc_mode_registers* registers = &epc_mode_register_table[r->Core->Profile];
    const struct register_value wanted[4] = {{0x0342, mode->LineLength}, {0x0340, mode->FrameLength}, {0x034C, format->Width}, {0x034E, format->Height}};
    struct epc_sensor_register exposure = {0x0202, 0, 2, 0, 0}, gain = {0x0204, 0, 2, 0, 0};
    uint32_t i;
    int status;
    epc_step_note(r->Core, EPC_S_SENSOR_MODE, mode->Stock);
    status = write_sensor(r, info->Init, info->InitCount);
    if (status == EPC_OK && still && mode->Sensor == EPC_WIDE && mode->Stock == 0) {
        if (still->Qsc) {
            r->Core->Silent = 1;
            status = wide_qsc(r->Core,&r->Out->Sensor,still->Qsc);
            r->Core->Silent = 0;
        }
        for (i = 0; i < registers->Count && status == EPC_OK; ++i) {
            struct epc_sensor_register reg = registers->Table[i];
            if (reg.Address == 0x32D6 && (!still->Qsc || !still->Qsc->Valid)) reg.Value = 0;
            status = write_sensor(r,&reg,1);
        }
    } else if (status == EPC_OK) status = write_sensor(r, registers->Table, registers->Count);
    for (i = 0; i < 4 && status == EPC_OK; ++i) {
        status = epc_cci_read(r->Core, &r->Out->Sensor, wanted[i].Offset, &r->Out->Mode[i]);
        if (status == EPC_OK && r->Out->Mode[i] != wanted[i].Value) status = epc_fail(r->Core, EPC_SENSOR_SETUP, wanted[i].Offset, r->Out->Mode[i]);
    }
    if (status == EPC_OK && request && (request->Flags & EPC_CAPTURE_EXPOSURE) != 0) {
        exposure.Value = (uint16_t)request->Exposure;
        status = write_sensor(r, &exposure, 1);
    }
    if (status == EPC_OK && request && (request->Flags & EPC_CAPTURE_GAIN) != 0) {
        gain.Value = (uint16_t)request->Gain;
        status = write_sensor(r, &gain, 1);
    }
    return status;
}

// ---------------------------------------------------------------------------------------
// PHY (cam_csiphy_config_dev)
// ---------------------------------------------------------------------------------------
static void write_phy(struct epc_core* core, const struct epc_phy_register* table, uint32_t count)
{
    uint32_t i;
    for (i = 0; i < count; ++i) {
        const int settle = table[i].DelayUs == EPC_PHY_SETTLE;
        epc_write(core, phy_at(core, table[i].Offset), settle ? epc_mode_table[core->Profile].Settle : table[i].Value);
        if (table[i].DelayUs != 0 && !settle) epc_delay(core, table[i].DelayUs);
    }
}

static void clear_phy_irqs(struct epc_core* core, const uint32_t status[EPC_PHY_IRQS])
{
    uint32_t i;
    for (i = 0; i < EPC_PHY_IRQS; ++i) epc_write(core, phy_at(core, EPC_PHY_IRQ_CLEAR(i)), status ? status[i] : 0xFF);
    epc_write(core, phy_at(core, EPC_PHY_IRQ_COMMAND), 1);
    epc_write(core, phy_at(core, EPC_PHY_IRQ_COMMAND), 0);
    for (i = 0; i < EPC_PHY_IRQS; ++i) epc_write(core, phy_at(core, EPC_PHY_IRQ_CLEAR(i)), 0);
}

static void phy_on(struct receiver* r)
{
    epc_step_note(r->Core, EPC_S_PHY, path_of(r->Core)->Phy);
    r->PhyOn = 1;
    write_phy(r->Core, epc_phy_reset, 5);
    if (path_of(r->Core)->CPhy) {
        write_phy(r->Core, epc_phy_common_3ph, 5);
        write_phy(r->Core, epc_phy_trios, EPC_PHY_TRIO_REGISTERS);
        write_phy(r->Core, epc_phy_rate_3ph, 9);
    } else {
        write_phy(r->Core, epc_phy_common, 5);
        write_phy(r->Core, epc_phy_lanes, EPC_PHY_LANE_REGISTERS);
    }
    write_phy(r->Core, epc_phy_irq, EPC_PHY_IRQS);
    clear_phy_irqs(r->Core, 0);
}

// ---------------------------------------------------------------------------------------
// CSID (cam_ife_csid_core.c)
// ---------------------------------------------------------------------------------------
static int csid_strobe(struct epc_core* core, uint32_t strobe, int registers)
{
    uint32_t last;
    epc_write(core, CSID(EPC_CSID_TOP_CLEAR), 1);
    epc_write(core, CSID(EPC_CSID_IRQ_COMMAND), 1);
    if (!registers) {
        epc_write(core, CSID(EPC_CSID_TOP_MASK), 1);
        epc_write(core, CSID(EPC_CSID_IRQ_COMMAND), 1);
    }
    epc_write(core, CSID(EPC_CSID_STROBE), strobe);
    if (registers) {                                    // this reset also clears the mask
        epc_write(core, CSID(EPC_CSID_TOP_MASK), 1);
        epc_write(core, CSID(EPC_CSID_IRQ_COMMAND), 1);
    }
    if (!epc_poll(core, CSID(EPC_CSID_TOP_STATUS), 1, 1, RESET_US, &last)) return epc_fail(core, EPC_RECEIVER_RESET, CSID(EPC_CSID_TOP_STATUS), last);
    epc_write(core, CSID(EPC_CSID_TOP_CLEAR), 1);
    epc_write(core, CSID(EPC_CSID_IRQ_COMMAND), 1);
    return EPC_OK;
}

static int csid_reset(struct epc_core* core)
{
    uint32_t i;
    int status;
    epc_write(core, CSID(EPC_CSID_RX_MASK), 0);
    for (i = 0; i < 4; ++i) epc_write(core, CSID(EPC_CSID_RDI_MASK(i)), 0);
    epc_write(core, CSID(EPC_CSID_TOP_CLEAR), 1);
    epc_write(core, CSID(EPC_CSID_RX_CLEAR), EPC_CSID_RX_ALL);
    for (i = 0; i < 4; ++i) epc_write(core, CSID(EPC_CSID_RDI_CLEAR(i)), EPC_CSID_RDI_ALL);
    epc_write(core, CSID(EPC_CSID_IRQ_COMMAND), 1);
    epc_write(core, CSID(EPC_CSID_RX_CFG1), 0x80);
    for (i = 0; i < 4; ++i) epc_write(core, CSID(EPC_CSID_RDI(i) + EPC_RDI_CFG0), 2);
    status = csid_strobe(core, 0x01, 1);
    if (status == EPC_OK) status = csid_strobe(core, 0x1E, 0);
    return status;
}

static int csid_on(struct receiver* r)
{
    static const struct register_value path[] = {
        {EPC_RDI_CFG0, 0x002BF007},                     // VC 0, data type 0x2B, passed through as it is; size, time stamps, byte count
        {EPC_RDI_CFG1, 2},
        {EPC_RDI_DROP_PERIOD, 1}, {EPC_RDI_DROP_PATTERN, 0}, {EPC_RDI_IRQ_PERIOD, 1}, {EPC_RDI_IRQ_PATTERN, 0},
        {EPC_RDI_PIX_PATTERN, 0}, {EPC_RDI_PIX_PERIOD, 1}, {EPC_RDI_LINE_PATTERN, 0}, {EPC_RDI_LINE_PERIOD, 1},
        {EPC_RDI_CTRL, EPC_RDI_HALT_FRAME},
    };
    struct epc_core* core = r->Core;
    uint32_t i;
    int status;
    epc_step_note(core, EPC_S_CSID, 0);
    r->CsidOn = 1;
    status = csid_reset(core);
    if (status != EPC_OK) return status;
    epc_write(core, CSID(EPC_CSID_RX_CLEAR), EPC_CSID_RX_ALL);
    for (i = 0; i < 4; ++i) epc_write(core, CSID(EPC_CSID_RDI_CLEAR(i)), EPC_CSID_RDI_ALL);
    epc_write(core, CSID(EPC_CSID_IRQ_COMMAND), 1);
    epc_write(core, CSID(EPC_CSID_RX_CFG0), path_of(core)->RxCfg0);
    epc_write(core, CSID(EPC_CSID_RX_CFG1), 0x41);                              // checksums, ECC
    epc_write(core, CSID(EPC_CSID_RX_MASK), EPC_CSID_RX_ALL & ~EPC_BIT(27));
    for (i = 0; i < sizeof(path) / sizeof(path[0]); ++i) epc_write(core, RDI0(path[i].Offset), path[i].Value);
    epc_update(core, RDI0(EPC_RDI_CFG0), EPC_BIT(31), EPC_BIT(31));
    epc_write(core, CSID(EPC_CSID_RDI_MASK(0)), EPC_RDI_IRQ_SOF | EPC_RDI_IRQ_EOF | EPC_RDI_IRQ_OVERFLOW | EPC_BIT(1) | EPC_BIT(13) | EPC_BIT(14));
    return EPC_OK;
}

// ---------------------------------------------------------------------------------------
// VFE and write master 0
// ---------------------------------------------------------------------------------------
static int vfe_reset(struct epc_core* core)
{
    uint32_t last;
    epc_write(core, VFE(EPC_VFE_IRQ_CLEAR0), EPC_VFE_RESET_DONE);               // a reset of long ago does not count
    epc_write(core, VFE(EPC_VFE_IRQ_COMMAND), 1);
    epc_write(core, VFE(EPC_VFE_IRQ_MASK0), EPC_VFE_RESET_DONE);
    epc_write(core, VFE(EPC_VFE_RESET), EPC_VFE_RESET_ALL);
    if (!epc_poll(core, VFE(EPC_VFE_IRQ_STATUS0), EPC_VFE_RESET_DONE, EPC_VFE_RESET_DONE, RESET_US, &last))
        return epc_fail(core, EPC_RECEIVER_RESET, VFE(EPC_VFE_IRQ_STATUS0), last);
    epc_write(core, VFE(EPC_VFE_IRQ_CLEAR0), 0xFFFFFFFF);
    epc_write(core, VFE(EPC_VFE_IRQ_CLEAR1), 0xFFFFFFFF);
    epc_write(core, VFE(EPC_VFE_IRQ_COMMAND), 1);
    return EPC_OK;
}

static int vfe_on(struct receiver* r)
{
    struct epc_core* core = r->Core;
    int status;
    epc_step_note(core, EPC_S_VFE, 0);
    r->VfeOn = 1;
    status = vfe_reset(core);
    if (status != EPC_OK) return status;
    epc_write(core, VFE(EPC_VFE_IRQ_MASK0), EPC_VFE_RDI0_SOF | EPC_VFE_RDI0_UPDATE | (r->Dma ? EPC_VFE_BUS_WRITE : 0));
    epc_write(core, VFE(EPC_VFE_IRQ_MASK1), EPC_VFE_ERRORS1);
    if ((r->Flags & EPC_CAPTURE_CGC) != 0) {
        r->Out->Cgc = epc_read(core, VFE(EPC_VFE_CGC));
        r->CgcSaved = 1;
        epc_write(core, VFE(EPC_VFE_CGC), 3);
    }
    return EPC_OK;
}

static void clear_bus(struct epc_core* core, uint32_t bank0, uint32_t bank1, uint32_t bank2)
{
    epc_write(core, VFE(EPC_BUS_IRQ_CLEAR(0)), bank0);
    epc_write(core, VFE(EPC_BUS_IRQ_CLEAR(1)), bank1);
    epc_write(core, VFE(EPC_BUS_IRQ_CLEAR(2)), bank2);
    epc_write(core, VFE(EPC_BUS_IRQ_COMMAND), 1);
}

// All that is the same for every frame. Nothing here makes the write master write.
static void write_master_prepare(struct receiver* r)
{
    static const struct register_value bus[] = {{EPC_BUS_FRAME_HEADER, 0}, {EPC_BUS_CGC, 0xFFFFF}, {EPC_BUS_TEST, 0}, {EPC_BUS_NO_SYNC, 0xFFFFFF}};
    // Frame based: the write master takes what comes until the end of the frame.
    static const struct register_value master[] = {
        {EPC_WM_BURST, 0xF}, {EPC_WM_WIDTH, 0xFF01}, {EPC_WM_HEIGHT, 0}, {EPC_WM_PACKER, 0}, {EPC_WM_STRIDE, 0xFF01},
        {EPC_WM_HEADER_CFG, 0}, {EPC_WM_OFFSET, 0}, {EPC_WM_DROP_PATTERN, 1}, {EPC_WM_DROP_PERIOD, 0}, {EPC_WM_IRQ_PERIOD, 0}, {EPC_WM_IRQ_PATTERN, 1},
    };
    struct epc_core* core = r->Core;
    uint32_t i;
    epc_step_note(core, EPC_S_WM, r->Out->FrameAddress);
    for (i = 0; i < sizeof(bus) / sizeof(bus[0]); ++i) epc_write(core, VFE(bus[i].Offset), bus[i].Value);
    clear_bus(core, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF);
    epc_write(core, VFE(EPC_BUS_IRQ_MASK(0)), EPC_BUS_ERRORS0);
    epc_write(core, VFE(EPC_BUS_IRQ_MASK(1)), EPC_BUS_WM0_DONE);
    epc_write(core, VFE(EPC_BUS_IRQ_MASK(2)), EPC_BUS_ERRORS2);
    for (i = 0; i < sizeof(master) / sizeof(master[0]); ++i) epc_write(core, VFE(master[i].Offset), master[i].Value);
    // Linux and Windows never write this one. With 0, something wrote 16 bytes to device address 0.
    epc_write(core, VFE(EPC_WM_HEADER_ADDRESS), r->Out->HeaderAddress);
}

// Both ways to memory have power. Which of the two the write master takes is not known.
static int tbu_ready(struct receiver* r)
{
    uint32_t i;
    for (i = 0; i < 2; ++i) {
        r->Out->TbuReady[i] = epc_read(r->Core, epc_vote_table[i].Offset);
        if (!epc_power_on(r->Out->TbuReady[i])) return epc_fail(r->Core, EPC_TBU_OFF, epc_vote_table[i].Offset, r->Out->TbuReady[i]);
    }
    for (i = 0; i < EPC_MMU_CLK_VOTES; ++i) {
        uint32_t value = epc_read(r->Core, epc_mmu_clk_table[i].Offset);
        if ((r->Flags & EPC_CAPTURE_TBU_CLKS) && !epc_mmu_clock_on(value) &&
            !epc_poll(r->Core, epc_mmu_clk_table[i].Offset, EPC_MMU_CLK_NOT_ON, 0, 2000, &value))
            return epc_fail(r->Core, EPC_MMU_CLOCK_OFF, epc_mmu_clk_table[i].Offset, value);
        r->Out->MmuClkReady[i] = value;                 // without a vote of EpiCam they only are reported
    }
    return EPC_OK;
}

static int write_master_arm(struct receiver* r)
{
    struct epc_core* core = r->Core;
    const int status = tbu_ready(r);
    if (status != EPC_OK) return status;
    // Directly before the DMA: does the SMMU still do what the address was made for?
    epc_check_gate(&core->Io, r->Scratch, (int)r->Dma->Translated, &r->Out->GateBefore);
    if (!r->Out->GateBefore.Allowed) return epc_fail(core, EPC_DMA_BLOCKED, EPC_SMMU_PHYS, r->Out->GateBefore.Verdict);
    core->Io.Barrier(core->Io.Context);                 // the patterns are in memory before the hardware may write there
    r->Out->DmaArmed = 1;
    epc_write(core, VFE(EPC_WM_ADDRESS), r->Out->FrameAddress);
    if (r->Flags & EPC_CAPTURE_RING)
        epc_write(core, VFE(EPC_WM_FRAME_INC), epc_raw_pitch(core->Profile) * epc_format_table[core->Profile].Height);
    else epc_write(core, VFE(EPC_WM_FRAME_INC), frame_bytes(core->Profile));
    epc_write(core, VFE(EPC_WM_CFG), EPC_WM_FRAME_BASED);
    core->Io.Barrier(core->Io.Context);
    return EPC_OK;
}

static void qos_on(struct receiver* r)
{
    uint32_t i;
    epc_step_note(r->Core, EPC_S_QOS, 0);
    for (i = 0; i < QOS_COUNT; ++i) r->Qos[i] = epc_read(r->Core, CAMNOC(qos_table[i].Offset));
    r->QosSaved = 1;
    for (i = 0; i < QOS_COUNT; ++i) epc_write(r->Core, CAMNOC(qos_table[i].Offset), qos_table[i].Value);
}

// ---------------------------------------------------------------------------------------
// Polling
// ---------------------------------------------------------------------------------------
static uint32_t since_stream(struct receiver* r) { return (uint32_t)(r->Core->Io.NowUs(r->Core->Io.Context) - r->StreamUs); }

static void seen(struct receiver* r, uint32_t* count, uint32_t* first)
{
    if ((*count)++ == 0) *first = since_stream(r);
}

// Takes and acknowledges everything that is pending.
static void collect(struct receiver* r)
{
    struct epc_core* core = r->Core;
    struct epc_receiver_report* out = r->Out;
    uint32_t phy[EPC_PHY_IRQS], i, any = 0, rx, rdi, vfe0, vfe1, bus[3] = {0, 0, 0};
    const uint32_t before = out->RdiSof;
    core->Silent = 1;
    for (i = 0; i < EPC_PHY_IRQS; ++i) {
        phy[i] = epc_peek(core, phy_at(core, EPC_PHY_IRQ_STATUS(i)));
        out->PhyIrq[i] |= phy[i];
        any |= phy[i];
    }
    if (any != 0) clear_phy_irqs(core, phy);
    rx = epc_peek(core, CSID(EPC_CSID_RX_STATUS));
    rdi = epc_peek(core, CSID(EPC_CSID_RDI_STATUS(0)));
    if (rx != 0) epc_write(core, CSID(EPC_CSID_RX_CLEAR), rx);
    if (rdi != 0) epc_write(core, CSID(EPC_CSID_RDI_CLEAR(0)), rdi);
    if (rx != 0 || rdi != 0) epc_write(core, CSID(EPC_CSID_IRQ_COMMAND), 1);
    vfe0 = epc_peek(core, VFE(EPC_VFE_IRQ_STATUS0));
    vfe1 = epc_peek(core, VFE(EPC_VFE_IRQ_STATUS1));
    if (r->Dma) {
        for (i = 0; i < 3; ++i) bus[i] = epc_peek(core, VFE(EPC_BUS_IRQ_STATUS(i)));
        if (bus[0] != 0 || bus[1] != 0 || bus[2] != 0) clear_bus(core, bus[0], bus[1], bus[2]);
    }
    if (vfe1 != 0) out->Violation = epc_peek(core, VFE(EPC_VFE_VIOLATION));
    if (vfe0 != 0 || vfe1 != 0) {
        epc_write(core, VFE(EPC_VFE_IRQ_CLEAR0), vfe0);
        epc_write(core, VFE(EPC_VFE_IRQ_CLEAR1), vfe1);
        epc_write(core, VFE(EPC_VFE_IRQ_COMMAND), 1);
    }
    core->Silent = 0;
    out->RxIrq |= rx;
    out->RdiIrq |= rdi;
    out->VfeIrq0 |= vfe0;
    out->VfeIrq1 |= vfe1;
    for (i = 0; i < 3; ++i) out->BusIrq[i] |= bus[i];
    if ((rdi & EPC_RDI_IRQ_SOF) != 0) seen(r, &out->RdiSof, &out->FirstRdiSofUs);
    if ((rdi & EPC_RDI_IRQ_EOF) != 0) seen(r, &out->RdiEof, &out->FirstRdiEofUs);
    if ((vfe0 & EPC_VFE_RDI0_SOF) != 0) seen(r, &out->VfeSof, &out->FirstVfeSofUs);
    if ((vfe0 & EPC_VFE_RDI0_UPDATE) != 0) ++out->VfeUpdate;
    if ((bus[1] & EPC_BUS_WM0_DONE) != 0) {
        seen(r, &out->FramesDone, &out->FirstDoneUs);
        out->LastDoneUs = since_stream(r);
        epc_step_note(core, EPC_S_FRAME_DONE, out->FramesDone);
    }
    if (before == 0 && out->RdiSof != 0) epc_step_note(core, EPC_S_FIRST_SOF, out->FirstRdiSofUs);
}

static int is_halted(struct receiver* r) { return (epc_peek(r->Core, RDI0(EPC_RDI_STATUS)) & EPC_RDI_HALTED) != 0; }

// Collects until *count is above limit. 0: the time is over or the request was cancelled.
static int wait_count(struct receiver* r, const uint32_t* count, uint32_t limit, uint32_t timeoutUs)
{
    struct epc_io* io = &r->Core->Io;
    const uint64_t start = io->NowUs(io->Context);
    for (;;) {
        const int expired = io->NowUs(io->Context) - start >= timeoutUs;
        collect(r);
        if (*count > limit) return 1;
        if (expired || epc_check(r->Core) != EPC_OK) return 0;
        io->DelayUs(io->Context, RX_POLL_US);
    }
}

static void read_measurements(struct receiver* r)
{
    struct epc_core* core = r->Core;
    struct epc_receiver_report* out = r->Out;
    uint32_t i;
    out->RdiStatus = epc_read(core, RDI0(EPC_RDI_STATUS));
    for (i = 0; i < 4; ++i) out->RdiMisr[i] = epc_read(core, RDI0(EPC_RDI_MISR(i)));
    for (i = 0; i < 3; ++i) out->Measure[i] = epc_read(core, RDI0(EPC_RDI_MEASURE(i)));
    for (i = 0; i < 4; ++i) out->LaneMisr[i] = epc_read(core, CSID(EPC_CSID_LANE_MISR(i)));
    out->RxPackets = epc_read(core, CSID(EPC_CSID_RX_PACKETS));
    out->RxEcc = epc_read(core, CSID(EPC_CSID_RX_ECC));
    out->RxCrc = epc_read(core, CSID(EPC_CSID_RX_CRC));
    if (!r->Dma) return;
    out->CompError = epc_read(core, VFE(EPC_BUS_COMP_ERROR));
    out->CompOverwrite = epc_read(core, VFE(EPC_BUS_COMP_OVERWRITE));
    for (i = 0; i < 2; ++i) out->WmStatus[i] = epc_read(core, VFE(EPC_WM_STATUS(i)));
}

// ---------------------------------------------------------------------------------------
// Streaming
// ---------------------------------------------------------------------------------------
static int no_frames(struct receiver* r)
{
    struct epc_receiver_report* out = r->Out;
    if (out->RdiSof == 0) return epc_fail(r->Core, EPC_RX_NO_SOF, CSID(EPC_CSID_RX_STATUS), out->RxIrq);
    if (out->RdiEof == 0) return epc_fail(r->Core, EPC_RX_NO_EOF, CSID(EPC_CSID_RDI_STATUS(0)), out->RdiIrq);
    return EPC_OK;
}

static int stream_on(struct receiver* r)
{
    struct epc_core* core = r->Core;
    int status = epc_check(core);
    if (status != EPC_OK) return status;
    epc_write(core, VFE(EPC_VFE_UPDATE), EPC_VFE_UPDATE_RDI0);
    epc_write(core, RDI0(EPC_RDI_CTRL), EPC_RDI_RESUME);
    epc_step_note(core, EPC_S_STREAM_ON, 0);
    r->Out->Streamed = 1;                               // also if the write fails half way
    r->StreamUs = core->Io.NowUs(core->Io.Context);
    return epc_cci_write(core, &r->Out->Sensor, path_of(core)->StreamOn);
}

// Also of a dry run: the write master must stay silent.
static int watch_frames(struct receiver* r)
{
    struct epc_core* core = r->Core;
    struct epc_receiver_report* out = r->Out;
    const uint32_t limit = rx_timeout(core);
    uint32_t i, data = 0;
    int status;
    while (out->RdiEof < 3 || out->VfeSof < 2) {
        const uint32_t gone = since_stream(r);
        if (gone >= limit || !wait_count(r, &out->RdiEof, out->RdiEof, limit - gone)) break;
    }
    status = epc_check(core);
    read_measurements(r);
    if (status == EPC_OK) status = no_frames(r);
    for (i = 0; i < 4; ++i) data |= out->RdiMisr[i];
    for (i = 0; i < 3; ++i) data |= out->Measure[i];
    if (status == EPC_OK && data == 0) status = epc_fail(core, EPC_RX_NO_DATA, RDI0(EPC_RDI_MEASURE(0)), 0);
    if (status == EPC_OK && out->VfeSof == 0) status = epc_fail(core, EPC_RX_NO_VFE, VFE(EPC_VFE_IRQ_STATUS0), out->VfeIrq0);
    return status;
}

static int bus_error(const struct epc_receiver_report* out)
{
    return (out->BusIrq[0] & EPC_BUS_ERRORS0) != 0 || (out->BusIrq[2] & EPC_BUS_ERRORS2) != 0 || (out->VfeIrq1 & EPC_VFE_ERRORS1) != 0;
}

// arm-dry: the write master runs and gets nothing. Neither a frame nor an error may show up.
static int watch_armed(struct receiver* r)
{
    struct epc_core* core = r->Core;
    struct epc_receiver_report* out = r->Out;
    epc_step_note(core, EPC_S_ARMED, 0);
    r->StreamUs = core->Io.NowUs(core->Io.Context);
    epc_delay(core, 5000);
    collect(r);
    read_measurements(r);
    epc_check_gate(&core->Io, r->Scratch, (int)r->Dma->Translated, &out->GateArmed);
    if (out->FramesDone != 0 || bus_error(out)) return epc_fail(core, EPC_DMA_ERROR, VFE(EPC_VFE_IRQ_STATUS1), out->VfeIrq1 | out->BusIrq[0] | out->BusIrq[1] | out->BusIrq[2]);
    if (!out->GateArmed.Allowed) return epc_fail(core, EPC_DMA_BLOCKED, EPC_SMMU_PHYS, out->GateArmed.Verdict);
    return epc_check(core);
}

static int dma_timeout(struct receiver* r)
{
    int status = epc_check(r->Core);
    if (status == EPC_OK) status = no_frames(r);
    if (status == EPC_OK) status = epc_fail(r->Core, EPC_DMA_TIMEOUT, VFE(EPC_BUS_IRQ_STATUS(1)), r->Out->FramesDone);
    return status;
}

#include "epicam_ring.c"

// Lets the first frames pass. The halt is ordered while the last frame runs: the CSID then stops at its end by itself,
// and nothing can start to overwrite it.
static int take_frames(struct receiver* r, uint32_t skip)
{
    struct epc_core* core = r->Core;
    struct epc_receiver_report* out = r->Out;
    uint64_t start;
    uint32_t done, sof = 0;                             // with skip 0 the very first frame counts, whenever it is noticed
    while (out->FramesDone < skip) {
        if (!wait_count(r, &out->FramesDone, out->FramesDone, frame_timeout(core))) return dma_timeout(r);
        epc_write(core, VFE(EPC_WM_ADDRESS), out->FrameAddress);
        epc_write(core, VFE(EPC_VFE_UPDATE), EPC_VFE_UPDATE_RDI0);
        sof = out->RdiSof;
    }
    done = out->FramesDone;                             // before the wait: start and end of a frame may be noticed together
    if (!wait_count(r, &out->RdiSof, sof, frame_timeout(core))) return dma_timeout(r);
    epc_step_note(core, EPC_S_HALT, out->RdiSof);
    epc_write(core, RDI0(EPC_RDI_CTRL), EPC_RDI_HALT_FRAME);
    start = core->Io.NowUs(core->Io.Context);
    while (!is_halted(r) || out->FramesDone == done) {
        if (core->Io.NowUs(core->Io.Context) - start >= frame_timeout(core)) return dma_timeout(r);
        collect(r);
        if (epc_check(core) != EPC_OK) return EPC_CANCELLED;
        core->Io.DelayUs(core->Io.Context, RX_POLL_US);
    }
    out->Halted = 1;
    epc_delay(core, 2000);                              // the report of the very last frame
    collect(r);
    read_measurements(r);
    if (bus_error(out)) return epc_fail(core, EPC_DMA_ERROR, VFE(EPC_VFE_IRQ_STATUS1), out->VfeIrq1 | out->BusIrq[0] | out->BusIrq[2]);
    if ((out->RdiIrq & EPC_RDI_IRQ_OVERFLOW) != 0) return epc_fail(core, EPC_DMA_ERROR, CSID(EPC_CSID_RDI_STATUS(0)), out->RdiIrq);
    return EPC_OK;
}

// ---------------------------------------------------------------------------------------
// Way down. Never asks whether the request was cancelled.
// ---------------------------------------------------------------------------------------
static void receiver_off(struct receiver* r)
{
    struct epc_core* core = r->Core;
    struct epc_receiver_report* out = r->Out;
    uint32_t i, last;
    epc_step_note(core, EPC_S_RECEIVER_OFF, 0);
    if (out->Streamed) {
        epc_step_note(core, EPC_S_STREAM_OFF, 0);
        (void)epc_cci_write(core, &out->Sensor, path_of(core)->StreamOff);
    }
    if (r->CsidOn && !out->Halted) {
        epc_write(core, RDI0(EPC_RDI_CTRL), EPC_RDI_HALT_FRAME);
        out->Halted = (uint32_t)epc_poll(core, RDI0(EPC_RDI_STATUS), EPC_RDI_HALTED, EPC_RDI_HALTED, HALT_US, &last);
        if (!out->Halted) {
            epc_write(core, RDI0(EPC_RDI_CTRL), EPC_RDI_HALT_NOW);
            out->Halted = (uint32_t)epc_poll(core, RDI0(EPC_RDI_STATUS), EPC_RDI_HALTED, EPC_RDI_HALTED, HALT_US, &last);
        }
    }
    if (out->DmaArmed) {
        epc_delay(core, 5000);                          // what is still under way arrives
        epc_write(core, VFE(EPC_WM_CFG), 0);
    }
    if (r->CsidOn) {
        epc_write(core, CSID(EPC_CSID_RX_MASK), 0);
        epc_write(core, CSID(EPC_CSID_RX_CFG0), 0);
        epc_write(core, CSID(EPC_CSID_RX_CFG1), 0);
    }
    if (r->VfeOn) {
        out->VfeResetDone = vfe_reset(core) == EPC_OK;
        epc_write(core, VFE(EPC_VFE_IRQ_MASK0), 0);
        epc_write(core, VFE(EPC_VFE_IRQ_MASK1), 0);
        if (r->CgcSaved) epc_write(core, VFE(EPC_VFE_CGC), out->Cgc);
    }
    if (r->CsidOn) out->CsidResetDone = csid_reset(core) == EPC_OK;
    if (r->PhyOn) write_phy(core, epc_phy_reset, 5);
    out->Quiet = !out->DmaArmed || (out->VfeResetDone && (out->Halted || out->CsidResetDone));
    if (!out->Quiet) (void)epc_fail(core, EPC_NOT_QUIET, VFE(EPC_VFE_IRQ_STATUS0), epc_peek(core, VFE(EPC_VFE_IRQ_STATUS0)));
    for (i = 0; i < QOS_COUNT && r->QosSaved; ++i) epc_write(core, CAMNOC(qos_table[i].Offset), r->Qos[i]);
}

// The reference of the PHYs is shared with display and UFS: switched on if need be, never off.
static void refgen_on(struct epc_core* core, struct epc_receiver_report* out)
{
    out->RefgenBefore = epc_read(core, EPC_REFGEN_CTRL5);
    if (!(out->RefgenBefore & 1)) {
        epc_step_note(core, EPC_S_REFGEN, out->RefgenBefore);
        epc_update(core, EPC_REFGEN_CTRL5, 1, 1);
        epc_delay(core, 5);
    }
    out->RefgenReady = epc_read(core, EPC_REFGEN_CTRL5);
}

static int read_version(struct epc_core* core, uint32_t address, uint32_t* version)
{
    *version = epc_read(core, address);
    if (*version == 0 || *version == 0xFFFFFFFF) return epc_fail(core, EPC_BLOCK_SILENT, address, *version);
    return EPC_OK;
}

static int integrate(struct receiver*, const struct epc_isp_state*);

static int receiver_start(struct epc_live* stream, struct epc_core* core, const struct epc_capture_request* request, const struct epc_dma* dma, struct epc_smmu* scratch, struct epc_receiver_report* out)
{
    const struct epc_sensor_info* sensor = &epc_sensor_table[core->Sensor];
    struct receiver r = {0};
    struct epc_block block = {0};
    const int dry = core->Mode == EPC_MODE_DRY, arm = core->Mode == EPC_MODE_ARM, translated = dma && dma->Translated;
    int cciUsed = 0, sensorTouched = 0, status;
    uint32_t i;
    r.Core = core;
    r.Out = out;
    r.Dma = dma;
    r.Scratch = scratch;
    r.Flags = request ? request->Flags : 0;
    epc_check_gate(&core->Io, scratch, translated, &out->GateBefore);
    status = epc_check(core);
    for (i = 0; i < 2 && dma; ++i) out->TbuBefore[i] = epc_read(core, epc_vote_table[i].Offset);
    for (i = 0; i < EPC_MMU_CLK_VOTES && dma; ++i) out->MmuClkBefore[i] = epc_read(core, epc_mmu_clk_table[i].Offset);
    if (status == EPC_OK && dma && !dry && !(r.Flags & EPC_CAPTURE_TBU)) status = tbu_ready(&r);        // before anything is touched
    if (status == EPC_OK && dma && !dry && !out->GateBefore.Allowed) status = epc_fail(core, EPC_DMA_BLOCKED, EPC_SMMU_PHYS, out->GateBefore.Verdict);
    if (status == EPC_OK && dma) {
        if (r.Flags & EPC_CAPTURE_RING) ring_prepare(core, dma->Base);
        else epc_buffer_prepare(dma->Base, &core->Layout);
        core->Io.SyncBuffer(core->Io.Context, 0);
    }
    if (status == EPC_OK) status = epc_pins_check(core);
    if (status == EPC_OK) status = epc_gcc_up(core);
    if (status == EPC_OK) status = epc_clocks_up(core, 1u << sensor->Cci, 1u << (sensor->MclkRcg - EPC_RCG_MCLK0));
    if (status == EPC_OK && (r.Flags & EPC_CAPTURE_IFE0) != 0) {
        out->Ife0Before = epc_read(core, EPC_CC(EPC_CC_IFE0_GDSC));
        status = epc_ife0_on(core);
        out->Ife0Ready = epc_read(core, EPC_CC(EPC_CC_IFE0_GDSC));
    }
    if (status == EPC_OK) status = epc_receiver_clocks_up(core);
    if (status == EPC_OK) status = epc_read_block(core, EPC_CCI_PHYS(sensor->Cci), 1, &block);
    out->Sensor.CciVersion = block.Version[0];
    if (status == EPC_OK) status = read_version(core, VFE(0), &out->VfeVersion);
    if (status == EPC_OK) status = read_version(core, VFE(EPC_BUS_VERSION), &out->BusVersion);
    if (status == EPC_OK) status = read_version(core, CSID(0), &out->CsidVersion);
    if (status == EPC_OK) {
        refgen_on(core, out);
        if ((r.Flags & EPC_CAPTURE_QOS) != 0) qos_on(&r);
        sensorTouched = 1;
        status = epc_sensor_up(core, &out->Sensor, &cciUsed);
    }
    if (status == EPC_OK) status = epc_cci_read_id(core, &out->Sensor);
    if (status == EPC_OK) status = set_mode(&r, request, stream->Still);
    if (status == EPC_OK && stream->Continuous) status = integrate(&r,&stream->Isp);
    if (status == EPC_OK && stream->Still) status = integrate(&r,&stream->Isp);
    if (status == EPC_OK && (r.Flags & EPC_FOCUS_FLAGS)) status = af_start(core, request, out);
    if (status == EPC_OK && stream->Still) epc_delay(core,20000);
    if (status == EPC_OK) phy_on(&r);
    if (status == EPC_OK) status = csid_on(&r);
    if (status == EPC_OK) status = vfe_on(&r);
    if (status == EPC_OK && (r.Flags & EPC_CAPTURE_TBU) != 0) {
        epc_step_note(core, EPC_S_TBU, 0);
        status = epc_tbu_on(core);
    }
    if (status == EPC_OK && (r.Flags & EPC_CAPTURE_TBU_CLKS) != 0) {
        epc_step_note(core, EPC_S_MMU_CLOCKS, 0);
        status = epc_mmu_clocks_on(core);
    }
    if (status == EPC_OK && dma) write_master_prepare(&r);
    if (status == EPC_OK && dma && dry) {
        for (i = 0; i < 2; ++i) out->TbuReady[i] = epc_read(core, epc_vote_table[i].Offset);
        for (i = 0; i < EPC_MMU_CLK_VOTES; ++i) out->MmuClkReady[i] = epc_read(core, epc_mmu_clk_table[i].Offset);
    }
    if (status == EPC_OK && dma && !dry) status = write_master_arm(&r);
    if (status == EPC_OK && arm) status = watch_armed(&r);
    if (status == EPC_OK && stream->Still && stream->Still->BeforeStream)
        stream->Still->BeforeStream(stream->Still->Context);
    if (status == EPC_OK && !arm) status = stream_on(&r);
    stream->Rx = r;
    stream->SensorTouched = sensorTouched;
    stream->CciUsed = cciUsed;
    return status;
}

void epc_stream_stop(struct epc_live* stream)
{
    struct receiver r = stream->Rx;
    struct epc_core* core = r.Core;
    struct epc_receiver_report* out = r.Out;
    const struct epc_dma* dma = r.Dma;
    const int translated = dma && dma->Translated;
    uint32_t i;
    if (!core) return;
    stream->Rx.Core = 0;
    if (stream->Continuous && out->Streamed) {
        epc_write(core, RDI0(EPC_RDI_CTRL), EPC_RDI_HALT_FRAME);
        out->Halted = (uint32_t)epc_poll(core, RDI0(EPC_RDI_STATUS), EPC_RDI_HALTED, EPC_RDI_HALTED, HALT_US, 0);
        collect(&r);
    }
    if (core->Failure.Status != EPC_OK && out->Streamed && out->RxPackets == 0) read_measurements(&r);
    out->Result = epc_take_failure(core);

    epc_step_note(core, EPC_S_TEARDOWN, core->Owned);
    receiver_off(&r);
    if (r.Flags & EPC_FOCUS_FLAGS) af_stop(core, out);
    if (stream->SensorTouched) epc_sensor_down(core, stream->CciUsed);
    if (out->Quiet) {
        epc_mmu_clocks_off(core);
        epc_tbu_off(core);
        epc_clocks_down(core, 0);
    } else {                                            // to cut the way to memory under a running write master is worse
        epc_step_note(core, EPC_S_PRESERVED, core->Owned);
        out->Preserved = 1;
    }
    for (i = 0; i < 2 && dma; ++i) out->TbuAfter[i] = epc_read(core, epc_vote_table[i].Offset);
    for (i = 0; i < EPC_MMU_CLK_VOTES && dma; ++i) out->MmuClkAfter[i] = epc_read(core, epc_mmu_clk_table[i].Offset);
    epc_check_gate(&core->Io, r.Scratch, translated, &out->GateAfter);
    out->Teardown = epc_take_failure(core);
    if (core->Refused && out->Teardown.Status == EPC_OK) out->Teardown.Status = EPC_WRITE_REFUSED;
    out->DurationUs = (uint32_t)(core->Io.NowUs(core->Io.Context) - core->StartUs);
    if (stream->Continuous && out->Quiet && out->DmaArmed) {
        core->Io.SyncBuffer(core->Io.Context, 1);
        ring_check(core, dma->Base, out);
        if (out->Frame.HeadBad || out->Frame.TailBad) out->Teardown.Status = EPC_GUARD_BROKEN;
        if (!out->GateAfter.Allowed) out->Teardown.Status = EPC_DMA_ERROR;
    }
}

static void run(const struct epc_still* still, struct epc_core* core, const struct epc_capture_request* request, const struct epc_dma* dma, struct epc_smmu* scratch, struct epc_receiver_report* out)
{
    struct epc_live stream = {0};
    stream.Still = still;
    if (still) {
        stream.Isp = still->Isp;
        stream.Isp.Gain = epc_gain_code(request->Sensor,still->GainQ8);
    }
    int status = receiver_start(&stream, core, request, dma, scratch, out);
    struct receiver r = stream.Rx;
    const int dry = core->Mode == EPC_MODE_DRY, arm = core->Mode == EPC_MODE_ARM;
    if (status == EPC_OK && (r.Flags & EPC_CAPTURE_RING)) status = take_ring(&r);
    else if (status == EPC_OK && !arm) status = dma && !dry ? take_frames(&r, request->Skip) : watch_frames(&r);
    stream.Rx = r;
    epc_stream_stop(&stream);
}

#include "epicam_3a.c"
#include "epicam_stream.c"

void epc_run_receiver_check(struct epc_core* core, const struct epc_io* io, uint32_t sensor, uint32_t mode, struct epc_smmu* scratch, struct epc_receiver_report* out)
{
    const uint32_t profile = epc_profile_of(sensor, mode);
    out->Version = EPC_VERSION;
    out->Camera = sensor;
    out->Profile = profile;
    if (profile == EPC_PROFILE_COUNT) {
        out->Result.Status = EPC_BAD_REQUEST;
        return;
    }
    epc_begin(core, io, EPC_MODE_RECEIVER, sensor, 0, &out->Trace);
    core->Profile = profile;
    run(0, core, 0, 0, scratch, out);
}

int epc_capture_request_ok(const struct epc_capture_request* q)
{
    const uint32_t profile = epc_profile_of(q->Sensor, q->Mode);
    const struct epc_format* format = profile < EPC_PROFILE_COUNT ? &epc_format_table[profile] : 0;
    const uint32_t af = q->Flags & EPC_FOCUS_FLAGS;
    if (!format || !epc_capture_request_fits(q)) return 0;
    if (af && (q->Sensor == EPC_FRONT || af == EPC_FOCUS_FLAGS || (q->Flags & (EPC_CAPTURE_DRY | EPC_CAPTURE_ARM)) ||
               !(q->Flags & EPC_CAPTURE_SMMU) || q->Focus > (af == EPC_CAPTURE_DAC ? 65535u : 1000u))) return 0;
    if (q->Flags & EPC_CAPTURE_RING) {
        if ((q->Flags & EPC_RING_PATH) != EPC_RING_PATH || (q->Flags & (EPC_CAPTURE_DRY | EPC_CAPTURE_ARM)) ||
            q->Skip || !q->Frames || q->Frames > EPC_RING_MAX || q->Rotate > 270 || q->Rotate % 90) return 0;
    } else if (q->Frames || q->Rotate || (q->Flags & EPC_CAPTURE_ISP)) return 0;
    return q->Skip <= EPC_SKIP_MAX && (q->Flags & ~EPC_CAPTURE_FLAGS) == 0 && (q->Flags & (EPC_CAPTURE_DRY | EPC_CAPTURE_ARM)) != (EPC_CAPTURE_DRY | EPC_CAPTURE_ARM) &&
           (!(q->Flags & EPC_CAPTURE_EXPOSURE) || (q->Exposure >= 1 && q->Exposure <= format->ExposureMax)) && (!(q->Flags & EPC_CAPTURE_GAIN) || (q->Gain >= format->GainMin && q->Gain <= format->GainMax));
}

// The caller may free the buffer only if Quiet is set.
static void run_capture(const struct epc_still* still, struct epc_core* core, const struct epc_io* io, const struct epc_capture_request* request, const struct epc_dma* dma, struct epc_smmu* scratch,
                     struct epc_receiver_report* out)
{
    const int dry = (request->Flags & EPC_CAPTURE_DRY) != 0, arm = (request->Flags & EPC_CAPTURE_ARM) != 0;
    struct epc_layout layout;
    uint32_t profile;
    out->Version = EPC_VERSION;
    out->Capture = 1;
    out->Flags = request->Flags;
    out->Camera = request->Sensor;
    out->Quiet = 1;
    if (!epc_capture_request_ok(request)) {
        out->Result.Status = EPC_BAD_REQUEST;
        return;
    }
    profile = epc_profile_of(request->Sensor, request->Mode);
    out->Profile = profile;
    epc_layout_of(profile, (request->Flags & EPC_CAPTURE_RING) != 0, &layout);
    if (dma->Address % EPC_PAGE != 0 || dma->Address > 0xFFFFFFFFu - layout.Size || (dma->Translated != 0) != ((request->Flags & EPC_CAPTURE_SMMU) != 0)) {
        out->Result.Status = EPC_BUFFER_BAD;
        return;
    }
    if ((request->Flags & EPC_CAPTURE_RING) || profile >= EPC_SENSOR_COUNT) {
        if (!dma->Base || dma->Address != 0x00100000u || dma->Capacity < layout.Size || !dma->SyncSlot) {
            out->Result.Status = EPC_BUFFER_BAD;
            return;
        }
        out->Ring.Requested = request->Frames;
    }
    out->HeaderAddress = dma->Address;
    out->FrameAddress = dma->Address + EPC_FRAME_OFFSET;
    epc_begin(core, io, dry ? EPC_MODE_DRY : arm ? EPC_MODE_ARM : EPC_MODE_CAPTURE, request->Sensor, request->Flags, &out->Trace);
    core->Profile = profile;
    core->Layout = layout;
    run(still, core, request, dma, scratch, out);
    if (!out->Quiet || (!out->DmaArmed && (!dry || out->Result.Status != EPC_OK))) return;

    io->SyncBuffer(io->Context, 1);
    if (request->Flags & EPC_CAPTURE_RING) ring_check(core, dma->Base, out);
    else epc_buffer_check(dma->Base, &core->Layout, frame_bytes(core->Profile), &out->Frame);
    if (out->Frame.HeadBad != 0 || out->Frame.TailBad != 0) (void)epc_fail(core, EPC_GUARD_BROKEN, out->Frame.FirstBad, out->Frame.HeadBad + out->Frame.TailBad);
    else if ((request->Flags & EPC_CAPTURE_RING) && !out->GateAfter.Allowed)
        (void)epc_fail(core, EPC_DMA_ERROR, EPC_SMMU_PHYS, out->GateAfter.Verdict);
    else if (out->GateAfter.Bank.Gfsr != 0 || (out->GateAfter.Bank.Fsr & ~out->GateBefore.Bank.Fsr & EPC_CB_FAULTS) != 0)
        (void)epc_fail(core, EPC_DMA_ERROR, EPC_SMMU_PHYS + EPC_SMMU_GFSR, out->GateAfter.Bank.Gfsr | out->GateAfter.Bank.Fsr);
    else if ((dry || arm) && out->Frame.HeaderChanged != 0)
        (void)epc_fail(core, EPC_GUARD_BROKEN, out->Frame.HeaderFirst, out->Frame.HeaderChanged);
    else if ((dry || arm) && out->Frame.WrittenEnd != 0)         // nobody was allowed to write
        (void)epc_fail(core, EPC_GUARD_BROKEN, EPC_FRAME_OFFSET, out->Frame.WrittenEnd);
    else if (!(request->Flags & EPC_CAPTURE_RING) && !dry && !arm && (out->Frame.Constant || out->Frame.WrittenEnd < frame_bytes(profile)))
        (void)epc_fail(core, EPC_FRAME_EMPTY, EPC_FRAME_OFFSET + out->Frame.WrittenEnd, out->Frame.UntouchedWords);
    if (out->Result.Status == EPC_OK) out->Result = epc_take_failure(core);
    out->FrameValid = !dry && !arm && out->Result.Status == EPC_OK;
}


void epc_run_capture(struct epc_core* core, const struct epc_io* io, const struct epc_capture_request* request,
                     const struct epc_dma* dma, struct epc_smmu* scratch, struct epc_receiver_report* out)
{
    run_capture(0,core,io,request,dma,scratch,out);
}

void epc_run_still(struct epc_core* core, const struct epc_io* io, uint32_t sensor, const struct epc_still* still,
                   const struct epc_dma* dma, struct epc_smmu* scratch, struct epc_receiver_report* out)
{
    // Mode selector 1 = stock 0. Exposure is integrated under hold before
    // stream-on, outside the legacy IOCTL gain-code range. Skip one frame.
    struct epc_capture_request q = {1,EPC_RING_PATH | EPC_CAPTURE_DAC,0,0,sensor,still->Dac,0,0,1};
    if ((sensor != EPC_WIDE && sensor != EPC_UW) || !still->Isp.Lines ||
        still->Isp.Lines > epc_format_table[epc_profile_of(sensor,1)].ExposureMax) {
        out->Result.Status = EPC_BAD_REQUEST;
        return;
    }
    run_capture(still,core,io,&q,dma,scratch,out);
}
