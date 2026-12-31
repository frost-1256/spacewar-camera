// SPDX-License-Identifier: MIT
#include <ntifs.h>
#include <unknown.h>
#include <ks.h>
#include <ksmedia.h>
#include "../../epicam/src/core/epicam_core.h"
#include "../../epicam/src/driver/smmu_client.hxx"
#include "../../src/epiflash_ioctl.h"
namespace {
#include "hardware.hxx"
#include "policy.hxx"

struct Guard {
    KMUTEX* M;
    explicit Guard(KMUTEX& m):M(&m) { KeWaitForSingleObject(M,Executive,KernelMode,FALSE,nullptr); }
    ~Guard() { KeReleaseMutex(M,FALSE); }
};
struct SavedState {
    epc_still Still;
    epc_search Search;
    epc_meter Meter;
    unsigned Profile, AeActive;
    ULONGLONG AtUs;
    bool Valid;
};
struct Settings {
    epc_controls Control;
    LONG Brightness, Exposure;
    ULONG FlashMode, TorchMode, State, Result;
    unsigned Profile;                           // of the last start, for exposure times
    PKSFILTER Pending, LightOwner;
    SavedState Saved;
};
struct Output {
    PKSPIN Pin;
    bool Run;
    unsigned Last;
    bool Prepared;
    LONGLONG Time;
    PIKSREFERENCECLOCK Clock;
    unsigned Format;                            // index in formats
};
struct Shot {
    epc_still Control;
    unsigned Of, Mode, Mean;
    int Brightness;
    ULONGLONG Started;
};
struct Engine;
struct Helper { Engine* Of; HANDLE Thread; KEVENT Go; };
struct Engine {
    DeviceContext Hw;
    KEVENT Started;
    epc_dma Dma;
    epc_live Live;
    KEVENT Exit;
    HANDLE Poll, Isp;
    Helper Helpers[kThreads-1];
    KEVENT Rendered;
    volatile LONG Busy, Next, Bad;              // threads at work, next band, a band that failed
    bool Switching;                             // poller owns Live, DMA and render helpers
    Shot Pending;
    SavedState Seed;
    bool HasSeed;
    epc_qsc Qsc; // validated once per engine, uploaded after every sensor reset
    unsigned Epoch;
    bool Quit;                                  // for the helpers
    UCHAR* Frames[kFormats];                    // the current picture in each size that a pin asked for; index: Picture
    UCHAR* Still;                               // a photo that waits for its pin
    unsigned StillOf;                           // its Picture
    struct { const UCHAR* Raw; epc_isp_state Wb; unsigned Of, Profile, Room; UCHAR* Target; int Brightness; } Job;     // of all bands
    ULONG Sensor, Profile;
    epc_layout Layout;
    bool Failed;
    NTSTATUS StartStatus;
    ULONGLONG ConvertUs, PeakUs, Conversions, Skipped;
};
KMUTEX lifecycle, dataLock, lightLock;
Engine* engine;
Owner owner;
Output outputs[3];
// What each connected pin has negotiated, also before it streams: 1 + index in formats, 0: not connected. Under lifecycle.
unsigned wishes[3][3];
Settings settings[3];
HANDLE light;
bool poisoned, powered;
unsigned revivals;
PKSDEVICE activeDevice;
PKSFILTERFACTORY factories[3];
KSFILTER_DESCRIPTOR descriptors[3];
unsigned Sensor(PKSFILTER f) { return f->Descriptor->ReferenceGuid->Data1-0x5E771AA0u; }

NTSTATUS SendLight(ULONG code,void* input,ULONG size)
{
    Guard lamp(lightLock);
    IO_STATUS_BLOCK ios{};
    const bool owned=light!=nullptr;
    if (!light) {
        if (code==IOCTL_EPIFLASH_OFF) return STATUS_SUCCESS;
        UNICODE_STRING name=RTL_CONSTANT_STRING(EPIFLASH_DEVICE_NAME);
        OBJECT_ATTRIBUTES attr;
        InitializeObjectAttributes(&attr,&name,OBJ_KERNEL_HANDLE|OBJ_CASE_INSENSITIVE,nullptr,nullptr);
        HANDLE file=nullptr;
        NTSTATUS result=ZwCreateFile(&file,GENERIC_READ|GENERIC_WRITE|SYNCHRONIZE,&attr,&ios,nullptr,
            0,FILE_SHARE_READ|FILE_SHARE_WRITE,FILE_OPEN,FILE_SYNCHRONOUS_IO_NONALERT,nullptr,0);
        if (!NT_SUCCESS(result)) return result;
        light=file;
    }
    NTSTATUS result=ZwDeviceIoControlFile(light,nullptr,nullptr,nullptr,&ios,code,input,size,nullptr,0);
    if (code==IOCTL_EPIFLASH_OFF || !NT_SUCCESS(result)) {
        if (owned && code!=IOCTL_EPIFLASH_OFF) (void)ZwDeviceIoControlFile(light,nullptr,nullptr,nullptr,&ios,IOCTL_EPIFLASH_OFF,nullptr,0,nullptr,0);
        ZwClose(light);
        light=nullptr;
    }
    return result;
}
void Dark(Settings& s)
{
    (void)SendLight(IOCTL_EPIFLASH_OFF,nullptr,0);
    s.TorchMode=0;
    s.LightOwner=nullptr;
}
void Notify(PKSFILTER filter,ULONG id)
{
    KsFilterGenerateEvents(filter,&KSEVENTSETID_ExtendedCameraControl,id,0,nullptr,nullptr,nullptr);
}
void Finish(Settings& s,NTSTATUS result)
{
    if (s.Pending) {
        s.Result=static_cast<ULONG>(result);
        Notify(s.Pending,Focus);
        s.Pending=nullptr;
    }
}
ULONG trigger; // 1=request, 2=waiting for post-pulse SOF, 3=single shot
bool waitAf;   // true when trigger==2 did not fire flash and should wait for AF settle
ULONGLONG after,armed,stillSof;
unsigned stillSeq;
// Static lifetime allows KS Process callbacks to signal without dereferencing
// an engine being torn down, or waiting on the passive delivery mutex.
KEVENT ispReady;
#include "pipeline.hxx"
#include "controls.hxx"
#include "formats.hxx"
#include "device.hxx"
}
extern "C" DRIVER_INITIALIZE DriverEntry;
extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT driver,PUNICODE_STRING path)
{
    KeInitializeMutex(&lifecycle,0);
    KeInitializeMutex(&dataLock,0);
    KeInitializeMutex(&lightLock,0);
    KeInitializeEvent(&ispReady,SynchronizationEvent,FALSE);
    InitDescriptors();
    return KsInitializeDriver(driver,path,&deviceDescriptor);
}
