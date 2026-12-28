// SPDX-License-Identifier: MIT
//
// Stage 2b: sensor mode, PHY, CSID, VFE, write master, gate at the SMMU, buffer, way down.
#include "soc_io.hxx"
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

extern "C" void epc_write(struct epc_core* core, uint32_t address, uint32_t value);       // from epicam_internal.h

static bool Same(const std::vector<SensorWrite>& got, size_t from, const epc_sensor_register* want, size_t count)
{
    for (size_t i = 0; i < count; ++i)
        if (from + i >= got.size() || got[from + i].Address != want[i].Address || got[from + i].Value != want[i].Value || got[from + i].Bytes != want[i].Bytes) return false;
    return true;
}

// ---------------------------------------------------------------------------------------
// The tables against the files of the phone, with a reader of its own
// ---------------------------------------------------------------------------------------
struct ModuleFile {
    std::vector<uint8_t> B;
    uint32_t U(size_t at) const { CHECK(at + 4 <= B.size()); return B[at] | B[at + 1] << 8 | B[at + 2] << 16 | static_cast<uint32_t>(B[at + 3]) << 24; }
    std::vector<uint32_t> Words(uint32_t key) const
    {
        for (uint32_t i = U(172); i < U(172) + U(176); i += 56) {
            if (U(i) != key) continue;
            std::vector<uint32_t> w;
            for (uint32_t k = 0; k < U(i + 52) / 4; ++k) w.push_back(U(U(184) + U(i + 48) + 4 * k));
            return w;
        }
        CHECK(!"key");
        return {};
    }
    uint32_t Key(const char* name) const
    {
        for (uint32_t i = U(172); i < U(172) + U(176); i += 56) if (strcmp(reinterpret_cast<const char*>(&B[i + 4]), name) == 0) return U(i);
        CHECK(!"name");
        return 0;
    }
    void Check(uint32_t key, const epc_sensor_register* table, uint32_t count) const
    {
        const std::vector<uint32_t> w = Words(key);
        CHECK(w.size() == 10 * count);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t* row = &w[10 * i];
            const std::vector<uint32_t> data = Words(row[4]);
            CHECK(row[0] == 0 && row[5] == 2 && row[8] == 1 && row[3] == data.size() && table[i].Address == row[2] && table[i].Value == data[0] && table[i].DelayUs == Words(row[9])[0]);
            if (row[7] == 0) CHECK(data.size() == 1 && table[i].Bytes == row[6] && table[i].Second == 0);
            else CHECK(row[7] == 1 && data.size() == 2 && row[6] == 2 && table[i].Bytes == 4 && table[i].Second == data[1]);
        }
    }
};
// Regression checks against all five register fields of the ROM-verified 1.0.0.7
// tables even when the external sensor files are unavailable.
template <size_t N>
static uint32_t TableHash(const epc_sensor_register (&table)[N])
{
    uint32_t h = 2166136261u;
    for (const auto& op : table)
        for (uint32_t n : {op.Address, op.Value, op.Bytes, op.DelayUs, op.Second}) h = (h ^ n) * 16777619u;
    return h;
}
static void StockFiles()
{
    CHECK(TableHash(epc_imx471_init) == 0x8a740728 && TableHash(epc_imx471_mode1) == 0x7b1ceae8);
    CHECK(TableHash(epc_imx766_init) == 0xa97078cc && TableHash(epc_imx766_mode3) == 0x7a86efee);
    CHECK(TableHash(epc_s5kjn1_init) == 0xf255e59a && TableHash(epc_s5kjn1_mode4) == 0x696166e9);
    CHECK(TableHash(epc_imx471_hold) == 0x3ee6623d && TableHash(epc_imx471_release) == 0x11453ab8);
    CHECK(TableHash(epc_imx471_stream_on) == 0x2450c772 && TableHash(epc_imx471_stream_off) == 0x2be259c4);
    CHECK(TableHash(epc_imx766_stream_on) == 0x2450c772 && TableHash(epc_imx766_stream_off) == 0x2be259c4);
    CHECK(TableHash(epc_s5kjn1_stream_on) == 0x2450c772 && TableHash(epc_s5kjn1_stream_off) == 0x2be259c4);
    char directory[512] = {};
    size_t size = 0;
    if (getenv_s(&size, directory, "EPI_SENSOR_FILES") != 0 || size == 0) { printf("SKIPPED: sensor module files, EPI_SENSOR_FILES is not set\n"); return; }
    for (const char* maker : {"qtech", "truly"}) {
        const std::string path = std::string(directory) + "\\com.qti.sensormodule.abra_" + maker + "_imx471_front.bin";
        std::ifstream in(path, std::ios::binary);
        if (!in) { printf("SKIPPED: %s not found\n", path.c_str()); return; }
        ModuleFile f;
        f.B.assign(std::istreambuf_iterator<char>(in), {});
        const std::vector<uint32_t> root = f.Words(1), init = f.Words(f.Key("initSettings")), modes = f.Words(f.Key("resolutionData"));
        const uint32_t* const mode = &modes[49];
        CHECK(root[7] == 0x34 && root[11] == 0x471 && mode[3] == 2560 && mode[4] == 1790 && mode[16] == 4 && mode[19] == 21 && mode[20] == 0);
        CHECK(init[1] == 54 && mode[23] == 58);
        f.Check(init[2], epc_imx471_init, 54);
        f.Check(mode[24], epc_imx471_mode1, 58);
        f.Check(root[83], epc_imx471_stream_on, 1);
        f.Check(root[85], epc_imx471_stream_off, 1);
        f.Check(root[87], epc_imx471_hold, 1);
        f.Check(root[89], epc_imx471_release, 1);
        printf("%s: all tables equal\n", maker);
    }
    struct Rear { const char* Name; uint32_t Id, Index, Line, Frame, Lanes, ThreePhase; const epc_sensor_register *Init, *Mode, *On, *Off; uint32_t InitCount, ModeCount; int Sensor; };
    const Rear rear[] = {
        {"qtech_imx766_wide", 0x766, 3, 26448, 2128, 3, 1, epc_imx766_init, epc_imx766_mode3, epc_imx766_stream_on, epc_imx766_stream_off, 737, 128, EPC_WIDE},
        {"qtech_s5kjn1_uw", 0x38E1, 4, 4784, 4152, 4, 0, epc_s5kjn1_init, epc_s5kjn1_mode4, epc_s5kjn1_stream_on, epc_s5kjn1_stream_off, 35, 277, EPC_UW},
    };
    for (const Rear& c : rear) {
        const std::string path = std::string(directory) + "\\com.qti.sensormodule.abra_" + c.Name + ".bin";
        std::ifstream in(path, std::ios::binary);
        if (!in) { printf("SKIPPED: %s not found\n", path.c_str()); return; }
        ModuleFile f;
        f.B.assign(std::istreambuf_iterator<char>(in), {});
        const std::vector<uint32_t> root = f.Words(1), init = f.Words(f.Key("initSettings")), modes = f.Words(f.Key("resolutionData"));
        const uint32_t* const mode = &modes[49 * c.Index];
        const epc_receiver_info& info = epc_receiver_table[c.Sensor];
        CHECK(root[11] == c.Id && mode[3] == c.Line && mode[4] == c.Frame && mode[16] == c.Lanes && mode[19] == epc_mode_table[c.Sensor].Settle && mode[20] == c.ThreePhase && info.CPhy == c.ThreePhase);
        CHECK(epc_mode_table[c.Sensor].LineLength == c.Line && epc_mode_table[c.Sensor].FrameLength == c.Frame && init[1] == c.InitCount && mode[23] == c.ModeCount && info.InitCount == c.InitCount && epc_mode_register_table[c.Sensor].Count == c.ModeCount);
        CHECK(info.Init == c.Init && epc_mode_register_table[c.Sensor].Table == c.Mode && info.StreamOn == c.On && info.StreamOff == c.Off);
        const std::vector<uint32_t> stream = f.Words(mode[2]);                          // VC, data type, x, y, width, height, bits
        const epc_format& format = epc_format_table[c.Sensor];
        CHECK(stream[0] == 0 && stream[1] == 0x2B && stream[4] == format.Width && stream[5] == format.Height && stream[6] == 10 && format.LineBytes == format.Width * 5 / 4);
        f.Check(init[2], c.Init, c.InitCount);
        f.Check(mode[24], c.Mode, c.ModeCount);
        f.Check(root[83], c.On, 1);
        f.Check(root[85], c.Off, 1);
        printf("%s: all tables equal\n", c.Name);
    }
}

// Every mode against the files, and against the numbers of the model
static void StockModes()
{
    char directory[512] = {};
    size_t size = 0;
    if (getenv_s(&size, directory, "EPI_SENSOR_FILES") != 0 || size == 0) { printf("SKIPPED: modes, EPI_SENSOR_FILES is not set\n"); return; }
    static const struct { const char* Name; int Sensor; } files[] = {{"qtech_imx471_front", 0}, {"truly_imx471_front", 0}, {"qtech_imx766_wide", 1}, {"qtech_s5kjn1_uw", 2}};
    for (const auto& file : files) {
        std::ifstream in(std::string(directory) + "\\com.qti.sensormodule.abra_" + file.Name + ".bin", std::ios::binary);
        CHECK(in);
        ModuleFile f;
        f.B.assign(std::istreambuf_iterator<char>(in), {});
        const std::vector<uint32_t> modes = f.Words(f.Key("resolutionData")), root = f.Words(1);
        int seen = 0;
        for (uint32_t p = 0; p < EPC_PROFILE_COUNT; ++p) {
            const epc_mode_info& m = epc_mode_table[p];
            const epc_format& format = epc_format_table[p];
            const epc_mode_registers& r = epc_mode_register_table[p];
            if (static_cast<int>(m.Sensor) != file.Sensor) continue;
            ++seen;
            CHECK(modes.size() >= 49 * (m.Stock + 1));
            const uint32_t* const mode = &modes[49 * m.Stock];
            const std::vector<uint32_t> stream = f.Words(mode[2]);
            CHECK(mode[23] == r.Count && mode[19] == m.Settle && mode[7] == m.PixelClock && mode[16] == (file.Sensor == 1 ? 3u : 4u) && mode[20] == (file.Sensor == 1 ? 1u : 0u));
            CHECK(stream[0] == 0 && stream[1] == 0x2B && stream[4] == format.Width && stream[5] == format.Height && stream[6] == 10 && format.LineBytes * 4 == format.Width * 5);
            f.Check(mode[24], r.Table, r.Count);
            uint32_t held[4] = {};                          // the registers decide, also where the file names other lengths
            const uint32_t at[4] = {0x342, 0x340, 0x34C, 0x34E};
            for (uint32_t i = 0; i < r.Count; ++i)
                for (int k = 0; k < 4; ++k) {
                    if (r.Table[i].Address == at[k]) held[k] = r.Table[i].Bytes == 2 ? r.Table[i].Value : r.Table[i].Value * 256u;
                    if (r.Table[i].Address == at[k] + 1) held[k] += r.Table[i].Value;
                }
            CHECK(held[0] == m.LineLength && held[1] == m.FrameLength && held[2] == format.Width && held[3] == format.Height);
            const bool lengths = mode[3] == m.LineLength && mode[4] == m.FrameLength;
            CHECK(lengths || (file.Sensor == 2 && m.Stock == 1 && mode[3] == 5910 && mode[4] == 3158));
            double fps = 0;
            memcpy(&fps, mode + 10, 8);
            if (file.Sensor == 0 && m.Stock == 0) { CHECK(fps == 24); fps = 30; }       // as measured
            CHECK(m.FrameUs * fps > 999950 && m.FrameUs * fps < 1000050 && m.GapUs < m.FrameUs && m.GapUs * 10 > m.FrameUs * 9);
            if (p >= 3) CHECK(format.ExposureMax == m.FrameLength - root[58] && m.Lines <= format.ExposureMax);
            CHECK(file.Sensor != 1 || mode[7] / 3 * 10ull <= 5700000000ull);                    // the first row of the C-PHY rates is right for all of them
        }
        CHECK(seen == (file.Sensor == 0 ? 3 : file.Sensor == 1 ? 6 : 5));
        printf("%s: %d modes equal\n", file.Name, seen);
    }
}

