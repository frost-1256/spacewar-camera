// SPDX-License-Identifier: MIT
//
// Power sequences, pins, CCI packets, errors, teardown.
#include "soc_io.hxx"

struct Step { int What, Level; int GapMs; };                // GapMs: at least this long until the next step

// Exact order of all changes on the pins and sensor clocks, and the waiting times.
static void CheckEvents(const Soc& s, const std::vector<Step>& up, const std::vector<Step>& down, std::vector<int> floating)
{
    std::vector<Step> all = up;
    all.insert(all.end(), down.begin(), down.end());
    CHECK(s.Events.size() == all.size() + floating.size());
    for (size_t i = 0; i < all.size(); ++i) {
        const Event& e = s.Events[i];
        if (e.What != all[i].What || e.Level != all[i].Level) printf("step %zu: %d %d instead of %d %d\n", i, e.What, e.Level, all[i].What, all[i].Level);
        CHECK(e.What == all[i].What && e.Level == all[i].Level);
        const uint64_t gap = s.Events[i + 1].Time - e.Time, wanted = all[i].GapMs * 1000ull;
        CHECK(gap >= wanted && (i + 1 == up.size() || gap < wanted + 200));
    }
    for (size_t i = 0; i < floating.size(); ++i) {
        const Event& e = s.Events[all.size() + i];
        CHECK(e.Level == kFloat);
        bool found = false;
        for (int& gpio : floating) if (gpio == e.What) { gpio = -1; found = true; break; }
        CHECK(found);
    }
}

static const std::vector<Step> kFrontUp = {{43, 1, 0}, {35, 1, 0}, {49, 1, 1}, {kMclk, 1, 0}, {20, 1, 1}};
static const std::vector<Step> kFrontDown = {{kMclk, 0, 0}, {20, 0, 1}, {49, 0, 0}, {35, 0, 0}, {43, 0, 0}};
static const std::vector<Step> kWideUp = {{72, 1, 0}, {79, 1, 0}, {108, 1, 0}, {49, 1, 1}, {78, 1, 0}, {kMclk + 2, 1, 2}};
static const std::vector<Step> kWideDown = {{78, 0, 0}, {kMclk + 2, 0, 0}, {49, 0, 0}, {108, 0, 0}, {79, 0, 0}, {72, 0, 0}};
static const std::vector<Step> kUwUp = {{77, 0, 1}, {49, 1, 0}, {50, 1, 1}, {68, 1, 1}, {77, 1, 1}, {kMclk + 1, 1, 10}};
static const std::vector<Step> kUwDown = {{kMclk + 1, 0, 1}, {77, 0, 1}, {68, 0, 1}, {50, 0, 1}, {49, 0, 0}};
static const std::vector<Step> kUwVafUp = {{77, 0, 1}, {49, 1, 0}, {71, 1, 0}, {50, 1, 1}, {68, 1, 1}, {77, 1, 1}, {kMclk + 1, 1, 10}};
static const std::vector<Step> kUwVafDown = {{kMclk + 1, 0, 1}, {77, 0, 1}, {68, 0, 1}, {50, 0, 1}, {71, 0, 0}, {49, 0, 0}};

