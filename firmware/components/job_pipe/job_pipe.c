// SPDX-License-Identifier: GPL-3.0-or-later
#include "job_pipe.h"
#include "sdkconfig.h"
#include "ripjob.h"
#include "urf_decode.h"

#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"

static const char *TAG = "job";

// The job buffer, in PSRAM. job_pipe.h has why the upload should not wait on
// the paper, and how an ImageWriter job splits it. 1 MB on rev A's 2 MB of
// PSRAM; 6.5 MB on rev 2026.11's 8 MB (W-1109), so a full-page colour photo's
// ~5.7 MB of URF fits ahead of the rip. If that much can't be had, 1 MB.
#define POOL_WANT    ((size_t)CONFIG_AIRWRITER_JOB_POOL_KB * 1024)
#define POOL_MIN     ((size_t)1024 * 1024)
static size_t s_pool_bytes;
// An ImageWriter job's printer bytes, the pool's second half: a page of
// colour noise, the worst there is, rips to 460 KB of them, a full-page photo
// to 250-350 KB, a gray page to at most 115 KB (W-1066).
#define OUT_BYTES    (512 * 1024)
// The fallback with no PSRAM: big enough that a normal WiFi burst does not
// stall on every packet, small enough not to matter in internal RAM.
#define RING_BYTES   8192
// The rip, then job_finished's flush and logging on top of it since W-1042:
// a canceled iOS page left 944 bytes spare at 6144 on the bench.
#define PIPE_STACK   7168
// The printer task's: printer_out's resync and logging over one chunk, or a
// StyleWriter's session (W-1103), whose queries between blocks and whose state
// callbacks (IPP, the panel) sit on top of the chunk's own 512 bytes. In PSRAM, as
// the task writes no flash (a callback that did would crash it), so it costs
// internal RAM nothing.
#define PRN_STACK    6144
#define PRN_CHUNK    512
// A paused job (paper out, SELECT) bigger than the ring backs the upload up
// behind the printer, so the push waits as long as the serial writer will,
// plus a margin.
#define PUSH_SECONDS (CONFIG_AIRWRITER_STALL_ABORT + 30)
#define PUSH_TIMEOUT pdMS_TO_TICKS(PUSH_SECONDS * 1000)

static job_pipe_cfg_t   s_cfg;
// Three rings over the one pool, in two layouts: a LaserWriter job's URF in
// all of it (s_whole), or an ImageWriter job's URF in the first half (s_urf)
// and its printer bytes in the second (s_out). Only one layout is in use at a
// time and every ring is empty between jobs, so what one wrote in another's
// storage is never read. Made once: making a ring fills its storage.
static StreamBufferHandle_t s_whole, s_urf, s_out;
static StaticStreamBuffer_t s_whole_ctl, s_urf_ctl, s_out_ctl;
static StreamBufferHandle_t s_ring;   // this job's URF: s_whole or s_urf
static int               s_buffered;  // this job's printer bytes go through s_out
static int               s_keep;      // this job keeps a page in the pool's second half (W-1102)
static uint8_t          *s_pool;      // the pool, NULL with no PSRAM
static SemaphoreHandle_t s_printed;   // the printer task sent the job's last byte
static volatile int      s_out_eof;   // the rip is over: s_out gets no more
static TaskHandle_t      s_task;
static TaskHandle_t      s_prn;       // the printer task, for its stack margin

static volatile int s_eof;        // producer has no more bytes
static volatile int s_aborted;    // transfer was truncated; abandon the page
static job_pipe_stats_t s_st;
static int64_t s_t0;              // job_pipe_begin's time, which the stats count from
static int64_t s_wait_us;         // W-1143: the rip's time waiting on an empty ring for the upload
static char s_name[64];
static job_pipe_target_t s_target;    // this job's printer, when not the ImageWriter
static int s_has_target;
static int s_quality;             // this job's print quality (iw_quality_t)
static int s_dark;                // the port ImageWriter's Darkness, for its job
static int s_continuous;          // W-1173: this job asked for the roll (ripjob_cfg_t)
static job_pipe_prn_t    s_prn_to;    // who gets this job's printer bytes
// W-1141: a buffered job's page ends, noted by the rip and read by the printer task, and the
// job's printer bytes that task has handed on. Both only under the lock.
static jp_pages_t   s_pages;
static size_t       s_out_sent;
static portMUX_TYPE s_pages_mux = portMUX_INITIALIZER_UNLOCKED;

