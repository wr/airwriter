#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""A QuickDraw picture with one of each thing a Mac's print job draws (W-1301).

    python3 tools/qdpict/mkpict.py OUT.pict       a PICT file, with its 512-byte header

AirWriter's own drawing, so it can be printed from a Mac, and tests can hold qdpict to it.
"""
import struct
import sys

GRAY50 = bytes.fromhex("AA55AA55AA55AA55")
GRAY25 = bytes.fromhex("8822882288228822")
BRICK = bytes.fromhex("FF808080FF080808")
BLACK = b"\xff" * 8


def h(*v):
    return b"".join(struct.pack(">h", x) for x in v)


def packbits(row):
    out, i = b"", 0
    while i < len(row):
        n = 1
        while i + n < len(row) and n < 128 and row[i + n] == row[i]:
            n += 1
        if n > 1:
            out += bytes([257 - n, row[i]])
        else:
            while i + n < len(row) and n < 128 and row[i + n] != row[i + n - 1]:
                n += 1
            out += bytes([n - 1]) + row[i:i + n]
        i += n
    return out


class Pict:
    def __init__(self, w, hgt):
        self.frame = (0, 0, hgt, w)
        self.b = b""

    def op(self, code, data=b""):
        self.b += struct.pack(">H", code) + data + (b"\0" if len(data) & 1 else b"")
        return self

    def text(self, v, hh, s, font=3, size=12, face=0):
        s = s.encode("mac_roman")
        self.op(3, h(font)).op(4, bytes([face])).op(0x0D, h(size))
        return self.op(0x28, h(v, hh) + bytes([len(s)]) + s)

    def bitmap(self, dst, w, hgt, rows, mode=0):
        rb = (w + 15) // 16 * 2
        d = h(rb, 0, 0, hgt, w, 0, 0, hgt, w, *dst, mode)
        for r in rows:
            r = r.ljust(rb, b"\0")
            if rb >= 8:
                p = packbits(r)
                r = bytes([len(p)]) + p
            d += r
        return self.op(0x98, d)

    def pixmap(self, dst, w, hgt, rows, clut):
        rb = w + (w & 1)
        d = struct.pack(">H", rb | 0x8000) + h(0, 0, hgt, w, 0, 0) + struct.pack(">I", 0)
        d += struct.pack(">II", 72 << 16, 72 << 16) + h(0, 8, 1, 8) + b"\0" * 12
        d += struct.pack(">IHH", 0, 0, len(clut) - 1)
        for i, (r, g, b) in enumerate(clut):
            d += struct.pack(">HHHH", i, r * 257, g * 257, b * 257)
        d += h(0, 0, hgt, w, *dst, 0)
        for r in rows:
            p = packbits(bytes(r).ljust(rb, b"\0"))
            d += bytes([len(p)]) + p
        return self.op(0x98, d)

    def direct(self, dst, w, hgt, pixel):
        """16 bits a pixel, 5 each of red, green and blue, packed by words."""
        rb = w * 2
        d = struct.pack(">IH", 0xFF, rb | 0x8000) + h(0, 0, hgt, w, 0, 3) + struct.pack(">I", 0)
        d += struct.pack(">II", 72 << 16, 72 << 16) + h(16, 16, 3, 5) + b"\0" * 12
        d += h(0, 0, hgt, w, *dst, 0)
        for y in range(hgt):
            words = [pixel(x, y) for x in range(w)]
            p, i = b"", 0
            while i < w:
                n = 1
                while i + n < w and n < 128 and words[i + n] == words[i]:
                    n += 1
                p += bytes([(257 - n) & 255 if n > 1 else 0]) + struct.pack(">H", words[i])
                i += n
            d += bytes([len(p)]) + p
        return self.op(0x9A, d)

    def bytes(self):
        t, l, b, r = self.frame
        head = h(0, t, l, b, r) + b"\x00\x11\x02\xff" + b"\x0c\x00" + struct.pack(">i", -1)
        head += struct.pack(">iiii", 0, 0, r << 16, b << 16) + b"\0" * 4
        p = head + self.b + b"\x00\xff"
        return struct.pack(">H", len(p) & 0xFFFF) + p[2:]


def scene():
    p = Pict(400, 400)
    p.op(1, h(10, 0, 0, 400, 400))
    # Rectangles: framed, framed with a wide pen, patterns, inverted.
    p.op(0x30, h(10, 10, 50, 60)).op(7, h(4, 6)).op(0x30, h(10, 70, 50, 120)).op(7, h(1, 1))
    p.op(9, GRAY50).op(0x31, h(10, 130, 50, 180)).op(9, BRICK).op(0x31, h(10, 190, 50, 240))
    p.op(0x0A, GRAY25).op(0x34, h(10, 250, 50, 300)).op(9, BLACK)
    p.op(0x31, h(10, 310, 50, 360)).op(0x33, h(20, 320, 40, 350))
    # Rounded, ovals, arcs.
    p.op(0x0B, h(16, 16)).op(0x40, h(60, 10, 100, 60)).op(0x41, h(60, 70, 100, 120))
    p.op(0x50, h(60, 130, 100, 180)).op(7, h(3, 3)).op(0x50, h(60, 190, 100, 240)).op(7, h(1, 1))
    p.op(0x51, h(60, 250, 100, 300))
    p.op(0x61, h(60, 310, 100, 350, 0, 90)).op(0x60, h(60, 310, 100, 350, 100, 250))
    # Lines, each way.
    p.op(0x20, h(110, 10, 150, 60)).op(0x20, h(150, 10, 110, 60)).op(7, h(3, 3))
    p.op(0x20, h(110, 70, 150, 120)).op(0x20, h(150, 70, 110, 120)).op(7, h(1, 1))
    p.op(0x20, h(130, 130, 130, 180)).op(0x22, h(110, 155) + bytes([0, 40]))
    # A star, filled and framed, and a region: a box with a notch.
    star = (110, 215, 150, 230, 125, 190, 125, 240, 150, 200, 110, 215)
    p.op(0x71, h(34, 110, 190, 150, 240, *star))
    p.op(0x70, h(34, 110, 250, 150, 300, *(x + 60 if i & 1 else x for i, x in enumerate(star))))
    e = 0x7FFF
    rgn = (110, 310, 350, e, 125, 320, 340, e, 150, 310, 320, 340, 350, e, e)
    p.op(0x81, h(10 + 2 * len(rgn), 110, 310, 150, 350, *rgn))
    # Letters.
    for i, (face, s) in enumerate(((0, "Plain"), (1, "Bold"), (2, "Italic"), (4, "Under"), (8, "Outline"),
                                   (16, "Shadow"))):
        p.text(180, 10 + i * 62, s, face=face, size=14)
    p.text(200, 10, "Nine point: The quick brown fox jumps over the lazy dog.", size=9)
    p.text(225, 10, "Twenty-four", size=24)
    p.op(0x1A, struct.pack(">HHH", 0x8000, 0x8000, 0x8000)).text(225, 200, "Gray", size=24)
    p.op(0x1A, struct.pack(">HHH", 0xFFFF, 0, 0)).op(0x31, h(205, 280, 230, 310))
    p.op(0x1A, struct.pack(">HHH", 0, 0, 0xFFFF)).op(0x51, h(205, 320, 230, 350))
    p.op(0x1A, struct.pack(">HHH", 0, 0, 0))
    # Images: 1 bit, 8 bits with a color table, 16 bits; each at a size of its own.
    ring = []
    for y in range(32):
        v = 0
        for x in range(32):
            r = (x - 15.5) ** 2 + (y - 15.5) ** 2
            v = v << 1 | (100 < r < 240 or r < 20)
        ring.append(struct.pack(">I", v))
    p.bitmap((240, 10, 304, 74), 32, 32, ring)
    p.bitmap((240, 80, 272, 112), 32, 32, ring, mode=1)
    ramp = [bytes(x // 4 for x in range(64)) for _ in range(6)]
    p.pixmap((240, 120, 270, 248), 64, 6, ramp, [(i * 17,) * 3 for i in range(16)])
    p.direct((240, 256, 304, 320), 16, 16, lambda x, y: (x // 4 * 10) << 10 | (y // 4 * 10) << 5)
    # Clipped to an oval of sorts, then the clip opened again.
    step = (310, 60, 90, e, 320, 40, 60, 90, 110, e, 340, 40, 60, 90, 110, e, 350, 60, 90, e, e)
    p.op(1, h(10 + 2 * len(step), 310, 40, 350, 110, *step)).op(9, GRAY50).op(0x31, h(300, 0, 360, 200))
    p.op(9, BLACK).op(1, h(10, 0, 0, 400, 400)).op(0x30, h(0, 0, 400, 400))
    return p


if __name__ == "__main__":
    with open(sys.argv[1], "wb") as f:
        f.write(b"\0" * 512 + scene().bytes())
