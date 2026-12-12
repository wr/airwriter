#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The black a colour takes for its depth on the ribbon, from a measured print chart.

  python3 black.py chart.csv ribbon_black.h [--had OLD.h]

A colour is to print as dark as a gray of the same lightness prints on the same chart, its
K row: as dark as a photo's grays are. The chart's shade rows take six pure colours (red,
yellow, green, cyan, blue, magenta) from full strength down to black, each step with the black
the split gave it, so each row says how far black darkens that colour on this ribbon. A curve
through each row, the colour's own inks less a part of what black covers, (pure - solid) *
cover^p with p fitted, says what black each brightness needs. Yellow's and magenta's inks are
light, so their darks need much more black than cyan's do.

No colour takes less black than W-1269's split gave every colour (deep, below), which kept a
dark green green (print chart 3, 2026-12-08), and a colour at full strength takes none.

Black's coverage of a tint t is taken as 1 - lin(1 - t), what ribbon_tone printed when chart 4
was made (W-1269). Since W-1275 ribbon_tone aims a tint at curves.want(t), lighter, and the black
here is a tint that goes through it as a gray's does. Measure a chart printed on a W-1275 board
with curves.want(t) as black's coverage before fitting this table again.

chart.csv is measure.py's. Without --had the chart is taken as printed by W-1269's split,
before there was a ribbon_black.h; with --had, OLD.h is the ribbon_black.h the board that
printed it was built with. The skin, sky and leaf rows are not fitted: the tool prints how near
the table, blended between hues as ink.c does, comes to what each of them needed.
"""
import csv, re, sys
import numpy as np

HUES = (("red", (255, 0, 0)), ("yellow", (255, 255, 0)), ("green", (0, 255, 0)),
        ("cyan", (0, 255, 255)), ("blue", (0, 0, 255)), ("magenta", (255, 0, 255)))
SOFT = (("skin", (255, 180, 130)), ("sky", (120, 170, 255)), ("leaf", (140, 200, 80)))
LUMA = np.array([0.2126, 0.7152, 0.0722])


def lin(v):
    v = np.asarray(v, float)
    return np.where(v <= 0.04045, v / 12.92, ((v + 0.055) / 1.055) ** 2.4)


def enc(v):
    v = np.clip(np.asarray(v, float), 0, 1)
    return np.where(v <= 0.0031308, v * 12.92, 1.055 * v ** (1 / 2.4) - 0.055)


def lstar(y):
    y = np.asarray(y, float)
    return np.where(y > 0.008856, 116 * np.cbrt(y) - 16, 903.3 * y)


def deep():
    """W-1269's black for a pure colour of largest channel mx: to cover (1 - mx)^2 of the
    page, asked of ribbon_tone as the tint that does."""
    out = np.zeros(256, int)
    for mx in range(256):
        d = 1 - mx / 255
        out[mx] = round(255 * (1 - float(enc(1 - d * d))))
    return out


def had(path):
    """{hue: 256 black amounts} from a ribbon_black.h."""
    with open(path) as f:
        text = f.read()
    body = re.search(r"ribbon_black\[6\]\[256\]\s*=\s*\{(.*)\};", text, re.S)
    v = [int(n) for n in re.findall(r"\b\d+\b", re.sub(r"//[^\n]*", "", body.group(1)))] if body else []
    if len(v) != 6 * 256:
        sys.exit(f"black: {path} has no 6 x 256 ribbon_black table")
    return {name: np.array(v[i * 256:(i + 1) * 256]) for i, (name, _) in enumerate(HUES)}


def black_of(rgb, table):
    """The black the split asks for, 0..1, as ink.c's split does it."""
    r, g, b = rgb
    mx, mn = max(rgb), min(rgb)
    if mx == 0:
        return 1.0
    return ((255 - mx) * mn + kc_of(r, g, b, table) * (mx - mn) + mx // 2) // mx / 255


def kc_of(r, g, b, table):
    """A colour's black for its depth: its two nearest hues' tables, by its hue (ink.c hue_black)."""
    mx, mn = max(r, g, b), min(r, g, b)
    names = [n for n, _ in HUES]
    if mx == mn:
        return int(table[names[0]][mx])
    d = mx - mn
    if r == mx and b == mn:   h, f = 0, g - mn
    elif g == mx and b == mn: h, f = 1, mx - r
    elif g == mx and r == mn: h, f = 2, b - mn
    elif b == mx and r == mn: h, f = 3, mx - g
    elif b == mx and g == mn: h, f = 4, r - mn
    else:                     h, f = 5, mx - b
    a, z = int(table[names[h]][mx]), int(table[names[(h + 1) % 6]][mx])
    return (a * (d - f) + z * f + d // 2) // d


def read(path):
    with open(path, newline="") as f:
        rows = list(csv.DictReader(f))
    k = sorted((r for r in rows if r["group"] == "ink" and r["row"] == "K"), key=lambda r: int(r["step"]))
    if len(k) < 4:
        sys.exit(f"black: {path} has no K row")
    kt = np.array([int(r["step"]) / 100 for r in k])
    ky = np.minimum.accumulate(np.array([float(r["lightness"]) for r in k]))
    if not np.all(np.isfinite(ky)) or ky[0] - ky[-1] <= 0.02:
        sys.exit("black: the K row's solid patch is no darker than its paper; is this the right scan?")
    ky = ky - np.arange(len(ky)) * 1e-6                   # no flats, so it can be read backwards
    shades = {}
    for r in rows:
        if r["group"] == "shade":
            shades.setdefault(r["row"], []).append(r)
    for v in shades.values():
        v.sort(key=lambda r: int(r["step"]))
    return kt, ky, shades


def fit(steps, colour, table, cover):
    """(pure, solid, p) for a shade row: its lightness by the black asked, the colour's own
    inks less (pure - solid) * cover(black)^p."""
    rgbs = [[round(c * (1 - int(r["step"]) / 100)) for c in colour] for r in steps]
    k = np.array([black_of(x, table) for x in rgbs])
    y = np.array([float(r["lightness"]) for r in steps])
    if not np.all(np.isfinite(y)):
        sys.exit(f"black: the {steps[0]['row']} row has patches that did not read")
    pure, solid = y[k == k[0]].mean(), y[-1]
    if pure - solid <= 0.02:
        sys.exit(f"black: the {steps[0]['row']} row's black is no darker than its colour; "
                 "did black print, and is this the right scan?")
    best = None
    for p in np.linspace(0.3, 3, 271):
        e = lstar(pure - (pure - solid) * cover(k[:-1]) ** p) - lstar(y[:-1])
        s = float((e ** 2).mean())
        if best is None or s < best[0]:
            best = (s, p)
    return pure, solid, best[1], best[0] ** 0.5, rgbs, k


def need(pure, solid, p, target, uncover):
    """The black for a lightness `target` on a row fitted as (pure, solid, p)."""
    if target >= pure:
        return 0.0
    return uncover(min(1.0, ((pure - target) / (pure - solid)) ** (1 / p)))


def make(path, old=None):
    kt, ky, shades = read(path)
    floor = deep()
    table = old if old is not None else {n: floor for n, _ in HUES}
    cover = lambda k: np.clip((ky[0] - np.interp(k, kt, ky)) / (ky[0] - ky[-1]), 0, 1)
    grid = np.linspace(0, 1, 1001)
    uncover = lambda c: float(np.interp(c, cover(grid), grid))
    gray = lambda y: float(np.interp(1 - float(enc(y)), kt, ky))   # what a gray of light y printed
    out, report = {}, []
    for name, colour in HUES:
        if name not in shades or len(shades[name]) < 6:
            sys.exit(f"black: {path} has no {name} shade row")
        pure, solid, p, rms, _, _ = fit(shades[name], colour, table, cover)
        lum = float(lin(np.array(colour) / 255) @ LUMA)
        t = np.array([need(pure, solid, p, gray(float(lin(mx / 255)) * lum), uncover) for mx in range(256)])
        t = np.maximum.accumulate(t[::-1])[::-1]          # a darker colour never takes less
        v = np.maximum(np.rint(255 * t).astype(int), floor)
        v[255], v[0] = 0, 255
        out[name] = v
        report.append(f"{name:8} p {p:4.2f}, fit within {rms:3.1f} L*; black at mx 204 153 128 77 51: "
                      + " ".join(f"{100 * v[m] / 255:3.0f}%" for m in (204, 153, 128, 77, 51)))
    for name, colour in SOFT:                             # how near the blend comes, unfitted
        if name not in shades:
            continue
        pure, solid, p, _, rgbs, _ = fit(shades[name], colour, table, cover)
        miss = []
        for x in rgbs[3:-2]:                              # steps 20 to 80
            want = need(pure, solid, p, gray(float(lin(np.array(x) / 255) @ LUMA)), uncover)
            miss.append(100 * (black_of(x, out) - want))
        report.append(f"{name:8} the blend gives {np.mean(miss):+4.0f}% black against what it needed "
                      f"(steps 20 to 80, worst {max(miss, key=abs):+3.0f}%)")
    return out, report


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
    out, report = make(args[0], old)                     # all made before the file is opened
    with open(args[1], "w") as f:
        f.write("// SPDX-License-Identifier: GPL-3.0-or-later\n"
                "// The black a colour takes for its depth on the colour ribbon (ink.c split): for each of\n"
                "// six hues, by a pure colour's largest channel mx, the black to ask for, 0 none to 255\n"
                "// solid. Made by tools/chart/black.py from a measured print chart; never edited by hand.\n"
                "#pragma once\n#include <stdint.h>\n\n"
                "static const uint8_t ribbon_black[6][256] = {    // red, yellow, green, cyan, blue, magenta\n")
        for name, _ in HUES:
            f.write(f"    {{  // {name}\n")
            for i in range(0, 256, 16):
                f.write("        " + ", ".join(f"{v:3d}" for v in out[name][i:i + 16]) + ",\n")
            f.write("    },\n")
        f.write("};\n")
    print("\n".join(report))
