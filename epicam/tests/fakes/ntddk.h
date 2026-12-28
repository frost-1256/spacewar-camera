// SPDX-License-Identifier: MIT
//
// The part of the WDK that driver.cxx uses, for driver_test.cxx. The fakes check IRQL, locks, mappings and
// lifetime; hardware access ends in the model of the chip. Time only passes in the waits of the driver.
#pragma once
#define WIN32_NO_STATUS
#include <windows.h>
#include <winioctl.h>
#include <winternl.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>
#include <functional>
#include <map>
#include <string>
#include <memory>
#include <cstddef>
#include <vector>
#include "../soc_model.hxx"

struct FakeKernel {
    Soc Hw;
    int WaitLocks = 0;
    std::map<ULONGLONG, std::pair<size_t, ULONG>> Mapped;
    int Maps = 0, FailMap = 0;                      // fail the n-th mapping
    ULONG Early = 0;                                // a wait ends this much too soon
    ULONG Stalled = 0;
    std::vector<ULONGLONG> Memory;                  // the contiguous buffer
    ULONGLONG MemoryAt = 0x9C000000;
    bool FailMemory = false;
    int Allocations = 0, Frees = 0;
    std::function<void()> OnRegister;               // before each register access

    // Pool. Device is what the hardware sees of the mapped buffer: the caches are only written back and dropped on request.
    std::map<void*, std::unique_ptr<unsigned char[]>> Pool;
    int FailPool = 0;                               // fail the n-th allocation
    void* Cached = nullptr;
    std::vector<ULONGLONG> CachedMemory, Device;
    struct FakeMdl* Mdl = nullptr;
    bool MdlBuilt = false, FailMdl = false;
    void* Allocate(size_t size)
    {
        auto memory = std::make_unique<unsigned char[]>(size);
        void* const p = memory.get();
        Pool[p] = std::move(memory);
        return p;
    }
};
inline FakeKernel* g_k;
struct FakeTimer { bool allocated, armed; };
using PEX_TIMER = FakeTimer*;
inline FakeTimer g_timer;
inline bool g_failTimer;
constexpr ULONG EX_TIMER_HIGH_RESOLUTION = 4;
inline PEX_TIMER ExAllocateTimer(void*, void*, ULONG flags)
{
    CHECK(!g_timer.allocated && flags == EX_TIMER_HIGH_RESOLUTION);
    if (g_failTimer) return nullptr;
    g_timer.allocated = true;
    return &g_timer;
}
inline void ExSetTimer(PEX_TIMER t, LONGLONG due, LONGLONG period, void*)
{
    CHECK(t == &g_timer && t->allocated && !t->armed && due == -10000 && !period);
    t->armed = true;
}
inline NTSTATUS KeWaitForSingleObject(PEX_TIMER t, int, int, BOOLEAN alertable, void* timeout)
{
    CHECK(t == &g_timer && t->armed && !alertable && !timeout);
    t->armed = false;
    g_k->Hw.Advance(1000);
    return STATUS_SUCCESS;
}
inline void ExDeleteTimer(PEX_TIMER t, BOOLEAN cancel, BOOLEAN wait, void*)
{
    CHECK(t == &g_timer && t->allocated && !t->armed && cancel && wait);
    *t = {};
}

