// SPDX-License-Identifier: MIT
//
// Register access of the core: list of what may be written, trace, polling, first failure.
#include "epicam_internal.h"

static int in_list(const uint32_t* list, uint32_t count, uint32_t value)
{
    uint32_t i;
    for (i = 0; i < count; ++i)
        if (list[i] == value) return 1;
    return 0;
}
#define IN_LIST(list, value) in_list(list, sizeof(list) / sizeof((list)[0]), value)

static int may_write_camcc(uint32_t offset, uint32_t rcgs, uint32_t branches, uint32_t sensor)
{
    static const uint32_t pll0[] = {EPC_PLL_MODE, EPC_PLL_L, EPC_LUCID_CAL_L, EPC_PLL_USER, EPC_LUCID_USER_U, EPC_LUCID_CONFIG,
                                    EPC_LUCID_CONFIG_U, EPC_LUCID_CONFIG_U1, EPC_LUCID_OPMODE, EPC_LUCID_ALPHA};
    static const uint32_t pll2[] = {EPC_PLL_MODE, EPC_PLL_L, EPC_ZONDA_ALPHA, EPC_PLL_USER, EPC_ZONDA_CONFIG, EPC_ZONDA_CONFIG_U,
                                    EPC_ZONDA_CONFIG_U1, EPC_ZONDA_OPMODE};
    uint32_t i;
    if (offset < 0x1000) return IN_LIST(pll0, offset - EPC_CC_PLL0);
    if (offset >= EPC_CC_PLL2 && offset < EPC_CC_PLL2 + 0x1000) return IN_LIST(pll2, offset - EPC_CC_PLL2);
    if (offset == EPC_CC_GDSC || offset == EPC_CC_GDSC_CLK) return 1;
    for (i = 0; i < branches; ++i)
        if (offset == epc_branch_table[i].Offset && epc_branch_used(sensor, i)) return 1;
    for (i = 0; i < rcgs; ++i) {
        const struct epc_rcg* rcg = &epc_rcg_table[i];
        if (epc_rcg_used(sensor, i) && offset >= rcg->Offset && offset <= rcg->Offset + (rcg->N ? EPC_RCG_D : EPC_RCG_CFG) && offset % 4 == 0) return 1;
    }
    return 0;
}

// Queue 0, which takes I2C writes, is only open for the receiver check and the capture.
static int may_write_cci(uint32_t offset, uint32_t master, int queue0)
{
    static const uint32_t common[] = {EPC_CCI_RESET, EPC_CCI_START, EPC_CCI_HALT, EPC_CCI_IRQ_APPLY, EPC_CCI_IRQ_MASK0, EPC_CCI_IRQ_CLEAR0,
                                      EPC_CCI_IRQ_MASK1, EPC_CCI_IRQ_CLEAR1};
    static const uint32_t timing[] = {EPC_CCI_M_SCL, EPC_CCI_M_SDA0, EPC_CCI_M_SDA1, EPC_CCI_M_SDA2, EPC_CCI_M_MISC, EPC_CCI_M_THRESHOLD};
    return IN_LIST(common, offset) || IN_LIST(timing, offset - EPC_CCI_MASTER(master)) ||
           offset == EPC_CCI_QUEUE(master, 1) + EPC_CCI_Q_EXEC || offset == EPC_CCI_QUEUE(master, 1) + EPC_CCI_Q_LOAD ||
           (queue0 && (offset == EPC_CCI_QUEUE(master, 0) + EPC_CCI_Q_EXEC || offset == EPC_CCI_QUEUE(master, 0) + EPC_CCI_Q_LOAD));
}

int epc_may_write(enum epc_mode mode, uint32_t sensor, uint32_t flags, uint32_t address)
{
    const struct epc_sensor_info* info;
    const int receiver = mode == EPC_MODE_RECEIVER || mode == EPC_MODE_DRY || mode == EPC_MODE_CAPTURE || mode == EPC_MODE_ARM;
    uint32_t role;
    if (mode == EPC_MODE_TBU) return address == EPC_VOTE_HF0 || address == EPC_VOTE_HF1;
    if (mode != EPC_MODE_CLOCK && mode != EPC_MODE_PROBE && !receiver) return 0;
    if (receiver && sensor >= EPC_SENSOR_COUNT) return 0;
    if (receiver && epc_receiver_may_write(mode, sensor, flags, address)) return 1;
    if (address == EPC_GCC_CAMERA_AHB || address == EPC_GCC_CAMERA_XO) return 1;
    if (address >= EPC_CAMCC_PHYS && address < EPC_CAMCC_PHYS + EPC_CAMCC_SIZE)
        return may_write_camcc(address - EPC_CAMCC_PHYS, receiver ? EPC_RCG_COUNT : EPC_RCG_STAGE2A, receiver ? EPC_BR_COUNT : EPC_BR_STAGE2A, sensor);
    if ((mode != EPC_MODE_PROBE && !receiver) || sensor >= EPC_SENSOR_COUNT) return 0;
    info = &epc_sensor_table[sensor];
    if (mode == EPC_MODE_CAPTURE && sensor != EPC_FRONT && (flags & EPC_FOCUS_FLAGS)) {
        const uint32_t vaf = g_cam_active_soc_profile->Sensors[sensor].VcmVafGpio;
        if (address == EPC_TLMM_CTL(vaf) || address == EPC_TLMM_IO(vaf)) return 1;
    }
    if (address >= EPC_CCI_PHYS(info->Cci) && address < EPC_CCI_PHYS(info->Cci) + EPC_PAGE)
        return may_write_cci(address - EPC_CCI_PHYS(info->Cci), info->Master, receiver);
    for (role = 0; role < EPC_ROLE_COUNT; ++role) {
        if (info->Gpio[role] == EPC_NO_GPIO || (role == EPC_ROLE_VAF && !(flags & EPC_FLAG_UW_VAF71))) continue;
        if (address == EPC_TLMM_CTL(info->Gpio[role]) || address == EPC_TLMM_IO(info->Gpio[role])) return 1;
    }
    return 0;
}

