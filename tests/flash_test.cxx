// SPDX-License-Identifier: MIT
//
// flash_hw.hxx and pm8350c_flash.hxx on the model of the PMIC.
#include "model_io.hxx"
#include <memory>
using namespace epi::flash;

struct Rig {
    Board B;
    ModelIo Io{B};
    FlashHw<ModelIo> Hw{Io};
    Rig() { Hw.PowerUp(); }
};
static Plan Torch(uint32_t ma) { Plan p; CHECK(MakeTorch(ma, &p)); return p; }
static Plan Flash(uint32_t ma, uint32_t ms) { Plan p; CHECK(MakeFlash(ma, ms, &p)); return p; }

static void Codes()
{
    Plan p;
    for (uint32_t ma = 1; ma <= 300; ++ma) {
        p = Torch(ma);
        CHECK(p.Timer == 0 && p.OnMs == 600000 && LedMa(p) == (ma < 10 ? 10 : ma / 10 * 10) && (p.Target + 1u) * 5 * 2 == LedMa(p));
        CHECK(WithinLimits(p));
    }
    CHECK(Torch(300).Target == 29 && Torch(19).Target == 0);
    for (uint32_t ma = 100; ma <= 1000; ++ma) {
        p = Flash(ma, 100);
        CHECK(LedMa(p) <= ma && LedMa(p) + 25 > ma && (p.Target + 1u) * 125 * 2 == LedMa(p) * 10 && WithinLimits(p));
    }
    CHECK(Flash(1000, 500).Target == 39 && Flash(1000, 500).Timer == 0xB6);         // 550 ms: 54
    CHECK(Flash(100, 10).Timer == 0x85 && Flash(100, 11).Timer == 0x86);            // 60 and 70 ms
    CHECK(TimerMs(0xB6) == 550 && TimerMs(0x36) == 0);
    CHECK(!MakeTorch(0, &p) && !MakeTorch(301, &p) && !MakeTorch(~0u, &p));
    CHECK(!MakeFlash(99, 100, &p) && !MakeFlash(1001, 100, &p) && !MakeFlash(500, 9, &p) && !MakeFlash(500, 501, &p) && !MakeFlash(500, 0, &p) && !MakeFlash(500, ~0u, &p));
    // The hardware layer does not trust the plan.
    Rig r;
    std::vector<Plan> bad(9, Flash(1000, 500));
    bad[0].Target = 40;
    bad[1].OnMs = 501;
    bad[2].OnMs = 0;
    bad[3].Timer = 0;
    bad[4].Timer = 0xB7;
    bad[5].Timer = 0xB1;                                    // 500 ms, not longer than the flash
    bad[6] = Torch(300);  bad[6].Target = 30;
    bad[7] = Torch(300);  bad[7].OnMs = 600001;
    bad[8] = Plan();
    for (const Plan& b : bad) CHECK(r.Hw.Light(b) == HwError::Limit);
    CHECK(r.B.MmioReads == 0);
    int listed = 0;
    for (uint32_t i = 0; i < 0x200; ++i) listed += WriteListed(i, 0) ? 1 : 0;
    CHECK(listed == 15 && WriteListed(0x3E, 1) && WriteListed(0x46, 0x80) && !WriteListed(0x47, 0) && !WriteListed(0x48, 0) && WriteListed(0x4D, 0xFF) && !WriteListed(0x4F, 0) &&
          !WriteListed(0x3D, 0));
    for (uint32_t v = 0; v < 256; ++v) CHECK(WriteListed(0x4E, static_cast<uint8_t>(v)) == ((v & 0x06) == 0));      // no LED on channels 1 and 2
}

