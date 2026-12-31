// SPDX-License-Identifier: MIT
// Called under one passive mutex. The consumer pins Latest in Held before
// dropping that mutex. A slow consumer can hold one slot indefinitely.
int epc_stream_resume(struct epc_live* s, struct epc_core* core, const struct epc_io* io,
                     uint32_t profile, const struct epc_dma* dma, struct epc_smmu* scratch,
                     struct epc_receiver_report* out, const struct epc_still* seed)
{
    static const struct epc_live empty = {0};
    struct epc_capture_request q = {0};
    struct epc_layout layout;
    const struct epc_mode_info* mode;
    uint32_t sensor;
    int status;
    *s = empty;
    out->Quiet = 1;
    if (profile>=EPC_PROFILE_COUNT) return EPC_BAD_REQUEST;
    mode = &epc_mode_table[profile];
    sensor = mode->Sensor;
    epc_layout_of(profile,1,&layout);
    if (layout.Size>EPC_POOL_LIMIT) return EPC_BAD_REQUEST;
    if (!dma || !dma->Translated || !dma->Base || dma->Address!=0x100000 ||
        dma->Capacity<layout.Size || !dma->SyncSlot) return EPC_BUFFER_BAD;
    q.Sensor = out->Camera = sensor;
    q.Flags = out->Flags = EPC_STREAM_FLAGS(sensor);
    q.Frames = out->Ring.Requested = EPC_SLOT_COUNT;
    out->Version = EPC_VERSION;
    out->Capture = 1;
    out->HeaderAddress = dma->Address;
    out->FrameAddress = dma->Address+EPC_FRAME_OFFSET;
    s->Continuous = 1;
    s->Latest = s->Held = EPC_SLOT_COUNT;
    // The table of the ultrawide has a very short exposure. The others start with what theirs say.
    s->Isp.Lines = sensor==EPC_UW ? epc_format_table[profile].ExposureMax*4/5 : mode->Lines;
    s->Search.Pause = (2*33333+mode->FrameUs/2)/mode->FrameUs;                  // the lens needs its time, not frames
    if (s->Search.Pause<2) s->Search.Pause = 2;
    s->GainQ8 = 512;
    s->AeWait = EPC_AE_DELAY;
    s->Isp.Gain = epc_gain_code(sensor,s->GainQ8);
    s->Isp.Red = s->Isp.Green = s->Isp.Blue = 4096;
    if (seed) {
        const uint32_t maxLines = epc_format_table[profile].ExposureMax;
        if (seed->Isp.Lines) s->Isp.Lines = bounded(seed->Isp.Lines, 1, maxLines);
        if (seed->GainQ8) {
            s->GainQ8 = bounded(seed->GainQ8, 256, EPC_LIVE_GAIN_MAX(sensor));
            s->Isp.Gain = epc_gain_code(sensor, s->GainQ8);
        }
        if (seed->Isp.Red >= 2048 && seed->Isp.Red <= 16384 &&
            seed->Isp.Green >= 2048 && seed->Isp.Green <= 16384 &&
            seed->Isp.Blue >= 2048 && seed->Isp.Blue <= 16384) {
            s->Isp.Red = seed->Isp.Red;
            s->Isp.Green = seed->Isp.Green;
            s->Isp.Blue = seed->Isp.Blue;
        }
        if (sensor!=EPC_FRONT && seed->Dac) {
            q.Flags = out->Flags = EPC_RING_PATH | EPC_CAPTURE_RING | EPC_CAPTURE_DAC;
            q.Focus = seed->Dac;
        }
    }
    out->Profile = profile;
    epc_begin(core,io,EPC_MODE_CAPTURE,sensor,q.Flags,&out->Trace);
    core->Profile = profile;
    core->Layout = layout;
    status = receiver_start(s,core,&q,dma,scratch,out);
    if (status!=EPC_OK) epc_stream_stop(s);
    return status;
}

int epc_stream_start(struct epc_live* s, struct epc_core* core, const struct epc_io* io,
                     uint32_t profile, const struct epc_dma* dma, struct epc_smmu* scratch,
                     struct epc_receiver_report* out)
{
    return epc_stream_resume(s,core,io,profile,dma,scratch,out,0);
}

// Gives the hardware the next slot, one that neither it nor the consumer has.
static int queue_next(struct epc_live* s)
{
    uint32_t j,next=s->Slot[s->Active%4];
    ++s->Active;
    for (j=0;j<4;++j) {
        uint32_t k;
        next=(next+1)%4;
        if (next==s->Held) continue;
        for (k=s->Retired;k<s->Active;++k) if (s->Slot[k%4]==next) break;
        if (k==s->Active) break;
    }
    if (j==4) return ring_sequence(&s->Rx);
    if (s->Latest==next) s->Latest=4;
    s->Slot[s->Active%4]=next;
    ring_queue(&s->Rx,next);
    return EPC_OK;
}

#define RESYNC_LIMIT_US 3000000u

