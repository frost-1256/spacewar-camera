// SPDX-License-Identifier: MIT
//
// The driver itself (driver.cxx) on fakes of KMDF, down to the registers of the arbiter.
#include "fakes/ntddk.h"
#include "../src/driver/driver.cxx"
#include <memory>

struct System {
    FakeKernel Kernel;
    std::unique_ptr<FakeDevice> Device = std::make_unique<FakeDevice>();
    Board& B = Kernel.Hw;
    bool WatchTimerLost = false;

    System()
    {
        g_k = &Kernel;
        g_device = Device.get();
        g_display = {};
        g_crash = nullptr;
    }
    FakeTimer& Backstop() { return Device->Timers[0]; }
    FakeTimer& WatchTimer() { return Device->Timers[1]; }
    WDF_PNPPOWER_EVENT_CALLBACKS& Power() { return Device->Init.Power; }

    void Load()
    {
        CHECK(DriverEntry(nullptr, nullptr) == STATUS_SUCCESS);
        FakeInit init;
        CHECK(g_add(nullptr, &init) == STATUS_SUCCESS);
        CHECK(Device->Init.Name == L"\\Device\\EpiFlash" && Device->Link == L"\\DosDevices\\EpiFlash" && Device->Init.Secure);
        CHECK(Device->Init.Sddl == L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;IU)");     // nobody else, and no full access
        CHECK(!Backstop().Passive && WatchTimer().Passive && Device->TimerCount == 2);
        CHECK(Power().EvtDevicePrepareHardware(g_device, nullptr, nullptr) == STATUS_SUCCESS && g_display.Run && g_crash);
        Wake();
        CHECK(B.MmioReads == 0 && B.MmioWrites == 0 && Kernel.Maps == 0);
    }
    void Wake() { CHECK(Power().EvtDeviceD0Entry(g_device, WdfPowerDeviceD3) == STATUS_SUCCESS); Idle(); }
    void Sleep(WDF_POWER_DEVICE_STATE state = WdfPowerDeviceD3)
    {
        CHECK(Power().EvtDeviceD0Exit(g_device, state) == STATUS_SUCCESS);
        Idle();
        CHECK(NoTimers());
    }
    void Release()
    {
        CHECK(Power().EvtDeviceReleaseHardware(g_device, nullptr) == STATUS_SUCCESS);
        Idle();
        CHECK(Kernel.Mapped.empty() && NoTimers() && !g_display.Run && !g_crash);
    }
    bool NoTimers() { return !Backstop().Armed && !WatchTimer().Armed; }
    void Idle() const { CHECK(Kernel.Irql == 0 && Kernel.WaitLocks == 0 && Kernel.SpinLocks == 0); }
    void Display(ULONG state, ULONG size = sizeof(ULONG))
    {
        CHECK(g_display.Run(&GUID_CONSOLE_DISPLAY_STATE, &state, size, g_display.Context) == STATUS_SUCCESS);
        Idle();
    }

    void FireBackstop()
    {
        const int irql = Kernel.Irql;
        Kernel.Irql = 2;
        Backstop().Armed = false;
        Backstop().Run(&Backstop());
        Kernel.Irql = irql;
    }
    void FireWatchTimer() { WatchTimer().Armed = false; WatchTimer().Run(&WatchTimer()); Idle(); }
    // Lets time pass and runs what is due, in order.
    void Run(uint64_t us)
    {
        int steps = 0;
        const uint64_t end = B.Now + us;
        for (;;) {
            FakeTimer* next = nullptr;
            for (FakeTimer& t : Device->Timers)
                if (t.Armed && t.Due <= end && !(&t == &WatchTimer() && WatchTimerLost) && (!next || t.Due < next->Due)) next = &t;
            if (!next) break;
            CHECK(++steps < 100000);                        // a timer that is always due
            if (next->Due > B.Now) B.Now = next->Due;
            if (next == &Backstop()) FireBackstop();
            else FireWatchTimer();
        }
        if (B.Now < end) B.Now = end;
    }