static void Success()
{
    struct { uint32_t Sensor, Flags, Id; int Cci; uint32_t Start; std::vector<uint32_t> Words; const std::vector<Step>*Up, *Down; std::vector<int> Floating; } cases[] = {
        {EPC_FRONT, 0, 0x0471, 0, 2, {0x1A1, 6, 0x16002B, 0x2A, 7}, &kFrontUp, &kFrontDown, {43, 35, 49, 20}},
        {EPC_WIDE, 0, 0x0766, 1, 8, {0x101, 6, 0x16002B, 0x2A, 7}, &kWideUp, &kWideDown, {72, 79, 108, 49, 78}},
        {EPC_UW, 0, 0x38E1, 1, 2, {0x2D1, 6, 0x2B, 0x2A, 7}, &kUwUp, &kUwDown, {77, 49, 50, 68}},
        {EPC_UW, EPC_FLAG_UW_VAF71, 0x38E1, 1, 2, {0x2D1, 6, 0x2B, 0x2A, 7}, &kUwVafUp, &kUwVafDown, {77, 49, 71, 50, 68}},
    };
    for (const auto& c : cases) {
        for (uint32_t version : {0x10020008u, 0x10020009u}) {
            Soc s;
            s.CciVersion = version;
            s.Cci[c.Cci].Status0 = 0x01000001;              // left over from somebody else
            const Before before(s);
            const auto r = Probe(s, c.Sensor, 1, c.Flags);
            const epc_cycle& cycle = r->Cycle[0];
            CHECK(cycle.Result.Status == EPC_OK && cycle.Teardown.Status == EPC_OK && r->Passed == 1 && r->Cycles == 1 && r->Expected == c.Id);
            CHECK(cycle.Id == c.Id && cycle.Level == 1 && cycle.CciVersion == version && cycle.HeldPins == 0 && cycle.DurationUs > 1000);
            CHECK(s.Cci[c.Cci].Sent == c.Words && s.Cci[c.Cci].LastStart == c.Start && s.Cci[c.Cci].Starts == 1 && s.Cci[1 - c.Cci].Starts == 0);
            CHECK(s.Cci[c.Cci].Resets == 1 && s.Cci[c.Cci].Halts == 0 && s.Cci[c.Cci].R[0xC04] == 0 && s.Cci[c.Cci].R[0xC10] == 0);
            CheckEvents(s, *c.Up, *c.Down, c.Floating);
            before.CheckRestored(s);
            // Only the pins of this sensor. GPIO96 never, GPIO71 only on request.
            CHECK(s.WritesIn(0x0F160000, 0x0F162000) == 0 && (s.WritesIn(0x0F147000, 0x0F148000) != 0) == (c.Flags != 0));
            CHECK(s.WritesIn(0x0AC4A000 + 0x1000 * (1 - c.Cci), 0x0AC4B000 + 0x1000 * (1 - c.Cci)) == 0);
            CHECK(s.WritesIn(0x15000000, 0xFFFFFFFF) == 0 && s.WritesIn(0x0AC40000, 0x0AC4A000) == 0);
            CHECK(r->Trace.Count > 50 && r->Trace.Entry[0].Op != 0 && r->Trace.Entry[r->Trace.Count - 1].Op != 0);
            // Pins in the report
            for (uint32_t i = 0; i < r->PinCount; ++i) {
                const epc_pin& p = r->Pin[i];
                CHECK(p.BeforeCtl == p.AfterCtl && p.BeforeIo == p.AfterIo);
                if (p.Role == EPC_ROLE_SDA || p.Role == EPC_ROLE_SCL) CHECK((p.OnCtl & 0x1FF) == 7);
                else if (p.Role == EPC_ROLE_MCLK) CHECK((p.OnCtl & 0x1FF) == 4);
                else if (p.Role != EPC_ROLE_VAF || c.Flags) CHECK((p.OnCtl & 0x3FF) == 0x200 && p.OnIo == 3);
                else CHECK(p.OnCtl == p.BeforeCtl);
                CHECK((p.OnCtl & 0x800) == 0x800);
            }
        }
    }
}

static void Decode()
{
    CHECK(epc_cci_decode_id(0xEE710435) == 0x0471 && epc_cci_decode_id(0x00E1385B) == 0x38E1 && epc_cci_decode_id(0xFF6607FF) == 0x0766);
    uint32_t words[EPC_CCI_WORDS];
    epc_cci_pack_read(0x7F, 0xABCD, 12, words);
    CHECK(words[0] == 0x7F1 && words[2] == 0xCDAB2B && words[3] == 0xCA);
    CHECK(epc_sensor_table[EPC_FRONT].Slot == 1 && epc_sensor_table[EPC_WIDE].Slot == 0 && epc_sensor_table[EPC_UW].Slot == 2);
}