static void Profiles()
{
    for (uint32_t s = 0; s < 3; ++s) CHECK(epc_profile_of(s, 0) == s && epc_profile_of(s, epc_mode_table[s].Stock + 1) == s && !epc_profile_fast(s));
    CHECK(epc_profile_of(3, 0) == EPC_PROFILE_COUNT && epc_profile_of(0, 4) == EPC_PROFILE_COUNT && epc_profile_of(1, 3) == EPC_PROFILE_COUNT && epc_profile_of(1, 0xFFFFFFFF) == EPC_PROFILE_COUNT);
    uint32_t p = 3;
    for (const ModeModel& m : kModes) {
        const epc_mode_info& i = epc_mode_table[p];
        epc_layout one, ring;
        epc_layout_of(p, 0, &one);
        epc_layout_of(p, 1, &ring);
        CHECK(epc_profile_of(m.Camera, m.Stock + 1) == p && i.LineLength == m.LineLength && i.FrameLength == m.FrameLength && i.Settle == m.Settle && i.FrameUs == m.Period);
        CHECK(epc_raw_pitch(p) == m.Pitch && epc_format_table[p].Width == m.Width && epc_format_table[p].Height == m.Lines && (epc_profile_fast(p) != 0) == m.Fast && epc_output_frame(p) == m.Room);
        CHECK(one.Room == m.Room && one.Slots == 1 && one.Size == 0x20000 + m.Room + 0x210000 && ring.Slots == 4 && ring.Stride == m.Room + 0x20000 && ring.Size == one.Size + 3 * ring.Stride);
        CHECK(m.Pitch * m.Lines <= m.Room && m.Room - m.Pitch * m.Lines < 0x10000);
        const uint32_t sensor = static_cast<uint32_t>(m.Camera), path = EPC_RING_PATH;
        const epc_capture_request single = {0, path, 0, 0, sensor, 0, 0, 0, m.Stock + 1}, stream = {0, path | EPC_CAPTURE_RING, 0, 0, sensor, 0, 8, 0, m.Stock + 1};
        const bool full = m.Width > 8000;
        CHECK(epc_capture_request_ok(&single) && (epc_capture_request_ok(&stream) != 0) == !full && (ring.Size > 160u << 20) == full);
        for (uint32_t flag : {EPC_CAPTURE_SMMU, EPC_CAPTURE_TBU, EPC_CAPTURE_TBU_CLKS, EPC_CAPTURE_IFE0}) {
            epc_capture_request less = single;
            less.Flags &= ~flag;
            CHECK(!epc_capture_request_ok(&less));
        }
        for (uint32_t flag : {EPC_CAPTURE_DRY, EPC_CAPTURE_ARM, EPC_CAPTURE_AXI400}) {
            epc_capture_request more = single;
            more.Flags |= flag;
            CHECK((epc_capture_request_ok(&more) != 0) == (flag == EPC_CAPTURE_AXI400 && m.Fast));
        }
        epc_capture_request longest = single;
        longest.Flags |= EPC_CAPTURE_EXPOSURE;
        longest.Exposure = epc_format_table[p].ExposureMax;
        CHECK(epc_capture_request_ok(&longest));
        ++longest.Exposure;
        CHECK(!epc_capture_request_ok(&longest));
        ++p;
    }
    CHECK(p == EPC_PROFILE_COUNT);
}

// Each mode up to frames at the VFE, with its own clocks and settle count, and everything back
static void ModeReceivers()
{
    for (const ModeModel& m : kModes) {
        Soc s;
        s.Phone();
        s.Use(m);
        const Before before(s);
        const auto r = RxCheck(s, m.Camera, m.Stock + 1);
        if (r->Result.Status != EPC_OK) printf("status %u at 0x%X = 0x%X\n", r->Result.Status, r->Result.Address, r->Result.Value);
        if (r->Teardown.Status || r->RdiEof < 3 || r->VfeSof < 2) printf("mode %d/%u: teardown %u at 0x%X = 0x%X, %u ends, %u starts\n", m.Camera, m.Stock, r->Teardown.Status, r->Teardown.Address, r->Teardown.Value, r->RdiEof, r->VfeSof);
        CHECK(r->Result.Status == EPC_OK && r->Teardown.Status == EPC_OK && r->RdiEof >= 3 && r->VfeSof >= 2 && r->Measure[0] == (m.Lines << 16 | m.Width / 4 * 5));
        CHECK(r->Mode[0] == m.LineLength && r->Mode[1] == m.FrameLength && r->Mode[2] == m.Width && r->Mode[3] == m.Lines);
        uint32_t settles = 0;
        for (const Access& w : s.PhyWrites)
            for (uint32_t lane : {0x008u, 0x708u, 0x208u, 0x408u, 0x608u, 0x10Cu, 0x30Cu, 0x50Cu})
                if (w.Address == lane) { CHECK(w.Value == m.Settle); ++settles; }
        CHECK(settles == (m.Camera == 1 ? 3u : 5u) && s.SensorWrites.size() == s.Cam().InitWrites + m.Writes + 2);
        before.CheckRestored(s);
    }
}

static void Packets()
{
    uint32_t w[EPC_CCI_WRITE_WORDS];
    CHECK(epc_cci_pack_write(0x1A, epc_imx471_stream_on, w) == 6);
    CHECK(w[0] == 0x1A1 && w[1] == 6 && w[2] == 0x01000149 && w[3] == 0x00000003 && w[4] == 7 && w[5] == 0x308);
    CHECK(epc_cci_pack_write(0x1A, epc_imx471_stream_off, w) == 5 && w[2] == 0x00000139 && w[3] == 7 && w[4] == 0x308);
    const epc_sensor_register r = {0xABCD, 0xEF, 1, 0};
    CHECK(epc_cci_pack_write(0x10, &r, w) == 5 && w[0] == 0x101 && w[2] == 0xEFCDAB39);
    // Two values behind one address
    CHECK(epc_s5kjn1_init[1].Address == 0 && epc_s5kjn1_init[1].Bytes == 4 && epc_cci_pack_write(0x2D, &epc_s5kjn1_init[1], w) == 6);
    CHECK(w[0] == 0x2D1 && w[1] == 6 && w[2] == 0x00000069 && w[3] == 0x00E13803 && w[4] == 7 && w[5] == 0x308);
    CHECK(epc_s5kjn1_init[8].Address == 0x6F12 && epc_cci_pack_write(0x2D, &epc_s5kjn1_init[8], w) == 6 && w[2] == 0x01126F69 && w[3] == 0x00177000);
    CHECK(epc_s5kjn1_init[4].Address == 0x6010 && epc_s5kjn1_init[4].DelayUs == 5000 && epc_s5kjn1_init[5].Address == 0x6226 && epc_s5kjn1_init[5].DelayUs == 10000);
    // Spot checks that do not come from the generator
    CHECK(epc_imx471_init[0].Address == 0x0136 && epc_imx471_init[0].Value == 0x13 && epc_imx471_init[53].Address == 0xB048 && epc_imx471_mode1[57].Address == 0x3F15);
    CHECK(epc_imx471_stream_on[0].Value == 0x0103 && epc_imx471_stream_on[0].Bytes == 2 && epc_imx471_stream_off[0].Value == 0 && epc_imx471_stream_off[0].Bytes == 1);
}

static void Allowed()
{
    const uint32_t cci = 0x0AC4A000, vfe = 0x0ACC4000;
    for (int mode = 0; mode < EPC_MODE_ARM + 1; ++mode) {
        const epc_mode m = static_cast<epc_mode>(mode);
        const bool rx = mode >= EPC_MODE_RECEIVER && mode != EPC_MODE_TBU, dry = mode == EPC_MODE_DRY, arm = mode == EPC_MODE_ARM, capture = mode == EPC_MODE_CAPTURE || arm;
        CHECK((epc_may_write(m, 0, 0, cci + 0x310) != 0) == rx && (epc_may_write(m, 0, 0, cci + 0x300) != 0) == rx && !epc_may_write(m, 0, 0, cci + 0x510));
        CHECK((epc_may_write(m, 0, 0, 0x0ACE0814) != 0) == rx && (epc_may_write(m, 0, 0, vfe + 0x4208) != 0) == rx && (epc_may_write(m, 0, 0, vfe + 0x18) != 0) == rx);
        CHECK((epc_may_write(m, 0, 0, 0x0AD0C01C) != 0) == rx && (epc_may_write(m, 0, 0, 0x0AD0C124) != 0) == rx && (epc_may_write(m, 0, 0, 0x00126010) != 0) == rx);
        CHECK((epc_may_write(m, 0, 0, 0x088E7080) != 0) == rx && !epc_may_write(m, 0, 0, 0x088E7084));
        for (uint32_t o = 0x2000; o < 0x4000; o += 4) if (!capture && !dry) CHECK(!epc_may_write(m, 0, 0x3FF, vfe + o));     // no write master outside of a capture
        CHECK((epc_may_write(m, 0, 0, vfe + 0x2214) != 0) == capture && (epc_may_write(m, 0, 0, vfe + 0x2208) != 0) == capture && (epc_may_write(m, 0, 0x7F, vfe + 0x2258) != 0) == capture);
        CHECK((epc_may_write(m, 0, 0, vfe + 0x221C) != 0) == (capture || dry));
        for (uint32_t a : {0x0017D050u, 0x0017D058u}) CHECK((epc_may_write(m, 0, EPC_CAPTURE_TBU, a) != 0) == (capture || dry || mode == EPC_MODE_TBU) && (epc_may_write(m, 0, 0x3F7, a) != 0) == (mode == EPC_MODE_TBU));
        for (uint32_t a : {0x0017D018u, 0x0017D01Cu, 0x0017D02Cu}) CHECK((epc_may_write(m, 0, 0x80, a) != 0) == (capture || dry) && !epc_may_write(m, 0, 0x37F, a));
        for (uint32_t a : {0x0017D014u, 0x0017D028u, 0x0017D068u, 0x0010903Cu, 0x00109040u, 0x0010916Cu, 0x00126018u, 0x0012600Cu}) CHECK(!epc_may_write(m, 0, 0x3FF, a));
        CHECK((epc_may_write(m, 0, 0x3FF, vfe + 0x4AC) != 0) == (rx && !arm));
        for (uint32_t a : {0x0017D054u, 0x0017D078u, 0x151DA210u}) CHECK(!epc_may_write(m, 0, 0x3FF, a));
        CHECK((epc_may_write(m, 0, EPC_CAPTURE_IFE0, 0x0AD0A004) != 0) == (capture || dry) && !epc_may_write(m, 0, 0x6F, 0x0AD0A004));
        CHECK((epc_may_write(m, 0, EPC_CAPTURE_CGC, vfe + 0x3C) != 0) == (capture || dry) && !epc_may_write(m, 0, 0x5F, vfe + 0x3C));
        CHECK(!epc_may_write(m, 0, 0, vfe + 0x226C) && !epc_may_write(m, 0, 0, vfe + 0x2308) && !epc_may_write(m, 0, 0, vfe + 0x2008));
        CHECK(!epc_may_write(m, 0, 0, 0x0AC9F000 + 0x3630) && (epc_may_write(m, 0, EPC_CAPTURE_QOS, 0x0AC9F000 + 0x3630) != 0) == (capture || dry) && !epc_may_write(m, 0, EPC_CAPTURE_QOS, 0x0AC9F000 + 0x4808));
        CHECK(!epc_may_write(m, 0, 0, 0x15000000) && !epc_may_write(m, 0, 0, 0x15093000));
        // Each camera: its own PHY with its timer, its own master. Everything else is shared, or closed.
        const uint32_t phys[3] = {0x0ACE0000, 0x0ACE6000, 0x0ACE4000}, timers[3] = {0x0AD0E0C4, 0x0AD0E134, 0x0AD0E10C}, rates[3] = {0x0AD0E0AC, 0x0AD0E11C, 0x0AD0E0F4}, queues[3] = {0x0AC4A310, 0x0AC4B510, 0x0AC4B310};
        for (uint32_t s = 0; s < 3; ++s) {
            for (uint32_t k = 0; k < 3; ++k) {
                for (uint32_t a : {phys[k] + 0x814, phys[k] + 0x85C, timers[k], timers[k] + 4, rates[k], rates[k] + 4, queues[k], queues[k] - 0x10}) CHECK((epc_may_write(m, s, 0, a) != 0) == (rx && s == k));
            }
            CHECK((epc_may_write(m, s, 0, 0x0AD0C01C) != 0) == rx && (epc_may_write(m, s, 0, vfe + 0x2214) != 0) == capture && !epc_may_write(m, s, 0, 0x0ACE2814) && !epc_may_write(m, s, 0, 0x0AD0E0EC));
        }
        CHECK((epc_may_write(m, 1, 0, 0x0ACE6144) != 0) == rx && !epc_may_write(m, 2, 0, 0x0ACE4144) && !epc_may_write(m, 1, 0, 0x0ACE6030) && (epc_may_write(m, 2, 0, 0x0ACE4030) != 0) == rx);
        if (rx) CHECK(!epc_may_write(m, 3, 0, 0x0AD0C01C) && !epc_may_write(m, 3, 0, 0x0ACE0814) && !epc_may_write(m, 2, 0x3FF, 0x0F147000) && !epc_may_write(m, 2, 0x3FF, 0x0F147004));      // never GPIO71
    }
}

