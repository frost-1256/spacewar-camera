// SPDX-License-Identifier: MIT
//
// EpiFlash.sys: KMDF driver for the rear flash LED (PM8350C) of the Nothing Phone (1).
//
// Loading the driver touches no hardware: not even the arbiter is mapped before the first request.
//
// HwLock (wait lock) covers Hw and the counters. BusLock (spin lock) covers one SPMI transaction and the mapped
// pages. Order: HwLock, BusLock.
//
// WatchTimer ends every light and looks after the torch, at PASSIVE_LEVEL. If it does not run in time (a stuck
// worker thread, a lost timer), Backstop switches off at DISPATCH_LEVEL with BusLock alone. It is armed before the
// light goes on. A flash also has the safety timer of the PMIC. If Windows crashes, a bug check callback switches off.
#include <initguid.h>
#include <ntddk.h>
#include <wdf.h>
#include "../core/flash_hw.hxx"
#include "../epiflash_ioctl.h"

using namespace epi::flash;

static_assert(EPIFLASH_BLOCK_NOT_PROBED == kBlockNotProbed && EPIFLASH_BLOCK_MAP == kBlockMap && EPIFLASH_BLOCK_VERSION == kBlockVersion &&
              EPIFLASH_BLOCK_NO_APID == kBlockNoApid && EPIFLASH_BLOCK_OWNER == kBlockOwner && EPIFLASH_BLOCK_AMBIGUOUS == kBlockAmbiguous &&
              EPIFLASH_BLOCK_READ == kBlockRead && EPIFLASH_BLOCK_ID == kBlockId && EPIFLASH_BLOCK_FAULT == kBlockFault &&
              EPIFLASH_BLOCK_REVERSE == kBlockReverse && EPIFLASH_BLOCK_IN_USE == kBlockInUse && EPIFLASH_NO_APID == kNoApid && EPIFLASH_CHANNELS == kChannels &&
              EPIFLASH_TORCH_MAX_MA == kTorchMaxMa && EPIFLASH_FLASH_MIN_MA == kFlashMinMa && EPIFLASH_FLASH_MAX_MA == kFlashMaxMa &&
              EPIFLASH_FLASH_MIN_MS == kFlashMinMs && EPIFLASH_FLASH_MAX_MS == kFlashMaxMs && EPIFLASH_TORCH_LIMIT_MS == kTorchLimitMs &&
              EPIFLASH_MODE_TORCH == static_cast<ULONG>(Mode::Torch) && EPIFLASH_MODE_FLASH == static_cast<ULONG>(Mode::Flash), "interface header");

#ifdef _KERNEL_MODE
inline void* operator new(size_t, void* where) noexcept { return where; }
#else
#include <new>                  // tests/driver_test.cxx
#endif

static_assert(sizeof(EPIFLASH_STATUS) == 136 && offsetof(EPIFLASH_STATUS, Version) == 0 &&
              offsetof(EPIFLASH_STATUS, Mode) == 8, "peer-visible ABI");