static void Allowed()
{
    const uint32_t cci0 = 0x0AC4A000, cci1 = 0x0AC4B000;
    for (uint32_t o = 0x300; o < 0x700; o += 4) {           // of all queues only LOAD and EXEC of queue 1
        CHECK((epc_may_write(EPC_MODE_PROBE, EPC_FRONT, 0, cci0 + o) != 0) == (o == 0x400 || o == 0x410));
        CHECK((epc_may_write(EPC_MODE_PROBE, EPC_WIDE, 0, cci1 + o) != 0) == (o == 0x600 || o == 0x610));
        CHECK((epc_may_write(EPC_MODE_PROBE, EPC_UW, 0, cci1 + o) != 0) == (o == 0x400 || o == 0x410));
    }
    CHECK(!epc_may_write(EPC_MODE_PROBE, EPC_FRONT, 0, cci1 + 4) && !epc_may_write(EPC_MODE_PROBE, EPC_WIDE, 0, cci0 + 4));
    CHECK(!epc_may_write(EPC_MODE_DIAG, EPC_FRONT, 0, cci0 + 4) && !epc_may_write(EPC_MODE_PROBE, 3, 0, cci0 + 4));
    CHECK(!epc_may_write(EPC_MODE_PROBE, EPC_UW, 0, 0x0F147000) && epc_may_write(EPC_MODE_PROBE, EPC_UW, EPC_FLAG_UW_VAF71, 0x0F147000) && !epc_may_write(EPC_MODE_PROBE, EPC_WIDE, EPC_FLAG_UW_VAF71, 0x0F147000));
    for (uint32_t sensor = 0; sensor < 3; ++sensor) {
        int pins = 0;
        for (uint32_t gpio = 0; gpio < 109; ++gpio) {
            pins += epc_may_write(EPC_MODE_PROBE, sensor, 0, 0x0F100000 + 0x1000 * gpio) != 0;
            CHECK(!epc_may_write(EPC_MODE_PROBE, sensor, 1, 0x0F100008 + 0x1000 * gpio));      // interrupt configuration
        }
        CHECK(pins == (sensor == EPC_FRONT ? 7 : 8) - (sensor == EPC_UW ? 1 : 0));
        CHECK(!epc_may_write(EPC_MODE_PROBE, sensor, 1, 0x0F160000));
    }
}

static void Errors()
{
    for (uint32_t sensor = 0; sensor < 3; ++sensor) {
        const uint32_t cci = sensor == EPC_FRONT ? 0 : 1, m = sensor == EPC_WIDE ? 1 : 0;
        struct { void (*Break)(Soc&, uint32_t m); uint32_t Status; } cases[] = {
            {[](Soc& s, uint32_t) { s.SensorsPresent = 0; }, EPC_CCI_NACK},
            {[](Soc& s, uint32_t master) { s.ErrorBits = master == 0 ? 0x08000000 : 0x20000000; }, EPC_CCI_NACK},
            {[](Soc& s, uint32_t master) { s.ErrorBits = master == 0 ? 0x2 : 0x2000; }, EPC_CCI_ERROR},
            {[](Soc& s, uint32_t master) { s.ErrorBits = master == 0 ? 0x801 : 0x801000; }, EPC_CCI_ERROR},     // done, and an error
            {[](Soc& s, uint32_t) { s.Hang = true; }, EPC_CCI_TIMEOUT},
            {[](Soc& s, uint32_t) { s.Words = 2; }, EPC_CCI_FIFO},
            {[](Soc& s, uint32_t) { s.Words = 0; }, EPC_CCI_FIFO},
            {[](Soc& s, uint32_t) { s.FailLoad = true; }, EPC_CCI_QUEUE},
        };
        for (const auto& c : cases) {
            Soc s;
            c.Break(s, m);
            const Before before(s);
            const uint64_t start = s.Now;
            const auto r = Probe(s, sensor);
            const epc_cycle& cycle = r->Cycle[0];
            CHECK(cycle.Result.Status == c.Status && cycle.Teardown.Status == EPC_OK && r->Passed == 0 && r->Cycles == 1 && cycle.Id == 0);
            CHECK(s.Cci[cci].Halts == 1 && s.Cci[cci].MasterResets == 1 && s.Cci[cci].R[0x34] == 1u << m && s.Cci[cci].R[0x04] == (m == 0 ? 0x3F1u : 0x3F001u));
            if (c.Status == EPC_CCI_NACK) CHECK((cycle.Irq0 & (m == 0 ? 0x18000000u : 0x60000000u)) != 0 && r->Trace.Count <= EPC_TRACE_MAX);
            if (c.Status == EPC_CCI_TIMEOUT) CHECK(s.Now - start >= 50000 && s.Now - start < 100000 && cycle.QueueExec == 5);
            before.CheckRestored(s);
            const size_t off = s.Events.size();
            CHECK(off >= 13 && s.Level(49) == kFloat);
        }
        Soc wrong;                                          // an answer, but of another sensor
        wrong.Ids[sensor] = 0xFFFF;
        const auto r = Probe(wrong, sensor);
        CHECK(r->Cycle[0].Result.Status == EPC_ID_MISMATCH && r->Cycle[0].Id == 0xFFFF && wrong.Cci[cci].Halts == 0);
        Soc reset;
        reset.FailCciReset = true;
        const Before before(reset);
        const auto f = Probe(reset, sensor);
        CHECK(f->Cycle[0].Result.Status == EPC_CCI_RESET_TIMEOUT && reset.Cci[cci].Starts == 0 && f->Cycle[0].Teardown.Status == EPC_OK);
        before.CheckRestored(reset);
    }
    Soc both;                                               // the recovery fails too: the first reason is reported
    epc_io io = IoOf(both);
    io.Write = [](void* c, uint32_t a, uint32_t v) {
        if (a == 0x0AC4A008) { static_cast<Soc*>(c)->FailCciReset = true; static_cast<Soc*>(c)->SensorsPresent = 0; }
        static_cast<Soc*>(c)->Write32(a, v);
    };
    epc_core core;
    epc_probe_report out = {};
    const epc_probe_request request = {EPC_FRONT, 1, 0};
    const Before clean(both);
    epc_run_probe(&core, &io, &request, &out);
    CHECK(out.Cycle[0].Result.Status == EPC_CCI_NACK && both.Cci[0].MasterResets == 1);
    clean.CheckRestored(both);
    Soc silent;                                             // nothing is switched if the controller does not answer
    silent.CciVersion = 0xFFFFFFFF;
    CHECK(Probe(silent, EPC_FRONT)->Cycle[0].Result.Status == EPC_BLOCK_SILENT && silent.Events.empty() && silent.WritesIn(0x0F100000, 0x0F200000) == 0);
    Soc power;
    power.FailGdsc = true;
    CHECK(Probe(power, EPC_UW, 5)->Cycles == 1 && power.Events.empty());
    Soc mclk;                                               // the sensor clock fails in the middle of the sequence
    mclk.FailBranch = 0xE050;
    const Before before(mclk);
    const auto r = Probe(mclk, EPC_UW);
    CHECK(r->Cycle[0].Result.Status == EPC_BRANCH_TIMEOUT && r->Cycle[0].Teardown.Status == EPC_OK && mclk.Cci[1].Starts == 0);
    before.CheckRestored(mclk);
}

