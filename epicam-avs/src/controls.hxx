// SPDX-License-Identifier: MIT
using Header=KSCAMERA_EXTENDEDPROP_HEADER;
using Proc=KSCAMERA_EXTENDEDPROP_VIDEOPROCSETTING;
using Value=KSCAMERA_EXTENDEDPROP_VALUE;
using Mode=KSCAMERA_EXTENDEDPROP_PHOTOMODE;
static_assert(Photo==KSPROPERTY_CAMERACONTROL_EXTENDED_PHOTOMODE && Focus==KSPROPERTY_CAMERACONTROL_EXTENDED_FOCUSMODE &&
              FocusState==KSPROPERTY_CAMERACONTROL_EXTENDED_FOCUSSTATE && Torch==KSPROPERTY_CAMERACONTROL_EXTENDED_TORCHMODE &&
              Flash==KSPROPERTY_CAMERACONTROL_EXTENDED_FLASHMODE);
ULONG Capacity(PIRP irp) { return IoGetCurrentIrpStackLocation(irp)->Parameters.DeviceIoControl.OutputBufferLength; }
NTSTATUS Need(PIRP irp,ULONG size)
{
    irp->IoStatus.Information=size;
    return Capacity(irp)>=size ? STATUS_SUCCESS : Capacity(irp) ? STATUS_BUFFER_TOO_SMALL : STATUS_BUFFER_OVERFLOW;
}
NTSTATUS Extended(PIRP irp,PKSIDENTIFIER prop,PVOID buffer)
{
    auto* f=KsGetFilterFromIrp(irp);
    unsigned camera=Sensor(f),id=prop->Id;
    auto& s=settings[camera];
    auto& c=s.Control;
    const ULONG size=sizeof(Header)+(id==Photo ? sizeof(Mode) : id==Focus ? sizeof(Proc) : sizeof(Value));
    const bool set=(prop->Flags&KSPROPERTY_TYPE_SET)!=0;
    auto status=Need(irp,size);
    if (!NT_SUCCESS(status)) return status;
    auto* h=static_cast<Header*>(buffer);
    if (!h || KeGetCurrentIrql()!=PASSIVE_LEVEL) return STATUS_INVALID_PARAMETER;
    auto* p=reinterpret_cast<Proc*>(h+1);
    const ULONG pin=id==Photo ? 2u : MAXULONG;
    Guard life(lifecycle);
    // A cold EpiFlash open must not hold the ring mutex across file I/O.
    if (set && id==Torch) {
        if (h->Version!=1 || h->PinId!=pin || h->Size!=size || h->Result || !ValidMode(camera,id,h->Flags,true))
            return STATUS_INVALID_PARAMETER;
        const auto mode=static_cast<unsigned>(h->Flags);
        if (!engine || engine->Sensor!=camera || engine->Hw.Abort) return mode ? STATUS_DEVICE_NOT_READY : STATUS_SUCCESS;
        status=Illuminate(SendLight,Torch,mode,0);
        Guard lock(dataLock);
        if (engine->Hw.Abort) { Dark(s); return STATUS_DEVICE_NOT_READY; }
        s.TorchMode=NT_SUCCESS(status) && mode;
        s.LightOwner=s.TorchMode ? f : nullptr;
        return status;
    }
    Guard lock(dataLock);
    if (set) {
        if (h->Version!=1 || (id==Photo ? !PhotoScope(h->PinId) : h->PinId!=pin) || h->Size!=size || h->Result) return STATUS_INVALID_PARAMETER;
        auto flags=h->Flags;
        if (id==Focus && flags==KSCAMERA_EXTENDEDPROP_FLAG_CANCELOPERATION) {
            if (s.Pending && s.Pending!=f) return STATUS_DEVICE_BUSY;
            c.FocusMode=EPC_LOCK; ++c.Serial;
            Finish(s,STATUS_CANCELLED);
            return STATUS_SUCCESS;
        }
        if (!ValidMode(camera,id,flags,true)) return STATUS_INVALID_PARAMETER;
        if (id==Photo) {
            const auto* mode=reinterpret_cast<Mode*>(h+1);
            if (mode->RequestedHistoryFrames || mode->SubMode || mode->Reserved) return STATUS_INVALID_PARAMETER;
            Notify(f,id);
        } else if (id==Flash) s.FlashMode=static_cast<ULONG>(flags);
        else if (id==Focus) {
            if (flags==2 && p->VideoProc.Value.ul>1000) return STATUS_INVALID_PARAMETER;
            if (flags!=256 && (!engine || engine->Sensor!=camera || engine->Hw.Abort)) return STATUS_DEVICE_NOT_READY;
            Finish(s,STATUS_CANCELLED);
            c.FocusMode=flags==1 ? EPC_AUTO : flags==2 ? EPC_MANUAL : flags==4 ? EPC_LOCK : EPC_CONTINUOUS;
            if (flags==2) c.Focus=p->VideoProc.Value.ul;
            ++c.Serial;
            s.State=2;
            s.Result=0;
            if (flags==256) Notify(f,id); else s.Pending=f;
        }
        return status;
    }
    RtlZeroMemory(h,size);
    h->Version=1;
    h->Size=size;
    h->PinId=pin;
    if (id==Photo) h->Capability=KSCAMERA_EXTENDEDPROP_CAPS_ASYNCCONTROL;
    if (id==Torch) { h->Capability=1; h->Flags=s.TorchMode; }
    if (id==Flash) { h->Capability=5; h->Flags=s.FlashMode; }
    if (id==FocusState) h->Flags=s.State;
    if (id==Focus) {
        h->Capability=KSCAMERA_EXTENDEDPROP_CAPS_ASYNCCONTROL|KSCAMERA_EXTENDEDPROP_CAPS_CANCELLABLE|0x107;
        h->Flags=c.FocusMode==EPC_AUTO ? 1 : c.FocusMode==EPC_MANUAL ? 2 : c.FocusMode==EPC_LOCK ? 4 : 256;
        h->Result=s.Result;
        p->Max=1000; p->Step=1;
        p->VideoProc.Value.ul=c.Focus;
    }
    return STATUS_SUCCESS;
}