    NTSTATUS Ioctl(ULONG code, void* in, size_t inSize, void* out, size_t outSize, ULONG_PTR* written = nullptr)
    {
        FakeRequest r = {in, inSize, out, outSize, 0, 0, 0};
        Device->Queue.Io(&Device->Queue, &r, outSize, inSize, code);
        CHECK(r.Completed == 1);
        Idle();
        if (written) *written = r.Written;
        return r.Status;
    }
    EPIFLASH_STATUS Status()
    {
        EPIFLASH_STATUS s;
        ULONG_PTR written = 0;
        const uint32_t before = B.SpmiWrites;
        CHECK(Ioctl(IOCTL_EPIFLASH_STATUS, nullptr, 0, &s, sizeof(s), &written) == STATUS_SUCCESS && written == sizeof(s) && s.Version == 1);
        CHECK(before == B.SpmiWrites);
        return s;
    }
    NTSTATUS Torch(ULONG ma) { EPIFLASH_TORCH in = {ma}; return Ioctl(IOCTL_EPIFLASH_TORCH, &in, sizeof(in), nullptr, 0); }
    NTSTATUS Flash(ULONG ma, ULONG ms) { EPIFLASH_FLASH in = {ma, ms}; return Ioctl(IOCTL_EPIFLASH_FLASH, &in, sizeof(in), nullptr, 0); }
    NTSTATUS Off() { return Ioctl(IOCTL_EPIFLASH_OFF, nullptr, 0, nullptr, 0); }
};

static void LoadAndProbe()
{
    System s;
    s.B.WritesForbidden = true;
    s.Load();
    auto r = std::make_unique<EPIFLASH_PROBE_RESULT>();
    ULONG_PTR written = 0;
    for (int i = 0; i < 2; ++i) {
        CHECK(s.Ioctl(IOCTL_EPIFLASH_PROBE, nullptr, 0, r.get(), sizeof(*r), &written) == STATUS_SUCCESS && written == sizeof(*r));
        const EPIFLASH_STATUS& p = r->Status;
        CHECK(p.Blocked == 0 && p.BusWrites == 0 && p.BusErrors == 0 && p.ArbiterVersion == 0x50020000 && r->Valid == ~0u);
        CHECK(memcmp(r->Registers, s.B.Regs, 256) == 0);
        CHECK(p.Ppid == 0x2EE && p.Apid == 152 && p.Owner == 0 && p.MapEntries == 1 && p.OwnedEntries == 1 && p.Id == 0x1807 && p.ExpectedId == 0x1807 && p.Revision == 0x001);
        CHECK(p.Flags == (EPIFLASH_FLAG_POWERED | EPIFLASH_FLAG_LIVE) && p.Mode == 0 && p.CurrentMa == 0 && p.Timer[1] == 0x13 && p.Target[2] == 0x9F && p.Strobe[0] == 0x8D &&
              p.Resolution == 0xA5 && p.ChannelEnable == 0x50);
        // Only our own pages, and none in chnls.
        CHECK(s.Kernel.Mapped.size() == 3 && s.Kernel.Mapped.count(0x0C440000) == 1 && s.Kernel.Mapped.count(0x0C40A000) == 1 && s.Kernel.Mapped.count(0x0E604000) == 1);
    }
    CHECK(s.Off() == STATUS_SUCCESS);                       // nothing to switch off: no write
    char tiny[2];
    CHECK(s.Ioctl(IOCTL_EPIFLASH_PROBE, nullptr, 0, tiny, sizeof(tiny)) == STATUS_BUFFER_TOO_SMALL);
    CHECK(s.Ioctl(IOCTL_EPIFLASH_STATUS, nullptr, 0, tiny, sizeof(tiny)) == STATUS_BUFFER_TOO_SMALL);
    CHECK(s.Ioctl(IOCTL_EPIFLASH_TORCH, tiny, sizeof(tiny), nullptr, 0) == STATUS_BUFFER_TOO_SMALL);
    CHECK(s.Ioctl(IOCTL_EPIFLASH_FLASH, tiny, sizeof(tiny), nullptr, 0) == STATUS_BUFFER_TOO_SMALL);
    CHECK(s.Ioctl(EPIFLASH_CODE(5, FILE_WRITE_ACCESS), nullptr, 0, nullptr, 0) == STATUS_INVALID_DEVICE_REQUEST);
    s.Sleep(WdfPowerDeviceD3Final);
    s.Release();
    CHECK(s.B.SpmiWrites == 0);
}

