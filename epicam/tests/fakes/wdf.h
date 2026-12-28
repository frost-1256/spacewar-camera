// SPDX-License-Identifier: MIT
//
// The part of KMDF that driver.cxx uses, for one driver with one device. See ntddk.h.
#pragma once
#include "ntddk.h"

using WDFDRIVER = struct FakeDriver*;
using WDFDEVICE = struct FakeDevice*;
using WDFWAITLOCK = struct FakeWaitLock*;
using WDFQUEUE = struct FakeQueue*;
using WDFREQUEST = struct FakeRequest*;
using PWDFDEVICE_INIT = struct FakeInit*;
enum WDF_POWER_DEVICE_STATE { WdfPowerDeviceD0 = 1, WdfPowerDeviceD3 = 4 };
enum WDF_EXECUTION_LEVEL { WdfExecutionLevelInheritFromParent, WdfExecutionLevelPassive };
enum { WdfIoQueueDispatchSequential = 1 };

using EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL = void(WDFQUEUE, WDFREQUEST, size_t, size_t, ULONG);
using EVT_WDF_IO_QUEUE_IO_STOP = void(WDFQUEUE, WDFREQUEST, ULONG);
using EVT_WDF_DEVICE_D0_ENTRY = NTSTATUS(WDFDEVICE, WDF_POWER_DEVICE_STATE);
using EVT_WDF_DRIVER_DEVICE_ADD = NTSTATUS(WDFDRIVER, PWDFDEVICE_INIT);

struct WDF_OBJECT_ATTRIBUTES { WDF_EXECUTION_LEVEL ExecutionLevel; void* ParentObject; size_t ContextSize; };
struct WDF_PNPPOWER_EVENT_CALLBACKS { EVT_WDF_DEVICE_D0_ENTRY* EvtDeviceD0Entry; };
struct WDF_IO_QUEUE_CONFIG { int Dispatch; EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL* EvtIoDeviceControl; EVT_WDF_IO_QUEUE_IO_STOP* EvtIoStop; };
struct WDF_DRIVER_CONFIG { EVT_WDF_DRIVER_DEVICE_ADD* Add; };

struct FakeInit { std::wstring Name, Sddl; bool Secure = false; WDF_PNPPOWER_EVENT_CALLBACKS Power = {}; };
struct FakeWaitLock { bool Held = false; };
struct FakeQueue { WDF_IO_QUEUE_CONFIG Config; };
struct FakeRequest { void* Buffer; void* Direct; size_t InSize, OutSize; NTSTATUS Status; ULONG_PTR Written; int Completed; };     // METHOD_BUFFERED: one buffer
struct FakeDevice {
    FakeInit Init;
    ULONGLONG Context[1024] = {};
    FakeWaitLock Wait;
    FakeQueue Queue = {};
    std::wstring Link;
};
inline FakeDevice* g_device;
inline EVT_WDF_DRIVER_DEVICE_ADD* g_add;
inline std::function<bool()> g_cancelled;

#define WDF_NO_OBJECT_ATTRIBUTES nullptr
#define WDF_NO_HANDLE nullptr
#define WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(type, getter)                          \
    inline type* getter(void* object)                                             \
    {                                                                             \
        CHECK(object == g_device);                                                \
        static_assert(sizeof(type) <= sizeof(FakeDevice::Context), "context");    \
        return reinterpret_cast<type*>(g_device->Context);                        \
    }