enum Setting { Exposure, Lens, Gain, White, Bright };
struct Bounds { LONG Low,High,Default; };
constexpr Bounds limits[]={{-14,-5,-6},{0,1000,0},{256,4096,256},{2500,8000,5000},{-100,100,0}};
Setting Kind(PKSIDENTIFIER p)
{
    if (IsEqualGUID(p->Set,PROPSETID_VIDCAP_CAMERACONTROL)) return p->Id==KSPROPERTY_CAMERACONTROL_EXPOSURE ? Exposure : Lens;
    return p->Id==KSPROPERTY_VIDEOPROCAMP_GAIN ? Gain : p->Id==KSPROPERTY_VIDEOPROCAMP_WHITEBALANCE ? White : Bright;
}
NTSTATUS Support(PIRP irp,PKSIDENTIFIER prop,PVOID buffer)
{
    auto status=Need(irp,sizeof(ULONG));
    if (!NT_SUCCESS(status)) return status;
    struct Description {
        KSPROPERTY_DESCRIPTION D;
        KSPROPERTY_MEMBERSHEADER Range;
        KSPROPERTY_STEPPING_LONG Steps;
        KSPROPERTY_MEMBERSHEADER Default;
        LONG Initial;
    } desc{};
    auto b=limits[Kind(prop)];
    if (Kind(prop)==Gain) b.High=EPC_LIVE_GAIN_MAX(Sensor(KsGetFilterFromIrp(irp)));
    auto& d=desc.D;
    d.AccessFlags=KSPROPERTY_TYPE_GET|KSPROPERTY_TYPE_SET|KSPROPERTY_TYPE_BASICSUPPORT;
    d.DescriptionSize=sizeof desc;
    d.PropTypeSet.Set=KSPROPTYPESETID_General;
    d.PropTypeSet.Id=3; // VT_I4
    d.MembersListCount=2;
    desc.Range={KSPROPERTY_MEMBER_STEPPEDRANGES,sizeof(desc.Steps),1,0};
    desc.Steps.SteppingDelta=1;
    desc.Steps.Bounds.SignedMinimum=b.Low;
    desc.Steps.Bounds.SignedMaximum=b.High;
    desc.Default={KSPROPERTY_MEMBER_VALUES,sizeof(LONG),1,KSPROPERTY_MEMBER_FLAG_DEFAULT};
    desc.Initial=b.Default;
    const ULONG n=Capacity(irp)>=sizeof desc ? sizeof desc : Capacity(irp)>=sizeof d ? sizeof d : sizeof(ULONG);
    RtlCopyMemory(buffer,&desc,n);
    irp->IoStatus.Information=n;
    return STATUS_SUCCESS;
}
using LegacyData=KSPROPERTY_CAMERACONTROL_S;
NTSTATUS Legacy(PIRP irp,PKSIDENTIFIER prop,PVOID buffer)
{
    auto status=Need(irp,sizeof(LegacyData));
    if (!NT_SUCCESS(status)) return status;
    const unsigned camera=Sensor(KsGetFilterFromIrp(irp));
    const Setting k=Kind(prop);
    auto b=limits[k];
    if (k==Gain) b.High=EPC_LIVE_GAIN_MAX(camera);
    auto& v=*static_cast<LegacyData*>(buffer);
    Guard lock(dataLock);
    auto& s=settings[camera];
    auto& c=s.Control;
    if (prop->Flags&KSPROPERTY_TYPE_SET) {
        const bool automatic=v.Flags==1;
        if ((!automatic && (v.Flags!=2 || v.Value<b.Low || v.Value>b.High)) || (automatic && k==Bright)) return STATUS_INVALID_PARAMETER;
        const unsigned n=automatic ? 0 : static_cast<unsigned>(v.Value);
        if (k==Exposure) {
            if (!automatic) s.Exposure=v.Value;
            c.Lines=automatic ? 0 : LinesOf(s.Profile,v.Value);
        }
        if (k==Lens) {
            Finish(s,STATUS_CANCELLED);
            c.FocusMode=automatic ? EPC_AUTO : EPC_MANUAL; c.Focus=n; ++c.Serial;
        }
        if (k==Gain) c.GainQ8=n;
        if (k==White) c.Kelvin=n;
        if (k==Bright) s.Brightness=v.Value;
    } else {
        v.Property=*prop;
        v.Capabilities=k==Bright ? 2 : 3;
        const bool automatic=k==Exposure ? !c.Lines : k==Lens ? c.FocusMode!=EPC_MANUAL : k==Gain ? !c.GainQ8 : k==White && !c.Kelvin;
        v.Flags=automatic ? 1 : 2;
        v.Value=automatic ? b.Default : k==Exposure ? s.Exposure : k==Bright ? s.Brightness :
            static_cast<LONG>(k==Lens ? c.Focus : k==Gain ? c.GainQ8 : c.Kelvin);
    }
    return STATUS_SUCCESS;
}

