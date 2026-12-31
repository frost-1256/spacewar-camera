// SPDX-License-Identifier: MIT
//
// Client of qcsmmu7325.sys, the owner of the context bank that translates the addresses of the camera. EpiCam never writes
// to the SMMU itself. There is no public description of this interface: offsets, parameters and the order of the calls were
// read from qcsmmu7325.sys (SHA-256 52c04baa7fc3...) and from its other client, qccamavs7325.sys (e0ac3a35e91b...).
//
// Everything runs at PASSIVE_LEVEL under HwLock. What was acquired is given back in reverse order. If one of these calls
// fails, the rest stays as it is: nobody can tell then what the bank still points to.
#pragma once
#include "../../../src/core/cam_soc_profile.hxx"

namespace smmu {

// Class of the device interfaces of qcsmmu.sys and qciommu.sys, and the interface to ask them for.
constexpr GUID kClass = {0x36079AE4, 0x78E8, 0x452D, {0xAF, 0x50, 0x0C, 0xFF, 0x78, 0xB2, 0xF1, 0xCA}};
constexpr GUID kInterface = {0xB7DDB2A6, 0x7C10, 0x4129, {0x81, 0xCC, 0x4B, 0xC5, 0x2B, 0x48, 0xED, 0x95}};
constexpr USHORT kSize = 0x190, kVersion = 0;
constexpr ULONG kTag = 0x49554D4D;
constexpr ULONG64 kNoAddress = 1;

struct BankRecord { UCHAR Bank; void* Handle; ULONG Flags; };
struct BankList { ULONG64 Count; BankRecord Record[EPC_SMMU_RECORDS]; };        // qcsmmu.sys clears 0x128 bytes
static_assert(sizeof(BankRecord) == 0x18 && sizeof(BankList) == 0x128, "layout of qcsmmu.sys");

// RVA of the function in qcsmmu7325.sys behind each slot. Those that return a handle return null after a failure.
struct Interface {
    USHORT Size, Version;
    void* Context;
    void (*Reference)(void* context);
    void (*Dereference)(void* context);
    ULONG Tag;
    NTSTATUS (*SetState)(void* context, BOOLEAN on);                                // 36450
    NTSTATUS (*GetContextBankConfig)(void* context, ULONG client, BankList* out);   // 366D0
    void* Unused38[3];
    void* (*VcmCreate)(ULONG64 start, ULONG64 size, ULONG flags);                   // 368B0, no context
    NTSTATUS (*VcmFree)(void* vcm);                                                 // 369F0
    void* (*VcmReserve)(void* vcm, ULONG64 size, ULONG flags);                      // 36B20
    void* Unused68[2];
    NTSTATUS (*VcmUnreserve)(void* reservation);                                    // 36F00
    void* Unused80[2];
    NTSTATUS (*VcmBack)(void* reservation, PMDL mdl);                               // 372A0
    NTSTATUS (*VcmUnBack)(void* reservation);                                       // 37520
    void* (*VcmAssoc)(void* vcm, void* bank, ULONG flags);                          // 37650
    NTSTATUS (*VcmDisassoc)(void* association);                                     // 37790
    NTSTATUS (*VcmActivate)(void* association);                                     // 378C0
    NTSTATUS (*VcmDeactivate)(void* association);                                   // 379F0
    ULONG64 (*VcmGetDevAddr)(void* reservation);                                    // 37B20, 1 after a failure
    void* UnusedC8[23];
    BOOLEAN (*IsIommu)(void);                                                       // 39690
    void* Unused188;
};
static_assert(sizeof(Interface) == kSize && offsetof(Interface, Context) == 0x08 && offsetof(Interface, Dereference) == 0x18 && offsetof(Interface, Tag) == 0x20 &&
              offsetof(Interface, SetState) == 0x28 && offsetof(Interface, GetContextBankConfig) == 0x30 && offsetof(Interface, VcmCreate) == 0x50 &&
              offsetof(Interface, VcmFree) == 0x58 && offsetof(Interface, VcmReserve) == 0x60 && offsetof(Interface, VcmUnreserve) == 0x78 &&
              offsetof(Interface, VcmBack) == 0x90 && offsetof(Interface, VcmUnBack) == 0x98 && offsetof(Interface, VcmAssoc) == 0xA0 &&
              offsetof(Interface, VcmDisassoc) == 0xA8 && offsetof(Interface, VcmActivate) == 0xB0 && offsetof(Interface, VcmDeactivate) == 0xB8 &&
              offsetof(Interface, VcmGetDevAddr) == 0xC0 && offsetof(Interface, IsIommu) == 0x180, "layout of qcsmmu.sys");

// qccamavs7325.sys passes 0 and 0x80000000. Here device address 0 stays without a mapping, so that a write to it is a fault
// and not a change in the buffer. qcsmmu7325.sys takes any start below 0x02000000 the same way as 0 (B968, BF70), and hands
// out the first reservation at the start of the region (3A330).
constexpr ULONG64 kRegionStart = 0x00100000, kRegionSize = 0x7FF00000;
// As qccamavs7325.sys.
constexpr ULONG64 kReserveUnit = 0x4000;
constexpr ULONG kReserveFlags = 0x1E1;              // read and write, not cached

struct Client {
    PFILE_OBJECT File;
    Interface I;
    bool Queried;                                   // I holds a reference
    void* Bank;                                     // handle of EPC_CAMERA_BANK
    void* Vcm;
    void* Association;
    void* Reservation;
    bool Powered, Active, Backed;
};

inline bool Failed(epc_failure* failure, epc_status status, epc_smmu_step step, ULONG value)
{
    *failure = {static_cast<uint32_t>(status), static_cast<uint32_t>(step), value};
    return false;
}

inline void Close(Client* client)
{
    if (client->Queried && client->I.Dereference) client->I.Dereference(client->I.Context);
    if (client->File) ObDereferenceObject(client->File);
    RtlZeroMemory(client, sizeof(*client));
}

inline NTSTATUS Query(PDEVICE_OBJECT device, Interface* out)
{
    KEVENT done;
    IO_STATUS_BLOCK result;
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    PIRP irp = IoBuildSynchronousFsdRequest(IRP_MJ_PNP, device, nullptr, 0, nullptr, &done, &result);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    PIO_STACK_LOCATION next = IoGetNextIrpStackLocation(irp);
    next->MajorFunction = IRP_MJ_PNP;
    next->MinorFunction = IRP_MN_QUERY_INTERFACE;
    next->Parameters.QueryInterface.InterfaceType = &kInterface;
    next->Parameters.QueryInterface.Size = kSize;
    next->Parameters.QueryInterface.Version = kVersion;
    next->Parameters.QueryInterface.Interface = reinterpret_cast<PINTERFACE>(out);
    next->Parameters.QueryInterface.InterfaceSpecificData = nullptr;
    NTSTATUS status = IoCallDriver(device, irp);
    if (status == STATUS_PENDING) {
        (void)KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, nullptr);
        status = result.Status;
    }
    return status;
}

