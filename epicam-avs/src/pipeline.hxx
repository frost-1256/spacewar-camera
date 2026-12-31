// SPDX-License-Identifier: MIT
// lifecycle serializes pin transitions and thread joins. Threads only take
// dataLock. No KS pointer survives a delivery or crosses a thread boundary.
void Deliver(Output& out,const UCHAR* bytes,unsigned seq,ULONGLONG sof)
{
    const auto& format=formats[out.Format];
    const ULONG size=Bytes(format);
    auto* leading=KsPinGetLeadingEdgeStreamPointer(out.Pin,KSSTREAM_POINTER_STATE_LOCKED);
    if (!leading) return;
    auto* h=leading->StreamHeader;
    if (!h || !leading->OffsetOut.Data || leading->OffsetOut.Remaining<size || h->FrameExtent<size) {
        KsStreamPointerSetStatusCode(leading,STATUS_BUFFER_TOO_SMALL);
        KsStreamPointerUnlock(leading,TRUE);
        return;
    }
    PKSSTREAM_POINTER clone=nullptr;
    if (!NT_SUCCESS(KsStreamPointerClone(leading,nullptr,0,&clone))) {
        if (format.W>=8000) KsStreamPointerSetStatusCode(leading,STATUS_INSUFFICIENT_RESOURCES);
        KsStreamPointerUnlock(leading,format.W>=8000 ? TRUE : FALSE);
        return;
    }
    RtlCopyMemory(clone->OffsetOut.Data,bytes,size);
    const auto now=IoNowUs(nullptr);
    LONGLONG time=out.Clock ? out.Clock->GetTime()-static_cast<LONGLONG>((now-sof)*10) : static_cast<LONGLONG>(sof*10);
    if (time<=out.Time) time=out.Time+1;
    h->DataUsed=size;
    h->PresentationTime={time,1,1};
    h->Duration=format.Interval;
    h->OptionsFlags=KSSTREAM_HEADER_OPTIONSF_SPLICEPOINT|KSSTREAM_HEADER_OPTIONSF_TIMEVALID|KSSTREAM_HEADER_OPTIONSF_DURATIONVALID;
    if (seq-out.Last!=Every(format.Interval,epc_mode_table[engine->Profile].FrameUs)) h->OptionsFlags|=KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY;
    out.Time=time;
    out.Last=seq;
    KsStreamPointerAdvanceOffsetsAndUnlock(leading,0,size,TRUE);
    KsStreamPointerDelete(clone);
}

