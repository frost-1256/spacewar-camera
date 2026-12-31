// SPDX-License-Identifier: MIT
//
// Camera Control Interface: short reads through queue 1 and register writes through queue 0, polled. The interrupt of the block is not used.
#include "epicam_internal.h"

#define RESET_TIMEOUT_US    50000u
#define HALT_TIMEOUT_US     10000u
#define READ_TIMEOUT_US     50000u
#define POLL_US             20u

#define CMD_SET_PARAM       0x1u
#define CMD_LOCK            0x6u
#define CMD_UNLOCK          0x7u
#define CMD_WRITE           0x9u
#define CMD_READ            0xAu
#define CMD_WRITE_DISABLE_P 0xBu
#define CMD_REPORT          0x308u              // with report number 0

static const uint32_t error_bits[2] = {0x18000EE6, 0x60EE6000};
static const uint32_t nack_bits[2] = {0x18000000, 0x60000000};
static const uint32_t read_done[2] = {0x1, 0x1000};
static const uint32_t write_done[2] = {0x10, 0x10000};          // report of queue 0
static const uint32_t halt_done[2] = {0x02000000, 0x04000000};
static const uint32_t reset_master[2] = {0x3F1, 0x3F001};

void epc_cci_pack_read(uint32_t sid7, uint32_t reg, uint32_t bytes, uint32_t words[EPC_CCI_WORDS])
{
    words[0] = CMD_SET_PARAM | (sid7 & 0x7F) << 4;                  // no retries, ID map 0
    words[1] = CMD_LOCK;
    words[2] = CMD_WRITE_DISABLE_P | 2u << 4 | (reg >> 8 & 0xFF) << 8 | (reg & 0xFF) << 16;     // two address bytes
    words[3] = CMD_READ | bytes << 4;
    words[4] = CMD_UNLOCK;
}

// The packet starts with the command and the number of bytes behind it; the value goes out high byte first.
uint32_t epc_cci_pack_write(uint32_t sid7, const struct epc_sensor_register* reg, uint32_t words[EPC_CCI_WRITE_WORDS])
{
    uint8_t packet[8] = {0};
    uint32_t i, n = 0, count = 0;
    packet[n++] = (uint8_t)(CMD_WRITE | (2u + reg->Bytes) << 4);
    packet[n++] = (uint8_t)(reg->Address >> 8);
    packet[n++] = (uint8_t)reg->Address;
    if (reg->Bytes != 1) packet[n++] = (uint8_t)(reg->Value >> 8);
    packet[n++] = (uint8_t)reg->Value;
    if (reg->Bytes == 4) {                              // the sensor counts the address up by itself, or keeps it for 0x6F12
        packet[n++] = (uint8_t)(reg->Second >> 8);
        packet[n++] = (uint8_t)reg->Second;
    }
    words[count++] = CMD_SET_PARAM | (sid7 & 0x7F) << 4;
    words[count++] = CMD_LOCK;
    for (i = 0; i < n; i += 4) words[count++] = packet[i] | (uint32_t)packet[i + 1] << 8 | (uint32_t)packet[i + 2] << 16 | (uint32_t)packet[i + 3] << 24;
    words[count++] = CMD_UNLOCK;
    words[count++] = CMD_REPORT;
    return count;
}

// Byte 0 is the slave, then the two bytes of the register, high byte first.
uint32_t epc_cci_decode_id(uint32_t fifo) { return (fifo >> 8 & 0xFF) << 8 | (fifo >> 16 & 0xFF); }

static uint32_t cci(const struct epc_core* core, uint32_t offset) { return EPC_CCI_PHYS(epc_sensor_table[core->Sensor].Cci) + offset; }
static uint32_t master_of(const struct epc_core* core) { return epc_sensor_table[core->Sensor].Master; }

static void apply(struct epc_core* core) { epc_write(core, cci(core, EPC_CCI_IRQ_APPLY), 1); }

// What is pending in both banks, acknowledged.
static uint32_t take_irqs(struct epc_core* core, uint32_t* bank1)
{
    const uint32_t irq0 = epc_peek(core, cci(core, EPC_CCI_IRQ_STATUS0)), irq1 = epc_peek(core, cci(core, EPC_CCI_IRQ_STATUS1));
    if (irq0 != 0 || irq1 != 0) {
        epc_note(core, EPC_T_READ, cci(core, EPC_CCI_IRQ_STATUS0), irq0);
        if (irq0 != 0) epc_write(core, cci(core, EPC_CCI_IRQ_CLEAR0), irq0);
        if (irq1 != 0) epc_write(core, cci(core, EPC_CCI_IRQ_CLEAR1), irq1);
        apply(core);
    }
    if (bank1) *bank1 |= irq1;
    return irq0;
}

