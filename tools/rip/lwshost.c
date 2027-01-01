// SPDX-License-Identifier: GPL-3.0-or-later
//
// The board's shared LaserWriter on the host (W-1301): one EtherTalk link (et_link, its node)
// with the far end Apple's own LaserWriter 300 driver prints to (lw_share, on the ADSP engine),
// and the drawing of what it sends (qdpict). The firmware's own C takes a Mac's job and draws
// its pages before anything goes to a board. The Mac is etpeer.py's, over stdin and stdout (a
// big-endian u16 length and the frame, as lwhost and swahost), or a real one in Basilisk II,
// over its UDP tunnel.
//
//   lwshost --name OBJECT ID [--name OBJECT ID] [--udp PORT] [--out PREFIX] [--save PREFIX]
//           [--room KB] [--busy-ms MS] [--stop-after BYTES]
//
//   --udp         Basilisk's tunnel at 127.0.0.1:PORT, us at PORT + 1, in place of stdin.
//   --out         each page of job n as PREFIXn-page.pgm; none are drawn without it.
//   --save        the job's files as they came, PREFIXn.file1 (pages) and .file2 (fonts).
//   --room        what a job's files may take, as kept (1024, rev A's job buffer).
//   --busy-ms     the board prints something else for MS from the start.
//   --stop-after  the board stops the job once BYTES of it are in, as the test button does.
//
// What happens goes to stderr, a line each: online, log, begin, busy, file (its bytes sent, and
// all kept so far), end, drawn. LWSHOST_FRAMES in the environment adds every frame.
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "et_link.h"
#include "lw_share.h"
#include "qdpict.h"

static et_link_t   s_link;
static lw_share_t  s_lws;
static qdp_recv_t  s_recv;
static uint8_t    *s_room;
static size_t      s_cap = 1024 * 1024;
static int         s_job, s_udp = -1, s_stopping;
static uint64_t    s_busy_until;
static uint32_t    s_stop_after, s_in;
static const char *s_out, *s_save;
static FILE       *s_keep;
static struct sockaddr_in s_far;

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

static void show(const char *way, const uint8_t *f, size_t n)
{
    static int on = -1;
    if (on < 0) on = getenv("LWSHOST_FRAMES") != NULL;
    if (!on) return;
    fprintf(stderr, "%s %u ", way, (unsigned)(now_ms() % 1000000));
    for (size_t i = 14; i < n && i < 80; i++) fprintf(stderr, "%02x", f[i]);
    fprintf(stderr, "\n");
}

static void out_frame(void *ctx, const uint8_t *f, size_t n)
{
    (void)ctx;
    show("out", f, n);
    if (s_udp >= 0) {
        sendto(s_udp, f, n, 0, (struct sockaddr *)&s_far, sizeof s_far);
        return;
    }
    const uint8_t hdr[2] = { (uint8_t)(n >> 8), (uint8_t)n };
    if (fwrite(hdr, 1, 2, stdout) != 2 || fwrite(f, 1, n, stdout) != n) exit(3);
    fflush(stdout);
}

static void log_line(void *ctx, const char *line)
{
    (void)ctx;
    fprintf(stderr, "log %s\n", line);
}

static void t_send(void *ctx, const lt_route_t *to, uint8_t src_sock, const uint8_t *p, size_t n)
{
    (void)ctx;
    lt_node_send_ddp(&s_link.node, to, src_sock, DDP_ADSP, p, n);
}

static int t_begin(void *ctx, uint8_t id, const lt_route_t *from)
{
    (void)ctx; (void)from;
    if (now_ms() < s_busy_until) { fprintf(stderr, "busy id=%u\n", id); return 1; }
    s_job++;
    s_in = 0;
    qdp_recv_init(&s_recv, s_room, s_cap);
    fprintf(stderr, "begin id=%u\n", id);
    return 0;
}

static void t_file(void *ctx, int which, uint32_t len)
{
    (void)ctx;
    qdp_recv_begin(&s_recv, which, len);
    if (s_keep) fclose(s_keep);
    s_keep = NULL;
    if (!s_save) return;
    char path[1024];
    snprintf(path, sizeof path, "%s%d.file%d", s_save, s_job, which + 1);
    s_keep = fopen(path, "wb");
}

static void t_data(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    qdp_recv_data(&s_recv, d, n);
    if (s_keep) fwrite(d, 1, n, s_keep);
    s_in += (uint32_t)n;
    if (s_stop_after && s_in >= s_stop_after) s_stopping = 1;
}

static int t_filed(void *ctx)
{
    (void)ctx;
    const uint32_t sent = s_recv.want;
    const int rc = qdp_recv_end(&s_recv);
    if (s_keep) fclose(s_keep);
    s_keep = NULL;
    fprintf(stderr, "file sent=%u kept=%u%s\n", (unsigned)sent, (unsigned)s_recv.used, rc ? " full" : "");
    return rc;
}

static void draw(void)
{
    size_t sn, fn;
    int err;
    const uint8_t *sp = qdp_recv_file(&s_recv, 0, &sn), *fp = qdp_recv_file(&s_recv, 1, &fn);
    qdp_t *q = qdp_open(sp, sn, fp, fn, &err);
    if (!q) { fprintf(stderr, "drawn none error=%d\n", err); return; }
    qdp_info_t in;
    qdp_info(q, &in);
    for (int p = 0; p < in.pages; p++) {
        char path[1024];
        snprintf(path, sizeof path, "%s%d-%d.pgm", s_out, s_job, p + 1);
        FILE *f = fopen(path, "wb");
        if (!f) break;
        fprintf(f, "P5\n%u %u\n255\n", (unsigned)in.sheet_w, (unsigned)in.sheet_h);
        for (uint32_t r = 0; r < in.sheet_h; r++) fwrite(qdp_row(q, p, r), 1, in.sheet_w, f);
        fclose(f);
    }
    qdp_notes_t n;
    qdp_notes(q, &n);
    fprintf(stderr, "drawn pages=%d copies=%d %s no_font=%u no_glyph=%u skipped=%u cut=%u\n", in.pages,
            in.copies, in.landscape ? "wide" : "tall", (unsigned)n.no_font, (unsigned)n.no_glyph,
            (unsigned)n.skipped, (unsigned)n.cut);
    qdp_free(q);
}

