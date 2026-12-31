// SPDX-License-Identifier: MIT
//
// EpiCam.sys: independent open-source KMDF driver for the camera platform of the Nothing Phone (1), based on
// reverse engineering. Diagnostics, clock check, WHOAMI of one sensor at a time, receiver check
// calibration and bounded streams of each camera.
//
// Loading the driver touches no hardware and no other driver. Each request maps what it may touch, runs the core from start to teardown
// under HwLock, and unmaps. Nothing stays switched on between requests, so there is nothing to undo at unload: the
// framework waits for the request that runs, and EvtIoStop makes it end early. The one exception: if a write master cannot
// be proven to have stopped, its clocks, power, buffer and mapping stay, and no other request may touch the hardware (Stuck).
#include <ntddk.h>
#include <wdf.h>
#include "../core/epicam_core.h"
#include "epicam_ioctl.h"
#include "smmu_client.hxx"

namespace {

constexpr ULONG kMaxWindows = 12;
constexpr ULONG kTag = 'maCE';

static_assert(sizeof(epc_receiver_report) <= EPC_CAPTURE_HEADER, "the report fits in front of the frame");

struct Window { ULONG Physical, Size; UCHAR* Base; bool Writable; };

struct DeviceContext {
    WDFWAITLOCK HwLock;                         // covers everything below but Abort
    volatile LONG Abort;                        // the device leaves D0
    WDFREQUEST Request;
    Window Windows[kMaxWindows];
    ULONG WindowCount;
    epc_core Core;
    epc_smmu Smmu;
    epc_receiver_report* Report;                // of a capture, in nonpaged memory that only the driver can see
    void* Buffer;                               // of the capture that runs, or of the one that got stuck
    PMDL Mdl;                                   // only if the buffer is mapped through qcsmmu.sys
    PMDL Slots[EPC_SLOT_COUNT];                 // cache invalidation of displaced ring slots only
    PEX_TIMER PollTimer;                       // one-shot, high resolution, ring request only
    smmu::Client Client;
    bool Stuck;                                 // a write master may still be running, or a mapping could not be taken back
};
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DeviceContext, GetContext)

// ---------------------------------------------------------------------------------------
// Hardware access for the core
// ---------------------------------------------------------------------------------------
bool Map(DeviceContext* context, ULONG physical, ULONG size, bool writable)
{
    PHYSICAL_ADDRESS address;
    address.QuadPart = physical;
    UCHAR* base = static_cast<UCHAR*>(MmMapIoSpaceEx(address, size, static_cast<ULONG>(writable ? PAGE_READWRITE : PAGE_READONLY) | PAGE_NOCACHE));
    if (!base) return false;
    context->Windows[context->WindowCount++] = {physical, size, base, writable};
    return true;
}

void Unmap(DeviceContext* context)
{
    while (context->WindowCount != 0) {
        const Window& window = context->Windows[--context->WindowCount];
        MmUnmapIoSpace(window.Base, window.Size);
    }
}

