// SPDX-License-Identifier: MIT
// Complete KMDF calls on the register, noncoherent DMA and provider models.
#include "driver_system.hxx"

static void Clean(const System& x)
{
    CHECK(!g_timer.allocated);
    CHECK(x.Smmu.Clean() && !x.Kernel.Mdl && !x.Kernel.Cached && x.Kernel.Allocations == x.Kernel.Frees);
    for (const auto& slot : g_slots) CHECK(!slot.Va);
}

static void Calibration()
{
    for (uint32_t sensor : {1u, 2u}) for (unsigned i = 0; i < 10; ++i) {
        System x;
        Soc& s = x.S;
        if (i) s.Phone();
        const Before saved(s);
        const epc_receiver_request q = {sensor};
        const uint32_t limit = sensor == 1 ? 4095u : 1023u;
        if (i == 2) s.Eeprom[0] = s.Eeprom[2] = 0;
        if (i == 3) s.Eeprom[1] = s.Eeprom[3] = 65535;
        if (i == 4) s.Eeprom[1] = s.Eeprom[3] = s.Eeprom[0];
        if (i == 5) s.Eeprom[1] = s.Eeprom[3] = limit + 1;
        if (i == 6) ++s.Eeprom[2];
        if (i == 7) ++s.Eeprom[3];
        if (i == 8) s.Eeprom[0] = s.Eeprom[2] = limit + 1;
        if (i == 9) s.Words = 0;
        CHECK(x.Ioctl(IOCTL_EPICAM_AF_CAL, &q, sizeof(q), sizeof(epc_af_report)) == STATUS_SUCCESS);
        const auto& r = x.Out<epc_af_report>();
        CHECK(r.Camera == sensor && r.Version == 0x01000100 && !r.Teardown.Status);
        CHECK(r.Af.Sid == (sensor == 1 ? 0x50u : 0x51u));
        CHECK(r.Result.Status == static_cast<uint32_t>(i == 9 ? EPC_CCI_FIFO : i < 2 ? EPC_OK : EPC_AF_CAL_INVALID));
        CHECK(r.Af.Valid == (i < 2) && r.Af.Reads == (i == 9 ? 0u : 4u));
        if (i < 2) CHECK(r.Af.Macro == 0x345 && r.Af.Infinity == 0x123 && r.Af.MacroAgain == 0x345 && r.Af.InfinityAgain == 0x123);
        CHECK(s.Lens.empty() && s.SensorWrites.empty());
        for (const auto& e : s.Events) CHECK(i == 0 && e.What == 49);
        if (i) CHECK(!s.WritesTo(0x0F131000) && !s.WritesTo(0x0F131004));
        saved.CheckRestored(s);
    }
    System x;
    const epc_receiver_request front = {0};
    CHECK(x.Ioctl(IOCTL_EPICAM_AF_CAL, &front, sizeof(front), sizeof(epc_af_report)) == STATUS_INVALID_PARAMETER);
    CHECK(epc_focus_target(100, 201, 500, 0) == 151 && epc_focus_target(201, 100, 500, 0) == 150);
    CHECK(epc_focus_target(100, 201, 1000, 0) == 201 && epc_focus_target(201, 100, 0, 0) == 201);
    CHECK(epc_focus_target(100, 201, 65535, 1) == 201 && epc_focus_target(201, 100, 1, 1) == 100);
    CHECK(epc_focus_target(201, 100, 147, 1) == 147);
}

