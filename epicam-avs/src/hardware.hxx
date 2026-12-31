// SPDX-License-Identifier: MIT
// Hardware adapter derived from EpiCam 1.0.0.9.
constexpr ULONG kMaxWindows = 12;
constexpr ULONG kTag = 'maCE';

static_assert(sizeof(epc_receiver_report) <= EPC_CAPTURE_HEADER, "the report fits in front of the frame");

struct Window { ULONG Physical, Size; UCHAR* Base; bool Writable; };

struct DeviceContext {
    volatile LONG Abort;                        // the device leaves D0
    Window Windows[kMaxWindows];
    ULONG WindowCount;
    epc_core Core;
    epc_smmu Smmu;
    epc_receiver_report Report;                // of a capture, in nonpaged memory that only the driver can see
    void* Buffer;                               // of the capture that runs, or of the one that got stuck
    PMDL Mdl;                                   // only if the buffer is mapped through qcsmmu.sys
    PMDL Slots[EPC_SLOT_COUNT];                 // cache invalidation of displaced ring slots only
    PEX_TIMER PollTimer;                       // one-shot, high resolution, ring request only
    smmu::Client Client;
    bool Stuck;                                 // a write master may still be running, or a mapping could not be taken back
};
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
    return context->Abort != 0;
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