bool MapFor(DeviceContext* context, epc_mode mode, ULONG sensor, ULONG flags = 0)
{
    const auto& soc = epi::cam::kActiveCamSocProfile;
    const auto& sens = soc.sensors[sensor];
    const ULONG cciBase = soc.cciBase + soc.cciStride * sens.cciBus;
    const ULONG phyBase = soc.csiphyBase + soc.csiphyStride * sens.csiphyIndex;
    const bool write = mode != EPC_MODE_DIAG;
    if (mode == EPC_MODE_TBU) return Map(context, soc.voteBase, EPC_PAGE, true);
    if (mode == EPC_MODE_RECEIVER || mode == EPC_MODE_CAPTURE) {
        return Map(context, soc.gccBase, soc.gccSize, true) && Map(context, soc.camccBase, soc.camccSize, true) && Map(context, soc.tlmmBase, soc.tlmmSize, true) &&
               Map(context, cciBase, EPC_PAGE, true) && Map(context, phyBase, soc.csiphySize, true) && Map(context, soc.vfeLite0Base, soc.vfeLite0Size, true) &&
               Map(context, soc.refgenBase, EPC_PAGE, true) && Map(context, soc.smmuBase, soc.smmuSize, false) &&
               (mode == EPC_MODE_RECEIVER || Map(context, soc.voteBase, EPC_PAGE, (flags & (EPC_CAPTURE_TBU | EPC_CAPTURE_TBU_CLKS)) != 0)) &&
               ((flags & EPC_CAPTURE_QOS) == 0 || Map(context, soc.camnocBase, soc.camnocSize, true));
    }
    bool ok = Map(context, soc.gccBase, write ? soc.gccSize : soc.gccDiagSize, write) && Map(context, soc.camccBase, soc.camccSize, write);
    if (mode == EPC_MODE_PROBE) return ok && Map(context, soc.tlmmBase, soc.tlmmSize, true) && Map(context, cciBase, EPC_PAGE, true);
    ok = ok && Map(context, soc.cpasBase, EPC_PAGE, false) && Map(context, soc.cci0Base, EPC_PAGE, false) && Map(context, soc.cci1Base, EPC_PAGE, false);
    if (mode == EPC_MODE_DIAG) ok = ok && Map(context, soc.tlmmBase, soc.tlmmSize, false) && Map(context, soc.smmuBase, soc.smmuSize, false) && Map(context, soc.voteBase, EPC_PAGE, false) && Map(context, soc.nocRcgBase, EPC_PAGE, false) &&
                                         ((flags & EPC_DIAG_TBU_STATUS) == 0 || Map(context, soc.tcuBase, EPC_PAGE, false));
    return ok;
}

volatile ULONG* Find(DeviceContext* context, uint32_t address, bool write)
{
    for (ULONG i = 0; i < context->WindowCount; ++i) {
        const Window& window = context->Windows[i];
        if (address >= window.Physical && address - window.Physical <= window.Size - 4 && address % 4 == 0 && (window.Writable || !write))
            return reinterpret_cast<volatile ULONG*>(window.Base + (address - window.Physical));
    }
    return nullptr;
}

uint32_t IoRead(void* context, uint32_t address)
{
    volatile ULONG* reg = Find(static_cast<DeviceContext*>(context), address, false);
    return reg ? READ_REGISTER_ULONG(reg) : 0xFFFFFFFF;
}

void IoWrite(void* context, uint32_t address, uint32_t value)
{
    volatile ULONG* reg = Find(static_cast<DeviceContext*>(context), address, true);
    if (reg) WRITE_REGISTER_ULONG(reg, value);
}

uint64_t IoNowUs(void*)
{
    LARGE_INTEGER frequency;
    const ULONGLONG now = static_cast<ULONGLONG>(KeQueryPerformanceCounter(&frequency).QuadPart);
    const ULONGLONG hz = static_cast<ULONGLONG>(frequency.QuadPart);
    return now / hz * 1000000 + now % hz * 1000000 / hz;
}

// Never shorter: a kernel wait may end up to one clock tick early.
void IoDelayUs(void* context, uint32_t us)
{
    const uint64_t start = IoNowUs(context);
    PEX_TIMER timer = static_cast<DeviceContext*>(context)->PollTimer;
    if (timer && us == 1000) {
        (void)ExSetTimer(timer, -10000, 0, nullptr);
        (void)KeWaitForSingleObject(timer, Executive, KernelMode, FALSE, nullptr);
    } else if (us >= 1000) {
        LARGE_INTEGER due;
        due.QuadPart = -static_cast<LONGLONG>(us) * 10;
        (void)KeDelayExecutionThread(KernelMode, FALSE, &due);
    }
    for (uint64_t gone = IoNowUs(context) - start; gone < us; gone = IoNowUs(context) - start)
        KeStallExecutionProcessor(us - gone > 50 ? 50 : static_cast<ULONG>(us - gone));
}

int IoCancelled(void* parameter)
{
    DeviceContext* context = static_cast<DeviceContext*>(parameter);
    return context->Abort != 0 || WdfRequestIsCanceled(context->Request);
}

// Everything written to memory so far is there before anything that follows.
void IoBarrier(void*)
{
#if defined(_M_ARM64)
    __dsb(_ARM64_BARRIER_SY);
#else
    MemoryBarrier();
#endif
}

