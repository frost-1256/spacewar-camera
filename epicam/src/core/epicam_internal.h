// SPDX-License-Identifier: MIT
//
// Between the files of the core. Functions that return int return an epc_status.
#pragma once
#include "epicam_core.h"

void epc_begin(struct epc_core* core, const struct epc_io* io, enum epc_mode mode, uint32_t sensor, uint32_t flags, struct epc_trace* trace);
void epc_note(struct epc_core* core, uint32_t op, uint32_t address, uint32_t value);
void epc_step_note(struct epc_core* core, enum epc_step step, uint32_t value);
uint32_t epc_peek(struct epc_core* core, uint32_t address);                 // read, not traced
uint32_t epc_read(struct epc_core* core, uint32_t address);
void epc_write(struct epc_core* core, uint32_t address, uint32_t value);
void epc_update(struct epc_core* core, uint32_t address, uint32_t mask, uint32_t value);    // the write always happens
void epc_delay(struct epc_core* core, uint32_t us);
int epc_poll(struct epc_core* core, uint32_t address, uint32_t mask, uint32_t want, uint32_t timeoutUs, uint32_t* last);
int epc_fail(struct epc_core* core, enum epc_status status, uint32_t address, uint32_t value);
int epc_check(struct epc_core* core);                                       // cancelled, or a write refused?
struct epc_failure epc_take_failure(struct epc_core* core);

// Clocks. Up: everything for the controllers and sensor clocks of the masks. Down: only what Up switched on.
int epc_gcc_up(struct epc_core* core);              // first: bus clock and crystal, then a look at the GDSC. Writes nothing to CAMCC
int epc_clocks_up(struct epc_core* core, uint32_t cciMask, uint32_t mclkMask);      // bit = CCI number; bit = index - EPC_RCG_MCLK0
int epc_receiver_clocks_up(struct epc_core* core);  // after epc_clocks_up; also taken back by epc_clocks_down
void epc_clocks_down(struct epc_core* core, uint32_t* after);           // after: EPC_CAMCC_COUNT values, or null; returned as read while the block is reachable
int epc_camcc_reachable(struct epc_core* core);
int epc_tbu_on(struct epc_core* core);              // HF0 and HF1
void epc_tbu_off(struct epc_core* core);
int epc_mmu_clocks_on(struct epc_core* core);       // HF0, HF1 and TCU: only the votes that are missing
void epc_mmu_clocks_off(struct epc_core* core);
int epc_ife0_on(struct epc_core* core);             // taken back by epc_clocks_down
// PHY and its timer: only those of the sensor. Everything else is shared.
int epc_branch_used(uint32_t sensor, uint32_t index);
int epc_rcg_used(uint32_t sensor, uint32_t index);
int epc_branch_on(struct epc_core* core, uint32_t index);
void epc_branch_off(struct epc_core* core, uint32_t index);
int epc_branch_running(uint32_t cbcr);
void epc_snapshot_camcc(struct epc_core* core, uint32_t values[EPC_CAMCC_COUNT]);
int epc_read_block(struct epc_core* core, uint32_t phys, uint32_t count, struct epc_block* block);

// Pins of the current sensor
int epc_pins_check(struct epc_core* core);
void epc_pin_function(struct epc_core* core, uint32_t role, uint32_t pull);
void epc_pin_drive(struct epc_core* core, uint32_t role, uint32_t level);
void epc_pin_restore(struct epc_core* core, uint32_t role);

// CCI
int epc_cci_init(struct epc_core* core, struct epc_cycle* cycle);
int epc_cci_read_id(struct epc_core* core, struct epc_cycle* cycle);
int epc_cci_read(struct epc_core* core, struct epc_cycle* cycle, uint32_t reg, uint32_t* value);           // two bytes
int epc_cci_write(struct epc_core* core, struct epc_cycle* cycle, const struct epc_sensor_register* reg);
void epc_cci_shutdown(struct epc_core* core);

// Sensor: its clock pin, power sequence, CCI ready. Down also after a failed Up.
int epc_sensor_up(struct epc_core* core, struct epc_cycle* cycle, int* cciUsed);
void epc_sensor_down(struct epc_core* core, int cciUsed);
int epc_receiver_may_write(enum epc_mode mode, uint32_t sensor, uint32_t flags, uint32_t address);

void epc_scan_smmu(const struct epc_io* io, struct epc_smmu* out);
