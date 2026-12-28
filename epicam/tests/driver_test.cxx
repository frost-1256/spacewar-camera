// SPDX-License-Identifier: MIT
//
// The driver itself (driver.cxx) on fakes of KMDF, down to the registers of the model.
#include "driver_system.hxx"

static void Requests()
{
    System s;
    ULONG_PTR written = 0;
    s.S.WritesForbidden = true;
    epc_diag_request look = {EPC_DIAG_TBU_STATUS};
    CHECK(s.Ioctl(IOCTL_EPICAM_DIAG, &look, sizeof(look), sizeof(epc_diag), &written) == STATUS_SUCCESS && s.Out<epc_diag>().TbuStatusRead == 1 && s.Kernel.Maps == 10);
    look.Flags = 0;
    s.Kernel.Maps = 0;
    CHECK(s.Ioctl(IOCTL_EPICAM_DIAG, &look, sizeof(look), sizeof(epc_diag), &written) == STATUS_SUCCESS && written == sizeof(epc_diag));
    CHECK(s.Out<epc_diag>().Version == 0x01000100 && s.Out<epc_diag>().CamccRead == 0 && s.Out<epc_diag>().Camcc[0] == 0 && s.Out<epc_diag>().TlmmCtl[21] == 0x881 && s.Kernel.Maps == 9 && s.S.TcuReads == 2);
    s.S.WritesForbidden = false;
    const Before before(s.S);
    CHECK(s.Ioctl(IOCTL_EPICAM_CLOCK_CHECK, nullptr, 0, sizeof(epc_clock_report), &written) == STATUS_SUCCESS && written == sizeof(epc_clock_report));
    CHECK(s.Out<epc_clock_report>().Result.Status == EPC_OK && s.Out<epc_clock_report>().Cci[1].Version[0] == 0x10020008);
    for (uint32_t sensor = 0; sensor < 3; ++sensor) {
        const epc_probe_report& r = s.Probe(sensor, 2);     // in and out share a buffer: the request must survive
        CHECK(r.Passed == 2 && r.Sensor == sensor && r.Requested == 2);
    }
    CHECK(s.Probe(EPC_UW, 1, EPC_FLAG_UW_VAF71).Passed == 1);
    before.CheckRestored(s.S);
}

static void Refused()
{
    System s;
    CHECK(s.Ioctl(EPICAM_IOCTL(8), nullptr, 0, 4096) == STATUS_INVALID_DEVICE_REQUEST);
    epc_diag_request look = {0};
    CHECK(s.Ioctl(IOCTL_EPICAM_DIAG, &look, sizeof(look), sizeof(epc_diag) - 1) == STATUS_BUFFER_TOO_SMALL && s.Ioctl(IOCTL_EPICAM_DIAG, nullptr, 0, sizeof(epc_diag)) == STATUS_BUFFER_TOO_SMALL);
    look.Flags = 2;
    CHECK(s.Ioctl(IOCTL_EPICAM_DIAG, &look, sizeof(look), sizeof(epc_diag)) == STATUS_INVALID_PARAMETER);
    CHECK(s.Ioctl(IOCTL_EPICAM_CLOCK_CHECK, nullptr, 0, sizeof(epc_clock_report) - 1) == STATUS_BUFFER_TOO_SMALL);
    epc_probe_request in = {0, 1, 0};
    CHECK(s.Ioctl(IOCTL_EPICAM_PROBE, &in, sizeof(in) - 1, sizeof(epc_probe_report)) == STATUS_BUFFER_TOO_SMALL);
    CHECK(s.Ioctl(IOCTL_EPICAM_PROBE, &in, sizeof(in), sizeof(epc_probe_report) - 1) == STATUS_BUFFER_TOO_SMALL);
    const epc_probe_request bad[] = {{3, 1, 0}, {0xFFFFFFFF, 1, 0}, {0, 0, 0}, {0, 11, 0}, {0, 1, EPC_FLAG_UW_VAF71}, {1, 1, EPC_FLAG_UW_VAF71}, {2, 1, 1}};
    for (const auto& b : bad) CHECK(s.Ioctl(IOCTL_EPICAM_PROBE, &b, sizeof(b), sizeof(epc_probe_report)) == STATUS_INVALID_PARAMETER);
    CHECK(s.S.Writes.empty() && s.S.Reads == 0);
    // Not enough memory for a mapping: nothing is touched, nothing leaks.
    const struct { ULONG Code; int Maps; size_t Out; } codes[] = {{IOCTL_EPICAM_DIAG, 9, sizeof(epc_diag)}, {IOCTL_EPICAM_CLOCK_CHECK, 5, sizeof(epc_clock_report)}, {IOCTL_EPICAM_PROBE, 4, sizeof(epc_probe_report)}};
    for (const auto& c : codes)
        for (int fail = 1; fail <= c.Maps; ++fail) {
            s.Kernel.FailMap = fail;
            CHECK(s.Ioctl(c.Code, &in, sizeof(in), c.Out) == STATUS_INSUFFICIENT_RESOURCES && s.S.Reads == 0);
        }
}