// Collects interrupts until one of the wanted bits is there.
static int wait_irq(struct epc_core* core, uint32_t want, uint32_t timeoutUs, uint32_t* seen0, uint32_t* seen1)
{
    const uint64_t start = core->Io.NowUs(core->Io.Context);
    for (;;) {
        const int expired = core->Io.NowUs(core->Io.Context) - start >= timeoutUs;
        *seen0 |= take_irqs(core, seen1);
        if ((*seen0 & want) != 0) return 1;
        if (expired) return 0;
        core->Io.DelayUs(core->Io.Context, POLL_US);
    }
}

int epc_cci_init(struct epc_core* core, struct epc_cycle* cycle)
{
    // Standard mode at 37.5 MHz, from the device tree.
    static const uint32_t timing[5] = {0x00C900AE, 0x00CC00E7, 0x001600A2, 0xE3, 0x63};
    const uint32_t master = EPC_CCI_MASTER(master_of(core));
    uint32_t i, seen0 = 0, seen1 = 0;
    epc_step_note(core, EPC_S_CCI_INIT, epc_sensor_table[core->Sensor].Cci);
    (void)take_irqs(core, 0);                           // a reset of long ago does not count
    epc_write(core, cci(core, EPC_CCI_RESET), EPC_CCI_RESET_ALL);
    epc_write(core, cci(core, EPC_CCI_RESET), 1);
    if (!wait_irq(core, EPC_CCI_RESET_DONE, RESET_TIMEOUT_US, &seen0, &seen1))
        return epc_fail(core, EPC_CCI_RESET_TIMEOUT, cci(core, EPC_CCI_IRQ_STATUS0), seen0);
    epc_write(core, cci(core, EPC_CCI_IRQ_MASK0), EPC_CCI_IRQ_ALL0);
    epc_write(core, cci(core, EPC_CCI_IRQ_CLEAR0), EPC_CCI_IRQ_ALL0);
    epc_write(core, cci(core, EPC_CCI_IRQ_MASK1), EPC_CCI_IRQ_ALL1);
    epc_write(core, cci(core, EPC_CCI_IRQ_CLEAR1), EPC_CCI_IRQ_ALL1);
    apply(core);
    if (cycle->CciVersion != EPC_CCI_VERSION_1_2_9) epc_write(core, cci(core, master + EPC_CCI_M_THRESHOLD), EPC_CCI_FIFO_THRESHOLD);
    for (i = 0; i < 5; ++i) epc_write(core, cci(core, master + 4 * i), timing[i]);
    return epc_check(core);
}

static void recover(struct epc_core* core)
{
    const uint32_t m = master_of(core);
    uint32_t seen0 = 0, seen1 = 0;
    epc_step_note(core, EPC_S_CCI_RECOVER, m);
    epc_write(core, cci(core, EPC_CCI_HALT), 1u << m);
    (void)wait_irq(core, halt_done[m], HALT_TIMEOUT_US, &seen0, &seen1);        // the reset follows in any case
    epc_write(core, cci(core, EPC_CCI_RESET), reset_master[m]);
    seen0 = 0;
    if (!wait_irq(core, EPC_CCI_RESET_DONE, RESET_TIMEOUT_US, &seen0, &seen1))
        (void)epc_fail(core, EPC_CCI_RESET_TIMEOUT, cci(core, EPC_CCI_IRQ_STATUS0), seen0);
}