static void ProbeOnlyReads()
{
    Rig r;
    r.B.WritesForbidden = true;                             // the write channel must not even be mapped
    auto dump = std::make_unique<RegisterDump>();
    CHECK(r.Hw.Blocked() == kBlockNotProbed);
    for (int i = 0; i < 3; ++i) CHECK(r.Hw.Probe(dump.get()) == 0 && r.Hw.Blocked() == 0);
    CHECK(r.B.SpmiWrites == 0 && r.Hw.BusCounters().Writes == 0 && r.Io.Chn == ~0u);
    CHECK(dump->Valid == ~0u && memcmp(dump->Data, r.B.Regs, 256) == 0);
    CHECK(r.Hw.Id() == 0x1807 && r.Hw.Revision() == 0x001 && r.Hw.Found().Apid == Board::kApid);
    const LiveRegisters& l = r.Hw.Live();
    CHECK(l.Valid && l.Fault == 0 && l.Timer[3] == 0x13 && l.Target[0] == 0x9F && l.Strobe[3] == 0x8D && l.Resolution == 0xA5 && l.ChannelEnable == 0x50 && l.ModuleEnable == 0);
    CHECK(r.Hw.StopAlways() && r.B.SpmiWrites == 0 && r.Io.Chn == ~0u);     // nothing to switch off
    r.Hw.PowerDown();
    const uint32_t reads = r.B.MmioReads;
    CHECK(r.Hw.Probe(dump.get()) == kBlockNotProbed && !r.Hw.Live().Valid && dump->Valid == 0 && r.B.MmioReads == reads);
    CHECK(r.Hw.Light(Torch(10)) == HwError::NotPowered && !r.Hw.StopAlways() && r.Hw.LastError() == HwError::NotPowered);
}

// Every reason alone closes the gate: no light and no write at all.
static void GateFailsClosed()
{
    using Change = std::function<void(Rig&)>;
    std::vector<std::pair<uint32_t, Change>> cases = {
        {kBlockVersion, [](Rig& r) { r.B.Version = 0x40000000; }},
        {kBlockVersion, [](Rig& r) { r.B.Version = 0x70000000; }},
        {kBlockVersion, [](Rig& r) { r.B.Version = 0xFFFFFFFF; }},
        {kBlockMap, [](Rig& r) { r.Io.FailArbiter = true; }},
        {kBlockMap, [](Rig& r) { r.Io.FailObserver = true; }},
        {kBlockNoApid, [](Rig& r) { r.B.Map[Board::kApid] = 0; }},
        {kBlockAmbiguous, [](Rig& r) { r.B.Map[41] = 0x2EEu << 8; r.B.Owner[41] = 0; }},
        {kBlockRead, [](Rig& r) { r.B.FailReads = 4; }},
        {kBlockRead, [](Rig& r) { r.B.HangReads = true; }},
        {kBlockId, [](Rig& r) { r.B.Regs[4] = 0x19; }},
        {kBlockId, [](Rig& r) { r.B.Regs[5] = 0x04; }},     // a three-channel block with other registers
        {kBlockId, [](Rig& r) { r.B.Regs[4] = r.B.Regs[5] = 0xFF; }},
        {kBlockId, [](Rig& r) { r.B.Regs[4] = r.B.Regs[5] = 0; }},
        {kBlockInUse, [](Rig& r) { r.B.Regs[0x46] = 0x80; }},
        {kBlockInUse, [](Rig& r) { r.B.Regs[0x4E] = 0x52; }},
        {kBlockFault, [](Rig& r) { r.B.Regs[0x10] = 0x19; }},
    };
    for (uint32_t ee = 1; ee < 8; ++ee) cases.push_back({kBlockOwner, [ee](Rig& r) { r.B.Owner[Board::kApid] = ee; }});
    for (const uint32_t reg : {0x06u, 0x07u, 0x09u})
        for (int bit = 0; bit < 8; ++bit) cases.push_back({kBlockFault, [=](Rig& r) { r.B.Regs[reg] = static_cast<uint8_t>(1 << bit); }});
    for (const auto& c : cases) {
        Rig r;
        r.B.WritesForbidden = true;
        c.second(r);
        CHECK(r.Hw.Probe(nullptr) == c.first && r.Hw.Blocked() == c.first);
        CHECK(r.Hw.Light(Torch(10)) == HwError::Gate && r.Hw.Light(Flash(100, 10)) == HwError::Gate);
        if (c.first != kBlockInUse && c.first != kBlockFault) CHECK(!r.Hw.StopAlways() && r.Hw.LastError() == HwError::Gate);
        if (c.first == kBlockFault) CHECK(r.Hw.StopAlways());               // dark already, so nothing to write
        r.Hw.Kill();                                        // not even the backstop, nor a crash
        r.Hw.Panic();
        CHECK(!r.Hw.Armed() && !r.Hw.Watch() && r.B.SpmiWrites == 0 && r.B.Starts == 0);
    }
    // Somebody else owns it, and it is on: not our business.
    Rig f;
    f.B.WritesForbidden = true;
    f.B.Owner[Board::kApid] = 3;
    f.B.Regs[0x46] = 0x80;
    f.B.Regs[0x4E] = 0x5F;
    CHECK(f.Hw.Probe(nullptr) == (kBlockOwner | kBlockInUse) && !f.Hw.StopAlways() && f.B.SpmiWrites == 0);
    // The write channel cannot be mapped.
    Rig m;
    m.Io.FailChannel = true;
    CHECK(m.Hw.Light(Torch(10)) == HwError::Gate && m.Hw.Blocked() == kBlockMap && !m.Hw.Armed() && m.B.SpmiWrites == 0);
    // It is all checked again before every light.
    for (int change = 0; change < 5; ++change) {
        Rig r;
        CHECK(r.Hw.Light(Torch(10)) == HwError::None && r.Hw.Stop());
        if (change == 0) r.B.Owner[Board::kApid] = 1;
        if (change == 1) r.B.Version = 0x60000000;
        if (change == 2) r.B.Map[Board::kApid] = 0;
        if (change == 3) r.B.Regs[5] = 0x08;
        if (change == 4) r.B.Regs[7] = 0x20;
        r.B.WritesForbidden = true;
        CHECK(r.Hw.Light(Torch(10)) == HwError::Gate && r.Hw.Blocked() != 0);
        r.Hw.Kill();
    }
}