static void EndsEarly()
{
    for (int by = 0; by < 2; ++by) {
        System s;
        const Before before(s.S);
        int calls = 0;
        // Cancelled, or the device leaves D0, in the middle of the power sequence.
        g_cancelled = [&] {
            if (++calls != 8) return by == 0 && calls > 8;
            if (by == 0) return true;
            FakeRequest none = {};
            s.Device->Queue.Config.EvtIoStop(&s.Device->Queue, &none, 0);
            return false;
        };
        const epc_probe_report& r = s.Probe(EPC_WIDE, 5);
        CHECK(r.Cycles == 1 && r.Cycle[0].Result.Status == EPC_CANCELLED && r.Cycle[0].Teardown.Status == EPC_OK && !s.S.Events.empty() && s.S.Cci[1].Starts == 0);
        before.CheckRestored(s.S);
        g_cancelled = nullptr;
        CHECK(s.Probe(EPC_WIDE).Passed == (by == 0 ? 1u : 0u));                 // until D0 comes back
        s.Wake();
        CHECK(s.Probe(EPC_WIDE).Passed == 1);
    }
}

static void Waits()
{
    System s;                                               // the kernel wait ends early: the rest is made up for
    s.Kernel.Early = 700;
    CHECK(s.Probe(EPC_UW).Passed == 1);
    const std::vector<Event>& e = s.S.Events;
    CHECK(e[0].What == 77 && e[1].Time - e[0].Time >= 1000 && e[6].What == kMclk + 1 && e[6].Time - e[5].Time >= 10000);
    // Access outside of the windows
    CHECK(IoRead(GetContext(g_device), 0x0AC4A000) == 0xFFFFFFFF);
}

static void ReadOnlyWindows()
{
    System s;
    DeviceContext* context = GetContext(g_device);
    WdfWaitLockAcquire(context->HwLock, nullptr);
    CHECK(MapFor(context, EPC_MODE_DIAG, 0));
    for (const auto& m : s.Kernel.Mapped) CHECK(m.second.second == (PAGE_READONLY | PAGE_NOCACHE));
    IoWrite(context, 0x00126004, 1);                        // even if the core tried
    IoWrite(context, 0x15000000, 1);
    CHECK(s.S.Writes.empty() && IoRead(context, 0x00127004) == 0x8000000B && IoRead(context, 0x00128000) == 0xFFFFFFFF && IoRead(context, 0x00126005) == 0xFFFFFFFF);
    Unmap(context);
    CHECK(MapFor(context, EPC_MODE_CLOCK, 0) && IoRead(context, 0x00127004) == 0xFFFFFFFF);     // display clocks: only for diag
    IoWrite(context, 0x0AC4A004, 1);
    IoWrite(context, 0x0AC40000, 1);
    IoWrite(context, 0x0F114000, 1);
    CHECK(s.S.Writes.empty());
    Unmap(context);
    CHECK(MapFor(context, EPC_MODE_CAPTURE, 0, 0) && s.Kernel.Mapped.size() == 9 && s.Kernel.Mapped[0x0017D000].second == (PAGE_READONLY | PAGE_NOCACHE) && s.Kernel.Mapped[0x15000000].second == (PAGE_READONLY | PAGE_NOCACHE));
    IoWrite(context, 0x15093000, 1);
    CHECK(s.S.Writes.empty());
    Unmap(context);
    WdfWaitLockRelease(context->HwLock);
}