static void Focus()
{
    for (uint32_t sensor : {1u, 2u}) for (int fault = 0; fault < 6; ++fault) {
        System x;
        Soc& s = x.S;
        s.Phone();
        const bool wide = sensor == 1;
        const int pin = wide ? 96 : 71;
        const Before before(s);
        if (fault == 1) ++s.Eeprom[2];
        if (fault == 2) s.LensNack = 1;
        if (fault == 5) {
            s.LensNack = wide ? 2 : 4;
            s.Eeprom[1] = s.Eeprom[3] = wide ? 407 : 401;
        }
        if (fault == 3) s.OnFrame = [&] { g_cancelled = [] { return true; }; };
        const uint32_t mode = fault == 4 ? EPC_CAPTURE_DAC : EPC_CAPTURE_FOCUS;
        CHECK(x.Capture({0, EPC_RING_PATH | mode, 0, 0, sensor, fault == 4 ? 6000u : 500u}) == STATUS_SUCCESS);
        const auto& r = x.Report();
        CHECK(r.Quiet && !r.Teardown.Status && r.Af.Reads == 4);
        Clean(x);
        before.CheckRestored(s);
        uint64_t on = 0, off = 0;
        for (const auto& e : s.Events) if (e.What == pin) {
            if (e.Level == 1) on = e.Time;
            if (e.Level == 0) off = e.Time;
        }
        if (fault == 1) {
            CHECK(r.Result.Status == EPC_AF_CAL_INVALID && !on && !off && s.Lens.empty() && !r.DmaArmed);
            continue;
        }
        CHECK(on && off && !s.Lens.empty() && s.LensTimes.front() >= on + (wide ? 10010u : 1010u));
        if (fault == 2) { CHECK(r.Result.Status == EPC_CCI_NACK && !r.DmaArmed && s.Lens.size() == 1); continue; }
        if (fault == 5) {
            CHECK(r.Result.Status == EPC_CCI_NACK && !r.DmaArmed && !r.Af.Positioned);
            uint32_t writes = 0;
            for (const auto& e : r.Trace.Entry) if (e.Op == EPC_T_VCM) {
                ++writes;
                if (writes == s.LensNack) CHECK(e.Address == (wide ? 0u : 3u) && e.Value == (wide ? 0x11970u : 0x10191u));
            }
            CHECK(writes == s.LensNack && writes == s.Lens.size());
            continue;
        }
        CHECK(r.Result.Status == static_cast<uint32_t>(fault == 3 ? EPC_CANCELLED : EPC_OK));
        CHECK(r.Af.Valid && r.Af.Parked && r.Af.CurrentDac == 0x123 && r.Af.TargetDac == (fault == 4 ? 0x345u : 0x234u));
        CHECK(off >= s.LensTimes.back() + 15000);
        if (wide) CHECK(s.Lens[0] == 0x229 && s.LensTimes[1] >= s.LensTimes[0] + 10400);
        else CHECK(s.Lens[0] == 0x20229 && s.Lens[1] == 0x400629 && s.Lens[2] == 0x7A0729);
        uint32_t prev = 0x123;
        bool reached = false;
        for (size_t j = wide ? 1 : 3; j < s.Lens.size(); ++j) {
            const uint32_t p = s.Lens[j], word = (p >> 24) | ((p >> 16 & 255) << 8);
            CHECK((p & 0xFFFF) == (wide ? 0x39u : 0x339u) && (!wide || !(word & 15)));
            const uint32_t d = wide ? word >> 4 : word;
            CHECK(d >= 0x123 && d <= r.Af.TargetDac && (reached ? prev - d : d - prev) <= (wide ? 32u : 8u));
            if (j == (wide ? 1u : 3u)) CHECK(d == 0x123);
            if (d == r.Af.TargetDac) reached = true;
            prev = d;
        }
        CHECK(reached && prev == 0x123);
    }
}