static void Lights()
{
    Rig r;
    CHECK(r.Hw.Light(Torch(300)) == HwError::None && r.B.LightOn() && r.B.LedUa == 300000 && r.B.TimerMs == 0);
    CHECK(r.B.Regs[0x49] == 0xAD && r.B.Regs[0x45] == 0x9D && r.B.Regs[0x43] == 0x80 && r.B.Regs[0x44] == 0x80 && r.B.Regs[0x42] == 0x9D && r.B.Regs[0x4A] == 0x89 && r.B.Regs[0x3E] == 0);
    CHECK(r.B.Log.back() == std::make_pair(0x4Eu, uint8_t{0x59}) && r.B.Log.front().first == 0x49);
    CHECK(r.Hw.Watch() && r.Hw.Armed() && r.Hw.Live().ChannelEnable == 0x59);
    r.B.Advance(5000000);
    CHECK(r.Hw.Watch() && r.B.LightOn());
    // A probe with the light on neither writes nor closes the gate.
    r.B.WritesForbidden = true;
    auto dump = std::make_unique<RegisterDump>();
    CHECK(r.Hw.Probe(dump.get()) == 0 && dump->Data[0x46] == 0x80);
    r.B.WritesForbidden = false;
    CHECK(r.Hw.Light(Torch(50)) == HwError::None && r.B.LedUa == 50000 && r.B.Starts == 2);     // replaces
    const size_t before = r.B.Log.size();
    CHECK(r.Hw.Stop() && r.B.Tidy() && !r.Hw.Armed());
    CHECK(r.B.Log[before].first == 0x4E && r.B.Log[before + 1].first == 0x46);
    CHECK(!r.Hw.Live().ModuleEnable && r.Hw.Stop());
    // Off means that writes are over, too.
    r.B.WritesForbidden = true;
    r.Hw.Kill();
    r.Hw.Panic();
    CHECK(r.Hw.StopAlways());
    r.B.WritesForbidden = false;

    CHECK(r.Hw.Light(Flash(1000, 500)) == HwError::None && r.B.LedUa == 1000000 && r.B.TimerMs == 550 && r.B.Regs[0x49] == 0xA4 && r.B.Regs[0x3F] == 0 && r.B.Regs[0x40] == 0);
    r.B.Advance(499000);
    CHECK(r.B.LightOn());
    CHECK(r.Hw.Stop() && r.B.Tidy() && r.Hw.LastFault() == 0 && r.Hw.Lights() == 3);
    // Rest: four times the flash. The torch may go on.
    CHECK(r.Hw.Light(Flash(100, 10)) == HwError::Rest && r.Hw.RetryMs() >= 1990 && r.Hw.RetryMs() <= 2002);
    CHECK(r.Hw.Light(Torch(10)) == HwError::None && r.Hw.RetryMs() == 0);
    CHECK(r.Hw.Light(Flash(100, 10)) == HwError::Rest && r.B.LightOn() && r.Hw.Stop());         // and is not disturbed
    r.B.Advance(1990000);
    CHECK(r.Hw.Light(Flash(100, 10)) == HwError::Rest);
    r.B.Advance(20000);
    CHECK(r.Hw.Light(Flash(100, 10)) == HwError::None && r.B.TimerMs == 60);
    CHECK(r.Hw.Stop());
    CHECK(r.Hw.Light(Flash(100, 10)) == HwError::Rest);                     // a stopped one counts in full
    // Nobody switches off: the PMIC does.
    r.B.Advance(100000);
    CHECK(r.Hw.Light(Flash(200, 100)) == HwError::None);
    r.B.Advance(149000);
    CHECK(r.B.LightOn());
    r.B.Advance(1000);
    CHECK(!r.B.LightOn() && r.Hw.Stop() && r.B.Tidy() && r.Hw.LastFault() == 0x550000);
}