// urf_decode's source. Returns 1 only when all n bytes were delivered, which
// is what makes a truncated document a decode error rather than a short page.
static int ring_read(void *ctx, uint8_t *buf, size_t n)
{
    (void)ctx;
    size_t got = 0;
    while (got < n) {
        if (s_aborted) return 0;
        // An empty ring with more to come: the rip waits for the upload (W-1143).
        int64_t t0 = !s_eof && xStreamBufferIsEmpty(s_ring) ? esp_timer_get_time() : 0;
        size_t r = xStreamBufferReceive(s_ring, buf + got, n - got, pdMS_TO_TICKS(250));
        if (t0) s_wait_us += esp_timer_get_time() - t0;
        got += r;
        if (r == 0 && s_eof && xStreamBufferIsEmpty(s_ring)) return 0;
    }
    return 1;
}

// The document's own reader (job_pipe_target_t.read, W-1301). A page may take seconds to draw
// with nothing to wait for, so the tasks below this one get a turn twice a second.
static int64_t s_breath;
static int doc_read(void *ctx, uint8_t *buf, size_t n)
{
    (void)ctx;
    if (s_aborted) return 0;
    int64_t now = esp_timer_get_time();
    if (now - s_breath > 500000) {
        vTaskDelay(1);
        s_breath = now;
    }
    return s_target.read(s_target.read_ctx, buf, n);
}

// ripjob's clock (W-1143): each page's log line says where its time went.
static uint32_t rip_clock_us(void)
{
    return (uint32_t)esp_timer_get_time();
}

static void pipe_log(void *ctx, const char *msg)
{
    (void)ctx;
    ESP_LOGI(TAG, "%s", msg);
}

// A job's printer stream: into s_out for the printer task, or straight to the
// job's consumer with no ring. A full s_out is a printer 512 KB behind, which
// the writer waits out as the rip once waited on the serial port; the printer
// task gives up on a stalled printer and aborts the job, which ends the wait.
void job_pipe_out(const uint8_t *buf, size_t n)
{
    s_st.printer_bytes += n;
    if (!s_buffered) {
        if (s_prn_to.fn) s_prn_to.fn(s_prn_to.ctx, buf, n);
        return;
    }
    size_t sent = 0;
    while (sent < n && !s_aborted)
        sent += xStreamBufferSend(s_out, buf + sent, n - sent, pdMS_TO_TICKS(250));
}

// W-1141: the rip has ended a page. A buffered job's page has printed only once the printer
// task hands its last byte on (page_check); any other job's went to its printer as the rip
// wrote it. On the pipeline task.
static void page_ended(void *ctx, int pages)
{
    (void)ctx;
    if (s_aborted) return;
    if (!s_buffered) {
        if (s_cfg.page_out) s_cfg.page_out(s_cfg.page_out_ctx, pages);
        return;
    }
    portENTER_CRITICAL(&s_pages_mux);
    jp_pages_end(&s_pages, s_st.printer_bytes, pages);
    portEXIT_CRITICAL(&s_pages_mux);
}

// W-1141: `sent` more of the job's printer bytes have gone to its consumer: report the pages
// that are whole now. On the printer task, every turn, since the rip may note a page's end
// after this task has already sent its last byte.
static void page_check(size_t sent)
{
    portENTER_CRITICAL(&s_pages_mux);
    s_out_sent += sent;
    int n = jp_pages_out(&s_pages, s_out_sent);
    portEXIT_CRITICAL(&s_pages_mux);
    if (n && !s_aborted && s_cfg.page_out) s_cfg.page_out(s_cfg.page_out_ctx, n);
}

// The ImageWriter's: the rip's `out`.
static void count_out(void *ctx, const uint8_t *buf, size_t n)
{
    (void)ctx;
    job_pipe_out(buf, n);
}

