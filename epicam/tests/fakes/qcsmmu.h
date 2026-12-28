// SPDX-License-Identifier: MIT
//
// qcsmmu7325.sys as its disassembly shows it, for driver_test.cxx: the slots at their offsets, the handles, and what each
// call demands from the ones before. All offsets are written down here once more, independent of smmu_client.hxx.
#pragma once
#include "ntddk.h"

struct FakeSmmu {
    std::wstring Links = std::wstring(L"\\??\\ROOT#SMMU#0000#{36079ae4}") + L'\0' + L"\\??\\second\x00e4" + L'\0';       // a terminator follows
    bool Exists = true, Pending = false, IsIommu = false;
    int FailAt = 0;                                 // the n-th call of the interface that can fail
    int Calls = 0;
    std::vector<std::string> Log;
    NTSTATUS Query = STATUS_SUCCESS;
    USHORT Size = 0x190, Version = 0;
    ULONG Tag = 0x49554D4D;
    ULONG MissingSlot = 0;
    std::vector<std::pair<int, bool>> Banks = {{16, true}, {17, true}, {18, true}, {19, true}, {20, true}, {21, true}};
    ULONGLONG Count = 0;                            // instead of the real number
    ULONGLONG Address = 0x00100000;
    bool ActivateDoesNothing = false, DeactivateDoesNothing = false;

    int Opens = 0, Closes = 0, References = 0, Power = 0;
    bool Vcm = false, Associated = false, Active = false, Reserved = false, Backed = false;
    PMDL Mdl = nullptr;
    bool Clean() const { return Opens == Closes && References == 0 && Power == 0 && !Vcm && !Associated && !Active && !Reserved && !Backed; }
};
inline FakeSmmu* g_smmu;
inline char g_handles[5];                           // context, vcm, association, reservation; [4] is the bank
inline void* const kContext = &g_handles[0];
inline void* const kVcm = &g_handles[1];
inline void* const kAssociation = &g_handles[2];
inline void* const kReservation = &g_handles[3];
inline void* const kBank = &g_handles[4];