// The thread was away for so long that one status bit may stand for several frames, so starts and ends can no longer be counted.
// Ownership is still certain. An address only becomes active with the register update that was ordered for it, there is one
// order at a time, and each is reported once: until then the hardware stays in the slot that it had. So go on with the updates
// alone, drop what is unclear, and take up counting in the first part of a frame whose start was seen in time: the end of
// the frame before has been reported by then, and its own has not.
static int resync(struct epc_live* s, uint32_t now, uint32_t step)
{
    struct epc_receiver_report* o = s->Rx.Out;
    struct epc_core* core = s->Rx.Core;
    // Not less than two looks. If a very short frame is counted wrong for that, the checks of the next step notice it.
    const uint32_t part = epc_mode_table[core->Profile].FrameUs/16>1000 ? epc_mode_table[core->Profile].FrameUs/16 : 1000;
    if (now-s->ResyncUs>=RESYNC_LIMIT_US) return ring_sequence(&s->Rx);
    if (o->VfeUpdate>s->Active) {
        s->Retired = s->Active;                             // everything before the slot that is active now
        s->Armed = step<=part;
        s->ArmedUs = s->Progress = now;
        s->Sof[s->Active%4] = core->Io.NowUs(core->Io.Context);
        return queue_next(s);
    }
    if (s->Armed && now-s->ArmedUs>=part) {
        s->Armed = 0;
        if (now-s->ArmedUs<2*part) {
            o->VfeSof = o->VfeUpdate = s->Active;
            o->FramesDone = s->Retired;
            s->Resync = 0;
            s->Progress = now;
            return EPC_OK;
        }
    }
    return now-s->Progress>=frame_timeout(core) ? dma_timeout(&s->Rx) : EPC_OK;
}

int epc_stream_step(struct epc_live* s, const struct epc_controls* c)
{
    struct receiver* r = &s->Rx;
    struct epc_core* core = r->Core;
    struct epc_receiver_report* o = r->Out;
    uint32_t before,now,prior,fault,step;
    int status;
    if (!core) return EPC_BAD_REQUEST;
    status = epc_check(core);
    if (status!=EPC_OK) return status;
    before = since_stream(r);
    prior = o->VfeSof;
    collect(r);
    now = since_stream(r);
    step = now-s->Last;                                     // everything new happened in this time, wherever the thread was interrupted
    s->Last = before;
    fault = epc_peek(core,EPC_SMMU_PHYS+EPC_SMMU_GFSR);
    fault |= epc_peek(core,EPC_SMMU_PHYS+r->Scratch->BankBase+EPC_CAMERA_BANK*r->Scratch->PageSize+EPC_CB_FSR)&EPC_CB_FAULTS;
    if (bus_error(o) || (o->RdiIrq&EPC_RDI_IRQ_OVERFLOW) || fault)
        return epc_fail(core,EPC_DMA_ERROR,VFE(EPC_BUS_IRQ_STATUS(0)),fault|o->BusIrq[0]|o->RdiIrq);
    if (o->VfeUpdate>s->Active+1 || s->Active>=0xFFFFFFF0u) return ring_sequence(r);       // nobody ordered that
    if (step>=epc_mode_table[core->Profile].GapUs || (!s->Resync && (o->VfeSof>s->Active+1 || o->FramesDone>o->VfeSof || o->VfeSof>s->Retired+2))) {
        ++s->Gaps;
        if (!s->Resync) s->ResyncUs = now;
        s->Resync = 1;
        s->Armed = 0;
        s->Latest = 4;
        s->Progress = now;
    }
    if (s->Resync) return resync(s,now,step);
    if (prior!=o->VfeSof) s->Sof[prior%4] = core->Io.NowUs(core->Io.Context);
    if (s->Active<o->VfeSof && s->Active<o->VfeUpdate) {
        status=queue_next(s);
        if (status!=EPC_OK) return status;
        s->Progress=now;
    }
    if (s->Retired<o->FramesDone && s->Retired+1<s->Active) {
        const uint32_t slot=s->Slot[s->Retired%4];
        const uint8_t* raw=r->Dma->Base+slot_offset(core,slot);
        r->Dma->SyncSlot(core->Io.Context,slot);
        if (*(const uint64_t*)(const void*)(raw+ring_bytes(core->Profile)-8)==SENTINEL64)
            return epc_fail(core,EPC_FRAME_EMPTY,slot,s->Retired);
        // Directly behind the frame, where a second one without a new address would go if the hardware counted on.
        if (*(const uint64_t*)(const void*)(raw+ring_bytes(core->Profile))!=GUARD64)
            return epc_fail(core,EPC_GUARD_BROKEN,slot_offset(core,slot)+ring_bytes(core->Profile),s->Retired);
        status=adapt(s,c,raw);
        if (status!=EPC_OK) return status;
        s->Latest=slot;
        s->Timestamp=s->Sof[s->Retired%4];
        o->Ring.Count=++s->Retired;
        s->Progress=now;
    }
    return now-s->Progress>=frame_timeout(core) ? dma_timeout(r) : EPC_OK;
}

