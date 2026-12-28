// SPDX-License-Identifier: MIT
//
// MIPI RAW10 frames in user mode: unpacking, statistics, demosaicing, BMP.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace epi::cam::raw {

// Color of the first two pixels of the first two rows.
enum class Bayer { Rggb, Bggr, Grbg, Gbrg };
constexpr const char* kBayerNames[4] = {"rggb", "bggr", "grbg", "gbrg"};

// 0 red, 1 green, 2 blue
inline int ColorAt(Bayer bayer, uint32_t x, uint32_t y)
{
    static constexpr int colors[4][4] = {{0, 1, 1, 2}, {2, 1, 1, 0}, {1, 0, 2, 1}, {1, 2, 0, 1}};
    return colors[static_cast<int>(bayer)][(y & 1) * 2 + (x & 1)];
}

// Bytes from one line to the next, from the end of what was written. The write master may fill up each line to a multiple of
// its beat, and may leave that filling untouched behind the last line. packed: the line without filling; limit: bytes that
// are there. Returns packed if nothing fits.
inline uint32_t RowStride(uint32_t writtenEnd, uint32_t height, uint32_t packed, uint32_t limit)
{
    if (writtenEnd % height == 0 && writtenEnd / height >= packed && writtenEnd <= limit) return writtenEnd / height;
    for (uint32_t beat : {16u, 32u, 64u, 128u}) {
        const uint32_t stride = (packed + beat - 1) / beat * beat;
        if (stride * height <= limit && writtenEnd >= stride * (height - 1) + packed && writtenEnd <= stride * height) return stride;
    }
    return packed;
}

// Four pixels in five bytes: the high eight bits of each, then the low two bits of all.
inline std::vector<uint16_t> Unpack(const uint8_t* bytes, uint32_t width, uint32_t height, uint32_t stride)
{
    std::vector<uint16_t> pixels(size_t{width} * height);
    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t* in = bytes + size_t{y} * stride;
        uint16_t* out = &pixels[size_t{y} * width];
        for (uint32_t x = 0; x < width / 4; ++x, in += 5, out += 4)
            for (unsigned k = 0; k < 4; ++k) out[k] = static_cast<uint16_t>(in[k] << 2 | (in[4] >> (2 * k) & 3));
    }
    return pixels;
}

struct Statistics { unsigned Min = 0, Max = 0; double Mean = 0, Deviation = 0, Channel[4] = {}; };    // Channel: by position in the 2x2 block
inline Statistics Measure(const std::vector<uint16_t>& pixels, uint32_t width)
{
    Statistics s;
    if (pixels.empty()) return s;
    s.Min = s.Max = pixels[0];
    double sum = 0, squares = 0, channels[4] = {};
    for (size_t i = 0; i < pixels.size(); ++i) {
        const unsigned p = pixels[i];
        s.Min = std::min(s.Min, p);
        s.Max = std::max(s.Max, p);
        sum += p;
        squares += double(p) * p;
        channels[(i / width & 1) * 2 + (i % width & 1)] += p;
    }
    const double n = double(pixels.size());
    s.Mean = sum / n;
    s.Deviation = std::sqrt(std::max(0.0, squares / n - s.Mean * s.Mean));
    for (int c = 0; c < 4; ++c) s.Channel[c] = channels[c] / (n / 4);
    return s;
}

// Value below which the given part of all pixels lies.
inline unsigned Percentile(const std::vector<uint16_t>& pixels, double part)
{
    std::vector<size_t> histogram(1024);
    for (uint16_t p : pixels) ++histogram[std::min<unsigned>(p, 1023)];
    const double wanted = part * double(pixels.size());
    size_t below = 0;
    for (unsigned v = 0; v < 1024; ++v) {
        below += histogram[v];
        if (double(below) >= wanted) return v;
    }
    return 1023;
}

inline double SrgbGamma(double linear)
{
    linear = std::clamp(linear, 0.0, 1.0);
    return linear <= 0.0031308 ? 12.92 * linear : 1.055 * std::pow(linear, 1 / 2.4) - 0.055;
}

constexpr unsigned kBlack = 64;