static void ClosedGate()
{
    System s;
    s.B.WritesForbidden = true;
    s.B.Owner[152] = 3;
    s.Load();
    CHECK(s.Torch(10) == STATUS_ACCESS_DENIED && s.Flash(100, 10) == STATUS_ACCESS_DENIED && s.Off() == STATUS_ACCESS_DENIED);
    CHECK(s.Status().Blocked == EPIFLASH_BLOCK_OWNER && s.Status().Owner == 3 && s.Status().BusWrites == 0 && s.Status().Lights == 0 && s.NoTimers());
    s.B.Owner[152] = 0;
    s.B.Regs[7] = 0x20;
    CHECK(s.Torch(10) == STATUS_ACCESS_DENIED && s.Status().Blocked == EPIFLASH_BLOCK_FAULT && s.Status().Fault == 0x2000);
    s.B.Regs[7] = 0;                                        // works without a restart
    s.B.WritesForbidden = false;
    CHECK(s.Torch(10) == STATUS_SUCCESS && s.Kernel.Mapped.count(0x0C600000 + 152 * 0x10000) == 1 && s.Off() == STATUS_SUCCESS);
    for (int n = 1; n <= 4; ++n) {                          // any mapping fails
        System m;
        m.B.WritesForbidden = true;
        m.Load();
        m.Kernel.FailMap = n;
        CHECK(m.Torch(10) == STATUS_ACCESS_DENIED && m.NoTimers());
        m.Sleep();
        m.Release();
    }
}

static void Timed()
{
    System s;
    s.Load();
    CHECK(s.Flash(1000, 200) == STATUS_SUCCESS && s.B.LightOn() && s.B.LedUa == 1000000);
    EPIFLASH_STATUS st = s.Status();
    CHECK(st.Mode == EPIFLASH_MODE_FLASH && st.CurrentMa == 1000 && st.RemainingMs <= 200 && st.RemainingMs >= 197 && st.ModuleEnable == 0x80 && st.ChannelEnable == 0x59);
    s.Run(150000);
    CHECK(s.B.LightOn());
    s.Run(100000);
    CHECK(s.B.Tidy() && s.B.LastOnUs >= 199000 && s.B.LastOnUs <= 202000 && s.NoTimers());
    st = s.Status();
    CHECK(st.TimedStops == 1 && st.WatchdogStops == 0 && st.Lights == 1 && st.Mode == 0 && st.LastError == 0 && st.LastFault == 0 && st.RemainingMs == 0);
    CHECK(s.Flash(100, 10) == STATUS_DEVICE_BUSY && s.Status().RetryMs > 0 && s.NoTimers());
    s.Run(1000000);
    CHECK(s.Flash(100, 500) == STATUS_SUCCESS);
    s.Run(600000);
    CHECK(s.B.Tidy() && s.B.LastOnUs >= 499000 && s.B.LastOnUs <= 502000);
    CHECK(s.Torch(0) == STATUS_INVALID_PARAMETER && s.Torch(301) == STATUS_INVALID_PARAMETER && s.Flash(99, 100) == STATUS_INVALID_PARAMETER &&
          s.Flash(1001, 100) == STATUS_INVALID_PARAMETER && s.Flash(500, 501) == STATUS_INVALID_PARAMETER && s.Flash(500, 9) == STATUS_INVALID_PARAMETER);
    // The torch: on until somebody says off, but not for ever.
    CHECK(s.Torch(299) == STATUS_SUCCESS && s.B.LedUa == 290000);
    s.Run(30000000);
    st = s.Status();
    CHECK(s.B.LightOn() && st.Mode == EPIFLASH_MODE_TORCH && st.CurrentMa == 290 && st.RemainingMs > 569000 && st.RemainingMs <= 570000);
    CHECK(s.Off() == STATUS_SUCCESS && s.B.Tidy() && s.NoTimers() && s.Status().RequestedStops == 1);
    CHECK(s.Torch(300) == STATUS_SUCCESS);
    s.Run(599900000);
    CHECK(s.B.LightOn());
    s.Run(200000);
    CHECK(s.B.Tidy() && s.NoTimers() && s.Status().TimedStops == 3 && s.Status().WatchdogStops == 0 && s.Status().FaultStops == 0);
}

