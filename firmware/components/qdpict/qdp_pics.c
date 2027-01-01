// SPDX-License-Identifier: GPL-3.0-or-later
// What pixel images a job holds, for the log: their size in pixels, depth and packing, never
// what is in them. They are found by the look of their headers and not by playing the page, so a
// job too big to keep can be told of too, from the part of it that fitted.
#include "qdp_int.h"
#include <stdio.h>

int qdp_pics(const uint8_t *d, size_t n, size_t *at, char *line, size_t cap)
{
    const qdp_buf_t b = { d, d ? n : 0 };
    for (size_t o = *at + (*at & 1); o + 60 <= n; o += 2) {
        const int op = qb16(b, o);
        if (op != 0x90 && op != 0x91 && (op < 0x98 || op > 0x9B)) continue;
        const int direct = op >= 0x9A;
        const size_t h = o + (direct ? 6 : 2);              // rowBytes
        const int rb = qb16(b, h), map = direct || rb & 0x8000, row = rb & 0x3FFF;
        const int w = qbs16(b, h + 8) - qbs16(b, h + 4), rows = qbs16(b, h + 6) - qbs16(b, h + 2);
        int bits = 1, pack = 0;
        if (w < 1 || rows < 1 || (rb & 0x4000) || row & 1) continue;
        if (map) {
            pack = qb16(b, h + 12);
            bits = qb16(b, h + 28);
            if (qb16(b, h + 10) || pack > 4 || qb16(b, h + 26) != (direct ? 16 : 0)) continue;
            if (direct ? bits != 8 && bits != 16 && bits != 32 : bits != 1 && bits != 2 && bits != 4 && bits != 8) continue;
        } else if (w < 16 || rb & 0x8000) continue;
        const int need = (w * bits + 7) / 8;
        if (row < need || row > need + 32) continue;
        snprintf(line, cap, "picture at %u: %d x %d, %d bit%s, %d bytes a row, packing %d, opcode %02X",
                 (unsigned)o, w, rows, bits, bits > 1 ? "s" : "", row, pack, op);
        *at = o + 60;
        return 1;
    }
    *at = n;
    return 0;
}