using PHYSICAL_ADDRESS = LARGE_INTEGER;
constexpr ULONGLONG kFakeVa = 0x7A0000000000ull;
inline void* MmMapIoSpaceEx(PHYSICAL_ADDRESS address, size_t size, ULONG protect)
{
    const ULONGLONG pa = static_cast<ULONGLONG>(address.QuadPart);
    CHECK(g_k->WaitLocks == 1 && pa % 0x1000 == 0 && size % 0x1000 == 0 && pa < 0x100000000ull);
    CHECK(protect == (PAGE_READONLY | PAGE_NOCACHE) || protect == (PAGE_READWRITE | PAGE_NOCACHE));
    ++g_k->Maps;
    if (g_k->FailMap && --g_k->FailMap == 0) return nullptr;
    for (const auto& m : g_k->Mapped) CHECK(pa >= m.first + m.second.first || pa + size <= m.first);
    g_k->Mapped[pa] = {size, protect};
    return reinterpret_cast<void*>(kFakeVa + pa);
}
inline void MmUnmapIoSpace(void* va, size_t size)
{
    const auto it = g_k->Mapped.find(reinterpret_cast<ULONGLONG>(va) - kFakeVa);
    CHECK(it != g_k->Mapped.end() && it->second.first == size);
    g_k->Mapped.erase(it);
}
enum MEMORY_CACHING_TYPE { MmNonCached, MmCached, MmWriteCombined };
inline void* MmAllocateContiguousMemorySpecifyCache(size_t size, PHYSICAL_ADDRESS lowest, PHYSICAL_ADDRESS highest, PHYSICAL_ADDRESS boundary, MEMORY_CACHING_TYPE cache)
{
    CHECK(lowest.QuadPart == 0 && highest.QuadPart == 0xFFFFFFFF && boundary.QuadPart == 0 && cache == MmWriteCombined && g_k->Memory.empty());
    if (g_k->FailMemory) return nullptr;
    ++g_k->Allocations;
    g_k->Memory.assign(size / 8, 0);
    g_k->Hw.DmaHost = reinterpret_cast<uint8_t*>(g_k->Memory.data());
    g_k->Hw.DmaPhysical = static_cast<uint32_t>(g_k->MemoryAt);
    g_k->Hw.DmaSize = static_cast<uint32_t>(size);
    return g_k->Memory.data();
}
inline PHYSICAL_ADDRESS MmGetPhysicalAddress(void* va) { CHECK(va == g_k->Memory.data()); PHYSICAL_ADDRESS a; a.QuadPart = static_cast<LONGLONG>(g_k->MemoryAt); return a; }
inline void MmFreeContiguousMemorySpecifyCache(void* va, size_t size, MEMORY_CACHING_TYPE cache)
{
    CHECK(va == g_k->Memory.data() && size == g_k->Memory.size() * 8 && cache == MmWriteCombined && !g_k->Hw.Wm && g_k->Hw.Vfe[0x2208] != 3);
    ++g_k->Frees;
    g_k->Memory.clear();
    g_k->Memory.shrink_to_fit();
    g_k->Hw.DmaHost = nullptr;                      // whatever still arrives ends the test
}
inline uint32_t FakePa(const volatile ULONG* reg, bool write)
{
    const ULONGLONG pa = reinterpret_cast<ULONGLONG>(reg) - kFakeVa;
    bool ok = false;
    for (const auto& m : g_k->Mapped)
        ok = ok || (pa >= m.first && pa + 4 <= m.first + m.second.first && (!write || (m.second.second & PAGE_READWRITE) != 0));
    CHECK(ok && g_k->WaitLocks == 1);
    if (g_k->OnRegister) g_k->OnRegister();
    return static_cast<uint32_t>(pa);
}
inline ULONG READ_REGISTER_ULONG(volatile ULONG* reg) { return g_k->Hw.Read32(FakePa(reg, false)); }
inline void WRITE_REGISTER_ULONG(volatile ULONG* reg, ULONG value) { g_k->Hw.Write32(FakePa(reg, true), value); }
inline void KeStallExecutionProcessor(ULONG us) { CHECK(us >= 1 && us <= 50); g_k->Stalled += us; g_k->Hw.Advance(us); }
enum { KernelMode = 0 };
inline NTSTATUS KeDelayExecutionThread(int mode, BOOLEAN alertable, LARGE_INTEGER* due)
{
    CHECK(mode == KernelMode && !alertable && due->QuadPart <= -10000 && due->QuadPart % 10 == 0);
    g_k->Hw.Advance(static_cast<uint32_t>(-due->QuadPart / 10) - g_k->Early);
    return STATUS_SUCCESS;
}
inline LARGE_INTEGER KeQueryPerformanceCounter(LARGE_INTEGER* frequency)
{
    LARGE_INTEGER now;
    frequency->QuadPart = 10000000;
    now.QuadPart = static_cast<LONGLONG>(g_k->Hw.Now * 10);
    return now;
}