// Loads and starts one queue and waits for its end. Leaves the state of the controller in cycle.
static int transfer(struct epc_core* core, struct epc_cycle* cycle, uint32_t q, const uint32_t* words, uint32_t wordCount, uint32_t done)
{
    const uint32_t m = master_of(core), queue = EPC_CCI_QUEUE(m, q);
    uint32_t i, count;
    int finished, status = EPC_OK;
    count = epc_read(core, cci(core, queue + EPC_CCI_Q_COUNT));
    if (count != 0) return epc_fail(core, EPC_CCI_QUEUE, cci(core, queue + EPC_CCI_Q_COUNT), count);
    for (i = 0; i < wordCount; ++i) epc_write(core, cci(core, queue + EPC_CCI_Q_LOAD), words[i]);
    count = epc_read(core, cci(core, queue + EPC_CCI_Q_COUNT));
    if (count != wordCount) {
        (void)epc_fail(core, EPC_CCI_QUEUE, cci(core, queue + EPC_CCI_Q_COUNT), count);
        recover(core);                                  // so that nothing half-loaded is left
        return EPC_CCI_QUEUE;
    }
    epc_write(core, cci(core, queue + EPC_CCI_Q_EXEC), wordCount);
    (void)epc_peek(core, cci(core, queue + EPC_CCI_Q_EXEC));
    epc_write(core, cci(core, EPC_CCI_START), 1u << (2 * m + q));

    cycle->Irq0 = cycle->Irq1 = 0;
    finished = wait_irq(core, done | error_bits[m], READ_TIMEOUT_US, &cycle->Irq0, &cycle->Irq1);
    cycle->Level = epc_read(core, cci(core, EPC_CCI_MASTER(m) + EPC_CCI_M_LEVEL));
    cycle->QueueExec = epc_peek(core, cci(core, queue + EPC_CCI_Q_EXEC));
    cycle->QueueCount = epc_peek(core, cci(core, queue + EPC_CCI_Q_COUNT));
    cycle->QueueCommand = epc_peek(core, cci(core, queue + EPC_CCI_Q_COMMAND));
    cycle->QueueReport = epc_peek(core, cci(core, queue + EPC_CCI_Q_REPORT));
    if (!finished) status = EPC_CCI_TIMEOUT;
    else if ((cycle->Irq0 & nack_bits[m]) != 0) status = EPC_CCI_NACK;
    else if ((cycle->Irq0 & error_bits[m]) != 0) status = EPC_CCI_ERROR;
    else if (q == 1 && cycle->Level != 1u + (words[3] >> 6)) status = EPC_CCI_FIFO; // SID + N data bytes
    if (status != EPC_OK) {
        (void)epc_fail(core, (enum epc_status)status, cci(core, EPC_CCI_IRQ_STATUS0), cycle->Irq0);
        recover(core);
    }
    return status;
}

int epc_cci_read(struct epc_core* core, struct epc_cycle* cycle, uint32_t reg, uint32_t* value)
{
    const struct epc_sensor_info* sensor = &epc_sensor_table[core->Sensor];
    uint32_t words[EPC_CCI_WORDS];
    int status = epc_check(core);
    if (status != EPC_OK) return status;
    epc_step_note(core, EPC_S_CCI_READ, reg);
    epc_cci_pack_read(sensor->Sid, reg, 2, words);
    status = transfer(core, cycle, 1, words, EPC_CCI_WORDS, read_done[sensor->Master]);
    if (status != EPC_OK) return status;
    cycle->Fifo = epc_read(core, cci(core, EPC_CCI_MASTER(sensor->Master) + EPC_CCI_M_FIFO));
    *value = epc_cci_decode_id(cycle->Fifo);
    return EPC_OK;
}

int epc_cci_read_id(struct epc_core* core, struct epc_cycle* cycle)
{
    const struct epc_sensor_info* sensor = &epc_sensor_table[core->Sensor];
    const int status = epc_cci_read(core, cycle, sensor->IdRegister, &cycle->Id);
    if (status != EPC_OK) return status;
    if (cycle->Id != sensor->Id) return epc_fail(core, EPC_ID_MISMATCH, cci(core, EPC_CCI_MASTER(sensor->Master) + EPC_CCI_M_FIFO), cycle->Fifo);
    return EPC_OK;
}

// One line in the trace for each register of the sensor. Works after a cancel too: the sensor has to be stopped.
int epc_cci_write(struct epc_core* core, struct epc_cycle* cycle, const struct epc_sensor_register* reg)
{
    const struct epc_sensor_info* sensor = &epc_sensor_table[core->Sensor];
    uint32_t words[EPC_CCI_WRITE_WORDS];
    const uint32_t count = epc_cci_pack_write(sensor->Sid, reg, words);
    int status;
    epc_note(core, EPC_T_SENSOR, reg->Address, reg->Bytes == 4 ? (uint32_t)reg->Value << 16 | reg->Second : reg->Value);
    core->Silent = 1;
    status = transfer(core, cycle, 0, words, count, write_done[sensor->Master]);
    core->Silent = 0;
    if (status == EPC_OK && reg->DelayUs != 0) epc_delay(core, reg->DelayUs);
    return status;
}

// EEPROMs use a big-endian word offset and little-endian calibration words.
static int eeprom_word(struct epc_core* core, struct epc_cycle* bus, uint32_t sid, uint32_t offset, uint32_t* value)
{
    uint32_t words[EPC_CCI_WORDS];
    const uint32_t master = master_of(core);
    int status = epc_check(core);
    if (status != EPC_OK) return status;
    epc_cci_pack_read(sid, offset, 2, words);
    status = transfer(core, bus, 1, words, EPC_CCI_WORDS, read_done[master]);
    if (status != EPC_OK) return status;
    bus->Fifo = epc_read(core, cci(core, EPC_CCI_MASTER(master) + EPC_CCI_M_FIFO));
    *value = (bus->Fifo >> 8) & 0xFFFFu;
    return EPC_OK;
}