// Gray world: red, green and blue get the same mean above the black level. No factor is below 1, so that what is
// overexposed stays white.
struct Gains { double Of[3] = {1, 1, 1}; };             // red, green, blue
inline Gains GrayWorld(const std::vector<uint16_t>& pixels, uint32_t width, Bayer bayer)
{
    double sum[3] = {}, count[3] = {};
    for (size_t i = 0; i < pixels.size(); ++i) {
        const int c = ColorAt(bayer, static_cast<uint32_t>(i % width), static_cast<uint32_t>(i / width));
        sum[c] += pixels[i] > kBlack ? pixels[i] - kBlack : 0;
        ++count[c];
    }
    double highest = 0;
    for (int c = 0; c < 3; ++c) highest = std::max(highest, count[c] > 0 ? sum[c] / count[c] : 0);
    Gains g;
    for (int c = 0; c < 3; ++c)
        if (sum[c] > 0) g.Of[c] = std::min(8.0, highest / (sum[c] / count[c]));
    return g;
}

inline std::vector<uint16_t> Balance(const std::vector<uint16_t>& pixels, uint32_t width, Bayer bayer, const Gains& gains)
{
    std::vector<uint16_t> out(pixels.size());
    for (size_t i = 0; i < pixels.size(); ++i) {
        const double above = pixels[i] > kBlack ? pixels[i] - kBlack : 0;
        const double g = gains.Of[ColorAt(bayer, static_cast<uint32_t>(i % width), static_cast<uint32_t>(i / width))];
        out[i] = static_cast<uint16_t>(std::min(1023.0, kBlack + std::round(above * g)));
    }
    return out;
}

// Bilinear: each missing color is the mean of its neighbors in the 3x3 block. Rows from the top, 3 bytes B G R.
inline std::vector<uint8_t> Develop(const std::vector<uint16_t>& pixels, uint32_t width, uint32_t height, Bayer bayer)
{
    const unsigned white = std::max(Percentile(pixels, 0.995), kBlack + 1);
    std::vector<uint8_t> curve(1024);
    for (unsigned v = 0; v < 1024; ++v)
        curve[v] = static_cast<uint8_t>(std::lround(255 * SrgbGamma(v <= kBlack ? 0.0 : double(v - kBlack) / (white - kBlack))));
    std::vector<uint8_t> image(size_t{width} * height * 3);
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            unsigned sum[3] = {}, count[3] = {};
            for (uint32_t v = y == 0 ? 0 : y - 1; v <= std::min(y + 1, height - 1); ++v)
                for (uint32_t u = x == 0 ? 0 : x - 1; u <= std::min(x + 1, width - 1); ++u) {
                    const int c = ColorAt(bayer, u, v);
                    sum[c] += pixels[size_t{v} * width + u];
                    ++count[c];
                }
            const int own = ColorAt(bayer, x, y);
            sum[own] = pixels[size_t{y} * width + x];
            count[own] = 1;
            for (int c = 0; c < 3; ++c) image[(size_t{y} * width + x) * 3 + 2 - c] = curve[std::min(1023u, count[c] == 0 ? 0u : (sum[c] + count[c] / 2) / count[c])];
        }
    }
    return image;
}

// 24 bit, uncompressed, bottom row first.
inline std::vector<uint8_t> MakeBmp(const std::vector<uint8_t>& bgr, uint32_t width, uint32_t height)
{
    const uint32_t row = (width * 3 + 3) / 4 * 4, size = row * height;
    std::vector<uint8_t> file(54 + size);
    const auto put = [&](size_t at, uint32_t value, int bytes) { for (int i = 0; i < bytes; ++i) file[at + i] = static_cast<uint8_t>(value >> 8 * i); };
    file[0] = 'B';
    file[1] = 'M';
    put(2, 54 + size, 4);
    put(10, 54, 4);
    put(14, 40, 4);
    put(18, width, 4);
    put(22, height, 4);
    put(26, 1, 2);
    put(28, 24, 2);
    put(34, size, 4);
    put(38, 2835, 4);                           // 72 dpi
    put(42, 2835, 4);
    for (uint32_t y = 0; y < height; ++y) std::copy_n(bgr.begin() + size_t{y} * width * 3, width * 3, file.begin() + 54 + size_t{height - 1 - y} * row);
    return file;
}

} // namespace epi::cam::raw