// The printer's side of a buffered job: s_out to the job's consumer at the
// printer's pace, while the rip runs ahead at the upload's (W-1066). The
// ImageWriter's is cfg.out; a target's is its own prn (W-1103). One task for
// the board's life, idle between jobs.
static void prn_task(void *arg)
{
    (void)arg;
    uint8_t buf[PRN_CHUNK];
    for (;;) {
        size_t r = xStreamBufferReceive(s_out, buf, sizeof buf, pdMS_TO_TICKS(100));
        // An abandoned job's bytes go nowhere: its tail has been purged, and
        // the rip unwinds sooner with room to write.
        size_t sent = 0;
        if (r && !s_aborted && s_prn_to.fn) {
            s_prn_to.fn(s_prn_to.ctx, buf, r);
            sent = r;
        }
        page_check(sent);
        // Only the rip fills s_out, and it is done: empty now is empty for good.
        if (s_out_eof && xStreamBufferIsEmpty(s_out)) {
            s_out_eof = 0;
            xSemaphoreGive(s_printed);
        }
    }
}

static void pipe_task(void *arg)
{
    (void)arg;
    urf_t u;
    int rc = urf_open(&u, s_has_target && s_target.read ? doc_read : ring_read, NULL);
    if (rc != URF_OK) {
        ESP_LOGE(TAG, "not a URF stream (%d)%s", rc,
                 u.is_pwg ? " -- looks like PWG raster, which is not supported" : "");
        s_st.rc = rc;
    } else {
        // W-1178: an ImageWriter's page has crisp text and lines too, faint hairlines with them:
        // its rows are 1/72 in, so a hairline averages to a gray of about 245 before it is seen.
        ripjob_cfg_t base = {
            .out     = count_out,
            .dither  = s_cfg.dither,
            .gain    = s_cfg.gain,
            .lineart = 1,
            .lineart_light = 247,
            .top_margin = s_cfg.top_margin,
            .continuous = s_continuous,
            .quality = s_quality,
            .dark    = s_dark,
            .page_done = page_ended,
            .log     = pipe_log,
            .clock_us = rip_clock_us,
        };
        ripjob_cfg_t cfg = job_pipe_rip_cfg(base, s_cfg.colour_ok, s_cfg.colour_ctx,
                                            s_has_target ? &s_target : NULL);
        ripjob_stats_t rst;
        memset(&rst, 0, sizeof rst);
        s_st.rc     = ripjob_run(&u, &cfg, &rst);
        s_st.pages  = rst.pages;
        s_st.dst_w  = rst.dst_w;
        s_st.dst_h  = rst.dst_h;
    }
    urf_free(&u);
    s_st.rip_ms = (uint32_t)((esp_timer_get_time() - s_t0) / 1000);
    if (s_buffered)
        ESP_LOGI(TAG, "rip done in %u ms, %u of them waiting for the upload; %u KB of %u still "
                 "to print", (unsigned)s_st.rip_ms, (unsigned)(s_wait_us / 1000),
                 (unsigned)(xStreamBufferBytesAvailable(s_out) / 1024),
                 (unsigned)(s_st.printer_bytes / 1024));
    else
        ESP_LOGI(TAG, "rip done in %u ms, %u of them waiting for the upload",
                 (unsigned)s_st.rip_ms, (unsigned)(s_wait_us / 1000));

    // Whatever happened, drain the rest so the producer is never left blocked
    // on a full ring with nobody reading.
    uint8_t junk[256];
    while (!s_eof || !xStreamBufferIsEmpty(s_ring)) {
        if (xStreamBufferReceive(s_ring, junk, sizeof junk, pdMS_TO_TICKS(250)) == 0
            && s_eof) break;
    }

    // Then the printer: the job is over when its last byte has gone to cfg.out.
    if (s_buffered) {
        s_out_eof = 1;
        xSemaphoreTake(s_printed, portMAX_DELAY);
        // Abandoned after the rip, mid-print: the rest went nowhere.
        if (s_aborted && s_st.rc == 0) s_st.rc = -1;
        // W-1141: every byte is out, so every page noted is whole. Reported here, before
        // `done`, in case the last mark came after the printer task's last look; then the
        // marks are cleared, so nothing the printer task reads later is this job's.
        page_check(0);
        portENTER_CRITICAL(&s_pages_mux);
        jp_pages_reset(&s_pages);
        s_out_sent = 0;
        portEXIT_CRITICAL(&s_pages_mux);
    }

    // Set last: a peek that reads ms has every figure of the job.
    s_st.ms = (uint32_t)((esp_timer_get_time() - s_t0) / 1000);
    job_pipe_stats_t st = s_st;

    // Free for the next job before reporting: `done` is where the caller gives
    // the printer back, and the next job_pipe_begin may come the moment it
    // does. Nothing below touches the shared state.
    s_task = NULL;
    if (s_cfg.done) s_cfg.done(s_cfg.done_ctx, &st);
    // `done` runs here too now, so watch the margin; and the printer task's,
    // which runs printer_out and its resync.
    ESP_LOGI(TAG, "rip task: %u bytes of stack to spare; printer task %u",
             (unsigned)uxTaskGetStackHighWaterMark(NULL),
             s_prn ? (unsigned)uxTaskGetStackHighWaterMark(s_prn) : 0u);
    vTaskDelete(NULL);
}