namespace {

constexpr ULONG kPage = 0x1000;
constexpr ULONG kWatchMs = 500;             // how often the torch is looked at
constexpr ULONG kBackstopMarginMs = 400;    // after a flash that WatchTimer did not end
constexpr ULONG kTorchBackstopMs = 3000;    // after the last time that WatchTimer saw the torch
constexpr ULONG kStopRetryMs = 50;

// ---------------------------------------------------------------------------------------
// Hardware access
// ---------------------------------------------------------------------------------------

// Maps core and cnfg for reading, and single 4 KiB pages: one in obsrvr, and before the first light one in chnls.
// The interrupt registers are never mapped.
class KernelIo {
public:
    // Optional peer. Never called from STATUS/PROBE or under a driver lock.
    bool QueryReverseChargingActive()
    {
#ifdef _KERNEL_MODE
        if (KeGetCurrentIrql() != PASSIVE_LEVEL) return false;
        struct PeerStatus { ULONG Version, Flags, Reserved[47], TxOn, Tail[9]; };
        static_assert(sizeof(PeerStatus) == 236 && offsetof(PeerStatus, Version) == 0 &&
                      offsetof(PeerStatus, Flags) == 4 && offsetof(PeerStatus, TxOn) == 196, "peer ABI");
        PeerStatus reply{};
        UNICODE_STRING path = RTL_CONSTANT_STRING(L"\\Device\\EpiPort");
        PFILE_OBJECT file = nullptr;
        PDEVICE_OBJECT device = nullptr;
        if (!NT_SUCCESS(IoGetDeviceObjectPointer(&path, FILE_READ_DATA, &file, &device))) return false;

        KEVENT done;
        KeInitializeEvent(&done, NotificationEvent, FALSE);
        IO_STATUS_BLOCK iosb{};
        constexpr ULONG code = CTL_CODE(0x8E64u, 0x801u, METHOD_BUFFERED, FILE_READ_ACCESS);
        PIRP irp = IoBuildDeviceIoControlRequest(code, device, nullptr, 0, &reply, sizeof(reply), FALSE, &done, &iosb);
        NTSTATUS status = STATUS_INSUFFICIENT_RESOURCES;
        if (irp) {
            IoGetNextIrpStackLocation(irp)->FileObject = file;
            status = IoCallDriver(device, irp);
            if (status == STATUS_PENDING) {
                (void)KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, nullptr);
                status = iosb.Status;
            }
        }
        ObDereferenceObject(file);
        return NT_SUCCESS(status) && iosb.Information >= sizeof(reply) && reply.Version >= 5 &&
               ((reply.Flags & 0x400u) != 0 || reply.TxOn != 0);
#else
        CHECK(g_k->WaitLocks == 0 && g_k->SpinLocks == 0 && g_k->Irql == 0);
        ++g_k->PeerCalls;
        return g_k->PeerActiveAt > 0 && g_k->PeerCalls >= g_k->PeerActiveAt;
#endif
    }

    WDFSPINLOCK BusLock = nullptr;

    bool MapArbiter()
    {
        if (!core_) core_ = MapPages(kCorePhys, kCoreBytes, PAGE_READONLY);
        if (!cnfg_) cnfg_ = MapPages(kCnfgPhys, kPage, PAGE_READONLY);
        return core_ && cnfg_;
    }
    bool MapObserver(uint32_t apid) { return MapWindow(&observer_, kObsrvrPhys + ObserverOffset(apid)); }
    bool MapChannel(uint32_t apid) { return MapWindow(&channel_, kChnlsPhys + ChannelOffset(apid)); }
    void Unmap()
    {
        if (core_) MmUnmapIoSpace(core_, kCoreBytes);
        if (cnfg_) MmUnmapIoSpace(cnfg_, kPage);
        core_ = cnfg_ = nullptr;
        (void)Replace(&observer_, {});
        (void)Replace(&channel_, {});
    }

    uint32_t Core32(uint32_t offset) { return Read(core_, offset, kCoreSize); }
    uint32_t Cnfg32(uint32_t offset) { return Read(cnfg_, offset, kPage); }
    uint32_t Obs32(uint32_t r) { return Read(observer_.Registers(), r, kChannelBytes); }
    uint32_t Chan32(uint32_t r) { return Read(channel_.Registers(), r, kChannelBytes); }
    void ObsWrite32(uint32_t r, uint32_t value) { Write(observer_.Registers(), r, value); }
    void ChanWrite32(uint32_t r, uint32_t value) { Write(channel_.Registers(), r, value); }

    void Lock() { WdfSpinLockAcquire(BusLock); }
    void Unlock() { WdfSpinLockRelease(BusLock); }
    void StallUs(uint32_t us) { KeStallExecutionProcessor(us); }
    uint64_t NowUs()
    {
        LARGE_INTEGER frequency;
        const ULONGLONG now = static_cast<ULONGLONG>(KeQueryPerformanceCounter(&frequency).QuadPart);
        const ULONGLONG hz = static_cast<ULONGLONG>(frequency.QuadPart);
        return now / hz * 1000000 + now % hz * 1000000 / hz;
    }
    static uint32_t Exchange(volatile uint32_t* target, uint32_t value)
    {
        return static_cast<uint32_t>(InterlockedExchange(reinterpret_cast<volatile LONG*>(target), static_cast<LONG>(value)));
    }

private:
    static constexpr ULONG kCoreBytes = 2 * kPage;
    static constexpr ULONG kChannelBytes = 0x20;

    struct Window {
        UCHAR* Page = nullptr;
        ULONGLONG Physical = 0;             // of the registers, not of the page
        UCHAR* Registers() const { return Page ? Page + Physical % kPage : nullptr; }
    };

