// SPDX-License-Identifier: MIT
//
// Clock arithmetic, cold start, what already runs, faults, teardown.
#include "soc_io.hxx"

static void Arithmetic()
{
    const uint32_t cfg[6] = {0x020E, 0x021F, 0x021F, 0x2501, 0x2501, 0x2501}, base[6] = {0x7058, 0xC0E0, 0xC0FC, 0xE000, 0xE038, 0xE054};
    const epc_rcg_values odd = epc_rcg_encode(&epc_rcg_table[EPC_RCG_LITE0]);
    CHECK(odd.Cfg == 0x0301 && epc_rcg_table[EPC_RCG_LITE0].Offset == 0xC004);
    for (int i = 0; i < 6; ++i) {
        const epc_rcg_values v = epc_rcg_encode(&epc_rcg_table[i]);
        CHECK(epc_rcg_table[i].Offset == base[i] && v.Cfg == cfg[i]);
        if (i < 3) CHECK(v.M == 0 && v.N == 0 && v.D == 0);
        else CHECK(v.M == 0x01 && v.N == 0xB5 && v.D == 0xB4);
    }
    // Other rates of camcc-yupik.c: 24 MHz is / 10 * 1 / 6, and both limits of D.
    const epc_rcg r24 = {0, 5, 19, 1, 6, ""}, low = {0, 5, 1, 5, 6, ""}, high = {0, 5, 1, 2, 3, ""}, whole = {0, 5, 1, 4, 4, ""};
    epc_rcg_values v = epc_rcg_encode(&r24);
    CHECK(v.Cfg == 0x2513 && v.M == 1 && v.N == 0xFA && v.D == 0xF9);
    v = epc_rcg_encode(&low);
    CHECK(v.N == 0xFE && v.D == 0xFA);                      // clamp(6, 5, 2) is 5
    v = epc_rcg_encode(&high);
    CHECK(v.N == 0xFE && v.D == 0xFD);                      // clamp(3, 2, 2) is 2
    v = epc_rcg_encode(&whole);
    CHECK((v.Cfg & 0x3000) == 0);
}

static void Allowed()
{
    size_t clock = 0;
    for (uint32_t a = 0; a < 0x10000; a += 4) {
        CHECK(!epc_may_write(EPC_MODE_DIAG, 0, 0, 0x0AD00000 + a));
        clock += epc_may_write(EPC_MODE_CLOCK, 0, 0, 0x0AD00000 + a) != 0;
    }
    CHECK(clock == 2 + 7 + 3 * 2 + 3 * 5 + 10 + 8);
    CHECK(epc_may_write(EPC_MODE_CLOCK, 0, 0, 0x0AD0C194) && !epc_may_write(EPC_MODE_CLOCK, 0, 0, 0x0AD0C120));
    for (uint32_t a : {0x00126004u, 0x00126028u}) CHECK(epc_may_write(EPC_MODE_CLOCK, 0, 0, a) && !epc_may_write(EPC_MODE_DIAG, 0, 0, a));
    for (uint32_t a : {0x00126010u, 0x0012601Cu, 0x15000000u, 0x0AC40000u, 0x0AC4A004u, 0x0F114000u}) CHECK(!epc_may_write(EPC_MODE_CLOCK, 0, 0, a));
}