static void Receiver()
{
    System s;
    s.S.Phone();
    const Before before(s.S);
    s.AllowReceiver(false);
    ULONG_PTR written = 0;
    epc_receiver_request which = {3};
    CHECK(s.Ioctl(IOCTL_EPICAM_RECEIVER_CHECK, &which, sizeof(which), sizeof(epc_receiver_report)) == STATUS_INVALID_PARAMETER && s.Ioctl(IOCTL_EPICAM_RECEIVER_CHECK, nullptr, 0, sizeof(epc_receiver_report)) == STATUS_BUFFER_TOO_SMALL);
    which.Sensor = 0;
    CHECK(s.Ioctl(IOCTL_EPICAM_RECEIVER_CHECK, &which, sizeof(which), sizeof(epc_receiver_report) - 1) == STATUS_BUFFER_TOO_SMALL && s.S.Reads == 0);
    for (uint32_t sensor : {1u, 2u}) {                      // the windows are those of the camera: its CCI, its PHY
        which.Sensor = sensor;
        s.S.Camera = static_cast<int>(sensor);
        CHECK(s.Ioctl(IOCTL_EPICAM_RECEIVER_CHECK, &which, sizeof(which), sizeof(epc_receiver_report)) == STATUS_SUCCESS && s.Out<epc_receiver_report>().Result.Status == EPC_OK && s.Out<epc_receiver_report>().Camera == sensor);
        before.CheckRestored(s.S);
    }
    which.Sensor = 0;
    s.S.Camera = 0;
    CHECK(s.Ioctl(IOCTL_EPICAM_RECEIVER_CHECK, &which, sizeof(which), sizeof(epc_receiver_report), &written) == STATUS_SUCCESS && written == sizeof(epc_receiver_report));
    CHECK(s.Out<epc_receiver_report>().Result.Status == EPC_OK && s.Kernel.Allocations == 0);
    before.CheckRestored(s.S);
    for (int qos = 0; qos < 2; ++qos) {
        CHECK(s.Capture({1, (qos ? EPC_CAPTURE_QOS : 0u) | EPC_CAPTURE_TBU, 0, 0}, EPC_CAPTURE_OUTPUT, sizeof(epc_capture_request), &written) == STATUS_SUCCESS && written == EPC_CAPTURE_OUTPUT);
        CHECK(s.Report().Result.Status == EPC_OK && s.Report().FrameValid && s.Kernel.Allocations == 1 + qos && s.Kernel.Frees == 1 + qos);
        for (uint32_t i = 0; i < EPC_FRAME_MAX; i += 101) CHECK(s.Frame[EPC_CAPTURE_HEADER + i] == Soc::FrameByte(s.S.LastFrame, i));
        before.CheckRestored(s.S);
    }
}