    static UCHAR* MapPages(ULONGLONG physical, ULONG bytes, ULONG protection)
    {
        PHYSICAL_ADDRESS address;
        address.QuadPart = static_cast<LONGLONG>(physical);
        return static_cast<UCHAR*>(MmMapIoSpaceEx(address, bytes, protection | PAGE_NOCACHE));
    }
    bool MapWindow(Window* window, ULONGLONG physical)
    {
        if (window->Page && window->Physical == physical) return true;
        Window next;
        next.Page = MapPages(physical - physical % kPage, kPage, PAGE_READWRITE);
        next.Physical = physical;
        return Replace(window, next);
    }
    // The backstop may look at the window at any time.
    bool Replace(Window* window, Window next)
    {
        Lock();
        const Window old = *window;
        *window = next;
        Unlock();
        if (old.Page) MmUnmapIoSpace(old.Page, kPage);
        return next.Page != nullptr;
    }
    static uint32_t Read(UCHAR* base, uint32_t offset, uint32_t size)
    {
        return base && offset < size ? READ_REGISTER_ULONG(reinterpret_cast<volatile ULONG*>(base + offset)) : 0xFFFFFFFF;
    }
    static void Write(UCHAR* base, uint32_t offset, uint32_t value)
    {
        if (base && offset < kChannelBytes) WRITE_REGISTER_ULONG(reinterpret_cast<volatile ULONG*>(base + offset), value);
    }

    UCHAR* core_ = nullptr;
    UCHAR* cnfg_ = nullptr;
    Window observer_;
    Window channel_;
};

struct DeviceContext {
    KernelIo Io;
    FlashHw<KernelIo> Hw{Io};
    bool ReverseBlocked = false;     // result of the last interlock check
    WDFWAITLOCK HwLock = nullptr;
    WDFTIMER WatchTimer = nullptr;
    WDFTIMER Backstop = nullptr;
    ULONGLONG DeadlineUs = 0;               // when the light has to go off; under HwLock
    ULONG TimedStops = 0;
    ULONG RequestedStops = 0;
    ULONG FaultStops = 0;
    ULONG PowerStops = 0;
    volatile LONG WatchdogStops = 0;
    PVOID DisplayCallback = nullptr;
    KBUGCHECK_CALLBACK_RECORD Crash = {};
    bool CrashRegistered = false;
};
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DeviceContext, GetContext)

// ---------------------------------------------------------------------------------------
// Timers. HwLock is held.
// ---------------------------------------------------------------------------------------
void ArmWatchTimer(DeviceContext* context, ULONGLONG dueUs)
{
    const ULONGLONG now = context->Io.NowUs();
    (void)WdfTimerStart(context->WatchTimer, dueUs > now ? -static_cast<LONGLONG>(dueUs - now) * 10 : -1);
}

// Not while its callback may still be running: that would end the next light.
void ArmBackstop(DeviceContext* context, ULONG ms)
{
    (void)WdfTimerStop(context->Backstop, TRUE);        // it never takes HwLock
    (void)WdfTimerStart(context->Backstop, WDF_REL_TIMEOUT_IN_MS(ms));
}

ULONG BackstopMs(const Plan& plan) { return plan.What == Mode::Torch ? kTorchBackstopMs : plan.OnMs + kBackstopMarginMs; }

// The light is on: when to look at it again.
void KeepWatching(DeviceContext* context)
{
    const ULONGLONG tick = context->Io.NowUs() + kWatchMs * 1000ull;
    ArmWatchTimer(context, tick < context->DeadlineUs ? tick : context->DeadlineUs);
}

// If the light could not be switched off, WatchTimer keeps trying and the backstop stays armed.
void AfterStop(DeviceContext* context)
{
    if (context->Hw.Armed()) {
        context->DeadlineUs = 0;
        ArmWatchTimer(context, context->Io.NowUs() + kStopRetryMs * 1000);
        ArmBackstop(context, kBackstopMarginMs);
        return;
    }
    (void)WdfTimerStop(context->WatchTimer, FALSE);     // a callback that is already waiting finds nothing to do
    (void)WdfTimerStop(context->Backstop, TRUE);
}