static void Replace()
{
    System s;
    s.Load();
    CHECK(s.Torch(100) == STATUS_SUCCESS);
    s.Run(1200000);
    const ULONGLONG due = s.WatchTimer().Due, backstop = s.Backstop().Due;
    CHECK(s.Torch(301) == STATUS_INVALID_PARAMETER && s.Flash(100, 501) == STATUS_INVALID_PARAMETER && s.B.LightOn());
    CHECK(s.WatchTimer().Due == due && s.Backstop().Due == backstop && s.WatchTimer().Armed && s.Backstop().Armed);
    CHECK(s.Flash(500, 300) == STATUS_SUCCESS && s.B.LedUa == 500000 && s.B.Starts == 2);
    s.FireWatchTimer();                                     // the callback of the torch comes too late and does nothing
    CHECK(s.B.LightOn() && s.WatchTimer().Armed);
    s.Run(290000);
    CHECK(s.B.LightOn());
    s.Run(20000);
    CHECK(s.B.Tidy() && s.B.LastOnUs <= 302000);
    CHECK(s.Torch(100) == STATUS_SUCCESS);
    const uint32_t starts = s.B.Starts;
    CHECK(s.Flash(500, 300) == STATUS_DEVICE_BUSY && s.B.LightOn() && s.B.Starts == starts && s.Backstop().Armed && s.WatchTimer().Armed);
    s.Run(5000000);
    CHECK(s.B.LightOn() && s.B.Starts == starts && s.Off() == STATUS_SUCCESS);
    s.FireWatchTimer();                                     // and after the end
    CHECK(s.B.Tidy() && s.NoTimers() && s.Status().TimedStops == 1);
}