static void CaptureRefused()
{
    System s;
    s.S.Phone();
    CHECK(s.Capture({1, 0, 0, 0}, EPC_CAPTURE_OUTPUT - 1) == STATUS_BUFFER_TOO_SMALL && s.Capture({1, 0, 0, 0}, EPC_CAPTURE_OUTPUT, sizeof(epc_capture_request) - 1) == STATUS_BUFFER_TOO_SMALL);
    CHECK(s.Capture({11, 0, 0, 0}) == STATUS_INVALID_PARAMETER);
    s.Kernel.FailMemory = true;
    CHECK(s.Capture({1, 0, 0, 0}) == STATUS_INSUFFICIENT_RESOURCES);
    s.Kernel.FailMemory = false;
    for (ULONGLONG at : {0x1'9C000000ull, 0xFFF00000ull, 0ull}) {
        s.Kernel.MemoryAt = at;
        CHECK(s.Capture({1, 0, 0, 0}) == STATUS_INSUFFICIENT_RESOURCES && s.Kernel.Memory.empty());
    }
    s.Kernel.MemoryAt = 0x9C000000;
    for (int fail = 1; fail <= 10; ++fail) {
        s.Kernel.FailMap = fail;
        CHECK(s.Capture({1, EPC_CAPTURE_QOS, 0, 0}) == STATUS_INSUFFICIENT_RESOURCES);
    }
    CHECK(s.S.Reads == 0 && s.S.Writes.empty() && s.Kernel.Allocations == s.Kernel.Frees);
    s.S.Smmu[0x93000] |= 1;                                 // blocked at the SMMU: the memory goes back at once
    CHECK(s.Capture({1, EPC_CAPTURE_TBU, 0, 0}) == STATUS_SUCCESS && s.Report().Result.Status == EPC_DMA_BLOCKED && !s.Report().FrameValid && s.Kernel.Allocations == s.Kernel.Frees);
    for (size_t i = EPC_CAPTURE_HEADER; i < s.Frame.size(); i += 1001) CHECK(s.Frame[i] == 0);        // nothing old gets out
}

// Memory that the hardware may still write to is never given back, and there is no second try.
static void NotQuiet()
{
    System s;
    s.S.Phone();
    s.S.FailVfeResetLater = true;
    CHECK(s.Capture({1, EPC_CAPTURE_TBU, 0, 0}) == STATUS_SUCCESS && !s.Report().Quiet && s.Report().DmaArmed && s.Kernel.Allocations == 1 && s.Kernel.Frees == 0);
    const size_t writes = s.S.Writes.size();
    CHECK(s.Capture({1, 0, 0, 0}) == STATUS_DEVICE_HARDWARE_ERROR && s.S.Writes.size() == writes && s.Kernel.Allocations == 1);
    // Nothing may disturb what is still running. Looking is fine.
    const epc_probe_request probe = {0, 1, 0};
    const epc_diag_request look = {0};
    CHECK(s.Ioctl(IOCTL_EPICAM_PROBE, &probe, sizeof(probe), sizeof(epc_probe_report)) == STATUS_DEVICE_HARDWARE_ERROR);
    for (ULONG code : {IOCTL_EPICAM_CLOCK_CHECK, IOCTL_EPICAM_RECEIVER_CHECK, IOCTL_EPICAM_TBU_CHECK, IOCTL_EPICAM_MMU_CHECK}) CHECK(s.Ioctl(code, nullptr, 0, 100000) == STATUS_DEVICE_HARDWARE_ERROR);
    CHECK(s.Ioctl(IOCTL_EPICAM_DIAG, &look, sizeof(look), sizeof(epc_diag)) == STATUS_SUCCESS && s.S.Writes.size() == writes && s.S.TbuOn(0x50) && s.S.TbuOn(0x58));
}

// The caller changes its memory all the time. The driver must not care, and must not show anything before the end.
static void HostileCaller()
{
    System s;
    s.S.Phone();
    int looks = 0;
    s.Kernel.OnRegister = [&] {
        if (s.Frame.empty()) return;
        ++looks;
        if (looks > 1) for (size_t i = 0; i < 4096; i += 4) { uint32_t v; memcpy(&v, &s.Frame[i], 4); CHECK(v == 0xFFFFFFFF); }
        memset(s.Frame.data(), 0xFF, EPC_CAPTURE_HEADER);
    };
    CHECK(s.Capture({0, EPC_CAPTURE_TBU, 0, 0}) == STATUS_SUCCESS && looks > 1000);
    s.Kernel.OnRegister = nullptr;
    CHECK(s.Report().Version == 0x01000100 && s.Report().Result.Status == EPC_OK && s.Report().FrameValid == 1 && s.Report().FrameAddress == 0x9C020000 && s.Kernel.Frees == 1);
    // A failure leaves no frame behind, only the report.
    s.S.Overrun = 300000;
    CHECK(s.Capture({0, EPC_CAPTURE_TBU, 0, 0}) == STATUS_SUCCESS && s.Report().Result.Status == EPC_GUARD_BROKEN && !s.Report().FrameValid);
    for (size_t i = EPC_CAPTURE_HEADER; i < s.Frame.size(); i += 1001) CHECK(s.Frame[i] == 0);

    System none;
    g_failPrivate = true;
    FakeInit init;
    CHECK(g_add(nullptr, &init) == STATUS_INSUFFICIENT_RESOURCES);
    g_failPrivate = false;
}

static void Bisection()
{
    System s;
    s.S.Phone();
    const Before before(s.S);
    s.S.VotesAllowed = true;
    ULONG_PTR written = 0;
    CHECK(s.Ioctl(IOCTL_EPICAM_TBU_CHECK, nullptr, 0, sizeof(epc_tbu_report) - 1) == STATUS_BUFFER_TOO_SMALL);
    s.Kernel.Maps = 0;
    CHECK(s.Ioctl(IOCTL_EPICAM_TBU_CHECK, nullptr, 0, sizeof(epc_tbu_report), &written) == STATUS_SUCCESS && written == sizeof(epc_tbu_report) && s.Kernel.Maps == 1);
    CHECK(s.Out<epc_tbu_report>().Result.Status == EPC_OK && s.Out<epc_tbu_report>().Ready[1] == 0x8022F000);
    before.CheckRestored(s.S);
    CHECK(s.Capture({0, EPC_CAPTURE_DRY, 0, 0}) == STATUS_SUCCESS && s.Report().Result.Status == EPC_OK && !s.Report().FrameValid && s.S.Written == 0 && s.Kernel.Allocations == 1 && s.Kernel.Frees == 1);
    for (size_t i = EPC_CAPTURE_HEADER; i < s.Frame.size(); ++i) if (s.Frame[i] != 0x5A) CHECK(!"pattern");
    before.CheckRestored(s.S);
    CHECK(s.Capture({0, 0, 0, 0}) == STATUS_SUCCESS && s.Report().Result.Status == EPC_TBU_OFF && s.S.Written == 0);
}

static const epc_mmu_report& Mmu(System& s, uint32_t flags)
{
    const epc_mmu_request in = {flags};
    ULONG_PTR written = 0;
    const size_t writes = s.S.Writes.size();
    CHECK(s.Ioctl(IOCTL_EPICAM_MMU_CHECK, &in, sizeof(in), sizeof(epc_mmu_report), &written) == STATUS_SUCCESS && written == sizeof(epc_mmu_report));
    CHECK(s.S.Writes.size() == writes && s.Kernel.Pool.empty() && s.Out<epc_mmu_report>().Version == 0x01000100 && s.Out<epc_mmu_report>().Flags == flags);          // no register is written
    return s.Out<epc_mmu_report>();
}
static bool NothingLeft(const System& s) { return s.Smmu.Clean() && s.Kernel.Allocations == s.Kernel.Frees && !s.Kernel.Mdl && !s.Kernel.Cached; }
using Names = std::vector<std::string>;
static const Names kUp = {"config", "create", "assoc", "on", "activate", "reserve", "back", "address"};
static const Names kDown = {"unback", "unreserve", "deactivate", "off", "disassoc", "free"};

static void MmuQuery()
{
    System s;
    s.S.Phone();
    for (int pending : {0, 1}) {
        s.Smmu.Pending = pending != 0;
        const epc_smmu_provider& p = Mmu(s, 0).Provider;
        CHECK(p.Result.Status == EPC_OK && p.Links == 2 && std::string(p.Link[0]) == "\\??\\ROOT#SMMU#0000#{36079ae4}" && std::string(p.Link[1]) == "\\??\\second\xC3\xA4");
        CHECK(p.Size == 0x190 && p.Version == 0 && p.Tag == 0x49554D4D && p.IsIommu == 0 && p.RecordCount == 6 && p.Record[3].Bank == 19 && p.Record[3].HasHandle == 1 && p.Record[3].Flags == 0x713);
        CHECK(s.S.Reads == 0 && s.Kernel.Maps == 0 && s.Kernel.Allocations == 0 && NothingLeft(s) && s.Smmu.Opens == static_cast<int>(pending) + 1);
    }
    CHECK(s.Smmu.Log == Names({"config", "config"}));

    struct Case { void (*Break)(FakeSmmu&); uint32_t Status, Step, Value; };
    const Case cases[] = {
        {[](FakeSmmu& f) { f.Exists = false; }, EPC_SMMU_NO_PROVIDER, EPC_M_LINKS, 0xC0000225},
        {[](FakeSmmu& f) { f.Query = STATUS_NOT_SUPPORTED; }, EPC_SMMU_NO_PROVIDER, EPC_M_QUERY, 0xC00000BB},
        {[](FakeSmmu& f) { f.Query = STATUS_NOT_SUPPORTED; f.Pending = true; }, EPC_SMMU_NO_PROVIDER, EPC_M_QUERY, 0xC00000BB},
        {[](FakeSmmu& f) { f.Size = 0x198; }, EPC_SMMU_NO_PROVIDER, EPC_M_CHECK, 0x49554D4D},
        {[](FakeSmmu& f) { f.Version = 1; }, EPC_SMMU_NO_PROVIDER, EPC_M_CHECK, 0x49554D4D},
        {[](FakeSmmu& f) { f.Tag = 0x12345678; }, EPC_SMMU_NO_PROVIDER, EPC_M_CHECK, 0x12345678},
        {[](FakeSmmu& f) { f.MissingSlot = 0x180; }, EPC_SMMU_NO_PROVIDER, EPC_M_CHECK, 0x49554D4D},
        {[](FakeSmmu& f) { f.IsIommu = true; }, EPC_SMMU_IS_IOMMU, EPC_M_CHECK, 1},
        {[](FakeSmmu& f) { f.FailAt = 1; }, EPC_SMMU_CALL, EPC_M_CONFIG, 0xC0000001},
        {[](FakeSmmu& f) { f.Banks = {{16, true}, {18, true}}; }, EPC_SMMU_NO_BANK, EPC_M_CONFIG, 2},
        {[](FakeSmmu& f) { f.Banks[3].second = false; }, EPC_SMMU_NO_BANK, EPC_M_CONFIG, 6},
        {[](FakeSmmu& f) { f.Count = 13; }, EPC_SMMU_NO_BANK, EPC_M_CONFIG, 13},
    };
    for (const Case& c : cases)
        for (uint32_t flags : {0u, 1u}) {                   // with --test-map nothing is mapped either
            System x;
            x.S.Phone();
            c.Break(x.Smmu);
            const epc_mmu_report& r = Mmu(x, flags);
            if (r.Provider.Result.Status != c.Status || r.Provider.Result.Address != c.Step) printf("status %u at step %u\n", r.Provider.Result.Status, r.Provider.Result.Address);
            CHECK(r.Provider.Result.Status == c.Status && r.Provider.Result.Address == c.Step && r.Provider.Result.Value == c.Value && r.Mapping.Step == 0 && NothingLeft(x) && x.S.Reads == 0);
        }
    for (ULONG slot : {0x28u, 0x30u, 0x50u, 0x58u, 0x60u, 0x78u, 0x90u, 0x98u, 0xA0u, 0xA8u, 0xB0u, 0xB8u, 0xC0u}) {
        System x;
        x.Smmu.MissingSlot = slot;
        CHECK(Mmu(x, 1).Provider.Result.Status == EPC_SMMU_NO_PROVIDER && x.Smmu.Log.empty() && NothingLeft(x));
    }
    System x;
    x.Smmu.Opens = -1;                                      // access denied: there is no file object to close
    CHECK(Mmu(x, 0).Provider.Result.Status == EPC_SMMU_NO_PROVIDER && x.Out<epc_mmu_report>().Provider.Result.Address == EPC_M_OPEN && x.Smmu.Closes == 0);
    x.Smmu.Opens = 0;
    g_failIrp = true;
    CHECK(Mmu(x, 0).Provider.Result.Address == EPC_M_QUERY && NothingLeft(x));
    g_failIrp = false;

    const epc_mmu_request bad = {2}, test = {1};
    CHECK(x.Ioctl(IOCTL_EPICAM_MMU_CHECK, &bad, sizeof(bad), sizeof(epc_mmu_report)) == STATUS_INVALID_PARAMETER && x.Ioctl(IOCTL_EPICAM_MMU_CHECK, &test, 3, sizeof(epc_mmu_report)) == STATUS_BUFFER_TOO_SMALL);
    CHECK(x.Ioctl(IOCTL_EPICAM_MMU_CHECK, &test, sizeof(test), sizeof(epc_mmu_report) - 1) == STATUS_BUFFER_TOO_SMALL);
    const int opens = x.Smmu.Opens;
    for (int fail = 1; fail <= 4; ++fail) {
        (fail <= 2 ? x.Kernel.FailMap : x.Kernel.FailPool) = fail <= 2 ? fail : fail == 3 ? 1 : 0;
        x.Kernel.FailMdl = fail == 4;
        CHECK(x.Ioctl(IOCTL_EPICAM_MMU_CHECK, &test, sizeof(test), sizeof(epc_mmu_report)) == STATUS_INSUFFICIENT_RESOURCES && NothingLeft(x));
        x.Kernel.FailMdl = false;
    }
    CHECK(x.Smmu.Opens == opens);
}

static void TestMap()
{
    Names all = kUp;
    all.insert(all.end(), kDown.begin(), kDown.end());
    System s;
    s.S.Phone();
    for (int again = 0; again < 2; ++again) {               // what the first time leaves in TTBR0 does not stop the second
        s.Smmu.Log.clear();
        const epc_smmu_mapping& m = Mmu(s, EPC_MMU_TEST_MAP).Mapping;
        CHECK(m.Result.Status == EPC_OK && m.Unwind.Status == EPC_OK && m.Kept == 0 && m.Step == EPC_M_MAPPED && m.Length == 0x10000 && m.AddressLow == 0x00100000 && m.AddressHigh == 0);
        CHECK(s.Smmu.Log == all && NothingLeft(s));
        CHECK(m.Before.Stage == EPC_STAGE1_DISABLED_BYPASS && m.Mapped.Stage == EPC_STAGE1_ACTIVE && m.Mapped.Ttbr0Low == 0x7654000 && m.Mapped.Tcr == 0x12345 && m.After.Stage == EPC_STAGE1_DISABLED_BYPASS && m.After.Bank == 19);
        CHECK(m.Before.Ttbr0Low == (again ? 0x1230000u : 0u) && m.MmuClkBefore[2] == 0x80000500 && m.MmuClkMapped[2] == 0x500 && m.MmuClkMapped[0] == 0x80000200 && m.MmuClkAfter[2] == 0x80000500);
    }
    // Each call fails once. On the way up, everything before it is taken back.
    for (size_t at = 2; at <= kUp.size(); ++at) {
        System x;
        x.S.Phone();
        x.Smmu.FailAt = static_cast<int>(at);
        const epc_smmu_mapping& m = Mmu(x, 1).Mapping;
        static const uint32_t steps[] = {EPC_M_CREATE, EPC_M_ASSOC, EPC_M_POWER, EPC_M_ACTIVATE, EPC_M_RESERVE, EPC_M_BACK, EPC_M_ADDRESS};
        CHECK(m.Result.Status == (at == 8 ? uint32_t{EPC_SMMU_ADDRESS} : uint32_t{EPC_SMMU_CALL}) && m.Result.Address == steps[at - 2] && m.Unwind.Status == EPC_OK && NothingLeft(x) && (x.S.Smmu[0x93000] & 1) == 0);
        x.Smmu.FailAt = 0;
        CHECK(Mmu(x, 1).Mapping.Result.Status == EPC_OK);
    }
    // On the way down, everything stays from there on, also the memory, and there is no second try.
    for (size_t at = 0; at < kDown.size(); ++at) {
        System x;
        x.S.Phone();
        x.Smmu.FailAt = static_cast<int>(kUp.size() + at + 1);
        const epc_smmu_mapping& m = Mmu(x, 1).Mapping;
        CHECK(m.Result.Status == EPC_OK && m.Unwind.Status == EPC_SMMU_CALL && m.Unwind.Address == EPC_M_UNBACK + at && m.Unwind.Value == 0xC0000001 && m.Kept == 1);
        CHECK(x.Smmu.Log.size() == kUp.size() + at + 1 && x.Kernel.Frees == 0 && x.Kernel.Mdl && x.Smmu.References == 1 && x.Smmu.Closes == 0);
        const epc_mmu_request in = {1};
        CHECK(x.Ioctl(IOCTL_EPICAM_MMU_CHECK, &in, sizeof(in), sizeof(epc_mmu_report)) == STATUS_DEVICE_HARDWARE_ERROR && x.Capture({0, 0, 0, 0}) == STATUS_DEVICE_HARDWARE_ERROR);
    }
    struct Case { void (*Break)(System&); uint32_t Status, Step; bool Called; };
    const Case cases[] = {
        {[](System& x) { x.S.MapBank(true); }, EPC_SMMU_BUSY, EPC_M_BEFORE, false},
        {[](System& x) { x.S.Smmu[0x104C] = 0x30000; }, EPC_SMMU_STATE, EPC_M_BEFORE, false},
        {[](System& x) { x.S.Smmu[0x48] = 2; }, EPC_SMMU_STATE, EPC_M_BEFORE, false},
        {[](System& x) { x.S.Smmu[0x24] = 0x60000013; }, EPC_SMMU_STATE, EPC_M_BEFORE, false},               // only 19 banks
        {[](System& x) { x.Smmu.ActivateDoesNothing = true; }, EPC_SMMU_STATE, EPC_M_MAPPED, true},
        {[](System& x) { x.Smmu.Address = 1; }, EPC_SMMU_ADDRESS, EPC_M_ADDRESS, true},
        {[](System& x) { x.Smmu.Address = 0x00100800; }, EPC_SMMU_ADDRESS, EPC_M_ADDRESS, true},
        {[](System& x) { x.Smmu.Address = 0xFFFF0000; }, EPC_SMMU_ADDRESS, EPC_M_ADDRESS, true},
        {[](System& x) { x.Smmu.Address = 0x1'00100000; }, EPC_SMMU_ADDRESS, EPC_M_ADDRESS, true},
    };
    for (const Case& c : cases) {
        System x;
        x.S.Phone();
        c.Break(x);
        const epc_smmu_mapping& m = Mmu(x, 1).Mapping;
        if (m.Result.Status != c.Status) printf("status %u at step %u\n", m.Result.Status, m.Result.Address);
        CHECK(m.Result.Status == c.Status && m.Result.Address == c.Step && m.Unwind.Status == EPC_OK && NothingLeft(x) && (x.Smmu.Log.size() > 1) == c.Called);
    }
    for (ULONGLONG low : {0x0ull, 0xFF000ull}) {            // below the region that was asked for
        System x;
        x.S.Phone();
        x.Smmu.Address = low;
        CHECK(Mmu(x, 1).Mapping.Result.Status == EPC_SMMU_ADDRESS && NothingLeft(x));
    }
    System stays;                                           // every call succeeds, but the bank goes on translating
    stays.S.Phone();
    stays.Smmu.DeactivateDoesNothing = true;
    CHECK(Mmu(stays, 1).Mapping.Unwind.Status == EPC_SMMU_STATE && stays.Out<epc_mmu_report>().Mapping.Unwind.Address == EPC_M_AFTER && NothingLeft(stays));
}

static void MappedCapture()
{
    const uint32_t flags = EPC_CAPTURE_SMMU | EPC_CAPTURE_TBU | EPC_CAPTURE_TBU_CLKS | EPC_CAPTURE_IFE0;
    System s;
    s.S.Phone();
    s.S.NeedMmuClks = true;
    const Before before(s.S);
    for (uint32_t i = 1; i < 3; ++i) {
        CHECK(s.Capture({0, flags, 0, 0}) == STATUS_SUCCESS);
        const epc_receiver_report& r = s.Report();
        if (r.Result.Status != EPC_OK) printf("status %u at 0x%X = 0x%X\n", r.Result.Status, r.Result.Address, r.Result.Value);
        CHECK(r.Result.Status == EPC_OK && r.Teardown.Status == EPC_OK && r.FrameValid && r.FrameAddress == 0x00120000 && r.Provider.RecordCount == 6 && r.Mapping.Length == EPC_BUFFER_SIZE && r.Mapping.After.Stage == EPC_STAGE1_DISABLED_BYPASS);
        CHECK(r.HeaderAddress == 0x00100000 && r.Frame.HeaderChanged == 16 && r.Frame.Header[0] == 0xC0 && r.Frame.Header[15] == 0xCF && r.Frame.Header[16] == 0xA5);
        CHECK(NothingLeft(s) && s.S.Written == i);
        for (uint32_t k = 0; k < EPC_FRAME_MAX; k += 101) CHECK(s.Frame[EPC_CAPTURE_HEADER + k] == Soc::FrameByte(s.S.LastFrame, k));
        before.CheckRestored(s.S);
    }
    CHECK(s.Capture({0, flags | EPC_CAPTURE_DRY, 0, 0}) == STATUS_SUCCESS && s.Report().Result.Status == EPC_OK && NothingLeft(s));
    for (size_t i = EPC_CAPTURE_HEADER; i < s.Frame.size(); ++i) if (s.Frame[i] != 0x5A) CHECK(!"pattern");
    CHECK(s.Capture({0, flags | EPC_CAPTURE_ARM, 0, 0}) == STATUS_SUCCESS && s.Report().Result.Status == EPC_OK && s.Report().DmaArmed && !s.Report().FrameValid && NothingLeft(s));
    for (size_t i = EPC_CAPTURE_HEADER; i < s.Frame.size(); i += 101) CHECK(s.Frame[i] == 0);
    CHECK(s.Capture({0, EPC_CAPTURE_ARM | EPC_CAPTURE_TBU, 0, 0}) == STATUS_SUCCESS && s.Report().Result.Status == EPC_OK && NothingLeft(s) && s.S.Written == 2);          // also without the mapping
    before.CheckRestored(s.S);

    CHECK(s.Capture({0, flags, 0, 0, 3}) == STATUS_INVALID_PARAMETER);
    for (uint32_t sensor : {1u, 2u}) {
        System x;
        x.S.Phone();
        CHECK(x.Capture({0, flags, 0, 0, sensor}) == STATUS_SUCCESS && x.Report().Result.Status == EPC_OK && x.Report().FrameValid && x.Report().Camera == sensor && NothingLeft(x));
        for (uint32_t k = 0; k < kCameras[sensor].Lines * kCameras[sensor].LineBytes; k += 101) CHECK(x.Frame[EPC_CAPTURE_HEADER + k] == Soc::FrameByte(x.S.LastFrame, k));
        x.Smmu.FailAt = 2;
        x.Smmu.Calls = 0;
        CHECK(x.Capture({0, flags, 0, 0, sensor}) == STATUS_SUCCESS && x.Report().Result.Status == EPC_SMMU_CALL && x.Report().Camera == sensor);
    }
    System broken;                                          // the frame runs into the guard: seen through the mapping too
    broken.S.Phone();
    broken.S.Overrun = 300000;
    CHECK(broken.Capture({0, flags, 0, 0}) == STATUS_SUCCESS && broken.Report().Result.Status == EPC_GUARD_BROKEN && NothingLeft(broken));

    // No mapping, no camera.
    for (int at = 1; at <= static_cast<int>(kUp.size()); ++at) {
        System x;
        x.S.Phone();
        x.Smmu.FailAt = at;
        CHECK(x.Capture({0, flags, 0, 0}) == STATUS_SUCCESS);
        const epc_receiver_report& r = x.Report();
        CHECK(r.Version == 0x01000100 && r.Capture == 1 && r.Flags == flags && r.Quiet == 1 && r.Result.Status >= EPC_SMMU_CALL && r.Teardown.Status == EPC_OK && !r.DmaArmed && x.S.Writes.empty() && NothingLeft(x));
    }
    // The picture is good, but the mapping cannot be taken back.
    for (size_t at = 0; at < kDown.size(); ++at) {
        System x;
        x.S.Phone();
        x.Smmu.FailAt = static_cast<int>(kUp.size() + at + 1);
        CHECK(x.Capture({0, flags, 0, 0}) == STATUS_SUCCESS && x.Report().FrameValid && x.Report().Teardown.Status == EPC_SMMU_CALL && x.Report().Teardown.Address == EPC_M_UNBACK + at);
        CHECK(x.Kernel.Frees == 0 && x.Smmu.References == 1 && x.Capture({0, 0, 0, 0}) == STATUS_DEVICE_HARDWARE_ERROR);
    }
    // No proof of the stop: not one call to take anything back, memory and power stay.
    for (uint32_t arm : {0u, uint32_t{EPC_CAPTURE_ARM}}) {
        System x;
        x.S.Phone();
        x.S.FailVfeResetLater = true;
        CHECK(x.Capture({0, flags | arm, 0, 0}) == STATUS_SUCCESS && !x.Report().Quiet && x.Report().DmaArmed && x.Smmu.Log == kUp);
        CHECK(x.Kernel.Frees == 0 && x.Kernel.Mdl && x.Smmu.References == 1 && x.Smmu.Closes == 0 && x.Smmu.Power == 1 && (x.S.Smmu[0x93000] & 1) == 1 && x.S.MmuClkOn(0x18));
        const epc_diag_request look = {0};
        CHECK(x.Capture({0, flags, 0, 0}) == STATUS_DEVICE_HARDWARE_ERROR && x.Ioctl(IOCTL_EPICAM_DIAG, &look, sizeof(look), sizeof(epc_diag)) == STATUS_SUCCESS && x.Smmu.Log == kUp);
    }
    System x;
    x.S.Phone();
    x.Kernel.FailPool = 1;
    CHECK(x.Capture({0, flags, 0, 0}) == STATUS_INSUFFICIENT_RESOURCES && NothingLeft(x));
    x.Kernel.FailMdl = true;
    CHECK(x.Capture({0, flags, 0, 0}) == STATUS_INSUFFICIENT_RESOURCES && NothingLeft(x) && x.Smmu.Opens == 0);
    CHECK(IoRead(GetContext(g_device), 0x15000000) == 0xFFFFFFFF);
}

int main()
{
    MmuQuery();
    TestMap();
    MappedCapture();
    HostileCaller();
    Bisection();
    Receiver();
    CaptureRefused();
    NotQuiet();
    Requests();
    Refused();
    EndsEarly();
    Waits();
    ReadOnlyWindows();
    printf("driver_test: %d checks\n", g_checks);
    return 0;
}