// QTech P24C128E, EEPROMDriverData.QSCSettings (symbol 6041).
// Two independent reads guard against transient corruption. No validity
// byte or checksum is specified by this module's stock QSC formatter.
static int wide_qsc(struct epc_core* core, struct epc_cycle* bus, struct epc_qsc* cache)
{
    uint32_t pass, offset, j, varied = 0;
    const uint32_t master = master_of(core);
    const uint64_t start = core->Io.NowUs(core->Io.Context);
    int status;
    cache->ReadUs = cache->UploadUs = 0;
    if (!cache->Valid) {
        for (pass = 0; pass < 2; ++pass) {
            for (offset = 0; offset < EPC_QSC_SIZE; offset += 32) {
                uint32_t words[EPC_CCI_WORDS], data = 0;
                status = epc_check(core);
                if (status != EPC_OK) return status;
                epc_cci_pack_read(g_cam_active_soc_profile->Sensors[EPC_WIDE].EepromSid, 0x1E30 + offset, 32, words);
                status = transfer(core,bus,1,words,EPC_CCI_WORDS,read_done[master]);
                if (status != EPC_OK) return status;
                // Nine FIFO words, below the threshold. Skip the leading SID.
                for (j = 0; j <= 32; ++j) {
                    uint8_t byte;
                    if (!(j & 3)) data = epc_read(core,cci(core,EPC_CCI_MASTER(master)+EPC_CCI_M_FIFO));
                    if (!j) continue;
                    byte = (uint8_t)(data >> (8*(j & 3)));
                    if (!pass) {
                        cache->Bytes[offset+j-1] = byte;
                        varied |= byte ^ cache->Bytes[0];
                    } else if (cache->Bytes[offset+j-1] != byte) varied = 0;
                }
            }
        }
        cache->ReadUs = (uint32_t)(core->Io.NowUs(core->Io.Context)-start);
        if (!varied) return EPC_OK; // mode table will be patched to QSC off
        cache->Valid = 1;
    }
    // Q0 maximum payload 10 including two address bytes. One packet and
    // one REPORT per eight consecutive bytes. Never cross the QSC window.
    for (offset = 0; offset < EPC_QSC_SIZE; offset += 8) {
        const uint32_t addr = 0xC800 + offset;
        uint32_t words[7] = {CMD_SET_PARAM | (epc_sensor_table[EPC_WIDE].Sid<<4), CMD_LOCK,
            CMD_WRITE | (10u<<4) | ((addr>>8)<<8) | ((addr&255u)<<16), 0, 0, CMD_UNLOCK, CMD_REPORT};
        status = epc_check(core);
        if (status != EPC_OK) return status;
        for (j = 0; j < 8; ++j)
            words[2+(j+3)/4] |= (uint32_t)cache->Bytes[offset+j] << (8*((j+3)&3));
        status = transfer(core,bus,0,words,7,write_done[master]);
        if (status != EPC_OK) return status;
    }
    cache->UploadUs = (uint32_t)(core->Io.NowUs(core->Io.Context)-start)-cache->ReadUs;
    return EPC_OK;
}

// One-byte register address. Both rear lenses use SID 0x0C, on different masters.
static int vcm_write(struct epc_core* core, struct epc_cycle* bus, uint32_t reg, uint32_t data, int word)
{
    uint32_t packet = (word ? 0x39u : 0x29u) | (reg << 8);
    uint32_t words[5] = {CMD_SET_PARAM | (g_cam_active_soc_profile->Sensors[core->Sensor].VcmSid << 4), CMD_LOCK, 0, CMD_UNLOCK, CMD_REPORT};
    int status;
    if (word) packet |= ((data >> 8) << 16) | ((data & 255u) << 24);
    else packet |= data << 16;
    words[2] = packet;
    epc_note(core, EPC_T_VCM, reg, data | ((uint32_t)word << 16));
    core->Silent = 1;
    status = transfer(core, bus, 0, words, 5, write_done[master_of(core)]);
    core->Silent = 0;
    return status;
}

void epc_cci_shutdown(struct epc_core* core)
{
    epc_write(core, cci(core, EPC_CCI_IRQ_MASK0), 0);
    epc_write(core, cci(core, EPC_CCI_IRQ_MASK1), 0);
    epc_write(core, cci(core, EPC_CCI_IRQ_CLEAR0), EPC_CCI_IRQ_ALL0);
    epc_write(core, cci(core, EPC_CCI_IRQ_CLEAR1), EPC_CCI_IRQ_ALL1);
    apply(core);
}
