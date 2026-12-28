// SPDX-License-Identifier: MIT
const GUID nv12={0x3231564E,0,0x10,{0x80,0,0,0xaa,0,0x38,0x9b,0x71}};
KS_DATARANGE_VIDEO ranges[kFormats];
PKSDATARANGE rangesOf[3][3][kFormats];          // camera, pin; which ones: Offer
// Before a format is known. Each pin gets its own copy with the exact size, see Frame.
DECLARE_SIMPLE_FRAMING_EX(framing,STATIC_KSMEMORY_TYPE_KERNEL_NONPAGED,
    KSALLOCATOR_REQUIREMENTF_SYSTEM_MEMORY|KSALLOCATOR_REQUIREMENTF_PREFERENCES_ONLY,4,FILE_BYTE_ALIGNMENT,kMinBytes,kMaxBytes);
void InitRange(KS_DATARANGE_VIDEO& r,const Format& f)
{
    const LONG w=f.W,h=f.H;
    const ULONG bytes=Bytes(f);
    auto& d=r.DataRange;
    d.FormatSize=sizeof r;
    d.SampleSize=bytes;
    d.MajorFormat=KSDATAFORMAT_TYPE_VIDEO;
    d.SubFormat=nv12;
    d.Specifier=KSDATAFORMAT_SPECIFIER_VIDEOINFO;
    r.bFixedSizeSamples=TRUE;
    auto& c=r.ConfigCaps;
    c.guid=d.Specifier;
    c.InputSize=c.MinCroppingSize=c.MaxCroppingSize=c.MinOutputSize=c.MaxOutputSize={w,h};
    c.CropGranularityX=c.CropGranularityY=c.CropAlignX=c.CropAlignY=2;
    c.OutputGranularityX=c.OutputGranularityY=2;
    auto& v=r.VideoInfoHeader;
    c.MinFrameInterval=c.MaxFrameInterval=v.AvgTimePerFrame=f.Interval;
    const ULONGLONG rate=bytes*80000000ull/f.Interval;
    c.MinBitsPerSecond=c.MaxBitsPerSecond=rate>MAXLONG ? MAXLONG : static_cast<LONG>(rate);
    v.dwBitRate=static_cast<ULONG>(c.MaxBitsPerSecond);
    auto& b=v.bmiHeader;
    b.biSize=sizeof b; b.biWidth=w; b.biHeight=h; b.biPlanes=1; b.biBitCount=12;
    b.biCompression=nv12.Data1; b.biSizeImage=bytes;
}
using Connection=KS_DATAFORMAT_VIDEOINFOHEADER;
Match Verify(const Format& want,const KSDATAFORMAT& d,const KS_VIDEOINFOHEADER& v,ULONG size)
{
    const auto& b=v.bmiHeader;
    if (!IsEqualGUID(d.MajorFormat,KSDATAFORMAT_TYPE_VIDEO) || !IsEqualGUID(d.SubFormat,nv12) ||
        !IsEqualGUID(d.Specifier,KSDATAFORMAT_SPECIFIER_VIDEOINFO) || b.biSize!=sizeof b ||
        (d.SampleSize && d.SampleSize!=Bytes(want))) return Match::Bad;
    return CheckVideo(want,b.biWidth,b.biHeight,b.biCompression,b.biBitCount,b.biPlanes,b.biSizeImage,v.AvgTimePerFrame,size,sizeof(Connection));
}
NTSTATUS Intersect(PVOID,PIRP,PKSP_PIN,PKSDATARANGE request,PKSDATARANGE match,ULONG size,PVOID data,PULONG required)
{
    if (request->FormatSize<sizeof(KS_DATARANGE_VIDEO) || match->FormatSize!=sizeof(KS_DATARANGE_VIDEO)) return STATUS_NO_MATCH;
    const auto& v=reinterpret_cast<KS_DATARANGE_VIDEO*>(request)->VideoInfoHeader;
    const auto& target=reinterpret_cast<KS_DATARANGE_VIDEO*>(match)->VideoInfoHeader;
    const Format want={target.bmiHeader.biWidth,target.bmiHeader.biHeight,static_cast<unsigned>(target.AvgTimePerFrame)};
    if (v.bmiHeader.biWidth!=want.W || v.bmiHeader.biHeight!=want.H || !Near(v.AvgTimePerFrame,want.Interval)) return STATUS_NO_MATCH;
    *required=sizeof(Connection);
    switch (Verify(want,*request,v,size)) {
    case Match::Bad: return STATUS_NO_MATCH;
    case Match::Query: return STATUS_BUFFER_OVERFLOW;
    case Match::Short: return STATUS_BUFFER_TOO_SMALL;
    default: break;
    }
    if (!data) return STATUS_INVALID_PARAMETER;
    auto& result=*static_cast<Connection*>(data);
    result.DataFormat=*match;
    result.DataFormat.FormatSize=sizeof result;
    result.VideoInfoHeader=target;
    return STATUS_SUCCESS;
}
// Index in formats of what a pin is connected with, or kFormats
unsigned Negotiated(PKSPIN pin)
{
    const auto* f=reinterpret_cast<const Connection*>(pin->ConnectionFormat);
    if (!f || f->DataFormat.FormatSize<sizeof(Connection)) return kFormats;
    const auto& v=f->VideoInfoHeader;
    const unsigned format=FindFormat(Sensor(KsPinGetParentFilter(pin)),pin->Id,v.bmiHeader.biWidth,v.bmiHeader.biHeight,v.AvgTimePerFrame);
    return format<kFormats && Verify(formats[format],f->DataFormat,v,sizeof(Connection))==Match::Ok ? format : kFormats;
}
// The allocator takes the exact frame size from a descriptor of this pin alone, as the avshws sample does it.
NTSTATUS Frame(PKSPIN pin)
{
    const unsigned format=Negotiated(pin);
    if (format>=kFormats) return STATUS_NO_MATCH;
    auto status=KsEdit(pin,&pin->Descriptor,kTag);
    if (NT_SUCCESS(status)) status=KsEdit(pin,&pin->Descriptor->AllocatorFraming,kTag);
    if (!NT_SUCCESS(status)) return status;
    auto& item=const_cast<KSALLOCATOR_FRAMING_EX*>(pin->Descriptor->AllocatorFraming)->FramingItem[0];
    const ULONG bytes=Bytes(formats[format]);
    if (formats[format].W>=8000) item.Frames=1;
    item.PhysicalRange.MinFrameSize=item.PhysicalRange.MaxFrameSize=bytes;
    item.FramingRange.Range.MinFrameSize=item.FramingRange.Range.MaxFrameSize=bytes;
    item.PhysicalRange.Stepping=item.FramingRange.Range.Stepping=0;
    Guard life(lifecycle);
    wishes[Sensor(KsPinGetParentFilter(pin))][pin->Id]=format+1;
    return STATUS_SUCCESS;
}
NTSTATUS PinCreate(PKSPIN pin,PIRP) { return Frame(pin); }
// The first call, without an old format, comes before PinCreate.
NTSTATUS SetFormat(PKSPIN pin,PKSDATAFORMAT old,PKSMULTIPLE_ITEM,const KSDATARANGE*,const KSATTRIBUTE_LIST*)
{
    if (!old) return Negotiated(pin)<kFormats ? STATUS_SUCCESS : STATUS_NO_MATCH;
    return pin->DeviceState==KSSTATE_STOP ? Frame(pin) : STATUS_INVALID_DEVICE_STATE;
}
void ResetOutput(Output& o)
{
    if (o.Clock) o.Clock->Release();
    o={};
}
NTSTATUS State(PKSPIN pin,KSSTATE to,KSSTATE from)
{
    Guard life(lifecycle);
    const unsigned id=pin->Id,camera=Sensor(KsPinGetParentFilter(pin));
    auto& out=outputs[id];
    if (to==KSSTATE_STOP) {
        if (out.Pin!=pin) return STATUS_SUCCESS;
        {
            Guard lock(dataLock);
            ResetOutput(out);
            if (id==2) {
                trigger=0;
                if (settings[camera].LightOwner && !settings[camera].TorchMode) Dark(settings[camera]);
            }
        }
        if (owner.Drop(id)) Drain();
        return STATUS_SUCCESS;
    }
    const bool up=to>from;
    if (up && !powered) return STATUS_DEVICE_NOT_READY;
    bool fresh=!out.Pin;
    if (!fresh && out.Pin!=pin) return STATUS_DEVICE_BUSY;
    if (fresh) {
        if (!up) return STATUS_SUCCESS;         // on its way down after the device was stopped
        const unsigned format=Negotiated(pin);
        if (format>=kFormats) return STATUS_NO_MATCH;
        if (!owner.Claim(camera,id)) return STATUS_DEVICE_BUSY;
        revivals=0;
        Guard lock(dataLock);
        out.Pin=pin;
        out.Format=format;
        if (!NT_SUCCESS(KsPinGetReferenceClockInterface(pin,&out.Clock))) out.Clock=nullptr;
    }
    if (up && to>=KSSTATE_PAUSE) {
        NTSTATUS status=Launch(camera);
        const bool runs=NT_SUCCESS(status);
        if (runs && !Reserve(*engine,id)) status=STATUS_INSUFFICIENT_RESOURCES;
        if (!NT_SUCCESS(status)) {
            bool others=false;
            for (const auto& other : outputs) others=others || (&other!=&out && other.Prepared);
            if (!runs || !others) Drain();
            if (fresh) { ResetOutput(out); owner.Drop(id); }
            return status;
        }
    }
    Guard lock(dataLock);
    out.Run=to==KSSTATE_RUN;
    out.Prepared=to>=KSSTATE_PAUSE;
    if (id==2 && !out.Prepared) trigger=0;
    if (id==2 && out.Run && trigger==2) KeSetEvent(&ispReady,IO_NO_INCREMENT,FALSE);
    return STATUS_SUCCESS;
}
NTSTATUS PinClose(PKSPIN pin,PIRP)
{
    const auto status=State(pin,KSSTATE_STOP,pin->DeviceState);
    Guard life(lifecycle);
    wishes[Sensor(KsPinGetParentFilter(pin))][pin->Id]=0;
    return status;
}
NTSTATUS Process(PKSPIN pin)
{
    if (pin->Id==2) KeSetEvent(&ispReady,IO_NO_INCREMENT,FALSE);
    return STATUS_PENDING;
}
const KSPIN_DISPATCH pinDispatch={PinCreate,PinClose,Process,nullptr,SetFormat,State};
KSPIN_DESCRIPTOR_EX pins[3][3];                 // camera, pin
void InitPin(unsigned camera,unsigned id,const GUID& category)
{
    auto& p=pins[camera][id];
    p.Dispatch=&pinDispatch;
    auto& d=p.PinDescriptor;
    d.DataRangesCount=0;
    for (unsigned i=0;i<kFormats;++i) if (Offer(camera,id)>>i&1) rangesOf[camera][id][d.DataRangesCount++]=&ranges[i].DataRange;
    d.DataRanges=rangesOf[camera][id];
    d.DataFlow=KSPIN_DATAFLOW_OUT;
    d.Communication=KSPIN_COMMUNICATION_BOTH;
    d.Category=d.Name=&category;
    p.Flags=KSPIN_FLAG_PROCESS_IN_RUN_STATE_ONLY|(id==2 ? KSPIN_FLAG_INITIATE_PROCESSING_ON_EVERY_ARRIVAL : KSPIN_FLAG_DO_NOT_INITIATE_PROCESSING)|KSPIN_FLAG_USE_STANDARD_TRANSPORT;
    p.InstancesPossible=1;
    p.AllocatorFraming=&framing;
    p.IntersectHandler=Intersect;
}