inline bool Step(const char* name)                  // false: this call has to fail
{
    CHECK(g_k->WaitLocks == 1 && g_smmu->References == 1);
    g_smmu->Log.push_back(name);
    return ++g_smmu->Calls != g_smmu->FailAt;
}
namespace fake {
inline void Reference(void* c) { CHECK(c == kContext); ++g_smmu->References; }
inline void Dereference(void* c) { CHECK(c == kContext && g_smmu->References == 1 && g_smmu->Opens > g_smmu->Closes); --g_smmu->References; }
inline NTSTATUS SetState(void* c, BOOLEAN on)
{
    CHECK(c == kContext && on <= 1);
    if (!on) CHECK(g_smmu->Power > 0 && !g_smmu->Active && !g_smmu->Backed);
    if (!Step(on ? "on" : "off")) return STATUS_UNSUCCESSFUL;
    g_smmu->Power += on ? 1 : -1;
    g_k->Hw.MmuClkOthers = on ? 0x2C : 0;           // power management keeps the core running
    return STATUS_SUCCESS;
}
inline NTSTATUS Config(void* c, ULONG client, void* out)
{
    CHECK(c == kContext && client == 1 && out);
    if (!Step("config")) return STATUS_UNSUCCESSFUL;
    unsigned char* b = static_cast<unsigned char*>(out);
    memset(b, 0, 0x128);                            // the address sanitizer notices if the buffer is smaller
    ULONGLONG n = 0;
    for (const auto& bank : g_smmu->Banks) {
        b[8 + n * 0x18] = static_cast<unsigned char>(bank.first);
        void* const handle = bank.second ? (bank.first == 19 ? kBank : kContext) : nullptr;
        memcpy(b + 0x10 + n * 0x18, &handle, 8);
        const ULONG flags = 0x700 + bank.first;
        memcpy(b + 0x18 + n * 0x18, &flags, 4);
        ++n;
    }
    if (g_smmu->Count) n = g_smmu->Count;
    memcpy(b, &n, 8);
    return STATUS_SUCCESS;
}
inline void* Create(ULONG64 start, ULONG64 size, ULONG flags)
{
    CHECK(start == 0x00100000 && start + size == 0x80000000 && flags == 0 && !g_smmu->Vcm);
    if (!Step("create")) return nullptr;
    g_smmu->Vcm = true;
    return kVcm;
}
inline NTSTATUS Free(void* v)
{
    CHECK(v == kVcm && g_smmu->Vcm && !g_smmu->Associated && !g_smmu->Reserved);
    if (!Step("free")) return STATUS_UNSUCCESSFUL;
    g_smmu->Vcm = false;
    return STATUS_SUCCESS;
}
inline void* Reserve(void* v, ULONG64 size, ULONG flags)
{
    CHECK(v == kVcm && g_smmu->Vcm && size != 0 && size % 0x4000 == 0 && flags == 0x1E1 && !g_smmu->Reserved);
    if (!Step("reserve")) return nullptr;
    g_smmu->Reserved = true;
    return kReservation;
}
inline NTSTATUS Unreserve(void* r)
{
    CHECK(r == kReservation && g_smmu->Reserved && !g_smmu->Backed);
    if (!Step("unreserve")) return STATUS_UNSUCCESSFUL;
    g_smmu->Reserved = false;
    return STATUS_SUCCESS;
}
inline NTSTATUS Back(void* r, PMDL mdl)
{
    CHECK(r == kReservation && g_smmu->Reserved && !g_smmu->Backed && mdl && mdl == g_k->Mdl && g_k->MdlBuilt);
    if (!Step("back")) return STATUS_UNSUCCESSFUL;
    g_smmu->Backed = true;
    g_smmu->Mdl = mdl;
    g_k->Hw.DmaHost = reinterpret_cast<uint8_t*>(g_k->Device.data());           // from now on the camera can reach the memory
    g_k->Hw.DmaPhysical = static_cast<uint32_t>(g_smmu->Address);
    g_k->Hw.DmaSize = static_cast<uint32_t>(g_k->Device.size() * 8);
    return STATUS_SUCCESS;
}
inline NTSTATUS UnBack(void* r)
{
    CHECK(r == kReservation && g_smmu->Backed && !g_k->Hw.Wm && g_k->Hw.Vfe[0x2208] != 3);
    if (!Step("unback")) return STATUS_UNSUCCESSFUL;
    g_smmu->Backed = false;
    g_k->Hw.DmaHost = nullptr;                      // whatever still arrives ends the test
    return STATUS_SUCCESS;
}
inline void* Assoc(void* v, void* bank, ULONG flags)
{
    CHECK(v == kVcm && bank == kBank && flags == 0 && !g_smmu->Associated);
    if (!Step("assoc")) return nullptr;
    g_smmu->Associated = true;
    return kAssociation;
}
inline NTSTATUS Disassoc(void* a)
{
    CHECK(a == kAssociation && g_smmu->Associated && !g_smmu->Active);
    if (!Step("disassoc")) return STATUS_UNSUCCESSFUL;
    g_smmu->Associated = false;
    return STATUS_SUCCESS;
}
inline NTSTATUS Activate(void* a)
{
    CHECK(a == kAssociation && !g_smmu->Active && g_smmu->Power > 0);
    if (!Step("activate")) return STATUS_UNSUCCESSFUL;
    g_smmu->Active = true;
    if (!g_smmu->ActivateDoesNothing) g_k->Hw.MapBank(true);
    return STATUS_SUCCESS;
}
inline NTSTATUS Deactivate(void* a)
{
    CHECK(a == kAssociation && g_smmu->Active && g_smmu->Power > 0);
    if (!Step("deactivate")) return STATUS_UNSUCCESSFUL;
    g_smmu->Active = false;
    if (!g_smmu->DeactivateDoesNothing) g_k->Hw.MapBank(false);
    return STATUS_SUCCESS;
}
inline ULONG64 Address(void* r) { CHECK(r == kReservation && g_smmu->Backed); return Step("address") ? g_smmu->Address : 1; }
inline BOOLEAN IsIommu() { CHECK(g_smmu->References == 1); return g_smmu->IsIommu ? 1 : 0; }
inline void Forbidden() { CHECK(!"a slot that EpiCam does not know"); }
} // namespace fake

// ---- PnP ----
struct FILE_OBJECT { int Id; };
struct DEVICE_OBJECT { int Id; };
using PFILE_OBJECT = FILE_OBJECT*;
using PDEVICE_OBJECT = DEVICE_OBJECT*;
struct INTERFACE;
using PINTERFACE = INTERFACE*;
struct KEVENT { bool Ready, Signaled; };
struct IO_STACK_LOCATION {
    UCHAR MajorFunction, MinorFunction;
    struct { struct { const GUID* InterfaceType; USHORT Size, Version; PINTERFACE Interface; void* InterfaceSpecificData; } QueryInterface; } Parameters;
};
using PIO_STACK_LOCATION = IO_STACK_LOCATION*;
struct IRP { struct { NTSTATUS Status; } IoStatus; IO_STACK_LOCATION Next; KEVENT* Event; IO_STATUS_BLOCK* Result; };
using PIRP = IRP*;
inline FILE_OBJECT g_file;
inline DEVICE_OBJECT g_smmuDevice;
inline IRP g_irp;
inline bool g_failIrp;
enum { IRP_MJ_PNP = 0x1B, IRP_MN_QUERY_INTERFACE = 8 };
enum { NotificationEvent = 0, Executive = 0 };