// ---------------------------------------------------------------------------------------
// Requests. HwLock is held.
// ---------------------------------------------------------------------------------------
void FillStatus(DeviceContext* context, EPIFLASH_STATUS* status)
{
    const auto& hw = context->Hw;
    const LiveRegisters& live = hw.Live();
    RtlZeroMemory(status, sizeof(*status));
    status->Version = EPIFLASH_VERSION;
    if (hw.Powered()) status->Flags |= EPIFLASH_FLAG_POWERED;
    if (hw.Armed()) {
        const ULONGLONG now = context->Io.NowUs();
        status->Mode = static_cast<ULONG>(hw.Current().What);
        status->CurrentMa = LedMa(hw.Current());
        status->RemainingMs = context->DeadlineUs > now ? static_cast<ULONG>((context->DeadlineUs - now) / 1000) : 0;
    }
    status->Blocked = hw.Blocked() | (context->ReverseBlocked ? kBlockReverse : 0u);
    status->ArbiterVersion = hw.Version();
    status->Ppid = kPpid;
    status->Apid = hw.Found().Apid;
    status->Owner = hw.Found().Owner;
    status->MapEntries = hw.Found().MapEntries;
    status->OwnedEntries = hw.Found().OwnedEntries;
    status->Id = hw.Id();
    status->ExpectedId = kExpectedId;
    status->Revision = hw.Revision();
    if (live.Valid) {
        status->Flags |= EPIFLASH_FLAG_LIVE;
        status->Fault = live.Fault;
        status->ModuleEnable = live.ModuleEnable;
        status->ChannelEnable = live.ChannelEnable;
        status->Resolution = live.Resolution;
        for (ULONG c = 0; c < kChannels; ++c) {
            status->Timer[c] = live.Timer[c];
            status->Target[c] = live.Target[c];
            status->Strobe[c] = live.Strobe[c];
        }
    }
    status->LastFault = hw.LastFault();
    status->LastError = static_cast<ULONG>(hw.LastError());
    status->LastBusError = static_cast<ULONG>(hw.LastBusError());
    status->LastBusRegister = hw.LastBusRegister();
    status->RetryMs = hw.RetryMs();
    status->Lights = hw.Lights();
    status->TimedStops = context->TimedStops;
    status->RequestedStops = context->RequestedStops;
    status->FaultStops = context->FaultStops;
    status->PowerStops = context->PowerStops;
    status->WatchdogStops = static_cast<ULONG>(context->WatchdogStops);
    status->BusReads = hw.BusCounters().Reads;
    status->BusWrites = hw.BusCounters().Writes;
    status->BusErrors = hw.BusCounters().Errors;
}

NTSTATUS Light(DeviceContext* context, const Plan& plan)
{
    // A refused request does not disturb the light that is on.
    HwError error = context->Hw.Check(plan);
    if (error == HwError::None) {
        ArmBackstop(context, BackstopMs(plan));
        error = context->Hw.Light(plan);
        if (error == HwError::None) {
            context->DeadlineUs = context->Hw.StartUs() + plan.OnMs * 1000ull;
            KeepWatching(context);
        } else {
            AfterStop(context);
        }
    }
    switch (error) {
    case HwError::None: return STATUS_SUCCESS;
    case HwError::Limit: return STATUS_INVALID_PARAMETER;
    case HwError::Rest: return STATUS_DEVICE_BUSY;
    case HwError::Gate: return STATUS_ACCESS_DENIED;
    case HwError::NotPowered: return STATUS_DEVICE_NOT_READY;
    default: return STATUS_IO_DEVICE_ERROR;
    }
}

template <class T>
NTSTATUS GetInput(WDFREQUEST request, T* value)
{
    void* input = nullptr;
    const NTSTATUS status = WdfRequestRetrieveInputBuffer(request, sizeof(T), &input, nullptr);
    if (NT_SUCCESS(status)) *value = *static_cast<const T*>(input);
    return status;
}

void StopForReverse(DeviceContext* context)
{
    context->ReverseBlocked = true;
    if (!context->Hw.Armed()) return;
    if (context->Hw.Stop()) ++context->PowerStops;
    AfterStop(context);
}

EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL EvtDeviceControl;
void EvtDeviceControl(WDFQUEUE Queue, WDFREQUEST Request, size_t, size_t, ULONG IoControlCode)
{
    DeviceContext* context = GetContext(WdfIoQueueGetDevice(Queue));
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    ULONG_PTR written = 0;
    void* output = nullptr;
    Plan plan;
    const bool enable = IoControlCode == IOCTL_EPIFLASH_TORCH || IoControlCode == IOCTL_EPIFLASH_FLASH;
    const bool reverse = enable && context->Io.QueryReverseChargingActive();
    WdfWaitLockAcquire(context->HwLock, nullptr);
    if (enable) context->ReverseBlocked = reverse;
    if (reverse) {
        WdfWaitLockRelease(context->HwLock);
        WdfRequestCompleteWithInformation(Request, STATUS_INVALID_DEVICE_STATE, 0);
        return;
    }
    switch (IoControlCode) {
    case IOCTL_EPIFLASH_PROBE: {
        status = WdfRequestRetrieveOutputBuffer(Request, sizeof(EPIFLASH_PROBE_RESULT), &output, nullptr);
        if (!NT_SUCCESS(status)) break;
        EPIFLASH_PROBE_RESULT* result = static_cast<EPIFLASH_PROBE_RESULT*>(output);
        // Valid and Registers of the result are laid out like RegisterDump.
        static_assert(sizeof(RegisterDump) == sizeof(result->Valid) + sizeof(result->Registers) &&
                      offsetof(RegisterDump, Data) == sizeof(result->Valid), "dump");
        (void)context->Hw.Probe(reinterpret_cast<RegisterDump*>(&result->Valid));
        FillStatus(context, &result->Status);
        written = sizeof(EPIFLASH_PROBE_RESULT);
        break;
    }
    case IOCTL_EPIFLASH_STATUS:
        status = WdfRequestRetrieveOutputBuffer(Request, sizeof(EPIFLASH_STATUS), &output, nullptr);
        if (!NT_SUCCESS(status)) break;
        (void)context->Hw.Probe(nullptr);
        FillStatus(context, static_cast<EPIFLASH_STATUS*>(output));
        written = sizeof(EPIFLASH_STATUS);
        break;
    case IOCTL_EPIFLASH_OFF: {
        const bool stopped = context->Hw.StopAlways();
        AfterStop(context);
        if (stopped) ++context->RequestedStops;
        status = stopped                                          ? STATUS_SUCCESS
                 : context->Hw.LastError() == HwError::Gate       ? STATUS_ACCESS_DENIED
                 : context->Hw.LastError() == HwError::NotPowered ? STATUS_DEVICE_NOT_READY
                                                                  : STATUS_IO_DEVICE_ERROR;
        break;
    }
    case IOCTL_EPIFLASH_TORCH: {
        EPIFLASH_TORCH in;
        status = GetInput(Request, &in);
        if (NT_SUCCESS(status)) status = MakeTorch(in.CurrentMa, &plan) ? Light(context, plan) : STATUS_INVALID_PARAMETER;
        break;
    }
    case IOCTL_EPIFLASH_FLASH: {
        EPIFLASH_FLASH in;
        status = GetInput(Request, &in);
        if (NT_SUCCESS(status)) status = MakeFlash(in.CurrentMa, in.DurationMs, &plan) ? Light(context, plan) : STATUS_INVALID_PARAMETER;
        break;
    }
    default:
        break;
    }
    WdfWaitLockRelease(context->HwLock);
    if (enable && NT_SUCCESS(status) && context->Io.QueryReverseChargingActive()) {
        WdfWaitLockAcquire(context->HwLock, nullptr);
        StopForReverse(context);
        WdfWaitLockRelease(context->HwLock);
        status = STATUS_INVALID_DEVICE_STATE;
    }
    WdfRequestCompleteWithInformation(Request, status, written);
}

// ---------------------------------------------------------------------------------------
// Watchdog
// ---------------------------------------------------------------------------------------
EVT_WDF_TIMER EvtWatchTimer;
void EvtWatchTimer(WDFTIMER Timer)
{
    DeviceContext* context = GetContext(WdfTimerGetParentObject(Timer));
    WdfWaitLockAcquire(context->HwLock, nullptr);
    if (context->Hw.Armed() && context->Hw.Current().What == Mode::Torch) {
        WdfWaitLockRelease(context->HwLock);
        const bool reverse = context->Io.QueryReverseChargingActive();
        WdfWaitLockAcquire(context->HwLock, nullptr);
        if (reverse && context->Hw.Armed() && context->Hw.Current().What == Mode::Torch) {
            StopForReverse(context);
            WdfWaitLockRelease(context->HwLock);
            return;
        }
    }
    if (context->Hw.Armed()) {
        if (context->Io.NowUs() >= context->DeadlineUs) {
            if (context->Hw.Stop()) ++context->TimedStops;
            AfterStop(context);
        } else if (context->Hw.Current().What != Mode::Torch) {
            // A newer request has moved the deadline while this callback waited for the lock.
            KeepWatching(context);
        } else if (context->Hw.Watch()) {
            ArmBackstop(context, kTorchBackstopMs);
            KeepWatching(context);
        } else {
            ++context->FaultStops;
            AfterStop(context);
        }
    }
    WdfWaitLockRelease(context->HwLock);
}

