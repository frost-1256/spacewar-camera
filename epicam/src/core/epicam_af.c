// SPDX-License-Identifier: MIT
// P24C128E factory endpoints, AK7377 (wide) and DW9800W (ultrawide).
// CCI, TLMM and clocks are serialized with the rest of the sensor by HwLock.
#include "epicam_internal.h"

static int af_read(struct epc_core* core, struct epc_cycle* bus, struct epc_af* af)
{
    const struct cam_sensor_descriptor* desc = &g_cam_active_soc_profile->Sensors[core->Sensor];
    uint32_t* result[] = {&af->Macro, &af->Infinity, &af->MacroAgain, &af->InfinityAgain};
    const uint32_t limit = desc->VcmMaxDac;
    af->Sid = desc->EepromSid;
    for (af->Reads = 0; af->Reads < 4; ++af->Reads) {
        const int status = eeprom_word(core, bus, af->Sid, (af->Reads & 1) ? 0x94 : 0x92, result[af->Reads]);
        if (status != EPC_OK) return status;
    }
    if (!af->Infinity || !af->Macro || af->Infinity > limit || af->Macro > limit || af->Infinity == af->Macro ||
        af->Infinity != af->InfinityAgain || af->Macro != af->MacroAgain)
        return epc_fail(core, EPC_AF_CAL_INVALID, 0x92, af->Macro | af->Infinity << 16);
    af->Valid = 1;
    return EPC_OK;
}

// Read-only CCI profile. No Q0, sensor reset, sensor rails, VAF or MCLK.
void epc_run_af(struct epc_core* core, const struct epc_io* io, uint32_t sensor, struct epc_af_report* out)
{
    struct epc_block block = {0};
    int status, used = 0;
    out->Version = EPC_VERSION;
    out->Camera = sensor;
    if (sensor != EPC_WIDE && sensor != EPC_UW) { out->Result.Status = EPC_BAD_REQUEST; return; }
    epc_begin(core, io, EPC_MODE_PROBE, sensor, 0, 0);
    status = epc_pins_check(core);
    if (status == EPC_OK) status = epc_gcc_up(core);
    if (status == EPC_OK) status = epc_clocks_up(core, 2, 0);
    if (status == EPC_OK) status = epc_read_block(core, EPC_CCI_PHYS(1), 1, &block);
    if (status == EPC_OK) {
        out->Bus.CciVersion = block.Version[0];
        if (!(epc_peek(core, EPC_TLMM_IO(49)) & EPC_IO_IN)) epc_pin_drive(core, EPC_ROLE_VIO, 1);
        epc_delay(core, 1000);
        epc_pin_function(core, EPC_ROLE_SDA, EPC_PULL_UP);
        epc_pin_function(core, EPC_ROLE_SCL, EPC_PULL_UP);
        used = 1;
        status = epc_cci_init(core, &out->Bus);
    }
    if (status == EPC_OK) (void)af_read(core, &out->Bus, &out->Af);
    out->Result = epc_take_failure(core);
    if (used) epc_cci_shutdown(core);
    epc_pin_restore(core, EPC_ROLE_SCL);
    epc_pin_restore(core, EPC_ROLE_SDA);
    epc_pin_restore(core, EPC_ROLE_VIO);
    epc_clocks_down(core, 0);
    out->Teardown = epc_take_failure(core);
}

uint32_t epc_focus_target(uint32_t infinity, uint32_t macro, uint32_t focus, int raw)
{
    const uint32_t low = infinity < macro ? infinity : macro, high = infinity < macro ? macro : infinity;
    if (raw) return focus < low ? low : focus > high ? high : focus;
    if (focus >= 1000) return macro;
    // Round the magnitude before applying the sign. Endpoints have already been checked.
    {
        const uint32_t distance = ((high - low) * focus + 500u) / 1000u;
        return infinity < macro ? infinity + distance : infinity - distance;
    }
}

static int af_position(struct epc_core* core, struct epc_receiver_report* out, uint32_t code)
{
    const struct cam_sensor_descriptor* desc = &g_cam_active_soc_profile->Sensors[core->Sensor];
    const int status = vcm_write(core, &out->Sensor, desc->VcmPosReg, code << desc->VcmPosShift, 1);
    if (status == EPC_OK) {
        out->Af.CurrentDac = code;
        out->Af.Positioned = 1;
    }
    return status;
}

static int af_move(struct epc_core* core, struct epc_receiver_report* out, uint32_t target, int park)
{
    const uint32_t step = g_cam_active_soc_profile->Sensors[core->Sensor].VcmStep;
    while (out->Af.CurrentDac != target) {
        const uint32_t at = out->Af.CurrentDac;
        const uint32_t next = at + step < target ? at + step : target + step < at ? at - step : target;
        int status = park ? EPC_OK : epc_check(core);
        if (status != EPC_OK) return status;
        status = af_position(core, out, next);
        if (status != EPC_OK) return status;
        epc_delay(core, 1000);
    }
    epc_delay(core, 15000);
    return EPC_OK;
}

static int af_start(struct epc_core* core, const struct epc_capture_request* q, struct epc_receiver_report* out)
{
    struct epc_af* af = &out->Af;
    const struct cam_sensor_descriptor* desc = &g_cam_active_soc_profile->Sensors[core->Sensor];
    const int wide = core->Sensor == EPC_WIDE;
    int status = af_read(core, &out->Sensor, af);
    if (status != EPC_OK) return status;
    af->TargetDac = epc_focus_target(af->Infinity, af->Macro, q->Focus, (q->Flags & EPC_CAPTURE_DAC) != 0);
    status = epc_check(core);
    if (status != EPC_OK) return status;
    epc_pin_drive(core, EPC_ROLE_VAF, 1);
    epc_delay(core, desc->VcmEnableDelayUs);
    status = epc_check(core);
    if (status == EPC_OK) status = vcm_write(core, &out->Sensor, desc->VcmActiveReg, desc->VcmActiveVal, 0);
    // Stock delayUs=100. Allow a full 10 ms after active-mode ACK on this board
    // before the first position word (NACK observed at the stock delay).
    if (status == EPC_OK && desc->VcmPostActiveDelayUs) epc_delay(core, desc->VcmPostActiveDelayUs);
    if (status == EPC_OK && !wide) status = vcm_write(core, &out->Sensor, 6, 0x40, 0);
    if (status == EPC_OK && !wide) status = vcm_write(core, &out->Sensor, 7, 0x7A, 0);
    if (status == EPC_OK) status = af_position(core, out, af->Infinity);
    if (status != EPC_OK) return status;
    epc_delay(core, 15000);
    return af_move(core, out, af->TargetDac, 0);
}

static void af_stop(struct epc_core* core, struct epc_receiver_report* out)
{
    if (!core->Pin[EPC_ROLE_VAF].Taken) return;
    if (out->Af.Positioned && af_move(core, out, out->Af.Infinity, 1) == EPC_OK) out->Af.Parked = 1;
    epc_pin_drive(core, EPC_ROLE_VAF, 0);
    epc_pin_restore(core, EPC_ROLE_VAF);
}