static const uint32_t kPhy[][2] = {
    // reset
    {0x814, 0}, {0x818, 0}, {0x81C, 0}, {0x800, 1}, {0x800, 0},
    // common
    {0x814, 0xD5}, {0x818, 1}, {0x81C, 2}, {0x800, 3}, {0x800, 2},
};
static void PhySequence(const Soc& s)
{
    size_t at = 0;
    const auto next = [&](uint32_t offset, uint32_t value) {
        CHECK(at < s.PhyWrites.size());
        if (s.PhyWrites[at].Address != offset || s.PhyWrites[at].Value != value) printf("PHY %zu: 0x%X = 0x%X instead of 0x%X = 0x%X\n", at, s.PhyWrites[at].Address, s.PhyWrites[at].Value, offset, value);
        CHECK(s.PhyWrites[at].Address == offset && s.PhyWrites[at].Value == value);
        ++at;
    };
    for (const auto& w : kPhy) next(w[0], w[1]);
    CHECK(s.PhyWrites[1].Time - s.PhyWrites[0].Time >= 5 && s.PhyWrites[4].Time - s.PhyWrites[3].Time >= 1 && s.PhyWrites[9].Time - s.PhyWrites[8].Time >= 1);
    // Lane rows: analog block, settings block. The second row is the clock lane.
    const struct { uint32_t Low, High; bool Clock; } lanes[5] = {{0x000, 0x900, false}, {0x700, 0xC80, true}, {0x200, 0xA00, false}, {0x400, 0xB00, false}, {0x600, 0xC00, false}};
    for (const auto& l : lanes) {
        next(l.Low + 0x30, 0); next(l.High, 5); next(l.High + 8, 0x10); next(l.High + 4, 0); next(l.High + 4, 7);
        next(l.Low + 4, 0x0C); next(l.Low + 0x2C, 1); next(l.Low + 0x34, 7); next(l.Low + 0x10, 2); next(l.Low + 0x1C, 8); next(l.Low + 0x3C, 0xB8);
        next(l.Low + 8, 0x15);                              // settle count 21
        next(l.Low, l.Clock ? 0x80 : 0x8D);
        if (l.Clock) next(l.Low + 0x0C, 0xA5);
        next(l.Low + 0x38, l.Clock ? 0x1F : 0xFE); next(l.Low + 0x14, 0x80);
        if (l.Clock) next(l.Low + 0x28, 4);
        next(0x800, 2); next(0x884, 1);
    }
    const uint32_t irq[11] = {0xFF, 0xFF, 0xFB, 0xFF, 0x7F, 0xFF, 0xFF, 0xEF, 0xFF, 0xFF, 0xFF};
    for (uint32_t i = 0; i < 11; ++i) next(0x82C + 4 * i, irq[i]);
    for (uint32_t i = 0; i < 11; ++i) next(0x858 + 4 * i, 0xFF);
    next(0x828, 1);
    const size_t n = s.PhyWrites.size();                    // switched off again at the end
    for (size_t i = 0; i < 5; ++i) CHECK(s.PhyWrites[n - 5 + i].Address == kPhy[i][0] && s.PhyWrites[n - 5 + i].Value == kPhy[i][1]);
}

static void ReceiverCheck()
{
    for (int variant = 0; variant < 3; ++variant) {
        Soc s;
        s.Phone();
        if (variant == 1) s.Refgen = 0x10000;
        if (variant == 2) s.FailBranch = 0xC0D0;            // the ICP clock has no source: only shown
        const Before before(s);
        const auto r = RxCheck(s);
        CHECK(r->Result.Status == EPC_OK && r->Teardown.Status == EPC_OK && r->Version == 0x01000100 && r->Capture == 0);
        CHECK(r->RdiSof >= 3 && r->RdiEof >= 3 && r->VfeSof >= 2 && r->FramesDone == 0 && r->DmaArmed == 0 && r->BusIrq[1] == 0 && s.Written == 0);
        CHECK(r->Measure[0] == (1728u << 16 | 2880) && r->RdiMisr[0] != 0 && r->RxPackets >= 5190 && r->PhyIrq[0] == 1 && (r->RxIrq & 0xFF) == 0xFF);
        CHECK(r->FirstRdiSofUs >= 12000 && r->FirstRdiSofUs < 13000 && r->FirstRdiEofUs - r->FirstRdiSofUs >= 32000 && r->FirstVfeSofUs == r->FirstRdiSofUs);
        CHECK(r->VfeVersion == 0x10060000 && r->BusVersion == 0x20060000 && r->CsidVersion == 0x10070000 && r->Sensor.Id == 0x0471);
        CHECK(r->Mode[0] == 2560 && r->Mode[1] == 1790 && r->Mode[2] == 2304 && r->Mode[3] == 1728);
        CHECK(r->Halted && r->VfeResetDone && r->CsidResetDone && r->Quiet && r->GateBefore.Allowed && r->GateAfter.Allowed && r->GateBefore.Bank.Bank == 19);
        CHECK(s.Refgen == 0x10001 && r->RefgenBefore == (variant == 1 ? 0x10000u : 0x10001u) && r->RefgenReady == 0x10001 && s.WritesTo(0x088E7080) == (variant == 1 ? 1u : 0u));
        before.CheckRestored(s);
        CHECK(!s.Streaming && s.WritesIn(0x0ACC6000, 0x0ACC8000) == 0 && s.WritesIn(0x0AC9F000, 0x0ACAF000) == 0 && s.WritesIn(0x15000000, 0xFFFFFFFF) == 0);
        // Sensor: init, mode, on, off; nothing else
        CHECK(s.SensorWrites.size() == 54 + 58 + 2 && Same(s.SensorWrites, 0, epc_imx471_init, 54) && Same(s.SensorWrites, 54, epc_imx471_mode1, 58));
        CHECK(Same(s.SensorWrites, 112, epc_imx471_stream_on, 1) && Same(s.SensorWrites, 113, epc_imx471_stream_off, 1));
        PhySequence(s);
        // Register update, then resume, then the sensor.
        size_t update = 0, resume = 0, vfeReset = 0;
        for (size_t i = 0; i < s.Writes.size(); ++i) {
            if (s.Writes[i].Address == 0x0ACC44AC && update == 0) update = i;
            if (s.Writes[i].Address == 0x0ACC8208 && s.Writes[i].Value == 1) resume = i;
            if (s.Writes[i].Address == 0x0ACC4018 && vfeReset == 0) vfeReset = i;
        }
        CHECK(vfeReset != 0 && update > vfeReset && resume > update);
        CHECK(s.WritesTo(0x00126010) == 2 && s.WritesTo(0x0012601C) == 2);
    }
    Soc off;                                                // even with everything off before, and with translation at the SMMU
    off.Smmu[0x93000] = 1;
    const auto r = RxCheck(off);
    CHECK(r->Result.Status == EPC_OK && !r->GateBefore.Allowed);
}

// ---------------------------------------------------------------------------------------
// The two rear cameras
// ---------------------------------------------------------------------------------------
// As the specification prints the tables of camera.ko (section 5), +n: wait afterwards.
static const char* const kCommon3 = "814=2A 818=01 81C=52 800=03+1 800=0E";
static const char* const kTrios[3] = {
    "990=00 994=00 998=00 990=08 994=08 998=1A 98C=AF+1 15C=46 168=A0 104=06 10C=1A 108=00 114=20 150=00 188=00 18C=7F 190=7F 118=3E 11C=41 120=41 124=7F 128=00 12C=00 160=02 1CC=41 1DC=50 984=20 988=05 980=60 9AC=35 9B0=01 800=0E 884=01",
    "A90=00 A94=00 A98=00 A90=08 A94=08 A98=1A A8C=AF+1 35C=46 368=A0 304=06 30C=1A 308=00 314=20 350=00 388=00 38C=7F 390=7F 318=3E 31C=41 320=41 324=7F 328=00 32C=00 360=02 3CC=41 3DC=50 A84=20 A88=05 A80=60 AAC=35 AB0=01 800=0E 884=01",
    "B90=00 B94=00 B98=00 B90=08 B94=08 B98=1A B8C=AF+1 55C=46 568=A0 504=06 50C=1A 508=00 514=20 550=00 588=00 58C=7F 590=7F 518=3E 51C=41 520=41 524=7F 528=00 52C=00 560=02 5CC=41 5DC=50 B84=20 B88=05 B80=60 BAC=35 BB0=01 800=0E 884=01"};
static const char* const kRate = "144=32 164=0B 16C=25 344=32 364=0B 36C=25 544=32 564=0B 56C=25";
static const char* const kIrq = "82C=FF 830=FF 834=FB 838=FF 83C=7F 840=FF 844=FF 848=EF 84C=FF 850=FF 854=FF";

static size_t Follow(const std::vector<Access>& writes, size_t at, const char* text)
{
    while (*text != 0) {
        char* end = nullptr;
        const uint32_t offset = strtoul(text, &end, 16), value = strtoul(end + 1, &end, 16), wait = *end == '+' ? strtoul(end + 1, &end, 10) : 0;
        if (at >= writes.size() || writes[at].Address != offset || writes[at].Value != value) printf("PHY %zu: expected 0x%X = 0x%X\n", at, offset, value);
        CHECK(at < writes.size() && writes[at].Address == offset && writes[at].Value == value);
        if (wait != 0) CHECK(writes[at + 1].Time - writes[at].Time >= wait);
        else CHECK(at + 1 == writes.size() || writes[at + 1].Time - writes[at].Time < 100);            // the marker of the settle count is no wait
        ++at;
        text = *end == ' ' ? end + 1 : end;
    }
    return at;
}

