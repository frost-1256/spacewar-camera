// SPDX-License-Identifier: MIT
//
// Unpacking, statistics, demosaicing and BMP files of epicam.exe.
#include "check.hxx"
#include "../src/cli/raw_image.hxx"
#include <string>
using namespace epi::cam::raw;

static std::vector<uint8_t> Pack(const std::vector<uint16_t>& p)
{
    std::vector<uint8_t> b;
    for (size_t i = 0; i < p.size(); i += 4) {
        for (int k = 0; k < 4; ++k) b.push_back(static_cast<uint8_t>(p[i + k] >> 2));
        b.push_back(static_cast<uint8_t>((p[i] & 3) | (p[i + 1] & 3) << 2 | (p[i + 2] & 3) << 4 | (p[i + 3] & 3) << 6));
    }
    return b;
}

static void Unpacking()
{
    const uint8_t one[5] = {0xFF, 0x00, 0x80, 0x01, 0b11'10'01'00};
    const std::vector<uint16_t> p = Unpack(one, 4, 1, 5);
    CHECK((p == std::vector<uint16_t>{0x3FC, 0x001, 0x202, 0x007}));
    std::vector<uint16_t> all(1024);
    for (unsigned i = 0; i < 1024; ++i) all[i] = static_cast<uint16_t>(i * 389 & 1023);
    CHECK(Unpack(Pack(all).data(), 32, 32, 40) == all);
    const std::vector<uint8_t> tight = Pack(all);           // 40 bytes per line, filled up to 48
    std::vector<uint8_t> filled(32 * 48 - 8, 0xEE);
    for (uint32_t y = 0; y < 32; ++y) std::copy_n(tight.begin() + 40 * y, 40, filled.begin() + 48 * y);
    CHECK(Unpack(filled.data(), 32, 32, 48) == all);
}

static void Strides()
{
    const uint32_t h = 1536, line = 2540, limit = 4976640;
    CHECK(RowStride(h * line, h, line, limit) == 2540 && RowStride(h * 2544, h, line, limit) == 2544 && RowStride(h * 2560, h, line, limit) == 2560 && RowStride(h * 2688, h, line, limit) == 2688);
    // The filling of the last line is not written, or only a part of it
    CHECK(RowStride((h - 1) * 2544 + 2540, h, line, limit) == 2544 && RowStride((h - 1) * 2560 + 2544, h, line, limit) == 2560);
    CHECK(RowStride(h * line - 8, h, line, limit) == 2540 && RowStride(h * line + 8, h, line, limit) == 2540 && RowStride(0, h, line, limit) == 2540);           // makes no sense: as if packed
    CHECK(RowStride(5242880 - 5242880 % h, h, line, limit) == 2540 && RowStride(h * 2500, h, line, limit) == 2540);             // more than there is; less than a line
    CHECK(RowStride(1728 * 2880, 1728, 2880, limit) == 2880 && RowStride(1152 * 2560, 1152, 2560, limit) == 2560);
}

static void WhiteBalance()
{
    const uint32_t w = 16, h = 8;
    const uint16_t gray[3] = {64 + 100, 64 + 200, 64 + 50}; // a gray scene through this sensor
    for (int b = 0; b < 4; ++b) {
        const Bayer bayer = static_cast<Bayer>(b);
        std::vector<uint16_t> p(w * h);
        for (uint32_t i = 0; i < w * h; ++i) p[i] = gray[ColorAt(bayer, i % w, i / w)];
        const Gains g = GrayWorld(p, w, bayer);
        CHECK(std::abs(g.Of[0] - 2) < 1e-9 && g.Of[1] == 1 && std::abs(g.Of[2] - 4) < 1e-9);
        const std::vector<uint16_t> even = Balance(p, w, bayer, g);
        for (uint16_t v : even) CHECK(v == 264);
        p[0] = 1023;                                        // overexposed stays white, black stays black
        p[1] = 60;
        const std::vector<uint16_t> ends = Balance(p, w, bayer, g);
        CHECK(ends[0] == 1023 && ends[1] == 64);
    }
    const Gains none = GrayWorld(std::vector<uint16_t>(64, 64), 8, Bayer::Rggb);
    CHECK(none.Of[0] == 1 && none.Of[1] == 1 && none.Of[2] == 1);
    std::vector<uint16_t> odd(64, 65);
    for (uint32_t i = 0; i < 64; ++i) if (ColorAt(Bayer::Rggb, i % 8, i / 8) == 1) odd[i] = 1000;
    CHECK(GrayWorld(odd, 8, Bayer::Rggb).Of[0] == 8);       // no more than this
}

static void Numbers()
{
    const std::vector<uint16_t> p = {10, 20, 10, 20, 30, 40, 30, 40};               // two rows of four
    const Statistics s = Measure(p, 4);
    CHECK(s.Min == 10 && s.Max == 40 && s.Mean == 25 && std::abs(s.Deviation - 11.18034) < 1e-4);
    CHECK(s.Channel[0] == 10 && s.Channel[1] == 20 && s.Channel[2] == 30 && s.Channel[3] == 40);
    CHECK(Measure({}, 4).Max == 0);
    std::vector<uint16_t> ramp(1000);
    for (int i = 0; i < 1000; ++i) ramp[i] = static_cast<uint16_t>(i);
    CHECK(Percentile(ramp, 0.5) == 499 && Percentile(ramp, 0.995) == 994 && Percentile(ramp, 1) == 999);
    CHECK(SrgbGamma(0) == 0 && std::abs(SrgbGamma(1) - 1) < 1e-9 && std::abs(SrgbGamma(0.2140) - 0.5) < 1e-3 && SrgbGamma(-1) == 0 && std::abs(SrgbGamma(2) - 1) < 1e-9);
}

// A scene with one color, seen through each of the four filters: comes back as that color everywhere.
static void Colors()
{
    const uint32_t w = 32, h = 16;
    const char* const first[4] = {"RGGB", "BGGR", "GRBG", "GBRG"};
    for (int b = 0; b < 4; ++b) {
        for (uint32_t y = 0; y < 2; ++y) for (uint32_t x = 0; x < 2; ++x) CHECK("RGB"[ColorAt(static_cast<Bayer>(b), x, y)] == first[b][2 * y + x]);
        CHECK(std::string(kBayerNames[b]).size() == 4 && toupper(kBayerNames[b][0]) == first[b][0] && toupper(kBayerNames[b][1]) == first[b][1]);
        const uint16_t scene[3] = {1000, 500, 100};
        std::vector<uint16_t> p(w * h);
        for (uint32_t y = 0; y < h; ++y) for (uint32_t x = 0; x < w; ++x) p[y * w + x] = scene[ColorAt(static_cast<Bayer>(b), x, y)];
        const std::vector<uint8_t> image = Develop(p, w, h, static_cast<Bayer>(b));
        for (uint32_t i = 0; i < w * h; ++i) {
            CHECK(image[3 * i + 2] == 255 && image[3 * i + 1] == std::lround(255 * SrgbGamma(436.0 / 936)) && image[3 * i] == std::lround(255 * SrgbGamma(36.0 / 936)));
        }
        // The wrong order gives other colors.
        CHECK(Develop(p, w, h, static_cast<Bayer>(b ^ 1)) != image);
    }
}

// A gradient stays a gradient, without steps between the colors.
static void Gradient()
{
    const uint32_t w = 256, h = 8;
    std::vector<uint16_t> p(w * h);
    for (uint32_t i = 0; i < w * h; ++i) p[i] = static_cast<uint16_t>(64 + 3 * (i % w));
    const std::vector<uint8_t> image = Develop(p, w, h, Bayer::Grbg);
    CHECK(image[0] <= 25 && image[3 * (w - 2)] >= 250);
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 2; x + 1 < w; ++x) {
            const uint8_t* at = &image[3 * (y * w + x)];
            for (int c = 0; c < 3; ++c) CHECK(at[c] >= at[c - 3] && std::abs(at[c] - at[1]) <= 1 );
        }
    const std::vector<uint8_t> black = Develop(std::vector<uint16_t>(64, 30), 8, 8, Bayer::Rggb);     // below the black level
    for (uint8_t v : black) CHECK(v == 0);
}

static void Bmp()
{
    std::vector<uint8_t> image(3 * 3 * 2);                  // 3 x 2: rows are padded to 12 bytes
    for (size_t i = 0; i < image.size(); ++i) image[i] = static_cast<uint8_t>(i + 1);
    const std::vector<uint8_t> f = MakeBmp(image, 3, 2);
    const auto u32 = [&](size_t at) { return f[at] | f[at + 1] << 8 | f[at + 2] << 16 | f[at + 3] << 24; };
    CHECK(f.size() == 54 + 24 && f[0] == 'B' && f[1] == 'M' && u32(2) == 78 && u32(6) == 0 && u32(10) == 54 && u32(14) == 40 && u32(18) == 3 && u32(22) == 2);
    CHECK(f[26] == 1 && f[27] == 0 && f[28] == 24 && f[29] == 0 && u32(30) == 0 && u32(34) == 24);
    CHECK(f[54] == 10 && f[62] == 18 && f[63] == 0 && f[65] == 0 && f[66] == 1 && f[74] == 9);         // bottom row first
}

int main()
{
    Unpacking();
    Strides();
    WhiteBalance();
    Numbers();
    Colors();
    Gradient();
    Bmp();
    printf("raw_test: %d checks\n", g_checks);
    return 0;
}