inline NTSTATUS IoGetDeviceInterfaces(const GUID* c, PDEVICE_OBJECT device, ULONG flags, PWSTR* list)
{
    static const GUID want = {0x36079AE4, 0x78E8, 0x452D, {0xAF, 0x50, 0x0C, 0xFF, 0x78, 0xB2, 0xF1, 0xCA}};
    CHECK(memcmp(c, &want, 16) == 0 && !device && flags == 0 && g_k->WaitLocks == 1);
    const std::wstring& links = g_smmu->Exists ? g_smmu->Links : std::wstring();
    *list = static_cast<PWSTR>(g_k->Allocate((links.size() + 1) * sizeof(wchar_t)));
    memcpy(*list, links.c_str(), (links.size() + 1) * sizeof(wchar_t));
    return STATUS_SUCCESS;
}
inline NTSTATUS IoGetDeviceObjectPointer(UNICODE_STRING* name, ULONG access, PFILE_OBJECT* file, PDEVICE_OBJECT* device)
{
    CHECK(access == 0x001F01FF && std::wstring(name->Buffer, name->Length / 2) == L"\\??\\ROOT#SMMU#0000#{36079ae4}");
    *file = &g_file;
    *device = &g_smmuDevice;
    if (g_smmu->Opens == -1) return STATUS_ACCESS_DENIED;
    ++g_smmu->Opens;
    return STATUS_SUCCESS;
}
inline void ObDereferenceObject(void* object) { CHECK(object == &g_file && g_smmu->References == 0 && g_smmu->Opens > g_smmu->Closes); ++g_smmu->Closes; }
inline void KeInitializeEvent(KEVENT* e, int type, BOOLEAN state) { CHECK(type == NotificationEvent && !state); *e = {true, false}; }
inline PIRP IoBuildSynchronousFsdRequest(ULONG major, PDEVICE_OBJECT device, void* buffer, ULONG length, LARGE_INTEGER* offset, KEVENT* event, IO_STATUS_BLOCK* result)
{
    CHECK(major == IRP_MJ_PNP && device == &g_smmuDevice && !buffer && length == 0 && !offset && event->Ready);
    if (g_failIrp) return nullptr;
    g_irp = {};
    g_irp.Event = event;
    g_irp.Result = result;
    return &g_irp;
}
inline PIO_STACK_LOCATION IoGetNextIrpStackLocation(PIRP irp) { return &irp->Next; }
inline NTSTATUS IoCallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    static const GUID want = {0xB7DDB2A6, 0x7C10, 0x4129, {0x81, 0xCC, 0x4B, 0xC5, 0x2B, 0x48, 0xED, 0x95}};
    const auto& q = irp->Next.Parameters.QueryInterface;
    CHECK(device == &g_smmuDevice && irp->IoStatus.Status == STATUS_NOT_SUPPORTED && irp->Next.MajorFunction == 0x1B && irp->Next.MinorFunction == 8);
    CHECK(memcmp(q.InterfaceType, &want, 16) == 0 && q.Size == 0x190 && q.Version == 0 && !q.InterfaceSpecificData);
    if (NT_SUCCESS(g_smmu->Query)) {
        unsigned char* const at = reinterpret_cast<unsigned char*>(q.Interface);
        memset(at, 0, 0x190);
        const auto slot = [&](ULONG offset, auto* f) { void* p = reinterpret_cast<void*>(f); if (offset == g_smmu->MissingSlot) p = nullptr; memcpy(at + offset, &p, 8); };
        for (ULONG o = 0x38; o < 0x190; o += 8) slot(o, &fake::Forbidden);
        memcpy(at, &g_smmu->Size, 2);
        memcpy(at + 2, &g_smmu->Version, 2);
        memcpy(at + 8, &kContext, 8);
        memcpy(at + 0x20, &g_smmu->Tag, 4);
        slot(0x10, &fake::Reference);
        slot(0x18, &fake::Dereference);
        slot(0x28, &fake::SetState);
        slot(0x30, &fake::Config);
        slot(0x50, &fake::Create);
        slot(0x58, &fake::Free);
        slot(0x60, &fake::Reserve);
        slot(0x78, &fake::Unreserve);
        slot(0x90, &fake::Back);
        slot(0x98, &fake::UnBack);
        slot(0xA0, &fake::Assoc);
        slot(0xA8, &fake::Disassoc);
        slot(0xB0, &fake::Activate);
        slot(0xB8, &fake::Deactivate);
        slot(0xC0, &fake::Address);
        slot(0x180, &fake::IsIommu);
        fake::Reference(kContext);
    }
    irp->Result->Status = g_smmu->Query;
    irp->Event->Signaled = true;
    return g_smmu->Pending ? STATUS_PENDING : g_smmu->Query;
}
inline NTSTATUS KeWaitForSingleObject(KEVENT* e, int reason, int mode, BOOLEAN alertable, void* timeout)
{
    CHECK(e->Signaled && reason == Executive && mode == KernelMode && !alertable && !timeout && g_smmu->Pending);
    return STATUS_SUCCESS;
}