static void RearCameras()
{
    const uint32_t lanes[5] = {0x008, 0x708, 0x208, 0x408, 0x608};
    for (uint32_t sensor : {1u, 2u}) {
        const CameraModel& c = kCameras[sensor];
        Soc s;
        s.Phone();
        const Before before(s);
        const uint64_t start = s.Now;
        const auto r = RxCheck(s, sensor);
        if (r->Result.Status != EPC_OK) printf("status %u at 0x%X = 0x%X\n", r->Result.Status, r->Result.Address, r->Result.Value);
        CHECK(r->Result.Status == EPC_OK && r->Teardown.Status == EPC_OK && r->Camera == sensor && r->RdiEof >= 3 && r->VfeSof >= 2 && r->Measure[0] == (c.Lines << 16 | c.LineBytes));
        CHECK(r->Sensor.Id == (sensor == 1 ? 0x0766u : 0x38E1u) && r->Mode[0] == (sensor == 1 ? 26448u : 4784u) && r->Mode[1] == (sensor == 1 ? 2128u : 4152u));
        CHECK(r->Mode[2] == (sensor == 1 ? 2048u : 2032u) && r->Mode[3] == (sensor == 1 ? 1152u : 1536u));
        CHECK(r->Trace.Count > 865 / 2 && r->Trace.Count <= EPC_TRACE_MAX && s.Now - start < 3000000);                    // the whole trace fits
        before.CheckRestored(s);
        // Sensor: init, mode, on, off, in this order, with the waits
        const epc_sensor_register* const init = sensor == 1 ? epc_imx766_init : epc_s5kjn1_init;
        const epc_sensor_register* const mode = sensor == 1 ? epc_imx766_mode3 : epc_s5kjn1_mode4;
        CHECK(s.SensorWrites.size() == c.InitWrites + c.ModeWrites + 2);
        for (uint32_t i = 0; i < c.InitWrites + c.ModeWrites; ++i) {
            const epc_sensor_register& want = i < c.InitWrites ? init[i] : mode[i - c.InitWrites];
            const SensorWrite& got = s.SensorWrites[i];
            CHECK(got.Address == want.Address && got.Bytes == want.Bytes && got.Value == (want.Bytes == 4 ? static_cast<uint32_t>(want.Value) << 16 | want.Second : want.Value));
            CHECK(s.SensorTimes[i + 1] - s.SensorTimes[i] >= want.DelayUs);
        }
        if (sensor == 2) CHECK(s.SensorWrites[1].Value == 0x000338E1 && s.SensorWrites[8].Address == 0x6F12 && s.SensorWrites[8].Value == 0x01007017 && s.SensorTimes[5] - s.SensorTimes[4] >= 5400 && s.SensorTimes[6] - s.SensorTimes[5] >= 10400);
        CHECK(s.SensorWrites[c.InitWrites + c.ModeWrites].Value == 0x0103 && s.SensorWrites.back().Value == 0);
        CHECK(s.Cci[0].Starts == 0 && s.WritesIn(0x0AC4A000, 0x0AC4B000) == 0 && s.WritesIn(0x0F147000, 0x0F148000) == 0);          // not the other controller, not GPIO71
        if (sensor == 1) {
            size_t at = Follow(s.PhyWrites, 5, kCommon3);
            for (const char* trio : kTrios) at = Follow(s.PhyWrites, at, trio);
            at = Follow(s.PhyWrites, at, kRate);
            CHECK(at == 5 + 5 + 99 + 9);
            (void)Follow(s.PhyWrites, at, kIrq);
        } else {
            CHECK(s.PhyWrites[5].Value == 0xD5 && s.PhyWrites.size() > 97);
            int settles = 0;
            for (const Access& w : s.PhyWrites) for (uint32_t lane : lanes) if (w.Address == lane) { CHECK(w.Value == 0x1B); ++settles; }
            CHECK(settles == 5);
        }
        for (const Access& w : s.Writes) if (w.Address == 0x0ACC8100 && w.Value != 0) CHECK(w.Value == (sensor == 1 ? 0x01302102u : 0x00232103u));
        CHECK(s.WritesTo(0x0AD0E0C4) == 0 && s.WritesTo(0x0AD0E0C8) == 0 && s.WritesTo(0x0AD00000 + c.PhyClock) == 2 && s.WritesTo(0x0AD00000 + c.TimerClock) == 2);
    }

    struct Case { uint32_t Sensor; void (*Break)(Soc&); uint32_t Status, Address; };
    const Case cases[] = {
        {1, [](Soc& s) { s.NackWriteAt = 800; }, EPC_CCI_NACK, 0x0AC4BC0C}, {2, [](Soc& s) { s.NackWriteAt = 9; }, EPC_CCI_NACK, 0x0AC4BC0C},
        {1, [](Soc& s) { s.IgnoreSensor = 0x034F; }, EPC_SENSOR_SETUP, 0x034E}, {2, [](Soc& s) { s.IgnoreSensor = 0x0342; }, EPC_SENSOR_SETUP, 0x0342},
        {1, [](Soc& s) { s.FailPhyLink = true; }, EPC_RX_NO_SOF, 0x0ACC8020}, {2, [](Soc& s) { s.FailBranch = 0xE110; }, EPC_BRANCH_TIMEOUT, 0x0AD0E110},
        {1, [](Soc& s) { s.FailBranch = 0xE134; }, EPC_BRANCH_TIMEOUT, 0x0AD0E134}, {1, [](Soc& s) { s.Ids[1] = 0x0767; }, EPC_ID_MISMATCH, 0x0AC4B218},
    };
    for (const Case& c : cases) {
        Soc s;
        s.Phone();
        c.Break(s);
        const Before before(s);
        const auto r = RxCheck(s, c.Sensor);
        if (r->Result.Status != c.Status || r->Result.Address != c.Address) printf("status %u at 0x%X\n", r->Result.Status, r->Result.Address);
        CHECK(r->Result.Status == c.Status && r->Result.Address == c.Address && r->Teardown.Status == EPC_OK && !s.Streaming && !s.SensorAlive(static_cast<int>(c.Sensor)));
        before.CheckRestored(s);
    }
    Soc other;                                              // the clocks of another PHY do not matter
    other.Phone();
    other.FailBranch = 0xE0C8;
    CHECK(RxCheck(other, 2)->Result.Status == EPC_OK);
    Soc none;
    epc_core core;
    static epc_smmu scratch;
    static epc_receiver_report out;
    out = {};
    const epc_io io = IoOf(none);
    epc_run_receiver_check(&core, &io, 3, 0, &scratch, &out);
    CHECK(out.Result.Status == EPC_BAD_REQUEST);
    out = {};
    epc_run_receiver_check(&core, &io, 0, 4, &scratch, &out);
    CHECK(out.Result.Status == EPC_BAD_REQUEST && none.Reads == 0);
}

static void RearCaptures()
{
    static FrameBuffer buffer;
    struct Case { uint32_t Sensor, Stride; bool Fill; uint32_t End; };
    const Case cases[] = {{1, 0, true, 2949120}, {2, 0, true, 3901440}, {2, 2544, true, 3907584}, {2, 2544, false, 3907584}, {2, 2560, true, 3932160}, {2, 2560, false, 3932144}};
    for (const Case& c : cases) {
        const CameraModel& m = kCameras[c.Sensor];
        Soc s;
        s.Phone();
        s.Stride = c.Stride;
        s.FillWritten = c.Fill;
        s.MapBank(true);
        const Before before(s);
        const auto r = Capture(s, buffer, {1, EPC_CAPTURE_TBU | EPC_CAPTURE_SMMU, 0, 0, c.Sensor});
        if (r->Result.Status != EPC_OK) printf("status %u at 0x%X = 0x%X\n", r->Result.Status, r->Result.Address, r->Result.Value);
        CHECK(r->Result.Status == EPC_OK && r->Teardown.Status == EPC_OK && r->FrameValid && r->Camera == c.Sensor && r->Frame.WrittenEnd == c.End && r->FramesDone == 2 && r->Frame.HeaderChanged == 16);
        const uint32_t stride = c.Stride != 0 ? c.Stride : m.LineBytes;
        for (uint32_t i = 0; i < m.Lines * m.LineBytes; i += 7) CHECK(buffer.Bytes()[0x20000 + i / m.LineBytes * stride + i % m.LineBytes] == Soc::FrameByte(2, i));
        before.CheckRestored(s);
    }
    for (uint32_t sensor : {1u, 2u}) {
        Soc shorter;                                        // the last line is missing
        shorter.Phone();
        shorter.Underrun = kCameras[sensor].LineBytes;
        CHECK(Capture(shorter, buffer, {0, EPC_CAPTURE_TBU, 0, 0, sensor})->Result.Status == EPC_FRAME_EMPTY);
        Soc arm;
        arm.Phone();
        CHECK(Capture(arm, buffer, {0, EPC_CAPTURE_TBU | EPC_CAPTURE_ARM, 0, 0, sensor})->Result.Status == EPC_OK);
        Soc s;                                              // longest exposure, highest gain, and never the pin of the actuator
        s.Phone();
        const epc_capture_request top = {0, EPC_CAPTURE_TBU | EPC_CAPTURE_EXPOSURE | EPC_CAPTURE_GAIN, sensor == 1 ? 0x840u : 0x1030u, sensor == 1 ? 0x3C0u : 0x200u, sensor};
        CHECK(Capture(s, buffer, top)->Result.Status == EPC_OK && s.WritesIn(0x0F147000, 0x0F148000) == 0);
        const size_t at = kCameras[sensor].InitWrites + kCameras[sensor].ModeWrites;
        CHECK(s.SensorWrites[at].Address == 0x0202 && s.SensorWrites[at].Value == top.Exposure && s.SensorWrites[at + 1].Address == 0x0204 && s.SensorWrites[at + 1].Value == top.Gain);
        epc_capture_request bad = top;
        ++bad.Exposure;
        CHECK(!epc_capture_request_ok(&bad));
        bad = top;
        ++bad.Gain;
        CHECK(epc_capture_request_ok(&top) && !epc_capture_request_ok(&bad));
    }
    const epc_capture_request low = {0, EPC_CAPTURE_GAIN, 0, 0x1F, 2}, least = {0, EPC_CAPTURE_GAIN, 0, 0x20, 2}, unknown = {0, 0, 0, 0, 3};
    CHECK(!epc_capture_request_ok(&low) && epc_capture_request_ok(&least) && !epc_capture_request_ok(&unknown));
}

static void ReceiverFaults()
{
    struct Case { void (*Break)(Soc&); uint32_t Status, Address; bool Streamed; };
    const Case cases[] = {
        {[](Soc& s) { s.FailPhyLink = true; }, EPC_RX_NO_SOF, 0x0ACC8020, true},
        {[](Soc& s) { s.LostEnd = true; }, EPC_RX_NO_EOF, 0x0ACC8030, true},
        {[](Soc& s) { s.NoMeasure = true; }, EPC_RX_NO_DATA, 0x0ACC8278, true},
        {[](Soc& s) { s.FailVfe = true; }, EPC_RX_NO_VFE, 0x0ACC406C, true},
        {[](Soc& s) { s.FailVfeReset = true; }, EPC_RECEIVER_RESET, 0x0ACC406C, false},
        {[](Soc& s) { s.FailCsidReset = true; }, EPC_RECEIVER_RESET, 0x0ACC8070, false},
        {[](Soc& s) { s.VfeVersion = 0; }, EPC_BLOCK_SILENT, 0x0ACC4000, false},
        {[](Soc& s) { s.CsidVersion = 0xFFFFFFFF; }, EPC_BLOCK_SILENT, 0x0ACC8000, false},
        {[](Soc& s) { s.IgnoreSensor = 0x0341; }, EPC_SENSOR_SETUP, 0x0340, false},
        {[](Soc& s) { s.IgnoreSensor = 0x034F; }, EPC_SENSOR_SETUP, 0x034E, false},
        {[](Soc& s) { s.NackWriteAt = 60; }, EPC_CCI_NACK, 0x0AC4AC0C, false},
        {[](Soc& s) { s.NackWriteAt = 113; }, EPC_CCI_NACK, 0x0AC4AC0C, true},
        {[](Soc& s) { s.Ids[0] = 0x0472; }, EPC_ID_MISMATCH, 0x0AC4A118, false},
        {[](Soc& s) { s.FailBranch = 0xC01C; }, EPC_BRANCH_TIMEOUT, 0x0AD0C01C, false},
        {[](Soc& s) { s.FailBranch = 0xE0C4; }, EPC_BRANCH_TIMEOUT, 0x0AD0E0C4, false},
        {[](Soc& s) { s.IgnoreGcc = 0x10; }, EPC_POWER_PREREQ_FAILED, 0x00126010, false},
        {[](Soc& s) { s.Tlmm[20 * 0x1000] = 0x885; }, EPC_PIN_BUSY, 0x0F114000, false},
    };
    for (const Case& c : cases) {
        Soc s;
        s.Phone();
        c.Break(s);
        const Before before(s);
        const uint64_t start = s.Now;
        const auto r = RxCheck(s);
        if (r->Result.Status != c.Status || r->Result.Address != c.Address) printf("status %u at 0x%X\n", r->Result.Status, r->Result.Address);
        CHECK(r->Result.Status == c.Status && r->Result.Address == c.Address && (r->Streamed != 0) == c.Streamed && s.Now - start < 1500000);
        CHECK(!s.Streaming && !s.SensorAlive(0));
        before.CheckRestored(s);
        if (c.Streamed) CHECK(s.SensorWrites.back().Address == 0x0100 && s.SensorWrites.back().Value == 0);
        else for (const SensorWrite& w : s.SensorWrites) CHECK(w.Address != 0x0100);
        if (c.Status == EPC_RX_NO_SOF) CHECK(s.Now - start >= 400000);
    }
}