// Lists every link, takes the first one, as the camera driver of Windows does.
inline NTSTATUS OpenFirst(Client* client, epc_smmu_provider* out, PDEVICE_OBJECT* device, epc_smmu_step* step)
{
    PWSTR list = nullptr;
    *step = EPC_M_LINKS;
    NTSTATUS status = IoGetDeviceInterfaces(&kClass, nullptr, 0, &list);
    if (!NT_SUCCESS(status)) return status;
    for (PCWSTR link = list; *link != 0; ++out->Links) {
        UNICODE_STRING name;
        RtlInitUnicodeString(&name, link);
        if (out->Links < EPC_LINK_MAX) {
            ULONG written = 0;
            (void)RtlUnicodeToUTF8N(out->Link[out->Links], EPC_LINK_BYTES - 1, &written, link, name.Length);        // the rest is zero already
        }
        link += name.Length / sizeof(WCHAR) + 1;
    }
    status = STATUS_NOT_FOUND;
    if (*list != 0) {
        UNICODE_STRING name;
        RtlInitUnicodeString(&name, list);
        *step = EPC_M_OPEN;
        status = IoGetDeviceObjectPointer(&name, FILE_ALL_ACCESS, &client->File, device);
        if (!NT_SUCCESS(status)) client->File = nullptr;
    }
    ExFreePool(list);
    return status;
}

inline bool Complete(const Interface& i)
{
    return i.Dereference && i.SetState && i.GetContextBankConfig && i.VcmCreate && i.VcmFree && i.VcmReserve && i.VcmUnreserve && i.VcmBack && i.VcmUnBack && i.VcmAssoc &&
           i.VcmDisassoc && i.VcmActivate && i.VcmDeactivate && i.VcmGetDevAddr;
}

