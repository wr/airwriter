// SPDX-License-Identifier: GPL-3.0-or-later
// A Mac resource file, read in place (Inside Macintosh: More Macintosh Toolbox, 1-121).
#include "qdp_int.h"

// The type's reference list: where it starts and how many are in it.
static int find_type(qdp_buf_t f, const char type[4], size_t *refs, size_t *names)
{
    if (f.n < 16) return 0;
    size_t map = qb32(f, 4);
    if (map > f.n || f.n - map < 30) return 0;
    size_t types = map + qb16(f, map + 24);
    *names = map + qb16(f, map + 26);
    int n = (int16_t)qb16(f, types) + 1;
    for (int i = 0; i < n; i++) {
        size_t e = types + 2 + (size_t)i * 8;
        qdp_buf_t t = qbsub(f, e, 8);
        if (!t.p) return 0;
        if (memcmp(t.p, type, 4)) continue;
        *refs = types + qb16(t, 6);
        return qb16(t, 4) + 1;
    }
    return 0;
}

static qdp_buf_t data_at(qdp_buf_t f, size_t ref)
{
    size_t o = (size_t)qb32(f, 0) + (qb32(f, ref + 4) & 0xFFFFFF);
    return qbsub(f, o + 4, qb32(f, o));
}

qdp_buf_t qdp_rsrc(qdp_buf_t f, const char type[4], int id)
{
    size_t refs = 0, names = 0;
    int n = find_type(f, type, &refs, &names);
    for (int i = 0; i < n; i++) {
        size_t r = refs + (size_t)i * 12;
        if (!qbsub(f, r, 12).p) break;
        if (qbs16(f, r) == (int16_t)id) return data_at(f, r);
    }
    return (qdp_buf_t){ NULL, 0 };
}

int qdp_rsrc_named(qdp_buf_t f, const char type[4], const uint8_t *pname, int *id)
{
    size_t refs = 0, names = 0;
    int n = find_type(f, type, &refs, &names);
    for (int i = 0; i < n; i++) {
        size_t r = refs + (size_t)i * 12;
        if (!qbsub(f, r, 12).p) break;
        uint16_t off = qb16(f, r + 2);
        if (off == 0xFFFF) continue;
        qdp_buf_t s = qbsub(f, names + off, (size_t)pname[0] + 1);
        if (s.p && !memcmp(s.p, pname, s.n)) {
            *id = qbs16(f, r);
            return 1;
        }
    }
    return 0;
}

int qdp_rsrc_first(qdp_buf_t f, const char type[4], int *id)
{
    size_t refs = 0, names = 0;
    if (find_type(f, type, &refs, &names) < 1 || !qbsub(f, refs, 12).p) return 0;
    *id = qbs16(f, refs);
    return 1;
}