// ---- memory that can be mapped for the camera ----
struct FakeMdl { void* Va; size_t Size; };
using PMDL = FakeMdl*;
constexpr ULONGLONG POOL_FLAG_NON_PAGED = 0x40;
inline void* ExAllocatePool2(ULONGLONG flags, size_t size, ULONG tag)
{
    CHECK(flags == POOL_FLAG_NON_PAGED && size % 0x1000 == 0 && tag != 0 && !g_k->Cached);
    if (g_k->FailPool && --g_k->FailPool == 0) return nullptr;
    ++g_k->Allocations;
    g_k->CachedMemory.assign(size / 8, 0);
    g_k->Device.assign(size / 8, 0xEEEEEEEEEEEEEEEEull);
    return g_k->Cached = g_k->CachedMemory.data();
}
inline void ExFreePoolWithTag(void* p, ULONG tag)
{
    CHECK(p && p == g_k->Cached && tag != 0 && !g_k->Mdl && !g_k->Hw.DmaHost);          // no MDL and no mapping left
    ++g_k->Frees;
    g_k->Cached = nullptr;
    g_k->CachedMemory.clear();
    g_k->CachedMemory.shrink_to_fit();
    g_k->Device.clear();
    g_k->Device.shrink_to_fit();
}
inline void ExFreePool(void* p) { CHECK(g_k->Pool.erase(p) == 1); }
inline FakeMdl g_mdl;
inline FakeMdl g_slots[4];
inline int g_failSlot = -1;
inline PMDL IoAllocateMdl(void* va, ULONG size, BOOLEAN secondary, BOOLEAN quota, void* irp)
{
    if (va != g_k->Cached) {
        const auto offset = static_cast<unsigned char*>(va) - static_cast<unsigned char*>(g_k->Cached);
        CHECK(g_k->Mdl && offset >= 0x20000 && size == g_k->Hw.SlotRoom() && (offset - 0x20000) % g_k->Hw.SlotStride() == 0);
        const int slot = static_cast<int>((offset - 0x20000) / g_k->Hw.SlotStride());
        CHECK(slot < 4 && !g_slots[slot].Va && static_cast<size_t>(offset) + size <= g_k->CachedMemory.size() * 8);
        if (slot == g_failSlot) return nullptr;
        g_slots[slot] = {va, size};
        return &g_slots[slot];
    }
    CHECK(va == g_k->Cached && size == g_k->CachedMemory.size() * 8 && !secondary && !quota && !irp && !g_k->Mdl);
    if (g_k->FailMdl) return nullptr;
    g_mdl = {va, size};
    g_k->MdlBuilt = false;
    return g_k->Mdl = &g_mdl;
}
inline void MmBuildMdlForNonPagedPool(PMDL mdl) { CHECK(mdl && mdl->Va); if (mdl == g_k->Mdl) g_k->MdlBuilt = true; }
inline void IoFreeMdl(PMDL mdl) { CHECK(mdl && mdl->Va); if (mdl == g_k->Mdl) g_k->Mdl = nullptr; else *mdl = {}; }
inline void KeFlushIoBuffers(PMDL mdl, BOOLEAN read, BOOLEAN dma)
{
    if (mdl && mdl != g_k->Mdl) {
        CHECK(read && dma && g_k->MdlBuilt && mdl->Va);
        const auto offset = static_cast<unsigned char*>(mdl->Va) - static_cast<unsigned char*>(g_k->Cached);
        CHECK(offset >= 0 && static_cast<size_t>(offset) + mdl->Size <= g_k->Device.size() * 8);
        CHECK(g_k->Hw.Written > 0 && (g_k->Hw.Halted || g_k->Hw.Latched != g_k->Hw.DmaPhysical + offset));
        memcpy(mdl->Va, reinterpret_cast<uint8_t*>(g_k->Device.data()) + offset, mdl->Size);
        return;
    }
    CHECK(mdl && mdl == g_k->Mdl && g_k->MdlBuilt && dma);
    if (read) memcpy(g_k->CachedMemory.data(), g_k->Device.data(), mdl->Size);          // the caches are dropped, with everything that was not written back
    else memcpy(g_k->Device.data(), g_k->CachedMemory.data(), mdl->Size);
}
#define RtlInitUnicodeString FakeInitUnicodeString
#define RtlUnicodeToUTF8N FakeUnicodeToUtf8
inline void FakeInitUnicodeString(UNICODE_STRING* s, const wchar_t* text)
{
    s->Buffer = const_cast<wchar_t*>(text);
    s->Length = static_cast<USHORT>(wcslen(text) * 2);
    s->MaximumLength = static_cast<USHORT>(s->Length + 2);
}
inline NTSTATUS FakeUnicodeToUtf8(char* out, ULONG size, ULONG* written, const wchar_t* text, ULONG bytes)
{
    const int n = bytes == 0 ? 0 : WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(bytes / 2), out, static_cast<int>(size), nullptr, nullptr);
    *written = static_cast<ULONG>(n);
    return n != 0 ? STATUS_SUCCESS : STATUS_BUFFER_TOO_SMALL;
}

#ifndef DECLARE_CONST_UNICODE_STRING
#define DECLARE_CONST_UNICODE_STRING(name, text) \
    const UNICODE_STRING name = {sizeof(text) - sizeof(wchar_t), sizeof(text), const_cast<wchar_t*>(text)}
#endif
struct DRIVER_OBJECT;
using PDRIVER_OBJECT = DRIVER_OBJECT*;
using DRIVER_INITIALIZE = NTSTATUS(PDRIVER_OBJECT, PUNICODE_STRING);
