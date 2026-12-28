// SPDX-License-Identifier: MIT
const GUID refs[]={
    {0x5E771AA0,0x8779,0x4B82,{0xB9,0xED,0x51,0x20,0x84,0x10,0x14,0xE7}},
    {0x5E771AA1,0x8779,0x4B82,{0xB9,0xED,0x51,0x20,0x84,0x10,0x14,0xE7}},
    {0x5E771AA2,0x8779,0x4B82,{0xB9,0xED,0x51,0x20,0x84,0x10,0x14,0xE7}}};
const GUID categories[]={STATICGUIDOF(KSCATEGORY_VIDEO_CAMERA),STATICGUIDOF(KSCATEGORY_VIDEO),STATICGUIDOF(KSCATEGORY_CAPTURE)};
const DEVPROPKEY locationKey={{0x540B947E,0x8B40,0x45BC,{0xA8,0xA2,0x6A,0x0B,0x89,0x4C,0xBD,0xA2}},9};
NTSTATUS FilterClose(PKSFILTER filter,PIRP)
{
    Guard lock(dataLock);
    auto& s=settings[Sensor(filter)];
    if (s.LightOwner==filter) Dark(s);
    if (s.Pending==filter) { s.Pending=nullptr; s.Control.FocusMode=EPC_LOCK; ++s.Control.Serial; }
    return STATUS_SUCCESS;
}
const KSFILTER_DISPATCH filterDispatch={nullptr,FilterClose};
void InitDescriptors()
{
    for (unsigned i=0;i<kFormats;++i) InitRange(ranges[i],formats[i]);
    for (unsigned i=0;i<3;++i) {
        InitPin(i,0,PINNAME_VIDEO_PREVIEW);
        InitPin(i,1,PINNAME_VIDEO_CAPTURE);
        InitPin(i,2,PINNAME_IMAGE);
        auto& d=descriptors[i];
        d.Dispatch=&filterDispatch;
        d.AutomationTable=i ? &rear : &front;
        d.Version=KSFILTER_DESCRIPTOR_VERSION;
        d.Flags=KSFILTER_FLAG_PRIORITIZE_REFERENCEGUID;
        d.ReferenceGuid=refs+i;
        d.PinDescriptorsCount=3;
        d.PinDescriptorSize=sizeof pins[i][0];
        d.PinDescriptors=pins[i];
        d.CategoriesCount=3;
        d.Categories=categories;
        settings[i].Profile=i;
        settings[i].Control.FocusMode=i ? EPC_CONTINUOUS : EPC_LOCK;
    }
}
void Halt()
{
    powered=false;
    Drain();
}
void Suspend()
{
    Halt();
    Guard lock(dataLock);
    for (auto& out:outputs) ResetOutput(out);
    owner={};
}
void Power(PKSDEVICE d,PIRP,DEVICE_POWER_STATE to,DEVICE_POWER_STATE)
{
    Guard life(lifecycle);
    if (d!=activeDevice) return;
    if (to!=PowerDeviceD0) { Halt(); return; }  // the pins and their owner stay as they are
    powered=true;
    revivals=0;
    for (const auto& out : outputs) if (out.Prepared) { Revive(); break; }
}
void StopDevice(PKSDEVICE d,PIRP)
{
    Guard life(lifecycle);
    if (d!=activeDevice) return;
    Suspend();
    for (auto& factory:factories) {
        if (factory) (void)KsFilterFactorySetDeviceClassesState(factory,FALSE);
        factory=nullptr;
    }
    activeDevice=nullptr;
}
NTSTATUS StartDevice(PKSDEVICE d,PIRP,PCM_RESOURCE_LIST,PCM_RESOURCE_LIST)
{
    Guard life(lifecycle);
    if (activeDevice) return d==activeDevice ? STATUS_SUCCESS : STATUS_DEVICE_BUSY;
    NTSTATUS status=STATUS_SUCCESS;
    for (unsigned i=0;i<3 && NT_SUCCESS(status);++i) {
        auto& factory=factories[i];
        status=KsCreateFilterFactory(d->FunctionalDeviceObject,descriptors+i,nullptr,nullptr,KSCREATE_ITEM_FREEONSTOP,nullptr,nullptr,&factory);
        if (!NT_SUCCESS(status)) break;
        auto pld=Placement(i);
        auto* link=KsFilterFactoryGetSymbolicLink(factory);
        status=link ? IoSetDeviceInterfacePropertyData(link,&locationKey,0,0,DEVPROP_TYPE_BINARY,sizeof pld,&pld) : STATUS_DEVICE_NOT_READY;
    }
    for (auto* factory:factories) if (NT_SUCCESS(status)) status=KsFilterFactorySetDeviceClassesState(factory,TRUE);
    if (!NT_SUCCESS(status)) {
        for (auto& factory:factories) if (factory) {
            (void)KsFilterFactorySetDeviceClassesState(factory,FALSE);
            KsDeleteFilterFactory(factory);
            factory=nullptr;
        }
        return status;
    }
    activeDevice=d;
    powered=true;
    revivals=0;
    return STATUS_SUCCESS;
}
const KSDEVICE_DISPATCH dispatch={nullptr,StartDevice,nullptr,nullptr,nullptr,StopDevice,nullptr,nullptr,StopDevice,nullptr,StopDevice,nullptr,Power};
const KSDEVICE_DESCRIPTOR deviceDescriptor={&dispatch,0,nullptr,KSDEVICE_DESCRIPTOR_VERSION,0};