NTSTATUS Trigger(PIRP irp,PKSIDENTIFIER prop,PVOID buffer)
{
    using VC=KSPROPERTY_VIDEOCONTROL_MODE_S;
    auto status=Need(irp,sizeof(VC));
    if (!NT_SUCCESS(status)) return status;
    const ULONG index=reinterpret_cast<VC*>(prop)->StreamIndex;
    if (index>=3) return STATUS_INVALID_PARAMETER;
    auto& v=*static_cast<VC*>(buffer);
    Guard life(lifecycle);
    if (prop->Flags&KSPROPERTY_TYPE_SET) {
        if (index!=2 || !ValidTrigger(v.Mode)) return STATUS_INVALID_PARAMETER;
        auto* filter=KsGetFilterFromIrp(irp);
        const auto camera=Sensor(filter);
        auto& s=settings[camera];
        unsigned mode,mean;
        {
            Guard lock(dataLock);
            if (!v.Mode) {
                if (outputs[2].Pin && KsPinGetParentFilter(outputs[2].Pin)==filter) trigger=0;
                return STATUS_SUCCESS;
            }
            if (!outputs[2].Prepared || KsPinGetParentFilter(outputs[2].Pin)!=filter ||
                !engine || engine->Hw.Abort) return STATUS_DEVICE_NOT_READY;
            const auto now=IoNowUs(nullptr);
            if (engine->Switching || !CanArm(trigger,now,armed)) return STATUS_DEVICE_BUSY;
            armed=now;
            stillSeq=0;
            trigger=1;
            mode=s.FlashMode;
            mean=engine->Live.Meter.Y;
            if (formats[outputs[2].Format].W>=8000) {
                auto& e=*engine;
                auto& shot=e.Pending;
                shot={};
                shot.Of=outputs[2].Format;
                shot.Mode=mode;
                shot.Mean=mean;
                shot.Brightness=s.Brightness;
                shot.Control.Isp=e.Live.Isp;
                shot.Control.Isp.Lines=StillLines(e.Profile,epc_profile_of(camera,1),e.Live.Isp.Lines);
                shot.Control.GainQ8=e.Live.GainQ8;
                shot.Control.Dac=e.Hw.Report.Af.CurrentDac;
                trigger=3;
                return STATUS_SUCCESS;
            }
        }
        const bool fire=mode==1 || (mode==4 && mean<75);
        if (fire) status=Illuminate(SendLight,Flash,mode,mean);
        Guard lock(dataLock);
        if (engine->Hw.Abort) { Dark(s); trigger=0; return STATUS_DEVICE_NOT_READY; }
        if (fire) {
            s.TorchMode=0;
            s.LightOwner=NT_SUCCESS(status) ? filter : nullptr;
        }
        const bool lit=fire && NT_SUCCESS(status);
        after=IoNowUs(nullptr)+(lit ? 34000 : 0);
        waitAf=!lit;
        trigger=2; // missing/busy flash still delivers the photo
    } else {
        Guard lock(dataLock);
        v.Property=*prop; v.StreamIndex=index;
        v.Mode=0;
        if (index==2 && prop->Id==KSPROPERTY_VIDEOCONTROL_CAPS)
            v.Mode=KS_VideoControlFlag_Trigger|KS_VideoControlFlag_IndependentImagePin;
        else if (index==2 && owner.Mask && owner.Sensor==Sensor(KsGetFilterFromIrp(irp)) && trigger)
            v.Mode=KS_VideoControlFlag_Trigger;
    }
    return STATUS_SUCCESS;
}
NTSTATUS AddEvent(PIRP irp,PKSEVENTDATA,PKSEVENT_ENTRY entry)
{
    KsFilterAddEvent(KsGetFilterFromIrp(irp),entry);
    return STATUS_SUCCESS;
}
#define LEGACY(id) DEFINE_KSPROPERTY_ITEM(id,Legacy,sizeof(KSPROPERTY),sizeof(LegacyData),Legacy,nullptr,0,nullptr,Support,0)
#define EXT(id,set) DEFINE_KSPROPERTY_ITEM(id,Extended,sizeof(KSPROPERTY),0,set,nullptr,0,nullptr,nullptr,0)
const KSPROPERTY_ITEM cameraProps[]={LEGACY(KSPROPERTY_CAMERACONTROL_EXPOSURE),LEGACY(KSPROPERTY_CAMERACONTROL_FOCUS)};
const KSPROPERTY_ITEM procProps[]={LEGACY(KSPROPERTY_VIDEOPROCAMP_GAIN),LEGACY(KSPROPERTY_VIDEOPROCAMP_WHITEBALANCE),LEGACY(KSPROPERTY_VIDEOPROCAMP_BRIGHTNESS)};
const KSPROPERTY_ITEM extProps[]={EXT(Photo,Extended),EXT(Torch,Extended),EXT(Flash,Extended),EXT(Focus,Extended),EXT(FocusState,nullptr)};
const KSPROPERTY_ITEM videoProps[]={
    DEFINE_KSPROPERTY_ITEM(KSPROPERTY_VIDEOCONTROL_MODE,Trigger,sizeof(KSPROPERTY_VIDEOCONTROL_MODE_S),sizeof(KSPROPERTY_VIDEOCONTROL_MODE_S),Trigger,nullptr,0,nullptr,nullptr,0),
    DEFINE_KSPROPERTY_ITEM(KSPROPERTY_VIDEOCONTROL_CAPS,Trigger,sizeof(KSPROPERTY_VIDEOCONTROL_CAPS_S),sizeof(KSPROPERTY_VIDEOCONTROL_CAPS_S),nullptr,nullptr,0,nullptr,nullptr,0)};