static void ColdStart()
{
    for (int variant = 0; variant < 3; ++variant) {
        Soc s;
        if (variant == 1) s.Cc[0xC1BC] = 0;                 // even the GDSC clock is off
        if (variant == 2) s.Cc[0x201C] = 0x10000;           // PLL2 stays in CFA mode: other lock bit
        const Before before(s);
        const auto r = ClockCheck(s);
        CHECK(r->Result.Status == EPC_OK && r->Teardown.Status == EPC_OK && r->Version == 0x01000100);
        CHECK(r->Cpas.Read && r->Cpas.Version[0] == 0x00010605 && r->Cpas.Version[1] == 0x10000000);
        CHECK(r->Cci[0].Read && r->Cci[1].Read && r->Cci[0].Version[0] == 0x10020008 && r->Cci[1].Version[0] == 0x10020008);
        CHECK(r->CamccValid == 7 && r->GccBefore[0] == 0x80000000 && r->GccReady[0] == 1 && r->GccReady[1] == 1 && r->GccAfter[0] == 0x80000000 && r->GccAfter[1] == 0x80000000);
        const uint32_t owned = 0x7F0000 | 0x3F00 | 0x3B | (variant == 1 ? 4 : 0);
        CHECK(r->Owned == owned);
        for (int i = 0; i < EPC_CAMCC_COUNT; ++i) {         // every branch ran
            const uint32_t o = epc_camcc_table[i].Offset;
            if (s.IsBranch(o) && !epc_may_write(EPC_MODE_CLOCK, 0, 0, 0x0AD00000 + o)) CHECK(r->Ready[i] == 0x80000000);      // receiver: stays off
            else if (s.IsBranch(o)) CHECK(r->Before[i] == 0x80000000 && r->Ready[i] == 1 && r->After[i] == 0x80000000);
            if (o == 0xC194) CHECK(r->Before[i] == 0x0022F001 && r->Ready[i] == 0x8022F000 && r->After[i] == 0x0022F001);
        }
        before.CheckRestored(s);
        CHECK(s.WritesIn(0x0F000000, 0xFFFFFFFF) == 0 && s.WritesIn(0x0AC00000, 0x0AD00000) == 0);      // no pin, no CCI, no SMMU
        // Calibration: PLL0 runs twice, PLL2 once.
        int runs0 = 0, runs2 = 0;
        for (const Access& w : s.Writes) { runs0 += w.Address == 0x0AD00038 && w.Value == 1; runs2 += w.Address == 0x0AD02028 && w.Value == 1; }
        CHECK(runs0 == 2 && runs2 == 1);
        // Once more: calibrated already.
        s.Writes.clear();
        CHECK(ClockCheck(s)->Result.Status == EPC_OK);
        runs0 = 0;
        for (const Access& w : s.Writes) runs0 += w.Address == 0x0AD00038 && w.Value == 1;
        CHECK(runs0 == 1);
        before.CheckRestored(s);
    }
}

static void SequenceOfConfiguration()
{
    Soc s;
    CHECK(ClockCheck(s)->Result.Status == EPC_OK);
    const std::vector<uint32_t> want0 = {0x04, 0x08, 0x40, 0x18, 0x1C, 0x20, 0x0C, 0x10, 0x00, 0x00, 0x38, 0x00}, want2 = {0x04, 0x08, 0x10, 0x14, 0x18, 0x0C, 0x00, 0x00, 0x28, 0x00};
    std::vector<uint32_t> got0, got2;
    for (const Access& w : s.Writes) {
        if (w.Address >= 0x0AD00000 && w.Address < 0x0AD01000 && got0.size() < want0.size()) got0.push_back(w.Address & 0xFFF);
        if (w.Address >= 0x0AD02000 && w.Address < 0x0AD03000 && got2.size() < want2.size()) got2.push_back(w.Address & 0xFFF);
    }
    CHECK(got0 == want0 && got2 == want2);
}