// Finds out who owns the bank. Changes nothing. The caller closes, whatever the result is.
inline bool Open(Client* client, epc_smmu_provider* out)
{
    PDEVICE_OBJECT device = nullptr;
    epc_smmu_step step;
    NTSTATUS status = OpenFirst(client, out, &device, &step);
    if (!NT_SUCCESS(status)) return Failed(&out->Result, EPC_SMMU_NO_PROVIDER, step, static_cast<ULONG>(status));
    status = Query(device, &client->I);
    if (!NT_SUCCESS(status)) return Failed(&out->Result, EPC_SMMU_NO_PROVIDER, EPC_M_QUERY, static_cast<ULONG>(status));
    client->Queried = true;
    const Interface& i = client->I;
    out->Size = i.Size;
    out->Version = i.Version;
    out->Tag = i.Tag;
    if (i.Size != kSize || i.Version != kVersion || i.Tag != kTag || !i.IsIommu) return Failed(&out->Result, EPC_SMMU_NO_PROVIDER, EPC_M_CHECK, i.Tag);
    out->IsIommu = i.IsIommu() != 0 ? 1u : 0u;
    if (out->IsIommu != 0) return Failed(&out->Result, EPC_SMMU_IS_IOMMU, EPC_M_CHECK, 1);
    if (!Complete(i)) return Failed(&out->Result, EPC_SMMU_NO_PROVIDER, EPC_M_CHECK, 0);
    BankList banks = {};
    status = i.GetContextBankConfig(i.Context, epi::cam::kActiveCamSocProfile.smmuCameraClientId, &banks);
    if (!NT_SUCCESS(status)) return Failed(&out->Result, EPC_SMMU_CALL, EPC_M_CONFIG, static_cast<ULONG>(status));
    out->RecordCount = static_cast<uint32_t>(banks.Count);
    if (banks.Count > EPC_SMMU_RECORDS) return Failed(&out->Result, EPC_SMMU_NO_BANK, EPC_M_CONFIG, out->RecordCount);
    for (ULONG n = 0; n < out->RecordCount; ++n) {
        const BankRecord& r = banks.Record[n];
        out->Record[n] = {r.Bank, r.Handle ? 1u : 0u, r.Flags};
        if (r.Bank == epi::cam::kActiveCamSocProfile.smmuCameraBank && !client->Bank) client->Bank = r.Handle;
    }
    if (!client->Bank) return Failed(&out->Result, EPC_SMMU_NO_BANK, EPC_M_CONFIG, out->RecordCount);
    return true;
}

inline void ReadClocks(const epc_io& io, uint32_t (&out)[EPC_MMU_CLK_VOTES])
{
    for (ULONG i = 0; i < EPC_MMU_CLK_VOTES; ++i) out[i] = io.Read(io.Context, epc_mmu_clk_table[i].Offset);
}