static void CaptureFrames()
{
    static FrameBuffer buffer;
    for (uint32_t skip : {0u, 2u, 10u}) {
        Soc s;
        s.Phone();
        const Before before(s);
        const auto r = Capture(s, buffer, {skip, EPC_CAPTURE_TBU, 0, 0});
        if (r->Result.Status != EPC_OK) printf("status %u at 0x%X = 0x%X\n", r->Result.Status, r->Result.Address, r->Result.Value);
        CHECK(r->Result.Status == EPC_OK && r->Teardown.Status == EPC_OK && r->FramesDone == skip + 1 && s.Written == skip + 1 && r->FrameValid && r->Quiet && r->DmaArmed);
        CHECK(r->FrameAddress == 0x9C020000 && r->HeaderAddress == 0x9C000000 && r->Frame.HeaderChanged == 16 && r->Frame.HeaderFirst == 0 && r->Frame.HeaderLast == 15 && r->Frame.HeadBad == 0 && r->Frame.TailBad == 0 && r->Frame.FirstBad == 0xFFFFFFFF && r->Frame.WrittenEnd == 4976640 && r->Frame.UntouchedWords == 0 && !r->Frame.Constant);
        // The last frame, whole
        for (uint32_t i = 0; i < 4976640; ++i) if (buffer.Bytes()[0x20000 + i] != Soc::FrameByte(skip + 1, i)) { CHECK(!"frame"); }
        CHECK(buffer.Bytes()[0x20000 + 4976640] == 0x5A && buffer.Bytes()[0x1FFFF] == 0xA5 && buffer.Bytes()[0x10000] == 0xA5 && buffer.Bytes()[0x520000] == 0xA5 && buffer.Bytes()[EPC_BUFFER_SIZE - 1] == 0xA5);
        CHECK((r->VfeIrq0 & 0x200) != 0 && r->BusIrq[1] == 1 && r->GateAfter.Allowed && r->LastDoneUs >= r->FirstDoneUs);
        before.CheckRestored(s);
        CHECK(s.WritesIn(0x0AC9F000, 0x0ACAF000) == 0 && s.WritesTo(0x0ACC6214) == skip + 1 && s.WritesTo(0x0ACC44AC) == skip + 1);
        // Write master off before the reset, both before the sensor clocks go; the halt was ordered while the last frame ran.
        size_t off = 0, reset = 0, clock = 0;
        for (size_t i = 0; i < s.Writes.size(); ++i) {
            if (s.Writes[i].Address == 0x0ACC6208 && s.Writes[i].Value == 0) off = i;
            if (s.Writes[i].Address == 0x0ACC4018) reset = i;
            if (s.Writes[i].Address == 0x0AD0C01C) clock = i;
        }
        CHECK(off != 0 && reset > off && clock > reset);
    }
}

static void Overrides()
{
    static FrameBuffer buffer;
    Soc s;
    s.Phone();
    const Before before(s);
    const auto r = Capture(s, buffer, {0, EPC_CAPTURE_EXPOSURE | EPC_CAPTURE_GAIN | EPC_CAPTURE_QOS | EPC_CAPTURE_TBU, 0x123, 0x3C0});
    CHECK(r->Result.Status == EPC_OK && s.SensorWrites.size() == 112 + 4);
    CHECK(s.SensorWrites[112].Address == 0x0202 && s.SensorWrites[112].Value == 0x0123 && s.SensorWrites[112].Bytes == 2);
    CHECK(s.SensorWrites[113].Address == 0x0204 && s.SensorWrites[113].Value == 0x03C0 && s.SensorWrites[113].Bytes == 2 && s.SensorWrites[114].Value == 0x0103);
    CHECK(s.WritesIn(0x0AC9F000, 0x0ACAF000) == 10);
    const uint32_t qos[][2] = {{0x3630, 0x55554433}, {0x3634, 0x66666666}, {0x3638, 0x1030}, {0x3640, 0xFFFFFF00}, {0x3648, 0xF}};
    size_t k = 0;
    for (const Access& w : s.Writes) if (w.Address >= 0x0AC9F000 && w.Address < 0x0ACA7000 && k < 5) { CHECK(w.Address == 0x0AC9F000 + qos[k][0] && w.Value == qos[k][1]); ++k; }
    before.CheckRestored(s);                                // the old values are back

    const epc_capture_request bad[] = {{11, 0, 0, 0}, {0, 0x400, 0, 0}, {0, 0x240, 0, 0}, {0, 1, 0, 0}, {0, 1, 0x6ED, 0}, {0, 2, 0, 0x3C1}};
    for (const auto& b : bad) {
        Soc n;
        CHECK(!epc_capture_request_ok(&b) && Capture(n, buffer, b)->Result.Status == EPC_BAD_REQUEST && n.Reads == 0 && n.Writes.empty());
    }
    const epc_capture_request good[] = {{10, 1, 0x6EC, 0}, {0, 2, 0, 0x3C0}, {0, 2, 0, 0}, {0, 1, 1, 0}, {0, 0, 0xFFFF, 0xFFFF}};
    for (const auto& g : good) CHECK(epc_capture_request_ok(&g));
}

// No DMA unless the SMMU passes everything unchanged.
static void Gate()
{
    static FrameBuffer buffer;
    void (*const breaks[])(Soc&) = {
        [](Soc& s) { s.Smmu[0x93000] |= 1; },               // stage 1 on
        [](Soc& s) { s.Smmu[0x104C] = 0; },                 // another type of bank
        [](Soc& s) { s.Smmu[0x104C] = 0x30000; },
        [](Soc& s) { s.Smmu[0x48] = 2; },                   // a global fault is pending
        [](Soc& s) { s.Smmu[0xC4C] = 0x20013; },            // streams fault
        [](Soc& s) { s.Smmu[0x84C] = 0; },                  // no mapping
    };
    for (const auto& change : breaks) {
        Soc s;
        s.Phone();
        change(s);
        buffer.Words[0] = 77;
        const auto r = Capture(s, buffer);
        CHECK(r->Result.Status == EPC_DMA_BLOCKED && r->DmaArmed == 0 && r->Quiet && !r->FrameValid && s.Writes.empty() && buffer.Words[0] == 77);

        Soc late;                                           // changes while the sensor is being set up
        late.Phone();
        AllowReceiver(late, true);
        epc_io io = IoOf(late);
        static Soc* soc;
        static void (*now)(Soc&);
        soc = &late;
        now = change;
        io.Write = [](void* c, uint32_t a, uint32_t v) { static_cast<Soc*>(c)->Write32(a, v); if (a == 0x0ACE0814 && v == 0xD5) now(*soc); };
        const Before before(late);
        epc_core core;
        static epc_smmu scratch;
        static epc_receiver_report out;
        out = {};
        const epc_dma dma = {buffer.Bytes(), FrameBuffer::kPhysical};
        late.VotesAllowed = true;
        const epc_capture_request request = {0, EPC_CAPTURE_TBU, 0, 0};
        epc_run_capture(&core, &io, &request, &dma, &scratch, &out);
        CHECK(out.Result.Status == EPC_DMA_BLOCKED && out.DmaArmed == 0 && out.Streamed == 0 && late.WritesTo(0x0ACC6214) == 0 && out.Teardown.Status == EPC_OK);
        for (const Access& w : late.Writes) if (w.Address == 0x0ACC6208) CHECK(w.Value == 0);
        before.CheckRestored(late);
    }
    for (uint32_t physical : {0x9C000800u, 0xFFFFF000u, 0xFF600000u}) {                 // not on a page, or too close to 4 GiB
        Soc s;
        epc_core core;
        static epc_smmu scratch;
        static epc_receiver_report out;
        out = {};
        const epc_io io = IoOf(s);
        const epc_dma dma = {buffer.Bytes(), physical};
        const epc_capture_request request = {0, 0, 0, 0};
        epc_run_capture(&core, &io, &request, &dma, &scratch, &out);
        CHECK(out.Result.Status == EPC_BUFFER_BAD && out.Quiet && s.Reads == 0);
    }
}

static void CaptureFaults()
{
    static FrameBuffer buffer;
    struct Case { void (*Break)(Soc&); uint32_t Status; bool Valid; };
    const Case cases[] = {
        {[](Soc& s) { s.NoDone = true; }, EPC_DMA_TIMEOUT, false},
        {[](Soc& s) { s.FailPhyLink = true; }, EPC_RX_NO_SOF, false},
        {[](Soc& s) { s.LostEnd = true; }, EPC_RX_NO_EOF, false},
        {[](Soc& s) { s.Overrun = 300000; }, EPC_GUARD_BROKEN, false},       // beyond the room behind the frame
        {[](Soc& s) { s.Overrun = 4976640; }, EPC_GUARD_BROKEN, false},      // two frames in one: still inside of the buffer
        {[](Soc& s) { s.Underrun = 2880; }, EPC_FRAME_EMPTY, false},
        {[](Soc& s) { s.Constant = true; }, EPC_FRAME_EMPTY, false},
        {[](Soc& s) { s.VfeError = 8; }, EPC_DMA_ERROR, false},
        {[](Soc& s) { s.BusError = 0x800; }, EPC_DMA_ERROR, false},
    };
    for (const Case& c : cases) {
        Soc s;
        s.Phone();
        c.Break(s);
        const Before before(s);
        const auto r = Capture(s, buffer, {1, EPC_CAPTURE_TBU, 0, 0});
        if (r->Result.Status != c.Status) printf("status %u at 0x%X instead of %u\n", r->Result.Status, r->Result.Address, c.Status);
        CHECK(r->Result.Status == c.Status && r->Teardown.Status == EPC_OK && r->Quiet && (r->FrameValid != 0) == c.Valid && !s.Streaming);
        before.CheckRestored(s);
        if (c.Status == EPC_GUARD_BROKEN) CHECK(r->Frame.TailBad != 0 && r->Frame.HeadBad == 0 && r->Frame.FirstBad == 0x520000);
    }
    for (uint32_t at : {0x10000u, 0x1FFF0u}) {              // the 16 bytes of 1.0.0.5, but in the guard
        Soc s;
        s.Phone();
        s.HeaderBytes = 0;
        s.StrayAt = at;
        const auto r = Capture(s, buffer, {0, EPC_CAPTURE_TBU, 0, 0});
        CHECK(r->Result.Status == EPC_GUARD_BROKEN && r->Result.Address == at && r->Result.Value == 16 && !r->FrameValid && r->Frame.HeaderChanged == 0 && r->Frame.LastBad == at + 15);
        for (uint32_t i = 0; i < 16; ++i) CHECK(r->Frame.BadBytes[i] == 0x10 + i);
    }
    Soc fault;                                              // the SMMU reports a fault during the DMA
    fault.Phone();
    fault.OnFrame = [&] { fault.Smmu[0x93058] |= 2; };
    CHECK(Capture(fault, buffer)->Result.Status == EPC_DMA_ERROR);
    Soc global;
    global.Phone();
    global.OnFrame = [&] { global.Smmu[0x48] |= 2; };
    CHECK(Capture(global, buffer)->Result.Status == EPC_DMA_ERROR);
    Soc old;                                                // a fault of long ago is not ours
    old.Phone();
    old.Smmu[0x93058] |= 2;
    CHECK(Capture(old, buffer)->Result.Status == EPC_OK);

    Soc late;                                               // the write master reports a little after the end of the frame
    late.Phone();
    late.DoneDelay = 700;
    const auto w = Capture(late, buffer);
    CHECK(w->Result.Status == EPC_OK && w->FramesDone == 3 && late.Written == 3 && w->LastDoneUs >= w->FirstDoneUs + 66000);
    Soc later;                                              // long after the halt
    later.Phone();
    later.DoneDelay = 3500;
    const auto q = Capture(later, buffer, {0, EPC_CAPTURE_TBU, 0, 0});
    CHECK(q->Result.Status == EPC_OK && q->FramesDone == 1 && q->FrameValid);
    Soc stubborn;                                           // does not halt at the end of a frame: resets do it
    stubborn.Phone();
    stubborn.NoHalt = true;
    const auto r = Capture(stubborn, buffer);
    CHECK(r->Result.Status == EPC_DMA_TIMEOUT && !r->Halted && r->VfeResetDone && r->CsidResetDone && r->Quiet);
    Soc loud;                                               // no proof that the hardware has stopped
    loud.Phone();
    loud.FailVfeResetLater = true;
    const auto l = Capture(loud, buffer);
    CHECK(l->Teardown.Status == EPC_RECEIVER_RESET && !l->VfeResetDone && !l->Quiet && !l->FrameValid && l->DmaArmed && l->Preserved);
    // The way to memory stays as it is; only the sensor is off.
    CHECK(loud.TbuOn(0x50) && loud.TbuOn(0x58) && loud.BranchOn(0xC01C) && loud.BranchOn(0xC140) && loud.Pll0Out() && loud.GccOn(4) && loud.FabricGood() && !loud.SensorAlive(0));
}

