// SPDX-License-Identifier: MIT
// Fixed-point RAW10 development. No heap, FP, unaligned loads or kernel dependencies.
#include "epicam_core.h"

// round(255 * sRGB(i / 1023)), IEC 61966-2-1 transfer, generated offline.
static const uint8_t srgb10[1024] = {
    0, 3, 6, 10, 13, 15, 18, 20, 22, 23, 25, 27, 28, 30, 31, 32, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49,
    49, 50, 51, 52, 53, 53, 54, 55, 56, 56, 57, 58, 58, 59, 60, 61, 61, 62, 62, 63, 64, 64, 65, 66, 66, 67, 67, 68, 68, 69, 70, 70,
    71, 71, 72, 72, 73, 73, 74, 74, 75, 76, 76, 77, 77, 78, 78, 79, 79, 79, 80, 80, 81, 81, 82, 82, 83, 83, 84, 84, 85, 85, 85, 86,
    86, 87, 87, 88, 88, 88, 89, 89, 90, 90, 91, 91, 91, 92, 92, 93, 93, 93, 94, 94, 95, 95, 95, 96, 96, 97, 97, 97, 98, 98, 98, 99,
    99, 99, 100, 100, 101, 101, 101, 102, 102, 102, 103, 103, 103, 104, 104, 104, 105, 105, 106, 106, 106, 107, 107, 107, 108, 108, 108, 109, 109, 109, 110, 110,
    110, 110, 111, 111, 111, 112, 112, 112, 113, 113, 113, 114, 114, 114, 115, 115, 115, 115, 116, 116, 116, 117, 117, 117, 118, 118, 118, 118, 119, 119, 119, 120,
    120, 120, 121, 121, 121, 121, 122, 122, 122, 123, 123, 123, 123, 124, 124, 124, 125, 125, 125, 125, 126, 126, 126, 126, 127, 127, 127, 128, 128, 128, 128, 129,
    129, 129, 129, 130, 130, 130, 130, 131, 131, 131, 131, 132, 132, 132, 133, 133, 133, 133, 134, 134, 134, 134, 135, 135, 135, 135, 136, 136, 136, 136, 137, 137,
    137, 137, 138, 138, 138, 138, 138, 139, 139, 139, 139, 140, 140, 140, 140, 141, 141, 141, 141, 142, 142, 142, 142, 143, 143, 143, 143, 143, 144, 144, 144, 144,
    145, 145, 145, 145, 146, 146, 146, 146, 146, 147, 147, 147, 147, 148, 148, 148, 148, 148, 149, 149, 149, 149, 150, 150, 150, 150, 150, 151, 151, 151, 151, 152,
    152, 152, 152, 152, 153, 153, 153, 153, 153, 154, 154, 154, 154, 155, 155, 155, 155, 155, 156, 156, 156, 156, 156, 157, 157, 157, 157, 157, 158, 158, 158, 158,
    158, 159, 159, 159, 159, 159, 160, 160, 160, 160, 160, 161, 161, 161, 161, 161, 162, 162, 162, 162, 162, 163, 163, 163, 163, 163, 164, 164, 164, 164, 164, 165,
    165, 165, 165, 165, 166, 166, 166, 166, 166, 167, 167, 167, 167, 167, 168, 168, 168, 168, 168, 168, 169, 169, 169, 169, 169, 170, 170, 170, 170, 170, 171, 171,
    171, 171, 171, 171, 172, 172, 172, 172, 172, 173, 173, 173, 173, 173, 173, 174, 174, 174, 174, 174, 175, 175, 175, 175, 175, 175, 176, 176, 176, 176, 176, 177,
    177, 177, 177, 177, 177, 178, 178, 178, 178, 178, 178, 179, 179, 179, 179, 179, 179, 180, 180, 180, 180, 180, 181, 181, 181, 181, 181, 181, 182, 182, 182, 182,
    182, 182, 183, 183, 183, 183, 183, 183, 184, 184, 184, 184, 184, 184, 185, 185, 185, 185, 185, 185, 186, 186, 186, 186, 186, 186, 187, 187, 187, 187, 187, 187,
    188, 188, 188, 188, 188, 188, 189, 189, 189, 189, 189, 189, 190, 190, 190, 190, 190, 190, 191, 191, 191, 191, 191, 191, 191, 192, 192, 192, 192, 192, 192, 193,
    193, 193, 193, 193, 193, 194, 194, 194, 194, 194, 194, 194, 195, 195, 195, 195, 195, 195, 196, 196, 196, 196, 196, 196, 197, 197, 197, 197, 197, 197, 197, 198,
    198, 198, 198, 198, 198, 199, 199, 199, 199, 199, 199, 199, 200, 200, 200, 200, 200, 200, 200, 201, 201, 201, 201, 201, 201, 202, 202, 202, 202, 202, 202, 202,
    203, 203, 203, 203, 203, 203, 203, 204, 204, 204, 204, 204, 204, 204, 205, 205, 205, 205, 205, 205, 206, 206, 206, 206, 206, 206, 206, 207, 207, 207, 207, 207,
    207, 207, 208, 208, 208, 208, 208, 208, 208, 209, 209, 209, 209, 209, 209, 209, 210, 210, 210, 210, 210, 210, 210, 211, 211, 211, 211, 211, 211, 211, 212, 212,
    212, 212, 212, 212, 212, 212, 213, 213, 213, 213, 213, 213, 213, 214, 214, 214, 214, 214, 214, 214, 215, 215, 215, 215, 215, 215, 215, 216, 216, 216, 216, 216,
    216, 216, 216, 217, 217, 217, 217, 217, 217, 217, 218, 218, 218, 218, 218, 218, 218, 219, 219, 219, 219, 219, 219, 219, 219, 220, 220, 220, 220, 220, 220, 220,
    221, 221, 221, 221, 221, 221, 221, 221, 222, 222, 222, 222, 222, 222, 222, 222, 223, 223, 223, 223, 223, 223, 223, 224, 224, 224, 224, 224, 224, 224, 224, 225,
    225, 225, 225, 225, 225, 225, 225, 226, 226, 226, 226, 226, 226, 226, 227, 227, 227, 227, 227, 227, 227, 227, 228, 228, 228, 228, 228, 228, 228, 228, 229, 229,
    229, 229, 229, 229, 229, 229, 230, 230, 230, 230, 230, 230, 230, 230, 231, 231, 231, 231, 231, 231, 231, 231, 232, 232, 232, 232, 232, 232, 232, 232, 233, 233,
    233, 233, 233, 233, 233, 233, 234, 234, 234, 234, 234, 234, 234, 234, 235, 235, 235, 235, 235, 235, 235, 235, 236, 236, 236, 236, 236, 236, 236, 236, 236, 237,
    237, 237, 237, 237, 237, 237, 237, 238, 238, 238, 238, 238, 238, 238, 238, 239, 239, 239, 239, 239, 239, 239, 239, 239, 240, 240, 240, 240, 240, 240, 240, 240,
    241, 241, 241, 241, 241, 241, 241, 241, 241, 242, 242, 242, 242, 242, 242, 242, 242, 243, 243, 243, 243, 243, 243, 243, 243, 243, 244, 244, 244, 244, 244, 244,
    244, 244, 245, 245, 245, 245, 245, 245, 245, 245, 245, 246, 246, 246, 246, 246, 246, 246, 246, 246, 247, 247, 247, 247, 247, 247, 247, 247, 248, 248, 248, 248,
    248, 248, 248, 248, 248, 249, 249, 249, 249, 249, 249, 249, 249, 249, 250, 250, 250, 250, 250, 250, 250, 250, 250, 251, 251, 251, 251, 251, 251, 251, 251, 251,
    252, 252, 252, 252, 252, 252, 252, 252, 252, 253, 253, 253, 253, 253, 253, 253, 253, 253, 254, 254, 254, 254, 254, 254, 254, 254, 254, 255, 255, 255, 255, 255,
};