esp_err_t job_pipe_init(const job_pipe_cfg_t *cfg)
{
    s_cfg = *cfg;

    // Static, because the storage has to come from PSRAM explicitly: a plain
    // xStreamBufferCreate would put a 1MB ring in internal RAM, or fail.
    size_t bytes = POOL_WANT;
    uint8_t *pool = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!pool && bytes > POOL_MIN) {
        ESP_LOGE(TAG, "no %u KB of PSRAM for the job buffer; taking 1 MB",
                 (unsigned)(bytes / 1024));
        bytes = POOL_MIN;
        pool = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (pool) s_printed = xSemaphoreCreateBinaryWithCaps(MALLOC_CAP_SPIRAM);
    if (s_printed) {
        s_pool = pool;
        s_pool_bytes = bytes;
        s_whole = xStreamBufferCreateStatic(bytes, 1, pool, &s_whole_ctl);
        s_urf   = xStreamBufferCreateStatic(bytes - OUT_BYTES, 1, pool, &s_urf_ctl);
        s_out   = xStreamBufferCreateStatic(OUT_BYTES, 1, pool + bytes - OUT_BYTES,
                                            &s_out_ctl);
        // Above the rip's 4, so a busy rip never keeps the printer waiting.
        if (xTaskCreateWithCaps(prn_task, "prn", PRN_STACK, NULL, 5, &s_prn,
                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) {
            ESP_LOGI(TAG, "job buffer %u KB in PSRAM: %u KB of URF and %u KB to print "
                     "for a job that writes printer bytes", (unsigned)(bytes / 1024),
                     (unsigned)((bytes - OUT_BYTES) / 1024), OUT_BYTES / 1024);
            return ESP_OK;
        }
        vSemaphoreDeleteWithCaps(s_printed);
        s_printed = NULL;
        s_out = NULL;
        s_pool = NULL;
    }

    heap_caps_free(pool);
    s_whole = s_urf = xStreamBufferCreate(RING_BYTES, 1);
    ESP_LOGW(TAG, "no PSRAM for the job buffer; streaming through %u bytes", RING_BYTES);
    return s_whole ? ESP_OK : ESP_ERR_NO_MEM;
}

void job_pipe_set_screen(ht_algo_t dither, int gain)
{
    s_cfg.dither = dither;
    s_cfg.gain   = gain;
}

void job_pipe_set_quality(int quality)
{
    s_quality = quality;
}

void job_pipe_set_dark(int dark)
{
    s_dark = dark;
}

void job_pipe_set_top_margin(int top)
{
    s_cfg.top_margin = top;
}

static esp_err_t begin(const char *job_name, const job_pipe_target_t *t, int continuous);

esp_err_t job_pipe_begin(const char *job_name, int continuous)
{
    return begin(job_name, NULL, continuous);
}

esp_err_t job_pipe_begin_to(const char *job_name, const job_pipe_target_t *t)
{
    return begin(job_name, t, 0);
}

static esp_err_t begin(const char *job_name, const job_pipe_target_t *t, int continuous)
{
    if (s_task) return ESP_ERR_INVALID_STATE;
    s_continuous = job_pipe_continuous(t, continuous);   // W-1090: another ImageWriter's own
    s_has_target = t != NULL;
    if (t) s_target = *t;
    // A LaserWriter's rows go to its own stage, not to the printer-bytes ring,
    // so its job keeps the whole pool for URF, as every job did before W-1066.
    // A target that writes printer bytes (a StyleWriter's, W-1103) asks for
    // the split, as the ImageWriter's job gets it.
    s_buffered = job_pipe_buffered(t, s_out != NULL);
    // W-1102: a target that keeps a page has the second half for it, and the URF the first.
    s_keep = job_pipe_keeps(t, s_pool != NULL);
    s_prn_to = job_pipe_prn_for(t, s_cfg.out, s_cfg.out_ctx);
    s_ring = s_buffered || s_keep ? s_urf : s_whole;

    // The last job's task drained the ring before it finished, so this is
    // belt and braces. Not xStreamBufferReset: with assertions on it memsets
    // the whole 1MB inside a critical section, interrupts off.
    uint8_t junk[64];
    while (xStreamBufferReceive(s_ring, junk, sizeof junk, 0) > 0) {}
    memset(&s_st, 0, sizeof s_st);
    portENTER_CRITICAL(&s_pages_mux);
    jp_pages_reset(&s_pages);
    s_out_sent = 0;
    portEXIT_CRITICAL(&s_pages_mux);
    s_t0 = esp_timer_get_time();
    s_wait_us = 0;
    s_aborted = 0;
    s_eof = t && t->read;           // nothing comes through the ring then
    if (s_eof) s_st.doc_bytes = t->held;
    strncpy(s_name, job_name && job_name[0] ? job_name : "Untitled", sizeof s_name - 1);
    s_name[sizeof s_name - 1] = '\0';

    if (xTaskCreate(pipe_task, "rip", PIPE_STACK, NULL, 4, &s_task) != pdPASS) {
        s_task = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t job_pipe_data(const uint8_t *buf, size_t n)
{
    s_st.doc_bytes += n;

    size_t sent = 0;
    while (sent < n) {
        if (s_aborted) return ESP_FAIL;
        size_t w = xStreamBufferSend(s_ring, buf + sent, n - sent, PUSH_TIMEOUT);
        if (w == 0) {
            ESP_LOGE(TAG, "pipeline stalled for %ds; abandoning the job", PUSH_SECONDS);
            s_aborted = 1;
            return ESP_FAIL;
        }
        sent += w;
    }
    return ESP_OK;
}

uint8_t *job_pipe_keep(size_t *cap)
{
    if (!s_task || !s_keep || !s_pool) {
        if (cap) *cap = 0;
        return NULL;
    }
    if (s_target.read) {
        size_t at = (s_target.held + 7) & ~(size_t)7;
        if (at >= s_pool_bytes) at = s_pool_bytes;
        if (cap) *cap = s_pool_bytes - at;
        return at < s_pool_bytes ? s_pool + at : NULL;
    }
    if (cap) *cap = OUT_BYTES;
    return s_pool + s_pool_bytes - OUT_BYTES;
}

int job_pipe_again(void)
{
    return s_task && s_target.again;
}

uint8_t *job_pipe_lend(size_t *cap)
{
    *cap = s_task ? 0 : s_pool_bytes;
    return *cap ? s_pool : NULL;
}

void job_pipe_abort(void)
{
    if (!s_task) return;
    ESP_LOGW(TAG, "job canceled; abandoning the page");
    s_aborted = 1;
}

void job_pipe_end(int ok)
{
    s_st.upload_ms = (uint32_t)((esp_timer_get_time() - s_t0) / 1000);
    if (!ok) s_aborted = 1;
    s_eof = 1;
}

void job_pipe_peek(job_pipe_stats_t *st, size_t *queued)
{
    *st = s_st;
    *queued = s_buffered ? xStreamBufferBytesAvailable(s_out) : 0;
}