// Makes the buffer visible to the camera at one contiguous range of addresses. Needs the SMMU and the page of the votes mapped
// for reading. After a failure the caller has to call Unmap too.
inline bool Map(Client* client, const epc_io& io, PMDL mdl, ULONG size, epc_smmu_mapping* out)
{
    const Interface& i = client->I;
    const auto done = [out](epc_smmu_step step) { out->Step = step; };
    const auto call = [&](NTSTATUS status, epc_smmu_step step) {
        if (!NT_SUCCESS(status)) return Failed(&out->Result, EPC_SMMU_CALL, step, static_cast<ULONG>(status));
        done(step);
        return true;
    };
    const auto handle = [&](void* value, epc_smmu_step step) {
        if (!value) return Failed(&out->Result, EPC_SMMU_CALL, step, 0);
        done(step);
        return true;
    };
    out->Length = size;
    if (size > kRegionSize) return Failed(&out->Result, EPC_SMMU_ADDRESS, EPC_M_NONE, size);
    ReadClocks(io, out->MmuClkBefore);
    if (!epc_read_bank(&io, epi::cam::kActiveCamSocProfile.smmuCameraBank, &out->Before)) return Failed(&out->Result, EPC_SMMU_STATE, EPC_M_BEFORE, 0);
    if ((out->Before.Sctlr & EPC_SCTLR_M) != 0) return Failed(&out->Result, EPC_SMMU_BUSY, EPC_M_BEFORE, out->Before.Sctlr);
    if (out->Before.Stage != EPC_STAGE1_DISABLED_BYPASS || out->Before.Gfsr != 0) return Failed(&out->Result, EPC_SMMU_STATE, EPC_M_BEFORE, out->Before.Gfsr);
    done(EPC_M_BEFORE);

    client->Vcm = i.VcmCreate(kRegionStart, kRegionSize, 0);
    if (!handle(client->Vcm, EPC_M_CREATE)) return false;
    client->Association = i.VcmAssoc(client->Vcm, client->Bank, 0);
    if (!handle(client->Association, EPC_M_ASSOC)) return false;
    client->Powered = call(i.SetState(i.Context, TRUE), EPC_M_POWER);
    if (!client->Powered) return false;
    client->Active = call(i.VcmActivate(client->Association), EPC_M_ACTIVATE);
    if (!client->Active) return false;
    client->Reservation = i.VcmReserve(client->Vcm, (size + kReserveUnit - 1) & ~(kReserveUnit - 1), kReserveFlags);
    if (!handle(client->Reservation, EPC_M_RESERVE)) return false;
    client->Backed = call(i.VcmBack(client->Reservation, mdl), EPC_M_BACK);
    if (!client->Backed) return false;

    const ULONG64 address = i.VcmGetDevAddr(client->Reservation);
    out->AddressLow = static_cast<uint32_t>(address);
    out->AddressHigh = static_cast<uint32_t>(address >> 32);
    if (address == kNoAddress || address < kRegionStart || address % EPC_PAGE != 0 || address > 0xFFFFFFFFull - size) return Failed(&out->Result, EPC_SMMU_ADDRESS, EPC_M_ADDRESS, out->AddressLow);
    done(EPC_M_ADDRESS);
    (void)epc_read_bank(&io, epi::cam::kActiveCamSocProfile.smmuCameraBank, &out->Mapped);
    ReadClocks(io, out->MmuClkMapped);
    if (!epc_bank_translates(&out->Mapped)) return Failed(&out->Result, EPC_SMMU_STATE, EPC_M_MAPPED, out->Mapped.Sctlr);
    done(EPC_M_MAPPED);
    return true;
}

// Only when the write master has stopped. False: something could not be taken back. Then the client, the memory and its
// MDL must stay.
inline bool Unmap(Client* client, const epc_io& io, epc_smmu_mapping* out)
{
    const Interface& i = client->I;
    const auto call = [out](NTSTATUS status, epc_smmu_step step) {
        if (NT_SUCCESS(status)) return true;
        out->Kept = 1;
        return Failed(&out->Unwind, EPC_SMMU_CALL, step, static_cast<ULONG>(status));
    };
    if (!client->Vcm) return true;
    if (client->Backed && !call(i.VcmUnBack(client->Reservation), EPC_M_UNBACK)) return false;
    client->Backed = false;
    if (client->Reservation && !call(i.VcmUnreserve(client->Reservation), EPC_M_UNRESERVE)) return false;
    client->Reservation = nullptr;
    if (client->Active && !call(i.VcmDeactivate(client->Association), EPC_M_DEACTIVATE)) return false;
    client->Active = false;
    if (client->Powered && !call(i.SetState(i.Context, FALSE), EPC_M_UNPOWER)) return false;
    client->Powered = false;
    if (client->Association && !call(i.VcmDisassoc(client->Association), EPC_M_DISASSOC)) return false;
    client->Association = nullptr;
    if (!call(i.VcmFree(client->Vcm), EPC_M_FREE)) return false;
    client->Vcm = nullptr;
    // qcsmmu.sys only clears SCTLR.M. TTBR0 and TCR keep values that have no effect then.
    (void)epc_read_bank(&io, epi::cam::kActiveCamSocProfile.smmuCameraBank, &out->After);
    ReadClocks(io, out->MmuClkAfter);
    if (out->After.Stage != EPC_STAGE1_DISABLED_BYPASS || out->After.Gfsr != 0) (void)Failed(&out->Unwind, EPC_SMMU_STATE, EPC_M_AFTER, out->After.Sctlr);
    return true;
}

} // namespace smmu
