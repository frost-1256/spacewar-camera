// SPDX-License-Identifier: MIT
// Included by epicam_receiver.c. Reuse the proven setup, acknowledgement,
// fault checks and reset sequence. A direct-MMIO experiment, no caller DMA.
enum slot_state { SLOT_FREE, SLOT_QUEUED, SLOT_ACTIVE, SLOT_DONE, SLOT_CPU };

static uint32_t slot_offset(const struct epc_core* core, uint32_t slot) { return EPC_FRAME_OFFSET + slot * core->Layout.Stride; }
static uint32_t ring_bytes(uint32_t profile) { return epc_raw_pitch(profile) * epc_format_table[profile].Height; }

static void ring_prepare(const struct epc_core* core, uint8_t* base)
{
    uint32_t i;
    fill(base, core->Layout.Size, GUARD64);
    for (i = 0; i < EPC_SLOT_COUNT; ++i)
        fill(base + slot_offset(core, i), ring_bytes(core->Profile), SENTINEL64);
}

static void ring_queue(struct receiver* r, uint32_t slot)
{
    struct epc_core* core = r->Core;
    core->Io.Barrier(core->Io.Context);
    epc_write(core, VFE(EPC_WM_ADDRESS), r->Dma->Address + slot_offset(core, slot));
    epc_write(core, VFE(EPC_WM_FRAME_INC), ring_bytes(core->Profile));
    epc_write(core, VFE(EPC_WM_CFG), EPC_WM_FRAME_BASED);
    core->Io.Barrier(core->Io.Context);
    epc_write(core, VFE(EPC_VFE_UPDATE), EPC_VFE_UPDATE_RDI0);
}

// Sample the frame across rows, avoiding line padding and keeping the poller responsive.
// This reads only a completed, displaced slot. CPU never writes a slot while streaming.
static int ring_sample(struct receiver* r, uint32_t index)
{
    struct epc_ring* ring = &r->Out->Ring;
    struct epc_ring_frame* f = &ring->Frame[index];
    const uint32_t profile = r->Core->Profile, bytes = ring_bytes(profile);
    const uint8_t* raw = r->Dma->Base + slot_offset(r->Core, f->Slot);
    const struct epc_format* fmt = &epc_format_table[profile];
    struct epc_meter meter;
    uint32_t x, y, hash = 2166136261u, changed = 0, varied = 0;
    r->Dma->SyncSlot(r->Core->Io.Context, f->Slot);
    for (y = 0; y < fmt->Height; y += 16) {
        const uint8_t* row = raw + y * epc_raw_pitch(profile);
        for (x = 0; x < fmt->LineBytes; x += 37) {
            changed |= row[x] ^ EPC_SENTINEL_BYTE;
            varied |= row[x] ^ raw[0];
            hash = (hash ^ row[x]) * 16777619u;
        }
    }
    if (!changed || !varied || *(const uint64_t*)(const void*)(raw + bytes - 8) == SENTINEL64)
        return epc_fail(r->Core, EPC_FRAME_EMPTY, slot_offset(r->Core, f->Slot), index);
    epc_isp_meter(profile, raw, &meter);
    f->Mean = meter.Y;
    f->Hash = hash;
    if ((index && hash == ring->Frame[index - 1].Hash) || (index >= EPC_SLOT_COUNT && hash == ring->Frame[index - EPC_SLOT_COUNT].Hash))
        ++ring->Duplicates;
    ring->FinalSlot = f->Slot;
    ++ring->Count;
    return EPC_OK;
}

static int ring_sequence(struct receiver* r)
{
    ++r->Out->Ring.Drops;
    return epc_fail(r->Core, EPC_RING_SEQUENCE, VFE(EPC_VFE_IRQ_STATUS0), r->Out->VfeSof);
}