static void t_end(void *ctx, int ok)
{
    (void)ctx;
    if (s_keep) fclose(s_keep);
    s_keep = NULL;
    fprintf(stderr, "end %s\n", ok ? "whole" : "cut");
    if (ok && s_out) draw();
}

static void usage(void)
{
    fputs("usage: lwshost --name OBJECT ID [--name OBJECT ID] [--udp PORT] [--out PREFIX]\n"
          "               [--save PREFIX] [--room KB] [--busy-ms MS] [--stop-after BYTES]\n", stderr);
    exit(2);
}

int main(int argc, char **argv)
{
    static swa_name_t names[SWA_NAMES];
    int n_names = 0, port = 0;
    uint32_t busy_ms = 0;
    for (int k = 1; k < argc; k++) {
        const int one = k + 1 < argc;
        if (!strcmp(argv[k], "--name") && k + 2 < argc && n_names < SWA_NAMES) {
            nbp_name(names[n_names].obj, argv[k + 1]);
            nbp_name(names[n_names].type, LWS_TYPE);
            names[n_names++].id = (uint8_t)strtol(argv[k + 2], NULL, 10);
            k += 2;
        }
        else if (!strcmp(argv[k], "--udp") && one) port = (int)strtol(argv[++k], NULL, 10);
        else if (!strcmp(argv[k], "--out") && one) s_out = argv[++k];
        else if (!strcmp(argv[k], "--save") && one) s_save = argv[++k];
        else if (!strcmp(argv[k], "--room") && one) s_cap = (size_t)strtoul(argv[++k], NULL, 10) * 1024;
        else if (!strcmp(argv[k], "--busy-ms") && one) busy_ms = (uint32_t)strtoul(argv[++k], NULL, 10);
        else if (!strcmp(argv[k], "--stop-after") && one) s_stop_after = (uint32_t)strtoul(argv[++k], NULL, 10);
        else usage();
    }
    s_room = malloc(s_cap ? s_cap : 1);
    if (!n_names || !s_room) usage();
    if (port) {
        struct sockaddr_in me = { .sin_family = AF_INET, .sin_port = htons((uint16_t)(port + 1)) };
        me.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        s_far = me;
        s_far.sin_port = htons((uint16_t)port);
        s_udp = socket(AF_INET, SOCK_DGRAM, 0);
        if (s_udp < 0 || bind(s_udp, (struct sockaddr *)&me, sizeof me)) { perror("lwshost"); return 2; }
    }

    // The tunnel's MAC is B2 and the address: 127.0.0.2, not the Mac's own .1.
    static const uint8_t mac[ETH_ALEN] = { 'B', '2', 127, 0, 0, 2 };
    et_cfg_t cfg = { .object = "lwshost", .type = "ImageWriter", .seed = (uint32_t)now_ms() | 1,
                     .idle_hold_ms = LT_IDLE_HOLD_MS };
    memcpy(cfg.mac, mac, ETH_ALEN);
    const et_ops_t ops = { .send = out_frame, .log = log_line };
    et_link_init(&s_link, &cfg, &ops, now_ms());
    lt_node_set_serve(&s_link.node, 0);                // no ImageWriter here
    const lws_ops_t lo = { .send = t_send, .log = log_line, .job_begin = t_begin, .job_file = t_file,
                           .job_data = t_data, .job_filed = t_filed, .job_end = t_end };
    lws_init(&s_lws, &lo, (uint32_t)now_ms() | 1);
    lt_node_attach_lws(&s_link.node, &s_lws);
    lws_offer(&s_lws, names, n_names, now_ms());
    s_busy_until = now_ms() + busy_ms;

    static uint8_t in[8192];
    size_t have = 0;
    int online = 0;
    const int fd = s_udp >= 0 ? s_udp : 0;
    for (;;) {
        fd_set rf;
        FD_ZERO(&rf);
        FD_SET(fd, &rf);
        struct timeval tv = { 0, 5000 };
        if (select(fd + 1, &rf, NULL, NULL, &tv) > 0) {
            const ssize_t n = read(fd, in + have, sizeof in - have);
            if (s_udp >= 0) {
                if (n >= 14) show("in", in, (size_t)n);
                if (n >= 14) et_link_rx(&s_link, in, (size_t)n, now_ms());
            } else if (n <= 0) return 0;               // the Mac's side went away
            else have += (size_t)n;
        }
        while (have >= 2) {
            const size_t fl = (size_t)(in[0] << 8 | in[1]);
            if (fl > sizeof in - 2) return 3;
            if (have < 2 + fl) break;
            et_link_rx(&s_link, in + 2, fl, now_ms());
            memmove(in, in + 2 + fl, have - 2 - fl);
            have -= 2 + fl;
        }
        et_link_tick(&s_link, now_ms());
        if (s_stopping) { s_stopping = 0; lws_stop(&s_lws, now_ms()); }
        if (!online && s_link.node.phase == LT_ONLINE) {
            online = 1;
            fprintf(stderr, "online %u.%u\n", s_link.node.net, s_link.node.node);
        }
    }
}