static void Boundaries()
{
    const uint32_t flags = EPC_CAPTURE_RING | EPC_RING_PATH;
    {
        System x;
        const epc_capture_request q = {0, flags, 0, 0, 1, 0, 2};
        g_failTimer = true;
        CHECK(x.Capture(q, EPC_RING_OUTPUT) == STATUS_INSUFFICIENT_RESOURCES && x.S.Writes.empty());
        g_failTimer = false;
        Clean(x);
    }
    for (uint32_t n : {1u, 2u, 60u}) {
        const epc_capture_request q = {0, flags, 0, 0, 1, 0, n};
        CHECK(epc_capture_request_ok(&q));
    }
    const epc_capture_request bad[] = {
        {0, flags, 0, 0, 0, 0, 0}, {0, flags, 0, 0, 0, 0, 61}, {1, flags, 0, 0, 0, 0, 1},
        {0, flags & ~EPC_CAPTURE_SMMU, 0, 0, 0, 0, 1}, {0, flags | EPC_CAPTURE_DRY, 0, 0, 0, 0, 1},
        {0, flags, 0, 0, 0, 0, 1, 1800}, {0, flags, 0, 0, 0, 0, 1, 1},
        {0, flags | EPC_CAPTURE_FOCUS, 0, 0, 1, 1001, 1}, {0, flags | EPC_CAPTURE_FOCUS, 0, 0, 0, 0, 1},
        {0, flags | EPC_FOCUS_FLAGS, 0, 0, 2, 0, 1}, {0, EPC_CAPTURE_DAC, 0, 0, 1, 0}
    };
    for (const auto& q : bad) CHECK(!epc_capture_request_ok(&q));
    for (int i = 0; i < 10; ++i) {
        System x;
        auto& s = x.S;
        s.Phone();
        s.Ring = true;
        const epc_capture_request q = {0, flags, 0, 0, 1, 0, i ? 2u : 1u};
        if (i == 1) { s.RupDelay = 3000; s.DoneDelay = 1500; } // next SOF before previous DONE
        if (i == 2) x.Smmu.Address = 0x00200000;
        if (i == 3) s.OnFrame = [] { g_cancelled = [] { return true; }; };
        if (i == 6) s.PostHaltIrq = 0x1000;
        if (i == 7) s.PostHaltIrq = 0x1200;
        if (i == 8) s.HideRdi = 0x1000;
        if (i == 9) s.HideRdi = 0x200;
        if (i == 4) s.Underrun = 64;
        if (i == 5) s.OnFrame = [&] { s.Csid[0x30] |= EPC_RDI_IRQ_OVERFLOW; };
        CHECK(x.Capture(q, EPC_CAPTURE_OUTPUT) == STATUS_BUFFER_TOO_SMALL && s.Writes.empty());
        CHECK(x.Capture(q, EPC_RING_OUTPUT) == STATUS_SUCCESS);
        const auto& r = x.Report();
        CHECK(r.Quiet && !r.Teardown.Status);
        if (i <= 1) CHECK(r.FrameValid && r.FramesDone == q.Frames && r.Ring.Count == q.Frames && r.Halted);
        if (i == 1) CHECK(r.Ring.Frame[0].DoneUs - r.Ring.Frame[0].SofUs >= 32000);
        if (i == 2) CHECK(r.Result.Status == EPC_BUFFER_BAD && s.Writes.empty());
        if (i == 3) CHECK(!r.FrameValid && r.Result.Status == EPC_CANCELLED);
        if (i == 4) CHECK(!r.FrameValid && r.Result.Status == EPC_FRAME_EMPTY);
        if (i == 6 || i == 7) CHECK(r.FrameValid && r.RdiSof == 3 && r.RdiEof == (i == 6 ? 2u : 3u) && r.VfeSof == 2 && r.FramesDone == 2 && r.VfeUpdate == 2);
        if (i >= 8) CHECK(!r.FrameValid && r.Result.Status == EPC_RING_SEQUENCE);
        if (i == 5) CHECK(!r.FrameValid && r.Result.Status == EPC_DMA_ERROR);
        Clean(x);
    }
}

