// SPDX-License-Identifier: MIT
//
// spmi_arb.hxx on the model of the arbiter.
#include "model_io.hxx"
using namespace epi::flash;

struct Rig {
    Board B;
    ModelIo Io{B};
    SpmiArb<ModelIo> Arb{Io};
    void Open() { CHECK(Arb.OpenObserver(Board::kApid) && Arb.OpenChannel(Board::kApid)); }
    SpmiStatus Write(uint32_t reg, uint8_t value, bool force = false) { return Arb.Write(reg, value, force, [] { return false; }); }
};

static void Discovery()
{
    Rig r;
    CHECK(IsVersion5(r.Arb.ReadVersion()));
    CHECK(!IsVersion5(0x4FFFFFFF) && IsVersion5(0x50000000) && IsVersion5(0x5FFFFFFF) && !IsVersion5(0x60000000) && !IsVersion5(0xFFFFFFFF));
    Peripheral p = r.Arb.Discover(0x2EE);
    CHECK(p.MapEntries == 1 && p.OwnedEntries == 1 && p.Apid == Board::kApid && p.Owner == 0);
    CHECK(r.B.MmioWrites == 0 && r.B.SpmiReads == 0);
    r.B.Map[511] = 0x2EEu << 8;                             // the last entry of the table, foreign
    r.B.Owner[511] = 3;
    r.B.Map[20] = 0x2EEu << 8;                              // and one in front of the owned one
    r.B.Owner[20] = 4;
    p = r.Arb.Discover(0x2EE);
    CHECK(p.MapEntries == 3 && p.OwnedEntries == 1 && p.Apid == Board::kApid && p.Owner == 0);
    r.B.Owner[Board::kApid] = 1;
    p = r.Arb.Discover(0x2EE);
    CHECK(p.MapEntries == 3 && p.OwnedEntries == 0 && p.Apid == 20 && p.Owner == 4);
    r.B.Map[20] = r.B.Map[511] = 0;
    r.B.Map[Board::kApid] = 0xFFFFFFFF;
    p = r.Arb.Discover(0x2EE);
    CHECK(p.MapEntries == 0 && p.Apid == kNoApid && p.Owner == kNoApid);
    CHECK(r.Arb.Discover(0xFFF).MapEntries == 0);
}

static void Transfers()
{
    Rig r;
    r.Open();
    uint8_t data[9] = {};
    CHECK(r.Arb.Read(0, data, 8) == SpmiStatus::Ok && data[4] == 0x18 && data[5] == 0x07);
    for (uint32_t n = 1; n <= 8; ++n) {                     // no byte too many
        memset(data, 0xEE, sizeof(data));
        CHECK(r.Arb.Read(0x80, data, n) == SpmiStatus::Ok);
        for (uint32_t i = 0; i < 9; ++i) CHECK(data[i] == (i < n ? static_cast<uint8_t>((0x80 + i) * 7 + 3) : 0xEE));
    }
    CHECK(r.Arb.Read(0xF8, data, 8) == SpmiStatus::Ok);
    CHECK(r.Arb.Read(0xF9, data, 8) == SpmiStatus::Refused && r.Arb.Read(0, data, 0) == SpmiStatus::Refused && r.Arb.Read(0, data, 9) == SpmiStatus::Refused);

    CHECK(r.Write(0x42, 1) == SpmiStatus::Refused && r.Arb.WriteInCrash(0x42, 1) == SpmiStatus::Refused && r.B.MmioWrites == r.B.SpmiReads);   // not allowed yet
    r.Arb.AllowWrites(true);
    CHECK(r.Write(0x42, 0x21) == SpmiStatus::Ok && r.B.Regs[0x42] == 0x21 && r.B.Regs[0x43] == 0x9F);
    CHECK(r.Write(0x100, 1) == SpmiStatus::Refused && r.B.SpmiWrites == 1);
    CHECK(!r.Arb.OpenObserver(512) && !r.Arb.OpenChannel(kNoApid));
    CHECK(r.Arb.Counters().Writes == 1 && r.Io.Locked == 0);
    bool vetoed = false;
    CHECK(r.Arb.Write(0x42, 0, false, [&] { CHECK(r.Io.Locked == 1); return vetoed = true; }) == SpmiStatus::Refused && vetoed && r.B.SpmiWrites == 1);
}

static void Errors()
{
    Rig r;
    r.Open();
    r.Arb.AllowWrites(true);
    uint8_t data[8];
    const struct { uint32_t Bits; SpmiStatus Status; } cases[] = {{2, SpmiStatus::Failure}, {4, SpmiStatus::Denied}, {8, SpmiStatus::Dropped}};
    for (const auto& c : cases) {
        r.B.FailReads = r.B.FailWrites = c.Bits;
        memset(data, 0xEE, 8);
        CHECK(r.Arb.Read(0, data, 8) == c.Status && data[0] == 0xEE);
        CHECK(r.Write(0x42, 9) == c.Status);
        r.B.FailReads = r.B.FailWrites = 0;
        CHECK(r.Arb.Read(0, data, 8) == SpmiStatus::Ok && r.Write(0x42, 9) == SpmiStatus::Ok);
    }
    // Slow is fine, for ever is not.
    r.B.Latency = 900;
    CHECK(r.Arb.Read(0, data, 1) == SpmiStatus::Ok);
    r.B.HangReads = true;
    const uint64_t start = r.B.Now;
    CHECK(r.Arb.Read(0, data, 1) == SpmiStatus::Timeout && r.B.Now - start <= 1100 && r.Io.Locked == 0);
    // The channel is still busy: no new command.
    const uint32_t commands = r.B.SpmiReads;
    CHECK(r.Arb.Read(0, data, 1) == SpmiStatus::Busy && r.B.SpmiReads == commands);
    r.B.HangReads = false;
    for (auto& c : r.B.Channels) c.second.Hung = false;
    CHECK(r.Arb.Read(0, data, 1) == SpmiStatus::Ok);
    // Only switching off goes ahead anyway.
    r.B.Latency = 3;
    r.B.HangWrites = true;
    CHECK(r.Write(0x46, 0) == SpmiStatus::Timeout);
    r.B.HangWrites = false;
    uint32_t writes = r.B.SpmiWrites;
    CHECK(r.Write(0x46, 0) == SpmiStatus::Busy && r.B.SpmiWrites == writes);
    CHECK(r.Write(0x46, 0, true) == SpmiStatus::Ok && r.B.SpmiWrites == writes + 1);
    // Bits without a meaning are no error.
    r.B.JunkStatus = 0x101;
    CHECK(r.Arb.Read(0, data, 1) == SpmiStatus::Ok);
    // A dead bus reads as all ones.
    r.B.JunkStatus = 0xFFFFFFFF;
    writes = r.B.MmioWrites;
    CHECK(r.Arb.Read(0, data, 1) == SpmiStatus::BadStatus && r.Write(0x46, 0) == SpmiStatus::BadStatus && r.B.MmioWrites == writes);
}

int main()
{
    CHECK(Command(kOpExtReadLong, 0x46, 1) == 0x08000460 && Command(kOpExtReadLong, 0x00, 8) == 0x08000007 && Command(kOpExtWriteLong, 0x4E, 1) == 0x000004E0);
    Discovery();
    Transfers();
    Errors();
    std::printf("spmi_test: %d checks\n", g_checks);
}