// Power for the translation units
static void Tbu()
{
    static FrameBuffer buffer;
    for (int hf1 = 0; hf1 < 2; ++hf1) {                     // one of them off, not asked for: refused before anything is touched
        Soc s;
        s.Phone();
        s.Votes[hf1 ? 0x50 : 0x58] &= ~1u;
        const auto r = Capture(s, buffer, {0, 0, 0, 0});
        CHECK(r->Result.Status == EPC_TBU_OFF && r->Result.Address == (hf1 ? 0x0017D058u : 0x0017D050u) && s.Writes.empty() && !r->DmaArmed && r->Quiet);
    }
    Soc on;                                                 // on already: nothing to do, not one write to a vote
    on.Phone();
    on.Votes[0x50] &= ~1u;
    on.Votes[0x58] &= ~1u;
    auto r = Capture(on, buffer, {0, 0, 0, 0});
    CHECK(r->Result.Status == EPC_OK && on.WritesIn(0x0017D000, 0x0017E000) == 0 && r->FrameValid);

    Soc s;
    s.Phone();
    const Before before(s);
    r = Capture(s, buffer, {0, EPC_CAPTURE_TBU | EPC_CAPTURE_IFE0 | EPC_CAPTURE_CGC, 0, 0});
    CHECK(r->Result.Status == EPC_OK && r->Teardown.Status == EPC_OK && r->FrameValid && !r->Preserved);
    CHECK(r->TbuBefore[0] == 0x0022F001 && r->TbuReady[0] == 0x8022F000 && r->TbuAfter[0] == 0x0022F001 && r->TbuBefore[1] == 0x0022F001 && r->TbuReady[1] == 0x8022F000 && r->TbuAfter[1] == 0x0022F001);
    CHECK(r->Ife0Before == 0x0022F001 && r->Ife0Ready == 0x8022F000 && s.WritesTo(0x0AD0A004) == 2 && s.WritesTo(0x0ACC403C) == 2 && s.WritesIn(0x0017D000, 0x0017E000) == 4);
    before.CheckRestored(s);
    size_t tbuOn = 0, tbuOff = 0, address = 0, reset = 0, cgc = 0, firstReset = 0;
    for (size_t i = 0; i < s.Writes.size(); ++i) {
        const Access& w = s.Writes[i];
        if (w.Address == 0x0017D058 && (w.Value & 1) == 0) tbuOn = i;
        if (w.Address == 0x0017D058 && (w.Value & 1) != 0) tbuOff = i;
        if (w.Address == 0x0ACC6214 && address == 0) address = i;
        if (w.Address == 0x0ACC4018) { reset = i; if (firstReset == 0) firstReset = i; }
        if (w.Address == 0x0ACC403C && w.Value == 3) cgc = i;
    }
    CHECK(tbuOn != 0 && address > tbuOn && tbuOff > reset && reset > address && cgc > firstReset && cgc < address);

    struct Case { void (*Break)(Soc&); uint32_t Status, Address; };
    const Case cases[] = {
        {[](Soc& x) { x.FailVote = 0x50; }, EPC_POWER_PREREQ_FAILED, 0x0017D050},
        {[](Soc& x) { x.FailVote = 0x58; }, EPC_POWER_PREREQ_FAILED, 0x0017D058},
        {[](Soc& x) { x.IgnoreVote = 0x58; }, EPC_POWER_PREREQ_FAILED, 0x0017D058},
        {[](Soc& x) { x.FailIfe0 = true; }, EPC_POWER_PREREQ_FAILED, 0x0AD0A004},
    };
    for (const Case& c : cases) {
        Soc x;
        x.Phone();
        c.Break(x);
        const Before clean(x);
        const auto f = Capture(x, buffer, {0, EPC_CAPTURE_TBU | EPC_CAPTURE_IFE0, 0, 0});
        CHECK(f->Result.Status == c.Status && f->Result.Address == c.Address && !f->DmaArmed && f->Teardown.Status == EPC_OK);
        clean.CheckRestored(x);
    }
    Soc lost;                                               // the power goes away while the sensor is being set up
    lost.Phone();
    lost.Votes[0x50] &= ~1u;
    lost.Votes[0x58] &= ~1u;
    AllowReceiver(lost, true);
    epc_io io = IoOf(lost);
    io.Write = [](void* c, uint32_t a, uint32_t v) { static_cast<Soc*>(c)->Write32(a, v); if (a == 0x0ACE0814 && v == 0xD5) static_cast<Soc*>(c)->FailVote = 0x58; };
    epc_core core;
    static epc_smmu scratch;
    static epc_receiver_report out;
    out = {};
    const epc_dma dma = {buffer.Bytes(), FrameBuffer::kPhysical};
    const epc_capture_request request = {0, 0, 0, 0};
    epc_run_capture(&core, &io, &request, &dma, &scratch, &out);
    CHECK(out.Result.Status == EPC_TBU_OFF && !out.DmaArmed && lost.WritesTo(0x0ACC6214) == 0 && out.Teardown.Status == EPC_OK);
}

static void TbuCheckCommand()
{
    Soc s;
    s.Phone();
    const Before before(s);
    auto r = TbuCheck(s);
    CHECK(r->Version == 0x01000100 && r->Result.Status == EPC_OK && r->Teardown.Status == EPC_OK && r->Owned == 0x3000000);
    CHECK(r->Before[0] == 0x0022F001 && r->Ready[0] == 0x8022F000 && r->Ready[1] == 0x8022F000 && r->After[1] == 0x0022F001 && r->Ready[2] == 0x0022F001 && r->Ready[3] == 0x8022F000);
    CHECK(s.Writes.size() == 4 && s.WritesTo(0x0017D050) == 2 && s.WritesTo(0x0017D058) == 2);          // nothing else at all
    before.CheckRestored(s);
    Soc on;
    on.Votes[0x50] &= ~1u;
    r = TbuCheck(on);
    CHECK(r->Result.Status == EPC_OK && r->Owned == 0x2000000 && on.WritesTo(0x0017D050) == 0 && (on.Votes[0x50] & 1) == 0);
    Soc shared;                                             // somebody else keeps it on: our vote is added and taken back
    shared.VoteOthers = 0x50;
    r = TbuCheck(shared);
    CHECK(r->Result.Status == EPC_OK && r->Teardown.Status == EPC_OK && r->Before[0] == 0x8022F001 && r->After[0] == 0x8022F001 && shared.WritesTo(0x0017D050) == 2);
    Soc hardware;                                           // under hardware control: hands off
    hardware.Votes[0x50] |= 2;
    CHECK(TbuCheck(hardware)->Result.Status == EPC_POWER_PREREQ_FAILED && hardware.Writes.empty());
    Soc dead;
    dead.Votes[0x50] = 0xFFFFFFFF;
    dead.VoteOthers = 0x50;
    CHECK(TbuCheck(dead)->Result.Status == EPC_BLOCK_SILENT && dead.Writes.empty());
    Soc fail;
    fail.FailVote = 0x58;
    const Before clean(fail);
    const uint64_t start = fail.Now;
    r = TbuCheck(fail);
    CHECK(r->Result.Status == EPC_POWER_PREREQ_FAILED && r->Result.Address == 0x0017D058 && r->Teardown.Status == EPC_OK && fail.Now - start >= 500 && fail.Now - start < 5000);
    clean.CheckRestored(fail);
    Soc stuck;                                              // the vote cannot be taken back
    epc_io io = IoOf(stuck);
    stuck.VotesAllowed = true;
    io.Write = [](void* c, uint32_t a, uint32_t v) { static_cast<Soc*>(c)->Write32(a, v); static_cast<Soc*>(c)->IgnoreVote = 0x50; };
    epc_core core;
    epc_tbu_report out = {};
    epc_run_tbu_check(&core, &io, &out);
    CHECK(out.Teardown.Status == EPC_TEARDOWN_FAILED && out.Teardown.Address == 0x0017D050);
    Soc cancelled;
    cancelled.CancelAt = 1;
    CHECK(TbuCheck(cancelled)->Result.Status == EPC_CANCELLED && cancelled.Writes.empty());
}

