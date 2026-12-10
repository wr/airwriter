#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Read a photo of the printed chart (chart.py) and say what the printer did.

  python3 measure.py photo.jpg chart.json [out-prefix]

Finds the four corner squares, flattens the page, takes each patch's average colour in
linear light and divides by the paper beside it, so the light's colour and fall-off drop out.
Writes <prefix>.csv (every patch: asked and printed), <prefix>.png (the page flattened, to
look at the detail block) and prints a summary:

  inks     how much of the paper each tint really covers (dot gain), and each solid's colour
  shades   how light each step printed and how far its hue moved
  colours  the 24 everyday colours: lightness and hue beside what was asked

A phone photo is good enough to compare two prints taken the same way; it is not a
colorimeter. Keep the page flat, fill the frame, no flash, no shadow across it.
"""
import colorsys, csv, json, sys
import numpy as np
from PIL import Image


def lin(v):
    v = np.asarray(v, float) / 255
    return np.where(v <= 0.04045, v / 12.92, ((v + 0.055) / 1.055) ** 2.4)


def srgb(v):
    v = np.clip(np.asarray(v, float), 0, 1)
    return np.where(v <= 0.0031308, v * 12.92, 1.055 * v ** (1 / 2.4) - 0.055) * 255


def label(mask):
    """Connected blobs of a mask: a list of (ys, xs)."""
    try:
        from scipy import ndimage
        lab, n = ndimage.label(mask)
        idx = np.argsort(lab.ravel(), kind="stable")
        counts = np.bincount(lab.ravel(), minlength=n + 1)
        ends = np.cumsum(counts)
        return [np.unravel_index(idx[ends[i - 1]:ends[i]], mask.shape) for i in range(1, n + 1)]
    except ImportError:
        pass
    h, w = mask.shape
    seen = np.zeros_like(mask, bool)
    blobs = []
    for y0, x0 in zip(*np.nonzero(mask)):
        if seen[y0, x0]:
            continue
        stack, ys, xs = [(y0, x0)], [], []
        seen[y0, x0] = True
        while stack:
            y, x = stack.pop()
            ys.append(y)
            xs.append(x)
            for yy, xx in ((y + 1, x), (y - 1, x), (y, x + 1), (y, x - 1)):
                if 0 <= yy < h and 0 <= xx < w and mask[yy, xx] and not seen[yy, xx]:
                    seen[yy, xx] = True
                    stack.append((yy, xx))
        blobs.append((np.array(ys), np.array(xs)))
    return blobs


def find_squares(gray):
    """The four corner squares' centres in a small gray image, in no order."""
    paper = np.percentile(gray, 90)
    # chart.py's own picture ends at the page's edge, a few dots from its squares: give it the
    # paper a photo has round it, so a square there is still seen to stand on paper.
    edge = max(gray.shape) // 16
    gray = np.pad(gray, edge, constant_values=paper)
    h, w = gray.shape
    # A real square is printed in passes with paper showing between them, and its black is a
    # dark gray: blur the passes together before asking what is dark.
    b = max(3, max(h, w) // 140) | 1
    pad = np.pad(gray, b // 2, mode="edge")
    cum = np.cumsum(np.cumsum(pad, 0), 1)
    cum = np.pad(cum, ((1, 0), (1, 0)))
    gray = (cum[b:, b:] - cum[:-b, b:] - cum[b:, :-b] + cum[:-b, :-b]) / (b * b)
    dark = gray < 0.62 * paper
    found = []
    for ys, xs in label(dark):
        n = len(ys)
        if n < 30 or n > h * w * 0.01:
            continue
        cy, cx = ys.mean(), xs.mean()
        cov = np.cov(np.vstack((xs, ys)))
        ev = np.linalg.eigvalsh(cov)
        if ev[0] <= 0 or ev[1] / ev[0] > 1.6:            # not as wide as tall
            continue
        if not 0.85 < n / (12 * np.sqrt(ev[0] * ev[1])) < 1.03:   # not solid, or round (a hole: 1.05)
            continue
        side = np.sqrt(n)
        y0, y1 = int(cy - side * 1.1), int(cy + side * 1.1)
        x0, x1 = int(cx - side * 1.1), int(cx + side * 1.1)
        if y0 < 0 or x0 < 0 or y1 >= h or x1 >= w:
            continue
        ring = np.concatenate((gray[y0, x0:x1], gray[y1, x0:x1], gray[y0:y1, x0], gray[y0:y1, x1]))
        if np.median(ring) < 0.7 * paper:                 # not on paper
            continue
        found.append((n, cx - edge, cy - edge))
    found.sort(reverse=True)
    if len(found) < 4:
        sys.exit(f"measure: found {len(found)} of the 4 corner squares; is the whole chart in the photo?")
    # The corner squares are four alike, and no four alike on the page are farther apart. Not
    # the biggest dark shape and those like it: patches that touch can make a bigger square.
    best = None
    for big, _, _ in found:
        c = [(x, y) for n, x, y in found if big * 0.45 < n <= big]
        if len(c) < 4:
            continue
        if len(c) > 4:                                    # the four farthest from the middle
            mx, my = np.mean([p[0] for p in c]), np.mean([p[1] for p in c])
            c = sorted(c, key=lambda p: -((p[0] - mx) ** 2 + (p[1] - my) ** 2))[:4]
        mx, my = np.mean([p[0] for p in c]), np.mean([p[1] for p in c])
        r = sorted(c, key=lambda p: np.arctan2(p[1] - my, p[0] - mx))
        area = abs(sum(r[i][0] * r[(i + 1) % 4][1] - r[(i + 1) % 4][0] * r[i][1] for i in range(4))) / 2
        if best is None or area > best[0]:
            best = (area, c)
    if best is None:
        sys.exit("measure: the corner squares are not all alike; is the page flat and in frame?")
    return best[1]


def homography(src, dst):
    a, b = [], []
    for (x, y), (u, v) in zip(src, dst):
        a += [[x, y, 1, 0, 0, 0, -u * x, -u * y], [0, 0, 0, x, y, 1, -v * x, -v * y]]
        b += [u, v]
    hm = np.linalg.solve(np.array(a, float), np.array(b, float))
    return np.append(hm, 1).reshape(3, 3)


def to_photo(hm, x, y):
    p = hm @ np.vstack((np.ravel(x), np.ravel(y), np.ones(np.size(x))))
    return p[0] / p[2], p[1] / p[2]


class Page:
    def __init__(self, photo, layout, corners):
        self.img, self.layout = photo, layout
        f = layout["fid"]
        want = [(x + f / 2, y + f / 2) for x, y in layout["fids"]]      # TL TR BL BR
        self.hm = homography(want, corners)
        ys = np.arange(0, layout["h"], 4.0)
        self.wy = ys
        self.wl = np.array([self.raw(4, y, 16, 4) for y in ys])           # paper, far left
        self.wr = np.array([self.raw(layout["w"] - 20, y, 16, 4) for y in ys])
        for a in (self.wl, self.wr):                                      # a hole or a shadow: smooth over it
            for c in range(3):
                k = 25
                pad = np.pad(a[:, c], k, mode="edge")
                a[:, c] = np.array([np.percentile(pad[i:i + 2 * k + 1], 75) for i in range(len(a))])

    def raw(self, x, y, w, h):
        gx, gy = np.meshgrid(np.arange(x, x + w, 0.5), np.arange(y, y + h, 0.5))
        px, py = to_photo(self.hm, gx, gy)
        px = np.clip(np.rint(px).astype(int), 0, self.img.shape[1] - 1)
        py = np.clip(np.rint(py).astype(int), 0, self.img.shape[0] - 1)
        return self.img[py, px].mean(axis=0)

    def white(self, x, y):
        t = x / self.layout["w"]
        return np.array([np.interp(y, self.wy, self.wl[:, c]) * (1 - t) + np.interp(y, self.wy, self.wr[:, c]) * t
                         for c in range(3)])

    def patch(self, p):
        x, y, w, h = p["x"] + p["w"] * 0.2, p["y"] + p["h"] * 0.2, p["w"] * 0.6, p["h"] * 0.6
        return self.raw(x, y, w, h) / self.white(p["x"] + p["w"] / 2, p["y"] + p["h"] / 2)

    def flat(self):
        gx, gy = np.meshgrid(np.arange(self.layout["w"]), np.arange(self.layout["h"]))
        px, py = to_photo(self.hm, gx, gy)
        px = np.clip(np.rint(px).astype(int), 0, self.img.shape[1] - 1)
        py = np.clip(np.rint(py).astype(int), 0, self.img.shape[0] - 1)
        return self.img[py, px].reshape(self.layout["h"], self.layout["w"], 3)


def lum(rgb):
    return float(np.dot(rgb, (0.2126, 0.7152, 0.0722)))


def hue(rgb):
    return colorsys.rgb_to_hsv(*np.clip(rgb, 0, 1))[0] * 360


def hue_gap(a, b):
    return (a - b + 180) % 360 - 180


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    photo = Image.open(sys.argv[1]).convert("RGB")
    layout = json.load(open(sys.argv[2]))
    prefix = sys.argv[3] if len(sys.argv) > 3 else sys.argv[1].rsplit(".", 1)[0] + "-chart"
    img = lin(np.asarray(photo))
    k = max(1, max(photo.size) // 1000)
    small = np.asarray(photo.convert("L").resize((photo.width // k, photo.height // k), Image.BOX), float)
    cs = [(x * k, y * k) for x, y in find_squares(small)]

    # The squares in order round the page, then the turn that makes the patches fit best.
    mx, my = np.mean([c[0] for c in cs]), np.mean([c[1] for c in cs])
    ring = sorted(cs, key=lambda c: np.arctan2(c[1] - my, c[0] - mx))     # clockwise on screen
    best = None
    for turn in range(4):
        r = ring[turn:] + ring[:turn]
        page = Page(img, layout, [r[0], r[1], r[3], r[2]])                # TL TR BL BR
        got = np.array([lum(page.patch(p)) for p in layout["patches"][::3]])
        ask = np.array([lum(lin(p["rgb"])) for p in layout["patches"][::3]])
        fit = np.corrcoef(got, ask)[0, 1]
        if best is None or fit > best[0]:
            best = (fit, page)
    fit, page = best
    if fit < 0.5:
        sys.exit(f"measure: the patches do not look like the chart (fit {fit:.2f})")

    rows = []
    for p in layout["patches"]:
        m = page.patch(p)
        rows.append((p, m))
    with open(prefix + ".csv", "w", newline="") as f:
        wr = csv.writer(f)
        wr.writerow("name group row step asked_r asked_g asked_b printed_r printed_g printed_b lightness".split())
        for p, m in rows:
            wr.writerow([p["name"], p["group"], p["row"], p["step"], *p["rgb"], *np.rint(srgb(m)).astype(int),
                         round(lum(m), 4)])
    Image.fromarray(np.rint(srgb(page.flat())).astype(np.uint8)).save(prefix + ".png")

    by = {}
    for p, m in rows:
        by.setdefault((p["group"], p["row"]), []).append((p, m))
    print(f"{sys.argv[1]}: chart found, fit {fit:.2f}; paper is 100\n")

    print("inks: % of paper covered, asked -> printed (from the channel each ink takes away)")
    chan = {"K": None, "C": 0, "M": 1, "Y": 2, "M+Y": 1, "C+Y": 0, "C+M": 0}
    steps = [p["step"] for p, _ in by[("ink", "K")]]
    print("  asked " + "".join(f"{s:5d}" for s in steps) + "   solid prints as")
    for name, c in chan.items():
        ps = by[("ink", name)]
        r = [lum(m) if c is None else m[c] for _, m in ps]
        solid = r[-1]
        cover = [100 * (1 - v) / (1 - solid) if solid < 0.98 else 0 for v in r]
        s = np.rint(srgb(ps[-1][1])).astype(int)
        print(f"  {name:5s} " + "".join(f"{v:5.0f}" for v in cover) + f"   rgb {s[0]:3d} {s[1]:3d} {s[2]:3d}, lightness {100 * lum(ps[-1][1]):.0f}")

    print("\nshades: lightness asked -> printed, and how far the hue moved (degrees) at its worst")
    for (group, name), ps in by.items():
        if group != "shade":
            continue
        want = [100 * lum(lin(p["rgb"])) for p, _ in ps]
        got = [100 * lum(m) for _, m in ps]
        h0 = hue(lin(ps[0][0]["rgb"]))
        drift = [hue_gap(hue(m), h0) for (p, m), w in zip(ps, want) if max(p["rgb"]) >= 64 and max(m) - min(m) > 0.03]
        worst = max(drift, key=abs) if drift else 0
        flat = sum(1 for a, b in zip(got, got[1:]) if a - b < 1.0)
        print(f"  {name:8s} asked " + "".join(f"{v:4.0f}" for v in want))
        print(f"  {'':8s} print " + "".join(f"{v:4.0f}" for v in got) + f"   hue {worst:+.0f}, {flat} of 11 steps not darker")

    print("\ncolours: lightness asked -> printed, hue moved, strength of colour kept")
    le, he, n = 0, 0, 0
    for p, m in by[("colour", "")]:
        a = lin(p["rgb"])
        sat_a, sat_m = max(a) - min(a), max(m) - min(m)
        hg = hue_gap(hue(m), hue(a)) if sat_a > 0.03 and sat_m > 0.02 else 0
        keep = 100 * sat_m / sat_a if sat_a > 0.03 else float("nan")
        print(f"  {p['name']:14s} {100 * lum(a):4.0f} -> {100 * lum(m):4.0f}   hue {hg:+4.0f}   colour {keep:4.0f}%")
        le += abs(100 * lum(a) - 100 * lum(m))
        he += abs(hg)
        n += 1
    print(f"  average: lightness off by {le / n:.1f}, hue by {he / n:.1f} degrees")
    print(f"\n{prefix}.csv has every patch; {prefix}.png is the page flattened")


if __name__ == "__main__":
    main()