static void QueueNotEmpty()
{
    Soc s;
    epc_core core;
    epc_io io = IoOf(s);
    // Words appear in the queue right after the reset.
    static Soc* soc;
    soc = &s;
    io.Write = [](void* c, uint32_t a, uint32_t v) {
        static_cast<Soc*>(c)->Write32(a, v);
        if (a == 0x0AC4A110) soc->Cci[0].Queue[0] = {1};
    };
    epc_probe_report out = {};
    const epc_probe_request request = {EPC_FRONT, 1, 0};
    epc_run_probe(&core, &io, &request, &out);
    CHECK(out.Cycle[0].Result.Status == EPC_CCI_QUEUE && out.Cycle[0].Result.Value == 1 && s.Cci[0].Starts == 0);
}

static void PinsOfOthers()
{
    for (uint32_t gpio : {20u, 35u, 43u, 49u, 64u, 69u, 70u}) {
        const bool function = gpio == 64 || gpio == 69 || gpio == 70;
        Soc s;
        s.Tlmm[gpio * 0x1000] = 0x881 | (function ? 2 : 1) << 2;
        const auto r = Probe(s, EPC_FRONT, 2);
        CHECK(r->Cycle[0].Result.Status == EPC_PIN_BUSY && r->Cycle[0].Result.Address == 0x0F100000 + gpio * 0x1000 && s.Writes.empty() && r->Cycles == 1);
    }
    Soc mine;                                               // already in the function that is needed
    for (uint32_t gpio : {64u, 69u, 70u}) mine.Tlmm[gpio * 0x1000] = 0x885;
    const Before before(mine);
    CHECK(Probe(mine, EPC_FRONT)->Passed == 1);
    before.CheckRestored(mine);
    Soc vaf;                                                // GPIO71 only matters with the flag
    vaf.Tlmm[71 * 0x1000] = 0x885;
    CHECK(Probe(vaf, EPC_UW)->Passed == 1);
    vaf.Writes.clear();
    CHECK(Probe(vaf, EPC_UW, 1, EPC_FLAG_UW_VAF71)->Cycle[0].Result.Status == EPC_PIN_BUSY && vaf.Writes.empty());
}

