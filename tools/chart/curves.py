#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The ribbon's tone curves, from a measured print chart.

  python3 curves.py chart.csv ribbon_tone.h

chart.csv is measure.py's, from a chart printed with no curve (or with --had OLD.h's, to
refine one). For each ink the chart says how much of the paper a tint asked for really covers.
A tint of t (0 none, 1 solid) should leave 1 - t of the light in sRGB's terms, which is
lin(1 - t) of the light itself, so it should cover 1 - lin(1 - t) of the paper. The curve is
what to ask for so that it does.
"""
import csv, sys
import numpy as np

INKS = {"K": None, "C": 0, "M": 1, "Y": 2}


def lin(v):
    v = np.asarray(v, float)
    return np.where(v <= 0.04045, v / 12.92, ((v + 0.055) / 1.055) ** 2.4)


def measured(path):
    """{ink: (asked 0..1, covered 0..1)}, covered never falling."""
    rows = {}
    for r in csv.DictReader(open(path)):
        if r["group"] == "ink" and r["row"] in INKS:
            rows.setdefault(r["row"], []).append(r)
    out = {}
    for ink, rs in rows.items():
        rs.sort(key=lambda r: int(r["step"]))
        ask = np.array([int(r["step"]) / 100 for r in rs])
        if INKS[ink] is None:
            light = np.array([float(r["lightness"]) for r in rs])
        else:
            col = ("printed_r", "printed_g", "printed_b")[INKS[ink]]
            light = lin(np.array([int(r[col]) for r in rs]) / 255)
        cover = (light[0] - light) / (light[0] - light[-1])
        cover = np.maximum.accumulate(np.clip(cover, 0, 1))
        cover += np.arange(len(cover)) * 1e-6             # no flats, so it can be read backwards
        out[ink] = (ask, cover / cover[-1])
    return out


def curve(ask, cover):
    """256 plane values in, 256 out: 255 is no ink, 0 is solid."""
    t = (255 - np.arange(256)) / 255                      # the tint asked for
    want = 1 - lin(1 - t)
    need = np.interp(want, cover, ask)
    out = np.rint(255 - 255 * need).astype(int)
    out[255], out[0] = 255, 0
    return out


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    m = measured(sys.argv[1])
    with open(sys.argv[2], "w") as f:
        f.write("// SPDX-License-Identifier: GPL-3.0-or-later\n"
                "// The colour ribbon's tone curves, one per ink: the plane value to screen for the one\n"
                "// asked (255 no ink, 0 solid). Made by tools/chart/curves.py from a measured print\n"
                "// chart; never edited by hand.\n#pragma once\n#include <stdint.h>\n\n"
                "static const uint8_t ribbon_tone[4][256] = {    // by iw_ink_t\n")
        for name in ("IW_BLACK", "IW_CYAN", "IW_MAGENTA", "IW_YELLOW"):
            ink = {"IW_BLACK": "K", "IW_CYAN": "C", "IW_MAGENTA": "M", "IW_YELLOW": "Y"}[name]
            c = curve(*m[ink])
            f.write(f"    [{name}] = {{\n")
            for i in range(0, 256, 16):
                f.write("        " + ", ".join(f"{v:3d}" for v in c[i:i + 16]) + ",\n")
            f.write("    },\n")
            print(ink, "asked 10 20 30 50 70 90% ->",
                  " ".join(f"{100 * (255 - c[255 - round(2.55 * s)]) / 255:.0f}" for s in (10, 20, 30, 50, 70, 90)))
        f.write("};\n")