// Takes bands until there are none left. The last thread to finish reports it.
void Work(Engine& e)
{
    const auto& job=e.Job;
    const auto& f=formats[job.Of];
    for (;;) {
        const auto band=static_cast<unsigned>(InterlockedIncrement(&e.Next)-1);
        if (band>=kBands) break;
        if (!epc_isp_render_band(job.Profile,job.Raw,job.Room,&job.Wb,0,f.W,f.H,BandStart(f.H,band),BandStart(f.H,band+1),
                                 job.Target,Bytes(f),job.Brightness)) InterlockedExchange(&e.Bad,1);
    }
    if (!InterlockedDecrement(&e.Busy)) KeSetEvent(&e.Rendered,IO_NO_INCREMENT,FALSE);
}
void HelperThread(void* param)
{
    auto& me=*static_cast<Helper*>(param);
    auto& e=*me.Of;
    for (;;) {
        KeWaitForSingleObject(&me.Go,Executive,KernelMode,FALSE,nullptr);
        if (e.Quit) break;
        Work(e);
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}
// Returns only when no helper touches the frame any more.
bool Render(Engine& e)
{
    e.Next=e.Bad=0;
    InterlockedExchange(&e.Busy,kThreads);
    for (auto& helper : e.Helpers) KeSetEvent(&helper.Go,IO_NO_INCREMENT,FALSE);
    Work(e);
    KeWaitForSingleObject(&e.Rendered,Executive,KernelMode,FALSE,nullptr);
    return !e.Bad;
}

void IspThread(void* param)
{
    auto& e=*static_cast<Engine*>(param);
    auto& live=e.Live;
    unsigned consumed=0,epoch=0;
    // A pin may be slower than the sensor.
    const auto due=[&](const Output& out) { return Due(consumed,out.Last,Every(formats[out.Format].Interval,epc_mode_table[e.Profile].FrameUs)); };
    for (;;) {
        KeWaitForSingleObject(&ispReady,Executive,KernelMode,FALSE,nullptr);
        ULONGLONG sof;
        unsigned slot,wanted=0;                 // bit = Picture
        bool capture=false;
        {
            Guard lock(dataLock);
            if (e.Hw.Abort) break;
            if (e.Switching) continue;
            if (epoch!=e.Epoch) { epoch=e.Epoch; consumed=0; }
            // Retry an already developed photo on IRP arrival, even between SOFs.
            if (trigger==2 && stillSeq && outputs[2].Run && Picture(outputs[2].Format)==e.StillOf) {
                Deliver(outputs[2],e.Still,stillSeq,stillSof);
                if (outputs[2].Last==stillSeq) trigger=0;
            }
            if (live.Latest>=4 || consumed==live.Retired) continue;
            e.Skipped+=live.Retired-consumed-1;
            consumed=live.Retired;
            sof=live.Timestamp;
            const auto& ctl=settings[e.Sensor].Control;
            const bool afReady=!waitAf || e.Sensor==EPC_FRONT || !e.Hw.Report.Af.Valid ||
                (live.Search.Serial==ctl.Serial && live.Search.Settled) || (sof>=armed && sof-armed>=3500000);
            capture=trigger==2 && !stillSeq && sof>=after && afReady;
            for (unsigned i=0;i<2;++i) if (outputs[i].Run && due(outputs[i])) wanted|=1u<<Picture(outputs[i].Format);
            if (capture) wanted|=1u<<Picture(outputs[2].Format);
            for (unsigned i=0;i<kFormats;++i) if (!e.Frames[i]) wanted&=~(1u<<i);
            if (!wanted) continue;
            live.Held=slot=live.Latest;
            e.Job.Wb=live.Isp;
            e.Job.Brightness=settings[e.Sensor].Brightness;
        }
        e.Job.Raw=e.Dma.Base+EPC_FRAME_OFFSET+slot*e.Layout.Stride;
        const auto begin=IoNowUs(nullptr);
        for (unsigned i=0;i<kFormats;++i) {
            if (!(wanted&(1u<<i))) continue;
            e.Job.Of=i;
            e.Job.Profile=e.Profile;
            e.Job.Room=e.Layout.Room;
            e.Job.Target=e.Frames[i];
            if (!Render(e)) wanted&=~(1u<<i);
        }
        const auto elapsed=IoNowUs(nullptr)-begin;
        ++e.Conversions;
        e.ConvertUs+=elapsed;
        if (elapsed>e.PeakUs) e.PeakUs=elapsed;
        Guard lock(dataLock);
        live.Held=4;
        if (e.Hw.Abort) continue;
        const auto ready=[&](const Output& out) { return (wanted&(1u<<Picture(out.Format)))!=0; };
        for (unsigned i=0;i<2;++i) if (outputs[i].Run && due(outputs[i]) && ready(outputs[i])) Deliver(outputs[i],e.Frames[Picture(outputs[i].Format)],consumed,sof);
        auto& photo=outputs[2];
        if (trigger==2 && !stillSeq && capture && ready(photo)) {
            const unsigned of=Picture(photo.Format);
            if (photo.Run) Deliver(photo,e.Frames[of],consumed,sof);
            if (photo.Last==consumed) trigger=0;
            else if (e.Still && e.StillOf==of) {
                RtlCopyMemory(e.Still,e.Frames[of],Bytes(formats[of]));
                stillSeq=consumed;
                stillSof=sof;
            }
        }
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

// Under lifecycle, with an engine: memory for what this pin has negotiated. Frames stay until the engine ends.
bool Reserve(Engine& e,unsigned pin)
{
    const unsigned of=Picture(outputs[pin].Format);
    if (formats[of].W>=8000) return true;
    const ULONG bytes=Bytes(formats[of]);
    if (!e.Frames[of]) {
        auto* frame=static_cast<UCHAR*>(ExAllocatePool2(POOL_FLAG_NON_PAGED,bytes,kTag));
        if (!frame) return false;
        Guard lock(dataLock);
        e.Frames[of]=frame;
    }
    if (pin==2 && (!e.Still || e.StillOf!=of)) {
        auto* still=static_cast<UCHAR*>(ExAllocatePool2(POOL_FLAG_NON_PAGED,bytes,kTag));
        if (!still) return false;
        UCHAR* old;
        {
            Guard lock(dataLock);
            old=e.Still;
            e.Still=still;
            e.StillOf=of;
            stillSeq=0;
        }
        if (old) ExFreePoolWithTag(old,kTag);
    }
    return true;
}
void Revive();

epc_io Adapter(DeviceContext& hw)
{
    return {&hw,IoRead,IoWrite,IoDelayUs,IoNowUs,IoCancelled,IoBarrier,IoSyncBuffer};
}
// Only the poller changes mappings. The ISP is excluded while Switching,
// and the poller waits for the last preview band to let go of its slot.
bool MapFrames(Engine& e,const epc_layout& layout)
{
    auto& h=e.Hw;
    RtlZeroMemory(&h.Report,sizeof h.Report);
    h.Report.Quiet=1;
    if (!AllocateMapped(&h,layout.Size)) return false;
    for (unsigned i=0;i<layout.Slots;++i) {
        auto* raw=static_cast<UCHAR*>(h.Buffer)+EPC_FRAME_OFFSET+i*layout.Stride;
        h.Slots[i]=IoAllocateMdl(raw,layout.Room,FALSE,FALSE,nullptr);
        if (!h.Slots[i]) return false;
        MmBuildMdlForNonPagedPool(h.Slots[i]);
    }
    if (!smmu::Open(&h.Client,&h.Report.Provider) ||
        !smmu::Map(&h.Client,Adapter(h),h.Mdl,layout.Size,&h.Report.Mapping)) return false;
    e.Dma={static_cast<UCHAR*>(h.Buffer),h.Report.Mapping.AddressLow,1,layout.Size,SyncSlot};
    return e.Dma.Address==0x100000;
}

void Pulse(void* context)
{
    auto& e=*static_cast<Engine*>(context);
    auto& shot=e.Pending;
    {
        Guard lock(dataLock);
        if (e.Hw.Abort || trigger!=3 || !outputs[2].Run) return;
    }
    if (shot.Mode==1 || (shot.Mode==4 && shot.Mean<75))
        (void)Illuminate(SendLight,Flash,shot.Mode,shot.Mean);
    shot.Started=IoNowUs(nullptr);
}

bool SingleShot(Engine& e)
{
    auto& h=e.Hw;
    auto& r=h.Report;
    auto& shot=e.Pending;
    const unsigned profile=epc_profile_of(e.Sensor,1);
    const auto io=Adapter(h);
    const auto started=IoNowUs(nullptr);
    epc_layout layout;
    const epc_still preview={e.Live.Isp,e.Live.GainQ8,r.Af.CurrentDac,nullptr,nullptr,nullptr};
    const auto search=e.Live.Search;
    const auto meter=e.Live.Meter;
    const auto aeActive=e.Live.AeActive;
    epc_layout_of(profile,0,&layout);
    epc_stream_stop(&e.Live);
    if (!r.Quiet) return false;
    Release(&h,io,&r.Mapping);
    if (Unsafe(r.Quiet!=0,h.Stuck,r.Mapping.Unwind.Status) || h.Abort) return false;

    UCHAR* image=nullptr;
    bool good=false;
    NTSTATUS failure=STATUS_INSUFFICIENT_RESOURCES;
    if (!r.Teardown.Status && MapFrames(e,layout)) {
        if (e.Sensor==EPC_WIDE) shot.Control.Qsc=&e.Qsc;
        shot.Control.BeforeStream=Pulse;
        shot.Control.Context=&e;
        epc_run_still(&h.Core,&io,e.Sensor,&shot.Control,&e.Dma,&h.Smmu,&r);
        if (shot.Control.Qsc) DbgPrintEx(DPFLTR_IHVDRIVER_ID,DPFLTR_INFO_LEVEL,
            "EpiCamAvs QSC valid=%u read_us=%u upload_us=%u\n",e.Qsc.Valid,e.Qsc.ReadUs,e.Qsc.UploadUs);
        if (shot.Started && (shot.Mode==1 || (shot.Mode==4 && shot.Mean<75))) {
            Guard lock(dataLock);
            Dark(settings[e.Sensor]);
        }
        good=GoodStill(r) && shot.Started && !r.RxCrc;
        if (!good) failure=STATUS_IO_DEVICE_ERROR;
    }
    if (!r.Quiet) return false;
    if (h.Mdl) {
        // Keep cached RAW until development, but remove camera access first.
        if (!smmu::Unmap(&h.Client,io,&r.Mapping)) { h.Stuck=true; return false; }
        smmu::Close(&h.Client);
        if (r.Mapping.Unwind.Status) failure=STATUS_IO_DEVICE_ERROR;
        if (good && !r.Mapping.Unwind.Status && !h.Abort) {
            image=static_cast<UCHAR*>(ExAllocatePool2(POOL_FLAG_NON_PAGED,Bytes(formats[shot.Of]),kTag));
            if (image) {
                e.Job={e.Dma.Base+EPC_FRAME_OFFSET,shot.Control.Isp,shot.Of,profile,layout.Room,image,shot.Brightness};
                good=Render(e);
                if (!good) failure=STATUS_IO_DEVICE_ERROR;
            }
        }
        FreeMapped(&h);
    }
    bool delivered=false;
    {
        Guard lock(dataLock);
        auto& photo=outputs[2];
        if (!h.Abort && trigger==3 && photo.Run && photo.Format==shot.Of) {
            if (good && image) {
                const unsigned seq=photo.Last+1;
                Deliver(photo,image,seq,shot.Started+epc_mode_table[profile].FrameUs);
                delivered=photo.Last==seq;
            } else {
                auto* leading=KsPinGetLeadingEdgeStreamPointer(photo.Pin,KSSTREAM_POINTER_STATE_LOCKED);
                if (leading) {
                    KsStreamPointerSetStatusCode(leading,failure);
                    KsStreamPointerUnlock(leading,TRUE);
                }
            }
        }
        trigger=0;
        for (unsigned i=0;i<2;++i) outputs[i].Last=0xFFFFFFF0;
    }
    if (image) ExFreePoolWithTag(image,kTag);
    DbgPrintEx(DPFLTR_IHVDRIVER_ID,DPFLTR_INFO_LEVEL,
        "EpiCamAvs still camera=%lu delivered=%u us=%llu frames=%u crc=%x result=%u teardown=%u head=%u tail=%u gfsr=%x fsr=%x unmap=%u\n",
        e.Sensor,static_cast<unsigned>(delivered),IoNowUs(nullptr)-started,r.FramesDone,r.RxCrc,r.Result.Status,r.Teardown.Status,
        r.Frame.HeadBad,r.Frame.TailBad,r.GateAfter.Bank.Gfsr,r.GateAfter.Bank.Fsr,r.Mapping.Unwind.Status);
    if (h.Abort || r.Mapping.Unwind.Status || !MapFrames(e,e.Layout)) return false;
    if (epc_stream_resume(&e.Live,&h.Core,&io,e.Profile,&e.Dma,&h.Smmu,&r,&preview)!=EPC_OK) return false;
    e.Live.Search=search;
    e.Live.Search.Changed=0;
    e.Live.Meter=meter;
    e.Live.AeActive=aeActive;
    return true;
}

void PollThread(void* param)
{
    auto& e=*static_cast<Engine*>(param);
    auto& h=e.Hw;
    auto& live=e.Live;
    auto& s=settings[e.Sensor];
    auto io=Adapter(h);
    KeSetPriorityThread(KeGetCurrentThread(),LOW_REALTIME_PRIORITY-1);
    if (e.HasSeed) {
        e.Failed=epc_stream_resume(&live,&h.Core,&io,e.Profile,&e.Dma,&h.Smmu,&h.Report,&e.Seed.Still)!=EPC_OK;
        if (!e.Failed) {
            const auto pauseFrames=live.Search.Pause;
            live.AeActive=e.Seed.AeActive;
            live.Meter=e.Seed.Meter;
            if (e.Sensor!=EPC_FRONT && e.Seed.Still.Dac && e.Seed.Search.Phase) {
                live.Search=e.Seed.Search;
                live.Search.Pause=pauseFrames;
                live.Search.Changed=0;
                if (live.Search.Serial==s.Control.Serial && live.Search.Settled)
                    s.State=live.Search.Phase==EPC_SEARCH_DONE && !live.Search.Score ? 4u : 3u;
            }
        }
    } else {
        e.Failed=epc_stream_start(&live,&h.Core,&io,e.Profile,&e.Dma,&h.Smmu,&h.Report)!=EPC_OK;
    }
    e.StartStatus=e.Failed ? STATUS_IO_DEVICE_ERROR : STATUS_SUCCESS;
    KeSetEvent(&e.Started,IO_NO_INCREMENT,FALSE);
    const LONGLONG pause=epc_mode_table[e.Profile].FrameUs<20000 ? -5000 : -10000;     // 60 and 120 frames: twice as often
    while (!e.Failed && !h.Abort) {
        bool take;
        {
            Guard lock(dataLock);
            const auto now=IoNowUs(nullptr);
            if (trigger==3 && !e.Switching && now>=armed && now-armed>=4000000) trigger=0;
            if (trigger==3 && outputs[2].Run) {
                const bool afBusy=e.Sensor!=EPC_FRONT && h.Report.Af.Valid &&
                    !(live.Search.Serial==s.Control.Serial && live.Search.Settled) &&
                    (now<armed || now-armed<3500000);
                // Wait for a KS destination (and any active AF sweep) before interrupting preview.
                // Do not hold a stream pointer across the hardware transition.
                if (!afBusy) {
                    auto* leading=KsPinGetLeadingEdgeStreamPointer(outputs[2].Pin,KSSTREAM_POINTER_STATE_LOCKED);
                    if (leading) {
                        KsStreamPointerUnlock(leading,FALSE);
                        e.Pending.Mean=live.Meter.Y;
                        e.Pending.Control.Isp=live.Isp;
                        e.Pending.Control.Isp.Lines=StillLines(e.Profile,epc_profile_of(e.Sensor,1),live.Isp.Lines);
                        e.Pending.Control.GainQ8=live.GainQ8;
                        e.Pending.Control.Dac=h.Report.Af.CurrentDac;
                        e.Switching=true;
                    }
                }
            }
            if (trigger!=3 || !outputs[2].Run) e.Switching=false;
            const auto old=live.Retired;
            s.Control.Freeze=trigger==1 || (trigger==2 && !waitAf && now<after+150000);
            if (epc_stream_step(&live,&s.Control)!=EPC_OK) { e.Failed=true; break; }
            if (old!=live.Retired) {
                if (e.Sensor && live.Search.Serial==s.Control.Serial) {
                    s.State=live.Search.Settled ? (live.Search.Phase==EPC_SEARCH_DONE && !live.Search.Score ? 4u : 3u) : 2u;
                    if (live.Search.Settled) Finish(s,s.State==4 ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS);
                }
                KeSetEvent(&ispReady,IO_NO_INCREMENT,FALSE);
            }
            take=e.Switching && live.Held==EPC_SLOT_COUNT;
        }
        if (take) {
            const bool resumed=SingleShot(e);
            Guard lock(dataLock);
            if (!resumed) { e.Failed=true; break; }
            ++e.Epoch;
            e.Switching=false;
            continue;
        }
        PVOID wait[]={&e.Exit,h.PollTimer};
        ExSetTimer(h.PollTimer,pause,0,nullptr);
        if (KeWaitForMultipleObjects(2,wait,WaitAny,Executive,KernelMode,FALSE,nullptr,nullptr)==STATUS_WAIT_0) break;
    }
    const bool asked=InterlockedExchange(&h.Abort,1)!=0;
    KeSetEvent(&ispReady,IO_NO_INCREMENT,FALSE);
    ZwWaitForSingleObject(e.Isp,FALSE,nullptr);
    {
        Guard lock(dataLock);
        // Snapshot BEFORE epc_stream_stop() calls af_stop(), which parks h.Report.Af.CurrentDac at Infinity.
        if (live.Retired || e.HasSeed) {
            auto& saved=s.Saved;
            if (live.Retired) {
                saved.Still={live.Isp,live.GainQ8,h.Report.Af.CurrentDac,nullptr,nullptr,nullptr};
                saved.Search=live.Search;
                saved.Meter=live.Meter;
                saved.AeActive=live.AeActive;
                saved.Profile=e.Profile;
            } else {
                saved=e.Seed;
            }
            saved.AtUs=IoNowUs(nullptr);
            saved.Valid=true;
        }
        Dark(s);
        trigger=0;
        Finish(s,e.Failed ? STATUS_IO_DEVICE_ERROR : STATUS_CANCELLED);
        s.State=e.Failed ? 4u : 0u;
    }
    epc_stream_stop(&live);
    // Also unwind on a fault if the client never sends a subsequent STOP.
    if (!h.Stuck && h.Report.Quiet && h.Mdl) Release(&h,io,&h.Report.Mapping);
    // The pins still wait for pictures.
    if (!asked && e.Failed && NT_SUCCESS(e.StartStatus)) {
        if (live.Retired>300) revivals=0;       // it had been running well
        Revive();
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

void Drain()
{
    Engine* e=engine;
    if (!e) return;
    auto& h=e->Hw;
    InterlockedExchange(&h.Abort,1);
    KeSetEvent(&e->Exit,IO_NO_INCREMENT,FALSE);
    KeSetEvent(&ispReady,IO_NO_INCREMENT,FALSE);
    HANDLE threads[]={e->Poll,e->Isp};
    for (HANDLE thread : threads) if (thread) {
        ZwWaitForSingleObject(thread,FALSE,nullptr);
        ZwClose(thread);
    }
    e->Quit=true;                               // only now nobody gives them work any more
    for (auto& helper : e->Helpers) if (helper.Thread) {
        KeSetEvent(&helper.Go,IO_NO_INCREMENT,FALSE);
        ZwWaitForSingleObject(helper.Thread,FALSE,nullptr);
        ZwClose(helper.Thread);
    }
    if (h.PollTimer) ExDeleteTimer(h.PollTimer,TRUE,TRUE,nullptr);
    if (!h.Stuck && h.Mdl && h.Report.Quiet) Release(&h,Adapter(h),&h.Report.Mapping);
    const auto& r=h.Report;
    DbgPrintEx(DPFLTR_IHVDRIVER_ID,DPFLTR_INFO_LEVEL,
        "EpiCamAvs camera=%lu mode=%u frames=%u gaps=%u skipped=%llu conversions=%llu avg_us=%llu peak_us=%llu "
        "result=%u at=%x value=%x teardown=%u quiet=%u parked=%u head=%u tail=%u gfsr=%x fsr=%x unmap=%u kept=%u\n",
        e->Sensor,epc_mode_table[e->Profile].Stock,e->Live.Retired,e->Live.Gaps,e->Skipped,e->Conversions,e->Conversions ? e->ConvertUs/e->Conversions : 0,e->PeakUs,
        r.Result.Status,r.Result.Address,r.Result.Value,r.Teardown.Status,r.Quiet,r.Af.Parked,r.Frame.HeadBad,r.Frame.TailBad,
        r.GateAfter.Bank.Gfsr,r.GateAfter.Bank.Fsr,r.Mapping.Unwind.Status,static_cast<unsigned>(!r.Quiet || h.Stuck));
    for (auto* frame : e->Frames) if (frame) ExFreePoolWithTag(frame,kTag);
    if (e->Still) ExFreePoolWithTag(e->Still,kTag);
    Unmap(&h);
    engine=nullptr;
    // Any other failure of the teardown is only reported: the next start checks clocks, pins and the bank again.
    if (Unsafe(r.Quiet!=0,h.Stuck,r.Mapping.Unwind.Status)) poisoned=true;
    if (r.Quiet && !h.Stuck) ExFreePoolWithTag(e,kTag); // otherwise retain MDL, CB19 and provider reference until reboot
}

// A kernel handle: the thread is waited for and closed from other processes than the one that starts the camera.
NTSTATUS Spawn(HANDLE* thread,PKSTART_ROUTINE routine,void* context)
{
    OBJECT_ATTRIBUTES attributes;
    InitializeObjectAttributes(&attributes,nullptr,OBJ_KERNEL_HANDLE,nullptr,nullptr);
    return PsCreateSystemThread(thread,SYNCHRONIZE,&attributes,nullptr,nullptr,routine,context);
}

NTSTATUS Launch(unsigned camera)
{
    if (poisoned) return STATUS_DEVICE_HARDWARE_ERROR;
    Needs needs{};
    for (unsigned wish : wishes[camera]) if (wish) needs.Add(formats[wish-1]);
    const auto profile=epc_profile_of(camera,Select(camera,needs)+1);
    const bool single=wishes[camera][2] && formats[wishes[camera][2]-1].W>=8000;
    if (engine && !engine->Hw.Abort && (engine->Profile==profile || (!single && Covers(engine->Profile,needs)))) return STATUS_SUCCESS;
    const bool switching=engine && !engine->Hw.Abort && engine->Sensor==camera;
    Drain();                                    // one that has failed, or whose mode is too small for a new pin
    if (poisoned) return STATUS_DEVICE_HARDWARE_ERROR;
    auto* e=static_cast<Engine*>(ExAllocatePool2(POOL_FLAG_NON_PAGED,sizeof(Engine),kTag));
    if (!e) return STATUS_INSUFFICIENT_RESOURCES;
    engine=e;
    e->Sensor=camera;
    e->Profile=profile;
    epc_layout_of(profile,1,&e->Layout);
    {
        Guard lock(dataLock);
        auto& s=settings[camera];
        s.Profile=profile;
        if (s.Control.Lines) s.Control.Lines=LinesOf(profile,s.Exposure);       // the same time in other lines
        const auto now=IoNowUs(nullptr);
        if (s.Saved.Valid && (switching || (now>=s.Saved.AtUs && now-s.Saved.AtUs<=5000000ull))) {
            e->Seed=s.Saved;
            if (s.Control.Lines) e->Seed.Still.Isp.Lines=s.Control.Lines;
            else if (s.Saved.Still.Isp.Lines) e->Seed.Still.Isp.Lines=StillLines(s.Saved.Profile,profile,s.Saved.Still.Isp.Lines);
            if (s.Control.GainQ8) e->Seed.Still.GainQ8=s.Control.GainQ8;
            if (!e->Seed.Still.GainQ8) e->Seed.Still.GainQ8=512;
            e->Seed.Still.Isp.Gain=epc_gain_code(camera,e->Seed.Still.GainQ8);
            if (s.Control.Kelvin) {
                const ULONG k=s.Control.Kelvin<2500 ? 2500 : s.Control.Kelvin>8000 ? 8000 : s.Control.Kelvin;
                e->Seed.Still.Isp.Red=4096+(k-2500)*4096/5500;
                e->Seed.Still.Isp.Green=4096;
                e->Seed.Still.Isp.Blue=4096+(8000-k)*6144/5500;
            }
            e->Seed.Profile=profile;
            if (s.Saved.Profile!=profile && e->Seed.Search.Phase==EPC_SEARCH_DONE && e->Seed.Search.Settled)
                e->Seed.Search.Rebase=1;
            e->HasSeed=true;
        }
    }
    KeClearEvent(&ispReady);
    KeInitializeEvent(&e->Exit,NotificationEvent,FALSE);
    KeInitializeEvent(&e->Started,NotificationEvent,FALSE);
    auto& h=e->Hw;
    h.Report.Quiet=1;
    h.PollTimer=ExAllocateTimer(nullptr,nullptr,EX_TIMER_HIGH_RESOLUTION);
    KeInitializeEvent(&e->Rendered,SynchronizationEvent,FALSE);
    for (auto& helper : e->Helpers) {
        helper.Of=e;
        KeInitializeEvent(&helper.Go,SynchronizationEvent,FALSE);
    }
    {
        Guard lock(dataLock);
        for (auto& out : outputs) if (out.Last) out.Last=0xFFFFFFF0;        // the count starts again: a discontinuity
    }
    for (unsigned pin=0;pin<3;++pin) if (outputs[pin].Prepared && !Reserve(*e,pin)) return STATUS_INSUFFICIENT_RESOURCES;
    const auto io=Adapter(h);
    if (!h.PollTimer || !MapFor(&h,EPC_MODE_CAPTURE,camera,EPC_STREAM_FLAGS(camera)) ||
        !MapFrames(*e,e->Layout)) return STATUS_INSUFFICIENT_RESOURCES;
    NTSTATUS status=STATUS_SUCCESS;
    for (auto& helper : e->Helpers)
        if (NT_SUCCESS(status)) status=Spawn(&helper.Thread,HelperThread,&helper);
    if (NT_SUCCESS(status)) status=Spawn(&e->Isp,IspThread,e);
    if (NT_SUCCESS(status)) status=Spawn(&e->Poll,PollThread,e);
    if (!NT_SUCCESS(status)) return status;
    KeWaitForSingleObject(&e->Started,Executive,KernelMode,FALSE,nullptr);
    return e->StartStatus;
}

// Starts the engine again for pins that kept running: after a sleep, or after a failure that left nothing unsafe behind.
// Not on the thread that asks. The work item holds the device object.
IO_WORKITEM_ROUTINE ReviveRoutine;
void ReviveRoutine(PDEVICE_OBJECT,PVOID context)
{
    for (unsigned attempt=0;attempt<4;++attempt) {
        if (attempt) {
            LARGE_INTEGER due;
            due.QuadPart=-5000000;              // the provider may still be on its way back
            (void)KeDelayExecutionThread(KernelMode,FALSE,&due);
        }
        Guard life(lifecycle);
        bool waiting=false;
        for (const auto& out : outputs) waiting=waiting || out.Prepared;
        if (!powered || !waiting || poisoned || (engine && !engine->Hw.Abort)) break;
        if (NT_SUCCESS(Launch(owner.Sensor))) break;
        Drain();
    }
    IoFreeWorkItem(static_cast<PIO_WORKITEM>(context));
}
void Revive()
{
    if (revivals>=kRevivals) return;
    PIO_WORKITEM item=IoAllocateWorkItem(activeDevice->FunctionalDeviceObject);
    if (!item) return;
    ++revivals;
    IoQueueWorkItem(item,ReviveRoutine,DelayedWorkQueue,item);
}