static void AlreadyRunning()
{
    Soc s;
    s.ForeignClocks();
    const Before before(s);
    auto r = ClockCheck(s);
    CHECK(r->Result.Status == EPC_OK && r->Teardown.Status == EPC_OK && (r->Owned & 0x3F) == 0);
    CHECK(s.WritesIn(0x0AD00000, 0x0AD03000) == 0 && s.WritesIn(0x00100000, 0x00200000) == 0 && s.WritesTo(0x0AD0C194) == 0);     // PLLs, GCC, GDSC: not one write
    before.CheckRestored(s);

    // Everything runs at the right rate: nothing at all is written.
    Soc all;
    all.ForeignClocks();
    all.ForeignRate(0, 0x020E);
    all.ForeignRate(1, 0x021F);
    all.ForeignRate(2, 0x021F);
    for (uint32_t b : {0xC11C, 0xC1A0, 0xC0F8, 0xC114}) all.Cc[b] = 1;
    for (int i = 3; i < 6; ++i) { all.ForeignRate(i, 0x2501); all.Rcg[i].M = all.Cc[all.Rcg[i].Base + 8] = 1; all.Rcg[i].N = all.Cc[all.Rcg[i].Base + 0xC] = 0xB5; all.Rcg[i].D = all.Cc[all.Rcg[i].Base + 0x10] = 0xB4; }
    r = ClockCheck(all);
    CHECK(r->Result.Status == EPC_OK && r->Owned == 0x700000);
    CHECK(all.Writes.size() == 6);                          // three sensor clocks on and off
    // The fraction alone is wrong: set again.
    for (int part = 0; part < 3; ++part) {
        Soc f;
        f.ForeignClocks();
        f.ForeignRate(3, 0x2501);
        const uint32_t good[3] = {1, 0xB5, 0xB4};
        uint32_t* const fields[3] = {&f.Rcg[3].M, &f.Rcg[3].N, &f.Rcg[3].D};
        for (int k = 0; k < 3; ++k) *fields[k] = f.Cc[0xE008 + 4 * k] = k == part ? good[k] ^ 2 : good[k];
        CHECK(ClockCheck(f)->Result.Status == EPC_OK && f.WritesTo(0x0AD0E000) != 0);
    }

    // The right numbers are in the registers, but were never taken over.
    Soc dirty;
    dirty.ForeignClocks();
    dirty.Cc[0xC0E4] = 0x021F;
    CHECK(ClockCheck(dirty)->Result.Status == EPC_OK && dirty.WritesTo(0x0AD0C0E0) != 0);

    // The bus clock runs at another rate: used as it is. Another CCI rate is not acceptable.
    Soc slow;
    slow.ForeignClocks();
    slow.Cc[0xC11C] = 1;
    r = ClockCheck(slow);
    CHECK(r->Result.Status == EPC_OK && slow.WritesIn(0x0AD07058, 0x0AD0706C) == 0 && slow.Cc[0xC11C] == 1);
    Soc cci;
    cci.ForeignClocks();
    cci.Cc[0xC0F8] = 1;
    const Before cciBefore(cci);
    r = ClockCheck(cci);
    CHECK(r->Result.Status == EPC_CLOCK_BUSY && r->Result.Address == 0x0AD0C0E0 && r->Teardown.Status == EPC_OK);
    cciBefore.CheckRestored(cci);
    Soc mclk;                                               // enabled, though without a source: would start too early
    mclk.Cc[0xE018] = 1;
    mclk.ForeignRate(3, 0x2501);
    r = ClockCheck(mclk);
    CHECK(r->Result.Status == EPC_CLOCK_BUSY && r->Result.Address == 0x0AD0E018 && mclk.Events.empty() && mclk.WritesIn(0x0AD00000, 0x0AD03000) == 0);
}

static void ForeignPll()
{
    struct { uint32_t Offset, Value; } cases[] = {{0x04, 0x3F}, {0x40, 0}, {0x0C, 0x3105}, {0x0C, 0x3106}, {0x0C, 0x1107}, {0x0C, 0x3207}, {0x2004, 0x4C}, {0x2008, 1}, {0x200C, 0x301}, {0x00, 0x800004}, {0x2000, 6}};
    for (const auto& c : cases) {
        Soc s;
        s.ForeignClocks();
        s.Cc[c.Offset] = c.Value;
        const Before before(s);
        const auto r = ClockCheck(s);
        CHECK(r->Result.Status == EPC_PLL_FOREIGN && r->Result.Address == (c.Offset < 0x1000 ? 0x0AD00000u : 0x0AD02000u) && r->Teardown.Status == EPC_OK);
        before.CheckRestored(s);
        CHECK(s.WritesIn(0x0AD00000, 0x0AD03000) == 0);
    }
    Soc unlocked;                                           // runs with output, but has lost its lock
    unlocked.ForeignClocks();
    unlocked.FailPll0 = true;
    CHECK(ClockCheck(unlocked)->Result.Status == EPC_PLL_FOREIGN && unlocked.Writes.empty());
    for (int active = 0; active < 2; ++active) {            // somebody votes for it
        Soc fsm;
        fsm.ForeignClocks();
        fsm.Cc[0] = 0x100000 | (active ? 0x40000005 : 0);
        CHECK(ClockCheck(fsm)->Result.Status == static_cast<uint32_t>(active ? EPC_OK : EPC_PLL_FOREIGN));
        CHECK(fsm.WritesIn(0x0AD00000, 0x0AD01000) == 0);
    }
    Soc standby;                                            // calibrated and in standby, as EpiCam leaves it
    standby.Cc[0] = 0x800004;
    standby.Pcal = true;
    CHECK(ClockCheck(standby)->Result.Status == EPC_OK);
}

