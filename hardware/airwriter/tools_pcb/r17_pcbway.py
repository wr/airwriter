#!/usr/bin/env python3
# SPDX-License-Identifier: CERN-OHL-S-2.0
"""Put PCBWay's credit on the back: its logo under "Fabricated and assembled by".

    <KiCad python> tools_pcb/r17_pcbway.py

Run after r16_sense.py, with KiCad closed. A second run finds the logo and stops.

PCBWay makes and assembles the main board, and its credit goes on the back silk, in
white, above the Wells Workshop nameplate, as PCBWay's placement drawing sets it out.
Seen as the back is read (turned over, sockets at the top), logo and caption are
centred on the board's centre line, 31.00 mm from the left edge. The logo is 23.00 mm
wide and 6.45 high, its underline included, centred 19.32 mm above the bottom edge.
The caption is Helvetica Regular at a 1.50 mm em, set in TeX Gyre Heros, with its
baseline 24.03 mm above the bottom edge. art/pcbway.svg holds both, drawn in that view
in mm from the bottom edge's midpoint, which is the board's north edge at x 131.0,
y 60.0. Nothing with a hole, and no bare copper on the back, may sit under the art:
a via there would print as a dot. One ground stitch, with no tracks, sat in the gap
between the C and B and the underline, its ring touching both: it moves 1.4 mm south,
below the underline, still in both ground pours.
"""
import math
import os
import re

import pcbnew

from r13_edit import Board, nm, mm

HERE = os.path.dirname(os.path.abspath(__file__))
BOARD = os.environ.get('R15_BOARD') or os.path.join(HERE, '..', 'airwriter.kicad_pcb')
ART = os.path.join(HERE, '..', 'art', 'pcbway.svg')

CENTRE_X, EDGE_Y = 131.0, 60.0     # the art's origin: the bottom edge's midpoint, seen from the back
LOGO = (23.00, 6.45, 19.32)        # the logo's width, height and centre above the bottom edge, mm
CLEAR = 0.15                       # from the art to any via, hole or bare copper on the back
STITCH = ((127.0421, 78.0987), (127.0421, 76.70))   # the ground stitch under the logo, and where it goes
STEP = 0.05                        # curves flattened to chords no longer than this, mm
B = pcbnew.B_SilkS


def group(src, name):
    m = re.search(r'<g id="%s"[^>]*>(.*?)</g>' % name, src, re.S)
    if not m:
        raise SystemExit(f'{ART} has no <g id="{name}">')
    return re.findall(r'\bd="([^"]+)"', m.group(1))


def rings(d):
    """A path's closed outlines in board mm, curves flattened. Absolute M L H V C Z only:
    the art is written that way."""
    toks = re.findall(r'[A-Za-z]|-?(?:\d+\.?\d*|\.\d+)', d)
    out, cur, i, cmd, x, y = [], [], 0, None, 0.0, 0.0

    def num():
        nonlocal i
        i += 1
        return float(toks[i - 1])

    while i < len(toks):
        if toks[i].isalpha():
            cmd = toks[i]
            i += 1
            if cmd == 'Z':
                if cur:
                    out.append(cur)
                cur = []
                continue
        if cmd == 'M':
            if cur:
                out.append(cur)
            x, y = num(), num()
            cur = [(x, y)]
            cmd = 'L'
        elif cmd == 'L':
            x, y = num(), num()
            cur.append((x, y))
        elif cmd == 'H':
            x = num()
            cur.append((x, y))
        elif cmd == 'V':
            y = num()
            cur.append((x, y))
        elif cmd == 'C':
            c = [num() for _ in range(6)]
            hull = math.dist((x, y), c[0:2]) + math.dist(c[0:2], c[2:4]) + math.dist(c[2:4], c[4:6])
            n = max(2, math.ceil(hull / STEP))
            for k in range(1, n + 1):
                t = k / n
                u = 1 - t
                cur.append((u ** 3 * x + 3 * u * u * t * c[0] + 3 * u * t * t * c[2] + t ** 3 * c[4],
                            u ** 3 * y + 3 * u * u * t * c[1] + 3 * u * t * t * c[3] + t ** 3 * c[5]))
            x, y = c[4], c[5]
        else:
            raise SystemExit(f'{ART}: no support for the path command {cmd}')
    if cur:
        out.append(cur)
    # Close each ring without repeating its first point, and turn it into board mm.
    board = []
    for r in out:
        if len(r) > 1 and math.dist(r[0], r[-1]) < 1e-6:
            r = r[:-1]
        board.append([(CENTRE_X + px, EDGE_Y - py) for px, py in r])
    return board


def inside(pt, ring):
    x, y = pt
    hit = False
    for k in range(len(ring)):
        (xa, ya), (xb, yb) = ring[k - 1], ring[k]
        if (ya > y) != (yb > y) and x < xa + (y - ya) * (xb - xa) / (yb - ya):
            hit = not hit
    return hit


