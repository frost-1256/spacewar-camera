// SPDX-License-Identifier: MIT
//
// The buffer of a capture: patterns before, findings afterwards. Plain memory, no registers.
#include "epicam_internal.h"

#define GUARD64     (0x0101010101010101ull * EPC_GUARD_BYTE)
#define SENTINEL64  (0x0101010101010101ull * EPC_SENTINEL_BYTE)

static void fill(uint8_t* at, uint32_t bytes, uint64_t pattern)
{
    uint64_t* words = (uint64_t*)(void*)at;
    uint32_t i;
    for (i = 0; i < bytes / 8; ++i) words[i] = pattern;
}

void epc_buffer_prepare(uint8_t* buffer, const struct epc_layout* layout)
{
    fill(buffer, EPC_HEADER_SIZE + EPC_GUARD_SIZE, GUARD64);
    fill(buffer + EPC_FRAME_OFFSET, layout->Room, SENTINEL64);
    fill(buffer + EPC_FRAME_OFFSET + layout->Room, layout->Tail, GUARD64);
}

static uint32_t count_bad(const uint8_t* buffer, uint32_t from, uint32_t bytes, uint32_t* first, uint32_t* last)
{
    const uint64_t* words = (const uint64_t*)(const void*)(buffer + from);
    uint32_t i, k, bad = 0;
    for (i = 0; i < bytes / 8; ++i) {
        const uint64_t word = words[i];
        if (word == GUARD64) continue;
        for (k = 0; k < 8; ++k) {
            if ((uint8_t)(word >> 8 * k) == EPC_GUARD_BYTE) continue;
            ++bad;
            if (*first == 0xFFFFFFFF) *first = from + 8 * i + k;
            *last = from + 8 * i + k;
        }
    }
    return bad;
}

void epc_buffer_check(const uint8_t* buffer, const struct epc_layout* layout, uint32_t frameBytes, struct epc_frame_check* out)
{
    const uint64_t* words = (const uint64_t*)(const void*)(buffer + EPC_FRAME_OFFSET);
    const uint64_t start = words[0];
    uint32_t i;
    out->HeaderFirst = out->HeaderLast = out->FirstBad = out->LastBad = 0xFFFFFFFF;
    out->HeaderChanged = count_bad(buffer, 0, EPC_HEADER_SIZE, &out->HeaderFirst, &out->HeaderLast);
    for (i = 0; i < sizeof(out->Header); ++i) out->Header[i] = buffer[i];
    out->HeadBad = count_bad(buffer, EPC_HEADER_SIZE, EPC_GUARD_SIZE, &out->FirstBad, &out->LastBad);
    out->TailBad = count_bad(buffer, EPC_FRAME_OFFSET + layout->Room, layout->Tail, &out->FirstBad, &out->LastBad);
    for (i = 0; i < sizeof(out->BadBytes); ++i)         // the last ones may lie behind the end of the buffer
        out->BadBytes[i] = out->FirstBad != 0xFFFFFFFF && out->FirstBad + i < layout->Size ? buffer[out->FirstBad + i] : 0;
    out->WrittenEnd = 0;
    out->UntouchedWords = 0;
    out->Constant = 1;
    for (i = 0; i < layout->Room / 8; ++i) {
        const uint64_t word = words[i];
        if (word != SENTINEL64) out->WrittenEnd = 8 * (i + 1);
        if (i >= frameBytes / 8) continue;
        if (word == SENTINEL64) ++out->UntouchedWords;
        if (word != start) out->Constant = 0;
    }
}