// The shared supply is on for somebody else: it is never switched, not even for a moment.
static void HeldSupply()
{
    for (uint32_t sensor = 0; sensor < 3; ++sensor) {
        Soc s;
        s.Tlmm[49 * 0x1000] = 0xA81;
        const Before before(s);
        const auto r = Probe(s, sensor);
        CHECK(r->Passed == 1 && s.WritesIn(0x0F131000, 0x0F132000) == 0);
        before.CheckRestored(s);
        uint32_t held = 0;
        for (uint32_t i = 0; i < r->PinCount; ++i) if (r->Pin[i].Gpio == 49) held = 1u << i;
        CHECK(held != 0 && r->Cycle[0].HeldPins == held);
    }
    Soc low;                                                // an output that is low is ours to switch; latch before output on the way back
    low.Tlmm[49 * 0x1000] = 0xA81;
    low.Tlmm[49 * 0x1000 + 4] = 0;
    low.Tlmm[20 * 0x1000] = 0xA81;                          // a reset line that was high goes back to high, without a glitch
    low.Tlmm[20 * 0x1000 + 4] = 2;
    const Before before(low);
    CHECK(Probe(low, EPC_FRONT)->Passed == 1);
    before.CheckRestored(low);
    for (const Event& e : low.Events) if (e.What == 49 || e.What == 20) CHECK(e.Level != kFloat);
}

// All three on the state of the phone.
static void Phone()
{
    for (uint32_t sensor = 0; sensor < 3; ++sensor) {
        Soc s;
        s.Phone();
        const Before before(s);
        const auto r = Probe(s, sensor, 3);
        CHECK(r->Passed == 3 && r->Cycle[2].HeldPins != 0 && s.WritesIn(0x0F131000, 0x0F132000) == 0);
        before.CheckRestored(s);
    }
    Soc power;
    power.Phone();
    power.FailGdsc = true;
    CHECK(Probe(power, EPC_FRONT)->Cycle[0].Result.Status == EPC_POWER_PREREQ_FAILED && power.Events.empty());
}

static void WayBack()
{
    // GPIO78 of the wide camera as an output with pull-up: latch first, then the control register.
    Soc s;
    s.Tlmm[78 * 0x1000] = 0xAC3;
    s.Tlmm[78 * 0x1000 + 4] = 2;
    CHECK(Probe(s, EPC_WIDE)->Passed == 1);
    uint32_t last[2] = {};
    for (const Access& w : s.Writes) if ((w.Address & ~4u) == 0x0F14E000) { last[0] = last[1]; last[1] = w.Address; }
    CHECK(last[0] == 0x0F14E004 && last[1] == 0x0F14E000);
    // As an input: control register first.
    Soc input;
    input.Tlmm[78 * 0x1000 + 4] = 2;
    CHECK(Probe(input, EPC_WIDE)->Passed == 1);
    for (const Access& w : input.Writes) if ((w.Address & ~4u) == 0x0F14E000) { last[0] = last[1]; last[1] = w.Address; }
    CHECK(last[0] == 0x0F14E000 && last[1] == 0x0F14E004);
    // CCI pins lose their pull-up before the sensor loses its power.
    size_t scl = 0, supply = 0;
    for (size_t i = 0; i < s.Writes.size(); ++i) {
        if (s.Writes[i].Address == 0x0F14C000) scl = i;
        if (s.Writes[i].Address == 0x0F131004 && (s.Writes[i].Value & 2) == 0 && supply == 0) supply = i;
    }
    CHECK(scl != 0 && supply > scl);
    // A pin that does not go back is an error and ends the repetitions.
    Soc stuck;
    const epc_io good = IoOf(stuck);
    epc_io io = good;
    static bool drop;
    drop = false;
    io.Write = [](void* c, uint32_t a, uint32_t v) {
        if (a == 0x0F114000 && v == 0x881) { drop = true; return; }
        static_cast<Soc*>(c)->Write32(a, v);
    };
    epc_core core;
    epc_probe_report out = {};
    const epc_probe_request request = {EPC_FRONT, 3, 0};
    epc_run_probe(&core, &io, &request, &out);
    CHECK(drop && out.Cycle[0].Result.Status == EPC_OK && out.Cycle[0].Teardown.Status == EPC_TEARDOWN_FAILED && out.Cycle[0].Teardown.Address == 0x0F114000);
    CHECK(out.Cycles == 1 && out.Passed == 0);
}