// DISPATCH_LEVEL. WatchTimer still has to read back that the light is off; if it fails, it arms this again.
EVT_WDF_TIMER EvtBackstop;
void EvtBackstop(WDFTIMER Timer)
{
    DeviceContext* context = GetContext(WdfTimerGetParentObject(Timer));
    context->Hw.Kill();
    InterlockedIncrement(&context->WatchdogStops);
}

// Any IRQL, all other processors are stopped.
KBUGCHECK_CALLBACK_ROUTINE OnBugCheck;
void OnBugCheck(PVOID Buffer, ULONG)
{
    static_cast<DeviceContext*>(Buffer)->Hw.Panic();
}

// PASSIVE_LEVEL. Modern Standby keeps the device in D0, so the display is the sign that the phone goes to sleep.
POWER_SETTING_CALLBACK OnDisplayState;
NTSTATUS OnDisplayState(LPCGUID Setting, PVOID Value, ULONG ValueLength, PVOID Context)
{
    DeviceContext* context = static_cast<DeviceContext*>(Context);
    if (!context || !IsEqualGUID(*Setting, GUID_CONSOLE_DISPLAY_STATE) || ValueLength != sizeof(ULONG) ||
        *static_cast<const ULONG*>(Value) != 0) return STATUS_SUCCESS;
    WdfWaitLockAcquire(context->HwLock, nullptr);
    if (context->Hw.Armed()) {
        if (context->Hw.Stop()) ++context->PowerStops;
        AfterStop(context);
    }
    WdfWaitLockRelease(context->HwLock);
    return STATUS_SUCCESS;
}

// ---------------------------------------------------------------------------------------
// PnP and power
// ---------------------------------------------------------------------------------------
// PowerDown closes the hardware gate before timer callbacks are drained.
void StopEverything(DeviceContext* context)
{
    WdfWaitLockAcquire(context->HwLock, nullptr);
    if (!context->Hw.Stop()) context->Hw.Kill();
    context->ReverseBlocked = false;
    context->Hw.PowerDown();                            // now WatchTimer finds nothing to do
    WdfWaitLockRelease(context->HwLock);
    (void)WdfTimerStop(context->WatchTimer, TRUE);      // its callback needs HwLock
    (void)WdfTimerStop(context->Backstop, TRUE);
}

EVT_WDF_DEVICE_PREPARE_HARDWARE EvtPrepareHardware;
NTSTATUS EvtPrepareHardware(WDFDEVICE Device, WDFCMRESLIST, WDFCMRESLIST)
{
    static UCHAR component[] = "EpiFlash";
    DeviceContext* context = GetContext(Device);
    const NTSTATUS status = PoRegisterPowerSettingCallback(nullptr, &GUID_CONSOLE_DISPLAY_STATE, OnDisplayState, context, &context->DisplayCallback);
    if (!NT_SUCCESS(status)) return status;             // ReleaseHardware is called all the same
    KeInitializeCallbackRecord(&context->Crash);
    context->CrashRegistered = KeRegisterBugCheckCallback(&context->Crash, OnBugCheck, context, sizeof(*context), component) != FALSE;
    return context->CrashRegistered ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}

EVT_WDF_DEVICE_D0_ENTRY EvtD0Entry;
NTSTATUS EvtD0Entry(WDFDEVICE Device, WDF_POWER_DEVICE_STATE)
{
    DeviceContext* context = GetContext(Device);
    WdfWaitLockAcquire(context->HwLock, nullptr);
    context->Hw.PowerUp();
    WdfWaitLockRelease(context->HwLock);
    return STATUS_SUCCESS;
}

// Sleep, shutdown, disable, removal.
EVT_WDF_DEVICE_D0_EXIT EvtD0Exit;
NTSTATUS EvtD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE)
{
    StopEverything(GetContext(Device));
    return STATUS_SUCCESS;
}

