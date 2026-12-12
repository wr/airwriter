#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The ribbon's tone curves, from a measured print chart.

  python3 curves.py chart.csv ribbon_tone.h [--had OLD.h]

chart.csv is measure.py's, from a chart printed with no curve, or with --had the
ribbon_tone.h the board that printed it was built with: each step was then screened as that
table has it, not as the chart asked, and a new curve made without saying so would undo the
old one. For each ink the chart says how much of the paper a tint asked for really covers.
A tint of t (0 none, 1 solid) is to cover want(t) of the paper: halfway, in printed lightness,
between the true tone and the SE/30's MacPalette print. The true tone leaves 1 - t of the light
in sRGB's terms, lin(1 - t) of the light itself, so it covers 1 - lin(1 - t); printed, it came
out flat and gray. MacPalette leaves light tints as bare paper and lifts the mids, with more
contrast and less true colour. The curve is what to ask for so that a tint covers want(t).
"""
import csv, re, sys
import numpy as np

INKS = {"K": None, "C": 0, "M": 1, "Y": 2}


def lin(v):
    v = np.asarray(v, float)
    return np.where(v <= 0.04045, v / 12.92, ((v + 0.055) / 1.055) ** 2.4)


# MacPalette's coverage for a tint, read off a photo the SE/30 printed with it, scanned beside
# the original (2026-12-11), and how much of the light the ribbon's darkest mix takes away there.
MAC_T = (0, .18, .224, .333, .43, .534, .723, .81, 1)
MAC_COVER = (0, 0, .06, .17, .31, .47, .78, .86, 1)
DARKEST = 0.845


def lstar(y):
    return np.where(y > 0.008856, 116 * np.cbrt(y) - 16, 903.3 * y)


def y_of(l):
    return np.where(l > 8, ((l + 16) / 116) ** 3, l / 903.3)


def want(t):
    """How much of the paper a tint t should cover: the mean, in printed L*, of the true tone's
    coverage and MacPalette's."""
    true, mac = 1 - lin(1 - t), np.interp(t, MAC_T, MAC_COVER)
    l = (lstar(1 - DARKEST * true) + lstar(1 - DARKEST * mac)) / 2
    return np.clip((1 - y_of(l)) / DARKEST, 0, 1)


NAMES = {"K": "IW_BLACK", "C": "IW_CYAN", "M": "IW_MAGENTA", "Y": "IW_YELLOW"}


def had(path):
    """{ink: 256 plane values} from a ribbon_tone.h."""
    text = open(path).read()
    out = {}
    for ink, name in NAMES.items():
        m = re.search(r"\[" + name + r"\]\s*=\s*\{([^}]*)\}", text)
        v = [int(n) for n in re.findall(r"\d+", m.group(1))] if m else []
        if len(v) != 256:
            sys.exit(f"curves: {path} has no 256-entry table for {name}")
        out[ink] = np.array(v)
    return out


def measured(path, old=None):
    """{ink: (screened 0..1, covered 0..1)}, covered never falling. `old` is the table the
    chart was printed through, if any: a step asked is then the tint that table screened."""
    rows = {}
    for r in csv.DictReader(open(path)):
        if r["group"] == "ink" and r["row"] in INKS:
            rows.setdefault(r["row"], []).append(r)
    out = {}
    for ink, rs in rows.items():
        rs.sort(key=lambda r: int(r["step"]))
        ask = np.array([int(r["step"]) / 100 for r in rs])
        if old is not None:                               # plane value 255 is no ink, 0 solid
            ask = (255 - old[ink][np.rint(255 - 255 * ask).astype(int)]) / 255
        if INKS[ink] is None:
            light = np.array([float(r["lightness"]) for r in rs])
        else:
            col = ("printed_r", "printed_g", "printed_b")[INKS[ink]]
            light = lin(np.array([int(r[col]) for r in rs]) / 255)
        span = light[0] - light[-1]
        if not np.all(np.isfinite(light)) or span <= 0.02:
            sys.exit(f"curves: {ink}'s solid patch is no darker than its paper; "
                     "did that ink print, and is this the right scan?")
        cover = (light[0] - light) / span
        cover = np.maximum.accumulate(np.clip(cover, 0, 1))
        cover += np.arange(len(cover)) * 1e-6             # no flats, so it can be read backwards
        out[ink] = (ask, cover / cover[-1])
    return out


def curve(ask, cover):
    """256 plane values in, 256 out: 255 is no ink, 0 is solid."""
    t = (255 - np.arange(256)) / 255                      # the tint asked for
    need = np.interp(want(t), cover, ask)
    out = np.rint(255 - 255 * need).astype(int)
    out[255], out[0] = 255, 0
    return out


if __name__ == "__main__":
    args = sys.argv[1:]
    old = None
    if "--had" in args:
        i = args.index("--had")
        if i + 1 >= len(args):
            sys.exit(__doc__)
        old = had(args[i + 1])
        del args[i:i + 2]
    if len(args) != 2:
        sys.exit(__doc__)
    m = measured(args[0], old)
    if set(m) != set(INKS):
        sys.exit(f"curves: {args[0]} has no steps for {', '.join(sorted(set(INKS) - set(m)))}")
    for ink, (ask, cover) in m.items():
        if np.any(np.diff(ask) < 0):
            sys.exit(f"curves: {ink}'s steps do not rise through the old table")
    curves = {ink: curve(*m[ink]) for ink in m}           # all made before the file is opened
    with open(args[1], "w") as f:
        f.write("// SPDX-License-Identifier: GPL-3.0-or-later\n"
                "// The colour ribbon's tone curves, one per ink: the plane value to screen for the one\n"
                "// asked (255 no ink, 0 solid). Made by tools/chart/curves.py from a measured print\n"
                "// chart; never edited by hand.\n#pragma once\n#include <stdint.h>\n\n"
                "static const uint8_t ribbon_tone[4][256] = {    // by iw_ink_t\n")
        for name in ("IW_BLACK", "IW_CYAN", "IW_MAGENTA", "IW_YELLOW"):
            ink = {v: k for k, v in NAMES.items()}[name]
            c = curves[ink]
            f.write(f"    [{name}] = {{\n")
            for i in range(0, 256, 16):
                f.write("        " + ", ".join(f"{v:3d}" for v in c[i:i + 16]) + ",\n")
            f.write("    },\n")
            print(ink, "asked 10 20 30 50 70 90% ->",
                  " ".join(f"{100 * (255 - c[255 - round(2.55 * s)]) / 255:.0f}" for s in (10, 20, 30, 50, 70, 90)))
        f.write("};\n")