static int take_ring(struct receiver* r)
{
    struct epc_core* core = r->Core;
    struct epc_receiver_report* out = r->Out;
    struct epc_ring* ring = &out->Ring;
    const uint32_t n = ring->Requested;
    enum slot_state states[EPC_SLOT_COUNT] = {SLOT_QUEUED, SLOT_FREE, SLOT_FREE, SLOT_FREE};
    uint32_t queued = 1, active = 0, done = 0, last = 0, progress = 0;
    for (;;) {
        const uint32_t now = since_stream(r);
        const uint32_t gap = now - last;
        const uint32_t priorSof = out->VfeSof;
        uint32_t fault;
        int status = epc_check(core);
        if (status != EPC_OK) return status;
        if (gap > ring->MaxPollUs) ring->MaxPollUs = gap;
        if (last && gap >= epc_mode_table[core->Profile].GapUs) return ring_sequence(r); // sticky status could hide a whole period
        last = now;
        collect(r);
        fault = epc_peek(core, EPC_SMMU_PHYS + EPC_SMMU_GFSR);
        if (bus_error(out) || (out->RdiIrq & EPC_RDI_IRQ_OVERFLOW) || fault)
            return epc_fail(core, EPC_DMA_ERROR, fault ? EPC_SMMU_PHYS + EPC_SMMU_GFSR : VFE(EPC_BUS_IRQ_STATUS(0)), fault | out->BusIrq[0] | out->BusIrq[2] | out->VfeIrq1 | out->RdiIrq);
        if (out->VfeSof > queued || out->VfeUpdate > queued || out->FramesDone > out->VfeSof || out->VfeSof > done + 2)
            return ring_sequence(r);

        if (out->VfeSof != priorSof) ring->Frame[priorSof].SofUs = now;
        // Either indication can be seen first. Do not reuse a shadow address
        // or consume an update until both signals belong to this epoch.
        if (active < out->VfeSof && active < out->VfeUpdate) {
            const uint32_t slot = active % EPC_SLOT_COUNT;
            struct epc_ring_frame* frame = &ring->Frame[active];
            if (states[slot] != SLOT_QUEUED) return ring_sequence(r);
            frame->Slot = slot;
            states[slot] = SLOT_ACTIVE;
            ++active;
            progress = now;
            if (active == n) {
                epc_step_note(core, EPC_S_HALT, active);
                epc_write(core, RDI0(EPC_RDI_CTRL), EPC_RDI_HALT_FRAME);
            } else {
                const uint32_t next = queued % EPC_SLOT_COUNT;
                if (states[next] != SLOT_FREE) return ring_sequence(r);
                states[next] = SLOT_QUEUED;
                ring_queue(r, next);
                ++queued;
            }
        }
        if (done < out->FramesDone) {
            const uint32_t slot = done % EPC_SLOT_COUNT;
            if (done >= active || states[slot] != SLOT_ACTIVE) return ring_sequence(r);
            states[slot] = SLOT_DONE;
            ring->Frame[done++].DoneUs = now;
            progress = now;
        }
        if (done == n && is_halted(r)) out->Halted = 1;
        if (ring->Count < done && (ring->Count + 1 < active || out->Halted)) {
            const uint32_t slot = ring->Count % EPC_SLOT_COUNT;
            if (states[slot] != SLOT_DONE) return ring_sequence(r);
            states[slot] = SLOT_CPU;
            status = ring_sample(r, ring->Count);
            if (status != EPC_OK) return status;
            states[slot] = SLOT_FREE;
        }
        if (out->Halted && ring->Count == n) break;
        if (now - progress >= frame_timeout(core)) return dma_timeout(r);
        core->Io.DelayUs(core->Io.Context, 1000);
    }
    epc_delay(core, 2000);
    collect(r);
    read_measurements(r);
    // CSID may count incoming frames after boundary halt until sensor stream-off.
    if (out->VfeSof != n || out->VfeUpdate != n || out->FramesDone != n || out->RdiSof < n || out->RdiEof < n)
        return ring_sequence(r);
    if (bus_error(out) || (out->RdiIrq & EPC_RDI_IRQ_OVERFLOW) || out->RxCrc || out->CompOverwrite || out->CompError)
        return epc_fail(core, EPC_DMA_ERROR, VFE(EPC_BUS_COMP_ERROR), out->CompError | out->CompOverwrite | out->RxCrc);
    if (ring->Duplicates) return epc_fail(core, EPC_RING_STALE, VFE(EPC_WM_ADDRESS), ring->Duplicates);
    return EPC_OK;
}

// Called only after verified quiescence and full MDL sync. Include every byte
// beyond the padded payload, every unrequested slot and the extra spill runway.
static void ring_check(const struct epc_core* core, const uint8_t* base, struct epc_receiver_report* out)
{
    struct epc_frame_check* check = &out->Frame;
    const uint32_t bytes = ring_bytes(core->Profile);
    uint32_t i;
    check->HeaderFirst = check->HeaderLast = check->FirstBad = check->LastBad = 0xFFFFFFFF;
    check->HeaderChanged = count_bad(base, 0, EPC_HEADER_SIZE, &check->HeaderFirst, &check->HeaderLast);
    for (i = 0; i < sizeof(check->Header); ++i) check->Header[i] = base[i];
    for (i = 0; i < EPC_SLOT_COUNT; ++i) {
        const uint32_t start = slot_offset(core, i);
        const uint32_t end = i + 1 == EPC_SLOT_COUNT ? core->Layout.Size : slot_offset(core, i + 1) - EPC_GUARD_SIZE;
        uint32_t bad = 0;
        out->Ring.HeadBad[i] = count_bad(base, start - EPC_GUARD_SIZE, EPC_GUARD_SIZE, &check->FirstBad, &check->LastBad);
        if (i >= out->Ring.Requested) {
            uint32_t j;
            for (j = start; j < start + bytes; ++j) if (base[j] != EPC_SENTINEL_BYTE) {
                if (check->FirstBad == 0xFFFFFFFF) check->FirstBad = j;
                check->LastBad = j;
                ++bad;
            }
        }
        bad += count_bad(base, start + bytes, end - start - bytes, &check->FirstBad, &check->LastBad);
        out->Ring.TailBad[i] = bad;
        check->HeadBad += out->Ring.HeadBad[i];
        check->TailBad += bad;
    }
    if (check->FirstBad != 0xFFFFFFFF) {
        for (i = 0; i < sizeof(check->BadBytes) && check->FirstBad + i < core->Layout.Size; ++i)
            check->BadBytes[i] = base[check->FirstBad + i];
    }
    if (out->Ring.Count) check->WrittenEnd = bytes;
}
