// SPDX-License-Identifier: MIT
#include "check.hxx"
#include "../src/core/epicam_core.h"
#include <chrono>
#include <vector>
#include <algorithm>
#include "isp_reference.hxx"
using Bytes = std::vector<uint8_t>;

static void Fill(Bytes& raw, uint32_t s, uint32_t red, uint32_t green, uint32_t blue, bool chart)
{
    const auto& fmt = epc_format_table[s];
    const uint32_t pitch = s == 0 ? 2880 : s == 1 ? 2560 : 2544;
    for (unsigned y = 0; y < fmt.Height; ++y) {
        auto* row = raw.data() + y * pitch;
        for (unsigned x = 0; x < fmt.Width; x += 4) {
            const bool right = x >= fmt.Width/2, bottom = y >= fmt.Height/2;
            const uint32_t r = chart ? (right ? 1023 : 64) : red;
            const uint32_t g = chart ? (bottom ? 1023 : 64) : green;
            const uint32_t b = chart ? (!bottom && !right ? 1023 : 64) : blue;
            const uint32_t a0 = y%2 ? g : b, a1 = y%2 ? r : g;
            const uint32_t even = s == 2 ? a1 : a0, odd = s == 2 ? a0 : a1;
            row[0] = row[2] = static_cast<uint8_t>(even >> 2);
            row[1] = row[3] = static_cast<uint8_t>(odd >> 2);
            row[4] = static_cast<uint8_t>(((even & 3) | (odd & 3) << 2) * 17);
            row += 5;
        }
    }
}

static void Rotations(uint32_t s)
{
    const uint32_t bytes = s == 0 ? 4976640u : s == 1 ? 2949120u : 3907584u;
    CHECK(epc_raw_pitch(s) * epc_format_table[s].Height == bytes);
    Bytes raw(bytes, 0xDA), a(EPC_NV12_BYTES), b(EPC_NV12_BYTES);
    epc_isp_state wb = {100, 32, 4096, 4096, 4096};
    CHECK(!epc_isp_convert(s, raw.data(), bytes-1, &wb, 0, a.data(), EPC_NV12_BYTES));
    CHECK(!epc_isp_convert(s, raw.data(), bytes, &wb, 0, a.data(), EPC_NV12_BYTES-1));
    CHECK(!epc_isp_convert(s, raw.data(), bytes, &wb, 45, a.data(), EPC_NV12_BYTES));
    Fill(raw, s, 315, 566, 188, false);
    epc_meter m = {};
    epc_isp_meter(s, raw.data(), &m);
    CHECK(m.R == 251 && m.G == 502 && m.B == 124);
    CHECK(epc_isp_convert(s, raw.data(), bytes, &wb, 0, a.data(), EPC_NV12_BYTES));
    CHECK(a[0] == 158 && a[921600] == 96 && a[921601] == 112);
    for (unsigned i = 0; i < 921600; ++i) CHECK(a[i] == a[0]);
    wb.Red = 8192;
    CHECK(epc_isp_convert(s, raw.data(), bytes, &wb, 0, b.data(), EPC_NV12_BYTES));
    CHECK(b[0] > a[0] && b[921601] > a[921601]);
    wb.Red = 4096;
    Fill(raw, s, 0, 0, 0, true);
    const auto start = std::chrono::steady_clock::now();
    CHECK(epc_isp_convert(s, raw.data(), bytes, &wb, 0, a.data(), EPC_NV12_BYTES));
    const auto end = std::chrono::steady_clock::now();
    printf("sensor %u x64 ASan 1280x720 conversion %lld us\n", s, static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(end-start).count()));
    CHECK(a[0] == 41 && a[921600] == 240 && a[921601] == 110); // blue
    CHECK(a[1279] == 82 && a[921600 + 1278] == 90 && a[921600 + 1279] == 240);
    CHECK(a[719*1280] == 144 && a[921599] == 210);
    for (unsigned angle : {90u, 180u, 270u}) {
        CHECK(epc_isp_convert(s, raw.data(), bytes, &wb, angle, b.data(), EPC_NV12_BYTES));
        for (unsigned plane : {0u, 1u}) {
            const unsigned w = 1280 >> plane, h = 720 >> plane, base = plane ? 921600 : 0, unit = 1u << plane;
            for (unsigned y = 0; y < h; ++y) for (unsigned x = 0; x < w; ++x) {
                const unsigned to = angle == 90 ? (x+1)*h-1-y : angle == 180 ? w*h-1-(y*w+x) : (w-1-x)*h+y;
                for (unsigned k = 0; k < unit; ++k) CHECK(a[base+(y*w+x)*unit+k] == b[base+to*unit+k]);
            }
        }
    }
    unsigned seed = 1234;
    for (auto& v : raw) v = static_cast<uint8_t>((seed = seed * 1664525u + 1013904223u) >> 24);
    wb = {100,32,6921,3791,10911};
    CHECK(reference::convert(s, raw.data(), bytes, &wb, 90, a.data(), EPC_NV12_BYTES));
    CHECK(epc_isp_convert(s, raw.data(), bytes, &wb, 90, b.data(), EPC_NV12_BYTES));
    CHECK(a == b);
    wb = {100,32,4096,4096,4096};
    const auto& f = epc_format_table[s];
    m = {200, 300, 600, 20};
    for (int i = 0; i < 900; ++i) epc_isp_step(s, &m, &wb);
    CHECK(wb.Lines == f.ExposureMax && wb.Gain == f.GainMax && wb.Red >= 6140 && wb.Red <= 6144 && wb.Blue <= 2052 && wb.Green == 4096);
    m = {0, 0, 0, 900};
    for (int i = 0; i < 900; ++i) epc_isp_step(s, &m, &wb);
    CHECK(wb.Lines == 1 && wb.Gain == f.GainMin && wb.Red >= 6140 && wb.Blue <= 2052);
    for (int i = 0; i < 120; ++i) {
        m.Y = wb.Lines;
        epc_isp_step(s, &m, &wb);
    }
    CHECK(wb.Lines >= 164 && wb.Lines <= 182);
}

int main()
{
    for (uint32_t s = 0; s < 3; ++s) Rotations(s);
    printf("isp_test: %d checks\n", g_checks);
    return 0;
}