static void Faults()
{
    struct Case { void (*Break)(Soc&); uint32_t Status, Address; };
    const Case cases[] = {
        {[](Soc& s) { s.FailGcc = 0x04; }, EPC_POWER_PREREQ_FAILED, 0x00126004},
        {[](Soc& s) { s.FailGcc = 0x28; }, EPC_POWER_PREREQ_FAILED, 0x0AD0C194},           // no crystal: the GDSC tells
        {[](Soc& s) { s.IgnoreGcc = 0x04; }, EPC_POWER_PREREQ_FAILED, 0x00126004},          // the enable bit does not stick
        {[](Soc& s) { s.IgnoreGcc = 0x28; }, EPC_POWER_PREREQ_FAILED, 0x00126028},
        {[](Soc& s) { s.CamccDead = true; }, EPC_BLOCK_SILENT, 0x0AD0C194},
        {[](Soc& s) { s.FailGdsc = true; }, EPC_POWER_PREREQ_FAILED, 0x0AD0C194},
        {[](Soc& s) { s.Cc[0xC194] |= 2; }, EPC_POWER_PREREQ_FAILED, 0x0AD0C194},          // hardware control
        {[](Soc& s) { s.FailPll0 = true; }, EPC_PLL_LOCK_TIMEOUT, 0x0AD00000},
        {[](Soc& s) { s.FailPll2 = true; }, EPC_PLL_LOCK_TIMEOUT, 0x0AD02000},
        {[](Soc& s) { s.FailBranch = 0xC11C; }, EPC_BRANCH_TIMEOUT, 0x0AD0C11C},
        {[](Soc& s) { s.FailBranch = 0xC0F8; }, EPC_BRANCH_TIMEOUT, 0x0AD0C0F8},
        {[](Soc& s) { s.FailBranch = 0xE06C; }, EPC_BRANCH_TIMEOUT, 0x0AD0E06C},
        {[](Soc& s) { s.CpasVersion = 0; }, EPC_BLOCK_SILENT, 0x0AC40000},
        {[](Soc& s) { s.CpasVersion = 0xFFFFFFFF; }, EPC_BLOCK_SILENT, 0x0AC40000},
        {[](Soc& s) { s.CciVersion = 0; }, EPC_BLOCK_SILENT, 0x0AC4A000},
    };
    for (const Case& c : cases) {
        Soc s;
        c.Break(s);
        const Before before(s);
        const uint64_t start = s.Now;
        const auto r = ClockCheck(s);
        CHECK(r->Result.Status == c.Status && r->Result.Address == c.Address && r->Teardown.Status == EPC_OK);
        CHECK(s.Now - start < 100000);                      // bounded
        if (c.Status == EPC_BLOCK_SILENT && c.Address == 0x0AD0C194) CHECK(s.Now - start < 10000);       // noticed at once
        s.FailGdsc = s.FailPll0 = s.FailPll2 = false;
        before.CheckRestored(s);
        if (c.Address == 0x00126004) CHECK(s.CamccReads == 0 && r->CamccValid == 0);
        else CHECK((r->CamccValid & 4) != 0);
        if (c.Address == 0x0AD0C194) CHECK(s.BlockReads == 0 && s.WritesIn(0x0AD00000, 0x0AD03000) == 0);
        if (c.Address == 0x0AC40000) CHECK(r->Cci[1].Read == 1);
    }
    Soc gdsc;                                               // waits long enough, and shows the register
    gdsc.FailGdsc = true;
    const uint64_t start = gdsc.Now;
    CHECK(ClockCheck(gdsc)->Result.Value == 0x0022F000 && gdsc.Now - start >= 50000);
    Soc slow;                                               // comes up late, but in time
    slow.GdscAt = slow.Now + 1;
    CHECK(ClockCheck(slow)->Result.Status == EPC_OK);
    Soc hardware;                                           // hardware keeps it on: fine
    hardware.ForeignClocks();
    hardware.Cc[0xC194] |= 2;
    CHECK(ClockCheck(hardware)->Result.Status == EPC_OK && hardware.WritesTo(0x0AD0C194) == 0);

    for (int i = 0; i < 6; ++i) {
        Soc s;
        s.FailRcg = s.Rcg[i].Base;
        const auto r = ClockCheck(s);
        CHECK(r->Result.Status == EPC_RCG_TIMEOUT && r->Result.Address == 0x0AD00000 + s.Rcg[i].Base && r->Teardown.Status == EPC_RCG_TIMEOUT);
        CHECK(s.Gcc[4] == 0 && s.Cc[0xC194] == 0x0022F001 && (s.Cc[0x38] & 1) == 0 && (s.Cc[0x2028] & 1) == 0);     // the rest still went off
    }
    Soc core;                                               // its CLK_OFF bit does not count
    core.StuckOn = 0xC1A0;
    CHECK(ClockCheck(core)->Teardown.Status == EPC_OK);
    Soc stuck;
    stuck.StuckOn = 0xC114;
    CHECK(ClockCheck(stuck)->Result.Status == EPC_CLOCK_BUSY);          // runs without being enabled: still in use
    Soc halted;                                             // enabled by somebody else, without running: stays enabled
    halted.Cc[0xC11C] = 1;
    halted.FailBranch = 0xC11C;
    const Before enabled(halted);
    CHECK(ClockCheck(halted)->Result.Status == EPC_BRANCH_TIMEOUT);
    enabled.CheckRestored(halted);
    Soc late;                                               // does not go off any more
    epc_io io = IoOf(late);
    io.Read = [](void* c, uint32_t a) {
        Soc* s = static_cast<Soc*>(c);
        if (a == 0x0AC40000) { s->StuckOn = 0xC114; s->StuckLate = true; }
        return s->Read32(a);
    };
    epc_core lateCore;
    epc_clock_report lateReport = {};
    epc_run_clock_check(&lateCore, &io, &lateReport);
    CHECK(lateReport.Result.Status == EPC_OK && lateReport.Teardown.Status == EPC_BRANCH_TIMEOUT && lateReport.Teardown.Address == 0x0AD0C114 && late.Gcc[4] == 0);
    Soc on;                                                 // GDSC does not go off
    on.Cc[0xC1BC] = 1;
    on.FailGdscOff = true;
    const auto off = ClockCheck(on);
    CHECK(off->Result.Status == EPC_OK && off->Teardown.Status == EPC_POWER_PREREQ_FAILED && on.Gcc[4] == 0);
}