void epc_begin(struct epc_core* core, const struct epc_io* io, enum epc_mode mode, uint32_t sensor, uint32_t flags, struct epc_trace* trace)
{
    static const struct epc_core empty = {0};
    *core = empty;
    core->Io = *io;
    core->Mode = mode;
    core->Sensor = sensor;
    core->Flags = flags;
    core->Profile = sensor;
    core->Trace = trace;
    if (trace) trace->Count = 0;
    core->StartUs = io->NowUs(io->Context);
}

void epc_note(struct epc_core* core, uint32_t op, uint32_t address, uint32_t value)
{
    struct epc_trace* trace = core->Trace;
    if (!trace || (core->Silent && op != EPC_T_STEP && op != EPC_T_SENSOR)) return;
    if (trace->Count < EPC_TRACE_MAX) {
        struct epc_trace_entry* entry = &trace->Entry[trace->Count];
        entry->TimeUs = (uint32_t)(core->Io.NowUs(core->Io.Context) - core->StartUs);
        entry->Op = op;
        entry->Address = address;
        entry->Value = value;
    }
    ++trace->Count;
}

void epc_step_note(struct epc_core* core, enum epc_step step, uint32_t value) { epc_note(core, EPC_T_STEP, (uint32_t)step, value); }

uint32_t epc_peek(struct epc_core* core, uint32_t address) { return core->Io.Read(core->Io.Context, address); }

uint32_t epc_read(struct epc_core* core, uint32_t address)
{
    const uint32_t value = epc_peek(core, address);
    epc_note(core, EPC_T_READ, address, value);
    return value;
}

void epc_write(struct epc_core* core, uint32_t address, uint32_t value)
{
    // arm-dry: nothing may reach the write master, so its input is never opened
    const int opens = core->Mode == EPC_MODE_ARM && address == EPC_CSID_PHYS + EPC_CSID_RDI(0) + EPC_RDI_CTRL && value == EPC_RDI_RESUME;
    if (opens || !epc_may_write(core->Mode, core->Sensor, core->Flags, address)) {
        if (!core->Refused) core->Refused = address;
        return;
    }
    core->Io.Write(core->Io.Context, address, value);
    epc_note(core, EPC_T_WRITE, address, value);
}

void epc_update(struct epc_core* core, uint32_t address, uint32_t mask, uint32_t value)
{
    epc_write(core, address, (epc_peek(core, address) & ~mask) | (value & mask));
}

void epc_delay(struct epc_core* core, uint32_t us)
{
    core->Io.DelayUs(core->Io.Context, us);
    epc_note(core, EPC_T_DELAY, 0, us);
}

// Always looks once more after the time is over, because the thread may have been away in between.
int epc_poll(struct epc_core* core, uint32_t address, uint32_t mask, uint32_t want, uint32_t timeoutUs, uint32_t* last)
{
    const uint64_t start = core->Io.NowUs(core->Io.Context);
    for (;;) {
        const int expired = core->Io.NowUs(core->Io.Context) - start >= timeoutUs;
        const uint32_t value = epc_peek(core, address);
        const int found = (value & mask) == want;
        if (found || expired) {
            if (last) *last = value;
            epc_note(core, found ? EPC_T_POLL_OK : EPC_T_POLL_TIMEOUT, address, value);
            return found;
        }
        core->Io.DelayUs(core->Io.Context, timeoutUs > 1000 ? 10 : 1);
    }
}

int epc_fail(struct epc_core* core, enum epc_status status, uint32_t address, uint32_t value)
{
    if (core->Failure.Status == EPC_OK) {
        core->Failure.Status = (uint32_t)status;
        core->Failure.Address = address;
        core->Failure.Value = value;
    }
    epc_step_note(core, EPC_S_FAILED, (uint32_t)status);
    return (int)status;
}

int epc_check(struct epc_core* core)
{
    if (core->Refused) return epc_fail(core, EPC_WRITE_REFUSED, core->Refused, 0);
    if (core->Io.Cancelled(core->Io.Context)) return epc_fail(core, EPC_CANCELLED, 0, 0);
    return EPC_OK;
}

struct epc_failure epc_take_failure(struct epc_core* core)
{
    const struct epc_failure failure = core->Failure;
    core->Failure.Status = EPC_OK;
    core->Failure.Address = 0;
    core->Failure.Value = 0;
    return failure;
}