#define WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(a, type) (WDF_OBJECT_ATTRIBUTES_INIT(a), (a)->ContextSize = sizeof(type))
inline void WDF_OBJECT_ATTRIBUTES_INIT(WDF_OBJECT_ATTRIBUTES* a) { *a = {}; }
inline void WDF_PNPPOWER_EVENT_CALLBACKS_INIT(WDF_PNPPOWER_EVENT_CALLBACKS* c) { *c = {}; }
inline void WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(WDF_IO_QUEUE_CONFIG* c, int dispatch) { *c = {dispatch, nullptr, nullptr}; }
inline void WDF_DRIVER_CONFIG_INIT(WDF_DRIVER_CONFIG* c, EVT_WDF_DRIVER_DEVICE_ADD* f) { *c = {f}; }
inline NTSTATUS WdfDriverCreate(PDRIVER_OBJECT, PUNICODE_STRING, void*, WDF_DRIVER_CONFIG* c, void*) { g_add = c->Add; return STATUS_SUCCESS; }
inline NTSTATUS WdfDeviceInitAssignName(PWDFDEVICE_INIT i, const UNICODE_STRING* n) { i->Name = n->Buffer; return STATUS_SUCCESS; }
inline NTSTATUS WdfDeviceInitAssignSDDLString(PWDFDEVICE_INIT i, const UNICODE_STRING* n) { i->Sddl = n->Buffer; return STATUS_SUCCESS; }
#ifndef FILE_DEVICE_SECURE_OPEN
#define FILE_DEVICE_SECURE_OPEN 0x100
#endif
inline void WdfDeviceInitSetCharacteristics(PWDFDEVICE_INIT i, ULONG c, BOOLEAN) { i->Secure = c == FILE_DEVICE_SECURE_OPEN; }
inline void WdfDeviceInitSetPnpPowerEventCallbacks(PWDFDEVICE_INIT i, WDF_PNPPOWER_EVENT_CALLBACKS* c) { i->Power = *c; }
inline NTSTATUS WdfDeviceCreate(PWDFDEVICE_INIT* init, WDF_OBJECT_ATTRIBUTES* a, WDFDEVICE* device)
{
    CHECK(a->ContextSize != 0);
    g_device->Init = **init;
    *init = nullptr;
    *device = g_device;
    return STATUS_SUCCESS;
}
inline NTSTATUS WdfDeviceCreateSymbolicLink(WDFDEVICE d, const UNICODE_STRING* n) { d->Link = n->Buffer; return STATUS_SUCCESS; }
inline NTSTATUS WdfWaitLockCreate(WDF_OBJECT_ATTRIBUTES* a, WDFWAITLOCK* l) { CHECK(a->ParentObject == g_device); *l = &g_device->Wait; return STATUS_SUCCESS; }
inline NTSTATUS WdfWaitLockAcquire(WDFWAITLOCK l, LONGLONG*) { CHECK(l && !l->Held); l->Held = true; ++g_k->WaitLocks; return STATUS_SUCCESS; }
inline void WdfWaitLockRelease(WDFWAITLOCK l) { CHECK(l->Held); l->Held = false; --g_k->WaitLocks; }
using WDFMEMORY = struct FakeMemory*;
enum POOL_TYPE { NonPagedPool = 0, NonPagedPoolNx = 512 };
inline std::vector<ULONGLONG> g_private;            // memory that only the driver can see
inline bool g_failPrivate;
inline NTSTATUS WdfMemoryCreate(WDF_OBJECT_ATTRIBUTES* a, POOL_TYPE type, ULONG tag, size_t size, WDFMEMORY* memory, void** buffer)
{
    CHECK(a->ParentObject == g_device && type == NonPagedPoolNx && tag != 0);
    if (g_failPrivate) return STATUS_INSUFFICIENT_RESOURCES;
    g_private.assign(size / 8 + 1, 0xCDCDCDCDCDCDCDCDull);
    *memory = nullptr;
    *buffer = g_private.data();
    return STATUS_SUCCESS;
}
inline NTSTATUS WdfIoQueueCreate(WDFDEVICE d, WDF_IO_QUEUE_CONFIG* c, WDF_OBJECT_ATTRIBUTES* a, void*)
{
    CHECK(c->Dispatch == WdfIoQueueDispatchSequential && a->ExecutionLevel == WdfExecutionLevelPassive && c->EvtIoStop);
    d->Queue = {*c};
    return STATUS_SUCCESS;
}
inline WDFDEVICE WdfIoQueueGetDevice(WDFQUEUE) { return g_device; }
inline NTSTATUS WdfRequestRetrieveInputBuffer(WDFREQUEST r, size_t min, void** p, size_t*)
{
    if (r->InSize < min) return STATUS_BUFFER_TOO_SMALL;
    *p = r->Buffer;
    return STATUS_SUCCESS;
}
inline NTSTATUS WdfRequestRetrieveOutputBuffer(WDFREQUEST r, size_t min, void** p, size_t*)
{
    if (r->OutSize < min) return STATUS_BUFFER_TOO_SMALL;
    *p = r->Direct ? r->Direct : r->Buffer;
    return STATUS_SUCCESS;
}
inline BOOLEAN WdfRequestIsCanceled(WDFREQUEST r) { CHECK(r && r->Completed == 0); return g_cancelled && g_cancelled(); }
inline void WdfRequestCompleteWithInformation(WDFREQUEST r, NTSTATUS s, ULONG_PTR written)
{
    CHECK(g_k->WaitLocks == 0 && g_k->Mapped.empty());
    r->Status = s;
    r->Written = written;
    ++r->Completed;
}
