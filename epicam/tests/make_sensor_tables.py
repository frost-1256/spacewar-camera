# SPDX-License-Identifier: MIT
"""Writes src/core/epicam_{imx471,s5kjn1,imx766}_tables.c and epicam_modes.c from the sensor module files of the phone
(specification, section 2).

    python make_sensor_tables.py [--check] <directory with com.qti.sensormodule.abra_*.bin>

--check writes nothing: every register, delay and number of the files on disk has to be what the module files say.
"""
import pathlib
import struct
import sys

SENSORS = {     # file: modules, sensor, default mode, all modes, size of init, vertical blanking kept free of exposure, gains
    "imx471": (("qtech_imx471_front", "truly_imx471_front"), "EPC_FRONT", 1, (1, 2, 0), 54, (0x00, 0x03C0),
               "IMX471, front camera: register values of the phone's own sensor module file, the same for both module makers."),
    "imx766": (("qtech_imx766_wide",), "EPC_WIDE", 3, (3, 5, 1, 4, 6, 0), 737, (0x00, 0x03C0),
               "IMX766, rear wide camera: register values of the phone's own sensor module file."),
    "s5kjn1": (("qtech_s5kjn1_uw",), "EPC_UW", 4, (4, 2, 1, 3, 0), 35, (0x20, 0x0200),
               "S5KJN1, rear ultrawide camera: register values of the phone's own sensor module file."),
}
# The live-proven modes keep the limits that they were proven with.
DEFAULT_EXPOSURE_MAX = {"imx471": 0x06EC, "imx766": 0x0840, "s5kjn1": 0x1030}
DEFAULT_GAP_US = 32000
# Measured on the phone where the file says something else: 30.00 instead of 24 frames per second.
MEASURED_FPS = {("imx471", 0): 30.0}
CPHY_FIRST_RATE = 5_700_000_000         # data_rate_delta_table_1_2_1: above this other PHY values would be needed


def read(path, name, indices):
    b = path.read_bytes()
    u = lambda i: struct.unpack_from("<I", b, i)[0]
    assert b.startswith(b"QTI Chromatix Header") and u(28) == len(b) and u(172) == 204 and u(176) % 56 == 0
    table = {}
    for i in range(u(172), u(172) + u(176), 56):
        start = u(184) + u(i + 48)
        table[u(i)] = (b[i + 4:i + 36].split(b"\0")[0].decode(), b[start:start + u(i + 52)])

    def words(key, kind):
        assert table[key][0] == kind
        return [x for x, in struct.iter_unpack("<I", table[key][1])]

    def one(kind):
        key, = [k for k, v in table.items() if v[0] == kind]
        return key

    def registers(key, count):
        v = words(key, "regSetting")
        assert len(v) == 10 * count
        rows = []
        for i in range(0, len(v), 10):
            slave, _, register, number, data, address, width, op, delayed, delay = v[i:i + 10]
            values = words(data, "registerData")
            us, = words(delay, "delayUs")
            assert (slave, address, delayed) == (0, 2, 1) and width in (1, 2) and len(values) == number and us < 65536
            assert (op, number) == (0, 1) or (op, number, width) == (1, 2, 2)           # op 1: several values behind one address
            assert all(x < 1 << 8 * width for x in values)
            rows.append((register, values, width, us))
        return rows

    def mode(index):
        m = words(one("resolutionData"), "resolutionData")[49 * index:49 * (index + 1)]
        rows = registers(m[24], m[23])
        stream = words(m[2], "streamConfiguration")[:8]                                 # VC, data type, x, y, width, height, bits, role
        held = {}
        for register, values, width, _ in rows:
            assert len(values) == 1
            held.update({register: values[0]} if width == 1 else {register: values[0] >> 8, register + 1: values[0] & 255})
        pair = lambda a: held[a] << 8 | held[a + 1]
        line, frame, width, height, exposure = (pair(a) for a in (0x342, 0x340, 0x34C, 0x34E, 0x202))
        assert stream[0] == 0 and stream[1] == 0x2B and stream[4:7] == [width, height, 10] and width % 4 == 0 and height % 2 == 0
        # The registers count: the S5KJN1 file names 5910 x 3158 for mode 1 and writes 5888 x 3156.
        assert abs(line - m[3]) * 200 <= m[3] and abs(frame - m[4]) * 200 <= m[4]
        cphy = m[20]
        assert (cphy, m[16]) == ((1, 3) if name == "imx766" else (0, 4))
        assert not cphy or m[7] * 10 // 3 <= CPHY_FIRST_RATE
        fps, = struct.unpack("<d", struct.pack("<II", *m[10:12]))
        # Live IMX766 comparison: type 1 delivers standard BGGR. Its
        # mode 0 enables sensor QSC, unlike the type 0 modules.
        quad = 0
        if index == 0:
            assert words(m[42], "capability") == [4] and m[39] == 1
            kind, = words(m[40], "RemosaicTypeInfo")
            assert kind == (1 if name == "imx766" else 0)
            quad = int(kind == 0)
        return rows, {"quad": quad, "width": width, "height": height, "line": line, "frame": frame, "settle": m[19], "clock": m[7], "fps": fps,
                      "lines": exposure}

    root = words(1, "sensorDriverData")
    _, count, key = words(one("initSettings"), "initSettings")
    arrays = {"init": registers(key, count), "stream_on": registers(root[83], 1), "stream_off": registers(root[85], 1),
              "hold": registers(root[87], 1), "release": registers(root[89], 1)}
    info = {}
    for i in indices:
        arrays[f"mode{i}"], info[i] = mode(i)
        info[i]["longest"] = info[i]["frame"] - root[58]                                # verticalOffset
    return arrays, info