// Votes for the clocks of the translation units
static void MmuClocks()
{
    static FrameBuffer buffer;
    const uint32_t clocks[] = {0x0017D018, 0x0017D01C, 0x0017D02C};
    Soc s;
    s.Phone();
    s.NeedMmuClks = true;
    const Before before(s);
    auto r = Capture(s, buffer, {0, EPC_CAPTURE_TBU | EPC_CAPTURE_TBU_CLKS, 0, 0});
    CHECK(r->Result.Status == EPC_OK && r->Teardown.Status == EPC_OK && r->FrameValid);
    for (int i = 0; i < 3; ++i) CHECK(s.WritesTo(clocks[i]) == 2);
    const uint32_t plain[] = {0x200, 0x300, 0x500};
    for (int i = 0; i < 3; ++i) CHECK(r->MmuClkBefore[i] == (0x80000000 | plain[i]) && r->MmuClkReady[i] == (plain[i] | 1) && r->MmuClkAfter[i] == (0x80000000 | plain[i]));
    before.CheckRestored(s);
    size_t on = 0, off = 0, address = 0, reset = 0, power = 0, powerOff = 0;
    for (size_t i = 0; i < s.Writes.size(); ++i) {
        const Access& w = s.Writes[i];
        if (w.Address == 0x0017D02C && (w.Value & 1) != 0) on = i;
        if (w.Address == 0x0017D02C && (w.Value & 1) == 0) off = i;
        if (w.Address == 0x0017D050) (((w.Value & 1) == 0) ? power : powerOff) = i;
        if (w.Address == 0x0ACC6214) address = i;
        if (w.Address == 0x0ACC4018) reset = i;
    }
    CHECK(power != 0 && on > power && address > on && reset > address && off > reset && powerOff > off);

    Soc shared;                                             // one vote is there already: it is not ours, before and after
    shared.Phone();
    shared.MmuClk[0x1C] |= 1;
    const Before keep(shared);
    CHECK(Capture(shared, buffer, {0, EPC_CAPTURE_TBU | EPC_CAPTURE_TBU_CLKS, 0, 0})->Result.Status == EPC_OK && shared.WritesTo(0x0017D01C) == 0 && shared.WritesTo(0x0017D018) == 2);
    keep.CheckRestored(shared);
    Soc none;                                               // not asked for: only looked at
    none.Phone();
    r = Capture(none, buffer, {0, EPC_CAPTURE_TBU, 0, 0});
    CHECK(r->Result.Status == EPC_OK && r->MmuClkReady[0] == 0x80000200 && none.WritesTo(0x0017D018) == 0);
    Soc dry;
    dry.Phone();
    r = Capture(dry, buffer, {0, EPC_CAPTURE_DRY | EPC_CAPTURE_TBU | EPC_CAPTURE_TBU_CLKS, 0, 0});
    CHECK(r->Result.Status == EPC_OK && r->MmuClkReady[2] == 0x501 && dry.WritesTo(0x0017D02C) == 2);
    for (uint32_t o : {0x18u, 0x1Cu, 0x2Cu}) {              // a vote without effect
        Soc x;
        x.Phone();
        x.FailMmuClk = o;
        const Before clean(x);
        r = Capture(x, buffer, {0, EPC_CAPTURE_TBU | EPC_CAPTURE_TBU_CLKS, 0, 0});
        CHECK(r->Result.Status == EPC_MMU_CLOCK_OFF && r->Result.Address == 0x0017D000 + o && !r->DmaArmed && r->Teardown.Status == EPC_OK);
        clean.CheckRestored(x);
        CHECK(Capture(x, buffer, {0, EPC_CAPTURE_DRY | EPC_CAPTURE_TBU | EPC_CAPTURE_TBU_CLKS, 0, 0})->Result.Status == EPC_MMU_CLOCK_OFF);
    }
    Soc silent;
    silent.Phone();
    silent.MmuClk[0x18] = 0xFFFFFFFF;
    r = Capture(silent, buffer, {0, EPC_CAPTURE_TBU | EPC_CAPTURE_TBU_CLKS, 0, 0});
    CHECK(r->Result.Status == EPC_BLOCK_SILENT && r->Result.Address == 0x0017D018 && silent.WritesTo(0x0017D018) == 0);
    Soc loud;                                               // no proof of the stop: every vote stays
    loud.Phone();
    loud.FailVfeResetLater = true;
    CHECK(!Capture(loud, buffer, {0, EPC_CAPTURE_TBU | EPC_CAPTURE_TBU_CLKS, 0, 0})->Quiet);
    CHECK(loud.MmuClkOn(0x18) && loud.MmuClkOn(0x1C) && loud.MmuClkOn(0x2C) && loud.TbuOn(0x50));
    Soc lost;                                               // the clock stops between the vote and the DMA
    lost.Phone();
    AllowReceiver(lost, true);
    lost.VotesAllowed = lost.MmuClksAllowed = true;
    epc_io io = IoOf(lost);
    io.Write = [](void* c, uint32_t a, uint32_t v) { static_cast<Soc*>(c)->Write32(a, v); if (a == 0x0ACC6250) static_cast<Soc*>(c)->FailMmuClk = 0x2C; };
    epc_core core;
    static epc_smmu scratch;
    static epc_receiver_report out;
    out = {};
    const epc_dma dma = {buffer.Bytes(), FrameBuffer::kPhysical, 0};
    const epc_capture_request request = {0, EPC_CAPTURE_TBU | EPC_CAPTURE_TBU_CLKS, 0, 0};
    epc_run_capture(&core, &io, &request, &dma, &scratch, &out);
    CHECK(out.Result.Status == EPC_MMU_CLOCK_OFF && out.Result.Address == 0x0017D02C && !out.DmaArmed);
}

// The write master is started, and nothing is sent to it.
static void Armed()
{
    static FrameBuffer buffer;
    for (uint32_t flags : {uint32_t{EPC_CAPTURE_TBU}, EPC_CAPTURE_TBU | EPC_CAPTURE_TBU_CLKS | EPC_CAPTURE_IFE0 | EPC_CAPTURE_SMMU}) {
        Soc s;
        s.Phone();
        if ((flags & EPC_CAPTURE_SMMU) != 0) s.MapBank(true);
        const Before before(s);
        const auto r = Capture(s, buffer, {0, EPC_CAPTURE_ARM | flags, 0, 0});
        CHECK(r->Result.Status == EPC_OK && r->Teardown.Status == EPC_OK && r->DmaArmed && r->Quiet && !r->FrameValid && !r->Streamed && r->FramesDone == 0 && r->RdiSof == 0 && s.Written == 0);
        CHECK(r->Frame.HeadBad == 0 && r->Frame.TailBad == 0 && r->Frame.WrittenEnd == 0 && r->GateArmed.Allowed && r->GateArmed.Bank.Bank == 19 && r->Halted && r->VfeResetDone);
        size_t address = 0, length = 0, start = 0, stop = 0, reset = 0;
        for (size_t i = 0; i < s.Writes.size(); ++i) {
            const Access& w = s.Writes[i];
            if (w.Address == 0x0ACC6214) { CHECK(w.Value == 0x9C020000); address = i; }
            if (w.Address == 0x0ACC620C) CHECK(w.Value == 0x9C000000);
            if (w.Address == 0x0ACC6258) { CHECK(w.Value == 0x4BF000); length = i; }
            if (w.Address == 0x0ACC6208) { (w.Value == 3 ? start : stop) = i; CHECK(w.Value == 3 || w.Value == 0); }
            if (w.Address == 0x0ACC4018) reset = i;
            CHECK(w.Address != 0x0ACC44AC && !(w.Address == 0x0ACC8208 && w.Value == 1));
        }
        CHECK(address != 0 && length > address && start > length && stop > start && reset > stop && s.Writes[stop].Time - s.Writes[start].Time >= 10000);       // watched, then drained
        for (const SensorWrite& w : s.SensorWrites) CHECK(w.Address != 0x0100 || w.Value == 0);
        before.CheckRestored(s);
    }
    struct Case { void (*Break)(Soc&); uint32_t Status; bool Armed; };
    const Case cases[] = {
        {[](Soc& s) { s.ArmBusError = 0x800; }, EPC_DMA_ERROR, true},
        {[](Soc& s) { s.Smmu[0x93000] |= 1; }, EPC_DMA_BLOCKED, false},                // for a physical address the bank must not translate
        {[](Soc& s) { s.FailVote = 0x50; }, EPC_POWER_PREREQ_FAILED, false},
    };
    for (const Case& c : cases) {
        Soc s;
        s.Phone();
        c.Break(s);
        const auto r = Capture(s, buffer, {0, EPC_CAPTURE_ARM | EPC_CAPTURE_TBU, 0, 0});
        CHECK(r->Result.Status == c.Status && (r->DmaArmed != 0) == c.Armed && r->Quiet && r->Teardown.Status == EPC_OK);
    }
    Soc off;                                                // no power and not asked for
    off.Phone();
    CHECK(Capture(off, buffer, {0, EPC_CAPTURE_ARM, 0, 0})->Result.Status == EPC_TBU_OFF && off.Writes.empty());
    Soc loud;
    loud.Phone();
    loud.FailVfeResetLater = true;
    const auto l = Capture(loud, buffer, {0, EPC_CAPTURE_ARM | EPC_CAPTURE_TBU, 0, 0});
    CHECK(!l->Quiet && l->Preserved && loud.TbuOn(0x50));

    // A fault shows up, somebody writes to the buffer, or a frame is reported although nothing was sent, right after the start.
    static void (*happens)(Soc&);
    struct Late { void (*What)(Soc&); uint32_t Status; };
    const Late late[] = {
        {[](Soc& s) { s.Smmu[0x48] = 2; }, EPC_DMA_BLOCKED}, {[](Soc& s) { s.Smmu[0x93058] |= 2; }, EPC_DMA_ERROR}, {[](Soc& s) { s.DmaHost[0x20000 + 5] = 0; }, EPC_GUARD_BROKEN}, {[](Soc& s) { s.DmaHost[3] = 0; }, EPC_GUARD_BROKEN},
        {[](Soc& s) { s.Vfe[0x2060] |= 1; }, EPC_DMA_ERROR}, {[](Soc& s) { s.Vfe[0x70] |= 8; }, EPC_DMA_ERROR}, {[](Soc& s) { s.Vfe[0x2064] |= 0x40; }, EPC_DMA_ERROR},
    };
    for (const Late& c : late) {
        Soc s;
        s.Phone();
        AllowReceiver(s, true);
        s.VotesAllowed = s.ArmOnly = true;
        s.DmaHost = buffer.Bytes();
        s.DmaPhysical = FrameBuffer::kPhysical;
        s.DmaSize = EPC_BUFFER_SIZE;
        happens = c.What;
        epc_io io = IoOf(s);
        io.Write = [](void* x, uint32_t a, uint32_t v) { static_cast<Soc*>(x)->Write32(a, v); if (a == 0x0ACC6208 && v == 3) happens(*static_cast<Soc*>(x)); };
        epc_core core;
        static epc_smmu scratch;
        static epc_receiver_report out;
        out = {};
        const epc_dma dma = {buffer.Bytes(), FrameBuffer::kPhysical, 0};
        const epc_capture_request request = {0, EPC_CAPTURE_ARM | EPC_CAPTURE_TBU, 0, 0};
        epc_run_capture(&core, &io, &request, &dma, &scratch, &out);
        if (out.Result.Status != c.Status) printf("status %u instead of %u\n", out.Result.Status, c.Status);
        CHECK(out.Result.Status == c.Status && out.Quiet && !out.FrameValid);
    }
    // The core cannot open the input in this mode, whatever it tries.
    Soc s;
    const epc_io io = IoOf(s);
    epc_core core = {};
    core.Io = io;
    core.Mode = EPC_MODE_ARM;
    epc_write(&core, 0x0ACC8208, 1);
    CHECK(s.Writes.empty() && core.Refused == 0x0ACC8208);
}

