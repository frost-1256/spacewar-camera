// SPDX-License-Identifier: MIT
//
// Every supported mode, by profile. Profiles 0 to 2 are the live-proven default modes of sensors 0 to 2.
// Written by tests/make_sensor_tables.py; do not edit.
#include "epicam_core.h"

// {width, height, bytes per line, longest exposure, lowest and highest gain}. Gain 0 of the Sony sensors and 0x20 of the
// Samsung sensor are 1x.
const struct epc_format epc_format_table[EPC_PROFILE_COUNT] = {
    {2304, 1728, 2880, 0x06EC, 0x00, 0x03C0},
    {2048, 1152, 2560, 0x0840, 0x00, 0x03C0},
    {2032, 1536, 2540, 0x1030, 0x20, 0x0200},
    {2304, 1296, 2880, 0x053E, 0x00, 0x03C0},
    {4608, 3456, 5760, 0x0DA6, 0x00, 0x03C0},
    {3840, 2160, 4800, 0x08B4, 0x00, 0x03C0},
    {4096, 3072, 5120, 0x0C3C, 0x00, 0x03C0},
    {4096, 2304, 5120, 0x0E68, 0x00, 0x03C0},
    {2048, 1152, 2560, 0x0CC8, 0x00, 0x03C0},
    {8192, 6144, 10240, 0x187A, 0x00, 0x03C0},
    {4080, 2296, 5100, 0x0C0A, 0x20, 0x0200},
    {4080, 3072, 5100, 0x0C4A, 0x20, 0x0200},
    {3840, 2160, 4800, 0x08D8, 0x20, 0x0200},
    {8160, 6144, 10200, 0x18F6, 0x20, 0x0200},
};

// {sensor, stock mode, line and frame length that the registers hold, settle count, pixels per second, exposure of the table,
//  microseconds per frame, longest gap between two looks, software Quad-Bayer}
const struct epc_mode_info epc_mode_table[EPC_PROFILE_COUNT] = {
    {EPC_FRONT, 1, 2560, 1790, 21, 129536000, 0x06EC, 33333, 32000, 0},
    {EPC_WIDE, 3, 26448, 2128, 26, 211766400, 0x0820, 33311, 32000, 0},
    {EPC_UW, 4, 4784, 4152, 27, 322560000, 0x0100, 33256, 32000, 0},
    {EPC_FRONT, 2, 2560, 1360, 21, 98304000, 0x053E, 33311, 31978, 0},
    {EPC_FRONT, 0, 5120, 3512, 17, 512512000, 0x0DA6, 33333, 31999, 1},
    {EPC_WIDE, 5, 31232, 2276, 26, 380851200, 0x08B4, 33223, 31894, 0},
    {EPC_WIDE, 1, 15616, 3180, 26, 676339200, 0x0C3C, 33223, 31894, 0},
    {EPC_WIDE, 4, 15616, 3736, 26, 1352678400, 0x0E68, 16611, 15946, 0},
    {EPC_WIDE, 6, 8816, 3320, 26, 1388793600, 0x0CC8, 8333, 7999, 0},
    {EPC_WIDE, 0, 11552, 6314, 33, 1352780000, 0x187A, 41667, 40000, 0},
    {EPC_UW, 2, 6016, 3092, 27, 491520000, 0x0100, 33333, 31999, 0},
    {EPC_UW, 1, 5888, 3156, 27, 542720000, 0x0100, 33333, 31999, 0},
    {EPC_UW, 3, 4096, 2274, 26, 696320000, 0x0100, 16664, 15997, 0},
    {EPC_UW, 0, 8688, 6400, 27, 558400000, 0x0100, 66667, 64000, 1},
};
