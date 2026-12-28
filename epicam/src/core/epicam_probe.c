// SPDX-License-Identifier: MIT
//
// epicam probe: one sensor gets power, its clock and one two-byte read. Whatever happens in between, the way down is
// always walked to the end. No register of a sensor is written.
#include "epicam_internal.h"

#define CYCLE_PAUSE_US 10000u                           // lets the supplies of the last cycle run empty

static int power_up(struct epc_core* core)
{
    const struct epc_sensor_info* sensor = &epc_sensor_table[core->Sensor];
    uint32_t i;
    epc_step_note(core, EPC_S_POWER_UP, core->Sensor);
    for (i = 0; i < sensor->UpCount; ++i) {
        const struct epc_power_step* step = &sensor->Up[i];
        int status = epc_check(core);
        if (status != EPC_OK) return status;
        if (step->Role == EPC_ROLE_VAF && !(core->Flags & EPC_FLAG_UW_VAF71)) {
            epc_step_note(core, EPC_S_VAF_SKIPPED, sensor->Gpio[EPC_ROLE_VAF]);
            continue;
        }
        if (step->Role == EPC_ROLE_MCLK) {
            status = epc_branch_on(core, sensor->MclkBranch);
            if (status != EPC_OK) return status;
        } else {
            epc_pin_drive(core, step->Role, step->On);
        }
        if (step->DelayMs != 0) epc_delay(core, step->DelayMs * 1000u);
    }
    return epc_check(core);
}

// Steps that never happened on the way up are left out.
static void power_down(struct epc_core* core)
{
    const struct epc_sensor_info* sensor = &epc_sensor_table[core->Sensor];
    uint32_t i;
    epc_step_note(core, EPC_S_POWER_DOWN, core->Sensor);
    for (i = 0; i < sensor->DownCount; ++i) {
        const struct epc_power_step* step = &sensor->Down[i];
        if (step->Role == EPC_ROLE_MCLK) {
            if (!(core->OwnedBranch & 1u << sensor->MclkBranch)) continue;
            epc_branch_off(core, sensor->MclkBranch);
        } else {
            if (!core->Pin[step->Role].Taken) continue;
            epc_pin_drive(core, step->Role, step->On);
        }
        if (step->DelayMs != 0) epc_delay(core, step->DelayMs * 1000u);
    }
}

enum pin_moment { PIN_BEFORE, PIN_ON, PIN_AFTER };
static void snapshot_pins(struct epc_core* core, struct epc_probe_report* out, enum pin_moment moment)
{
    uint32_t role, n = 0;
    for (role = 0; role < EPC_ROLE_COUNT; ++role) {
        const uint32_t gpio = epc_sensor_table[core->Sensor].Gpio[role];
        struct epc_pin* pin = &out->Pin[n];
        uint32_t ctl, value;
        if (gpio == EPC_NO_GPIO) continue;
        ++n;
        ctl = epc_peek(core, EPC_TLMM_CTL(gpio));
        value = epc_peek(core, EPC_TLMM_IO(gpio));
        pin->Gpio = gpio;
        pin->Role = role;
        if (moment == PIN_BEFORE) { pin->BeforeCtl = ctl; pin->BeforeIo = value; }
        else if (moment == PIN_ON) { pin->OnCtl = ctl; pin->OnIo = value; }
        else { pin->AfterCtl = ctl; pin->AfterIo = value; }
    }
    out->PinCount = n;
}

static uint32_t held_pins(const struct epc_core* core)
{
    uint32_t role, n = 0, held = 0;
    for (role = 0; role < EPC_ROLE_COUNT; ++role) {
        if (epc_sensor_table[core->Sensor].Gpio[role] == EPC_NO_GPIO) continue;
        if (core->Pin[role].Held) held |= 1u << n;
        ++n;
    }
    return held;
}

int epc_sensor_up(struct epc_core* core, struct epc_cycle* cycle, int* cciUsed)
{
    int status;
    epc_pin_function(core, EPC_ROLE_MCLK, EPC_PULL_NONE);
    status = power_up(core);
    if (status != EPC_OK) return status;
    epc_pin_function(core, EPC_ROLE_SDA, EPC_PULL_UP);
    epc_pin_function(core, EPC_ROLE_SCL, EPC_PULL_UP);
    *cciUsed = 1;
    return epc_cci_init(core, cycle);
}