static int Notes(const epc_trace& t, uint32_t step, uint32_t* value = nullptr)
{
    int n = 0;
    for (uint32_t i = 0; i < t.Count; ++i) if (t.Entry[i].Op == EPC_T_STEP && t.Entry[i].Address == step) { ++n; if (value) *value = t.Entry[i].Value; }
    return n;
}

// The phone: the bus clock has HW_CTL, so CLK_OFF never clears.
static void HardwareGated()
{
    for (int xo = 0; xo < 2; ++xo) {
        Soc s;
        s.Phone();
        s.XoStatusStuck = xo != 0;
        const Before before(s);
        const uint64_t start = s.Now;
        const auto r = ClockCheck(s);
        CHECK(r->Result.Status == EPC_OK && r->Teardown.Status == EPC_OK && (r->Owned & 3) == 3);
        CHECK(r->GccBefore[0] == 0x8000000A && r->GccReady[0] == 0x8000000B && r->GccAfter[0] == 0x8000000A && r->GccAfter[1] == 0x80000000);
        CHECK(r->GccReady[1] == (xo ? 0x80000001u : 1u) && r->CamccValid == 7);
        uint32_t value = 0;
        CHECK(Notes(r->Trace, EPC_S_HW_GATED, &value) == 1 && value == 0x8000000B);
        CHECK(Notes(r->Trace, EPC_S_XO_NOT_SEEN, &value) == xo && value == (xo ? 0x80000001u : 0x8000000Bu));
        CHECK(s.Now - start < 10000);                       // no 20 ms wait for a bit that never clears
        before.CheckRestored(s);
        // Exactly two writes to each, and the first look at the GDSC and its clock comes before any write to CAMCC.
        CHECK(s.WritesTo(0x00126004) == 2 && s.WritesTo(0x00126028) == 2 && s.WritesIn(0x00126000, 0x00128000) == 4);
        bool gdsc = false, clock = false;
        for (uint32_t i = 0; i < r->Trace.Count; ++i) {
            const epc_trace_entry& e = r->Trace.Entry[i];
            if (e.Op == EPC_T_READ && e.Address == 0x0AD0C194) gdsc = true;
            if (e.Op == EPC_T_READ && e.Address == 0x0AD0C1BC) clock = true;
            if (e.Op == EPC_T_WRITE && e.Address >= 0x0AD00000 && e.Address < 0x0AD10000) break;
            if (e.Op == EPC_T_STEP && e.Address == EPC_S_CAMCC_STATE) {
                CHECK(!gdsc && !clock);
                CHECK(r->Trace.Entry[i + 1].Op == EPC_T_READ && r->Trace.Entry[i + 1].Address == 0x0AD0C1BC);
                CHECK(r->Trace.Entry[i + 2].Op == EPC_T_READ && r->Trace.Entry[i + 2].Address == 0x0AD0C194);
            }
            if (e.Op == EPC_T_STEP && e.Address == EPC_S_GDSC_UP) CHECK(gdsc && clock);
        }
        CHECK(gdsc && clock);
    }
    Soc settle;                                             // time between the write and the first access behind it
    settle.Phone();
    static uint64_t written, first;
    written = first = 0;
    epc_io io = IoOf(settle);
    io.Write = [](void* c, uint32_t a, uint32_t v) { if (a == 0x00126004 && !written) written = static_cast<Soc*>(c)->Now; static_cast<Soc*>(c)->Write32(a, v); };
    io.Read = [](void* c, uint32_t a) { if (a >= 0x0AD00000 && a < 0x0AD10000 && !first) first = static_cast<Soc*>(c)->Now; return static_cast<Soc*>(c)->Read32(a); };
    epc_core core;
    epc_clock_report report = {};
    epc_run_clock_check(&core, &io, &report);
    CHECK(report.Result.Status == EPC_OK && written != 0 && first - written >= 100);
    Soc others;                                             // enabled by somebody else: stays enabled, not one write
    others.Phone();
    others.Gcc[4] = 0xB;
    others.Gcc[0x28] = 1;
    CHECK(ClockCheck(others)->Result.Status == EPC_OK && others.WritesIn(0x00126000, 0x00128000) == 0 && others.Gcc[4] == 0xB);
    Soc power;                                              // the likely next stop: visible as GDSC, everything back
    power.Phone();
    power.FailGdsc = true;
    const Before before(power);
    const auto r = ClockCheck(power);
    CHECK(r->Result.Status == EPC_POWER_PREREQ_FAILED && r->Result.Address == 0x0AD0C194 && r->Teardown.Status == EPC_OK && (r->CamccValid & 7) == 7);
    before.CheckRestored(power);

    CHECK(epc_bus_clock_usable(0x8000000B) && epc_bus_clock_usable(1) && epc_bus_clock_usable(3));
    CHECK(!epc_bus_clock_usable(0x8000000A) && !epc_bus_clock_usable(0x80000009) && !epc_bus_clock_usable(0));
}