static void Trouble()
{
    // The module reports a fault before there is any light.
    Rig a;
    a.B.OnModule = {0x07, 0x01};
    CHECK(a.Hw.Light(Torch(100)) == HwError::Fault && a.B.Starts == 0 && a.B.Tidy() && a.Hw.LastFault() == 0x100 && !a.Hw.Armed());
    CHECK(a.Hw.Light(Torch(100)) == HwError::Gate && a.Hw.Blocked() == kBlockFault);        // until the bit has gone
    // A short circuit shows with the light.
    Rig b;
    b.B.OnLight = {0x06, 0x04};
    CHECK(b.Hw.Light(Flash(1000, 500)) == HwError::Fault && b.B.Starts == 1 && b.B.Dark() && b.B.LastOnUs < 1000 && b.Hw.LastFault() == 4);
    CHECK(b.Hw.Lights() == 0);
    Rig o;                                                  // what 1.0.0.1 got on the phone: channels 1 and 2 open
    o.B.OnLight = {0x06, 0x28};
    CHECK(o.Hw.Light(Torch(10)) == HwError::Fault && o.B.Dark() && o.Hw.LastFault() == 0x28);
    // While the torch is on.
    for (const auto& f : {std::make_pair(0x06, 0x80), std::make_pair(0x07, 0x10), std::make_pair(0x07, 0x20), std::make_pair(0x09, 0x01), std::make_pair(0x10, 0x01)}) {
        Rig c;
        CHECK(c.Hw.Light(Torch(100)) == HwError::None && c.Hw.Watch());
        c.B.Regs[f.first] |= static_cast<uint8_t>(f.second);
        CHECK(!c.Hw.Watch() && c.B.Dark() && !c.Hw.Armed() && c.Hw.LastError() == HwError::Fault && c.Hw.LastFault() != 0);
    }
    for (const auto& change : {std::make_pair(0x46, 0x00), std::make_pair(0x4E, 0x51), std::make_pair(0x4E, 0x5F)}) {      // the last: somebody added channels
        Rig c;
        CHECK(c.Hw.Light(Torch(100)) == HwError::None);
        c.B.Regs[change.first] = static_cast<uint8_t>(change.second);
        CHECK(!c.Hw.Watch() && c.B.Dark() && c.Hw.LastError() == HwError::WentOff);
    }
    Rig d;                                                  // the bus fails
    CHECK(d.Hw.Light(Torch(100)) == HwError::None);
    d.B.FailReads = 2;
    CHECK(!d.Hw.Watch() && d.Hw.Armed() && d.B.Dark() && d.Hw.LastError() == HwError::StopFailed);  // off, but nobody can say so
    d.B.FailReads = 0;
    CHECK(d.Hw.Stop() && !d.Hw.Armed() && d.B.Tidy());
    // A register does not take its value: no light with a wrong current or timer.
    for (const int reg : {0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x49, 0x4A, 0x4B, 0x4D}) {
        Rig e;
        e.B.Stuck = reg;
        CHECK(e.Hw.Light(reg == 0x49 ? Torch(100) : Flash(500, 100)) == HwError::Readback && e.B.Starts == 0 && e.B.Dark() && !e.Hw.Armed());
    }
    // A stop that does not take effect is noticed and can be tried again.
    for (const int reg : {0x46, 0x4E}) {
        Rig k;
        CHECK(k.Hw.Light(Torch(100)) == HwError::None);
        k.B.Stuck = reg;
        CHECK(!k.Hw.Stop() && k.Hw.Armed() && k.Hw.LastError() == HwError::StopFailed && !k.B.LightOn());  // the other one did it
        CHECK(k.Hw.Light(Torch(10)) == HwError::StopFailed);
        k.B.Stuck = -1;
        CHECK(k.Hw.Stop() && k.B.Tidy() && !k.Hw.Armed());
    }
    // On when the driver starts, even with a fault: hands off, until the user says off.
    for (const uint8_t fault : {uint8_t{0x00}, uint8_t{0x20}}) {
        Rig f;
        f.B.Regs[0x46] = 0x80;
        f.B.Regs[0x4E] = 0x5F;
        f.B.Regs[0x07] = fault;
        CHECK(f.Hw.Light(Torch(10)) == HwError::Gate && (f.Hw.Blocked() & kBlockInUse) != 0 && f.B.SpmiWrites == 0);
        CHECK(f.Hw.StopAlways() && f.B.Dark() && !f.Hw.Armed() && f.Hw.LastError() == HwError::None);
    }
}