void epc_sensor_down(struct epc_core* core, int cciUsed)
{
    uint32_t role;
    if (cciUsed) epc_cci_shutdown(core);
    epc_pin_restore(core, EPC_ROLE_SCL);                // no pull-up into a sensor without power
    epc_pin_restore(core, EPC_ROLE_SDA);
    power_down(core);
    epc_step_note(core, EPC_S_PINS_RESTORE, 0);
    for (role = EPC_ROLE_COUNT; role-- > 0;) epc_pin_restore(core, role);
}

static void run_cycle(struct epc_core* core, struct epc_probe_report* out, struct epc_cycle* cycle, int traced)
{
    const struct epc_sensor_info* sensor = &epc_sensor_table[core->Sensor];
    struct epc_block block = {0};
    int cciUsed = 0;
    int status = epc_pins_check(core);
    if (traced) snapshot_pins(core, out, PIN_BEFORE);
    if (status == EPC_OK) status = epc_gcc_up(core);
    if (status == EPC_OK) status = epc_clocks_up(core, 1u << sensor->Cci, 1u << (sensor->MclkRcg - EPC_RCG_MCLK0));
    if (status == EPC_OK) status = epc_read_block(core, EPC_CCI_PHYS(sensor->Cci), 1, &block);
    cycle->CciVersion = block.Version[0];
    if (status == EPC_OK) status = epc_sensor_up(core, cycle, &cciUsed);
    if (traced) snapshot_pins(core, out, PIN_ON);
    if (status == EPC_OK) (void)epc_cci_read_id(core, cycle);
    cycle->Result = epc_take_failure(core);

    epc_step_note(core, EPC_S_TEARDOWN, core->Owned);
    cycle->HeldPins = held_pins(core);
    epc_sensor_down(core, cciUsed);
    epc_clocks_down(core, 0);
    if (traced) snapshot_pins(core, out, PIN_AFTER);
    cycle->Teardown = epc_take_failure(core);
    if (core->Refused && cycle->Teardown.Status == EPC_OK) cycle->Teardown.Status = EPC_WRITE_REFUSED;
    cycle->DurationUs = (uint32_t)(core->Io.NowUs(core->Io.Context) - core->StartUs);
}

// Only the answer of a sensor may be different next time.
static int may_repeat(const struct epc_cycle* cycle)
{
    return cycle->Teardown.Status == EPC_OK && (cycle->Result.Status == EPC_OK || (cycle->Result.Status >= EPC_CCI_NACK && cycle->Result.Status <= EPC_ID_MISMATCH));
}

void epc_run_probe(struct epc_core* core, const struct epc_io* io, const struct epc_probe_request* request, struct epc_probe_report* out)
{
    uint32_t i;
    int failed = 0;
    out->Version = EPC_VERSION;
    out->Sensor = request->Sensor;
    out->Flags = request->Flags;
    out->Requested = request->Repeat;
    for (i = 0; i < EPC_REPEAT_MAX; ++i) out->Cycle[i].Result.Status = EPC_NOT_RUN;
    if (request->Sensor >= EPC_SENSOR_COUNT || request->Repeat < 1 || request->Repeat > EPC_REPEAT_MAX || (request->Flags & ~EPC_FLAG_UW_VAF71) != 0 ||
        (request->Flags != 0 && request->Sensor != EPC_UW)) {
        out->Cycle[0].Result.Status = EPC_BAD_REQUEST;
        return;
    }
    out->Expected = epc_sensor_table[request->Sensor].Id;
    for (i = 0; i < request->Repeat; ++i) {
        struct epc_cycle* cycle = &out->Cycle[i];
        const int traced = !failed;
        if (i != 0) io->DelayUs(io->Context, CYCLE_PAUSE_US);
        epc_begin(core, io, EPC_MODE_PROBE, request->Sensor, request->Flags, traced ? &out->Trace : 0);
        run_cycle(core, out, cycle, traced);
        if (traced) out->TracedCycle = i;
        out->Cycles = i + 1;
        if (cycle->Result.Status == EPC_OK && cycle->Teardown.Status == EPC_OK) ++out->Passed;
        else failed = 1;
        if (!may_repeat(cycle)) break;
    }
}
