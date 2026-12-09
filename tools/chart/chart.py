#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The print chart: one page that says how a printer and a screen print any picture.

  python3 chart.py chart.urf [chart.png]

Writes the page as Apple raster (8 in wide at 144 dpi, sRGB), the same page as a PNG, and
chart.json beside it: every patch's name, place and colour, which measure.py reads.

What is on it, top to bottom:
  inks      each ink alone, and each pair over each other, from 0 to 100%: how dark and what
            colour a tint really prints (dot gain, the ribbon's real colours)
  shades    six pure colours and three soft ones, each from full strength down to black:
            where black should come in, and whether a dark colour keeps its hue
  colours   24 everyday colours (skin, sky, leaves, grays): the ColorChecker's values
  sweeps    smooth ramps of gray and of every hue: the screen's grain, banding, steps
  detail    line pairs, a checker, a star, text in sizes and colours, and one line drawn in
            all four inks: sharpness, and whether the inks land on each other
Four black squares at the corners let measure.py find the page in a photo.
"""
import colorsys, json, struct, sys
from PIL import Image, ImageDraw, ImageFont

W, DPI = 1152, 144
LEAD = 144                       # blank: a board's top margin may drop most of the first inch
X0, PW, GAP, NC = 96, 74, 6, 12  # the grid: 12 patches of 74 px, 6 px apart
PH, VGAP = 40, 4                 # 20 printed rows a patch, 2 between
GRIDW = NC * (PW + GAP) - GAP
STEPS = [0, 5, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100]
FID = 48                         # the corner squares

CHECKER = [
    ("dark skin", 115, 82, 68), ("light skin", 194, 150, 130), ("blue sky", 98, 122, 157),
    ("foliage", 87, 108, 67), ("blue flower", 133, 128, 177), ("bluish green", 103, 189, 170),
    ("orange", 214, 126, 44), ("purplish blue", 80, 91, 166), ("moderate red", 193, 90, 99),
    ("purple", 94, 60, 108), ("yellow green", 157, 188, 64), ("orange yellow", 224, 163, 46),
    ("blue", 56, 61, 150), ("green", 70, 148, 73), ("red", 175, 54, 60),
    ("yellow", 231, 199, 31), ("magenta", 187, 86, 149), ("cyan", 8, 133, 161),
    ("white", 243, 243, 242), ("gray 8", 200, 200, 200), ("gray 6.5", 160, 160, 160),
    ("gray 5", 122, 122, 121), ("gray 3.5", 85, 85, 85), ("black", 52, 52, 52),
]


def font(px):
    for path in ("/System/Library/Fonts/Helvetica.ttc", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"):
        try:
            return ImageFont.truetype(path, px)
        except OSError:
            pass
    return ImageFont.load_default()


def build():
    patches = []
    rows = []                                           # (label, [rgb] * NC, group)

    def ink(c, m, y):                                   # which channels this ink row takes away
        return [tuple(round(255 * (1 - s / 100)) if on else 255 for on in (c, m, y)) for s in STEPS]

    rows += [("K", ink(1, 1, 1), "ink"), ("C", ink(1, 0, 0), "ink"), ("M", ink(0, 1, 0), "ink"),
             ("Y", ink(0, 0, 1), "ink"), ("M+Y", ink(0, 1, 1), "ink"), ("C+Y", ink(1, 0, 1), "ink"),
             ("C+M", ink(1, 1, 0), "ink")]

    def shade(rgb):                                     # full strength down to black
        return [tuple(round(ch * (1 - s / 100)) for ch in rgb) for s in STEPS]

    for name, rgb in (("red", (255, 0, 0)), ("yellow", (255, 255, 0)), ("green", (0, 255, 0)),
                      ("cyan", (0, 255, 255)), ("blue", (0, 0, 255)), ("magenta", (255, 0, 255)),
                      ("skin", (255, 180, 130)), ("sky", (120, 170, 255)), ("leaf", (140, 200, 80))):
        rows.append((name, shade(rgb), "shade"))
    rows.append(("", [c[1:] for c in CHECKER[:12]], "colour"))
    rows.append(("", [c[1:] for c in CHECKER[12:]], "colour"))

    H_GRID = len(rows) * (PH + VGAP)
    SWEEP_H, N_SWEEP = 32, 4
    DETAIL_H = 190
    top = LEAD + FID + 8
    y_sweep = top + 26 + H_GRID + 8
    y_detail = y_sweep + N_SWEEP * (SWEEP_H + VGAP) + 10
    H = y_detail + DETAIL_H + 8 + FID + 8

    im = Image.new("RGB", (W, H), "white")
    d = ImageDraw.Draw(im)
    small, tiny = font(15), font(13)

    fids = [(24, LEAD), (W - 24 - FID, LEAD), (24, H - 8 - FID), (W - 24 - FID, H - 8 - FID)]
    for x, y in fids:
        d.rectangle((x, y, x + FID - 1, y + FID - 1), fill="black")
    d.text((X0, LEAD + 4), "AirWriter print chart 1", font=font(22), fill="black")
    d.text((X0 + 300, LEAD + 10), "screen ________  gain ____  build ________________", font=small, fill="black")

    y = top + 8
    for i, s in enumerate(STEPS):
        d.text((X0 + i * (PW + GAP) + 22, y), str(s), font=tiny, fill="black")
    y += 18
    ci = 0
    for label, cols, group in rows:
        if label:
            d.text((X0 - 6 - d.textlength(label, font=tiny), y + 12), label, font=tiny, fill="black")
        for i, rgb in enumerate(cols):
            x = X0 + i * (PW + GAP)
            d.rectangle((x, y, x + PW - 1, y + PH - 1), fill=rgb)
            if group == "colour":
                name = CHECKER[ci][0]
                ci += 1
            else:
                name = f"{label} {STEPS[i]}"
            patches.append({"name": name, "group": group, "row": label, "step": STEPS[i] if group != "colour" else None,
                            "x": x, "y": y, "w": PW, "h": PH, "rgb": list(rgb)})
        y += PH + VGAP

    # sweeps: every value of gray, then every hue at full strength, soft, and dark
    y = y_sweep
    px = im.load()
    for n, (label, fn) in enumerate((
            ("gray", lambda t: (round(255 * (1 - t)),) * 3),
            ("hue", lambda t: tuple(round(255 * v) for v in colorsys.hsv_to_rgb(t, 1, 1))),
            ("soft", lambda t: tuple(round(255 * v) for v in colorsys.hsv_to_rgb(t, 0.4, 1))),
            ("dark", lambda t: tuple(round(255 * v) for v in colorsys.hsv_to_rgb(t, 1, 0.45))))):
        d.text((X0 - 6 - d.textlength(label, font=tiny), y + 8), label, font=tiny, fill="black")
        for x in range(GRIDW):
            rgb = fn(x / (GRIDW - 1))
            for yy in range(SWEEP_H):
                px[X0 + x, y + yy] = rgb
        y += SWEEP_H + VGAP

    # detail
    y = y_detail
    x = X0
    BW, BH = 60, 56
    for period in (2, 4, 6, 8):                         # upright lines: 1, 2, 3, 4 dots on, as many off
        for xx in range(BW):
            if xx % period < period // 2:
                d.line((x + xx, y, x + xx, y + BH - 1), fill="black")
        d.text((x, y + BH + 2), f"{period // 2}", font=tiny, fill="black")
        x += BW + 10
    for period in (4, 8, 12):                           # level lines: 1, 2, 3 printed rows on and off
        for yy in range(BH):
            if yy % period < period // 2:
                d.line((x, y + yy, x + BW - 1, y + yy), fill="black")
        d.text((x, y + BH + 2), f"{period // 4}", font=tiny, fill="black")
        x += BW + 10
    for yy in range(BH):                                # a checker of single printed dots
        for xx in range(BW):
            if (xx + yy // 2) % 2 == 0:
                px[x + xx, y + yy] = (0, 0, 0)
    d.text((x, y + BH + 2), "dots", font=tiny, fill="black")
    x += BW + 10
    for yy in range(BH):                                # a slope: 1 in 8
        for xx in range(BW):
            if (xx + yy * 4) % 16 < 2:
                px[x + xx, y + yy] = (0, 0, 0)
    d.text((x, y + BH + 2), "slope", font=tiny, fill="black")
    x += BW + 16

    # one upright and one level line, a quarter in each ink: a jog is the inks out of step
    inks = [(0, 0, 0), (0, 255, 255), (255, 0, 255), (255, 255, 0)]
    for q, rgb in enumerate(inks):
        d.rectangle((x + 30, y + q * 14, x + 31, y + q * 14 + 13), fill=rgb)
        d.rectangle((x + 70 + q * 18, y + 26, x + 70 + q * 18 + 17, y + 29), fill=rgb)
    d.text((x + 10, y + BH + 2), "K C M Y in line", font=tiny, fill="black")
    x += 160

    import math                                         # a star: where its spokes run together
    cx, cy, r = x + 80, y + 80, 78
    for k in range(0, 48, 2):
        a0, a1 = k * math.tau / 48, (k + 1) * math.tau / 48
        d.polygon((cx, cy, cx + r * math.cos(a0), cy + r * math.sin(a0),
                   cx + r * math.cos(a1), cy + r * math.sin(a1)), fill="black")

    ty = y + BH + 26
    for pt in (6, 8, 10, 12):
        f = font(pt * 2)
        d.text((X0, ty), f"{pt} pt  Hamburgefonstiv 0123456789", font=f, fill="black")
        ty += pt * 2 + 5
    tx = X0 + 430
    ty = y + BH + 26
    f = font(20)
    for word, rgb in (("cyan", (0, 255, 255)), ("magenta", (255, 0, 255)), ("red", (255, 0, 0)),
                      ("blue", (0, 0, 255)), ("green", (0, 255, 0))):
        d.text((tx, ty), f"10 pt in {word}", font=f, fill=rgb)
        ty += 22
    d.rectangle((tx + 190, y + BH + 26, tx + 370, y + BH + 26 + 60), fill="black")
    d.text((tx + 198, y + BH + 30), "8 pt on black", font=font(16), fill="white")
    d.text((tx + 198, y + BH + 54), "12 pt on black", font=font(24), fill="white")

    return im, {"w": W, "h": H, "dpi": DPI, "fid": FID, "fids": fids, "patches": patches}


def write_urf(im, path):
    w, h = im.size
    px = im.tobytes()
    out = bytearray(b"UNIRAST\0" + struct.pack(">I", 1))
    hdr = bytearray(32)
    hdr[0], hdr[1] = 24, 1
    struct.pack_into(">III", hdr, 12, w, h, DPI)
    out += hdr
    white = bytes((255, 255, 255))
    for y in range(h):
        row = px[y * w * 3:(y + 1) * w * 3]
        out.append(0)
        if row == white * w:
            for x in range(0, w, 128):
                out.append(127)
                out += white
            continue
        x = 0
        while x < w:
            n = min(128, w - x)
            out.append(257 - n)
            out += row[x * 3:(x + n) * 3]
            x += n
    open(path, "wb").write(bytes(out))


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    im, layout = build()
    urf = sys.argv[1]
    write_urf(im, urf)
    im.save(sys.argv[2] if len(sys.argv) > 2 else urf.rsplit(".", 1)[0] + ".png")
    json.dump(layout, open(urf.rsplit(".", 1)[0] + ".json", "w"), indent=1)
    print(f"{urf}: {im.width} x {im.height} dots, {im.height / DPI:.2f} in tall, {len(layout['patches'])} patches")