// The bus dies, the backstop strikes or Windows crashes after each single transaction.
static void AnyMoment()
{
    for (const Plan& plan : {Torch(300), Flash(1000, 100)}) {
        uint32_t writes = 0;
        int transactions = 0;
        {
            Rig dry;
            dry.Io.BetweenTransactions = [&] { ++transactions; };
            CHECK(dry.Hw.Light(plan) == HwError::None);
            writes = dry.B.SpmiWrites;
        }
        CHECK(writes == 15 && transactions > 30);
        for (uint32_t at = 0; at < writes; ++at) {
            Rig r;
            r.B.HangWriteAfter = static_cast<int>(at);
            CHECK(r.Hw.Light(plan) != HwError::None && r.Hw.Armed());
            r.B.HangWrites = false;
            CHECK(r.Hw.Stop() && r.B.Dark());
        }
        for (const bool crash : {false, true}) for (int at = 1; at <= transactions; ++at) {
            Rig r;
            int n = 0;
            bool struck = false, open = false, dark = false;
            r.Io.BetweenTransactions = [&] {
                if (++n != at || struck) return;
                struck = true;
                open = r.Hw.Armed();
                dark = r.B.Starts == 0;
                r.Io.Crashing = crash;
                if (crash) r.Hw.Panic();
                else r.Hw.Kill();
                r.Io.Crashing = false;
                CHECK(!r.B.LightOn());
                if (!open) CHECK(r.B.SpmiWrites == 0);
            };
            const HwError error = r.Hw.Light(plan);
            CHECK(struck);
            if (crash) continue;
            if (open && dark) {                             // not even one of the two switches is touched after that
                CHECK(error != HwError::None && r.B.Starts == 0);
                for (const auto& w : r.B.Log) CHECK(w.first != 0x4E || w.second == 0x50);
            }
            // While the probe was still reading, there was nothing to stop. After that nothing goes on any more.
            if (open) CHECK(!r.B.LightOn() && !(error == HwError::None && r.Hw.Watch()));
            else CHECK(error == HwError::None && r.B.LightOn());
            r.Io.BetweenTransactions = nullptr;
            CHECK(r.Hw.Stop() && r.B.Dark());
            r.B.Advance(3000000);
            CHECK(r.Hw.Light(plan) == HwError::None && r.B.LightOn() && r.Hw.Stop() && r.B.Tidy());     // works again
        }
    }
    Rig r;
    CHECK(r.Hw.Light(Torch(300)) == HwError::None);
    r.Io.Crashing = true;
    r.Io.Locked = 1;                                        // somebody was in the middle of a transaction
    r.Hw.Panic();
    CHECK(!r.B.LightOn() && r.B.Dark());
}

int main()
{
    Codes();
    ProbeOnlyReads();
    GateFailsClosed();
    Lights();
    Trouble();
    AnyMoment();
    std::printf("flash_test: %d checks\n", g_checks);
}