static void Latch()
{
    Soc s;
    s.Tlmm[35 * 0x1000 + 4] = 2;
    epc_io io = IoOf(s);
    static int drops;
    drops = 0;
    io.Write = [](void* c, uint32_t a, uint32_t v) {
        if (a == 0x0F123004 && v == 2 && static_cast<Soc*>(c)->Level(35) == kFloat && static_cast<Soc*>(c)->Events.size() > 5) { ++drops; return; }
        static_cast<Soc*>(c)->Write32(a, v);
    };
    epc_core core;
    epc_probe_report out = {};
    const epc_probe_request request = {EPC_FRONT, 1, 0};
    epc_run_probe(&core, &io, &request, &out);
    CHECK(drops == 1 && out.Cycle[0].Teardown.Status == EPC_TEARDOWN_FAILED && out.Cycle[0].Teardown.Address == 0x0F123004);
}

static void Repeat()
{
    Soc s;
    const Before before(s);
    auto r = Probe(s, EPC_WIDE, 10);
    CHECK(r->Passed == 10 && r->Cycles == 10 && r->TracedCycle == 9 && s.Cci[1].Starts == 10 && s.Cci[1].Resets == 10);
    CHECK(s.Events.size() == 10 * (6 + 6 + 5));
    for (size_t i = 1; i < 10; ++i) CHECK(s.Events[17 * i].Time - s.Events[17 * i - 1].Time >= 10000);
    before.CheckRestored(s);
    Soc missing;                                            // an unanswered address is tried again; the first failure keeps its trace
    missing.SensorsPresent = 0;
    r = Probe(missing, EPC_FRONT, 3);
    CHECK(r->Cycles == 3 && r->Passed == 0 && r->TracedCycle == 0 && missing.Cci[0].Starts == 3 && r->Cycle[2].Result.Status == EPC_CCI_NACK && r->Cycle[3].Result.Status == EPC_NOT_RUN);

    struct { uint32_t Sensor, Repeat, Flags; } bad[] = {{3, 1, 0}, {0, 0, 0}, {0, 11, 0}, {0, 1, EPC_FLAG_UW_VAF71}, {EPC_WIDE, 1, EPC_FLAG_UW_VAF71}, {EPC_UW, 1, 1}};
    for (const auto& b : bad) {
        Soc n;
        r = Probe(n, b.Sensor, b.Repeat, b.Flags);
        CHECK(r->Cycle[0].Result.Status == EPC_BAD_REQUEST && r->Cycles == 0 && n.Writes.empty() && n.Reads == 0);
    }
}

// Cancelled at every place where the core asks: always the whole way back.
static void Cancel()
{
    for (uint32_t sensor = 0; sensor < 3; ++sensor) {
        Soc whole;
        CHECK(Probe(whole, sensor)->Passed == 1 && whole.CancelCalls > 8);
        for (int at = 1; at <= whole.CancelCalls; ++at) {
            Soc s;
            s.CancelAt = at;
            const Before before(s);
            const auto r = Probe(s, sensor, 4);
            CHECK(r->Cycles == 1 && r->Cycle[0].Result.Status == EPC_CANCELLED && r->Cycle[0].Teardown.Status == EPC_OK && s.Cci[0].Starts + s.Cci[1].Starts == 0);
            before.CheckRestored(s);
            for (const Event& e : s.Events) CHECK(s.Level(e.What < kMclk ? e.What : 49) == kFloat);
            if (at == 6 && sensor == EPC_FRONT) CHECK(s.Events.size() <= 9);           // what never went on is not driven either
        }
    }
}

// A supply that never went on is not touched on the way down.
static void PartWay()
{
    for (int at = 1; at < 12; ++at) {
        Soc s;
        s.CancelAt = at;
        (void)Probe(s, EPC_UW);
        for (int gpio : {77, 49, 50, 68}) {
            int highs = 0, lows = 0;
            for (const Event& e : s.Events) if (e.What == gpio) { highs += e.Level == 1; lows += e.Level == 0; }
            if (gpio != 77) CHECK(highs == lows);
        }
    }
}

int main()
{
    Decode();
    Allowed();
    Success();
    Errors();
    QueueNotEmpty();
    PinsOfOthers();
    HeldSupply();
    Phone();
    WayBack();
    Latch();
    Repeat();
    Cancel();
    PartWay();
    printf("probe_test: %d checks\n", g_checks);
    return 0;
}