EVT_WDF_DEVICE_RELEASE_HARDWARE EvtReleaseHardware;
NTSTATUS EvtReleaseHardware(WDFDEVICE Device, WDFCMRESLIST)
{
    DeviceContext* context = GetContext(Device);
    if (context->DisplayCallback) (void)PoUnregisterPowerSettingCallback(context->DisplayCallback);     // waits for it, so without HwLock
    context->DisplayCallback = nullptr;
    StopEverything(context);                            // again, in case D0 was never left properly
    if (context->CrashRegistered) (void)KeDeregisterBugCheckCallback(&context->Crash);
    context->CrashRegistered = false;
    context->Io.Unmap();
    return STATUS_SUCCESS;
}

EVT_WDF_DRIVER_DEVICE_ADD EvtDeviceAdd;
NTSTATUS EvtDeviceAdd(WDFDRIVER, PWDFDEVICE_INIT DeviceInit)
{
    // The fixed name also keeps a second device node from driving the same LED.
    DECLARE_CONST_UNICODE_STRING(name, EPIFLASH_DEVICE_NAME);
    DECLARE_CONST_UNICODE_STRING(link, EPIFLASH_LINK_NAME);
    // SYSTEM and administrators: all; the user at the device: read and write. Every limit is in here,
    // so no program can do more than switch on and off within them, and look.
    DECLARE_CONST_UNICODE_STRING(sddl, L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;IU)");
    NTSTATUS status = WdfDeviceInitAssignName(DeviceInit, &name);
    if (NT_SUCCESS(status)) status = WdfDeviceInitAssignSDDLString(DeviceInit, &sddl);
    if (!NT_SUCCESS(status)) return status;
    WdfDeviceInitSetCharacteristics(DeviceInit, FILE_DEVICE_SECURE_OPEN, TRUE);

    WDF_PNPPOWER_EVENT_CALLBACKS power;
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&power);
    power.EvtDevicePrepareHardware = EvtPrepareHardware;
    power.EvtDeviceReleaseHardware = EvtReleaseHardware;
    power.EvtDeviceD0Entry = EvtD0Entry;
    power.EvtDeviceD0Exit = EvtD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &power);

    WDF_OBJECT_ATTRIBUTES attributes;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, DeviceContext);
    WDFDEVICE device;
    status = WdfDeviceCreate(&DeviceInit, &attributes, &device);
    if (!NT_SUCCESS(status)) return status;
    DeviceContext* context = GetContext(device);
    new (context) DeviceContext();

    WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
    attributes.ParentObject = device;
    status = WdfWaitLockCreate(&attributes, &context->HwLock);
    if (NT_SUCCESS(status)) status = WdfSpinLockCreate(&attributes, &context->Io.BusLock);
    if (!NT_SUCCESS(status)) return status;

    WDF_TIMER_CONFIG timer;
    WDF_TIMER_CONFIG_INIT(&timer, EvtBackstop);
    timer.AutomaticSerialization = FALSE;
    status = WdfTimerCreate(&timer, &attributes, &context->Backstop);
    if (!NT_SUCCESS(status)) return status;
    WDF_TIMER_CONFIG_INIT(&timer, EvtWatchTimer);
    timer.AutomaticSerialization = FALSE;
    timer.UseHighResolutionTimer = TRUE;                // a flash may be shorter than the usual 15.6 ms
    attributes.ExecutionLevel = WdfExecutionLevelPassive;
    status = WdfTimerCreate(&timer, &attributes, &context->WatchTimer);
    if (!NT_SUCCESS(status)) return status;

    WDF_IO_QUEUE_CONFIG queue;
    // A peer STATUS must dispatch even while our enable request waits for its peer.
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&queue, WdfIoQueueDispatchParallel);
    // Do not strand a synchronous peer STATUS behind D0 exit. Local power
    // state is checked under the wait lock before accessing hardware.
    queue.PowerManaged = WdfFalse;
    queue.EvtIoDeviceControl = EvtDeviceControl;
    WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
    attributes.ExecutionLevel = WdfExecutionLevelPassive;
    status = WdfIoQueueCreate(device, &queue, &attributes, WDF_NO_HANDLE);
    if (NT_SUCCESS(status)) status = WdfDeviceCreateSymbolicLink(device, &link);
    return status;
}

} // namespace

extern "C" DRIVER_INITIALIZE DriverEntry;
extern "C" NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG config;
    WDF_DRIVER_CONFIG_INIT(&config, EvtDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &config, WDF_NO_HANDLE);
}