static void Streams()
{
    const uint32_t flags = EPC_CAPTURE_RING | EPC_RING_PATH;
    for (uint32_t sensor : {0u, 1u, 2u}) {
        System x;
        Soc& s = x.S;
        s.Phone();
        s.Ring = true;
        s.Stride = sensor == 2 ? 2544 : 0;
        const Before before(s);
        const uint32_t n = sensor ? 5 : 10;
        const epc_capture_request q = {0, flags | EPC_CAPTURE_ISP | (sensor ? EPC_CAPTURE_FOCUS : 0), 0, 0, sensor, 0, n, 90};
        ULONG_PTR size = 0;
        CHECK(x.Capture(q, EPC_RING_OUTPUT, sizeof(q), &size) == STATUS_SUCCESS && size == EPC_RING_OUTPUT);
        const auto& r = x.Report();
        const auto& a = r.Ring;
        if (r.Result.Status) printf("status %u at %08X value %08X sof %u done %u rup %u\n",r.Result.Status,r.Result.Address,r.Result.Value,r.VfeSof,r.FramesDone,r.VfeUpdate);
        CHECK(!r.Result.Status && !r.Teardown.Status && r.Quiet && r.Halted && r.FrameValid && r.VfeResetDone && r.CsidResetDone);
        CHECK(r.Mapping.Length == EPC_RING_SIZE && r.HeaderAddress == 0x100000 && r.Frame.HeaderChanged == 16);
        CHECK(s.WritesTo(0x0ACC620C) == 1 && s.WritesTo(0x0ACC6214) == n && s.WritesTo(0x0ACC44AC) == n);
        CHECK(a.Count == n && !a.Drops && !a.Duplicates && a.FinalSlot == (n-1)%4 && a.Width == 720 && a.Height == 1280);
        CHECK(s.LatchedFrames.size() == n && r.FramesDone == n && r.VfeSof == n && r.VfeUpdate == n && !r.GateAfter.Bank.Gfsr);
        CHECK(!r.Frame.HeadBad && !r.Frame.TailBad && r.Frame.WrittenEnd == (sensor==0 ? 0x4BF000u : sensor==1 ? 0x2D0000u : 0x3BA000u));
        for (uint32_t i = 0; i < n; ++i) {
            const auto& f = a.Frame[i];
            CHECK(s.LatchedFrames[i] == 0x120000 + i%4 * 0x520000 && f.Slot == i%4 && f.Mean && f.Hash && f.DoneUs >= f.SofUs);
            if (i) CHECK(f.Hash != a.Frame[i-1].Hash && f.DoneUs-a.Frame[i-1].DoneUs >= 32000 && f.DoneUs-a.Frame[i-1].DoneUs <= 35000);
        }
        CHECK(x.Frame[EPC_CAPTURE_HEADER] == Soc::FrameByte(n, 0) && x.Frame[EPC_CAPTURE_OUTPUT] >= 16);
        CHECK(!sensor || (r.Af.Parked && r.Af.TargetDac == 0x123));
        before.CheckRestored(s);
        Clean(x);
    }
    for (int fault = 0; fault < 11; ++fault) {
        System x;
        Soc& s = x.S;
        s.Phone();
        s.Ring = true;
        const epc_capture_request q = {0, flags, 0, 0, 0, 0, 4};
        if (fault < 4) s.StrayAt = 0x20000 + 0x520000 * fault + (fault%2 ? 0x4BF000 : -16);
        if (fault == 4) s.SuppressRup = true;
        if (fault == 5) s.NoDone = true;
        if (fault == 6) s.RepeatPixels = true;
        if (fault == 7) s.OnFrame = [&] { s.Smmu[0x48] = 1; };
        if (fault == 8) s.BusError = 0x800;
        if (fault == 9) g_failSlot = 2;
        if (fault == 10) s.FailVfeResetLater = true;
        const NTSTATUS status = x.Capture(q, EPC_RING_OUTPUT);
        if (fault == 9) { g_failSlot = -1; CHECK(status == STATUS_INSUFFICIENT_RESOURCES); Clean(x); continue; }
        CHECK(status == STATUS_SUCCESS);
        const auto& r = x.Report();
        if (fault == 10) {
            CHECK(!r.Quiet && !r.FrameValid && r.Preserved && x.Kernel.Mdl && !x.Kernel.Frees && x.Smmu.Power);
            CHECK(x.Capture(q, EPC_RING_OUTPUT) == STATUS_DEVICE_HARDWARE_ERROR);
            break;
        }
        CHECK(!r.FrameValid && r.Quiet && r.Result.Status != EPC_OK);
        if (fault < 4) CHECK(r.Result.Status == EPC_GUARD_BROKEN && r.Ring.HeadBad[fault] + r.Ring.TailBad[fault] == 16);
        if (fault == 4) CHECK(r.Result.Status == EPC_RING_SEQUENCE && s.WritesTo(0x0ACC6214) == 1);
        if (fault == 6) CHECK(r.Result.Status == EPC_RING_STALE && r.Ring.Duplicates);
        if (fault == 7 || fault == 8) CHECK(r.Result.Status == EPC_DMA_ERROR);
        Clean(x);
    }
}