static void Watchdog()
{
    // The thread that looks after the light never runs.
    for (const int kind : {0, 1, 2}) {                      // a flash, a new torch, a torch that has been on for a while
        const bool torch = kind != 0;
        System s;
        s.Load();
        CHECK((torch ? s.Torch(300) : s.Flash(1000, 100)) == STATUS_SUCCESS);
        if (kind == 2) s.Run(10000000);
        CHECK(s.B.LightOn() && s.Status().WatchdogStops == 0);
        const uint64_t lost = s.B.Now;
        s.WatchTimerLost = true;
        s.Run(20000000);
        CHECK(s.B.Dark() && s.B.OnSince + s.B.LastOnUs <= lost + (torch ? 3010000 : 510000));
        s.WatchTimerLost = false;
        s.Run(10);
        CHECK(s.B.Tidy() && s.NoTimers() && s.Status().WatchdogStops == 1);
        CHECK(s.Torch(10) == STATUS_SUCCESS && s.B.LightOn());  // usable again
        s.Run(10000000);
        CHECK(s.B.LightOn() && s.Status().WatchdogStops == 1);
    }
    // A fault while the torch is on.
    System f;
    f.Load();
    CHECK(f.Torch(300) == STATUS_SUCCESS);
    f.Run(5000000);
    f.B.Regs[0x07] = 0x10;
    f.Run(501000);
    CHECK(f.B.Tidy() && f.NoTimers() && f.Status().FaultStops == 1 && f.Status().LastFault == 0x1000 && f.Torch(10) == STATUS_ACCESS_DENIED);
    // The bus fails when the time is up: tried until it works.
    System b;
    b.Load();
    CHECK(b.Torch(300) == STATUS_SUCCESS);
    b.B.FailWrites = b.B.FailReads = 2;
    b.Run(1500000);
    CHECK(b.B.LightOn() && b.WatchTimer().Armed && b.Backstop().Armed);
    b.B.FailWrites = b.B.FailReads = 0;
    CHECK(b.Status().LastError == static_cast<ULONG>(HwError::StopFailed));
    b.Run(60000);
    CHECK(b.B.Tidy() && b.NoTimers());

    // Armed before the light goes on: the backstop strikes after any bus transaction.
    int total = 0;
    {
        System c;
        c.Load();
        c.Kernel.AfterSpinLock = [&] { ++total; if (c.B.Switched()) CHECK(c.Backstop().Armed); };
        CHECK(c.Torch(300) == STATUS_SUCCESS);
        c.Kernel.AfterSpinLock = nullptr;
    }
    CHECK(total >= 40);
    for (int at = 1; at <= total; ++at) {
        System c;
        c.Load();
        int n = 0;
        c.Kernel.AfterSpinLock = [&] {
            if (++n != at) return;
            c.FireBackstop();
            CHECK(!c.B.LightOn());
        };
        const NTSTATUS status = c.Torch(300);
        c.Kernel.AfterSpinLock = nullptr;
        CHECK(!c.B.LightOn() || status == STATUS_SUCCESS);
        c.Run(700000000);
        CHECK(c.B.Dark() && c.NoTimers());
    }
}

