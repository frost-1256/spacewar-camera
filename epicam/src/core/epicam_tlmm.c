// SPDX-License-Identifier: MIT
//
// Pins of the sensor that is being probed. A pin is saved when it is used for the first time, and only the fields
// that matter are changed. A supply that was already on belongs to somebody else and is never switched.
#include "epicam_internal.h"

static uint32_t gpio_of(const struct epc_core* core, uint32_t role) { return role == EPC_ROLE_VAF ? g_cam_active_soc_profile->Sensors[core->Sensor].VcmVafGpio : epc_sensor_table[core->Sensor].Gpio[role]; }
static uint32_t function_of(uint32_t ctl) { return (ctl & EPC_CTL_FUNC) >> 2; }
static int drives(uint32_t ctl) { return (ctl & (EPC_CTL_FUNC | EPC_CTL_OE)) == EPC_CTL_OE; }
static int is_supply(uint32_t role) { return role >= EPC_ROLE_VANA && role <= EPC_ROLE_VAF; }
static int is_function_pin(uint32_t role) { return role == EPC_ROLE_MCLK || role == EPC_ROLE_SDA || role == EPC_ROLE_SCL; }

// Before anything is switched: no pin may be in the hands of another peripheral.
int epc_pins_check(struct epc_core* core)
{
    uint32_t role;
    for (role = 0; role < EPC_ROLE_COUNT; ++role) {
        const uint32_t gpio = gpio_of(core, role);
        uint32_t ctl, function;
        if (role == EPC_ROLE_VAF && core->Mode == EPC_MODE_CAPTURE && (core->Flags & EPC_FOCUS_FLAGS)) {
            if (gpio == EPC_NO_GPIO) return epc_fail(core, EPC_BAD_REQUEST, role, gpio);
        } else if (gpio == EPC_NO_GPIO || (role == EPC_ROLE_VAF && !(core->Flags & EPC_FLAG_UW_VAF71))) continue;
        ctl = epc_read(core, EPC_TLMM_CTL(gpio));
        function = function_of(ctl);
        if (function > (is_function_pin(role) ? 1u : 0u)) return epc_fail(core, EPC_PIN_BUSY, EPC_TLMM_CTL(gpio), ctl);
    }
    return EPC_OK;
}

static struct epc_saved_pin* take(struct epc_core* core, uint32_t role)
{
    struct epc_saved_pin* pin = &core->Pin[role];
    if (!pin->Taken) {
        pin->Ctl = epc_read(core, EPC_TLMM_CTL(gpio_of(core, role)));
        pin->Io = epc_read(core, EPC_TLMM_IO(gpio_of(core, role)));
        pin->Taken = 1;
        if (is_supply(role) && drives(pin->Ctl) && (pin->Io & EPC_IO_OUT) != 0) {
            pin->Held = 1;
            epc_step_note(core, EPC_S_RAIL_HELD, gpio_of(core, role));
        }
    }
    return pin;
}

// Function 1 (cam_mclk or cci_i2c), 2 mA.
void epc_pin_function(struct epc_core* core, uint32_t role, uint32_t pull)
{
    (void)take(core, role);
    epc_update(core, EPC_TLMM_CTL(gpio_of(core, role)), EPC_CTL_PULL | EPC_CTL_FUNC | EPC_CTL_DRIVE, pull | 1u << 2);
}

// GPIO output, 2 mA, no pull. The level is set before the output is enabled.
void epc_pin_drive(struct epc_core* core, uint32_t role, uint32_t level)
{
    const uint32_t gpio = gpio_of(core, role);
    if (take(core, role)->Held) return;
    epc_update(core, EPC_TLMM_IO(gpio), EPC_IO_OUT, level ? EPC_IO_OUT : 0);
    if (!drives(epc_peek(core, EPC_TLMM_CTL(gpio))))
        epc_update(core, EPC_TLMM_CTL(gpio), EPC_CTL_PULL | EPC_CTL_FUNC | EPC_CTL_DRIVE | EPC_CTL_OE, EPC_PULL_NONE | EPC_CTL_OE);
}

// The latch comes first if the pin goes back to being an output. Otherwise the output is switched off first, so
// that the old latch never reaches the pin.
void epc_pin_restore(struct epc_core* core, uint32_t role)
{
    struct epc_saved_pin* pin = &core->Pin[role];
    const uint32_t gpio = gpio_of(core, role);
    uint32_t ctl, latch;
    if (!pin->Taken) return;
    pin->Taken = 0;
    if (pin->Held) return;
    if (drives(pin->Ctl)) {
        epc_update(core, EPC_TLMM_IO(gpio), EPC_IO_OUT, pin->Io);
        epc_write(core, EPC_TLMM_CTL(gpio), pin->Ctl);
    } else {
        epc_write(core, EPC_TLMM_CTL(gpio), pin->Ctl);
        epc_update(core, EPC_TLMM_IO(gpio), EPC_IO_OUT, pin->Io);
    }
    ctl = epc_peek(core, EPC_TLMM_CTL(gpio));
    latch = epc_peek(core, EPC_TLMM_IO(gpio));
    if (ctl != pin->Ctl) (void)epc_fail(core, EPC_TEARDOWN_FAILED, EPC_TLMM_CTL(gpio), ctl);
    else if (((latch ^ pin->Io) & EPC_IO_OUT) != 0) (void)epc_fail(core, EPC_TEARDOWN_FAILED, EPC_TLMM_IO(gpio), latch);
}