static uint32_t bounded(uint32_t v, uint32_t lo, uint32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
static uint32_t linear10(const uint8_t* row, uint32_t x)
{
    const uint8_t* p = row + (x >> 2) * 5u;
    const uint32_t k = x & 3u;
    const uint32_t v = ((uint32_t)p[k] << 2) | ((p[4] >> (2u * k)) & 3u);
    return v > 64 ? v - 64 : 0;
}

static int develop_channel(uint32_t value, uint32_t gain)
{
    // Normalize 0..959 to full scale after applying Q12 WB.
    const uint32_t scaled = (value * gain + 2048u) >> 12;
    return srgb10[bounded((scaled * 1023u + 479u) / 959u, 0, 1023)];
}

// The other colour along an axis brackets this pixel at distances 1 and 2.
// Keep the measured site and interpolate the missing components at pixel
// centres. At the border extend the nearest available same-colour sample.
static void quad_rgb(const uint8_t* raw, uint32_t pitch, const struct epc_format* f,
                     uint32_t x, uint32_t y, uint32_t phase, unsigned* r, unsigned* g, unsigned* b)
{
    const uint32_t xn = x & 1 ? x+1 : x-1, xf = x & 1 ? x-2 : x+2;
    const uint32_t yn = y & 1 ? y+1 : y-1, yf = y & 1 ? y-2 : y+2;
    const uint32_t a = xn < f->Width ? xn : xf, c = xf < f->Width ? xf : xn;
    const uint8_t* u = raw + pitch*(yn < f->Height ? yn : yf);
    const uint8_t* v = raw + pitch*(yf < f->Height ? yf : yn);
    const uint8_t* m = raw + pitch*y;
    const unsigned h = 2*linear10(m,a)+linear10(m,c), t = 2*linear10(u,x)+linear10(v,x);
    const unsigned site = linear10(m,x);
    // Bit 1 selects the cell. Phase 0 is BGGR (front/wide), 1 is GBRG (UW).
    if ((((x^y)>>1)^phase)&1) {
        *g = site;
        *r = ((y&2 ? h : t)+1)/3;
        *b = ((y&2 ? t : h)+1)/3;
    } else {
        const unsigned d = (4*linear10(u,a)+2*(linear10(u,c)+linear10(v,a))+linear10(v,c)+4)/9;
        *g = (h+t+3)/6;
        *r = y&2 ? site : d;
        *b = y&2 ? d : site;
    }
}

// Where a pixel goes: Base + x * X + y * Y
struct isp_target { int32_t Base, X, Y; };
static struct isp_target target_of(uint32_t w, uint32_t h, uint32_t angle)
{
    const int32_t iw = (int32_t)w, ih = (int32_t)h;
    struct isp_target t = {0, 1, 0};
    t.Y = iw;
    if (angle == 90) { t.Base = ih - 1; t.X = ih; t.Y = -1; }
    if (angle == 180) { t.Base = iw * ih - 1; t.X = -1; t.Y = -iw; }
    if (angle == 270) { t.Base = (iw - 1) * ih; t.X = -ih; t.Y = 1; }
    return t;
}

#define TILE        64u                         // columns of the picture
#define SHRINK_MAX  7u                          // pixels of the sensor for one of the picture, at most
#define SPAN        (TILE * SHRINK_MAX + 8u)

// Three lines of the sensor without black level: columns base to base + last + 1.
static void unpack(uint16_t (*to)[SPAN], const uint8_t* raw, uint32_t pitch, uint32_t rows, uint32_t last)
{
    uint32_t j, k, lane;
    for (j = 0; j < rows; ++j) {
        const uint8_t* src = raw + j * pitch;
        for (k = 0; k <= last + 1u; k += 4, src += 5) {
            for (lane = 0; lane < 4; ++lane) {
                const unsigned v = 4u * src[lane] + ((src[4] >> (lane * 2)) & 3u);
                to[j][k + lane] = (uint16_t)(v > 64 ? v - 64 : 0);
            }
        }
    }
}

// Takes the largest part from the middle of the sensor that has the shape of the picture. Each pixel of the picture is the
// bilinear demosaic of the 3 x 3 neighborhood around the nearest pixel of the sensor. Each UV pair covers exactly four Y.
int epc_isp_render_band(uint32_t profile, const uint8_t* raw, uint32_t bytes, const struct epc_isp_state* wb, uint32_t rotate,
                        uint32_t w, uint32_t h, uint32_t y0, uint32_t y1, uint8_t* nv12, uint32_t capacity, int brightness)
{
    const struct epc_format* f;
    struct isp_target luma, chroma;
    uint32_t pitch, cropW, cropH, left, top, x, y, tile, k, phase;
    uint8_t lut[3][960];
    uint16_t samples[6][SPAN], sx[TILE];
    if (brightness < -219 || brightness > 219) return 0;
    if (profile >= EPC_PROFILE_COUNT || !raw || !wb || !nv12 || rotate > 270 || rotate % 90 || wb->Red > 16384 || wb->Green > 16384 || wb->Blue > 16384) return 0;
    if (!w || !h || w > 8192 || h > 8192 || ((w | h | y0 | y1) & 1) || y0 > y1 || y1 > h || capacity < w * h * 3 / 2) return 0;
    f = &epc_format_table[profile];
    pitch = epc_raw_pitch(profile);
    if (bytes < pitch * f->Height) return 0;
    cropW = f->Width;
    cropH = f->Height;
    if (cropW * h <= cropH * w) cropH = cropW * h / w;
    else cropW = cropH * w / h;
    if (cropW > SHRINK_MAX * w || cropH > SHRINK_MAX * h) return 0;
    left = ((f->Width - cropW) / 2) & ~1u;
    top = ((f->Height - cropH) / 2) & ~1u;
    phase = epc_mode_table[profile].Sensor == EPC_UW;
    luma = target_of(w, h, rotate);
    chroma = target_of(w / 2, h / 2, rotate);
    for (k = 0; k < 960; ++k) {
        lut[0][k] = (uint8_t)develop_channel(k, wb->Red);
        lut[1][k] = (uint8_t)develop_channel(k, wb->Green);
        lut[2][k] = (uint8_t)develop_channel(k, wb->Blue);
    }
    for (tile = 0; tile < w; tile += TILE) {
        const uint32_t columns = w - tile < TILE ? w - tile : TILE;
        const uint32_t base = (bounded(left + ((2*tile+1)*cropW)/(2*w),1,f->Width-2)-1) & ~3u;
        for (x = 0; x < columns; ++x)
            sx[x] = (uint16_t)(bounded(left + ((2*(tile+x)+1)*cropW)/(2*w),1,f->Width-2)-base);
        for (y = y0; y < y1; y += 2) {
            const uint32_t sy = bounded(top + ((2*y+1)*cropH)/(2*h),1,f->Height-2);
            const uint32_t delta = bounded(top + ((2*y+3)*cropH)/(2*h),1,f->Height-2)-sy;
            const uint32_t second = delta < 3 ? delta : 3;                      // the two rows share lines of the sensor, or not
            const uint8_t* src = raw + (sy-1)*pitch + (base/4)*5;
            const int32_t uvY = chroma.Base + (int32_t)(y/2)*chroma.Y;
            uint32_t j;
            unpack(samples, src, pitch, delta < 3 ? delta+3 : 3, sx[columns-1]);
            if (delta >= 3) unpack(samples+3, src+delta*pitch, pitch, 3, sx[columns-1]);
            for (x = 0; x < columns; x += 2) {
                int r = 0, g = 0, b = 0;
                uint8_t* const uv = nv12 + w*h + 2*(uvY + (int32_t)((tile+x)/2)*chroma.X);
                for (j = 0; j < 2; ++j) {
                    const unsigned at = j ? second : 0, odd = (sy+(j ? delta : 0))&1;
                    const uint16_t *u = samples[at], *m = samples[at+1], *l = samples[at+2];
                    uint8_t* to = nv12 + (luma.Base + (int32_t)(y+j)*luma.Y + (int32_t)(tile+x)*luma.X);
                    unsigned i;
                    for (i = x; i < x+2; ++i, to += luma.X) {
                        const unsigned a = sx[i], s = m[a-1]+m[a+1], v = u[a]+l[a];
                        unsigned cr,cg,cb;
                        int value;
                        if (epc_mode_table[profile].QuadBayer) {
                            quad_rgb(raw,pitch,f,base+a,sy+(j ? delta : 0),phase,&cr,&cg,&cb);
                        } else if (((a ^ odd ^ phase)&1)==0) {
                            const unsigned d = (u[a-1]+u[a+1]+l[a-1]+l[a+1]+2)>>2;
                            cr = odd ? m[a] : d;
                            cb = odd ? d : m[a];
                            cg = (s+v+2)>>2;
                        } else {
                            cr = ((odd ? s : v)+1)>>1;
                            cb = ((odd ? v : s)+1)>>1;
                            cg = m[a];
                        }
                        cr = lut[0][cr]; cg = lut[1][cg]; cb = lut[2][cb];
                        value = 16 + (int)((66*cr+129*cg+25*cb+128)>>8) + brightness;
                        *to = (uint8_t)(value<16 ? 16 : value>235 ? 235 : value);
                        r += cr; g += cg; b += cb;
                    }
                }
                uv[0] = (uint8_t)((128*1024 + 512 - 38*r - 74*g + 112*b) / 1024);
                uv[1] = (uint8_t)((128*1024 + 512 + 112*r - 94*g - 18*b) / 1024);
            }
        }
    }
    return 1;
}

int epc_isp_render(uint32_t profile, const uint8_t* raw, uint32_t bytes, const struct epc_isp_state* wb,
                    uint32_t rotate, uint8_t* nv12, uint32_t capacity, int brightness)
{
    return epc_isp_render_band(profile,raw,bytes,wb,rotate,1280,720,0,720,nv12,capacity,brightness);
}

int epc_isp_convert(uint32_t profile, const uint8_t* raw, uint32_t bytes, const struct epc_isp_state* wb,
                    uint32_t rotate, uint8_t* nv12, uint32_t capacity)
{
    return epc_isp_render(profile,raw,bytes,wb,rotate,nv12,capacity,0);
}

// Sparse 2x2 CFA samples in the central half of a complete validated frame.
void epc_isp_meter(uint32_t profile, const uint8_t* raw, struct epc_meter* meter)
{
    const struct epc_format* f = &epc_format_table[profile];
    const uint32_t pitch = epc_raw_pitch(profile), phase = epc_mode_table[profile].Sensor == EPC_UW;
    const uint32_t step = epc_mode_table[profile].QuadBayer ? 2u : 1u;
    uint32_t x, y, r = 0, g = 0, b = 0, n = 0;
    for (y = f->Height / 4; y < f->Height * 3 / 4; y += 16) {
        const uint8_t* row = raw + y * pitch;
        for (x = f->Width / 4; x < f->Width * 3 / 4; x += 16) {
            b += linear10(row, x + phase*step);
            r += linear10(row + pitch*step, x + (1-phase)*step);
            g += linear10(row, x + (1-phase)*step) + linear10(row + pitch*step, x + phase*step);
            ++n;
        }
    }
    meter->R = r / n;
    meter->G = g / (2 * n);
    meter->B = b / n;
    meter->Y = (77 * meter->R + 150 * meter->G + 29 * meter->B + 128) >> 8;
}

static uint32_t smooth_gain(uint32_t current, uint32_t green, uint32_t level)
{
    const uint32_t goal = bounded(green * 4096u / level, 2048, 16384);
    return (7u * bounded(current, 2048, 16384) + goal + 4) / 8;
}

// Proposal only. No group-hold writes in this milestone. Increase integration first,
// reduce analog gain first. Keep gain steps small in sensor register units.
void epc_isp_step(uint32_t profile, const struct epc_meter* m, struct epc_isp_state* s)
{
    const struct epc_format* f = &epc_format_table[profile];
    const uint32_t gainStep = epc_mode_table[profile].Sensor == EPC_UW ? 2u : 8u;
    uint32_t step;
    s->Lines = bounded(s->Lines, 1, f->ExposureMax);
    s->Gain = bounded(s->Gain, f->GainMin, f->GainMax);
    step = (s->Lines + 15) / 16;
    if (m->Y < 164) {
        if (s->Lines < f->ExposureMax) s->Lines = bounded(s->Lines + step, 1, f->ExposureMax);
        else s->Gain = bounded(s->Gain + gainStep, f->GainMin, f->GainMax);
    } else if (m->Y > 182) {
        if (s->Gain > f->GainMin) s->Gain = s->Gain > f->GainMin + gainStep ? s->Gain - gainStep : f->GainMin;
        else s->Lines = bounded(s->Lines - step, 1, f->ExposureMax);
    }
    s->Green = 4096;
    if (m->R >= 8 && m->B >= 8 && m->G >= 8 && m->R < 930 && m->B < 930 && m->G < 930) {
        s->Red = smooth_gain(s->Red, m->G, m->R);
        s->Blue = smooth_gain(s->Blue, m->G, m->B);
    }
}
