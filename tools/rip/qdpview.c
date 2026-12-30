// SPDX-License-Identifier: GPL-3.0-or-later
//
// Draws a Mac's shared LaserWriter 300 job (W-1301) as the board does, from the spool file and
// the fonts file its driver sent: build/qdpview SPOOL FONTS OUT [--urf]. OUT-1.pgm and so on, a
// page each, or with --urf the job as one URF stream, for build/rip.
#include "qdpict.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t *load(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    fseek(f, 0, SEEK_END);
    *n = (size_t)ftell(f);
    rewind(f);
    uint8_t *p = malloc(*n + 1);
    if (!p || fread(p, 1, *n, f) != *n) exit(1);
    fclose(f);
    return p;
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "usage: qdpview SPOOL FONTS OUT [--urf]\n");
        return 2;
    }
    size_t sn, fn;
    uint8_t *s = load(argv[1], &sn), *f = load(argv[2], &fn);
    // As the board takes them: into one buffer, a packet at a time.
    static qdp_recv_t r;
    uint8_t *room = malloc(sn + fn + 2);
    if (!room) return 1;
    qdp_recv_init(&r, room, sn + fn + 2);
    for (int w = 0; w < 2; w++) {
        const uint8_t *d = w ? f : s;
        const size_t n = w ? fn : sn;
        qdp_recv_begin(&r, w, (uint32_t)n);
        for (size_t i = 0; i < n; i += 572) qdp_recv_data(&r, d + i, n - i < 572 ? n - i : 572);
        if (qdp_recv_end(&r)) { fprintf(stderr, "qdpview: file %d would not go in\n", w + 1); return 1; }
    }
    printf("%zu KB sent, %zu KB kept; ", (sn + fn) / 1024, r.used / 1024);
    int err;
    const uint8_t *ks = qdp_recv_file(&r, 0, &sn), *kf = qdp_recv_file(&r, 1, &fn);
    qdp_t *q = qdp_open(ks, sn, kf, fn, &err);
    if (!q) { fprintf(stderr, "qdpview: error %d\n", err); return 1; }
    qdp_info_t i;
    qdp_info(q, &i);
    if (argc > 4 && !strcmp(argv[4], "--urf")) {
        FILE *o = fopen(argv[3], "wb");
        uint8_t b;
        if (!o) return 1;
        while (qdp_urf_read(q, &b, 1)) putc(b, o);
        fclose(o);
    } else for (int p = 0; p < i.pages; p++) {
        char name[1024];
        snprintf(name, sizeof name, "%s-%d.pgm", argv[3], p + 1);
        FILE *o = fopen(name, "wb");
        if (!o) return 1;
        fprintf(o, "P5 %u %u 255\n", i.sheet_w, i.sheet_h);
        for (uint32_t r = 0; r < i.sheet_h; r++) fwrite(qdp_row(q, p, r), 1, i.sheet_w, o);
        fclose(o);
    }
    qdp_notes_t n;
    qdp_notes(q, &n);
    printf("%d page%s, %u x %u%s, %d%%, %d cop%s; no font %u, no glyph %u, skipped %u, cut %u\n",
           i.pages, i.pages == 1 ? "" : "s", i.sheet_w, i.sheet_h, i.landscape ? " sideways" : "",
           i.percent, i.copies, i.copies == 1 ? "y" : "ies", n.no_font, n.no_glyph, n.skipped, n.cut);
    qdp_free(q);
    free(room);
    free(s);
    free(f);
    return 0;
}