def chain(ring):
    ch = pcbnew.SHAPE_LINE_CHAIN()
    for x, y in ring:
        ch.Append(nm(x), nm(y))
    ch.SetClosed(True)
    return ch


def poly(paths):
    """The paths filled even-odd, as the art is: a ring inside an odd number of its
    path's other rings is a hole in the smallest of them."""
    out = pcbnew.SHAPE_POLY_SET()
    for d in paths:
        rs = rings(d)
        depth = [sum(inside(r[0], o) for o in rs if o is not r) for r in rs]
        hosts = {k: [] for k in range(len(rs)) if depth[k] % 2 == 0}
        for k in range(len(rs)):
            if depth[k] % 2:
                host = min((h for h in hosts if inside(rs[k][0], rs[h])),
                           key=lambda h: abs(area(rs[h])))
                hosts[host].append(k)
        for h, holes in hosts.items():
            out.NewOutline()
            out.Outline(out.OutlineCount() - 1).Append(chain(rs[h]))
            for k in holes:
                out.AddHole(chain(rs[k]))
    out.Simplify()      # the y crosses the underline: one shape where they meet
    return out


def area(ring):
    return sum(ring[k][0] * ring[k - 1][1] - ring[k - 1][0] * ring[k][1]
               for k in range(len(ring))) / 2


def box(p):
    r = p.BBox()
    return mm(r.GetX()), mm(r.GetY()), mm(r.GetRight()), mm(r.GetBottom())


def main():
    e = Board(BOARD)
    b = e.b
    src = open(ART).read()
    logo, caption = poly(group(src, 'logo')), poly(group(src, 'caption'))

    x0, y0, x1, y1 = box(logo)
    w, h, cy = LOGO
    if abs(x1 - x0 - w) > 0.01 or abs(y1 - y0 - h) > 0.01 \
            or abs((x0 + x1) / 2 - CENTRE_X) > 0.01 or abs((y0 + y1) / 2 - (EDGE_Y + cy)) > 0.01:
        raise SystemExit(f'the logo is {x1 - x0:.3f} x {y1 - y0:.3f} mm at '
                         f'({(x0 + x1) / 2:.3f}, {(y0 + y1) / 2:.3f}), not as the drawing sets it')
    cx0, cy0, cx1, cy1 = box(caption)
    if cy0 <= y1 + 0.5:
        raise SystemExit('the caption runs into the logo')
    lo_x, lo_y, hi_x, hi_y = min(x0, cx0), y0, max(x1, cx1), cy1

    def region(d):
        r = d.GetBoundingBox()
        return lo_x - 1 < mm(r.GetX()) and mm(r.GetRight()) < hi_x + 1 \
            and lo_y - 1 < mm(r.GetY()) and mm(r.GetBottom()) < hi_y + 1
    if any(d.GetLayer() == B and d.GetClass() == 'PCB_SHAPE' and region(d) for d in b.GetDrawings()):
        print("PCBWay's logo is already on the back")
        return

    old, new = STITCH
    e.via('/GND', old).SetPosition(pcbnew.VECTOR2I(nm(new[0]), nm(new[1])))

    art = pcbnew.SHAPE_POLY_SET()
    art.Append(logo)
    art.Append(caption)

    # Nothing with a hole, and no bare copper on the back, under the art.
    def under(p, r):
        return art.Collide(p, nm(r + CLEAR))
    hits = [f'via at ({mm(t.GetPosition().x):.2f}, {mm(t.GetPosition().y):.2f})'
            for t in b.GetTracks() if t.GetClass() == 'PCB_VIA'
            and under(t.GetPosition(), mm(t.GetWidth(pcbnew.F_Cu)) / 2)]
    hits += [f'{fp.GetReference()}.{p.GetNumber()}' for fp in b.GetFootprints() for p in fp.Pads()
             if (p.IsOnLayer(pcbnew.B_Cu) or p.HasHole())
             and under(p.GetPosition(), max(mm(p.GetSize(pcbnew.B_Cu).x), mm(p.GetSize(pcbnew.B_Cu).y)) / 2)]
    if hits:
        raise SystemExit('the logo would cover ' + ', '.join(hits))

    art.Fracture()
    for k in range(art.OutlineCount()):
        one = pcbnew.SHAPE_POLY_SET()
        one.AddOutline(art.Outline(k))
        shape = pcbnew.PCB_SHAPE(b, pcbnew.SHAPE_T_POLY)
        shape.SetPolyShape(one)
        shape.SetFilled(True)
        shape.SetWidth(0)
        shape.SetLayer(B)
        b.Add(shape)
    e.save()
    print(f"PCBWay's logo, {x1 - x0:.2f} x {y1 - y0:.2f} mm, centred at ({(x0 + x1) / 2:.2f}, "
          f"{(y0 + y1) / 2:.2f}), and its caption, {cx1 - cx0:.2f} mm wide, above it: "
          f'{art.OutlineCount()} shapes on the back')


if __name__ == '__main__':
    main()