// The old source was a PLL: parked on the crystal, because that PLL may be off.
static void ParkOnCrystal()
{
    Soc s;
    s.ForeignClocks();
    s.ForeignRate(1, 0x0203);
    CHECK(ClockCheck(s)->Result.Status == EPC_OK && s.Rcg[1].Cfg == 0x0001);
    Soc xo;
    xo.ForeignRate(1, 0x0003);                              // crystal with a divider: comes back as it was
    CHECK(ClockCheck(xo)->Result.Status == EPC_OK && xo.Rcg[1].Cfg == 0x0003);
    Soc forced;                                             // somebody keeps the root on: stays
    forced.Cc[0xC0E0] = 2;
    const Before before(forced);
    CHECK(ClockCheck(forced)->Result.Status == EPC_OK);
    before.CheckRestored(forced);
}

static void Cancel()
{
    Soc whole;
    CHECK(ClockCheck(whole)->Result.Status == EPC_OK && whole.CancelCalls >= 4);
    for (int at = 1; at <= whole.CancelCalls; ++at) {
        Soc s;
        s.CancelAt = at;
        const Before before(s);
        const auto r = ClockCheck(s);
        CHECK(r->Result.Status == EPC_CANCELLED && r->Teardown.Status == EPC_OK);
        before.CheckRestored(s);
    }
}

int main()
{
    Arithmetic();
    Allowed();
    ColdStart();
    SequenceOfConfiguration();
    AlreadyRunning();
    ForeignPll();
    Faults();
    HardwareGated();
    ParkOnCrystal();
    Cancel();
    printf("clock_test: %d checks\n", g_checks);
    return 0;
}