// The memory of AllocateMapped is cached, and the camera does not look into the caches.
void IoSyncBuffer(void* parameter, int fromDevice)
{
    PMDL mdl = static_cast<DeviceContext*>(parameter)->Mdl;
    if (mdl && !fromDevice) KeFlushIoBuffers(mdl, FALSE, TRUE);                 // written back first, then no line is left
    if (mdl) KeFlushIoBuffers(mdl, TRUE, TRUE);
    IoBarrier(parameter);
}

// ---------------------------------------------------------------------------------------
// Requests
// ---------------------------------------------------------------------------------------
template <class T>
NTSTATUS GetOutput(WDFREQUEST request, T** value)
{
    void* output = nullptr;
    const NTSTATUS status = WdfRequestRetrieveOutputBuffer(request, sizeof(T), &output, nullptr);
    if (!NT_SUCCESS(status)) return status;
    RtlZeroMemory(output, sizeof(T));
    *value = static_cast<T*>(output);
    return status;
}

// Nonpaged, cached memory that qcsmmu.sys can map. It may lie anywhere: the camera only sees device addresses.
bool AllocateMapped(DeviceContext* context, ULONG size)
{
    void* buffer = ExAllocatePool2(POOL_FLAG_NON_PAGED, size, kTag);            // starts on a page, because it is larger than one
    if (!buffer) return false;
    PMDL mdl = IoAllocateMdl(buffer, size, FALSE, FALSE, nullptr);
    if (!mdl) {
        ExFreePoolWithTag(buffer, kTag);
        return false;
    }
    MmBuildMdlForNonPagedPool(mdl);
    context->Buffer = buffer;
    context->Mdl = mdl;
    return true;
}

void SyncSlot(void* parameter, uint32_t slot)
{
    DeviceContext* context = static_cast<DeviceContext*>(parameter);
    KeFlushIoBuffers(context->Slots[slot], TRUE, TRUE);
    IoBarrier(parameter);
}

void FreeMapped(DeviceContext* context)
{
    for (auto& slot : context->Slots) {
        if (slot) IoFreeMdl(slot);
        slot = nullptr;
    }
    IoFreeMdl(context->Mdl);
    ExFreePoolWithTag(context->Buffer, kTag);
    context->Mdl = nullptr;
    context->Buffer = nullptr;
}

// Below 4 GiB, because the write master has 32 address bits. Write combined is not cached on ARM64, but still memory.
bool AllocatePhysical(DeviceContext* context, ULONG* address)
{
    PHYSICAL_ADDRESS lowest, highest, boundary;
    lowest.QuadPart = 0;
    highest.QuadPart = 0xFFFFFFFF;
    boundary.QuadPart = 0;
    void* buffer = MmAllocateContiguousMemorySpecifyCache(EPC_BUFFER_SIZE, lowest, highest, boundary, MmWriteCombined);
    if (!buffer) return false;
    const LONGLONG physical = MmGetPhysicalAddress(buffer).QuadPart;
    if (physical <= 0 || physical > 0xFFFFFFFFll - EPC_BUFFER_SIZE) {
        MmFreeContiguousMemorySpecifyCache(buffer, EPC_BUFFER_SIZE, MmWriteCombined);
        return false;
    }
    context->Buffer = buffer;
    *address = static_cast<ULONG>(physical);
    return true;
}

// Takes the mapping back and frees the memory, or keeps all of it.
void Release(DeviceContext* context, const epc_io& io, epc_smmu_mapping* mapping)
{
    if (!smmu::Unmap(&context->Client, io, mapping)) {
        context->Stuck = true;
        return;
    }
    smmu::Close(&context->Client);
    FreeMapped(context);
}