// Every other mode through the whole driver: a capture, and the ring as far as it is allowed.
static void Modes()
{
    for (const ModeModel& m : kModes) for (int ring = 0; ring < 5; ++ring) {
        const uint32_t n = 6, sensor = static_cast<uint32_t>(m.Camera), bytes = m.Pitch * m.Lines, room = m.Room;
        // ring 2: 400 MHz fabric; 3: a write behind slot B; 4: a look comes too late
        if (ring == 2 && !m.Fast) continue;
        if (ring >= 3 && m.Stock != 6) continue;
        System x;
        Soc& s = x.S;
        s.Phone();
        s.Use(m);
        s.Ring = ring != 0;
        s.Axi400 = ring == 2;
        const Before before(s);
        const uint32_t flags = EPC_RING_PATH | (ring ? EPC_CAPTURE_RING | EPC_CAPTURE_ISP : 0) | (ring == 2 ? EPC_CAPTURE_AXI400 : 0);
        const epc_capture_request q = {0, flags, 0, 0, sensor, 0, ring ? n : 0, 0, m.Stock + 1};
        const size_t size = EPC_CAPTURE_HEADER + size_t{room} + (ring ? EPC_NV12_BYTES : 0);
        if (ring && m.Width > 8000) {
            CHECK(x.Capture(q, size) == STATUS_INVALID_PARAMETER && s.Writes.empty() && x.Kernel.Allocations == 0);
            continue;
        }
        if (ring == 3) s.StrayAt = 0x20000 + s.SlotStride() + bytes + 64;
        if (ring == 4) s.OnFrame = [&] { if (s.Written == 3) s.Now += 8000; };
        CHECK(x.Capture(q, size - 1) == STATUS_BUFFER_TOO_SMALL && s.Writes.empty());
        ULONG_PTR written = 0;
        CHECK(x.Capture(q, size, sizeof(q), &written) == STATUS_SUCCESS && written == size);
        const auto& r = x.Report();
        Clean(x);
        before.CheckRestored(s);
        CHECK(r.Quiet && !r.Teardown.Status && r.HeaderAddress == 0x100000 && r.FrameAddress == 0x120000 && r.Mapping.Length == 0x230000 + room + (ring ? 3 * s.SlotStride() : 0));
        if (ring == 3) { CHECK(r.Result.Status == EPC_GUARD_BROKEN && r.Ring.TailBad[1] == 16 && !r.FrameValid); continue; }
        if (ring == 4) { CHECK(r.Result.Status == EPC_RING_SEQUENCE && !r.FrameValid); continue; }
        if (r.Result.Status) printf("camera %d mode %u ring %d: status %u at 0x%X = 0x%X\n", m.Camera, m.Stock, ring, r.Result.Status, r.Result.Address, r.Result.Value);
        CHECK(!r.Result.Status && r.FrameValid && !r.Frame.HeadBad && !r.Frame.TailBad && r.Frame.WrittenEnd == bytes);
        for (uint32_t y = 0; y < m.Lines; y += 7) for (uint32_t k = 0; k < m.Width / 4 * 5; k += 101)
            CHECK(x.Frame[EPC_CAPTURE_HEADER + y * m.Pitch + k] == Soc::FrameByte(s.LastFrame, y * (m.Width / 4 * 5) + k));
        if (!ring) continue;
        CHECK(r.Ring.Count == n && !r.Ring.Drops && !r.Ring.Duplicates && r.Ring.MaxPollUs < m.Period && r.Ring.Width == 1280 && r.Ring.Height == 720);
        for (uint32_t i = 0; i < n; ++i) {
            CHECK(s.LatchedFrames[i] == 0x120000 + i % 4 * s.SlotStride());
            if (i) CHECK(r.Ring.Frame[i].DoneUs - r.Ring.Frame[i-1].DoneUs + 2000 >= m.Period && r.Ring.Frame[i].DoneUs - r.Ring.Frame[i-1].DoneUs <= m.Period + 2000);
        }
        CHECK(x.Frame[EPC_CAPTURE_HEADER + size_t{room}] >= 16 && x.Frame[size - 1] != 0);
    }
}

int main()
{
    Modes();
    Calibration();
    Focus();
    Boundaries();
    Streams();
    printf("stage_test: %d checks\n", g_checks);
    return 0;
}