static void PowerAndRemoval()
{
    System s;
    s.Load();
    CHECK(s.Torch(300) == STATUS_SUCCESS);
    s.Sleep();
    CHECK(s.B.Tidy());
    const uint32_t accesses = s.B.MmioReads + s.B.MmioWrites;
    s.FireWatchTimer();                                     // a callback that was already on its way
    s.FireBackstop();
    s.Display(0);
    CHECK(s.Torch(10) == STATUS_DEVICE_NOT_READY && s.Off() == STATUS_DEVICE_NOT_READY && s.Status().Blocked == EPIFLASH_BLOCK_NOT_PROBED);
    CHECK(accesses == s.B.MmioReads + s.B.MmioWrites && s.Status().Flags == 0);
    s.Wake();
    CHECK(s.Torch(10) == STATUS_SUCCESS);
    // The display: dimmed is fine, off is not, and other messages do not count.
    s.Display(2);
    s.Display(1);
    s.Display(0, 1);
    const GUID other = {};
    ULONG off = 0;
    CHECK(g_display.Run(&other, &off, sizeof(off), g_display.Context) == STATUS_SUCCESS && s.B.LightOn());
    s.Display(0);
    CHECK(s.B.Tidy() && s.NoTimers() && s.Status().PowerStops == 1);
    s.Display(0);
    CHECK(s.Status().PowerStops == 1 && s.Torch(10) == STATUS_SUCCESS);
    s.Sleep(WdfPowerDeviceD3Final);
    s.Release();
    CHECK(s.B.Tidy());
    // Surprise: released without leaving D0
    System r;
    r.Load();
    CHECK(r.Torch(300) == STATUS_SUCCESS);
    r.Release();
    CHECK(r.B.Tidy());
    // The bus is dead when the system goes to sleep: no hang, no timer left behind.
    System d;
    d.Load();
    CHECK(d.Torch(300) == STATUS_SUCCESS);
    d.B.HangWrites = true;
    const uint64_t start = d.B.Now;
    d.Sleep(WdfPowerDeviceD3Final);
    CHECK(d.B.Now - start < 100000);
    d.Release();
    // Never used: sleep and removal do not touch the hardware.
    System n;
    n.B.WritesForbidden = true;
    n.Load();
    n.Display(0);
    n.Sleep();
    n.Wake();
    n.Sleep(WdfPowerDeviceD3Final);
    n.Release();
    CHECK(n.B.MmioReads == 0 && n.B.MmioWrites == 0);
    // Off on request also ends what an earlier driver left behind.
    System f;
    f.B.Regs[0x46] = 0x80;
    f.B.Regs[0x4E] = 0x5F;
    f.Load();
    CHECK(f.Torch(100) == STATUS_ACCESS_DENIED && f.B.Switched() && f.Off() == STATUS_SUCCESS && f.B.Dark() && f.NoTimers());
    // Windows crashes, in the middle of a transaction.
    for (const bool on : {true, false}) {
        System c;
        c.Load();
        CHECK(c.Torch(300) == STATUS_SUCCESS);
        if (!on) { CHECK(c.Off() == STATUS_SUCCESS); c.B.WritesForbidden = true; }
        c.Kernel.Crashing = true;
        c.Kernel.Irql = 15;
        c.Device->Spin.Held = true;
        g_crash->Run(g_crash->Buffer, g_crash->Length);
        CHECK(c.B.Dark());
    }
    // No notification, no driver; and nothing is left behind.
    System x;
    CHECK(DriverEntry(nullptr, nullptr) == STATUS_SUCCESS);
    FakeInit init;
    CHECK(g_add(nullptr, &init) == STATUS_SUCCESS);
    g_display.Fail = true;
    CHECK(!NT_SUCCESS(x.Power().EvtDevicePrepareHardware(g_device, nullptr, nullptr)));
    x.Release();
}

static void ReverseGuard()
{
    for (bool torch : {false, true}) {
        for (int activeAt : {0, 1, 2}) {
            System s;
            s.Load();
            s.Kernel.PeerActiveAt = activeAt;
            const NTSTATUS result = torch ? s.Torch(100) : s.Flash(100, 50);
            CHECK(result == (activeAt ? STATUS_INVALID_DEVICE_STATE : STATUS_SUCCESS));
            CHECK(s.B.LightOn() == !activeAt && s.NoTimers() == (activeAt != 0));
            if (activeAt == 1) CHECK(s.B.MmioReads == 0 && s.B.MmioWrites == 0);
            CHECK(s.Kernel.PeerCalls == (activeAt == 1 ? 1 : 2));
            CHECK(((s.Status().Blocked & EPIFLASH_BLOCK_REVERSE) != 0) == (activeAt != 0));
            s.Release();
        }
    }
    System s;
    s.Load();
    auto r = std::make_unique<EPIFLASH_PROBE_RESULT>();
    CHECK(s.Ioctl(IOCTL_EPIFLASH_PROBE, nullptr, 0, r.get(), sizeof(*r)) == STATUS_SUCCESS);
    CHECK(s.Status().Mode == 0 && s.Kernel.PeerCalls == 0);
    s.Kernel.PeerActiveAt = 3;
    CHECK(s.Torch(100) == STATUS_SUCCESS);
    s.FireWatchTimer();
    CHECK(!s.B.LightOn() && s.NoTimers() && s.Status().PowerStops == 1 && s.Kernel.PeerCalls == 3);
    s.Release();
}

int main()
{
    ReverseGuard();
    LoadAndProbe();
    ClosedGate();
    Timed();
    Replace();
    Watchdog();
    PowerAndRemoval();
    std::printf("driver_test: %d checks\n", g_checks);
}