NTSTATUS Capture(DeviceContext* context, WDFREQUEST request, const epc_io& io, ULONG_PTR* written)
{
    void* input = nullptr;
    void* output = nullptr;
    NTSTATUS status = WdfRequestRetrieveInputBuffer(request, sizeof(epc_capture_request), &input, nullptr);
    if (!NT_SUCCESS(status)) return status;
    const epc_capture_request in = *static_cast<const epc_capture_request*>(input);
    if (!epc_capture_request_ok(&in)) return STATUS_INVALID_PARAMETER;
    const bool ring = (in.Flags & EPC_CAPTURE_RING) != 0;
    const uint32_t profile = epc_profile_of(in.Sensor, in.Mode);
    epc_layout layout;
    epc_layout_of(profile, ring ? 1 : 0, &layout);
    const ULONG capacity = layout.Size;
    const ULONG room = epc_output_frame(profile);               // for the frame in the output
    const ULONG frameEnd = EPC_CAPTURE_HEADER + room;
    const ULONG answer = frameEnd + (ring ? EPC_NV12_BYTES : 0);
    status = WdfRequestRetrieveOutputBuffer(request, answer, &output, nullptr);
    if (!NT_SUCCESS(status)) return status;
    // The output is memory of the caller, who can change it at any time: only written to, and only at the end.
    epc_receiver_report* const report = context->Report;
    RtlZeroMemory(report, sizeof(*report));
    RtlZeroMemory(output, answer);
    if (!MapFor(context, EPC_MODE_CAPTURE, in.Sensor, in.Flags)) return STATUS_INSUFFICIENT_RESOURCES;

    const bool translated = (in.Flags & EPC_CAPTURE_SMMU) != 0;
    ULONG address = 0;
    if (translated ? !AllocateMapped(context, capacity) : !AllocatePhysical(context, &address)) return STATUS_INSUFFICIENT_RESOURCES;
    if (ring) {
        for (ULONG i = 0; i < EPC_SLOT_COUNT; ++i) {
            auto* addressOfSlot = static_cast<UCHAR*>(context->Buffer) + EPC_FRAME_OFFSET + i * layout.Stride;
            context->Slots[i] = IoAllocateMdl(addressOfSlot, layout.Room, FALSE, FALSE, nullptr);
            if (!context->Slots[i]) {
                FreeMapped(context);
                return STATUS_INSUFFICIENT_RESOURCES;
            }
            MmBuildMdlForNonPagedPool(context->Slots[i]);
        }
        context->PollTimer = ExAllocateTimer(nullptr, nullptr, EX_TIMER_HIGH_RESOLUTION);
        if (!context->PollTimer) {
            FreeMapped(context);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
    }
    bool ready = true;
    if (translated) {
        ready = smmu::Open(&context->Client, &report->Provider) && smmu::Map(&context->Client, io, context->Mdl, capacity, &report->Mapping);
        address = report->Mapping.AddressLow;
    }
    if (ready) {
        const epc_dma dma = {static_cast<uint8_t*>(context->Buffer), address, translated ? 1u : 0u, capacity, SyncSlot};
        epc_run_capture(&context->Core, &io, &in, &dma, &context->Smmu, report);
    } else {                                    // no register of the camera was touched
        report->Version = EPC_VERSION;
        report->Capture = 1;
        report->Flags = in.Flags;
        report->Camera = in.Sensor;
        report->Profile = profile;
        report->Quiet = 1;
        report->Result = report->Provider.Result.Status != EPC_OK ? report->Provider.Result : report->Mapping.Result;
    }
    if (ring) {
        (void)ExDeleteTimer(context->PollTimer, TRUE, TRUE, nullptr);
        context->PollTimer = nullptr;
    }
    // A dry run hands out the untouched pattern, to try the same way for the data.
    const bool dry = (in.Flags & EPC_CAPTURE_DRY) != 0 && report->Result.Status == EPC_OK && report->Quiet != 0;
    if (ring && report->FrameValid) {
        const auto& format = epc_format_table[profile];
        auto& result = report->Ring;
        const auto* frame = static_cast<const uint8_t*>(context->Buffer) + EPC_FRAME_OFFSET + result.FinalSlot * layout.Stride;
        const uint32_t bytes = epc_raw_pitch(profile) * format.Height;
        RtlCopyMemory(static_cast<UCHAR*>(output) + EPC_CAPTURE_HEADER, frame, bytes);
        result.Next = {(in.Flags & EPC_CAPTURE_EXPOSURE) ? in.Exposure : epc_mode_table[profile].Lines,
                       (in.Flags & EPC_CAPTURE_GAIN) ? in.Gain : format.GainMin, 4096, 4096, 4096};
        epc_isp_meter(profile, frame, &result.Meter);
        epc_isp_step(profile, &result.Meter, &result.Next);
        if (in.Flags & EPC_CAPTURE_ISP) {
            const uint64_t start = IoNowUs(context);
            if (!epc_isp_convert(profile, frame, bytes, &result.Next, in.Rotate,
                                 static_cast<uint8_t*>(output) + frameEnd, EPC_NV12_BYTES)) {
                report->FrameValid = 0;
                report->Result.Status = EPC_BUFFER_BAD;
            }
            result.IspUs = static_cast<uint32_t>(IoNowUs(context) - start);
            result.Width = in.Rotate % 180 ? 720 : 1280;
            result.Height = in.Rotate % 180 ? 1280 : 720;
        }
    } else {
        if (report->FrameValid || dry) RtlCopyMemory(static_cast<UCHAR*>(output) + EPC_CAPTURE_HEADER, static_cast<UCHAR*>(context->Buffer) + EPC_FRAME_OFFSET, room);
    }
    if (!report->Quiet) {
        context->Stuck = true;                  // memory, mapping and its power stay until the next restart
    } else if (translated) {
        Release(context, io, &report->Mapping);
        if (report->Teardown.Status == EPC_OK) report->Teardown = report->Mapping.Unwind;
    } else {
        MmFreeContiguousMemorySpecifyCache(context->Buffer, EPC_BUFFER_SIZE, MmWriteCombined);
        context->Buffer = nullptr;
    }
    RtlCopyMemory(output, report, sizeof(*report));
    *written = answer;
    return STATUS_SUCCESS;
}

// Touches no register of the camera. Without EPC_MMU_TEST_MAP it only asks.
NTSTATUS MmuCheck(DeviceContext* context, const epc_io& io, ULONG flags, epc_mmu_report* report)
{
    const bool test = (flags & EPC_MMU_TEST_MAP) != 0;
    if (test && !(Map(context, EPC_SMMU_PHYS, EPC_SMMU_SIZE, false) && Map(context, EPC_VOTE_PHYS, EPC_PAGE, false))) return STATUS_INSUFFICIENT_RESOURCES;
    if (test && !AllocateMapped(context, EPC_TEST_MAP_SIZE)) return STATUS_INSUFFICIENT_RESOURCES;
    report->Version = EPC_VERSION;
    report->Flags = flags;
    const bool known = smmu::Open(&context->Client, &report->Provider);
    if (!test) {
        smmu::Close(&context->Client);
        return STATUS_SUCCESS;
    }
    if (known) {
        IoSyncBuffer(context, 0);
        (void)smmu::Map(&context->Client, io, context->Mdl, EPC_TEST_MAP_SIZE, &report->Mapping);
    }
    Release(context, io, &report->Mapping);
    return STATUS_SUCCESS;
}

NTSTATUS Execute(DeviceContext* context, WDFREQUEST request, ULONG code, ULONG_PTR* written)
{
    const epc_io io = {context, IoRead, IoWrite, IoDelayUs, IoNowUs, IoCancelled, IoBarrier, IoSyncBuffer};
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    if (context->Stuck && code != IOCTL_EPICAM_DIAG) return STATUS_DEVICE_HARDWARE_ERROR;
    switch (code) {
    case IOCTL_EPICAM_DIAG: {
        void* input = nullptr;
        status = WdfRequestRetrieveInputBuffer(request, sizeof(epc_diag_request), &input, nullptr);
        if (!NT_SUCCESS(status)) return status;
        const ULONG flags = static_cast<const epc_diag_request*>(input)->Flags;         // the output uses the same memory
        if ((flags & ~EPC_DIAG_TBU_STATUS) != 0) return STATUS_INVALID_PARAMETER;
        epc_diag* report = nullptr;
        status = GetOutput(request, &report);
        if (!NT_SUCCESS(status)) return status;
        if (!MapFor(context, EPC_MODE_DIAG, 0, flags)) return STATUS_INSUFFICIENT_RESOURCES;
        epc_run_diag(&io, flags, report);
        *written = sizeof(*report);
        return STATUS_SUCCESS;
    }
    case IOCTL_EPICAM_CLOCK_CHECK: {
        epc_clock_report* report = nullptr;
        status = GetOutput(request, &report);
        if (!NT_SUCCESS(status)) return status;
        if (!MapFor(context, EPC_MODE_CLOCK, 0)) return STATUS_INSUFFICIENT_RESOURCES;
        epc_run_clock_check(&context->Core, &io, report);
        *written = sizeof(*report);
        return STATUS_SUCCESS;
    }
    case IOCTL_EPICAM_AF_CAL: {
        void* input = nullptr;
        status = WdfRequestRetrieveInputBuffer(request, sizeof(epc_receiver_request), &input, nullptr);
        if (!NT_SUCCESS(status)) return status;
        const ULONG sensor = static_cast<const epc_receiver_request*>(input)->Sensor;
        if (sensor != EPC_WIDE && sensor != EPC_UW) return STATUS_INVALID_PARAMETER;
        epc_af_report* report = nullptr;
        status = GetOutput(request, &report);
        if (!NT_SUCCESS(status)) return status;
        if (!MapFor(context, EPC_MODE_PROBE, sensor)) return STATUS_INSUFFICIENT_RESOURCES;
        epc_run_af(&context->Core, &io, sensor, report);
        *written = sizeof(*report);
        return STATUS_SUCCESS;
    }
    case IOCTL_EPICAM_PROBE: {
        void* input = nullptr;
        status = WdfRequestRetrieveInputBuffer(request, sizeof(epc_probe_request), &input, nullptr);
        if (!NT_SUCCESS(status)) return status;
        const epc_probe_request in = *static_cast<const epc_probe_request*>(input);     // the output uses the same memory
        if (in.Sensor >= EPC_SENSOR_COUNT) return STATUS_INVALID_PARAMETER;
        epc_probe_report* report = nullptr;
        status = GetOutput(request, &report);
        if (!NT_SUCCESS(status)) return status;
        if (!MapFor(context, EPC_MODE_PROBE, in.Sensor)) return STATUS_INSUFFICIENT_RESOURCES;
        epc_run_probe(&context->Core, &io, &in, report);
        if (report->Cycle[0].Result.Status == EPC_BAD_REQUEST) return STATUS_INVALID_PARAMETER;
        *written = sizeof(*report);
        return STATUS_SUCCESS;
    }
    case IOCTL_EPICAM_RECEIVER_CHECK: {
        void* input = nullptr;
        status = WdfRequestRetrieveInputBuffer(request, sizeof(epc_receiver_request), &input, nullptr);
        if (!NT_SUCCESS(status)) return status;
        const epc_receiver_request in = *static_cast<const epc_receiver_request*>(input);       // the output uses the same memory
        const ULONG sensor = in.Sensor;
        if (epc_profile_of(sensor, in.Mode) == EPC_PROFILE_COUNT) return STATUS_INVALID_PARAMETER;
        epc_receiver_report* report = nullptr;
        status = GetOutput(request, &report);
        if (!NT_SUCCESS(status)) return status;
        if (!MapFor(context, EPC_MODE_RECEIVER, sensor)) return STATUS_INSUFFICIENT_RESOURCES;
        epc_run_receiver_check(&context->Core, &io, sensor, in.Mode, &context->Smmu, report);
        *written = sizeof(*report);
        return STATUS_SUCCESS;
    }
    case IOCTL_EPICAM_TBU_CHECK: {
        epc_tbu_report* report = nullptr;
        status = GetOutput(request, &report);
        if (!NT_SUCCESS(status)) return status;
        if (!MapFor(context, EPC_MODE_TBU, 0)) return STATUS_INSUFFICIENT_RESOURCES;
        epc_run_tbu_check(&context->Core, &io, report);
        *written = sizeof(*report);
        return STATUS_SUCCESS;
    }
    case IOCTL_EPICAM_MMU_CHECK: {
        void* input = nullptr;
        status = WdfRequestRetrieveInputBuffer(request, sizeof(epc_mmu_request), &input, nullptr);
        if (!NT_SUCCESS(status)) return status;
        const ULONG flags = static_cast<const epc_mmu_request*>(input)->Flags;          // the output uses the same memory
        if ((flags & ~EPC_MMU_TEST_MAP) != 0) return STATUS_INVALID_PARAMETER;
        epc_mmu_report* report = nullptr;
        status = GetOutput(request, &report);
        if (NT_SUCCESS(status)) status = MmuCheck(context, io, flags, report);
        if (NT_SUCCESS(status)) *written = sizeof(*report);
        return status;
    }
    case IOCTL_EPICAM_CAPTURE:
        return Capture(context, request, io, written);
    default:
        return status;
    }
}

EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL EvtDeviceControl;
void EvtDeviceControl(WDFQUEUE Queue, WDFREQUEST Request, size_t, size_t, ULONG IoControlCode)
{
    DeviceContext* context = GetContext(WdfIoQueueGetDevice(Queue));
    ULONG_PTR written = 0;
    WdfWaitLockAcquire(context->HwLock, nullptr);
    context->Request = Request;
    const NTSTATUS status = Execute(context, Request, IoControlCode, &written);
    Unmap(context);
    context->Request = nullptr;
    WdfWaitLockRelease(context->HwLock);
    WdfRequestCompleteWithInformation(Request, status, written);
}

// The request is not acknowledged here: the framework waits until EvtDeviceControl has completed it.
EVT_WDF_IO_QUEUE_IO_STOP EvtIoStop;
void EvtIoStop(WDFQUEUE Queue, WDFREQUEST, ULONG)
{
    InterlockedExchange(&GetContext(WdfIoQueueGetDevice(Queue))->Abort, 1);
}

// ---------------------------------------------------------------------------------------
// PnP
// ---------------------------------------------------------------------------------------
EVT_WDF_DEVICE_D0_ENTRY EvtD0Entry;
NTSTATUS EvtD0Entry(WDFDEVICE Device, WDF_POWER_DEVICE_STATE)
{
    InterlockedExchange(&GetContext(Device)->Abort, 0);
    return STATUS_SUCCESS;
}

EVT_WDF_DRIVER_DEVICE_ADD EvtDeviceAdd;
NTSTATUS EvtDeviceAdd(WDFDRIVER, PWDFDEVICE_INIT DeviceInit)
{
    // The fixed name also keeps a second device node from driving the same hardware.
    DECLARE_CONST_UNICODE_STRING(name, EPICAM_DEVICE_NAME);
    DECLARE_CONST_UNICODE_STRING(link, EPICAM_LINK_NAME);
    // SYSTEM and administrators: all; the user at the device: read and write.
    DECLARE_CONST_UNICODE_STRING(sddl, L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;IU)");
    NTSTATUS status = WdfDeviceInitAssignName(DeviceInit, &name);
    if (NT_SUCCESS(status)) status = WdfDeviceInitAssignSDDLString(DeviceInit, &sddl);
    if (!NT_SUCCESS(status)) return status;
    WdfDeviceInitSetCharacteristics(DeviceInit, FILE_DEVICE_SECURE_OPEN, TRUE);

    WDF_PNPPOWER_EVENT_CALLBACKS power;
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&power);
    power.EvtDeviceD0Entry = EvtD0Entry;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &power);

    WDF_OBJECT_ATTRIBUTES attributes;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attributes, DeviceContext);
    WDFDEVICE device;
    status = WdfDeviceCreate(&DeviceInit, &attributes, &device);        // the context starts as zeros
    if (!NT_SUCCESS(status)) return status;
    DeviceContext* context = GetContext(device);

    WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
    attributes.ParentObject = device;
    status = WdfWaitLockCreate(&attributes, &context->HwLock);
    if (!NT_SUCCESS(status)) return status;
    WDFMEMORY memory;
    void* report = nullptr;
    status = WdfMemoryCreate(&attributes, NonPagedPoolNx, kTag, sizeof(epc_receiver_report), &memory, &report);     // freed with the device
    if (!NT_SUCCESS(status)) return status;
    context->Report = static_cast<epc_receiver_report*>(report);

    WDF_IO_QUEUE_CONFIG queue;
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&queue, WdfIoQueueDispatchSequential);
    queue.EvtIoDeviceControl = EvtDeviceControl;
    queue.EvtIoStop = EvtIoStop;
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