def cell(register, values, width, us):
    if len(values) == 1:
        return f"{{0x{register:04X}, 0x{values[0]:0{2 * width}X}, {width}, {us}}},"
    return f"{{0x{register:04X}, 0x{values[0]:04X}, 4, {us}, 0x{values[1]:04X}}},"


def main():
    check = "--check" in sys.argv
    source = pathlib.Path([a for a in sys.argv[1:] if a != "--check"][0])
    target = pathlib.Path(__file__).resolve().parent.parent / "src" / "core"
    files, modes = {}, []
    for name, (modules, sensor, default, indices, init, gains, text) in SENSORS.items():
        both = [read(source / f"com.qti.sensormodule.abra_{m}.bin", name, indices) for m in modules]
        assert all(t == both[0] for t in both)
        tables, info = both[0]
        assert len(tables["init"]) == init and default == indices[0]
        arrays = ["init", f"mode{default}", "stream_on", "stream_off"] + (["hold", "release"] if name == "imx471" else []) + [f"mode{i}" for i in indices[1:]]
        out = ["// SPDX-License-Identifier: MIT", "//", "// " + text,
               "// Written by tests/make_sensor_tables.py; do not edit. {register, value, bytes, wait afterwards in us" + (", second value}" if name == "s5kjn1" else "}"),
               '#include "epicam_core.h"', ""]
        for array in arrays:
            rows = tables[array]
            out.append(f"const struct epc_sensor_register epc_{name}_{array}[{len(rows)}] = {{")
            cells = [cell(*row) for row in rows]
            out += ["    " + " ".join(cells[i:i + 5]) for i in range(0, len(cells), 5)]
            out.append("};")
        files[f"epicam_{name}_tables.c"] = out
        modes += [(i != default, name, sensor, i, info[i], gains) for i in indices]
    modes.sort(key=lambda m: m[0])                                                      # stable: the three defaults first
    out = ["// SPDX-License-Identifier: MIT", "//",
           "// Every supported mode, by profile. Profiles 0 to 2 are the live-proven default modes of sensors 0 to 2.",
           "// Written by tests/make_sensor_tables.py; do not edit.",
           '#include "epicam_core.h"', "",
           "// {width, height, bytes per line, longest exposure, lowest and highest gain}. Gain 0 of the Sony sensors and 0x20 of the",
           "// Samsung sensor are 1x.",
           "const struct epc_format epc_format_table[EPC_PROFILE_COUNT] = {"]
    for other, name, sensor, i, m, gains in modes:
        longest = m["longest"] if other else DEFAULT_EXPOSURE_MAX[name]
        out.append(f"    {{{m['width']}, {m['height']}, {m['width'] * 5 // 4}, 0x{longest:04X}, 0x{gains[0]:02X}, 0x{gains[1]:04X}}},")
    out += ["};", "",
            "// {sensor, stock mode, line and frame length that the registers hold, settle count, pixels per second, exposure of the table,",
            "//  microseconds per frame, longest gap between two looks, software Quad-Bayer}",
            "const struct epc_mode_info epc_mode_table[EPC_PROFILE_COUNT] = {"]
    for other, name, sensor, i, m, gains in modes:
        period = round(1000000 / MEASURED_FPS.get((name, i), m["fps"]))
        out.append(f"    {{{sensor}, {i}, {m['line']}, {m['frame']}, {m['settle']}, {m['clock']}, 0x{m['lines']:04X}, {period}, {period * 24 // 25 if other else DEFAULT_GAP_US}, {m['quad']}}},")
    out.append("};")
    files["epicam_modes.c"] = out
    for file, lines in files.items():
        text = "\n".join(lines) + "\n"
        if check:
            assert (target / file).read_text(encoding="utf-8") == text, file + " differs from the module files"
        else:
            (target / file).write_text(text, encoding="utf-8", newline="\n")
    print(f"{'equal' if check else 'written'}: {len(modes)} modes, {len(files)} files")


main()