const KSEVENT_ITEM events[]={
    DEFINE_KSEVENT_ITEM(Photo,sizeof(KSEVENTDATA),0,AddEvent,nullptr,nullptr),
    DEFINE_KSEVENT_ITEM(Focus,sizeof(KSEVENTDATA),0,AddEvent,nullptr,nullptr)};
#define TABLE(name,n,m) \
const KSPROPERTY_SET name##Props[]={ \
    {&PROPSETID_VIDCAP_CAMERACONTROL,n,cameraProps,0,nullptr}, \
    {&PROPSETID_VIDCAP_VIDEOPROCAMP,3,procProps,0,nullptr}, \
    {&KSPROPERTYSETID_ExtendedCameraControl,m,extProps,0,nullptr}, \
    {&PROPSETID_VIDCAP_VIDEOCONTROL,2,videoProps,0,nullptr}}; \
const KSEVENT_SET name##Events[]={{&KSEVENTSETID_ExtendedCameraControl,n,events}}; \
const KSAUTOMATION_TABLE name={DEFINE_KSAUTOMATION_PROPERTIES(name##Props),DEFINE_KSAUTOMATION_METHODS_NULL,DEFINE_KSAUTOMATION_EVENTS(name##Events)}
TABLE(front,1,1);
TABLE(rear,2,5);