// The buffer is mapped: the address is only good if the bank translates.
static void Translated()
{
    static FrameBuffer buffer;
    const uint32_t flags = EPC_CAPTURE_TBU | EPC_CAPTURE_SMMU;
    Soc s;
    s.Phone();
    s.MapBank(true);
    const Before before(s);
    auto r = Capture(s, buffer, {0, flags, 0, 0});
    CHECK(r->Result.Status == EPC_OK && r->Teardown.Status == EPC_OK && r->FrameValid && r->FrameAddress == 0x9C020000 && r->GateBefore.Allowed && r->GateBefore.Bank.Stage == EPC_STAGE1_ACTIVE);
    CHECK(r->GateBefore.Bank.Ttbr0Low == 0x7654000 && r->GateBefore.Bank.Ttbr0High == 0x00140000 && r->GateAfter.Allowed);
    before.CheckRestored(s);
    // Patterns out before anything else, data in after the last write to a register.
    CHECK(s.Syncs.size() == 2 && s.Syncs[0].Address == 0 && s.Syncs[0].Value == 0 && s.Syncs[1].Address == 1 && s.Syncs[1].Value == s.Writes.size());

    void (*const breaks[])(Soc&) = {
        [](Soc& x) { x.MapBank(false); },                   // the bank does not translate: this address would be a wild one
        [](Soc& x) { x.Smmu[0x93020] = 0; },                // no table; the ASID above it does not count
        [](Soc& x) { x.Smmu[0x48] = 2; },
        [](Soc& x) { x.Smmu[0x104C] = 0x30000; },
        [](Soc& x) { x.Smmu[0xC4C] = 0x12; x.Smmu[0x1048] = 0x10000; x.Smmu[0x92000] = 1; x.Smmu[0x92020] = 0x5000; },         // another bank
    };
    for (const auto& change : breaks) {
        Soc x;
        x.Phone();
        x.MapBank(true);
        change(x);
        r = Capture(x, buffer, {0, flags, 0, 0});
        CHECK(r->Result.Status == EPC_DMA_BLOCKED && !r->DmaArmed && x.Writes.empty());
    }
    Soc high;                                               // a table above 4 GiB
    high.Phone();
    high.MapBank(true);
    high.Smmu[0x93020] = 0;
    high.Smmu[0x93024] = 0x00140001;
    CHECK(Capture(high, buffer, {0, flags, 0, 0})->Result.Status == EPC_OK);
    for (uint32_t translated : {0u, 1u}) {                  // address and request do not belong together
        Soc x;
        epc_core core;
        static epc_smmu scratch;
        static epc_receiver_report out;
        out = {};
        const epc_io io = IoOf(x);
        const epc_dma dma = {buffer.Bytes(), FrameBuffer::kPhysical, translated};
        const epc_capture_request request = {0, translated ? 0u : EPC_CAPTURE_SMMU, 0, 0};
        epc_run_capture(&core, &io, &request, &dma, &scratch, &out);
        CHECK(out.Result.Status == EPC_BUFFER_BAD && x.Reads == 0);
    }
    Soc fault;                                              // what the bank knows about a fault is in the report
    fault.Phone();
    fault.MapBank(true);
    fault.OnFrame = [&] { fault.Smmu[0x93058] |= 2; fault.Smmu[0x93060] = 0x1234; fault.Smmu[0x93064] = 5; fault.Smmu[0x93068] = 0x11; fault.Smmu[0x144C] = 0x820; };
    r = Capture(fault, buffer, {0, flags, 0, 0});
    const epc_bank_state& b = r->GateAfter.Bank;
    CHECK(r->Result.Status == EPC_DMA_ERROR && b.Fsr == 0x402 && b.FarLow == 0x1234 && b.FarHigh == 5 && b.Fsynr0 == 0x11 && b.Cbfrsynra == 0x820 && r->GateBefore.Bank.FarLow == 0);

    epc_bank_state bank;
    const epc_io io = IoOf(s);
    CHECK(!epc_read_bank(&io, 61, &bank) && epc_read_bank(&io, 60, &bank) && bank.Bank == 60);
    s.Smmu[0x20] = 0xFFFFFFFF;
    CHECK(!epc_read_bank(&io, 19, &bank));
}

// Everything but the DMA
static void DryRun()
{
    static FrameBuffer buffer;
    for (uint32_t flags : {0u, 0x3Cu}) {
        Soc s;
        s.Phone();
        const Before before(s);
        const auto r = Capture(s, buffer, {0, EPC_CAPTURE_DRY | flags, 0, 0});
        CHECK(r->Result.Status == EPC_OK && r->Teardown.Status == EPC_OK && !r->DmaArmed && !r->FrameValid && r->Quiet && r->FramesDone == 0 && s.Written == 0 && r->RdiEof >= 3 && r->VfeSof >= 2);
        CHECK(r->Frame.HeadBad == 0 && r->Frame.TailBad == 0 && r->Frame.WrittenEnd == 0 && r->Frame.UntouchedWords == 622080);
        for (uint32_t o : {0x2214u, 0x2208u, 0x2258u}) CHECK(s.WritesTo(0x0ACC4000 + o) == 0);
        // Every other register of the write master that a capture writes
        for (uint32_t o : {0x2080u, 0x200Cu, 0x211Cu, 0x2084u, 0x2044u, 0x2048u, 0x204Cu, 0x225Cu, 0x221Cu, 0x2220u, 0x2224u, 0x2228u, 0x220Cu, 0x2210u, 0x2218u, 0x2248u, 0x224Cu, 0x2250u, 0x2254u})
            CHECK(s.WritesTo(0x0ACC4000 + o) == 1);
        CHECK((s.WritesIn(0x0017D000, 0x0017E000) == 4) == (flags != 0) && r->TbuBefore[0] == 0x0022F001 && r->TbuReady[0] == (flags ? 0x8022F000u : 0x0022F001u));
        before.CheckRestored(s);
    }
    Soc blocked;                                            // harmless, so it runs in any state of the SMMU
    blocked.Phone();
    blocked.Smmu[0x93000] |= 1;
    CHECK(Capture(blocked, buffer, {0, EPC_CAPTURE_DRY, 0, 0})->Result.Status == EPC_OK);
    Soc link;
    link.Phone();
    link.FailPhyLink = true;
    CHECK(Capture(link, buffer, {0, EPC_CAPTURE_DRY, 0, 0})->Result.Status == EPC_RX_NO_SOF);
    for (uint32_t at : {0x20000u + 77, 0x10020u, 0x20u, 0x600000u}) {                             // somebody writes into the buffer
        Soc s;
        s.Phone();
        static Soc* soc;
        static uint32_t where;
        soc = &s;
        where = at;
        AllowReceiver(s, true);
        epc_io io = IoOf(s);
        io.Write = [](void* c, uint32_t a, uint32_t v) { static_cast<Soc*>(c)->Write32(a, v); if (a == 0x0ACC44AC) buffer.Bytes()[where] = 0; };
        epc_core core;
        static epc_smmu scratch;
        static epc_receiver_report out;
        out = {};
        const epc_dma dma = {buffer.Bytes(), FrameBuffer::kPhysical};
        const epc_capture_request request = {0, EPC_CAPTURE_DRY, 0, 0};
        epc_run_capture(&core, &io, &request, &dma, &scratch, &out);
        CHECK(out.Result.Status == EPC_GUARD_BROKEN);
    }
}

// One frame, although its start and its end are only noticed together: the thread was away.
static void LateLook()
{
    static FrameBuffer buffer;
    Soc s;
    s.Phone();
    AllowReceiver(s, true);
    s.VotesAllowed = true;
    s.DmaHost = buffer.Bytes();
    s.DmaPhysical = FrameBuffer::kPhysical;
    s.DmaSize = EPC_BUFFER_SIZE;
    epc_io io = IoOf(s);
    static bool away;
    away = false;
    io.DelayUs = [](void* c, uint32_t us) {
        Soc* x = static_cast<Soc*>(c);
        x->Advance(us);
        if (x->Streaming && !away) { away = true; x->Advance(45000); }                  // first frame over, second not begun
    };
    epc_core core;
    static epc_smmu scratch;
    static epc_receiver_report out;
    out = {};
    const epc_dma dma = {buffer.Bytes(), FrameBuffer::kPhysical};
    const epc_capture_request request = {0, EPC_CAPTURE_TBU, 0, 0};
    epc_run_capture(&core, &io, &request, &dma, &scratch, &out);
    if (out.Result.Status != EPC_OK || s.Written != 1) printf("status %u at 0x%X = 0x%X, %u done, %u written, %u starts\n", out.Result.Status, out.Result.Address, out.Result.Value, out.FramesDone, s.Written, out.RdiSof);
    CHECK(away && out.Result.Status == EPC_OK && out.FrameValid && out.FramesDone == 1 && s.Written == 1);
    for (uint32_t i = 0; i < 4976640; i += 13) CHECK(buffer.Bytes()[0x20000 + i] == Soc::FrameByte(1, i));
}

static void Buffer()
{
    static FrameBuffer b;
    epc_frame_check c;
    epc_layout layout;
    epc_layout_of(0, 0, &layout);
    CHECK(layout.Size == EPC_BUFFER_SIZE && layout.Room == 0x500000 && layout.Tail == 0x510000);
    epc_buffer_prepare(b.Bytes(), &layout);
    epc_buffer_check(b.Bytes(), &layout, 4976640, &c);
    CHECK(c.HeadBad == 0 && c.TailBad == 0 && c.FirstBad == 0xFFFFFFFF && c.LastBad == 0xFFFFFFFF && c.HeaderChanged == 0 && c.HeaderFirst == 0xFFFFFFFF && c.Header[31] == 0xA5 && c.BadBytes[0] == 0 && c.WrittenEnd == 0 && c.Constant && c.UntouchedWords == 622080);
    const struct { uint32_t At; bool Head; } guards[] = {{0x10000, true}, {0x1FFFF, true}, {0x520000, false}, {EPC_BUFFER_SIZE - 1, false}, {0x530003, false}};
    for (const auto& g : guards) {
        const uint8_t old = b.Bytes()[g.At];
        CHECK(old == 0xA5);
        b.Bytes()[g.At] ^= 1;
        epc_buffer_check(b.Bytes(), &layout, 4976640, &c);
        CHECK(c.HeadBad == (g.Head ? 1u : 0u) && c.TailBad == (g.Head ? 0u : 1u) && c.FirstBad == g.At && c.LastBad == g.At && c.BadBytes[0] == 0xA4 && c.HeaderChanged == 0);
        CHECK(c.BadBytes[1] == (g.At == EPC_BUFFER_SIZE - 1 ? 0 : g.At == 0x1FFFF ? 0x5A : 0xA5));
        b.Bytes()[g.At] = old;
    }
    b.Bytes()[0x10005] = 1;                                 // both guards: the first and the last one
    b.Bytes()[0x530003] = 2;
    b.Bytes()[2] = 3;                                       // the header page is no guard
    b.Bytes()[0xFFFF] = 4;
    epc_buffer_check(b.Bytes(), &layout, 4976640, &c);
    CHECK(c.HeadBad == 1 && c.TailBad == 1 && c.FirstBad == 0x10005 && c.LastBad == 0x530003 && c.BadBytes[0] == 1 && c.HeaderChanged == 2 && c.HeaderFirst == 2 && c.HeaderLast == 0xFFFF && c.Header[2] == 3);
    b.Bytes()[0x10005] = b.Bytes()[0x530003] = b.Bytes()[2] = b.Bytes()[0xFFFF] = 0xA5;
    b.Bytes()[0x20000 + 4976640] = 1;                       // behind the frame, but in its room
    epc_buffer_check(b.Bytes(), &layout, 4976640, &c);
    CHECK(c.HeadBad == 0 && c.TailBad == 0 && c.WrittenEnd == 4976648 && c.UntouchedWords == 622080 && c.Constant);
    b.Bytes()[0x20000 + 100] = 1;
    epc_buffer_check(b.Bytes(), &layout, 4976640, &c);
    CHECK(!c.Constant && c.UntouchedWords == 622079);
}

// Cancelled at every place where the core asks: always the whole way back, and nothing writes afterwards.
static void Cancel()
{
    static FrameBuffer buffer;
    for (int capture = 0; capture < 2; ++capture) {
        Soc whole;
        whole.Phone();
        CHECK((capture ? Capture(whole, buffer, {1, EPC_CAPTURE_TBU, 0, 0}) : RxCheck(whole))->Result.Status == EPC_OK);
        const int calls = whole.CancelCalls;
        CHECK(calls > 130);
        for (int at = 1; at <= calls; at += at > 20 && at < 125 ? 9 : at > 160 ? 83 : 1) {
            Soc s;
            s.Phone();
            s.CancelAt = at;
            const Before before(s);
            const auto r = capture ? Capture(s, buffer, {1, EPC_CAPTURE_TBU, 0, 0}) : RxCheck(s);
            CHECK(r->Result.Status == EPC_CANCELLED && r->Teardown.Status == EPC_OK && r->Quiet && !s.Streaming);
            before.CheckRestored(s);
        }
    }
}

int main(int argc, char**)
{
    if (argc > 1) {                                         // only the tables: a moment instead of a minute
        StockFiles();
        StockModes();
        Profiles();
        printf("rx_test: %d checks\n", g_checks);
        return 0;
    }
    StockFiles();
    StockModes();
    Profiles();
    ModeReceivers();
    Packets();
    Allowed();
    ReceiverCheck();
    RearCameras();
    RearCaptures();
    ReceiverFaults();
    CaptureFrames();
    Overrides();
    Gate();
    CaptureFaults();
    Tbu();
    TbuCheckCommand();
    MmuClocks();
    Armed();
    Translated();
    DryRun();
    LateLook();
    Buffer();
    Cancel();
    printf("rx_test: %d checks\n", g_checks);
    return 0;
}
