// SPDX-License-Identifier: GPL-3.0-or-later
//
// AirWriter application entry point.
//
// M4 scope: join WiFi, advertise over mDNS, answer IPP. A job is accepted and
// counted, not printed -- serial_out and printer_state land with the board.
#include <string.h>
#include <stdio.h>

#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_mac.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"

#include "test_button.h"
#include "job_gate.h"
#include "computers.h"
#include "jobs.h"
#include "halftone.h"
#include "imagewriter.h"
#include "ipp_server.h"
#include "job_pipe.h"
#include "led_grid.h"
#include "led_grid_core.h"
#include "printer_state.h"
#include "serial_out.h"
#include "settings.h"
#include "webui.h"
#include "net_provision.h"
#include "auth.h"
#include "pic_prog.h"
#include "localtalk.h"
#include "ethertalk.h"
#include "et_transport.h"
#include "at_adapter.h"
#include "at_share.h"
#include "qdpict.h"
#include "lt_node.h"
#include "laser.h"
#include "printers.h"
#include "printer_caps.h"
#include "port_policy.h"
#include "stylewriter.h"
#include "sw_status.h"
#include "qdlaser.h"
#include "qd_link.h"
#include "qd_status.h"
#include "ota_health.h"
#include "fw_update.h"
#include "stats.h"
#include "cable_test.h"
#include "testpage.h"
#include "tp_iw.h"
#include "iw_stage.h"
#include "esp_heap_caps.h"
#include "bigmem.h"
#include "memdiag.h"
#include "chip_temp.h"
#include "logbook.h"
#include "ports.h"
#include "port_detect_core.h"
#include "esp_app_desc.h"
#include "esp_partition.h"
#if CONFIG_BOOTLOADER_RESERVE_RTC_MEM
#include "bootloader_common.h"
#endif

static const char *TAG = "airwriter";

// A Kconfig bool that is off defines nothing at all, so every one of these
// needs a fallback rather than a bare CONFIG_ reference.
#ifdef CONFIG_AIRWRITER_INVERT_TX
#define AW_INVERT_TX 1
#else
#define AW_INVERT_TX 0
#endif
#ifdef CONFIG_AIRWRITER_INVERT_RX
#define AW_INVERT_RX 1
#else
#define AW_INVERT_RX 0
#endif
#ifdef CONFIG_AIRWRITER_INVERT_CTS
#define AW_INVERT_CTS 1
#else
#define AW_INVERT_CTS 0
#endif
#ifdef CONFIG_AIRWRITER_UART_LOOPBACK
#define AW_LOOPBACK 1
#else
#define AW_LOOPBACK 0
#endif

// W-1046: the way back lives below the app, in the bootloader and the
// partition table, so the sdkconfig has to carry it. sdkconfig.defaults only
// seed a new sdkconfig; an older one keeps its old values, and this is where
// that shows rather than on a board that cannot recover.
#if !CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
#error "sdkconfig predates W-1046: enable CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE (sdkconfig.defaults)"
#endif
// W-1059: the power-up reset is the bootloader hook's (airwriter_boot). IDF's
// own would erase otadata and boot ota_0 instead of the known-good slot.
#if CONFIG_BOOTLOADER_FACTORY_RESET
#error "sdkconfig predates W-1059: turn CONFIG_BOOTLOADER_FACTORY_RESET off (sdkconfig.defaults.esp32s3)"
#endif
#if !CONFIG_BOOTLOADER_RESERVE_RTC_MEM
#error "sdkconfig predates W-1059: set CONFIG_BOOTLOADER_CUSTOM_RESERVE_RTC (sdkconfig.defaults.esp32s3)"
#endif
#if CONFIG_AIRWRITER_TEST_BTN_PIN != 14
#error "the bootloader hook's reset pin (airwriter_boot, RESET_PIN) must be the test button"
#endif
// W-1048: an image that is not signed would refuse every update after it
// (IDF trusts the key that signed the running image), so every build is.
#if !CONFIG_SPIRAM_ALLOW_NOINIT_SEG_EXTERNAL_MEMORY
#error "sdkconfig predates W-1136: enable CONFIG_SPIRAM_ALLOW_NOINIT_SEG_EXTERNAL_MEMORY (sdkconfig.defaults.esp32s3)"
#endif
#if !CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT || !CONFIG_SECURE_SIGNED_APPS_RSA_SCHEME || \
    !CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT || !CONFIG_SECURE_BOOT_BUILD_SIGNED_BINARIES
#error "sdkconfig predates W-1048: copy the signing options from sdkconfig.defaults"
#endif
// W-1109: each board's build carries its own module and pins. An sdkconfig made for one
// board and switched to the other in menuconfig keeps the first board's values; this is
// where that shows. Rev 2026.11's PSRAM is on IO35-IO37: nothing may name them.
#if CONFIG_AIRWRITER_BOARD_2026_11
// The bootloader hook knows the board only by the flash size.
#if !CONFIG_SPIRAM_MODE_OCT || !CONFIG_ESPTOOLPY_FLASHSIZE_16MB
#error "a rev 2026.11 build needs octal PSRAM and 16 MB flash (sdkconfig.defaults.2026.11)"
#endif
// Without it the module is rated to 65 °C, not 85 °C.
#if !CONFIG_SPIRAM_ECC_ENABLE
#error "a rev 2026.11 build needs CONFIG_SPIRAM_ECC_ENABLE (sdkconfig.defaults.2026.11)"
#endif
#if CONFIG_AIRWRITER_HSKI_DRV_PIN != 47 || CONFIG_AIRWRITER_J4_HSKO_DRV_PIN != 13 || \
    CONFIG_AIRWRITER_J4_HSKI_PIN != 21 || CONFIG_AIRWRITER_BOARD_REV_PIN != 16 || \
    CONFIG_AIRWRITER_BOARD_LC_PIN != 15 || CONFIG_AIRWRITER_J2_DE_PIN != 7 || \
    CONFIG_AIRWRITER_J2_PIC_MCLR_PIN != 42 || CONFIG_AIRWRITER_J2_PIC_CLK_PIN != 11 || \
    CONFIG_AIRWRITER_J2_PIC_DAT_PIN != 12 || CONFIG_AIRWRITER_J2_LT_CTS_PIN != 41 || \
    CONFIG_AIRWRITER_J4_TX_PIN != 9 || CONFIG_AIRWRITER_J4_RX_PIN != 10 || \
    CONFIG_AIRWRITER_J4_DE_PIN != 3 || CONFIG_AIRWRITER_J2_SENSE_PIN != 39 || \
    CONFIG_AIRWRITER_J4_SENSE_PIN != 38
#error "this sdkconfig has rev A's pins: start sdkconfig.2026.11 again from the defaults"
#endif
#else
#if CONFIG_IDF_TARGET_ESP32S3 && (!CONFIG_SPIRAM_MODE_QUAD || !CONFIG_ESPTOOLPY_FLASHSIZE_8MB || \
    CONFIG_AIRWRITER_HSKI_DRV_PIN != 35 || CONFIG_AIRWRITER_J4_HSKO_DRV_PIN >= 0 || \
    CONFIG_AIRWRITER_BOARD_REV_PIN >= 0 || CONFIG_AIRWRITER_J2_SENSE_PIN >= 0 || \
    CONFIG_AIRWRITER_J4_SENSE_PIN >= 0)
#error "this sdkconfig has rev 2026.11's module or pins: build it with -DAIRWRITER_BOARD=2026.11"
#endif
#endif
_Static_assert(LG_RESET_FILL_MS == BTN_FILL_MS,
               "the panel's countdown must run out when the button commits");

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAILED_BIT    BIT1
#define WIFI_MAX_RETRY     8

static EventGroupHandle_t s_wifi_events;
static int s_retries;
static settings_t s_set;
static char s_ip[16] = "0.0.0.0";
static int  s_ap_mode;

// Reconnect after a drop. Once the board has had the network it never falls
// back to setup mode on its own -- a router reboot is no reason to make the
// user re-provision -- it keeps trying, backing off 1, 2, 4 ... 30 s.
static int s_wifi_was_up;
static uint32_t s_backoff_ms = 1000;
static esp_timer_handle_t s_reconnect;

static void reconnect_cb(void *arg)
{
    (void)arg;
    esp_wifi_connect();
}

// Last job, for the status page.
static char   s_last_job[64];
static int32_t s_last_job_id;          // what the log calls it: it never holds the name (W-1136)
static int    s_printing;
static size_t s_last_pages, s_last_bytes;
// W-1161: pages whose last byte has reached the printer in the AirPrint job now printing
// (pipe_page_out): what a job that stops short has printed, for its count.
static volatile int s_stats_pages;
// W-1132: what s_printing is busy with is a print-head cleaning (sw_clean_web to the end of
// sw_clean_task): the settings page says Cleaning for the StyleWriter, not Printing.
static volatile int s_cleaning;

// The real mutual exclusion between a real IPP job and a test page: taken
// (blocking) at the top of doc_begin and (non-blocking) for a test page, given
// back in job_finished -- when the job has printed, not when its upload
// ended -- and at the bottom of test_page_task. s_printing above is
// merely the status page's idea of "busy" -- it is not itself a lock, since
// checking it and then setting it is not atomic across tasks.
//
// A binary semaphore, not a mutex: a test page takes it on the test button's
// poll task and test_page_task gives it back, and a mutex given by a task that
// does not hold it trips FreeRTOS's priority-disinherit assert (W-1033).
static SemaphoreHandle_t s_job_lock;

// W-1048: a firmware update holds s_job_lock from its start to the restart,
// and gives way to a job that arrives meanwhile. A job that finds the lock
// taken raises this; the update reads it between chunks and lets go. Only
// jobs raise it -- a refused CTRL-X kick or TashTalk flash is not a job.
// The test page holds s_job_lock, and a second tap cancels it (W-1049). The
// tap and the page's end decide under s_tap_mux, so a tap landing as the page
// finishes can never set its cancel on the next job instead.
static portMUX_TYPE s_tap_mux = portMUX_INITIALIZER_UNLOCKED;
static int s_test_running;      // the test page holds the lock
static int s_sw_test_running;   // ... and it is a StyleWriter's or a 300's: a session, not ImageWriter writes
static volatile int s_test_cancel;  // a second tap asked to stop it
// W-1165: a tap stops a vintage Mac's job too. Its start and end set s_lt_owns under
// s_tap_mux, so a tap as the job ends never lands its cancel on the next one.
static int s_lt_owns;               // a Mac's job to the port's printer holds the lock
static int s_swa_owns;              // W-1193: a Mac's own StyleWriter driver's job does
static int s_lws_owns;              // W-1301: a Mac's LaserWriter 300 job, from its claim to its last page
static volatile int s_relay_stopped;    // a tap stopped the job the relay carries

static volatile int s_job_waiting;
// Uptime seconds of the last job's start or end, -1 for none yet:
// auto-update installs only once the board has been idle for a while.
static volatile int32_t s_last_job_s = -1;

// The settings page's Print Jobs: a job starts, for the printer of record `id` (0 for none).
// The names in it are people's and go nowhere else.
static void jobs_open(int id, const char *doc, const char *from)
{
    char pname[JOBS_NAME_MAX] = "", product[4], version[4];
    printers_describe(id, pname, sizeof pname, product, sizeof product, version, sizeof version);
    jobs_start(id, pname, doc, from);
}

// An AirPrint job's.
static void jobs_open_ipp(int id, const char *doc, const ipp_job_opts_t *opts)
{
    char from[JOBS_FROM_MAX];
    jobs_from_client(opts ? opts->agent : NULL, opts ? opts->user : NULL, from, sizeof from);
    jobs_open(id, jobs_doc_name(opts ? opts->agent : NULL, doc), from);
}

// A vintage Mac's: by its own name when it has given one, else by its way in. What it prints
// has no name that reaches the board.
static void jobs_open_mac(int id, int link)
{
    char from[AT_MAC_MAX];
    at_mac_name(link, from, sizeof from);
    if (!from[0])
        strcpy(from, link == AT_LINK_TUNNEL ? "Basilisk II" : link == AT_LINK_ZONE ? "Infinite Mac"
                     : link == AT_LINK_RADIO ? "Mac on EtherTalk" : "Mac on LocalTalk");
    jobs_open(id, "", from);
}

static void job_touch(void)
{
    s_last_job_s = (int32_t)(esp_timer_get_time() / 1000000);
}

// For the log, which leaves flash alone while a job is on or just ended. Reads the count,
// never takes the lock: it's a binary semaphore, and a job arriving in that instant would be
// told the board was busy.
static int job_busy(void)
{
    if (!s_job_lock || uxSemaphoreGetCount(s_job_lock) == 0) return 1;
    int32_t last = s_last_job_s;
    return last >= 0 && esp_timer_get_time() / 1000000 - last < 5;
}

// ---------------------------------------------------------------- raster
// A bring-up check that the raster components run on this silicon, not just
// that they compile. Cheap enough to keep on the boot path.

#define SELFTEST_W 256
#define SELFTEST_H 16

static void count_out(void *ctx, const uint8_t *buf, size_t n)
{
    (void)buf;
    *(size_t *)ctx += n;
}

static void raster_selftest(void)
{
    ht_t h;
    if (ht_init(&h, HT_ATKINSON, SELFTEST_W) != 0) {
        ESP_LOGE(TAG, "raster selftest: ht_init failed");
        return;
    }

    // Once at boot: from the heap, not 2.3 KB of .bss held for good (W-1094).
    iw_t *w = big_calloc(1, sizeof *w);
    if (!w) {
        ht_free(&h);
        ESP_LOGE(TAG, "raster selftest: no memory");
        return;
    }
    size_t emitted = 0;
    iw_init(w, SELFTEST_W, count_out, &emitted);
    iw_begin_page(w);

    uint8_t gray[SELFTEST_W];
    uint8_t bits[(SELFTEST_W + 7) / 8];
    for (uint32_t y = 0; y < SELFTEST_H; y++) {
        for (uint32_t x = 0; x < SELFTEST_W; x++)
            gray[x] = (uint8_t)(x * 255 / (SELFTEST_W - 1));
        ht_row(&h, gray, bits);
        iw_row(w, bits);
    }

    iw_end_page(w);
    free(w);
    ht_free(&h);
    ESP_LOGI(TAG, "raster selftest: %ux%u page -> %u printer bytes",
             SELFTEST_W, SELFTEST_H, (unsigned)emitted);
}

// ------------------------------------------------------------- document
// The document goes straight into the raster pipeline. What comes out is the
// ImageWriter byte stream -- the exact bytes serial_out will put on the wire
// once there is a board to put them on. Until then they are checksummed, which
// is enough to compare the device against tools/rip byte for byte.

// CRC-32/ISO-HDLC, computed without a table: 256 entries of flash is not worth
// it at these rates, and this runs once per output byte, not per pixel.
static uint32_t crc32_up(uint32_t crc, const uint8_t *buf, size_t n)
{
    crc = ~crc;
    while (n--) {
        crc ^= *buf++;
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1)));
    }
    return ~crc;
}

static uint32_t s_stream_crc;

// Set when serial_out gave up on a stalled printer mid-job. job_pipe_cfg_t's
// out callback returns void, so the failure travels in this flag instead and
// job_finished() reads it for the post-mortem.
static int s_printer_failed;

// Set by doc_cancel: the job ended because the person cancelled it, which the
// panel shows as done, not as a red failure.
static volatile int s_job_cancelled;

// Set by doc_begin to record whether job_pipe_begin actually started the
// pipeline task. doc_end reads it to decide whether job_pipe_end is safe to
// call.
static int s_job_pipe_ok;

// ------------------------------------------------------------- the printer sockets
// W-1179: what the board keeps of each socket's printer (ports.h: 0 J2 port 1, 1 J4 port 2). Rev
// A and AirWriter LC use socket 0 alone. On rev 2026.11 both sockets may hold a printer, both
// shared at once; jobs stay one at a time under the one job lock, and whatever holds the lock
// selects the socket it talks to (printer_sock_select): a job its record's, the port task each
// socket in turn. Code that runs under the lock with a socket selected reads it through P; the
// serial line's callbacks, the page and the panel name the socket they mean.
typedef struct {
    // W-1064: which ribbon is in, from the printer's self-ID (a StyleWriter's cartridge too).
    // What AirPrint clients see follows it, and RGB pages print in colour only while it says
    // colour. Port 1's is saved, so a restart advertises what the printer last said instead of
    // black until it answers.
    volatile uint8_t     ribbon;          // iw_ribbon_t
    volatile int         ribbon_want;     // ask the idle printer, from ribbon_due on
    volatile TickType_t  ribbon_due;
    volatile TickType_t  line_low_at;     // when HSKo last went false
    volatile int         line_seen;       // serial_out has reported the line
    volatile int         iw_ready;        // HSKo as last reported, -1 before
    // W-1116: an ImageWriter record reads Ready only once ESC ? has named its model since the
    // line came up, never from the line alone, so the page never shows the wrong ImageWriter for
    // a moment. Cleared on a line-up after a second or more down, set when ESC ? names the
    // current record's model (or an original ImageWriter record's silent line).
    volatile int         iw_named;
    volatile int         self_id_quiet;   // an idle ESC ? got nothing, logged once (ribbon_ask)
    // W-1103: a StyleWriter on the port. Its HSKo says nothing, so its own answers are its state:
    // `iw_ready` is then what they say (-1 before the first), not the line. W-1102: the socket's
    // record's family (printers_changed). PR_FAM_IMAGEWRITER also stands for a socket with no
    // family yet: the line speaks for both (port_fam_norm).
    volatile pr_family_t fam;
    volatile int         answering;       // its printer answered its last question
    volatile sw_state_t  sw_state;        // and what it said (a job's session also reports it)
    volatile int         sw_cart;         // pr_live_t.cart: 0 not read yet, 1 black, 2 colour
    volatile int         hsko;            // HSKo as last reported, whichever printer is there
    volatile uint32_t    line_drops;      // and how often it has gone down
    // Events for the port task (kick_task), set by whoever knows and cleared by what acts on them.
    volatile int         look;            // boot, setup or the Printers section asked
    volatile int         confirm_sw;      // the person named its printer a StyleWriter
    volatile int         confirm_sw_id;   // ...the record they picked (pr_port_sw_found)
    volatile int         link_check;      // the record's kind changed: the link may be the wrong one
    volatile int         screen_check;    // the record changed under a job: its screen follows after
    // The port task's books between its calls of port_policy (port_policy.h's port_in_t).
    uint32_t             last_plain_ms, last_status_ms;
    int                  plain_asked, plain_unanswered, event_plain, full_due, silent;
    int                  unrecognized;    // port_unrecognized as the printer list was last told it
    // A reply to the StyleWriter's `?` that names no model AirWriter knows (sw_odd_cb): the last
    // one, logged once, and whether the port's last question got one with no pick to take it for.
    uint8_t              odd[16];
    size_t               odd_n;
    volatile int         sw_odd;
    // W-1116: an act to repeat at once (port_in_t.confirm), set after a seen call that returned
    // PR_SEEN_AGAIN (one sighting of an answer that would change the list: a model with no
    // record, or one that would replace a Something else record or drop an Unknown one; the
    // same answer twice makes the change, R16). Read on the LocalTalk task too (lt_print_begin).
    volatile port_act_t  confirm;
    // W-1116: the last printers_port_seen result ribbon_ask kept, for the port task: the record
    // id the ESC ? answer belongs to, PR_SEEN_AGAIN (asked again first), or -1.
    int                  seen_again;
    volatile int         look_person;     // the pending look is the person's Look for Printers
    // Bumped by every ask for a look (look_ask_p) and every line-up edge, so the port task's
    // write-back after an act clears only what it saw before the act, never one asked for while
    // its exchange ran (up to ~1.7 s): a model change or a Look then is still owed.
    volatile uint32_t    look_gen, ribbon_gen;
    // Its StyleWriter answered before the session began (a job, the test page, a cleaning): if
    // the session then gets nothing, the socket is looked at once when it is over.
    volatile int         sw_was_answering;
    // A session (a job, the test page, a cleaning, the person's pick) got no answer from its
    // StyleWriter since it last answered: the original then reads as offline when idle and
    // silent (sw_idle_silent), until it answers or the next session begins.
    volatile int         sw_job_silent;
    // Its StyleWriter was sent a job's end (`E l`: a job, the test page or a cleaning ended
    // well) and no reset has woken it since: a 2200, 2400 or 2500 goes dark about 5 minutes
    // later and answers nothing until a job's reset wakes it, so its silence reads as ready
    // (sw_idle_silent). Answering meanwhile leaves it set: the dark comes after.
    volatile int         sw_asleep;
    volatile sw_model_t  sw_asleep_model; // whose: another StyleWriter there is not asleep
    // W-1193: when its StyleWriter was last reset (ms since boot, 0 for never), by the board
    // (sw_reset_sent_cb) or by a Mac's driver as its first bytes through the adapter's pipe
    // (swa_port_write). Nothing resets it again inside SW_RESET_GAP_MS. Under the job lock.
    uint64_t             sw_reset_ms;
    // W-1102: a Personal LaserWriter 300 on it. Its state as it last said it (a job's session
    // reports it too), and the clock on HSKi as serial_out last reported it: clocked, and its rate.
    volatile qd_state_t  qd_state;
    volatile int         clocked, clock_hz;
    // The port task's books for port_policy's clocked port (port_in_t.last_qd_ms, qd_asked).
    uint32_t             last_qd_ms;
    int                  qd_asked;
    // Whether the last job's stream was cut mid-command (W-1041). Only the task holding
    // s_job_lock touches it: doc_begin through job_finished, or a test page.
    iw_link_t            link;
    // The socket's sense went from a printer with power to clear (rev 2026.11): the printer
    // was switched off, or unplugged. Set by the socket task; taken under the job lock at a
    // job's next write (paper_to_tof), where the link learns it.
    volatile int         power_lost;
    // The port task's own: the boot look done, and the line drops it has seen.
    int                  boot_looked;
    uint32_t             drops;
} psock_t;

#define PSOCK_INIT { .iw_ready = -1, .hsko = -1, .fam = PR_FAM_IMAGEWRITER, .sw_state = SWS_OFFLINE, \
                     .qd_state = QDS_OFFLINE, .seen_again = -1 }
static psock_t s_ps[PORTS_MAX] = { [0 ... PORTS_MAX - 1] = PSOCK_INIT };

// The socket whose printer line is selected (ports.h: 0 J2, 1 J4), -1 for none. Changed only
// under the job lock (printer_sock_select).
static volatile int s_psock;
// The selected socket's state, for code that runs under the job lock.
#define SK (s_psock > 0 ? s_psock : 0)
#define P  (&s_ps[SK])
static int psock_of(const psock_t *p) { return (int)(p - s_ps); }
#if CONFIG_AIRWRITER_BOARD_2026_11
#define AW_BOARD_2026_11 1
#else
#define AW_BOARD_2026_11 0
#endif
// A socket's name in the log: "printer port" on a board with one, "port 1" or "port 2" on rev
// 2026.11.
// " on port 1" or " on port 2" after a log line on rev 2026.11, "" on a board with one socket.
static const char *port_on_tag(int k)
{
#if CONFIG_AIRWRITER_BOARD_2026_11
    return k ? " on port 2" : " on port 1";
#else
    (void)k;
    return "";
#endif
}

static const char *port_tag(int k)
{
#if CONFIG_AIRWRITER_BOARD_2026_11
    return k ? "port 2" : "port 1";
#else
    (void)k;
    return "printer port";
#endif
}

// A look on one socket: its port task asks it again.
static void look_ask_p(psock_t *p) { p->look = 1; p->look_gen++; }
static void printer_sock_select(int k);

static void resync_out(void *ctx, const uint8_t *buf, size_t n)
{
    esp_err_t *err = (esp_err_t *)ctx;
    if (*err == ESP_OK) *err = serial_out_write(buf, n);
}

// A write failed: the printer stayed paused past STALL_ABORT, or the job was
// cancelled. Abort the job so the rip task winds down and job_pipe drops the
// rest of the job's bytes instead of pushing them at a dead line. On the
// printer task, the one writing.
static void printer_fail(void)
{
    s_printer_failed = 1;
    // The dead job's queued tail must not reach the printer when paper
    // returns -- it would print garbage ahead of the next job.
    serial_out_purge();
    job_pipe_abort();
}

// doc_end's verdict on the transfer, for job_finished on the pipeline task.
static volatile int s_doc_ok;

// The AirPrint printer (slot) the LaserWriter job in the pipeline is for (W-1082).
static int s_laser_slot = 1;

// An IPP job holds s_job_lock: from doc_claim's take to job_finished's give.
// A Cancel-Job before doc_begin must not reach the printer another job owns
// -- a LocalTalk job holds it for minutes (W-1053 review). ipp_server passes
// the cancel on again once begin returns.
static volatile int s_ipp_owns;

// The printer stream: checksummed so the device can be compared with tools/rip
// byte for byte, then put on the wire.
// The last stream left the paper away from top of form (cut, or a Mac's that
// stopped mid-page): a form feed first, so this job starts on a fresh page.
// Outside the CRC, as the resync is; after it, in text mode.
static esp_err_t paper_to_tof(void)
{
    if (P->power_lost) {
        P->power_lost = 0;
        iw_link_power_lost(&P->link);
    }
    if (!iw_link_need_ff(&P->link) || AW_LOOPBACK) return ESP_OK;
    ESP_LOGW(TAG, "the paper was left mid-page; a form feed first");
    static const uint8_t ff[] = { 0x0C };
    return serial_out_write(ff, sizeof ff);
}

static void printer_out(void *ctx, const uint8_t *buf, size_t n)
{
    (void)ctx;
    s_stream_crc = crc32_up(s_stream_crc, buf, n);
    if (s_printer_failed) return;
    // The last job was cut short, so the printer may still be counting a
    // strip's graphics bytes: flush that before this job's first byte. Flow
    // controlled like the job, so it waits out a paused printer; outside the
    // CRC, which is the job's stream alone. Loopback has no printer to resync,
    // and the extra bytes would fail its byte count.
    if (iw_link_need_resync(&P->link) && !AW_LOOPBACK) {
        ESP_LOGW(TAG, "last job was cut short; resyncing the printer first");
        esp_err_t err = ESP_OK;
        iw_resync(resync_out, &err);
        if (err != ESP_OK) { printer_fail(); return; }
    }
    if (paper_to_tof() != ESP_OK) { printer_fail(); return; }
    if (serial_out_write(buf, n) != ESP_OK) printer_fail();
}

// ------------------------------------------------------------- ribbon
// W-1064: which ribbon is in, from the printer's self-ID. What AirPrint
// clients see follows it (the colour attributes and TXT keys, same UUID), and
// RGB pages print in colour only while it says colour. Saved, so a restart
// advertises what the printer last said instead of black until it answers.
// W-1082: which printer the panel's printer line follows. While a LaserWriter
// job prints, or with no ImageWriter shared and a LaserWriter shared, the
// LaserWriter's readiness (laser_ready); while the port prints, its HSKo; idle,
// the box's (W-1088): ready while the port printer is, if its record is shared, or any
// shared LaserWriter is (box_ready).
enum { LINE_IW, LINE_LASER };
static volatile int        s_line_src = LINE_IW;
static volatile int        s_laser_owns;       // the job in the pipeline is the LaserWriter's

static volatile pr_family_t s_job_fam;         // the family whose own job is in the pipeline, PR_FAM_NONE otherwise

// A job, test page or cleaning is under way. s_job_lock alone doesn't say so: the port task
// holds it for its own questions to the printer port, and a Mac's finished StyleWriter job
// for the gap after a reset (swa_reset_hold). A job's flags go up just after it takes the lock.
static int real_job_on(void)
{
    return s_printing || s_ipp_owns || s_job_fam != PR_FAM_NONE;
}

// What a person asks for at the test button or on the settings page waits this long for a job
// lock held with no job on (job_gate.h): past the port task's usual questions, about 2.3 s at
// most, and short, since the page's waits are on the web server's one task.
#define ASK_WAIT_MS 3000

static int  job_lock_try(void)          { return xSemaphoreTake(s_job_lock, 0) == pdTRUE; }
static void job_lock_give(void)         { xSemaphoreGive(s_job_lock); }
static void job_lock_rest(uint32_t ms)  { vTaskDelay(pdMS_TO_TICKS(ms)); }
static const job_gate_t k_ask_gate = { .try_lock = job_lock_try, .unlock = job_lock_give,
                                       .job_on = real_job_on, .rest = job_lock_rest };

// Why one of the settings page's actions can't have the printer now, for the page, with no
// period: the page or the caller adds it.
static const char *page_refusal(int job)
{
    if (job) return "The printer is busy. Try again when it’s done";
    if (fw_update_running()) return "AirWriter is updating. Try again when it’s done";
    ESP_LOGW(TAG, "settings page: the job lock stayed held with no job on");
    return "Still looking for printers. Try again in half a minute";
}

// The job lock for one of the settings page's actions, on the web server's task. NULL once it
// is taken, else the refusal: at once for a job, test page or cleaning, and after ASK_WAIT_MS
// for a lock held with none on. What the caller read before this may have changed by the end
// of a wait, so it looks again under the lock. An action that takes it twice says since when it
// has been at it, and waits no longer in all.
static uint32_t uptime_ms(void);
static const char *page_job_lock_since(uint32_t t0)
{
    uint32_t spent = uptime_ms() - t0;
    job_gate_res_t r = job_gate_take(&k_ask_gate, spent < ASK_WAIT_MS ? ASK_WAIT_MS - spent : 0);
    return r == JOB_GATE_TAKEN ? NULL : page_refusal(r == JOB_GATE_JOB);
}
static const char *page_job_lock(void) { return page_job_lock_since(uptime_ms()); }

// W-1102: the line (HSKo) speaks for an ImageWriter, and for a port with no family yet; a
// StyleWriter's or a QuickDraw LaserWriter's own answers are its state.
static pr_family_t port_fam_norm(pr_family_t f)
{
    return f == PR_FAM_NONE ? PR_FAM_IMAGEWRITER : f;
}

static int port_line_speaks(const psock_t *p)
{
    return p->fam == PR_FAM_IMAGEWRITER || p->fam == PR_FAM_NONE;
}

// W-1179: socket k does the printer job (rev A's and the LC's J2 always does).
static int sock_prints(int k)
{
    return k >= 0 && k < ports_count() && ports_job(k) == PORT_JOB_PRINTER;
}

// The socket of the port job in progress, or the last one (a failure shows on its printer
// until it clears): set where a job, test page, cleaning or vintage Mac's job begins, with its
// socket selected under the job lock.
static volatile int s_job_sock;
// That job's printer answers for itself (a StyleWriter, a QuickDraw LaserWriter) and had not
// answered when the job was taken: until it does, nothing shows it printing or there
// (job_start_post, port_live). Set or cleared where each job begins, before the job shows as
// on, and cleared by the printer's first answer; read only while a job is on.
static volatile int s_job_unheard;
// The port record that job was sent to (a phone's, a test page, a cleaning, a Mac's through the
// StyleWriter adapter); 0 for a Mac's ImageWriter job, which is the socket's own printer's.
static volatile int s_job_rec;

// A job, test page or cleaning is at socket k's printer now.
static int job_on(int k)
{
    return s_printing && !s_laser_owns && k == s_job_sock;
}

// Something prints and socket k is the port job's socket: what rev A's one port did while
// anything printed (a LaserWriter's job included), its line's changes are left for after.
static int busy_on(int k)
{
    return s_printing && k == s_job_sock;
}

// A port job (a phone's, a test page, a cleaning) for record `id` talks to that record's socket,
// the one its printer was last seen on (or the first doing the printer job, should that socket
// be doing LocalTalk now). Under the job lock, before anything goes to the printer.
static void job_sock_take(int id)
{
    int k = printers_record_sock(id);
    if (!sock_prints(k)) k = ports_with(PORT_JOB_PRINTER);
    printer_sock_select(k);
    s_job_sock = SK;
    s_job_rec = id;
    s_job_unheard = 0;
}

// A StyleWriter's or a QuickDraw LaserWriter's job begins at socket k, its family the socket's
// already: the panel is told, and that the printer has not answered if it is not showing
// itself now (as port_live reads present), so the job is held with the port still Offline.
static void job_start_post(int k);
static int job_unheard_at(int k);

static pr_family_t port_fam_of_mode(port_mode_t m)
{
    return m == PORT_STYLEWRITER ? PR_FAM_STYLEWRITER
         : m == PORT_QDLASER ? PR_FAM_QDLASER : PR_FAM_IMAGEWRITER;
}
static TaskHandle_t        s_kick_handle;      // the port task (kick_task)
// Asks each printer socket's port task to look again (psock_t.look), as the person's Look for
// Printers and a change to the list do.
static void look_ask(void)
{
    for (int k = 0; k < PORTS_MAX; k++) look_ask_p(&s_ps[k]);
}
// The last job's reason for a person, when it has one (/api/status job_error), cleared as the
// next job starts: a 300 page that didn't fit in its memory. And that job's first such page.
static char                s_job_error[64];
static volatile int        s_qd_bad_page;
static volatile int        s_qd_skipped;       // W-1141: pages of the job too big to print
// W-1116: the AirPrint printer (slot) the port's job came in on, and its record id, from the
// sink's ctx (printers.c's slot_ctx). The job's end goes back to the slot; the record is the
// job's own family (doc_begin) and the ImageWriter gate's (colour_ok), not the port's.
static int                 s_port_job_slot, s_port_job_record;

// A port job's last lines: the job lock back, then its phone told. The slot is the caller's copy:
// a Mac waiting for the printer (W-1301) may take the lock in between and set s_port_job_slot.
static void port_job_over(int slot, int printed)
{
    xSemaphoreGive(s_job_lock);
    ipp_server_job_done_for(slot, printed);
}
// W-1116: what an ImageWriter job's (or test page's) own ESC ? and plain questions got, for its
// gate (pr_job_gate): the family (pr_heard_t) and the model it named. Reset as the job's wait
// begins; never the list's history, so a printer that answered before the job and was
// unplugged neither ends the job as "another printer" nor passes it. Written and read on the
// task that holds the job lock.
static int                 s_job_heard, s_job_heard_model;
// The job's wait for its printer ends at this uptime (colour_ok, test_page_task), so the
// re-asks after a lost answer never run past one stall limit in all.
static uint32_t            s_job_deadline_ms;
// The upload was cut short (doc_end with ok 0): the job is ending, and its wait for the
// printer must stop now, as a cancel does.
static volatile int        s_job_dropped;
static void port_push(ps_state_t box);

static char s_suffix[8];            // the MAC's last two bytes, the default hostname's

// W-1079: what the page last saved, beside s_set's names in use since boot:
// a new name or hostname reaches mDNS and the Chooser only at a restart.
static char s_saved_model[SET_QUEUE_MAX], s_saved_name[SET_QUEUE_MAX], s_saved_host[SET_HOST_MAX];
// W-1081: whether a socket's PIC (U7 on J4, rev 2026.11's U10 on J2) runs TashTalk, for the
// AppleTalk Port card: asked at boot, whenever its node starts, and after a flash. Unknown
// until then.
typedef enum { LT_CHIP_UNKNOWN, LT_CHIP_OK, LT_CHIP_NONE, LT_CHIP_NO_TASHTALK,
               LT_CHIP_SILENT } lt_chip_t;
static volatile lt_chip_t s_lt_chip[PORTS_MAX];
static lt_chip_t lt_chip_shown(void);
// One start or probe at a time: page, boot. W-1186: and no start while a socket's job changes
// hands (sock_job_move takes it under the job lock, never the other way round): a socket's
// UART has one driver, and a node started between its park and the printer line's unpark, or
// before its socket is told to listen, would take the UART or send into a printer. On every
// build, a board with no PIC pins included.
static SemaphoreHandle_t s_lt_mx;

static const char *lt_chip_name(lt_chip_t c)
{
    switch (c) {
    case LT_CHIP_OK:          return "ok";
    case LT_CHIP_NONE:        return "no_chip";
    case LT_CHIP_NO_TASHTALK: return "no_tashtalk";
    case LT_CHIP_SILENT:      return "silent";
    default:                  return "unknown";
    }
}

// An ImageWriter's print quality by name (imagewriter.h iw_quality_t), for the log.
static const char *quality_name(int q)
{
    return q == IW_Q_DRAFT ? "draft" : q == IW_Q_BEST ? "best" : "normal";
}

// The page saved queue, hostname, dither or gain (W-1068): re-read them, and
// give the pipe and the test page the screen they now name. The hostname
// and queue still take a restart to reach mDNS, as they always have.
static void lt_port_apply(int on);
static void line_source(void);

static void general_saved(void *ctx)
{
    (void)ctx;
    settings_t fresh;
    if (settings_load(&fresh, s_suffix) != ESP_OK) return;
    // W-1088: the port printer's record holds its screen; the old Printer
    // pane's save reaches it here.
    if (strcmp(fresh.dither, s_set.dither) || fresh.gain != s_set.gain)
        printers_port_set_screen(fresh.dither, fresh.gain);
    strncpy(s_set.dither, fresh.dither, sizeof s_set.dither - 1);
    s_set.gain = fresh.gain;
    ht_algo_t algo;
    if (ht_algo_from_name(s_set.dither, &algo)) algo = HT_ATKINSON;
    job_pipe_set_screen(algo, s_set.gain);
    ESP_LOGI(TAG, "screen now %s, gain %u%%", s_set.dither, s_set.gain);
    if (fresh.top_margin != s_set.top_margin) {
        s_set.top_margin = fresh.top_margin;
        job_pipe_set_top_margin(s_set.top_margin);
        ESP_LOGI(TAG, "top margin now %d/144 in", s_set.top_margin);
    }
    // W-1079: the names wait for a restart; the switches act now.
    snprintf(s_saved_model, sizeof s_saved_model, "%s", fresh.model);
    snprintf(s_saved_name, sizeof s_saved_name, "%s", fresh.name);
    snprintf(s_saved_host, sizeof s_saved_host, "%s", fresh.hostname);
    if (fresh.airprint != s_set.airprint) {
        s_set.airprint = fresh.airprint;
        ipp_server_set_airprint(s_set.airprint);
        line_source();                       // W-1082: no ImageWriter, the LaserWriter's lights
    }
    if (fresh.lt_port != s_set.lt_port) {
        s_set.lt_port = fresh.lt_port;
        lt_port_apply(s_set.lt_port);
    }
    if (fresh.rainbow != s_set.rainbow) {
        s_set.rainbow = fresh.rainbow;
        led_grid_set_gamer(s_set.rainbow);
    }
    if (fresh.stats != s_set.stats) {        // W-1161: unchecked, what was counted goes
        s_set.stats = fresh.stats;
        stats_set_on(s_set.stats);
    }
    s_set.theme = fresh.theme;
    // W-1179: a socket set to a job takes it as soon as no job holds the lock (sock_jobs_tick).
    for (int i = 0; i < 2; i++) {
        if (fresh.port_set[i] == s_set.port_set[i]) continue;
        s_set.port_set[i] = fresh.port_set[i];
        ESP_LOGI(TAG, "port %d set to %s", i + 1, fresh.port_set[i] == SET_PORT_PRINTER ? "printer"
                 : fresh.port_set[i] == SET_PORT_LOCALTALK ? "localtalk" : "auto");
        if (s_kick_handle) xTaskAbortDelay(s_kick_handle);
    }
}

static const char *ribbon_name(uint8_t r)
{
    return r == IW_RIBBON_COLOUR ? "colour" : r == IW_RIBBON_BLACK ? "black" : "unknown";
}

// Asks the printer which ribbon is in. The caller holds s_job_lock, with
// nothing of a job sent yet. ESC ? needs the printer ready (a deselected one
// does not answer) and between commands (after a stream cut mid-graphics it
// would be taken as dots). Idle, a printer that is not ready, or one left
// mid-graphics, is left alone. For a job it must not be: a colour page on a
// ribbon swapped while the printer was off would print four passes in black.
// So a job waits for the line as its first write would, and sends the resync
// its first write would have sent. 1 when the printer answered as an ImageWriter.
// The job (or test page) whose printer is being waited for is ending: a cancel, the test
// page's second tap, or an upload cut short. Nothing waits on the printer past it.
static int job_stopping(void)
{
    return s_job_cancelled || s_test_cancel || s_job_dropped;
}

// W-1116: an ImageWriter job's (or test page's) plain question: has a StyleWriter taken the
// port? Its bytes are harmless to an ImageWriter (bench 2026-10-27). The link goes back to the
// ImageWriter's afterwards whatever record is on the port now (stylewriter_ask_plain puts it
// back to the port's record's, which may be a StyleWriter's while this job's record is an
// ImageWriter). One that answers is this job's answer (its gate aborts: the page was ripped
// for an ImageWriter) and is recorded, so it comes online.
static sw_model_t job_ask_plain(void)
{
    sw_model_t sw = stylewriter_ask_plain();
    stylewriter_link(0);
    if (sw != SW_NONE) {
        s_job_heard = PR_HEARD_STYLEWRITER;
        s_job_heard_model = pr_model_from_sw(sw);
        printers_port_seen_sw(SK, sw);
    }
    return sw;
}

// ESC ?, under ribbon_ask's rules. The printer acts on a command when it reaches the line
// holding it (the note under Table 6-7), so if it said nothing, end the line. Idle, the head is
// at the left margin and a CR moves nothing.
static int self_id_query(uint8_t *reply, size_t cap)
{
    static const uint8_t self_id[] = { 0x1B, '?' }, cr[] = { '\r' };
    serial_out_rx_drop();
    int n = serial_out_query(self_id, sizeof self_id, reply, cap, 500);
    return n ? n : serial_out_query(cr, sizeof cr, reply, cap, 1000);
}

static int ribbon_ask(int for_job)
{
    if (AW_LOOPBACK) { P->iw_named = 1; return 0; }  // no printer to ask: the record reads Ready
    P->seen_again = -1;                  // no answer unless printers_port_seen is reached below
    // W-1088: ESC ? also finds what is on the port, so it goes to anything
    // but a printer the person said is something else.
    port_mode_t mode = printers_port_mode(SK);
    // W-1116: on a Something else port only the person's own Look for Printers asks (the policy
    // sends PA_ESCQ for that alone); a job's or test page's never does.
    // ...and the repeat of what that look sighted once (the look is over by then, port_after
    // ends it; the same answer twice replaces the Something else record, R16).
    if (mode == PORT_UNKNOWN_SAID && (for_job || (!P->look_person && P->confirm != PA_ESCQ)))
        return 0;
    // W-1116: a job's or test page's ESC ? is its own record's, an ImageWriter by construction
    // (doc_begin and test_page_to took this path for one), whatever record is on the port now:
    // a StyleWriter that answered before and was unplugged must not keep the job from waiting
    // for its ImageWriter. It waits for the line to its deadline (s_job_deadline_ms: one stall
    // limit in all, the plain questions' time counted), and every 5 s with the line down asks
    // whether a StyleWriter took the quiet port; one answering ends the wait.
    //
    // Then its ESC ? waits the idle one's settle (W-1064) after a line-up: a II switched on
    // mid-wait does not answer its first ESC ? yet, and with an original ImageWriter record
    // listed its silence would be taken for the original's. The settle is the job's own: 2 s
    // from when this wait first saw the line up, since serial_out's line task and this loop poll
    // the same pin every 100 ms and either may see the edge first; and a line-up the line task
    // saw just before the job (P->ribbon_due still ahead) is waited out too. Never more than
    // 2.5 s, however stale P->ribbon_due is; a cancel or a cut upload ends it, and a line that
    // goes down again inside it is waited for anew.
    uint32_t plain_at = uptime_ms();
    int saw_down = 0;                   // this ask found the line down
    for (;;) {
        while (for_job && !serial_out_clear() && !job_stopping() &&
               (int32_t)(s_job_deadline_ms - uptime_ms()) > 0) {
            saw_down = 1;
            vTaskDelay(pdMS_TO_TICKS(100));
            if (uptime_ms() - plain_at >= 5000) {
                if (job_ask_plain() != SW_NONE) return 0;     // a StyleWriter: not one ImageWriter byte
                plain_at = uptime_ms();
            }
        }
        if (!serial_out_clear()) return 0;
        if (!for_job) break;
        if (job_stopping()) return 0;
        TickType_t t0 = xTaskGetTickCount();
        TickType_t hold = saw_down ? pdMS_TO_TICKS(2000) : 0;
        if (P->ribbon_want) {
            TickType_t left = P->ribbon_due - t0;
            if ((int32_t)left > 0 && left > hold) hold = left;
        }
        if (hold > pdMS_TO_TICKS(2500)) hold = pdMS_TO_TICKS(2500);
        while (!job_stopping() && xTaskGetTickCount() - t0 < hold)
            vTaskDelay(pdMS_TO_TICKS(100));
        if (job_stopping()) return 0;
        if (serial_out_clear()) break;
        if ((int32_t)(s_job_deadline_ms - uptime_ms()) <= 0) return 0;
        saw_down = 1;                   // down again inside the settle
    }
    // W-1116: a job's or test page's plain question goes before any ImageWriter byte -- the
    // resync, ESC ?, the CR -- whenever the line is up: a StyleWriter that raised its line and
    // heard ESC ? first would stop listening until a reset, and an original ImageWriter record
    // would then take its silence for its own line. One that answers is this job's answer and
    // nothing else is sent. The question is harmless to an ImageWriter (bench 2026-10-27).
    if (for_job && job_ask_plain() != SW_NONE) return 0;
    if (P->link.dirty) {
        if (!for_job) return 0;
        esp_err_t err = ESP_OK;
        iw_resync(resync_out, &err);
        if (err != ESP_OK) return 0;
        iw_link_resynced(&P->link);
        ESP_LOGW(TAG, "last job was cut short; resynced the printer before asking its ribbon");
    }
    uint8_t reply[16];
    int n = self_id_query(reply, sizeof reply);
    if (n < 0) return 0;
    char hex[3 * sizeof reply + 1] = "";
    for (int i = 0; i < n; i++) snprintf(hex + 3 * i, 4, " %02x", reply[i]);
    iw_self_id_t id = iw_self_id(reply, (size_t)n);
    // A reply AirWriter can't place, the same twice running, is the ImageWriter LQ the person
    // picked: a real LQ's is known only from an emulator. Its ribbon is then black until the
    // reply can be read; the log has it.
    int picked = 0;
    if (iw_self_id_odd(reply, (size_t)n) && printers_port_picked(SK, PR_MODEL_IWLQ) == PR_MODEL_IWLQ) {
        uint8_t twice[sizeof reply];
        picked = self_id_query(twice, sizeof twice) == n && !memcmp(reply, twice, (size_t)n);
        if (picked) id = (iw_self_id_t){ IW_MODEL_LQ, IW_RIBBON_BLACK };
    }
    iw_ribbon_t r = id.ribbon;
    // An idle silent line is logged once until something answers or the line comes up again:
    // R20 asks one every 5 s while it stays up, which would push the log's history out. A
    // job's are all logged, as its wait is bounded.
    if (n > 0 || for_job || !P->self_id_quiet)
        ESP_LOGI(TAG, "self-ID%s: %d byte%s%s, %s, %s ribbon", port_on_tag(SK), n, n == 1 ? "" : "s", hex,
                 picked ? "unknown, taken for the LQ picked" : id.model == IW_MODEL_LQ ? "LQ" : id.model == IW_MODEL_II ? "II" : "no model",
                 ribbon_name(r));
    if (n > 0) P->self_id_quiet = 0;
    else if (!for_job) P->self_id_quiet = 1;
    P->seen_again = printers_port_seen(SK, id.model, 1);
    int answered = id.model != IW_MODEL_NONE;
    // W-1116: what this job's own ESC ? got, for its gate. The line up with ESC ? and the plain
    // question (asked above) both unanswered is an original ImageWriter's answer when the list
    // has that record (the core named it: printers_port_seen gave its id): the job's answer is
    // then ImageWriter / original, so an original's job goes and a II's or LQ's ends as
    // another printer's. With no such record, silence is a lost answer, and the job re-asks.
    if (for_job) {
        if (answered) {
            s_job_heard = PR_HEARD_IMAGEWRITER;
            s_job_heard_model = id.model == IW_MODEL_LQ ? PR_MODEL_IWLQ : PR_MODEL_IW2;
        } else if (printers_record_model(P->seen_again) == PR_MODEL_IW1) {
            s_job_heard = PR_HEARD_IMAGEWRITER;
            s_job_heard_model = PR_MODEL_IW1;
        }
    }
    // The ImageWriter on the port named its model, or an original ImageWriter record answered
    // with its silent line (the core then makes it current): Ready may now show for it. A
    // first sighting (PR_SEEN_AGAIN), and silence on a port whose record is a II or LQ (a lost
    // answer: the core keeps the record and nothing is named), leave Ready waiting.
    if (P->seen_again > 0 && printers_port_is_imagewriter(SK) &&
        (answered || printers_port_model(SK) == PR_MODEL_IW1) && !P->iw_named) {
        P->iw_named = 1;
        line_source();                  // the panel follows the record's Ready (box_ready)
    }
    if (!printers_port_is_imagewriter(SK) || r == IW_RIBBON_UNKNOWN || r == P->ribbon) return answered;
    ESP_LOGI(TAG, "ribbon now %s (was %s)", ribbon_name(r), ribbon_name(P->ribbon));
    P->ribbon = (uint8_t)r;
    if (SK == 0) settings_save_ribbon((uint8_t)r);     // W-1179: port 1's is the one kept
    port_push(printer_state_view().state);      // the colour it offers (W-1116: its own slot)
    return answered;
}

// ESC ? is the ImageWriter's, at 9600 with CTS (W-1103): a StyleWriter's link is given
// up for it and taken back, so a port whose record is a StyleWriter that has stopped
// answering can still be asked whether an ImageWriter has taken its place. Before a job's
// or the test page's ImageWriter bytes the link stays the ImageWriter's, whatever the record
// becomes meanwhile.
static int ribbon_check(int for_job)
{
    stylewriter_link(0);
    int answered = ribbon_ask(for_job);
    if (!for_job) stylewriter_link_record();
    return answered;
}

// W-1116: the wait of an ImageWriter job, or test page, for its own record's printer, before
// any page byte, on the task that holds s_job_lock. ribbon_check asks (the line, the plain
// question, then ESC ?) and pr_job_gate reads only what this job's own questions got (never
// the list's last answer), to one stall limit in all, the questions' time counted:
//   GO    its own model answered (an original ImageWriter: its line up with ESC ? and the plain
//         question unanswered): the page may go.
//   OTHER another model or a StyleWriter answered: the page was ripped for the model it was
//         sent to, and must not go.
//   WAIT  it stopped with nothing answered: a cancel, an upload cut short, or the deadline.
// Between asks it rests 500 ms: the line still down (ribbon_check waited to the deadline, or
// a flap), or a II or LQ record's model not named while its line is up (a lost ESC ?).
static pr_gate_t job_gate_wait(int id)
{
    if (AW_LOOPBACK) return PR_GATE_GO;     // the UART loopback build takes every job
    s_job_heard = PR_HEARD_NONE;
    s_job_heard_model = PR_MODEL_NONE;
    s_job_deadline_ms = uptime_ms() + CONFIG_AIRWRITER_STALL_ABORT * 1000u;
    for (;;) {
        if (job_stopping()) return PR_GATE_WAIT;
        ribbon_check(1);
        if (job_stopping()) return PR_GATE_WAIT;
        pr_gate_t g = printers_job_gate(id, s_job_heard, (pr_model_t)s_job_heard_model,
                                        serial_out_clear());
        if (g != PR_GATE_WAIT) return g;
        if ((int32_t)(s_job_deadline_ms - uptime_ms()) <= 0) return PR_GATE_WAIT;
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

// job_pipe asks as each job's rip starts, on the pipeline task, before any page byte, while
// the job holds s_job_lock. W-1116: the ImageWriter job's gate (job_gate_wait): on GO the rip
// runs, in the ribbon's colour; on OTHER the job aborts with the message the phone shows; on
// WAIT it aborts as a cancel, a cut upload, or a printer that never answered.
static int colour_offered(int kind, int model);

static int colour_ok(void *ctx)
{
    (void)ctx;
    pr_gate_t g = job_gate_wait(s_port_job_record);
    if (g == PR_GATE_GO)
        return P->ribbon == IW_RIBBON_COLOUR &&
               colour_offered(PR_KIND_IMAGEWRITER, printers_record_model(s_port_job_record));
    if (g == PR_GATE_OTHER) {
        ESP_LOGW(TAG, "job %d aborted: another printer was connected on the printer port",
                 (int)s_last_job_id);
        ipp_server_job_message_for(s_port_job_slot, "Another printer was connected. Print again.");
    } else if (!job_stopping()) {
        ESP_LOGW(TAG, "job %d aborted: its printer never answered", (int)s_last_job_id);
    }
    job_pipe_abort();                       // ends the job before any page byte
    return 0;
}

// HSKo edges from serial_out. printer_state turns a low line into "printer
// offline" (idle) or "needs attention" (mid-job) on its own clock. A printer
// that comes ready may have had its ribbon changed: ask it once it settles.
// Only after the line was down a second or more (power, SELECT, the lid) or
// at its first report: the printer's own busy blips are not a ribbon swap,
// and a check whose CR blipped the line must not schedule the next.

static void printer_line_changed(psock_t *p, int ready);
static void printer_clock_changed(psock_t *p, int clocked, int hz);

static qd_link_cfg_t s_qd_cfg[PORTS_MAX];

// serial_out's callbacks, each with its socket (on_line_ctx): every socket doing the printer
// job is reported, selected or not.
static void sock_line(void *ctx, int ready)
{
    int k = (int)(intptr_t)ctx;
    if (k >= 0 && k < PORTS_MAX) printer_line_changed(&s_ps[k], ready);
}

static void sock_clock(void *ctx, int clocked, int hz)
{
    int k = (int)(intptr_t)ctx;
    if (k >= 0 && k < PORTS_MAX) printer_clock_changed(&s_ps[k], clocked, hz);
}

static void printer_line_changed(psock_t *p, int ready)
{
    int k = psock_of(p);
    TickType_t now = xTaskGetTickCount();
    if (!ready) {
        p->line_low_at = now;
    } else if (!p->line_seen || now - p->line_low_at >= pdMS_TO_TICKS(1000)) {
        p->ribbon_due  = now + pdMS_TO_TICKS(2000);
        p->ribbon_want = 1;
        p->ribbon_gen++;
        p->self_id_quiet = 0;            // this line-up's own silence is logged
        // A fresh line is not Ready until ESC ? names the model (W-1116). Not mid-job (a paper
        // reload drops the line), and not while the link is dirty after a job cut short (the
        // idle ESC ? waits for a job's resync, so the record it named is kept, ruling R17; the
        // plain question still runs).
        if (!busy_on(k) && !p->link.dirty) p->iw_named = 0;
    }
    p->line_seen = 1;
    p->hsko = ready;                     // the port task's, for any record
    if (!ready) p->line_drops++;
    // W-1103: a StyleWriter's line says nothing; its answers are its state, and the
    // line only tells the port task when an ImageWriter may have taken its place.
    if (!port_line_speaks(p)) return;
    p->iw_ready = ready;
    printer_state_port_line(k, ready);  // the kick's, whatever line the panel follows
    // Mid-job the line toggles every printed line: this stays cheap.
    if (s_line_src == LINE_IW && job_on(k)) {
        printer_state_post(ready ? PS_EV_LINE_READY : PS_EV_LINE_NOT_READY);
        return;
    }
    if (s_line_src == LINE_IW && !s_printing) line_source();
    // Idle, the box may not change while the port does (W-1088): its printer's own state.
    if (!busy_on(k)) port_push(printer_state_view().state);
}

// Socket k's printer is ready as its record reads it: an ImageWriter once ESC ? has named it
// (W-1116), as port_live reads it, so the panel does not read Ready before the record does.
static int sock_up(int k)
{
    const psock_t *p = &s_ps[k];
    return p->iw_ready == 1 && (!port_line_speaks(p) || p->iw_named);
}

// W-1088: the box's line while idle. Ready while a printer on a port is, if its record is
// shared (an ImageWriter once ESC ? named it), or any shared LaserWriter is; with nothing
// shared, the printer port's line, as before. Unknown (-1) until a port's ImageWriter, when
// shared, has reported, so the quiet power-on's boot wave waits. W-1179: either socket's.
static int box_ready(void)
{
    int lw = laser_ready(), any = 0, unknown = 0;   // lw < 0: none shared
    for (int k = 0; k < ports_count(); k++) {
        if (!sock_prints(k) || !printers_port_shared(k)) continue;
        any = 1;
        if (sock_up(k)) return 1;
        if (s_ps[k].iw_ready < 0) unknown = 1;
    }
    if (!any && lw < 0) {
        // Nothing shared: the printer lines, ready if either is, unknown while none has reported.
        // W-1186: with no printer socket (both do LocalTalk) there is no line: not ready.
        int line = -1, prints = 0;
        for (int k = 0; k < ports_count(); k++) {
            if (!sock_prints(k)) continue;
            prints = 1;
            if (s_ps[k].iw_ready == 1) return 1;
            if (s_ps[k].iw_ready == 0) line = 0;
        }
        return prints ? line : 0;
    }
    if (lw == 1) return 1;
    return unknown ? -1 : 0;
}

// Any socket's printer is shared over AirPrint, for the panel's line.
static int port_any_shared(void)
{
    for (int k = 0; k < ports_count(); k++)
        if (sock_prints(k) && printers_port_shared(k)) return 1;
    return 0;
}

// W-1082: the line the panel follows, chosen again whenever a job starts or
// ends, the printer list changes, or a LaserWriter's readiness changes. Its
// state is posted at once (the panel takes a repeat as nothing new); before a
// LaserWriter has answered there is none, so the quiet power-on's boot wave waits
// for it, to its 30 s cap. W-1179: while a job prints, the line of its printer's socket.
// W-1090: an AppleTalk job's line is its own printer's (s_laser_line_id), not the first shared
// one's, from the job's start.
static int s_laser_line_id = -1;
static void line_source(void)
{
    int src = s_laser_owns || (!port_any_shared() && laser_shared()) ? LINE_LASER : LINE_IW;
    s_line_src = src;
    int own = s_laser_owns && s_laser_line_id >= 0 ? laser_ready_for(s_laser_line_id) : -1;
    int ready = src == LINE_LASER ? (own >= 0 ? own : laser_ready())
              : s_printing ? s_ps[s_job_sock].iw_ready : box_ready();
    if (ready >= 0) printer_state_post(ready ? PS_EV_LINE_READY : PS_EV_LINE_NOT_READY);
}

// Both AirPrint sinks' claim: a job never waits out a Mac's job, the test page
// or an update with its document unread (ipp_server.h). Its client is told
// busy and asks again, as a Mac on AppleTalk is.
static int doc_claim(void *ctx)
{
    (void)ctx;
    if (xSemaphoreTake(s_job_lock, 0) == pdTRUE) return 1;
    s_job_waiting = 1;                  // an update in progress gives way (W-1048)
    return 0;
}

// The port sink's claim (W-1116). A job for a port record whose printer is not the one on the
// port -- another port record's printer is -- is answered busy at once, nothing held, as SPEC
// 3.4 does when a job finds the printer taken: the phone keeps the job and asks again, and it
// prints once the person swaps the cable. s_job_waiting is not set: this is not an update
// giving way, and the board holds nothing, so the printer that is there keeps printing. Else
// the job takes the lock as any AirPrint job does.
static int port_claim(void *ctx)
{
    int id = (int)((intptr_t)ctx & 0xFF);
    if (printers_port_absent(id)) return 0;
    // W-1179: its printer's socket does LocalTalk now, so its printer is on neither socket that
    // we know of: busy too, never the other socket's printer (job_sock_take's fallback).
    if (ports_either() && !sock_prints(printers_record_sock(id))) return 0;
    return doc_claim(ctx);
}

static esp_err_t sw_doc_begin(const char *format, const char *name, const ipp_job_opts_t *opts);
static esp_err_t qd_doc_begin(const char *format, const char *name, const ipp_job_opts_t *opts);
static void port_fam_sync(int k, pr_family_t fam, int locked);

static esp_err_t doc_begin(void *ctx, const char *format, const char *name,
                           const ipp_job_opts_t *opts)
{
    // W-1116: whose job, by its slot and record id (printers.c's slot_ctx): the end goes back
    // to the slot, and the record is the job's own family and the ImageWriter gate's.
    s_port_job_slot = (int)((intptr_t)ctx >> 8);
    s_port_job_record = (int)((intptr_t)ctx & 0xFF);
    jobs_open_ipp(s_port_job_record, name, opts);
    s_job_dropped = 0;
    // doc_claim took s_job_lock. ipp_server always pairs this call with
    // exactly one doc_end -- including when job_pipe_begin below fails -- and
    // every doc_end leads to exactly one job_finished, whose give balances
    // the claim.
    // W-1116: whose job this is follows its own record (the one the phone picked), not the
    // printer on the port: port_claim already answered busy if another port record's printer
    // is there, so here the record is the one on the port or the port is quiet. An ImageWriter
    // job on a quiet port sends no page byte until its model answers (colour_ok's gate).
    job_sock_take(s_port_job_record);
    port_fam_sync(SK, printers_record_family(s_port_job_record), 1);
    s_ipp_owns = 1;
    switch (P->fam) {
    case PR_FAM_STYLEWRITER:            // W-1103: the same sink, its own job
        return sw_doc_begin(format, name, opts);
    case PR_FAM_QDLASER:                // W-1102: the same again
        return qd_doc_begin(format, name, opts);
    default:                            // an ImageWriter's, below
        break;
    }
    stylewriter_link(0);                // the ImageWriter's link, whatever the last job's was
    // W-1116: the rip's screen and gain are this job's own record's (the pipe's otherwise
    // follow the printer on the port, port_screen_follow), set under the job lock before the
    // pipeline starts; every rip path sets its own, so nothing reads a stale one.
    {
        char d[sizeof s_set.dither];
        int g;
        ht_algo_t algo;
        if (!printers_record_screen(s_port_job_record, d, sizeof d, &g)) {
            if (ht_algo_from_name(d, &algo)) algo = HT_ATKINSON;
            job_pipe_set_screen(algo, g);
        }
    }
    // The link's strength with each job: a weak one is what a slow upload
    // usually is (W-1042 bench).
    wifi_ap_record_t ap;
    int rssi = esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
    s_last_job_id = opts ? opts->job_id : 0;
    s_stats_pages = 0;
    // W-1173: a banner app's job asks for the continuous roll by the length it cut.
    int roll = opts && printer_caps_wants_roll(&printer_caps_imagewriter, opts->media_len,
                                               opts->media_roll);
    ESP_LOGI(TAG, "job %d format %s, rssi %d%s", (int)s_last_job_id,
             format[0] ? format : "(unspecified)", rssi, roll ? ", continuous paper" : "");
    memdiag_mark("job start");          // W-1094
    s_job_error[0] = '\0';
    strncpy(s_last_job, name && name[0] ? name : "Untitled", sizeof s_last_job - 1);
    s_last_job[sizeof s_last_job - 1] = '\0';
    s_stream_crc = 0;
    s_printer_failed = 0;
    s_job_cancelled = 0;
    serial_out_set_abort(0);
    iw_link_job_start(&P->link);
    s_printing = 1;
    job_touch();
    led_grid_set_source(LG_SRC_AIRPRINT);
    line_source();                  // the port's own line, not the box's
    printer_state_post(PS_EV_JOB_START);
    serial_out_loopback_reset();
    // W-1269: the job's own print-quality decides how the page is put on paper.
    int q = iw_quality_of_ipp(opts ? opts->quality : 0);
    job_pipe_set_quality(q);
    // Darkness is the printer's own, whatever the job asked.
    int dark = printers_record_dark(s_port_job_record);
    job_pipe_set_dark(dark);
    ESP_LOGI(TAG, "print quality %s (the job asked %d)%s", quality_name(q), opts ? opts->quality : 0,
             dark ? ", dark" : "");
    esp_err_t err = job_pipe_begin(name, roll);
    s_job_pipe_ok = (err == ESP_OK);
    return err;
}

static esp_err_t doc_data(void *ctx, const uint8_t *buf, size_t n)
{
    (void)ctx;
    return job_pipe_data(buf, n);
}

static void doc_cancel(void *ctx)
{
    (void)ctx;
    if (!s_ipp_owns) return;
    s_job_cancelled = 1;
    if (s_job_fam == PR_FAM_STYLEWRITER) stylewriter_cancel();     // its session stops at its next step
    else if (s_job_fam == PR_FAM_QDLASER) qdlaser_cancel();         // W-1102: the same
    else serial_out_set_abort(1);    // a paused printer must not hold the job hostage
    job_pipe_abort();
}

// ------------------------------------------------------------- statistics
// W-1161: each job's end is counted once, for the printer's model: its pages, how it ended,
// and for one that failed, why, by what the printer last said. Nothing of the job itself, and
// no name anybody typed: a port printer's model is the board's own name for it, an AppleTalk
// printer's the product name it answered with. The count takes no flash and no lock a job
// holds (stats.h); SPEC 3.21.

static stats_why_t port_why(const psock_t *p, int gone)
{
    int fault = PR_FAULT_NONE, offline = s_printer_failed;
    if (p->fam == PR_FAM_STYLEWRITER) {
        fault = pr_fault_from_sw(p->sw_state);
        offline = p->sw_state == SWS_OFFLINE;
    } else if (p->fam == PR_FAM_QDLASER) {
        fault = pr_fault_from_qd(p->qd_state);
        offline = p->qd_state == QDS_OFFLINE;
    }
    return stats_why_of(fault, offline, gone);
}

// The same end, for the settings page's Print Jobs: every job's end comes through stats_port or
// stats_laser once. Why a failed one failed is a word the page has its own sentence for.
static void jobs_ended(int pages, stats_end_t end, stats_why_t why)
{
    static const char *const words[STATS_WHY_N] = {
        [STATS_WHY_PAPER] = "paper", [STATS_WHY_JAM] = "jam", [STATS_WHY_CARTRIDGE] = "cartridge",
        [STATS_WHY_COVER] = "cover", [STATS_WHY_OFFLINE] = "offline",
        [STATS_WHY_CUT_SHORT] = "cut-short", [STATS_WHY_ERROR] = "error",
    };
    jobs_end(end == STATS_DONE ? JOBS_DONE : end == STATS_CANCELED ? JOBS_CANCELED : JOBS_FAILED,
             pages, end == STATS_FAILED && (int)why >= 0 && why < STATS_WHY_N ? words[why] : NULL);
}

static void stats_port(int model, int pages, stats_end_t end, stats_why_t why)
{
    jobs_ended(pages, end, why);
    stats_note(pr_model_name(model), 0, pages, end, why);
}

static void stats_laser(int id, int pages, stats_end_t end, int gone)
{
    char name[4], product[STATS_MODEL_MAX] = "", version[4];
    laser_state_t ls = { 0 };
    int offline = laser_state(id, &ls) != 0 || !ls.online;
    stats_why_t why = stats_why_of(PR_FAULT_NONE, offline, gone);
    jobs_ended(pages, end, why);
    if (printers_describe(id, name, sizeof name, product, sizeof product, version,
                          sizeof version))
        return;
    stats_note(product, 1, pages, end, why);
}

// The job is over: ripped and written, or abandoned. Runs on the pipeline
// task once it has finished with the document (or on the IPP worker, if the
// pipeline never started), and is what ends the job everywhere -- the panel,
// the job lock, and the IPP job record with the printer it holds.
static void job_finished(const job_pipe_stats_t *st, int ok)
{
    s_printing = 0;
    job_touch();
    memdiag_mark("job done");           // W-1094: the low since its start

    // Clean only if the rip finished every page and every byte was queued;
    // anything else may have stopped mid-strip.
    int clean = st->rc == 0 && ok && !s_printer_failed;

    int model = printers_record_model(s_port_job_record);
    if (!clean) {
        stats_port(model, s_stats_pages, s_job_cancelled ? STATS_CANCELED : STATS_FAILED,
                   // a pipeline that never started is the board's failure, not the sender's
                   port_why(P, !ok && !s_printer_failed && s_job_pipe_ok));
        iw_link_job_end(&P->link, 0);
        // The rip may have stopped between writes, leaving up to a FIFO of
        // the dead job queued behind a paused printer. The printer task has
        // stopped writing, or no write ever ran.
        serial_out_purge();
        if (s_job_cancelled) {
            ESP_LOGI(TAG, "job canceled after %u bytes in", (unsigned)st->doc_bytes);
            printer_state_post(PS_EV_JOB_CANCELLED);
        } else {
            ESP_LOGE(TAG, "job failed: %u bytes in, rc %d%s",
                     (unsigned)st->doc_bytes, st->rc,
                     s_printer_failed ? ", printer timeout"
                                      : ok ? "" : ", transfer truncated");
            printer_state_post(PS_EV_JOB_FAILED);
        }
        s_ipp_owns = 0;
        port_job_over(s_port_job_slot, 0);
        return;
    }

    s_last_pages = (size_t)st->pages;
    s_last_bytes = st->printer_bytes;
    ESP_LOGI(TAG, "ripped %d page%s, %ux%u dots, %u bytes in -> %u printer bytes in %ums, "
             "all out in %ums", st->pages, st->pages == 1 ? "" : "s", (unsigned)st->dst_w,
             (unsigned)st->dst_h, (unsigned)st->doc_bytes, (unsigned)st->printer_bytes,
             (unsigned)st->rip_ms, (unsigned)st->ms);
    ESP_LOGI(TAG, "printer stream crc32 %08x", (unsigned)s_stream_crc);

    // Let the last byte clear the shift register before calling it printed.
    // Paper running out on the last sheet is still this job's stall, so the
    // flush waits as long as a paused job does, and Done comes after it. A
    // cancel stops the wait, and the tail must not print ahead of the next job.
    esp_err_t flushed = serial_out_flush(CONFIG_AIRWRITER_STALL_ABORT * 1000u);
    // A purged tail is a cut stream too, so the link is settled only here.
    iw_link_job_end(&P->link, flushed == ESP_OK);
    if (flushed != ESP_OK) {
        stats_port(model, s_stats_pages, s_job_cancelled ? STATS_CANCELED : STATS_FAILED,
                   STATS_WHY_OFFLINE);
        serial_out_purge();
        if (s_job_cancelled) {
            ESP_LOGI(TAG, "job canceled with its last bytes still queued");
            printer_state_post(PS_EV_JOB_CANCELLED);
        } else {
            ESP_LOGE(TAG, "job failed: the printer never took its last bytes");
            printer_state_post(PS_EV_JOB_FAILED);
        }
        s_ipp_owns = 0;
        port_job_over(s_port_job_slot, 0);
        return;
    }
    printer_state_post(PS_EV_JOB_DONE);
    stats_port(model, st->pages, STATS_DONE, 0);

    if (AW_LOOPBACK) {
        size_t got; uint32_t crc;
        serial_out_loopback_wait(st->printer_bytes, 3000);
        serial_out_loopback_stats(&got, &crc);
        if (got == st->printer_bytes && crc == s_stream_crc)
            ESP_LOGI(TAG, "uart loopback: %u bytes returned intact, crc32 %08x",
                     (unsigned)got, (unsigned)crc);
        else
            ESP_LOGE(TAG, "uart loopback MISMATCH: sent %u/%08x, got %u/%08x",
                     (unsigned)st->printer_bytes, (unsigned)s_stream_crc,
                     (unsigned)got, (unsigned)crc);
    }

    // At 9600 baud, 8N1, one byte costs 10 bit times.
    ESP_LOGI(TAG, "that is %u seconds of printing at 9600 baud",
             (unsigned)(st->printer_bytes * 10 / 9600));

    ota_health_printed();       // W-1059: this firmware prints; under the job lock
    s_ipp_owns = 0;
    // W-1141: every page printed. Under the job lock, as each finisher's is, so the slot is
    // still this job's.
    ipp_server_job_pages_for(s_port_job_slot, st->pages);
    port_job_over(s_port_job_slot, 1);
}

static void laser_finished(const job_pipe_stats_t *st, int ok);
static void sw_finished(const job_pipe_stats_t *st, int ok);
static void qd_finished(const job_pipe_stats_t *st, int ok);

// job_pipe's page_out (W-1141): a page's last byte has gone to the printer, so the phone's
// "Printing 1 of 5" moves on. On the printer task for an ImageWriter's or a StyleWriter's
// job; on the pipeline task for a LaserWriter's, and for a Personal LaserWriter 300's once its
// session has printed the page. Whose job it is was set at its begin, under the job lock, and
// holds until its finish.
static void pipe_page_out(void *ctx, int pages)
{
    (void)ctx;
    if (s_laser_owns) {
        // After a PostScript error the printer throws the rest of the job away.
        if (!laser_job_ps_error()) {
            ipp_server_job_pages_for(s_laser_slot, pages);
            s_stats_pages = pages;
            jobs_pages(pages);
        }
    } else if (s_ipp_owns || s_lws_owns) {
        // A 300's page too big for its memory was skipped: no sheet came out for it.
        if (s_job_fam == PR_FAM_QDLASER) pages -= s_qd_skipped;
        ipp_server_job_pages_for(s_port_job_slot, pages);
        s_stats_pages = pages;
        jobs_pages(pages);
    }
}

// job_pipe's done callback: the pipeline has printed the document or let it go.
static void pipe_done(void *ctx, const job_pipe_stats_t *st)
{
    (void)ctx;
    if (s_job_fam == PR_FAM_STYLEWRITER) {
        sw_finished(st, s_doc_ok);
    } else if (s_job_fam == PR_FAM_QDLASER) {
        qd_finished(st, s_doc_ok);
    } else if (s_laser_owns) {
        laser_finished(st, s_doc_ok);
    } else {
        job_finished(st, s_doc_ok);
        printers_apply();           // W-1088: a change to the port's printer waited for it
        line_source();              // idle: the box's line
    }
}

// The upload is over; the printing usually is not. Returns at once so the
// client gets its answer while the pipeline prints from the job buffer, and
// pipe_done finishes the job when the paper stops.
static void doc_end(void *ctx, int ok)
{
    (void)ctx;
    s_doc_ok = ok;
    if (!ok) s_job_dropped = 1;         // W-1116: a wait for the printer stops now (colour_ok)
    // A cut transfer (a client that cancels by dropping the upload rather
    // than with Cancel-Job) means nothing more will arrive: stop a write
    // that is waiting out a paused printer, so the pipeline unwinds now
    // instead of after the stall limit. A StyleWriter's session stops at its next step.
    if (!ok) {
        if (s_job_fam == PR_FAM_STYLEWRITER) stylewriter_cancel();
        else if (s_job_fam == PR_FAM_QDLASER) qdlaser_cancel();
        else serial_out_set_abort(1);
    }
    if (s_job_pipe_ok) {
        job_pipe_end(ok);
        return;
    }
    if (s_job_fam == PR_FAM_STYLEWRITER) {                    // the pipeline never started: finish here
        job_pipe_stats_t none = {0};
        sw_finished(&none, 0);
        return;
    }
    if (s_job_fam == PR_FAM_QDLASER) {                        // W-1102: the same
        job_pipe_stats_t none = {0};
        qd_finished(&none, 0);
        return;
    }
    // A failed job_pipe_begin never created the pipeline task, so nothing
    // will call pipe_done: finish here, with zeroed stats. ipp_server still
    // calls doc_end exactly once after a failed begin, so the give in
    // job_finished balances doc_begin's take.
    job_pipe_stats_t st = {0};
    job_finished(&st, 0);
    printers_apply();
    line_source();
}

// ------------------------------------------------------------ LaserWriter jobs
// W-1082: a shared LaserWriter on AppleTalk, AirPrint printer 1-6 (W-1088, W-1116). Its
// job takes the same job lock as the ImageWriter's (one job buffer, one rip),
// rips at 300 dpi into laser.c's PostScript and PAP client, and is a job like
// any other to the panel and to Macs on AppleTalk (told busy). The rip runs
// through job_pipe as the ImageWriter's does; laser_job_end waits for the
// printer. The sink's ctx is (slot << 8 | record id), the printer list's.

static int s_laser_pipe_ok;
static int s_laser_job_id;              // the record its job prints to, for its count (W-1161)

static esp_err_t laser_doc_begin(void *ctx, const char *format, const char *name,
                                 const ipp_job_opts_t *opts)
{
    int id = (int)((intptr_t)ctx & 0xFF);
    s_laser_owns = 1;                   // doc_claim took s_job_lock
    s_job_rec = 0;                      // not a port record's: its failure is no port printer's
    s_job_unheard = 0;
    memdiag_mark("job start");          // W-1094
    s_laser_slot = (int)((intptr_t)ctx >> 8);
    s_laser_job_id = id;
    jobs_open_ipp(id, name, opts);
    s_laser_line_id = id;
    s_last_job_id = opts ? opts->job_id : 0;
    s_stats_pages = 0;
    ESP_LOGI(TAG, "AppleTalk job %d for printer %d format %s", (int)s_last_job_id, id,
             format[0] ? format : "(unspecified)");
    s_job_error[0] = '\0';
    strncpy(s_last_job, name && name[0] ? name : "Untitled", sizeof s_last_job - 1);
    s_last_job[sizeof s_last_job - 1] = '\0';
    s_job_cancelled = 0;
    s_printing = 1;
    job_touch();
    led_grid_set_source(LG_SRC_AIRPRINT);
    line_source();
    printer_state_post(PS_EV_JOB_START);
    job_pipe_target_t t = { 0 };
    s_laser_pipe_ok = 0;
    if (laser_job_begin(id, name, &t)) return ESP_FAIL;
    if (t.iw) {
        // W-1090: an ImageWriter with the LocalTalk Option Card prints as the port's does: the
        // job's own print quality and roll (doc_begin).
        t.continuous = opts && printer_caps_wants_roll(&printer_caps_imagewriter, opts->media_len,
                                                       opts->media_roll);
        int q = iw_quality_of_ipp(opts ? opts->quality : 0);
        job_pipe_set_quality(q);
        ESP_LOGI(TAG, "an ImageWriter's job, print quality %s%s%s", quality_name(q),
                 t.dark ? ", dark" : "", t.continuous ? ", continuous paper" : "");
    }
    esp_err_t err = job_pipe_begin_to(name, &t);
    s_laser_pipe_ok = err == ESP_OK;
    return err;
}

static void laser_doc_cancel(void *ctx)
{
    (void)ctx;
    if (!s_laser_owns) return;
    s_job_cancelled = 1;
    laser_job_cancel();
    job_pipe_abort();
}

// The rip is over; the printer usually is not. On the pipeline task (or the
// IPP worker, when the pipeline never started), as job_finished.
static void laser_finished(const job_pipe_stats_t *st, int ok)
{
    int printed = laser_job_end(st->rc == 0 && ok && !s_job_cancelled);
    stats_laser(s_laser_job_id, printed ? st->pages : s_stats_pages,
                printed ? STATS_DONE : s_job_cancelled ? STATS_CANCELED : STATS_FAILED, !ok);
    s_printing = 0;
    job_touch();
    memdiag_mark("job done");           // W-1094
    s_last_pages = (size_t)st->pages;
    s_last_bytes = 0;
    printer_state_post(printed ? PS_EV_JOB_DONE : s_job_cancelled ? PS_EV_JOB_CANCELLED
                                                                  : PS_EV_JOB_FAILED);
    s_laser_owns = 0;
    line_source();
    if (printed) ipp_server_job_pages_for(s_laser_slot, st->pages);   // W-1141
    xSemaphoreGive(s_job_lock);
    ipp_server_job_done_for(s_laser_slot, printed);
    printers_apply();               // W-1088: a change to its slot waited for it
}

static void laser_doc_end(void *ctx, int ok)
{
    (void)ctx;
    s_doc_ok = ok;
    if (!ok) laser_job_cancel();
    if (s_laser_pipe_ok) {
        job_pipe_end(ok);
        return;
    }
    job_pipe_stats_t st = {0};
    laser_finished(&st, 0);
}

// laser.c's view changed: the panel's line may follow it.
static void laser_changed(void)
{
    line_source();
}

// laser.c heard a printer, or its query ended: the printer list's.
static void laser_found(int link, const uint8_t *name, const uint8_t *type, int twin)
{
    printers_at_seen(link, name, type, twin);
}

static void laser_queried(int id, int ok, const lw_info_t *info, const laser_at_t *at)
{
    printers_at_queried(id, ok, info, at ? at->link : -1, at ? at->net : 0, at ? at->node : 0,
                        at ? at->pages : -1);
}

// W-1088: a Mac's job relayed to a printer on another AppleTalk link holds the
// job lock as any job does, never waiting (the Mac hears busy and asks again),
// and shows on the panel in the Mac's stripes.
static int laser_relay(int take)
{
    if (take) {
        if (xSemaphoreTake(s_job_lock, 0) != pdTRUE) {
            s_job_waiting = 1;
            return -1;
        }
        s_job_error[0] = '\0';
        strncpy(s_last_job, "Relayed job", sizeof s_last_job - 1);
        int from_link, to_id;
        laser_relay_job(&from_link, &to_id);
        jobs_open_mac(to_id, from_link);
        s_relay_stopped = 0;
        s_printing = 1;
        s_laser_owns = 1;
        s_laser_line_id = -1;           // a relay's printer: the first shared one's line
        s_job_rec = 0;                  // not a port record's job
        s_job_unheard = 0;
        job_touch();
        led_grid_set_source(LG_SRC_LOCALTALK);
        line_source();
        printer_state_post(PS_EV_JOB_START);
        return 0;
    }
    printer_state_post(s_relay_stopped ? PS_EV_JOB_CANCELLED : PS_EV_JOB_DONE);
    // W-1161: a Mac's jobs to a LaserWriter, carried here: one connection, any number of
    // jobs. Each the printer answered is done; of the rest, the one the test button stopped
    // is canceled and the others failed, cut short if their Mac vanished. Their pages are the
    // Mac's own PostScript and are not counted; a connection that carried no job is no job.
    int relay_id = -1, relay_ok = 0, relay_gone = 0;
    int relay_jobs = laser_relay_last(&relay_id, &relay_ok, &relay_gone);
    // The page shows a connection's jobs as the one the person sent: a failure among them is
    // what it shows, and with no job at all there is nothing to show.
    if (relay_jobs > relay_ok)
        jobs_ended(0, s_relay_stopped ? STATS_CANCELED : STATS_FAILED,
                   relay_gone ? STATS_WHY_CUT_SHORT : STATS_WHY_ERROR);
    else if (!relay_jobs) jobs_drop();
    if (relay_jobs > 20) relay_jobs = 20;
    for (int i = 0; i < relay_jobs; i++)
        stats_laser(relay_id, 0, i < relay_ok ? STATS_DONE
                                 : s_relay_stopped && i == relay_ok ? STATS_CANCELED
                                                                    : STATS_FAILED,
                    relay_gone && i == relay_jobs - 1);
    s_printing = 0;
    s_laser_owns = 0;
    job_touch();
    line_source();
    xSemaphoreGive(s_job_lock);
    return 0;
}

// ------------------------------------------------------------ StyleWriter jobs
// W-1103: the port's printer is a StyleWriter. Its job takes the same sink, job lock and
// pipeline as the ImageWriter's, rips at 360 dpi into sw_page's frames and goes out through
// a session (stylewriter.c) on the printer task: the printer is reset and its cartridge
// read as the rip begins, then each frame is sent as the printer's buffer has room.

static esp_err_t sw_doc_begin(const char *format, const char *name, const ipp_job_opts_t *opts)
{
    s_job_fam = PR_FAM_STYLEWRITER;     // doc_claim took s_job_lock; sw_finished gives it
    P->sw_job_silent = 0;                // a new session: what it finds is the state
    P->sw_was_answering = P->answering;
    // W-1116: the job's own record's model and screen (the one the phone picked), not the
    // printer on the port's: port_claim let it through, so that record is the one on the port
    // or the port is quiet, and the session's own `?` must name this model before any page byte.
    sw_model_t m = pr_model_to_sw(printers_record_model(s_port_job_record));
    s_last_job_id = opts ? opts->job_id : 0;
    s_stats_pages = 0;
    ESP_LOGI(TAG, "StyleWriter job %d format %s, quality %d", (int)s_last_job_id,
             format[0] ? format : "(unspecified)", opts ? opts->quality : 0);
    memdiag_mark("job start");          // W-1094
    s_job_error[0] = '\0';
    strncpy(s_last_job, name && name[0] ? name : "Untitled", sizeof s_last_job - 1);
    s_last_job[sizeof s_last_job - 1] = '\0';
    s_printer_failed = 0;
    s_job_cancelled = 0;
    s_job_unheard = job_unheard_at(SK);
    s_printing = 1;
    job_touch();
    led_grid_set_source(LG_SRC_AIRPRINT);
    line_source();
    job_start_post(SK);
    // The job's record's screen, with Apple's tone curve under it (stylewriter.c).
    char screen[sizeof s_set.dither];
    int gain = 0;
    ht_algo_t algo = HT_ATKINSON;
    if (!printers_record_screen(s_port_job_record, screen, sizeof screen, &gain) &&
        ht_algo_from_name(screen, &algo))
        algo = HT_ATKINSON;
    job_pipe_target_t t = { 0 };
    s_job_pipe_ok = 0;
    if (stylewriter_job_begin(m, opts ? opts->quality : 0, algo, gain, &t)) return ESP_FAIL;
    esp_err_t err = job_pipe_begin_to(name, &t);
    s_job_pipe_ok = err == ESP_OK;
    return err;
}

// The rip is over and the printer task has sent its last frame, or the job was abandoned. On
// the pipeline task (or the IPP worker, when the pipeline never started): the last page is
// waited out and the printer told it is the end, or told to stop.
static void sw_finished(const job_pipe_stats_t *st, int ok)
{
    int cancelled = s_job_cancelled;
    int rc = stylewriter_job_end(!(st->rc == 0 && ok && !cancelled));
    int printed = rc == 0;
    s_printing = 0;
    job_touch();
    memdiag_mark("job done");           // W-1094
    s_last_pages = (size_t)st->pages;
    s_last_bytes = st->printer_bytes;
    P->sw_was_answering = 0;
    if (printed) {
        printers_port_answered(SK, PR_HEARD_STYLEWRITER);   // its `?` named the record's model
        ESP_LOGI(TAG, "StyleWriter job: %d page%s, %u bytes in -> %u printer bytes in %ums, "
                 "all out in %ums", st->pages, st->pages == 1 ? "" : "s", (unsigned)st->doc_bytes,
                 (unsigned)st->printer_bytes, (unsigned)st->rip_ms, (unsigned)st->ms);
        ota_health_printed();           // W-1059: this firmware prints; under the job lock
    } else if (cancelled) {             // a person's choice, not an error (W-1165)
        ESP_LOGI(TAG, "StyleWriter job canceled: %u bytes in, rc %d, printer %d%s",
                 (unsigned)st->doc_bytes, st->rc, rc, ok ? "" : ", transfer truncated");
    } else {
        ESP_LOGE(TAG, "StyleWriter job failed: %u bytes in, rc %d, printer %d%s",
                 (unsigned)st->doc_bytes, st->rc, rc, ok ? "" : ", transfer truncated");
    }
    printer_state_post(printed ? PS_EV_JOB_DONE : cancelled ? PS_EV_JOB_CANCELLED
                                                            : PS_EV_JOB_FAILED);
    stats_port(printers_record_model(s_port_job_record), printed ? st->pages : s_stats_pages,
               printed ? STATS_DONE : cancelled ? STATS_CANCELED : STATS_FAILED, port_why(P, !ok));
    // A job that stopped short reset the printer, which takes 2 s to settle: the port task's
    // next `1` and `2` are due in 10 s, not now, or a printer still starting reads as gone.
    P->last_status_ms = uptime_ms();
    s_job_fam = PR_FAM_NONE;
    s_ipp_owns = 0;
    line_source();
    if (printed) ipp_server_job_pages_for(s_port_job_slot, st->pages);   // W-1141
    port_job_over(s_port_job_slot, printed);
    printers_apply();                   // W-1088: a change to the port's printer waited for it
}

// The QuickDraw LaserWriter last asked or printed to, by name, for the log (W-1145). Set where
// its model is known (a job's start, its test page, the port task's status), so the rip task's
// state callback takes no lock to name it.
static volatile qd_model_t s_qd_model;

static const char *qd_name(void)
{
    const qd_spec_t *sp = qd_spec(s_qd_model);
    return sp ? sp->name : "QuickDraw LaserWriter";
}

// ------------------------------------------------- QuickDraw LaserWriter jobs
// W-1102: the port's printer is a Personal LaserWriter 300 (W-1145: or LS). Its job takes the
// same sink, job lock and pipeline again, rips at 300 dpi into qd_page's rows and runs its
// session on the rip task (qdlaser.c): the link opens and the printer is asked who it is as the
// rip begins, each page is loaded as the rip makes it, while the page before it prints (W-1144;
// an LS's once that page is done), and a page too big for the printer's memory in the record's
// screen goes in Apple's.

// The job's screen and session, into `t`. 0, or -1.
static int qd_job_target(qd_model_t m, int manual, job_pipe_target_t *t)
{
    char screen[sizeof s_set.dither];
    int gain = 0;
    ht_algo_t algo = HT_ATKINSON;
    if (!printers_record_screen(s_port_job_record, screen, sizeof screen, &gain) &&
        ht_algo_from_name(screen, &algo))
        algo = HT_ATKINSON;
    qd_link_stats(NULL, 1);
    return qdlaser_job_begin(m, algo, gain, manual, t);
}

static esp_err_t qd_doc_begin(const char *format, const char *name, const ipp_job_opts_t *opts)
{
    s_job_fam = PR_FAM_QDLASER;         // doc_claim took s_job_lock; qd_finished gives it
    s_qd_bad_page = 0;
    s_qd_skipped = 0;
    qd_model_t m = pr_model_to_qd(printers_record_model(s_port_job_record));
    s_qd_model = m;
    // An LS has no manual source of its own: a sheet by hand goes in its tray, as any page.
    int manual = opts && opts->manual && qd_spec(m) && qd_spec(m)->src_manual;
    s_last_job_id = opts ? opts->job_id : 0;
    s_stats_pages = 0;
    ESP_LOGI(TAG, "%s job %d format %s, source %s", qd_spec(m) ? qd_spec(m)->name : "?",
             (int)s_last_job_id,
             format[0] ? format : "(unspecified)", manual ? "manual" : "main");
    memdiag_mark("job start");          // W-1094
    s_job_error[0] = '\0';
    strncpy(s_last_job, name && name[0] ? name : "Untitled", sizeof s_last_job - 1);
    s_last_job[sizeof s_last_job - 1] = '\0';
    s_printer_failed = 0;
    s_job_cancelled = 0;
    s_job_unheard = job_unheard_at(SK);
    s_printing = 1;
    job_touch();
    led_grid_set_source(LG_SRC_AIRPRINT);
    line_source();
    job_start_post(SK);
    job_pipe_target_t t = { 0 };
    s_job_pipe_ok = 0;
    if (qd_job_target(m, manual, &t)) return ESP_FAIL;
    esp_err_t err = job_pipe_begin_to(name, &t);
    s_job_pipe_ok = err == ESP_OK;
    return err;
}

// A page was settled, on the rip task: the screen it went in, or too big for the printer's memory.
static void qd_page_cb(int page, int apple, uint32_t bytes, int too_big)
{
    if (too_big) {
        ESP_LOGW(TAG, "page %d: didn't fit in the printer's memory", page + 1);
        if (!s_qd_bad_page) s_qd_bad_page = page + 1;
        s_qd_skipped++;                 // before its page_done, on the same task
    } else {
        ESP_LOGI(TAG, "page %d: %s screen, %u bytes of codes", page + 1,
                 apple ? "Apple's" : "the record's", (unsigned)bytes);
    }
}

static void lws_undraw(void);

// The rip is over and every page that was going to print is loaded, the last still printing,
// or the job was abandoned. On the rip task (or the IPP worker, when the pipeline never started).
static void qd_finished(const job_pipe_stats_t *st, int ok)
{
    int cancelled = s_job_cancelled;
    int mac = s_lws_owns;               // W-1301: a vintage Mac's, not a phone's
    lws_undraw();
    // W-1144: the last page is still printing as the rip ends; the job's end waits for its done.
    int64_t t_end = esp_timer_get_time();
    int rc = qdlaser_job_end(!(st->rc == 0 && ok && !cancelled));
    uint32_t end_ms = (uint32_t)((esp_timer_get_time() - t_end) / 1000);
    int printed = rc == QD_OK;
    if (!printed) cancelled = s_job_cancelled;      // or while its last sheet was printing
    s_printing = 0;
    job_touch();
    memdiag_mark("job done");           // W-1094
    s_last_pages = (size_t)st->pages;
    s_last_bytes = st->printer_bytes;
    if (s_qd_bad_page) {
        // The job went on past it, and ends as failed with the page named, on the phone and
        // the settings page alike.
        snprintf(s_job_error, sizeof s_job_error, "Page %d didn’t fit in the printer’s memory.",
                 s_qd_bad_page);
        ipp_server_job_message_for(s_port_job_slot, s_job_error);
    }
    if (printed) {
        printers_port_answered(SK, PR_HEARD_QDLASER);   // its 83 3E named the record's model
        ESP_LOGI(TAG, "%s job: %d page%s, %u bytes in, all out in %u s", qd_name(),
                 st->pages, st->pages == 1 ? "" : "s", (unsigned)st->doc_bytes,
                 (unsigned)((st->ms + end_ms) / 1000));
        ota_health_printed();           // W-1059: this firmware prints; under the job lock
    } else if (cancelled) {             // a person's choice, not an error (W-1165)
        ESP_LOGI(TAG, "%s job canceled: %d page%s, %u bytes in, rc %d, printer %d%s", qd_name(),
                 st->pages, st->pages == 1 ? "" : "s", (unsigned)st->doc_bytes, st->rc, rc,
                 ok ? "" : ", transfer truncated");
    } else {
        ESP_LOGE(TAG, "%s job failed: %d page%s, %u bytes in, rc %d, printer %d%s", qd_name(),
                 st->pages, st->pages == 1 ? "" : "s", (unsigned)st->doc_bytes, st->rc, rc,
                 ok ? "" : ", transfer truncated");
    }
    qd_link_stats_t ls;
    qd_link_stats(&ls, 0);
    ESP_LOGI(TAG, "QuickDraw LaserWriter link: %u chunks, %u bits, %u bad, %u stalls, %u unchecked, "
             "ends at most %d us late; last failure %u, %u of %u bits in %d us, due %d us",
             (unsigned)ls.chunks, (unsigned)ls.bits, (unsigned)ls.bad_bits, (unsigned)ls.stalls,
             (unsigned)ls.unchecked, (int)ls.worst_end_us, (unsigned)ls.fail_why,
             (unsigned)ls.fail_got, (unsigned)ls.fail_want, (int)ls.fail_took_us, (int)ls.fail_due_us);
    // A Mac that goes away before its job is in is done with it, as its ImageWriter job is.
    printer_state_post(printed || (mac && !ok && !cancelled) ? PS_EV_JOB_DONE
                       : cancelled ? PS_EV_JOB_CANCELLED : PS_EV_JOB_FAILED);
    stats_port(printers_record_model(s_port_job_record),
               printed ? st->pages - s_qd_skipped : s_stats_pages,
               printed ? STATS_DONE : cancelled ? STATS_CANCELED : STATS_FAILED, port_why(P, !ok));
    P->last_qd_ms = uptime_ms();         // its status was just in the job: the next in 3 s
    s_job_fam = PR_FAM_NONE;
    s_ipp_owns = 0;
    portENTER_CRITICAL(&s_tap_mux);
    s_lws_owns = 0;                      // from here a tap is not this job's to stop
    portEXIT_CRITICAL(&s_tap_mux);
    line_source();
    if (printed) ipp_server_job_pages_for(s_port_job_slot, st->pages - s_qd_skipped);   // W-1141
    port_job_over(s_port_job_slot, printed);
    printers_apply();                   // a change to the port's printer waited for it
}

// ------------------------------------------------------------- printers
// W-1088: the printer list (components/printers) keeps what is where; these
// are its board's side of the port printer.

// W-1179: socket k's; nothing for a socket doing LocalTalk. The panel's attention and failure
// are the job's, so they are the socket's only while its printer has the job.
// printers' port_job: the record socket k's job was sent to, while it prints and while its
// failure still shows, so both show on that printer and not on whichever answered last (on a
// port quiet since power-up, the oldest record).
static int port_job(int k)
{
    int id = s_job_rec;
    if (id <= 0 || k != s_job_sock) return 0;
    if (job_on(k)) return id;
    return s_line_src == LINE_IW && printer_state_view().state == PS_FAILED ? id : 0;
}

static int job_unheard_at(int k)
{
    const psock_t *p = &s_ps[k];
    return !(p->answering || (p->fam == PR_FAM_STYLEWRITER && p->iw_ready == 1));
}

// A port job that answers for itself begins: s_job_unheard is set first, before s_printing,
// so no reader sees the job printing ahead of it.
static void job_start_post(int k)
{
    printer_state_post(PS_EV_JOB_START);
    if (s_job_unheard) printer_state_post(PS_EV_JOB_UNHEARD);
}

static void port_live(int k, pr_live_t *o)
{
    memset(o, 0, sizeof *o);
    if (!sock_prints(k)) return;
    const psock_t *p = &s_ps[k];
    ps_view_t v = printer_state_view();
    int mine = s_line_src == LINE_IW && k == s_job_sock;
    // W-1116: an ImageWriter is present and ready only once ESC ? has named its model since the
    // line came up, so the page never shows the wrong ImageWriter while the line is up but the
    // self-ID has not come back yet (about 2-3 s).
    o->present = o->ready = p->iw_ready == 1 && p->iw_named;
    o->printing = job_on(k) && !s_job_unheard;
    o->cleaning = o->printing && s_cleaning;
    o->attention = mine && v.state == PS_ATTENTION;
    o->failed = mine && v.state == PS_FAILED;
    if (p->fam == PR_FAM_STYLEWRITER) {
        // W-1103: its own answers. A fault it reports is attention whether or not a job is
        // printing, and the page names it; present means it answered, or is the original
        // StyleWriter reading as ready while it is silent (sw_idle_silent), and ready that it
        // could print now.
        sw_state_t st = p->sw_state;
        o->present = p->answering || p->iw_ready == 1;
        o->ready = o->present && sw_state_ready(st);
        o->attention = p->answering && sw_state_fault(st);
        o->fault = o->attention ? (uint8_t)pr_fault_from_sw(st) : 0;
        o->cart = (uint8_t)p->sw_cart;
    } else if (p->fam == PR_FAM_QDLASER) {
        // W-1102: its own answers too. Present means it answered its last question, which
        // only a clock on HSKi lets it be asked.
        qd_state_t st = p->qd_state;
        o->present = p->answering;
        o->ready = o->present && qd_state_ready(st);
        o->attention = o->present && qd_state_fault(st);
        o->fault = o->attention ? (uint8_t)pr_fault_from_qd(st) : 0;
    }
}

// The page changed the port printer's halftone: the next job prints with it.
static void port_screen(const char *dither, int gain)
{
    settings_save_general(NULL, NULL, dither, gain);
    snprintf(s_set.dither, sizeof s_set.dither, "%s", dither);
    s_set.gain = (uint8_t)gain;
    ht_algo_t algo;
    if (ht_algo_from_name(s_set.dither, &algo)) algo = HT_ATKINSON;
    job_pipe_set_screen(algo, s_set.gain);
    ESP_LOGI(TAG, "the port printer's screen now %s, gain %u%%", s_set.dither, s_set.gain);
}

// ------------------------------------------------------- a StyleWriter on the port
// W-1103: the port task (kick_task) asks it, a job reports through its session, and these
// turn what it says into the box's state, the panel's line and what the phone is told.

// The screen ImageWriter jobs and the test page print with follows the record on the port
// (W-1116): another ImageWriter record (the LQ for the II), or one changed back from a
// StyleWriter (no Apple screen), each with its own halftone and gain. Under the job lock: a
// job's rip keeps the screen it started with. W-1179: port 1's, which the setting mirrors; every
// job and test page reads its own record's.
static void port_screen_follow(int k)
{
    char d[sizeof s_set.dither];
    int g;
    if (k == 0 && !printers_port_screen(0, d, sizeof d, &g) && (strcmp(d, s_set.dither) || g != s_set.gain))
        port_screen(d, g);
}

// The port's record became a StyleWriter, or stopped being one: whose answers are the
// port's state changes hands. Only with no job on the port, which reads the family it began
// with (its panel, IPP state and cartridge): `locked` when the caller holds the job lock, else
// it is taken without waiting, and a flip that finds it held is the port task's to make once
// the job is over.
// W-1179: socket k's.
static void port_fam_sync(int k, pr_family_t fam, int locked)
{
    psock_t *p = &s_ps[k];
    fam = port_fam_norm(fam);
    if (fam == p->fam) return;
    if (!locked && xSemaphoreTake(s_job_lock, 0) != pdTRUE) return;
    p->fam = fam;
    p->answering = 0;
    p->sw_cart = 0;
    p->sw_job_silent = 0;
    p->sw_asleep = 0;
    p->link_check = 1;                   // the link follows the record, under the job lock
    // The printer now on the record is asked what it has in, its ribbon or its cartridge, so
    // AirPrint offers colour for it and not for the last one (a look: ESC ? with the line up
    // for an ImageWriter, the plain question first for a StyleWriter). The port task's own
    // flip is answered by the act that made it, so it is not a look asked during that act.
    if (xTaskGetCurrentTaskHandle() == s_kick_handle) p->look = 1;
    else look_ask_p(p);
    if (fam == PR_FAM_STYLEWRITER) {
        p->iw_ready = -1;                // its answers will say; HSKo says nothing
        p->iw_named = 0;                 // an ImageWriter's name is not this record's
        p->sw_state = SWS_OFFLINE;
        p->last_plain_ms = port_plain_due(uptime_ms());
    } else if (fam == PR_FAM_QDLASER) {
        p->iw_ready = -1;                // W-1102: its answers will say; HSKi is its clock
        p->iw_named = 0;
        p->qd_state = QDS_OFFLINE;
    } else {
        p->iw_ready = p->hsko;           // the line speaks again
        if (p->hsko >= 0) printer_state_port_line(k, p->hsko);
        port_screen_follow(k);
    }
    // The panel and the phone follow the record that is the port's now, in this call: the
    // caller may be the port task holding the job lock, which printers_changed's own sync
    // cannot take, so nothing else would post the line or push the slots until the next event.
    line_source();
    port_push(printer_state_view().state);
    if (!locked) xSemaphoreGive(s_job_lock);
}

// A cartridge was read: AirPrint offers colour or not under the same UUID, as the ribbon
// does, and it is kept so a restart offers what the printer last said. A black-only model
// never offers colour. Not for the printer task to call: this writes flash.
static void sw_cart_seen(int colour)
{
    const sw_spec_t *sp = sw_spec(printers_port_sw_model(SK));
    if (!sp) return;                    // the record is no longer a StyleWriter: not its ribbon
    colour = colour > 0 && sp->colour;
    P->sw_cart = colour ? 2 : 1;
    iw_ribbon_t r = colour ? IW_RIBBON_COLOUR : IW_RIBBON_BLACK;
    if (r != P->ribbon) {
        ESP_LOGI(TAG, "cartridge now %s (was %s)", ribbon_name(r), ribbon_name(P->ribbon));
        P->ribbon = (uint8_t)r;
        if (SK == 0) settings_save_ribbon((uint8_t)r);
    }
    port_push(printer_state_view().state);      // the colour it offers (W-1116: its own slot)
}

// Whether a port record of `kind` and `model` may offer colour at all: a black-only
// StyleWriter never does, whatever the ImageWriter that was there before had in, and nor
// does an original ImageWriter, which never says its ribbon (P->ribbon is the last answer's,
// a colour cartridge's or a II's ribbon).
static int colour_offered(int kind, int model)
{
    if (kind == PR_KIND_QDLASER) return 0;      // W-1102: black only
    if (kind != PR_KIND_STYLEWRITER) return model != PR_MODEL_IW1;
    const sw_spec_t *sp = sw_spec(pr_model_to_sw((pr_model_t)model));
    return sp && sp->colour;
}

// What a saved ribbon may offer a phone at start, for printer 0 (the oldest port record,
// which is the port's printer until anything answers).
static int ribbon_offered(void)
{
    const psock_t *p = &s_ps[0];
    return p->fam == PR_FAM_STYLEWRITER ? colour_offered(PR_KIND_STYLEWRITER, pr_model_from_sw(printers_port_sw_model(0)))
         : p->fam == PR_FAM_QDLASER ? 0
                     : colour_offered(PR_KIND_IMAGEWRITER, printers_port_model(0));
}

// The session reports its state (sw_session.h) while it runs a job or a cleaning, on
// whichever task that is, the printer task included, so nothing here may write flash. The
// fault goes to the panel at once and to IPP in its own words, not only as a change of the
// display state.
static void sw_state_cb(sw_state_t st)
{
    P->sw_state = st;
    P->answering = st != SWS_OFFLINE;
    P->sw_asleep = st == SWS_READY;      // only the session's end shows ready: `E l` went out
    if (P->sw_asleep) P->sw_asleep_model = printers_port_sw_model(SK);
    if (st == SWS_OFFLINE) {
        P->sw_job_silent = 1;            // the session got nothing: offline until it answers
        // It was answering before the session: the port is looked at once the session is over
        // (the plain question, then ESC ?), so an ImageWriter put in its place is found.
        if (P->sw_was_answering) {
            P->sw_was_answering = 0;
            look_ask_p(P);
        }
    }
    P->iw_ready = sw_state_ready(st);
    if (st != SWS_OFFLINE) s_job_unheard = 0;
    if (s_printing) {
        printer_state_post(sw_state_fault(st) ? PS_EV_FAULT_ON : PS_EV_FAULT_OFF);
        printer_state_post(st == SWS_OFFLINE ? PS_EV_LINE_NOT_READY : PS_EV_LINE_READY);
    }
    port_push(printer_state_view().state);
}

// What the port task's question (`1` and `2`, the plain question) found, idle: the state to
// show, and whether the record's printer answered. The original StyleWriter shows ready while it
// is silent and has not failed a session (sw_idle_silent), unanswering.
static void sw_idle_state(sw_state_t st, int answered)
{
    P->sw_state = st;
    P->answering = answered;
    if (answered) {
        P->sw_job_silent = 0;
        printers_port_answered(SK, PR_HEARD_STYLEWRITER);
    }
    P->iw_ready = sw_state_ready(st);
    line_source();
    port_push(printer_state_view().state);
}

// The record's StyleWriter did not answer, idle.
static void sw_idle_quiet(void)
{
    sw_model_t m = printers_port_sw_model(SK);
    sw_idle_state(sw_idle_silent(m, P->sw_job_silent, P->sw_asleep && m == P->sw_asleep_model), 0);
}

// A StyleWriter that has just answered: its cartridge (what AirPrint offers follows it), and
// its state.
static void sw_online(sw_model_t m)
{
    int c = stylewriter_cart(m);
    if (c >= 0) sw_cart_seen(c);
    sw_state_t st;
    if (stylewriter_status(m, &st) == SW_OK) sw_idle_state(st, 1);
    else sw_idle_quiet();
    P->last_status_ms = uptime_ms();     // `1` and `2` were just asked: not again in 10 s
}

// ------------------------------------------------- a QuickDraw LaserWriter on the port
// W-1102: the port task asks it while its clock runs, a job's session reports through
// qd_state_cb, and these turn what it says into the box's state, the panel's line and what the
// phone is told, as the StyleWriter's do. W-1145: a Personal LaserWriter 300 or LS.

// Each change of state, once, by name.
static void qd_log_state(qd_state_t st, const qd_raw_t *raw)
{
    static const char *const k_names[] = {
        [QDS_READY] = "ready", [QDS_PRINTING] = "printing", [QDS_NO_PAPER] = "paper out",
        [QDS_NO_CASSETTE] = "cassette out", [QDS_MANUAL] = "waiting for a sheet in the manual slot",
        [QDS_JAM] = "jam", [QDS_COVER] = "cover open", [QDS_ENGINE] = "engine fault",
        [QDS_OFFLINE] = "offline",
    };
    if (st == QDS_ENGINE && raw)
        ESP_LOGW(TAG, "%s: engine fault 83 04 %02x 83 07 %02x", qd_name(), raw->s04, raw->s07);
    else
        ESP_LOGI(TAG, "%s: %s", qd_name(), (unsigned)st < sizeof k_names / sizeof k_names[0]
                                           ? k_names[st] : "?");
}

// A job's or the test page's session reports its state, on the rip task or the page's own:
// nothing here writes flash. The fault goes to the panel at once and to IPP in its own words.
static void qd_state_cb(qd_state_t st)
{
    if (st != P->qd_state) qd_log_state(st, NULL);
    P->qd_state = st;
    P->answering = st != QDS_OFFLINE;
    P->iw_ready = qd_state_ready(st);
    if (st != QDS_OFFLINE) s_job_unheard = 0;
    if (s_printing) {
        printer_state_post(qd_state_fault(st) ? PS_EV_FAULT_ON : PS_EV_FAULT_OFF);
        printer_state_post(st == QDS_OFFLINE ? PS_EV_LINE_NOT_READY : PS_EV_LINE_READY);
    }
    port_push(printer_state_view().state);
}

// What the port task's question found, idle: the state to show, and whether the record's
// printer answered.
static void qd_idle_state(psock_t *p, qd_state_t st, int answered, const qd_raw_t *raw)
{
    if (st != p->qd_state) qd_log_state(st, raw);
    p->qd_state = st;
    p->answering = answered;
    if (answered) printers_port_answered(psock_of(p), PR_HEARD_QDLASER);
    p->iw_ready = qd_state_ready(st);
    line_source();
    port_push(printer_state_view().state);
}

// The record's 300 asked for its state (and its lights set), under the job lock.
static void qd_online(void)
{
    qd_model_t m = printers_port_qd_model(SK);
    qd_state_t st = QDS_OFFLINE;
    qd_raw_t raw = { 0 };
    if (m != QD_NONE) s_qd_model = m;
    if (m != QD_NONE && qdlaser_status(P->clock_hz, m, &st, &raw) == QD_OK) qd_idle_state(P, st, 1, &raw);
    else qd_idle_state(P, QDS_OFFLINE, 0, NULL);
}

// serial_out's on_clock, from its line task: a clock on HSKi came (a QuickDraw LaserWriter was
// switched on, or plugged in on) or went. Each find logs the clock's rate and duty, so a board
// whose U3 carries a marginal clock shows in its log. A job in flight learns of a lost clock
// from its own session.
static void printer_clock_changed(psock_t *p, int clocked, int hz)
{
    int k = psock_of(p);
    p->clock_hz = hz;
    p->clocked = clocked;
    if (clocked) {
        // The duty is read off the selected socket's pin (W-1179: the other's, without it).
        if (k == SK) {
            int duty = serial_out_clock_duty();
            ESP_LOGI(TAG, "%s: a clock, %d Hz, duty %d.%d%%", port_tag(k), hz, duty / 10, duty % 10);
        } else {
            ESP_LOGI(TAG, "%s: a clock, %d Hz", port_tag(k), hz);
        }
        if (s_kick_handle) xTaskAbortDelay(s_kick_handle);   // the port task asks at once
        return;
    }
    printers_port_clock_gone(k);
    if (p->fam == PR_FAM_QDLASER && !busy_on(k)) qd_idle_state(p, QDS_OFFLINE, 0, NULL);
    look_ask_p(p);
    ESP_LOGI(TAG, "%s: the clock stopped", port_tag(k));
}

// J2's link for the port's record: a QuickDraw LaserWriter's opens per question and per job
// (qd_link.c), so there is nothing to set; the others' are the StyleWriter glue's.
static void port_link_record(void)
{
    if (printers_port_family(SK) == PR_FAM_QDLASER) return;
    stylewriter_link_record();
}

// The person named the port's printer a StyleWriter (Add a Printer…, the unknown printer's
// notice, the detail's Model): the full sequence, which finds the original too, confirms it
// and reads its model. A printer that stays silent keeps the pick, offline.
static void sw_confirm(void)
{
    int id = P->confirm_sw_id;
    // The record the person picked; skip if it is no longer a port StyleWriter (changed since).
    if (printers_test_kind(id) != PR_TEST_STYLEWRITER) return;
    ESP_LOGI(TAG, "asking the port's StyleWriter what it is");
    sw_model_t m = stylewriter_ask_full();
    P->last_status_ms = uptime_ms();
    if (m == SW_NONE) {
        // The full sequence resets even the original: nothing answered. The picked record
        // keeps the pick, offline; the printer on the port (another record, or none) is left.
        ESP_LOGW(TAG, "the port's StyleWriter did not answer; keeping the pick, offline");
        P->sw_job_silent = 1;
        if (printers_port_is_stylewriter(SK)) sw_idle_state(SWS_OFFLINE, 0);
        else port_push(printer_state_view().state);
        return;
    }
    P->sw_asleep = 0;                    // the reset woke it: it stays awake now
    for (int k = 0; k < PORTS_MAX; k++)  // W-1179: found here, so not asked on the other socket
        if (k != SK && s_ps[k].confirm_sw_id == id) s_ps[k].confirm_sw = 0;
    // The picked record takes the model it named (when free), and that model is on the port now.
    printers_port_set_sw_model(SK, id, m);
    port_fam_sync(SK, printers_port_family(SK), 1);
    sw_online(m);
    ESP_LOGI(TAG, "port task: %u bytes of stack to spare", (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

// The selected socket's record is a StyleWriter: the StyleWriter glue's link follows it.
static int sw_job_unheard(void) { return s_job_unheard; }

static int sw_record_is_sw(void)
{
    return printers_port_is_stylewriter(SK);
}

static int sw_cancelled(void)
{
    if (s_job_fam == PR_FAM_STYLEWRITER || s_job_fam == PR_FAM_QDLASER) return s_job_cancelled;
    return s_test_running && s_test_cancel;      // the test page's second tap
}

// W-1116: an ImageWriter is the printer on the port now (its record is current and present),
// so the StyleWriter's language must not go out (stylewriter_cfg_t.swapped), whichever record
// a job, page or cleaning is for. Now, not the list's last answer: an ImageWriter that
// answered and was unplugged must not refuse a StyleWriter's job, page or cleaning on the
// quiet port that follows (the session's own `?` still refuses the wrong printer).
static int sw_swapped(void)
{
    return printers_port_on_is_imagewriter(SK);
}

// The settings page's Print Head cleaning (printers_cfg_t.clean): one cleaning, on a task
// of its own so the page is answered. The job lock is held to its end.
static void sw_clean_task(void *arg)
{
    sw_model_t m = (sw_model_t)(intptr_t)arg;
    int rc = stylewriter_clean(m);
    P->sw_was_answering = 0;
    if (rc == SW_OK) printers_port_answered(SK, PR_HEARD_STYLEWRITER);
    printer_state_post(rc == SW_OK ? PS_EV_JOB_DONE : PS_EV_JOB_FAILED);
    P->last_status_ms = uptime_ms();
    s_printing = 0;                              // first: never Printing in between
    s_cleaning = 0;
    job_touch();
    line_source();
    ESP_LOGI(TAG, "cleaning task: %u bytes of stack to spare", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    xSemaphoreGive(s_job_lock);
    vTaskDelete(NULL);
}

// 0 once it has begun, 409 when the printer can't be had now (page_job_lock, its sentence in
// err) or another printer has the port, 502 when it is not the port's StyleWriter, has no
// cleaning (the original), does not answer or holds a fault (a cleaning would wait on it with
// the lock held): stylewriter_clean_check decides, with the lock.
static int sw_clean_web(int id, char *err, size_t cap)
{
    const char *why = page_job_lock();
    int busy = why != NULL;
    if (busy) {
        snprintf(err, cap, "%s.", why);
    } else if (printers_test_kind(id) != PR_TEST_STYLEWRITER ||
               // W-1186: its socket does LocalTalk now: its printer is not there.
               (ports_either() && !sock_prints(printers_record_sock(id)))) {
        xSemaphoreGive(s_job_lock);
        return 502;
    } else if (printers_port_absent(id)) {
        // Asked before the wait too, but the port may have found another record's printer on it
        // since: the cleaning would go to that one. err stays empty: clean_head names the printer.
        xSemaphoreGive(s_job_lock);
        return 409;
    } else {
        // W-1116: the cleaning's family is its record's, a StyleWriter, under the lock, as a
        // job's (doc_begin) and a test page's (test_page_to) are: whose answers are the port's
        // state while it runs, and whose family the answer at its end names. The flip zeroes
        // answering, so what the StyleWriter was doing before is read after it. W-1179: on its
        // record's socket.
        job_sock_take(id);
        port_fam_sync(SK, PR_FAM_STYLEWRITER, 1);
        P->sw_job_silent = 0;                     // a new session: what it finds is the state
        P->sw_was_answering = P->answering;
    }
    sw_model_t m = pr_model_to_sw(printers_record_model(id));   // the record's own (W-1116)
    int rc = stylewriter_clean_check(m, busy);
    if (rc) {
        if (!busy) xSemaphoreGive(s_job_lock);
        return rc;
    }
    printer_state_post(PS_EV_ACTIVITY);          // a person asked: wake the panel
    s_cleaning = 1;
    s_job_unheard = job_unheard_at(SK);
    s_printing = 1;
    job_touch();
    led_grid_set_source(LG_SRC_AIRPRINT);
    line_source();
    job_start_post(SK);
    if (xTaskCreate(sw_clean_task, "sw_clean", 4096, (void *)(intptr_t)m, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "cleaning: could not create task");
        printer_state_post(PS_EV_JOB_FAILED);
        s_printing = 0;
        s_cleaning = 0;
        job_touch();
        line_source();
        xSemaphoreGive(s_job_lock);
        return 502;
    }
    return 0;
}

// On the HTTP task: the full sequence takes 2 to 12 s, so it is the port task's to run. The
// record the person picked (W-1116) is confirmed, not the newest StyleWriter.
// W-1179: on its record's socket (or the first printing, should that one do LocalTalk), and on
// any other printing socket where no printer shows itself: a StyleWriter the person adds has
// not answered on either yet, and the one that finds it ends the others' (sw_confirm).
static void sw_confirm_queue(int id)
{
    int own = printers_record_sock(id);
    if (!sock_prints(own)) own = ports_with(PORT_JOB_PRINTER);
    for (int k = 0; k < ports_count(); k++) {
        if (!sock_prints(k) || (k != own && sock_up(k))) continue;
        s_ps[k].confirm_sw_id = id;
        s_ps[k].confirm_sw = 1;
    }
}

// "Look for printers": the port is asked again (the ImageWriter's self-ID once the line is
// ready, the StyleWriter's plain question while nothing answers), and AppleTalk is looked on
// every 30 s again for a while.
static void printers_look(void)
{
    for (int k = 0; k < PORTS_MAX; k++) s_ps[k].look_person = 1;
    look_ask();
    laser_look_now();
}

static void offers_apply(void);

// W-1116: the person set a port record's model (Add a Printer…, the Model detail): the port's
// last answer is forgotten for the record on the port (R10), so the port is asked again at once
// to find what is there. The policy gives the look the right question: the plain one first on a
// StyleWriter-first port, and nothing on a Something else port but the person's own look.
static void port_model_changed(int id)
{
    (void)id;
    // The port's answer went with the record that changed or was removed (R10, R19): the name
    // ESC ? gave was that record's, so no other reads Ready on it until the port answers again.
    // W-1179: on whichever socket that was.
    for (int k = 0; k < ports_count(); k++) {
        if (printers_port_heard(k) != PR_HEARD_NONE || !s_ps[k].iw_named) continue;
        s_ps[k].iw_named = 0;
        line_source();
        port_push(printer_state_view().state);
    }
    look_ask();
}

static void printers_changed(void)
{
    for (int k = 0; k < ports_count(); k++) {
        if (!sock_prints(k)) continue;
        psock_t *p = &s_ps[k];
        port_fam_sync(k, printers_port_family(k), 0);
        // The record on the port may be another of the same family now (the LQ for the II):
        // the screen follows it under the job lock; a job in progress keeps its own, and the
        // port task follows once the job is over (screen_check).
        if (port_line_speaks(p)) {
            if (xSemaphoreTake(s_job_lock, 0) == pdTRUE) {
                port_screen_follow(k);
                xSemaphoreGive(s_job_lock);
            } else {
                p->screen_check = 1;
            }
        }
    }
    line_source();
    offers_apply();
    // What the phone is told about each port record follows the list (W-1116): its slot,
    // which record is the printer on the port, and the colour it may offer (a black-only
    // StyleWriter, the record changed to one, offers none).
    port_push(printer_state_view().state);
}

static void printers_web_json(void *ctx, char *buf, size_t cap)
{
    (void)ctx;
    printers_json(buf, cap);
}

static int printers_web_post(void *ctx, const char *body, char *err, size_t cap)
{
    (void)ctx;
    return printers_post(body, err, cap);
}

// ---------------------------------------------------------- AppleTalk jobs
// W-1053: a PAP job is the Mac driver's own ImageWriter stream, so it goes to
// the printer as it is -- no rip -- under the same job lock as an IPP job or a
// test page. at_printer.c spools it for whichever link it came in on (the
// cable, or W-1076's EtherTalk links) and calls these from its print task
// (begin from the link's task). Whether a job that ended was cut mid-command
// is read off its bytes (iw_scan): a Mac that cancels just closes the
// connection, wherever its stream is, and W-1041's resync then runs before the
// next job.

static iw_scan_t    s_lt_scan;
static size_t       s_lt_bytes;

static const char *lt_job_name(at_link_t link)
{
    switch (link) {
    case AT_LINK_TUNNEL: return "Basilisk II job";
    case AT_LINK_ZONE:   return "Infinite Mac job";
    case AT_LINK_RADIO:  return "EtherTalk job";
    default:             return "LocalTalk job";
    }
}

// W-1179: the socket a vintage Mac's ImageWriter stream goes to: the first doing the printer job
// with an ImageWriter there now, else the first whose line speaks for an ImageWriter, else the
// selected one. W-1186: -1 when no socket does the printer job (both do LocalTalk).
static int lt_sock(void)
{
    for (int k = 0; k < ports_count(); k++)
        if (sock_prints(k) && s_ps[k].fam == PR_FAM_IMAGEWRITER && sock_up(k)) return k;
    for (int k = 0; k < ports_count(); k++)
        if (sock_prints(k) && port_line_speaks(&s_ps[k])) return k;
    return sock_prints(SK) ? SK : -1;
}

static int lt_print_begin(void *ctx, at_link_t link)
{
    (void)ctx;
    // Never waits: the LocalTalk task must keep answering the Mac, which is
    // told "busy" and asks again.
    if (xSemaphoreTake(s_job_lock, 0) != pdTRUE) {
        s_job_waiting = 1;
        return 1;
    }
    // A Mac's stream is the ImageWriter driver's, and goes to whichever ImageWriter answers on
    // the port (W-1116): busy while the printer on the port is a StyleWriter now (P->fam),
    // a flip to or from one is pending, or a StyleWriter's first answer awaits its repeat (the
    // port task asks again within 500 ms, R16, and has let the lock go meanwhile: P->confirm
    // with the list's last answer a StyleWriter's), so the driver's bytes never reach a
    // StyleWriter. Not on the list's last answer alone: a StyleWriter sighted once, its repeat
    // over and gone, must not keep Macs busy while nothing answers. The offers keep Macs from
    // asking; this keeps a stray one from being heard. A family flip is the port task's to
    // make, within a tick, not this task's: port_fam_sync pushes the AppleTalk status, whose
    // stack lock this task holds (W-1116 review, NB1); the Mac hears busy until then. W-1179:
    // the socket whose ImageWriter is there, port 1 first (lt_sock), selected for the job.
    // W-1186: with no printer socket there is no ImageWriter: busy.
    int iw = lt_sock();
    if (iw < 0) {
        xSemaphoreGive(s_job_lock);
        return 1;
    }
    printer_sock_select(iw);
    pr_family_t fam = port_fam_norm(printers_port_family(SK));
    int sighted = P->confirm != PA_NONE && printers_port_heard(SK) == PR_HEARD_STYLEWRITER;
    if (fam != P->fam || !port_line_speaks(P) || sighted) {
        xSemaphoreGive(s_job_lock);
        return 1;
    }
    s_job_sock = SK;
    s_job_rec = 0;
    s_job_unheard = 0;
    stylewriter_link(0);
    s_job_error[0] = '\0';
    strncpy(s_last_job, lt_job_name(link), sizeof s_last_job - 1);
    s_stream_crc = 0;
    s_printer_failed = 0;
    s_lt_bytes = 0;
    iw_scan_init(&s_lt_scan);
    portENTER_CRITICAL(&s_tap_mux);
    s_job_cancelled = 0;
    serial_out_set_abort(0);
    s_lt_owns = 1;
    portEXIT_CRITICAL(&s_tap_mux);
    iw_link_job_start(&P->link);
    s_printing = 1;
    job_touch();
    led_grid_set_source(LG_SRC_LOCALTALK);     // W-1049: the stripes, not AirPrint's ink
    line_source();                             // the port's own line, not the box's
    printer_state_post(PS_EV_JOB_START);
    serial_out_loopback_reset();
    printer_state_post(PS_EV_ACTIVITY);
    jobs_open_mac(printers_port_record(SK), link);
    ESP_LOGI(TAG, "%s starts", lt_job_name(link));
    return 0;
}

static int lt_print_write(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    s_stream_crc = crc32_up(s_stream_crc, d, n);
    iw_scan(&s_lt_scan, d, n);
    s_lt_bytes += n;
    if (s_printer_failed || s_job_cancelled) return 1;
    if (iw_link_need_resync(&P->link) && !AW_LOOPBACK) {
        ESP_LOGW(TAG, "last job was cut short; resyncing the printer first");
        esp_err_t err = ESP_OK;
        iw_resync(resync_out, &err);
        if (err != ESP_OK) goto fail;
    }
    if (paper_to_tof() != ESP_OK) goto fail;
    if (serial_out_write(d, n) == ESP_OK) return 0;
fail:
    // Paused past STALL_ABORT, or stopped by the test button (W-1165): the Mac is told
    // (CloseConn) and its queued tail must not print ahead of the next job.
    if (!s_job_cancelled) s_printer_failed = 1;
    serial_out_purge();
    return 1;
}

static int lt_print_end(void *ctx, int normal)
{
    (void)ctx;
    int clean = normal && !s_printer_failed && iw_scan_between(&s_lt_scan);
    esp_err_t flushed = clean ? serial_out_flush(CONFIG_AIRWRITER_STALL_ABORT * 1000u) : ESP_FAIL;
    // From here a tap is not this job's to stop (W-1165).
    portENTER_CRITICAL(&s_tap_mux);
    s_lt_owns = 0;
    int cancelled = s_job_cancelled;
    portEXIT_CRITICAL(&s_tap_mux);
    // The last bytes never left: paper out on the last line, past the limit.
    if (clean && flushed != ESP_OK && !cancelled) s_printer_failed = 1;
    if (flushed != ESP_OK) serial_out_purge();
    // The Mac's driver feeds to the next page by line, never by form feed.
    iw_link_job_end_at(&P->link, flushed == ESP_OK, iw_scan_at_tof(&s_lt_scan));
    s_last_bytes = s_lt_bytes;
    s_last_pages = 0;
    // W-1161: a Mac's job to the port's ImageWriter. Its pages are fed by line and are not
    // counted; a Mac that opened and closed sent no job.
    if (s_lt_bytes)
        stats_port(printers_port_model(SK), 0,
                   flushed == ESP_OK ? STATS_DONE : !s_printer_failed && cancelled ? STATS_CANCELED
                                                                               : STATS_FAILED,
                   s_printer_failed ? STATS_WHY_OFFLINE : STATS_WHY_CUT_SHORT);
    else jobs_drop();
    // In the link's log too (/api/lt, /api/et): the console is not always attached.
    char line[100];
    snprintf(line, sizeof line, "job %s: %u bytes, crc32 %08x",
             flushed == ESP_OK ? (s_lt_bytes ? "printed" : "empty") : s_printer_failed ? "failed"
             : cancelled ? "stopped at the printer" : normal ? "cut short" : "abandoned",
             (unsigned)s_lt_bytes, (unsigned)s_stream_crc);
    at_printer_note(line);
    if (AW_LOOPBACK && flushed == ESP_OK) {
        size_t got; uint32_t crc;
        serial_out_loopback_wait(s_lt_bytes, 3000);
        serial_out_loopback_stats(&got, &crc);
        snprintf(line, sizeof line, "uart loopback: %u/%u bytes back, crc32 %08x: %s",
                 (unsigned)got, (unsigned)s_lt_bytes, (unsigned)crc,
                 got == s_lt_bytes && crc == s_stream_crc ? "intact" : "MISMATCH");
        at_printer_note(line);
    }
    // A Mac that cancels is a done job, as Cancel-Job is; a printer that gave
    // up is a failed one; one the test button stopped is cancelled (W-1165).
    printer_state_post(s_printer_failed ? PS_EV_JOB_FAILED
                       : cancelled && flushed != ESP_OK ? PS_EV_JOB_CANCELLED : PS_EV_JOB_DONE);
    s_printing = 0;
    job_touch();
    line_source();
    // W-1059, under the job lock; an empty job (a Mac that opened and closed,
    // or an idle relay peer) proves nothing about this firmware.
    if (flushed == ESP_OK && s_lt_bytes) ota_health_printed();
    xSemaphoreGive(s_job_lock);
    return flushed == ESP_OK;
}

// ---------------------------------------------- a Mac's own StyleWriter driver
// W-1193: a vintage Mac prints to a port StyleWriter with Apple's driver, through the adapter
// each AppleTalk link carries (sw_adapter.h). The driver makes the page and paces the printer
// itself; the board passes bytes both ways and knows nothing of what they say. at_adapter.c
// keeps the one job and its pump task, and calls these: claim and begin on the link's task
// (its lock held, so neither waits), open to close on the pump, which holds the port and the
// job lock from the claim to the end of close.

static int       s_swa_sock, s_swa_id;      // the job's socket and record, from the claim
static at_link_t s_swa_link;
static int       s_swa_open, s_swa_heard;   // the pump's: the port is at 57600; the printer spoke
static int       s_swa_wrote;               // the pump's: the job's first bytes reached the port

// ms since boot, never 0: psock_t.sw_reset_ms.
static uint64_t swa_now_ms(void)
{
    uint64_t t = (uint64_t)(esp_timer_get_time() / 1000);
    return t ? t : 1;
}

// A reset just went to the selected socket's StyleWriter, whoever asked for it
// (stylewriter_cfg_t.reset_sent): a job's start or abort, a cleaning, the test page, the port
// task's full sequence, the adapter's own. Under the job lock, as every one of them is.
static void sw_reset_sent_cb(void)
{
    P->sw_reset_ms = swa_now_ms();
}

// With the job lock held and nothing else: wait out what is left of SW_RESET_GAP_MS since
// socket p's printer was last reset, in slices that watch nothing.
static void swa_reset_hold(const psock_t *p)
{
    uint32_t left;
    while ((left = sw_reset_wait(p->sw_reset_ms, swa_now_ms(), SW_RESET_GAP_MS)) != 0)
        vTaskDelay(pdMS_TO_TICKS(left > 250 ? 250 : left) + 1);
}

// The adapter's answer to "is it busy": anything prints, or anyone holds the lock (the port's
// own questions too, for the moment they take).
static int swa_port_busy(void *ctx)
{
    (void)ctx;
    return s_printing || uxSemaphoreGetCount(s_job_lock) == 0;
}

// A printer was plugged into, or switched on at, socket p in the last 10 s and the port task
// has not asked it what it is yet.
static int line_fresh(const psock_t *p)
{
    return p->ribbon_want && (int32_t)(xTaskGetTickCount() - p->ribbon_due) < (int32_t)pdMS_TO_TICKS(8000);
}

// A Mac asks to print on port record `id`. Busy at once while anything else has the printer,
// and busy too unless the record's StyleWriter is the printer on its socket right now, decided
// here with the lock held and never by the name the Mac found in its Chooser: the list still
// offers it (shared, the record on its socket, no Something else there, its socket not
// LocalTalk's), the socket does the printer job, its state is a StyleWriter's own (a flip is
// the port task's to make, within a tick), no other port record's printer and no ImageWriter
// is there, no first sighting of another printer awaits its repeat, no clock is on its
// handshake (a QuickDraw LaserWriter) and no line has just come up unasked. So a request
// that races a cable swap is refused, and a StyleWriter driver's bytes never reach an
// ImageWriter. Busy as well for SW_RESET_GAP_MS after the printer was last reset by anyone (an
// AirPrint job's abort, the port's full sequence, another Mac's driver): this Mac's driver
// resets it as its first act, and two resets close together have left a 2500 dark
// (docs/traps.md). The Mac's driver asks again.
static int swa_port_claim(void *ctx, at_link_t link, int id)
{
    (void)ctx;
    if (xSemaphoreTake(s_job_lock, 0) != pdTRUE) {
        s_job_waiting = 1;                  // an update in progress gives way (W-1048)
        return 1;
    }
    int k = printers_record_sock(id);
    const psock_t *p = k >= 0 && k < PORTS_MAX ? &s_ps[k] : NULL;
    if (!p || !printers_swa_offered((int)link, id) || !sock_prints(k) ||
        p->fam != PR_FAM_STYLEWRITER || printers_port_family(k) != PR_FAM_STYLEWRITER ||
        printers_port_absent(id) || printers_port_on_is_imagewriter(k) ||
        p->confirm != PA_NONE || p->clocked || line_fresh(p) ||
        sw_reset_wait(p->sw_reset_ms, swa_now_ms(), SW_RESET_GAP_MS)) {
        xSemaphoreGive(s_job_lock);
        return 1;
    }
    s_swa_sock = k;
    s_swa_id = id;
    s_swa_link = link;
    return 0;
}

// The pump's task could not be made (internal RAM short): nothing was begun.
static void swa_port_unclaim(void *ctx)
{
    (void)ctx;
    xSemaphoreGive(s_job_lock);
}

// The job's books, as a Mac's ImageWriter job's (lt_print_begin). The panel shows the Mac's
// stripes, the job reads as the link's, and AirPrint's printer for the same record reads
// processing (job_on). No name of the Mac's reaches the log or the job's name.
static void swa_port_begin(void *ctx)
{
    (void)ctx;
    psock_t *p = &s_ps[s_swa_sock];
    s_job_sock = s_swa_sock;
    s_job_rec = s_swa_id;
    s_job_error[0] = '\0';
    strncpy(s_last_job, lt_job_name(s_swa_link), sizeof s_last_job - 1);
    s_printer_failed = 0;
    serial_out_set_abort(0);             // a stop left from the last job is not this one's
    portENTER_CRITICAL(&s_tap_mux);
    s_swa_owns = 1;                      // a tap stops it from here (stop_printing)
    portEXIT_CRITICAL(&s_tap_mux);
    p->sw_job_silent = 0;                // as a session's start: what the job finds is the state
    p->sw_was_answering = p->answering;
    s_job_unheard = job_unheard_at(s_swa_sock);
    s_printing = 1;
    job_touch();
    led_grid_set_source(LG_SRC_LOCALTALK);
    line_source();
    job_start_post(s_swa_sock);
    printer_state_post(PS_EV_ACTIVITY);
    jobs_open_mac(s_swa_id, s_swa_link);
    ESP_LOGI(TAG, "job from a Mac's StyleWriter driver on %s", port_tag(s_swa_sock));
}

// The pump: the job's socket selected and at a StyleWriter's link. Nonzero if the socket
// cannot be had after all; nothing is sent then.
static int swa_port_open(void *ctx)
{
    (void)ctx;
    s_swa_open = s_swa_heard = s_swa_wrote = 0;
    printer_sock_select(s_swa_sock);
    if (s_psock != s_swa_sock) return -1;
    stylewriter_link(1);
    serial_out_rx_drop();
    s_swa_open = 1;
    return 0;
}

// The job's first bytes are the driver's reset of the printer (the board reads nothing of
// what the Mac says, so it goes by where they are): the socket's last reset is then.
static int swa_port_write(void *ctx, const uint8_t *d, size_t n)
{
    (void)ctx;
    int rc = serial_out_write_raw(d, n, 2000u + (uint32_t)(n / 2));
    if (!rc && n && !s_swa_wrote) {
        s_swa_wrote = 1;
        s_ps[s_swa_sock].sw_reset_ms = swa_now_ms();
    }
    return rc;
}

// The last byte written has left: a 128-byte FIFO at 57600 is 22 ms.
static int swa_port_flush(void *ctx)
{
    (void)ctx;
    return serial_out_flush(500) == ESP_OK ? 0 : -1;
}

// The printer's bytes, a tick's wait for the first when the pump has nothing else to do. Its
// first byte of the job says it is there: the record reads as answering and ready from then,
// as a session's first answer makes it. What it says after that is the Mac's to read (its
// driver shows a fault in its own words); the port task asks it itself 10 s after the job.
static int swa_port_read(void *ctx, uint8_t *buf, size_t cap, int idle)
{
    (void)ctx;
    TickType_t t0 = xTaskGetTickCount();
    int n = cap ? serial_out_read(buf, cap, idle ? portTICK_PERIOD_MS : 0, 0) : 0;
    if (n > 0 && !s_swa_heard) {
        s_swa_heard = 1;
        P->answering = 1;
        P->sw_job_silent = 0;
        P->sw_asleep = 0;                // awake: the driver's reset woke it
        P->sw_state = SWS_READY;
        P->iw_ready = 1;
        s_job_unheard = 0;
        printer_state_post(PS_EV_JOB_HEARD);
        line_source();
        port_push(printer_state_view().state);
    }
    // A port with nothing to read answers at once in some states (parked, loopback): the
    // pump's idle round still takes its tick.
    if (n <= 0 && idle && xTaskGetTickCount() == t0) vTaskDelay(1);
    return n > 0 ? n : 0;
}

// The job is over, on the pump. A clean end (the Mac's driver said so and every byte went
// out): nothing more is sent. Any other with bytes at the printer -- the Mac vanished, the
// test button, the port failed -- leaves it partway through a page: what is still queued is
// dropped and it is reset, but not inside SW_RESET_GAP_MS of the last reset it had, which may
// be the driver's own seconds ago (a Mac that cancels or crashes as its job starts): a second
// reset close behind the first has left a 2500 dark (docs/traps.md). Either way the lock is
// kept until that long after the printer's last reset, the board's or the driver's, since the
// next job's first act is a reset too. Then the port goes back to its record's link, the
// printer's next status question is 10 s out, and the lock is given.
static void swa_port_close(void *ctx, const at_swa_end_t *e)
{
    (void)ctx;
    portENTER_CRITICAL(&s_tap_mux);
    s_swa_owns = 0;                      // from here a tap is not this job's to stop
    portEXIT_CRITICAL(&s_tap_mux);
    psock_t *p = &s_ps[s_swa_sock];
    int clean = e->clean && !e->stopped && !e->failed;
    int reset = 0;
    if (s_swa_open) {
        if (clean) {
            if (serial_out_flush(500) != ESP_OK) serial_out_purge();
        } else {
            serial_out_purge();
            serial_out_rx_drop();
            if (e->reached) {
                swa_reset_hold(p);       // clear of the driver's own, if that was just now
                stylewriter_reset();     // stamps the socket (sw_reset_sent_cb)
                reset = 1;
            }
        }
    }
    // The record's marks, as a session leaves them (sw_state_cb, sw_finished): a job that
    // ended well on a printer that spoke leaves a 2200, 2400 or 2500 to go dark in 5 minutes,
    // and its silence then reads as ready; one that was reset stays awake; one that took bytes
    // and said nothing all job is offline until it answers, and is looked at if it answered
    // before.
    if (s_swa_heard) {
        p->sw_asleep = clean;
        if (clean) p->sw_asleep_model = pr_model_to_sw(printers_record_model(s_swa_id));
    } else if (e->reached) {
        p->sw_job_silent = 1;
        p->sw_state = SWS_OFFLINE;
        p->answering = 0;
        p->iw_ready = 0;
        if (p->sw_was_answering) look_ask_p(p);
    }
    p->sw_was_answering = 0;
    // What reached the printer, not what the Mac had queued behind it.
    s_last_bytes = e->reached;
    s_last_pages = 0;
    // W-1161: a Mac's own driver's job. The driver makes the pages, so they are not counted;
    // a job that reached a printer which said nothing all the way went nowhere.
    if (e->reached)
        stats_port(printers_record_model(s_swa_id), 0,
                   e->stopped ? STATS_CANCELED : clean && s_swa_heard ? STATS_DONE : STATS_FAILED,
                   e->failed ? STATS_WHY_ERROR : clean ? STATS_WHY_OFFLINE : STATS_WHY_CUT_SHORT);
    else jobs_drop();
    ESP_LOGI(TAG, "adapter job: %u bytes to the printer, %u back, %s%s", (unsigned)e->reached,
             (unsigned)e->up,
             clean ? (e->reached ? "printed" : "empty") : e->failed ? "the port failed"
             : e->stopped ? "stopped at the printer" : e->reached ? "cut short" : "abandoned",
             reset ? "; the printer was reset" : "");
    // A Mac that goes away is a done job, as one that cancels its ImageWriter job is; the
    // test button's stop is cancelled; a port that would not take the bytes is a failure.
    printer_state_post(e->failed ? PS_EV_JOB_FAILED : e->stopped ? PS_EV_JOB_CANCELLED
                                                                 : PS_EV_JOB_DONE);
    s_printing = 0;
    job_touch();
    line_source();
    port_push(printer_state_view().state);
    // W-1059, under the job lock: a Mac's page that went out whole, with the printer
    // answering, is this firmware printing.
    if (clean && e->reached && s_swa_heard) ota_health_printed();
    // The lock is all that is held now: the port's questions, AirPrint, other Macs, the test
    // page, cleaning and updates all wait out the gap after the printer's last reset (the
    // whole of it after the board's own; nothing after a job that ran longer than the gap
    // and ended well), and nothing here watches for them.
    swa_reset_hold(p);
    if (s_swa_open) stylewriter_link_record();
    s_swa_open = 0;
    p->last_status_ms = uptime_ms();
    xSemaphoreGive(s_job_lock);
}

// ------------------------------------------------- a Mac's LaserWriter 300 job
// W-1301: a vintage Mac prints to a port QuickDraw LaserWriter with Apple's own driver, as to one
// another Mac shares (lw_share.h). The driver sends pictures and fonts; the board draws them
// (qdpict.h) and prints the pages as it prints a phone's. at_share.c keeps the one job while its
// files arrive, into the job pool, and calls these: claim to begin on the link's task (its lock
// held, so none waits), done on the job's own. From done the job is qd_doc_begin's: the pipeline
// rips it and qd_finished ends it and gives the job lock.

static int       s_lws_sock, s_lws_id;
static at_link_t s_lws_link;
static qdp_t    *s_lws_doc;                 // the job being drawn, on the pipeline's task

// Busy, and asked again while the Mac waits, unless the record's printer is the one on its socket
// right now with its clock running, as swa_port_claim judges a StyleWriter.
static int lws_port_claim(void *ctx, at_link_t link, int id)
{
    (void)ctx;
    if (xSemaphoreTake(s_job_lock, 0) != pdTRUE) {
        s_job_waiting = 1;                  // an update in progress gives way (W-1048)
        return 1;
    }
    int k = printers_record_sock(id);
    const psock_t *p = k >= 0 && k < PORTS_MAX ? &s_ps[k] : NULL;
    if (!p || !printers_lws_offered((int)link, id) || !sock_prints(k) ||
        p->fam != PR_FAM_QDLASER || printers_port_family(k) != PR_FAM_QDLASER ||
        printers_port_absent(id) || p->confirm != PA_NONE || !p->clocked) {
        xSemaphoreGive(s_job_lock);
        return 1;
    }
    s_lws_sock = k;
    s_lws_id = id;
    s_lws_link = link;
    return 0;
}

static void lws_port_unclaim(void *ctx)
{
    (void)ctx;
    xSemaphoreGive(s_job_lock);
}

static uint8_t *lws_port_room(void *ctx, size_t *cap)
{
    (void)ctx;
    return job_pipe_lend(cap);
}

// The job's books, as swa_port_begin's.
static void lws_port_begin(void *ctx)
{
    (void)ctx;
    s_job_sock = s_lws_sock;
    s_job_rec = s_lws_id;
    s_port_job_slot = -1;                   // no phone is told of it
    s_port_job_record = s_lws_id;
    s_job_error[0] = '\0';
    strncpy(s_last_job, lt_job_name(s_lws_link), sizeof s_last_job - 1);
    s_printer_failed = 0;
    s_qd_bad_page = 0;
    s_qd_skipped = 0;
    s_stats_pages = 0;
    s_qd_model = pr_model_to_qd(printers_record_model(s_lws_id));
    s_job_fam = PR_FAM_QDLASER;
    portENTER_CRITICAL(&s_tap_mux);
    s_job_cancelled = 0;
    s_lws_owns = 1;                         // a tap stops it from here (stop_printing)
    portEXIT_CRITICAL(&s_tap_mux);
    s_job_unheard = job_unheard_at(s_lws_sock);
    s_printing = 1;
    job_touch();
    memdiag_mark("job start");
    led_grid_set_source(LG_SRC_LOCALTALK);
    line_source();
    job_start_post(s_lws_sock);
    printer_state_post(PS_EV_ACTIVITY);
    jobs_open_mac(s_lws_id, s_lws_link);
    ESP_LOGI(TAG, "job from a Mac's LaserWriter 300 driver on %s", port_tag(s_lws_sock));
}

// Everything the Mac sent is in the pool, or it stopped. The session's memory is taken before
// the drawing's, which makes do with less.
static void lws_port_done(void *ctx, const at_lws_end_t *e)
{
    (void)ctx;
    printer_sock_select(s_lws_sock);
    s_job_pipe_ok = 0;
    job_pipe_stats_t none = { 0 };
    int ok = e->ok || e->full;              // 0: the Mac went away
    if (e->stopped) s_job_cancelled = 1;
    if (e->full)
        snprintf(s_job_error, sizeof s_job_error, "The job didn’t fit in AirWriter’s memory.");
    job_pipe_target_t t = { 0 };
    int err = QDP_E_NOMEM;
    if (!e->ok || s_job_cancelled || s_psock != s_lws_sock) goto over;
    // The drawing goes behind the files in the pool, and before the session's copy of the
    // printer's pages, which takes most of what rev A has left and can go without.
    size_t cap = 0, held = (e->held + 7) & ~(size_t)7;
    uint8_t *pool = job_pipe_lend(&cap);
    if (!pool || held > cap) held = cap;
    s_lws_doc = qdp_open_in(e->spool, e->spool_len, e->fonts, e->fonts_len,
                            pool ? pool + held : NULL, cap - held, &err);
    if (!s_lws_doc) {
        ESP_LOGE(TAG, "the Mac's job can't be drawn: %s",
                 err == QDP_E_NOMEM ? "no memory" : "not the file we know");
        if (err == QDP_E_NOMEM)
            snprintf(s_job_error, sizeof s_job_error, "The job didn’t fit in AirWriter’s memory.");
        goto over;
    }
    qdp_info_t i;
    qdp_info(s_lws_doc, &i);
    ESP_LOGI(TAG, "the Mac's job: %d page%s, %d cop%s, %s, %d%%, %u x %u dots, "
             "%d rows at a time", i.pages,
             i.pages == 1 ? "" : "s", i.copies, i.copies == 1 ? "y" : "ies",
             i.landscape ? "on its side" : "upright", i.percent, (unsigned)i.sheet_w,
             (unsigned)i.sheet_h, i.rows);
    const qd_spec_t *sp = qd_spec(s_qd_model);
    if (qd_job_target(s_qd_model, sp && sp->src_manual && qdp_by_hand(e->spool, e->spool_len), &t))
        goto over;
    t.read = qdp_urf_read;
    t.read_ctx = s_lws_doc;
    t.again = qdp_urf_again;
    t.held = held + i.room;
    s_doc_ok = 1;
    if (job_pipe_begin_to(s_last_job, &t) != ESP_OK) goto over;
    if (s_job_cancelled) {                  // a tap as it began: each start clears the last cancel
        qdlaser_cancel();
        job_pipe_abort();
    }
    return;                                 // qd_finished ends it, on the pipeline's task
over:
    none.rc = -1;
    qd_finished(&none, ok);
}

// The pipeline has read the last of the job, or let it go: the drawing's memory back.
static void lws_undraw(void)
{
    if (!s_lws_doc) return;
    qdp_notes_t n;
    qdp_notes(s_lws_doc, &n);
    if (n.no_font || n.no_glyph || n.skipped || n.cut)
        ESP_LOGW(TAG, "drawn otherwise than the Mac would: %u runs in another font, %u characters "
                 "and %u pictures left out, %u pages cut off", (unsigned)n.no_font,
                 (unsigned)n.no_glyph, (unsigned)n.skipped, (unsigned)n.cut);
    qdp_free(s_lws_doc);
    s_lws_doc = NULL;
}

// A Mac renamed a StyleWriter from its Chooser's Setup. The link's task only leaves it here
// (it holds its link's lock, and a rename writes flash and takes every link's lock in turn);
// the port task makes the rename the page would. The name is a person's: never logged.
static portMUX_TYPE s_swa_mux = portMUX_INITIALIZER_UNLOCKED;
static int          s_swa_rename_id;
static char         s_swa_rename[3 * NBP_NAME_MAX + 1];

static void swa_port_rename(void *ctx, int id, const char *name)
{
    (void)ctx;
    portENTER_CRITICAL(&s_swa_mux);
    s_swa_rename_id = id;
    strncpy(s_swa_rename, name, sizeof s_swa_rename - 1);
    s_swa_rename[sizeof s_swa_rename - 1] = '\0';
    portEXIT_CRITICAL(&s_swa_mux);
    if (s_kick_handle) xTaskAbortDelay(s_kick_handle);
}

// On the port task, holding nothing.
static void swa_rename_apply(void)
{
    char name[sizeof s_swa_rename];
    portENTER_CRITICAL(&s_swa_mux);
    int id = s_swa_rename_id;
    s_swa_rename_id = 0;
    memcpy(name, s_swa_rename, sizeof name);
    portEXIT_CRITICAL(&s_swa_mux);
    if (id <= 0) return;
    if (printers_rename(id, name) == 0) ESP_LOGI(TAG, "printer %d renamed from a Mac", id);
}

static const uint8_t *sw_job(void *ctx, size_t *len)
{
    (void)ctx;
    return at_swa_bytes(len);
}

// ------------------------------------------------------------ port / test

// The port task. It runs every 500 ms and asks the printer on J2 whatever the policy
// (port_policy.h, W-1103) says the port is due, under the job lock, taken without waiting,
// which keeps it clear of any job's writes or a test page. The policy is pure and
// host-tested; what it picks is done here:
//   PA_ESCQ    the ImageWriter's self-ID (W-1064): the ribbon, and what is on the port
//   PA_PLAIN   the StyleWriter's plain question, one `?` at 57600
//   PA_STATUS  a StyleWriter that answers: `1` and `2` every 10 s
//   PA_KICK    W-1039: unstick an ImageWriter that serial-line noise (a cable replug,
//              power-up) left busy with SELECT lit -- CTRL-X cancels the unprinted line in
//              its buffer. printer_state decides when (idle, busy 5 s, then every 60 s at
//              most), and only an ImageWriter, or a port nothing has been found on yet (one
//              left busy at power-up never answers ESC ?), is ever kicked (W-1088).
static void sock_jobs_tick(void);
static int  cable_possible(void);
static void sock_job_move(int i, port_job_t job, const char *why);
static void sock_job_moved(port_job_t job);

// W-1102: the printer's BREAK on socket k since the last look (serial_out_break_take reads the
// selected socket's UART, so another socket is selected for it under the job lock; a lock held
// by a job leaves it for the next visit).
static int qd_break_of(int k)
{
    if (k == s_psock) return serial_out_break_take();   // selected already: as rev A reads it
    if (xSemaphoreTake(s_job_lock, 0) != pdTRUE) return 0;
    printer_sock_select(k);
    int b = serial_out_break_take();
    xSemaphoreGive(s_job_lock);
    return b;
}

// The selected socket's printer gave `?` a reply no known StyleWriter gives
// (stylewriter_cfg_t.odd): the model the person picked is taken for it, and the reply is logged
// for a report. With no pick the page shows an unrecognized printer.
static sw_model_t sw_odd_cb(const uint8_t *id, size_t n, sw_model_t want)
{
    sw_model_t m = pr_model_to_sw(printers_port_picked(SK, pr_model_from_sw(want)));
    if (n > sizeof P->odd) n = sizeof P->odd;
    if (n != P->odd_n || memcmp(id, P->odd, n)) {
        char hex[3 * sizeof P->odd + 1] = "";
        for (size_t i = 0; i < n; i++) snprintf(hex + 3 * i, 4, " %02x", id[i]);
        ESP_LOGW(TAG, "StyleWriter question%s: unknown reply%s, %s", port_on_tag(SK), hex,
                 m == SW_NONE ? "no model picked for it" : sw_spec(m)->name);
        memcpy(P->odd, id, n);
        P->odd_n = n;
    }
    if (m == SW_NONE) P->sw_odd = 1;
    return m;
}

// Socket k's device answers nothing AirWriter knows, or no longer: the page's row for it follows.
static void port_unrecognized_sync(int k, const port_in_t *in)
{
    psock_t *p = &s_ps[k];
    if (in->answering) p->sw_odd = 0;       // another printer has the port since
    int on = port_unrecognized(in) || p->sw_odd;
    if (on == p->unrecognized) return;
    p->unrecognized = on;
    printers_port_unrecognized(k, on);
    if (on) ESP_LOGI(TAG, "unrecognized printer%s: no answer AirWriter knows", port_on_tag(k));
}

// W-1179: one visit of the port task to printer socket k (port_visit, below), with the socket
// selected under the job lock before anything is asked; 1 when a question may follow at once.
static int port_visit(int k)
{
    static const uint8_t ctrl_x = 0x18;     // ImageWriter II: cancel current line
    psock_t *p = &s_ps[k];
    int again = 0;
    port_mode_t mode = printers_port_mode(k);
    pr_family_t mode_fam = port_fam_of_mode(mode);
    port_fam_sync(k, mode_fam, 0);
    if (p->fam != mode_fam) return again;   // a job has the port: after it

    // The socket's link follows its record (the kind may have changed), and a StyleWriter the
    // person named is asked what it is. Both need the printer to themselves.
    if ((p->link_check || p->confirm_sw || p->screen_check) && xSemaphoreTake(s_job_lock, 0) == pdTRUE) {
        printer_sock_select(k);
        if (p->link_check) {
            p->link_check = 0;
            port_link_record();
        }
        if (p->screen_check) {
            p->screen_check = 0;
            if (port_line_speaks(p)) port_screen_follow(k);   // an ImageWriter's; a StyleWriter job reads its own
        }
        if (p->confirm_sw) {
            p->confirm_sw = 0;
            sw_confirm();
        }
        xSemaphoreGive(s_job_lock);
        return again;
    }

    uint32_t now = uptime_ms();
    int line_ready = p->hsko == 1;
    // What the list holds (W-1116) sets the order of the questions, read in one pass; the
    // current port record's kind (mode) is the policy's.
    int sw_listed, iw1_listed, sw1_listed;
    printers_port_listed(&sw_listed, &iw1_listed, &sw1_listed);
    // Boot: after the quiet power-on, a port with no line up is asked the plain question
    // (a StyleWriter may never raise it). A StyleWriter the board already knows is asked
    // at once, the original with the full sequence: it answers nothing else until reset,
    // and only an answer tells it from an empty port. Any other StyleWriter record gets the
    // full sequence once its plain question gets nothing (port_policy.h, rule 6): a 2500
    // left with a page cut short by a restart answers nothing until it is reset.
    if (!p->boot_looked && (mode == PORT_STYLEWRITER || printer_state_view().state != PS_BOOTING)) {
        p->boot_looked = 1;
        // A StyleWriter record anywhere in the list is owed the full sequence at start-up
        // (W-1116: keyed on the list, not the oldest record); a StyleWriter on the port is
        // primed for the plain question; an empty or ImageWriter port with the line down is
        // looked at.
        if (sw_listed || sw1_listed) p->full_due = 1;
        if (mode == PORT_STYLEWRITER) p->last_plain_ms = port_plain_due(now);
        else if (!line_ready) p->look = 1;
    }
    // The line came up after a second or more down (or was first seen), 2 s ago (W-1064).
    // A line-up edge reaches the policy even while a StyleWriter answers (R11): the status
    // its edge asks at once finds an ImageWriter put in its place in about 1.5 s.
    uint32_t look_gen = p->look_gen, ribbon_gen = p->ribbon_gen;
    int line_up = p->ribbon_want && (int32_t)(xTaskGetTickCount() - p->ribbon_due) >= 0;
    // Something else: the board's own look asks nothing of AirWriter's own (the policy gates
    // it), but the person's Look for Printers asks once.
    if (mode == PORT_UNKNOWN_SAID && !p->look_person) p->look = 0;
    int look = p->look, look_person = p->look_person;

    port_in_t in = {
        .kind = mode == PORT_NONE ? -1 : mode == PORT_IMAGEWRITER ? PR_KIND_IMAGEWRITER
              : mode == PORT_STYLEWRITER ? PR_KIND_STYLEWRITER
              : mode == PORT_QDLASER ? PR_KIND_QDLASER : PR_KIND_UNKNOWN,
        .iw1_listed = iw1_listed, .sw_listed = sw_listed, .sw1_listed = sw1_listed,
        .said_other = mode == PORT_UNKNOWN_SAID, .line_ready = line_ready,
        // A second, as printer_line_changed's line-up has it: a printer's own busy blip, or the
        // one the CR after ESC ? gives it, is not the device going.
        .line_gone = p->hsko == 0 && xTaskGetTickCount() - p->line_low_at >= pdMS_TO_TICKS(1000),
        .line_named = p->iw_named || p->link.dirty, .silent = p->silent,
        // R20: a line ESC ? has not named since it came up (a lost answer) is asked again
        // every 5 s, whatever printer the socket's record is: after a restart that is the
        // oldest record on it, which may be another family's (board 1, 2026-11-20, W-1175; the
        // policy leaves out an Unknown printer record). Not on a Something else socket, nor for
        // an original ImageWriter record, whose silence is its answer; not on a dirty link,
        // where the idle ESC ? waits for a job's resync (R17), and not before the line-up's own
        // question has run (p->ribbon_want holds through the 2 s settle), so the re-ask never
        // sends ESC ? inside the settle, nor ahead of a StyleWriter-first port's plain question.
        .iw_unnamed = mode != PORT_UNKNOWN_SAID && !p->iw_named && !p->link.dirty &&
                      !p->ribbon_want && printers_port_model(k) != PR_MODEL_IW1,
        .want_kick = (mode == PORT_IMAGEWRITER || mode == PORT_NONE) && printer_state_want_kick(k),
        .heard = printers_port_heard(k), .now_ms = now,
        .line_up_edge = line_up, .look = look, .look_person = look && look_person,
        .answering = p->answering, .last_plain_ms = p->last_plain_ms,
        .last_status_ms = p->last_status_ms, .plain_asked = p->plain_asked,
        .plain_unanswered = p->plain_unanswered, .event_plain = p->event_plain,
        .full_due = p->full_due, .confirm = p->confirm,
        // W-1102: a clock on HSKi, and the printer's BREAK since the last look. Not taken
        // while anything prints: a job's or the test page's session waits for that BREAK.
        .clocked = p->clocked, .qd_break = p->clocked && !s_printing && qd_break_of(k),
        .last_qd_ms = p->last_qd_ms, .qd_asked = p->qd_asked,
    };
    if (p->line_drops != p->drops) {         // a new busy spell gets a fresh plain question
        p->drops = p->line_drops;
        port_line_down(&in);
        p->plain_asked = in.plain_asked;
        p->plain_unanswered = in.plain_unanswered;
        in.confirm = p->confirm = PA_NONE;   // the printer sighted once is gone
    }
    port_tick(&in);
    p->answering = in.answering;
    p->silent = in.silent;
    port_unrecognized_sync(k, &in);
    port_act_t act = port_policy(&in);
    if (act == PA_NONE) return again;
    if (xSemaphoreTake(s_job_lock, 0) != pdTRUE) {
        // A job has the port: the sighting is stale by its end. Only when one really does
        // (a job, test page or cleaning is printing): a quick take and give -- a Mac's
        // stream answered busy for the sighting itself (lt_print_begin), the list's screen
        // follow -- must not make the port task forget it, or the Mac's next try slips
        // through before the repeat (task 6 round 3).
        if (real_job_on()) p->confirm = PA_NONE;
        return again;
    }
    printer_sock_select(k);                 // W-1179: what follows asks this socket's printer

    // What the question got, for port_after: the family that answered and whether it was the
    // record's own printer. Its books are written back before anything that follows up an
    // answer, which sets answering from what it then finds.
    int heard = PR_HEARD_NONE, mine = 0;
    // The seen call's result (printers_port_seen / _sw): the record id the answer belongs
    // to, PR_SEEN_AGAIN for the first of the two answers that change the list (a new
    // model, or one that replaces Something else or drops an Unknown record, R16), or -1
    // for no seen call. `mine` is whether it named a record; a first sighting is repeated.
    int seen = -1;
    sw_model_t plain = SW_NONE;             // the model the plain question or the full sequence named
    if (act == PA_PLAIN || act == PA_FULL || act == PA_STATUS) p->sw_odd = 0;   // asked again below
    switch (act) {
    case PA_ESCQ: {
        int answered = ribbon_check(0);     // printers_port_seen: the record, or the notice
        seen = p->seen_again;                // ribbon_ask kept its result
        // The record on the port may be another family's now (an ImageWriter put in a
        // StyleWriter's place): the flip is made here, under the lock, so the panel and the
        // phone go Ready in this iteration (printers_changed's own sync cannot take the
        // job lock the port task holds).
        port_fam_sync(k, printers_port_family(k), 1);
        heard = answered ? PR_HEARD_IMAGEWRITER : PR_HEARD_NONE;
        mine = seen > 0;
        again = !answered;                  // the plain question may follow at once
        break;
    }
    case PA_PLAIN:
    case PA_FULL:
        // The full sequence only at start-up or after the person's look found nothing on a
        // StyleWriter record's port (port_policy.h): the original, or a printer left silent
        // by a page cut short, answers once reset.
        plain = act == PA_FULL ? stylewriter_ask_full() : stylewriter_ask_plain();
        if (plain != SW_NONE) {
            seen = printers_port_seen_sw(k, plain);   // makes/finds the record, or PR_SEEN_AGAIN
            port_fam_sync(k, printers_port_family(k), 1);
            heard = PR_HEARD_STYLEWRITER;
            mine = seen > 0;
        }
        break;
    case PA_STATUS:
        break;                              // asked below, with its state
    case PA_KICK: {
        stylewriter_link(0);             // CTRL-X is the ImageWriter's: at its link, as ESC ? is
        esp_err_t err = serial_out_send_unflowed(&ctrl_x, 1);
        stylewriter_link_record();
        printer_state_kicked(k);
        ESP_LOGI(TAG, "printer busy while idle%s; sent CTRL-X (%s)", port_on_tag(k), esp_err_to_name(err));
        break;
    }
    case PA_QDID: {                 // W-1102: a clocked port: who is there
        uint8_t engine = 0;
        if (qdlaser_identity(p->clock_hz, &engine) == QD_OK) {
            seen = printers_port_seen_qd(k, engine);  // makes/finds the record, or PR_SEEN_AGAIN
            port_fam_sync(k, printers_port_family(k), 1);
            heard = PR_HEARD_QDLASER;
            mine = seen > 0;
            const char *who = qd_engine_name(engine);
            ESP_LOGI(TAG, "%s: QuickDraw LaserWriter identity %02x (%s)",
                     AW_BOARD_2026_11 ? port_tag(k) : "port", engine, who ? who : "a Japanese model");
        }
        break;
    }
    case PA_QDSTATUS:               // asked below, with its state
    case PA_NONE:
        break;
    }

    // W-1102: the record's 300, asked its state; a status that gets nothing makes the
    // identity due at once (port_after).
    qd_state_t qst = QDS_OFFLINE;
    qd_raw_t qraw = { 0 };
    int qd_rc = QD_E_OFFLINE;
    if (act == PA_QDSTATUS) {
        qd_model_t qm = printers_port_qd_model(k);
        uint32_t t0 = uptime_ms();
        qd_link_stats(NULL, 1);             // this status's alone
        if (qm != QD_NONE) s_qd_model = qm;
        if (qm != QD_NONE) qd_rc = qdlaser_status(p->clock_hz, qm, &qst, &qraw);
        if (qd_rc == QD_OK) {
            heard = PR_HEARD_QDLASER;
            mine = 1;
        } else if (qm != QD_NONE) {
            // Where a status with the clock still there went quiet, for the bench.
            qd_link_stats_t ls;
            qd_link_stats(&ls, 0);
            if (qraw.miss)
                ESP_LOGW(TAG, "%s: no answer to %02x %02x (%u ms; link why %u, "
                         "%u of %u bits in %d us, due %d us)", qd_spec(qm)->name,
                         qraw.miss >> 8, qraw.miss & 0xFF, (unsigned)(uptime_ms() - t0),
                         (unsigned)ls.fail_why, (unsigned)ls.fail_got, (unsigned)ls.fail_want,
                         (int)ls.fail_took_us, (int)ls.fail_due_us);
            else
                ESP_LOGW(TAG, "%s: status failed, %d (%u ms)", qd_spec(qm)->name, qd_rc,
                         (unsigned)(uptime_ms() - t0));
        }
    }

    sw_model_t m = printers_port_sw_model(k);
    sw_state_t st = SWS_OFFLINE;
    int status_rc = SW_E_SILENT, sw_swap = 0;
    if (act == PA_STATUS && m != SW_NONE) {   // (SW_NONE: the record changed under us)
        status_rc = stylewriter_status(m, &st);
        if (status_rc == SW_OK) {
            heard = PR_HEARD_STYLEWRITER;
            mine = 1;
        }
        // Also ask who is there (the plain question asks `?`, and `p` after `CS` as a look
        // does): a different StyleWriter put in its place shows within one check (W-1116).
        sw_model_t m2 = stylewriter_ask_plain();
        if (m2 != SW_NONE && m2 != m) {
            seen = printers_port_seen_sw(k, m2);      // makes/finds its record, or PR_SEEN_AGAIN
            heard = PR_HEARD_STYLEWRITER;
            mine = seen > 0;
            sw_swap = seen > 0;
            // Its record is current: the flip, if any, here under the lock. A first
            // sighting changes nothing yet (the plain question repeats it, below), so the
            // mode stays and the status just read is not written into another record.
            if (sw_swap) port_fam_sync(k, printers_port_family(k), 1);
        }
        // One that answered `?` but not `1` and `2` reads as its status says, not
        // answering: the stop's look (the plain question, then ESC ?) finds it again.
    }
    in.now_ms = uptime_ms();
    port_after(&in, act, heard, mine);
    // Answered, or a StyleWriter's stop to look at; a look asked for during the act stays.
    if (in.look != look && (in.look || p->look_gen == look_gen)) p->look = in.look;
    if (look_person && !in.look_person) p->look_person = 0;
    // ESC ? and the status end a line-up not yet due as well, as they always did; a line-up
    // edge during the act (the line down a second or more inside it) is still owed.
    if (((line_up && !in.line_up_edge) || act == PA_ESCQ || act == PA_STATUS) &&
        p->ribbon_gen == ribbon_gen) p->ribbon_want = 0;
    p->answering = in.answering;
    p->last_plain_ms = in.last_plain_ms;
    p->last_status_ms = in.last_status_ms;
    p->plain_asked = in.plain_asked;
    p->plain_unanswered = in.plain_unanswered;
    p->event_plain = in.event_plain;
    p->full_due = in.full_due;
    p->silent = in.silent;
    port_unrecognized_sync(k, &in);
    p->last_qd_ms = in.last_qd_ms;
    p->qd_asked = in.qd_asked;
    // A first sighting (PR_SEEN_AGAIN: the answer would change the list, R16): the same
    // question again at once, and the same answer twice makes the change (`confirm`).
    // A status check's sighting is confirmed by the plain question, which names the model
    // whatever record is current (the status needs a StyleWriter record's model); so is the
    // full sequence's, as the printer it just reset answers the plain question, and a
    // second reset a second after the first has left a 2500 dark (board 1, 2026-11-02).
    p->confirm = seen != PR_SEEN_AGAIN ? PA_NONE
                   : act == PA_STATUS || act == PA_FULL ? PA_PLAIN : act;

    if ((act == PA_PLAIN || act == PA_FULL) && mine) {
        if (act == PA_FULL) p->sw_asleep = 0;      // the reset woke it: it stays awake now
        sw_online(plain);
        if (p->look_gen == look_gen) p->look = 0;   // its cartridge and state were just read
        // The deepest the port task goes: the plain question, the record, the cartridge
        // (which saves the ribbon) and the status.
        ESP_LOGI(TAG, "port task: %u bytes of stack to spare",
                 (unsigned)uxTaskGetStackHighWaterMark(NULL));
    } else if (act == PA_PLAIN && p->fam == PR_FAM_STYLEWRITER) {
        // A StyleWriter record whose printer did not answer as it: another StyleWriter there
        // is not the record's (the page and the phone show a swap), and silence is offline
        // (but the original's, sw_idle_silent).
        if (plain != SW_NONE) sw_idle_state(SWS_OFFLINE, 0);
        else sw_idle_quiet();
    } else if (act == PA_FULL && p->fam == PR_FAM_STYLEWRITER) {
        // Start-up or the person's look, and not even the full sequence got the record's
        // printer: it is offline (another StyleWriter there shows as a swap), asleep or not.
        if (plain == SW_NONE) p->sw_job_silent = 1;
        p->sw_asleep = 0;
        sw_idle_state(SWS_OFFLINE, 0);
    } else if (act == PA_STATUS && m != SW_NONE) {
        // A different StyleWriter answered the plain question: it is current now; read its
        // cartridge and state fresh. Else the current record's own status.
        if (sw_swap) sw_online(printers_port_sw_model(k));
        else if (seen != PR_SEEN_AGAIN) {       // (a first sighting of another: not this record's status)
            if (status_rc == SW_OK) sw_idle_state(st, 1);
            else sw_idle_quiet();
        }
    } else if (act == PA_QDSTATUS) {
        if (qd_rc == QD_OK) qd_idle_state(P, qst, 1, &qraw);
        else qd_idle_state(P, QDS_OFFLINE, 0, NULL);
    } else if (act == PA_QDID && mine) {
        // W-1102: the 300 on the port is its record's: its state and lights at once.
        qd_online();
        if (p->look_gen == look_gen) p->look = 0;
        ESP_LOGI(TAG, "port task: %u bytes of stack to spare",
                 (unsigned)uxTaskGetStackHighWaterMark(NULL));
    } else if (act == PA_QDID) {
        port_push(printer_state_view().state);   // nothing of ours, or another family's
    } else if (act == PA_ESCQ && mine) {
        // The ImageWriter on the port is its record's: the flip's own look is answered, and
        // the screen follows the record while the lock is held (a look asked meanwhile stays).
        if (p->look_gen == look_gen) p->look = 0;
        port_screen_follow(k);
        port_push(printer_state_view().state);
    } else if (act == PA_ESCQ || act == PA_PLAIN) {
        port_push(printer_state_view().state);   // the port's family may be another now
    }
    xSemaphoreGive(s_job_lock);
    return again;
}

// W-1179: the port task visits every socket doing the printer job, port 1 first, each with its
// own books, and asks each its own questions; jobs and questions stay one at a time.
static void kick_task(void *arg)
{
    (void)arg;
    for (int k = 0; k < PORTS_MAX; k++) {
        s_ps[k].drops = s_ps[k].line_drops;
        s_ps[k].last_plain_ms = uptime_ms();    // the first cadence question is 5 s from now
    }
    int again = 0;
    for (;;) {
        if (!again) vTaskDelay(pdMS_TO_TICKS(500));
        again = 0;
        swa_rename_apply();                  // W-1193: a Mac's rename, left for a task that may write flash
        sock_jobs_tick();                    // W-1179: each socket's job, between questions
        for (int k = 0; k < ports_count(); k++)
            if (sock_prints(k)) again |= port_visit(k);
    }
}

// A person did something; wake the panel. From the IPP and test-button paths.
static void on_activity(void)
{
    printer_state_post(PS_EV_ACTIVITY);
}

// The page's stop: a second tap. Asked every 32 rows, so it also notes how
// low the internal heap goes while the page holds its parts.
static size_t s_tp_heap_low;
static size_t s_tp_bytes;

static int test_page_stop(void *ctx)
{
    (void)ctx;
    size_t f = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    if (f < s_tp_heap_low) s_tp_heap_low = f;
    // A failed write (a cancel, a stall) drops the rest; no point making it.
    return s_test_cancel || s_printer_failed;
}

static void test_page_out(void *ctx, const uint8_t *buf, size_t n)
{
    s_tp_bytes += n;
    printer_out(ctx, buf, n);
}

// W-1140: every printer's test page is the same page (testpage.h), drawn on the board as rows
// and given to the stage a phone's page goes to. What it prints about its record and the board:
// the record's name, screen and dot gain (the board's own, for a record with none), the
// firmware and its address, and where the settings page is.
typedef struct { char name[PR_NAME_MAX], board[112], settings[96]; } tp_text_t;

static tp_info_t tp_details(int id, tp_text_t *x)
{
    char screen[sizeof s_set.dither];
    int gain = s_set.gain;
    ht_algo_t algo;
    if (printers_record_screen(id, screen, sizeof screen, &gain))
        snprintf(screen, sizeof screen, "%s", s_set.dither);
    if (ht_algo_from_name(screen, &algo)) algo = HT_ATKINSON;
    x->name[0] = '\0';
    printers_describe(id, x->name, sizeof x->name, NULL, 0, NULL, 0);
    int has_ip = s_ip[0] && strcmp(s_ip, "0.0.0.0");
    if (has_ip) snprintf(x->board, sizeof x->board, "%s at %s", esp_app_get_description()->version, s_ip);
    else        snprintf(x->board, sizeof x->board, "%s, no IP yet", esp_app_get_description()->version);
    // The settings page's address: its host name, or in setup mode the board's own on its network.
    if (s_ap_mode) snprintf(x->settings, sizeof x->settings, "http://%s, join AirWriter-%s", s_ip, s_suffix);
    else           snprintf(x->settings, sizeof x->settings, "http://%s.local", s_set.hostname);
    return (tp_info_t){ .printer = x->name, .board = x->board, .settings = x->settings, .gain = gain,
                        .screen = algo };
}

static void test_page_task(void *arg)
{
    int id = (int)(intptr_t)arg;    // W-1116: the page's own ImageWriter record
    stylewriter_link(0);            // the ImageWriter's page goes at its link, from the first byte
    s_stream_crc = 0;
    s_printer_failed = 0;
    iw_link_job_start(&P->link);
    led_grid_set_source(LG_SRC_AIRPRINT);
    line_source();                  // the port's own line, not the box's
    printer_state_post(PS_EV_JOB_START);
    // As a job does: the page prints for the ribbon that is in now. The wait
    // for a printer that is not ready ends on a second tap; an AirPrint
    // job's cancel, or a drop, left set by the last one, must not end it.
    s_job_cancelled = 0;
    s_job_dropped = 0;
    // W-1116: the wait and the gate are a job's (job_gate_wait): its own record's printer, its
    // own ESC ? and plain questions, one stall limit. The page -- ImageWriter commands -- goes
    // only on GO: never to another model or a StyleWriter that answered meanwhile, and not at
    // all when nothing answered by the deadline or a second tap stopped the wait.
    pr_gate_t g = job_gate_wait(id);
    if (g != PR_GATE_GO) {
        ESP_LOGW(TAG, "test page for printer %d stopped: %s", id,
                 g == PR_GATE_OTHER ? "another printer was connected on the printer port"
                 : s_test_cancel    ? "cancelled" : "its printer never answered");
        s_printer_failed = 1;       // tp_page stops before its first byte (test_page_stop)
    }

    // W-1140: the page every printer prints, for the ribbon that is in and its own record's
    // screen and gain (W-1116), through the strips a phone's page goes through. The top margin
    // setting moves it as it moves a phone's page, but drops no more than the sheet's blank first
    // inch, so the letterhead is never cut.
    int pm = printers_record_model(id);
    tp_text_t x;
    tp_info_t info = tp_details(id, &x);
    tp_geom_t geom;
    tp_iw_geom(pm == PR_MODEL_NONE ? "ImageWriter II" : pr_model_name(pm),
               pr_icon(PR_KIND_IMAGEWRITER, pm, NULL),
               // an original ImageWriter never says its ribbon: its page is the unknown ribbon's
               pm == PR_MODEL_IW1 ? IW_RIBBON_UNKNOWN : (iw_ribbon_t)P->ribbon, &geom);
    info.geom = &geom;
    info.stop = test_page_stop;
    iw_stage_t ist;
    iw_stage_init(&ist, test_page_out, NULL, geom.colour, s_set.top_margin < -144 ? -144 : s_set.top_margin,
                  printers_record_dark(id));
    rip_stage_t st;
    iw_stage(&ist, &st);
    size_t heap0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    s_tp_heap_low = heap0;
    s_tp_bytes = 0;
    int rc = tp_page(&info, &st);
    iw_stage_free(&ist);
    if (rc == TP_NOMEM || rc == TP_STAGE) s_printer_failed = 1;
    ESP_LOGI(TAG, "test page: %s, %u bytes, crc32 %08x; internal heap %u KB free, "
                  "%u KB at its lowest; %u bytes of stack to spare",
             rc == TP_DONE ? "sent" : rc == TP_STOPPED ? "stopped" : "not drawn",
             (unsigned)s_tp_bytes, (unsigned)s_stream_crc, (unsigned)(heap0 / 1024),
             (unsigned)(s_tp_heap_low / 1024), (unsigned)uxTaskGetStackHighWaterMark(NULL));

    // As job_finished does: the last byte has to clear before the page counts
    // as printed, a cancel stops that wait, and a tail that did not go out is
    // purged so it cannot print ahead of the next job, which then resyncs.
    esp_err_t flushed = s_printer_failed ? ESP_FAIL
                                         : serial_out_flush(CONFIG_AIRWRITER_STALL_ABORT * 1000u);
    if (flushed != ESP_OK) serial_out_purge();
    iw_link_job_end(&P->link, flushed == ESP_OK);

    // The cancel is cleared with the page: ribbon_check's wait reads it for
    // every job, and a stale one would skip asking the ribbon.
    portENTER_CRITICAL(&s_tap_mux);
    s_test_running = 0;
    int cancelled = s_test_cancel;
    s_test_cancel = 0;
    portEXIT_CRITICAL(&s_tap_mux);
    // A cancel that came too late to cut anything is a page that printed.
    printer_state_post(flushed == ESP_OK ? PS_EV_JOB_DONE
                       : cancelled ? PS_EV_JOB_CANCELLED : PS_EV_JOB_FAILED);
    stats_port(pm, flushed == ESP_OK, flushed == ESP_OK ? STATS_DONE : cancelled ? STATS_CANCELED
                                                                             : STATS_FAILED,
               STATS_WHY_OFFLINE);        // W-1161: its printer never answered, or stopped taking it
    stylewriter_link_record();
    s_printing = 0;
    job_touch();
    line_source();
    xSemaphoreGive(s_job_lock);
    vTaskDelete(NULL);
}

// Starts the test page; s_job_lock is held, and the page's task gives it
// back. Only ever spawns the real work: the caller is normally the test
// button's poll task, which has to stay free to keep timing the button.
static void test_page_locked(int id)
{
    jobs_open(id, "Test page", "");
    s_printing = 1;
    job_touch();
    serial_out_set_abort(0);
    portENTER_CRITICAL(&s_tap_mux);
    s_test_running = 1;
    s_test_cancel = 0;
    portEXIT_CRITICAL(&s_tap_mux);
    if (xTaskCreate(test_page_task, "test_page", 6144, (void *)(intptr_t)id, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "test page: could not create task");
        jobs_ended(0, STATS_FAILED, STATS_WHY_ERROR);
        portENTER_CRITICAL(&s_tap_mux);
        s_test_running = 0;
        portEXIT_CRITICAL(&s_tap_mux);
        s_printing = 0;
        job_touch();
        xSemaphoreGive(s_job_lock);
    }
}

// W-1088: a LaserWriter's test page (laser_test_page, W-1140: the page every
// printer prints, as PostScript), on its own task: the printer takes its time. s_job_lock is held; the task gives it back.
// W-1090: an AppleTalk ImageWriter's too (laser_iw_test_page): the ImageWriter's page for the
// ribbon its card says is in, at the box's top margin as the port's page is.
static volatile int s_ps_test_running;
static volatile int s_ps_test_stopped;  // the test button stopped it, for its count (W-1161)

static void ps_test_task(void *arg)
{
    int id = (int)(intptr_t)arg;
    tp_text_t x;
    tp_info_t info = tp_details(id, &x);
    int printed;
    if (printers_test_kind(id) == PR_TEST_AT_IMAGEWRITER) {
        int rb = laser_iw_ribbon(id);
        tp_geom_t geom;
        tp_iw_geom("ImageWriter II", pr_icon(PR_KIND_AT_IMAGEWRITER, PR_MODEL_NONE, NULL),
                   rb < 0 ? IW_RIBBON_UNKNOWN : rb ? IW_RIBBON_COLOUR : IW_RIBBON_BLACK, &geom);
        info.geom = &geom;
        printed = laser_iw_test_page(id, &info, s_set.top_margin < -144 ? -144 : s_set.top_margin);
    } else {
        // Its AirPrint icon, by the product and version it answered with.
        lw_info_t lw = { 0 };
        printers_describe(id, NULL, 0, lw.product, sizeof lw.product, lw.version, sizeof lw.version);
        printed = laser_test_page(id, &info, pr_icon(PR_KIND_LASERWRITER, PR_MODEL_NONE, &lw));
    }
    ESP_LOGI(TAG, "test page to printer %d: %s; %u bytes of stack to spare", id,
             printed ? "printed" : "not printed", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    printer_state_post(printed ? PS_EV_JOB_DONE : PS_EV_JOB_FAILED);
    stats_laser(id, printed, printed ? STATS_DONE : s_ps_test_stopped ? STATS_CANCELED : STATS_FAILED, 0);
    s_ps_test_running = 0;
    s_printing = 0;
    s_laser_owns = 0;
    job_touch();
    line_source();
    xSemaphoreGive(s_job_lock);
    vTaskDelete(NULL);
}

static void ps_test_locked(int id)
{
    s_job_error[0] = '\0';
    strncpy(s_last_job, "Test page", sizeof s_last_job - 1);
    jobs_open(id, "Test page", "");
    s_printing = 1;
    s_laser_owns = 1;
    s_laser_line_id = id;
    s_job_rec = 0;                      // not a port record's job
    s_job_unheard = 0;
    s_ps_test_stopped = 0;
    s_ps_test_running = 1;
    job_touch();
    led_grid_set_source(LG_SRC_AIRPRINT);
    line_source();
    printer_state_post(PS_EV_JOB_START);
    if (xTaskCreate(ps_test_task, "ps_test", 6144, (void *)(intptr_t)id, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "test page: could not create task");
        jobs_ended(0, STATS_FAILED, STATS_WHY_ERROR);
        printer_state_post(PS_EV_JOB_FAILED);
        s_ps_test_running = 0;
        s_printing = 0;
        s_laser_owns = 0;
        job_touch();
        line_source();
        xSemaphoreGive(s_job_lock);
    }
}

// W-1103: a StyleWriter's test page is fed to a session as it is made (stylewriter_test_page).
// It never hears the ImageWriter's stream. Its own task, as the ImageWriter's page has, so that
// the button's poll task and the settings page are answered at once; the task's stack is
// internal, as the cartridge it reads may be saved to flash. The second tap of the button is the
// cancel (sw_cancelled), which the session reads between steps: a block in flight finishes.

static void sw_test_task(void *arg)
{
    int id = (int)(intptr_t)arg;    // W-1116: the page's own StyleWriter record, not the port's
    sw_model_t m = pr_model_to_sw(printers_record_model(id));
    tp_text_t x;
    tp_info_t info = tp_details(id, &x);
    int rc = stylewriter_test_page(m, &info);
    P->sw_was_answering = 0;
    if (rc == SW_OK) printers_port_answered(SK, PR_HEARD_STYLEWRITER);
    ESP_LOGI(TAG, "StyleWriter test page: %s (%d); %u bytes of stack to spare",
             rc == SW_OK ? "printed" : rc == SW_E_CANCEL ? "cancelled" : "not printed", rc,
             (unsigned)uxTaskGetStackHighWaterMark(NULL));

    // As the ImageWriter's page ends: the cancel is cleared with the page under the tap's own
    // lock, so a tap that lands as it finishes cannot cancel the next job.
    portENTER_CRITICAL(&s_tap_mux);
    s_test_running = 0;
    s_sw_test_running = 0;
    int cancelled = s_test_cancel;
    s_test_cancel = 0;
    portEXIT_CRITICAL(&s_tap_mux);
    printer_state_post(rc == SW_OK ? PS_EV_JOB_DONE : cancelled ? PS_EV_JOB_CANCELLED : PS_EV_JOB_FAILED);
    stats_port(printers_record_model(id), rc == SW_OK,
               rc == SW_OK ? STATS_DONE : cancelled ? STATS_CANCELED : STATS_FAILED, port_why(P, 0));
    // The session spoke to the printer and may have reset it: `1` and `2` are due in 10 s, not now.
    P->last_status_ms = uptime_ms();
    s_printing = 0;
    job_touch();
    line_source();
    xSemaphoreGive(s_job_lock);
    vTaskDelete(NULL);
}

// s_job_lock is held; the page's task gives it back. `id` is the page's StyleWriter record.
static void sw_test_locked(int id)
{
    P->sw_job_silent = 0;                // a new session: what it finds is the state
    P->sw_was_answering = P->answering;
    s_job_error[0] = '\0';
    strncpy(s_last_job, "Test page", sizeof s_last_job - 1);
    jobs_open(id, "Test page", "");
    s_job_unheard = job_unheard_at(SK);
    s_printing = 1;
    job_touch();
    led_grid_set_source(LG_SRC_AIRPRINT);
    line_source();
    job_start_post(SK);
    portENTER_CRITICAL(&s_tap_mux);
    s_test_running = 1;
    s_sw_test_running = 1;
    s_test_cancel = 0;
    portEXIT_CRITICAL(&s_tap_mux);
    if (xTaskCreate(sw_test_task, "sw_test", 6144, (void *)(intptr_t)id, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "test page: could not create task");
        jobs_ended(0, STATS_FAILED, STATS_WHY_ERROR);
        portENTER_CRITICAL(&s_tap_mux);
        s_test_running = 0;
        s_sw_test_running = 0;
        portEXIT_CRITICAL(&s_tap_mux);
        printer_state_post(PS_EV_JOB_FAILED);
        s_printing = 0;
        job_touch();
        line_source();
        xSemaphoreGive(s_job_lock);
    }
}

// W-1102: a Personal LaserWriter 300's test page is drawn at 300 dpi (qd_testpage.h) and
// loaded into the printer as it is made (qdlaser_test_page): one session,
// on its own task as the StyleWriter's is, so that the button's poll task and the settings page
// are answered at once. The second tap of the button is the cancel (sw_cancelled), read between
// the session's steps.
static void qd_test_task(void *arg)
{
    int id = (int)(intptr_t)arg;
    qd_model_t m = pr_model_to_qd(printers_record_model(id));
    if (m != QD_NONE) s_qd_model = m;
    tp_text_t x;
    tp_info_t info = tp_details(id, &x);
    int hz = 0;
    qd_link_stats(NULL, 1);
    int rc = serial_out_clock(&hz) ? qdlaser_test_page(hz, m, &info) : QD_E_OFFLINE;
    if (rc == QD_OK) printers_port_answered(SK, PR_HEARD_QDLASER);
    qd_link_stats_t ls;
    qd_link_stats(&ls, 0);
    ESP_LOGI(TAG, "%s test page: %s (%d); link %u chunks, %u bad bits, %u stalls, "
             "%u unchecked, ends at most %d us late; last failure %u, %u of %u bits in %d us, "
             "due %d us; %u bytes of stack to spare", qd_spec(m) ? qd_spec(m)->name : "?",
             rc == QD_OK ? "printed" : rc == QD_E_CANCEL ? "cancelled" : "not printed", rc,
             (unsigned)ls.chunks, (unsigned)ls.bad_bits, (unsigned)ls.stalls, (unsigned)ls.unchecked,
             (int)ls.worst_end_us, (unsigned)ls.fail_why, (unsigned)ls.fail_got,
             (unsigned)ls.fail_want, (int)ls.fail_took_us, (int)ls.fail_due_us,
             (unsigned)uxTaskGetStackHighWaterMark(NULL));

    portENTER_CRITICAL(&s_tap_mux);
    s_test_running = 0;
    s_sw_test_running = 0;
    int cancelled = s_test_cancel;
    s_test_cancel = 0;
    portEXIT_CRITICAL(&s_tap_mux);
    s_last_pages = rc == QD_OK;         // the page's count, not the job's before it
    printer_state_post(rc == QD_OK ? PS_EV_JOB_DONE : cancelled ? PS_EV_JOB_CANCELLED : PS_EV_JOB_FAILED);
    stats_port(printers_record_model(id), rc == QD_OK,
               rc == QD_OK ? STATS_DONE : cancelled ? STATS_CANCELED : STATS_FAILED, port_why(P, 0));
    P->last_qd_ms = uptime_ms();         // its status was just in the page: the next in 3 s
    s_printing = 0;
    job_touch();
    line_source();
    xSemaphoreGive(s_job_lock);
    vTaskDelete(NULL);
}

// s_job_lock is held; the page's task gives it back. `id` is the page's 300 record.
static void qd_test_locked(int id)
{
    s_job_error[0] = '\0';
    strncpy(s_last_job, "Test page", sizeof s_last_job - 1);
    jobs_open(id, "Test page", "");
    s_last_pages = 0;
    s_job_unheard = job_unheard_at(SK);
    s_printing = 1;
    job_touch();
    led_grid_set_source(LG_SRC_AIRPRINT);
    line_source();
    job_start_post(SK);
    portENTER_CRITICAL(&s_tap_mux);
    s_test_running = 1;
    s_sw_test_running = 1;              // a session: the button's cancel never aborts a write
    s_test_cancel = 0;
    portEXIT_CRITICAL(&s_tap_mux);
    if (xTaskCreate(qd_test_task, "qd_test", 6144, (void *)(intptr_t)id, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "test page: could not create task");
        jobs_ended(0, STATS_FAILED, STATS_WHY_ERROR);
        portENTER_CRITICAL(&s_tap_mux);
        s_test_running = 0;
        s_sw_test_running = 0;
        portEXIT_CRITICAL(&s_tap_mux);
        printer_state_post(PS_EV_JOB_FAILED);
        s_printing = 0;
        job_touch();
        line_source();
        xSemaphoreGive(s_job_lock);
    }
}

// The test page for whichever printer gets it (printers_test_target): the
// port's ImageWriter's, a LaserWriter's, the port's StyleWriter's or its 300's. s_job_lock is held.
static void test_page_to(int id, int port)
{
    // W-1116: a port record's page takes its family from that record, as a job does
    // (doc_begin); a LaserWriter's leaves the port's family as the port's record says. W-1179:
    // a port record's page goes to its socket.
    // W-1186: a LaserWriter's with no printer socket (both do LocalTalk) leaves the sockets be.
    if (port) job_sock_take(id);
    if (port || sock_prints(SK))
        port_fam_sync(SK, port ? printers_record_family(id) : printers_port_family(SK), 1);
    switch (printers_test_kind(id)) {
    case PR_TEST_STYLEWRITER: sw_test_locked(id); break;
    case PR_TEST_QDLASER:     qd_test_locked(id); break;
    default:
        if (port) test_page_locked(id);
        else ps_test_locked(id);
        break;
    }
}

// W-1116: a test page for a port record that is not the one on the port -- another port
// record's printer is (printers_port_absent), or a Something else record is listed, where
// nothing asks the port and the page would hold the job lock to the stall limit -- is
// refused, and the page's Print Test Page answers 409 "Connect <name> to the printer port
// first." (web_test_page builds the sentence). Only the page can name such a record: the
// button's target (pr_test_target) is the printer on the port, a ready shared
// printer, or the port's record for the cable test, and never a port record while a
// Something else record is listed. 0 for the one on the port, a quiet port, or an AppleTalk
// printer.
static int port_page_refused(int id, int port)
{
    if (!port) return 0;
    int k = printers_record_sock(id);           // W-1179: its own socket's
    if (ports_either() && !sock_prints(k)) {    // W-1186: LocalTalk is on its socket now
        ESP_LOGW(TAG, "test page for printer %d refused: %s does LocalTalk", id, port_tag(k));
        return 1;
    }
    if (printers_port_mode(k) == PORT_UNKNOWN_SAID) {
        ESP_LOGW(TAG, "test page for printer %d refused: %s is set to Something else", id, port_tag(k));
        return 1;
    }
    if (!printers_port_absent(id)) return 0;
    ESP_LOGW(TAG, "test page for printer %d refused: another printer is on %s", id, port_tag(k));
    return 1;
}

// W-1055: the cable test, from the button or the web page, under the job lock
// (it borrows the printer port's pins). The panel shows the answer, and with
// no TashTalk to run the test, says that instead of blaming the cable (W-1063).
// W-1179: a cable test's own frames, from one of AirWriter's ports to the other, are not a
// network heard (sock_detect).
static volatile uint32_t s_ct_seq;       // odd while a test runs
static volatile uint32_t s_ct_frames[PORTS_MAX];   // localtalk_frames() as the last test ended

#if CONFIG_AIRWRITER_PIC_CLK_PIN >= 0
// W-1185: the test's frames go out of the LocalTalk socket, and a printer with power there
// would print them as junk. Its sense holds a printer then, but so does a test cable's: the
// printer socket's transmitter idles at mark at the cable's other end. The cable shows itself
// by carrying the LocalTalk socket's handshake across to the printer socket's, four times
// over; toggling it sends nothing a printer reads as data. A clock on the printer socket (a
// QuickDraw LaserWriter) is no test cable, and would follow by chance one time in four. Under
// the job lock. The socket the test would send into, else -1.
static int cable_into_printer(void)
{
    int k = ports_with(PORT_JOB_LOCALTALK), hz;
    const port_sock_t *pr = ports_sock(s_psock), *lt = ports_sock(k);
    if (!pr || !lt) return -1;
    uint8_t sense = ports_sense(k);
    int joined = sense == PD_SENSE_PRINTER && !serial_out_clock_of(s_psock, &hz);
    for (int n = 0; joined && n < 4; n++) joined = cable_test_hsk_follows(lt->hsko_drv, pr->hski);
    return pd_test_may_send(sense, joined) ? -1 : k;
}

// -1 once the test has run, else the socket it refused to send into (the panel shows a fail,
// as with no cable at all).
static int cable_test_locked(cable_result_t *r, int both)
{
    int k = cable_into_printer();
    if (k >= 0) {
        ESP_LOGW(TAG, "cable test: a printer with power on %s, so no test frames", port_tag(k));
        memset(r, 0, sizeof *r);
        printer_state_cable(PS_CABLE_FAIL);
        return k;
    }
    s_ct_seq++;
    cable_test_run(r, both);
    for (int i = 0; i < PORTS_MAX; i++) s_ct_frames[i] = localtalk_frames(i);
    s_ct_seq++;
    printer_state_cable(r->err == ESP_OK && !ct_verdict_tested(r->verdict) ? PS_CABLE_NO_CHIP
                        : r->err == ESP_OK && r->verdict == CT_PASS        ? PS_CABLE_PASS
                                                                           : PS_CABLE_FAIL);
    return -1;
}

static void cable_button_task(void *arg)
{
    (void)arg;
    cable_result_t r;
    cable_test_locked(&r, 0);
    xSemaphoreGive(s_job_lock);
    vTaskDelete(NULL);
}
#endif

// W-1165: a tap of the test button while something prints stops it, whatever and whoever's
// it is: a test page (W-1049), an AirPrint job to any printer (as Cancel-Job, which the
// phone or Mac reads as cancelled at the printer), a vintage Mac's job to the port's printer
// (its connection ends, as when the printer gives up), or one the relay carries to a
// LaserWriter. 1 if it stopped one. On the button's task, under nobody's lock.
static int stop_printing(const char *who)
{
    if (s_ps_test_running) {                   // W-1088: a LaserWriter's page
        ESP_LOGI(TAG, "%s: cancelling the test page", who);
        s_ps_test_stopped = 1;
        laser_job_cancel();
        return 1;
    }
    int test = 0, lt = 0, swa = 0, lws = 0;
    portENTER_CRITICAL(&s_tap_mux);
    if (s_test_running) {
        // An ImageWriter's write in progress is aborted; W-1041's resync runs before
        // the next job. A StyleWriter's session stops at its next step instead (its
        // writes are in whole blocks and never cut), and leaves the abort flag alone.
        s_test_cancel = 1;
        if (!s_sw_test_running) serial_out_set_abort(1);
        test = 1;
    } else if (s_lt_owns) {
        // A write waiting out a paused printer gives up now, and the rest is dropped.
        s_job_cancelled = 1;
        serial_out_set_abort(1);
        lt = 1;
    } else if (s_swa_owns) {
        swa = 1;
    } else if (s_lws_owns) {
        s_job_cancelled = 1;
        lws = 1;
    }
    portEXIT_CRITICAL(&s_tap_mux);
    if (test) {
        ESP_LOGI(TAG, "%s: cancelling the test page", who);
        return 1;
    }
    if (lt) {
        at_job_stop();                          // its Mac is told now, not at its next send
        ESP_LOGI(TAG, "%s: stopping the Mac's job", who);
        return 1;
    }
    if (swa) {
        // W-1193: only a flag here. The job's pump tells the Mac (its link's lock, a send) and
        // resets the printer, on its own stack.
        at_swa_stop();
        ESP_LOGI(TAG, "%s: stopping the Mac's StyleWriter job", who);
        return 1;
    }
    if (lws) {
        // W-1301: its files are still coming, or its pages are printing as a phone's do.
        if (!at_lws_stop()) {
            qdlaser_cancel();
            job_pipe_abort();
        }
        ESP_LOGI(TAG, "%s: stopping the Mac's LaserWriter job", who);
        return 1;
    }
    if (ipp_server_cancel_printing()) {
        ESP_LOGI(TAG, "%s: cancelling the AirPrint job", who);
        return 1;
    }
    if (laser_relay_stop()) {
        s_relay_stopped = 1;
        ESP_LOGI(TAG, "%s: stopping the Mac's job to the LaserWriter", who);
        return 1;
    }
    return 0;
}

// POST /api/jobs: the settings page's Cancel, for the job it shows and no later one, stops it as
// a tap of the test button does; and Clear, for the ones before it. On the page's task.
static int web_jobs_post(void *ctx, const char *body, char *err, size_t cap)
{
    (void)ctx;
    uint32_t id;
    switch (jobs_parse(body, &id)) {
    case 1:
        if (jobs_cancel(id) && stop_printing("settings page")) {
            printer_state_post(PS_EV_JOB_CANCELLED);
            return 0;
        }
        snprintf(err, cap, "That job is already ending.");
        return 409;
    case 2:
        jobs_clear();
        return 0;
    default:
        snprintf(err, cap, "cancel or clear");
        return 400;
    }
}

// A tap of the test button that has the job lock: a test page. But a cable from J2 to J4 leaves
// the printer's handshake line down, so a tap while the printer is not ready tests the cable
// instead of printing (W-1055). With no crossover plugged in that shows the fail, which is also
// the honest answer to "print a test page" with no printer ready.
static void tap_locked(void)
{
    // W-1088: the printer on the port, else the first ready shared printer, else the port's
    // record for the cable test (pr_test_target; W-1116). It never names a port record whose
    // printer is not the one on the port, so that refusal is the page's alone (web_test_page).
    int port, id = printers_test_target(&port);
    if (port) printer_sock_select(printers_record_sock(id));   // W-1179: its printer's line
#if CONFIG_AIRWRITER_PIC_CLK_PIN >= 0
    // A StyleWriter's HSKo says nothing, so a low line is no sign of a cable (W-1103), and a
    // 300's is its clock (W-1102): only an ImageWriter's line, or none known, speaks.
    if (((port && port_line_speaks(P)) || id < 0) && !serial_out_clear() && cable_possible()) {
        ESP_LOGI(TAG, "test button with the printer not ready: testing the cable");
        if (xTaskCreate(cable_button_task, "cable", 4096, NULL, 3, NULL) != pdPASS)
            xSemaphoreGive(s_job_lock);
        return;
    }
#endif
    // W-1186: a port record whose socket does LocalTalk now has no printer to print on.
    if (port && ports_either() && !sock_prints(printers_record_sock(id))) id = -1;
    if (id < 0) {
        ESP_LOGW(TAG, "test button: no printer to print the test page on");
        xSemaphoreGive(s_job_lock);
        led_grid_blip(LG_BLIP_BUSY);
        return;
    }
    test_page_to(id, port);
}

// A tap not acted on yet, the button's task's only. That task never waits for the job lock, so
// it goes on timing a hold: the tap is remembered and looked at when it is made, then at each
// poll (job_gate.h).
static job_tap_t s_tap;

static void tap_busy(const char *why)
{
    s_job_waiting = 1;                  // an update in progress gives way (W-1048)
    ESP_LOGW(TAG, "test button tapped but %s", why);
    led_grid_blip(LG_BLIP_BUSY);
}

static void tap_look(void)
{
    if (!s_tap.on) return;
    job_gate_res_t r = job_tap_look(&s_tap, &k_ask_gate, uptime_ms(), ASK_WAIT_MS);
    if (r == JOB_GATE_TAKEN) {
        tap_locked();
        return;
    }
    s_job_waiting = 1;                  // as tap_busy
    if (s_tap.on) return;
    tap_busy(r == JOB_GATE_JOB ? "the printer is busy" : "the job lock stayed held with no job on");
}

// A tap of the test button. While anything prints, it stops it (stop_printing), and the
// panel shows the stop at once: Cancelled, then Ready, though a sheet already in the printer
// still comes out and the job's own end follows (W-1165; it changes nothing on the panel).
// A tap after that, while the sheet finishes, or during a head cleaning, says busy at once. So
// does one that came as the job ended by itself, with nothing left to stop: it was meant for that
// job, and must not start a test page.
// With the lock held and no job on (the port task's questions, the cable test, an update, which
// gives way to the tap) it says so only once ASK_WAIT_MS is up, and else has what it asked for.
static void test_button(void)
{
    on_activity();
    if (uxSemaphoreGetCount(s_job_lock) == 0 && printer_state_job()) {
        s_tap = (job_tap_t){ 0 };       // this tap is for that job: none is left to print a page
        if (stop_printing("test button")) printer_state_post(PS_EV_JOB_CANCELLED);
        else tap_busy("the printer is busy, with nothing to stop");
        return;
    }
    job_tap(&s_tap, uptime_ms());
    tap_look();
}

// W-1109: the board, as built and as its straps read. A rev 2026.11 build reads
// IO16 (BOARD_REV, R32 to GND on every 2026.11 board) and IO15 (BOARD_LC, R33
// to GND on the LC only) once at boot. Rev A has no straps: what it is was
// fixed when it was built.
#if CONFIG_AIRWRITER_BOARD_2026_11
#define BOARD_NAME "2026.11"
#else
#define BOARD_NAME "rev-a"
#endif
static int s_board_ok = 1;      // the straps agree with the build
static int s_board_lc;          // AirWriter LC: one status light, no LocalTalk port

static void read_straps(void)
{
#if CONFIG_AIRWRITER_BOARD_REV_PIN >= 0 && CONFIG_AIRWRITER_BOARD_LC_PIN >= 0
    const int pins[2] = { CONFIG_AIRWRITER_BOARD_REV_PIN, CONFIG_AIRWRITER_BOARD_LC_PIN };
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << pins[0] | 1ULL << pins[1],
        .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&io);
    esp_rom_delay_us(100);              // the pull-up against the pin's own capacitance
    int rev_low = gpio_get_level(pins[0]) == 0, lc_low = gpio_get_level(pins[1]) == 0;
    // A strap that reads low has its resistor to GND: the pull-up would only
    // waste current through it. One that reads high keeps it, so it never floats.
    if (rev_low) gpio_set_pull_mode(pins[0], GPIO_FLOATING);
    if (lc_low) gpio_set_pull_mode(pins[1], GPIO_FLOATING);
    s_board_ok = rev_low;
    s_board_lc = lc_low;
    if (!rev_low)
        ESP_LOGE(TAG, "board: this is a rev 2026.11 build, but IO16 reads high: R32 is missing "
                      "or this is another board");
    ESP_LOGI(TAG, "board: 2026.11, %s", s_board_lc ? "AirWriter LC" : "AirWriter");
#else
    ESP_LOGI(TAG, "board: " BOARD_NAME);
#endif
}

// --------------------------------------------------------- factory reset
// W-1045: hold the test button. Past a tap (1 s) the panel counts down; at
// 8 s every setting is erased -- the point of no return -- and the board
// restarts once the button is let go. Not before: a button still down at
// restart reads to the bootloader as the start of its own power-up reset,
// which would also put the known-good firmware back (W-1046, W-1059).

#define RESET_RELEASE_WAIT_MS 30000     // a button stuck down still restarts

static volatile int s_reset_released;
static uint32_t s_hold_t0;

static uint32_t uptime_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void restart_when_released(void)
{
    for (uint32_t waited = 0; !s_reset_released && waited < RESET_RELEASE_WAIT_MS; waited += 50)
        vTaskDelay(pdMS_TO_TICKS(50));
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
}

static void reset_task(void *arg)
{
    // The settings page's Erase: its reply goes out first, as Restart's does.
    // Without it the page waited 30 s and said AirWriter had not answered.
    if (arg) vTaskDelay(pdMS_TO_TICKS(300));
    // Wi-Fi first, so the driver is not writing its own NVS keys while the
    // partition goes. Everything after this restarts anyway.
    esp_wifi_stop();
    esp_err_t err = nvs_flash_erase();
    if (err != ESP_OK) {
        // Back on the network with whatever survived.
        ESP_LOGE(TAG, "factory reset: erasing settings failed (%s)", esp_err_to_name(err));
        led_grid_action(LG_ACT_RESET_FAILED, 0);
        vTaskDelay(pdMS_TO_TICKS(LG_RESET_FAILED_MS));
        restart_when_released();
    }
    logbook_clear();
    ESP_LOGW(TAG, "factory reset: settings erased; restarting when the button is let go");
    led_grid_action(LG_ACT_RESET_DONE, 0);
    vTaskDelay(pdMS_TO_TICKS(LG_RESET_DONE_MS));
    restart_when_released();
}

// W-1079: the settings page's Restart, Erase All Settings and Print Test Page.
// Restart lets a printing page finish (up to its own 10-minute stall limit).
static void restart_task(void *arg)
{
    (void)arg;
    for (int i = 0; i < 1300 && s_printing; i++) vTaskDelay(pdMS_TO_TICKS(500));
    vTaskDelay(pdMS_TO_TICKS(300));                    // the reply goes out first
    esp_restart();
}

static void web_restart(void *ctx)
{
    (void)ctx;
    ESP_LOGW(TAG, "restart from the settings page%s", s_printing ? ", after this page" : "");
    if (xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL) != pdPASS)
        ESP_LOGE(TAG, "restart: could not start");
}

// As the held button's reset, with nothing to wait for being let go.
static void web_erase(void *ctx)
{
    (void)ctx;
    ESP_LOGW(TAG, "factory reset from the settings page");
    s_reset_released = 1;
    if (xTaskCreate(reset_task, "reset", 3072, (void *)1, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "factory reset: could not start");
        led_grid_action(LG_ACT_RESET_FAILED, 0);
    }
}

// The printer for a test page asked for on the settings page: 0, or web_test_page's refusal.
static int web_test_target(int which, int *id, int *port, char *msg, size_t cap)
{
    *id = printers_test_target(port);
    if (which >= 0) {                              // W-1088: the page names its printer
        int k = printers_test_kind(which);
        if (!k) return 2;
        *id = which;
        *port = k != PR_TEST_LASER && k != PR_TEST_AT_IMAGEWRITER;   // a port printer's
    }
    if (*id < 0) return 2;
    // W-1116: this record is not the one on the port (another is): 409 with the sentence that
    // names it, so the person knows which printer to plug in.
    if (port_page_refused(*id, *port)) {
        char name[PR_NAME_MAX] = "";
        printers_describe(*id, name, sizeof name, NULL, 0, NULL, 0);
        // W-1179: with two ports, either takes it.
        snprintf(msg, cap, AW_BOARD_2026_11 ? "Connect %s first." : "Connect %s to the printer port first.",
                 name);
        return 1;
    }
    return 0;
}

static int web_test_page(void *ctx, int which, char *msg, size_t cap)
{
    (void)ctx;
    on_activity();
    int id, port, rc = web_test_target(which, &id, &port, msg, cap);
    if (rc) return rc;
    const char *why = page_job_lock();
    if (why) {
        snprintf(msg, cap, "%s.", why);
        return 1;
    }
    // The question that was waited out may have found another printer on the port.
    rc = web_test_target(which, &id, &port, msg, cap);
    if (rc) {
        xSemaphoreGive(s_job_lock);
        return rc;
    }
    test_page_to(id, port);
    return 0;
}

// On the test button's poll task: start work, never wait on it.
static void on_hold(btn_ev_t ev)
{
    switch (ev) {
    case BTN_EV_HOLD:
        s_tap = (job_tap_t){ 0 };       // no page starts under a factory reset's countdown
        on_activity();
        s_hold_t0 = uptime_ms();
        led_grid_action(LG_ACT_RESET_HOLD, 0);
        ESP_LOGW(TAG, "test button held: factory reset in %us unless it is let go",
                 (unsigned)(BTN_FILL_MS / 1000));
        break;
    case BTN_EV_CANCEL: {
        uint32_t held = uptime_ms() - s_hold_t0;
        uint16_t fill = (uint16_t)(held >= BTN_FILL_MS ? 1000 : held * 1000 / BTN_FILL_MS);
        led_grid_action(LG_ACT_RESET_CANCEL, fill);
        ESP_LOGI(TAG, "test button let go: factory reset cancelled");
        break;
    }
    case BTN_EV_COMMIT:
        s_reset_released = 0;
        if (xTaskCreate(reset_task, "reset", 3072, NULL, 5, NULL) != pdPASS) {
            ESP_LOGE(TAG, "factory reset: could not start");
            led_grid_action(LG_ACT_RESET_FAILED, 0);
        }
        break;
    case BTN_EV_RELEASE:
        s_reset_released = 1;
        break;
    default:
        break;
    }
}

// The bootloader erased the settings at power-up (test button held through
// it): show the reset's confirmation once the boot wave is over.
static volatile int s_boot_reset;

// ----------------------------------------------------------------- wifi

// An IPv4 address in host order (W-1076: the tunnel's MAC is made of it).
static uint32_t ip_host(const esp_ip4_addr_t *a)
{
    return (uint32_t)esp_ip4_addr1(a) << 24 | (uint32_t)esp_ip4_addr2(a) << 16 |
           (uint32_t)esp_ip4_addr3(a) << 8 | esp_ip4_addr4(a);
}

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        // Which access point, by its channel and how well the board hears it:
        // the driver's own line carries its address, which the log takes out.
        wifi_event_sta_connected_t *c = (wifi_event_sta_connected_t *)data;
        wifi_ap_record_t ap;
        int rssi = esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
        ESP_LOGI(TAG, "associated on channel %d at %d dBm; waiting for dhcp",
                 c ? c->channel : 0, rssi);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *d = (wifi_event_sta_disconnected_t *)data;
        if (s_wifi_was_up) {
            ethertalk_net_down();                       // W-1076: its jobs end now
            printer_state_post(PS_EV_WIFI_DOWN);
            ota_health_set(OH_STA_UP, 0);
            strncpy(s_ip, "0.0.0.0", sizeof s_ip - 1);
            ESP_LOGW(TAG, "wifi lost (reason %d at %d dBm); retrying in %us",
                     d ? d->reason : -1, d ? d->rssi : 0, (unsigned)(s_backoff_ms / 1000));
            esp_timer_start_once(s_reconnect, (uint64_t)s_backoff_ms * 1000);
            s_backoff_ms = s_backoff_ms >= 15000 ? 30000 : s_backoff_ms * 2;
        } else if (s_retries < WIFI_MAX_RETRY) {
            s_retries++;
            ESP_LOGW(TAG, "wifi retry %d/%d, reason %d at %d dBm", s_retries, WIFI_MAX_RETRY,
                     d ? d->reason : -1, d ? d->rssi : 0);
            esp_wifi_connect();
        } else {
            xEventGroupSetBits(s_wifi_events, WIFI_FAILED_BIT);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "got ip " IPSTR, IP2STR(&e->ip_info.ip));
        snprintf(s_ip, sizeof s_ip, IPSTR, IP2STR(&e->ip_info.ip));
        s_retries = 0;
        s_wifi_was_up = 1;
        s_backoff_ms  = 1000;
        printer_state_post(PS_EV_WIFI_UP);
        ota_health_set(OH_STA_UP, 1);
        fw_update_net_up();
        ethertalk_ip_changed(ip_host(&e->ip_info.ip));     // the tunnel's MAC is the IP
        xEventGroupSetBits(s_wifi_events, WIFI_CONNECTED_BIT);
    }
}

static esp_netif_t *s_sta_netif;

// Everything both the join and the setup-portal paths stand on. Runs whether or
// not credentials exist: a fresh board has none, skips the join entirely, and
// net_provision_start() aborts in esp_netif_create_default_wifi_ap() if the
// event loop and driver were never brought up (W-1032).
static void wifi_init(void)
{
    s_wifi_events = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_sta_netif = esp_netif_create_default_wifi_sta();
    esp_netif_set_hostname(s_sta_netif, s_set.hostname);

    wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&ic));

    const esp_timer_create_args_t ta = { .callback = reconnect_cb, .name = "wifi_rejoin" };
    ESP_ERROR_CHECK(esp_timer_create(&ta, &s_reconnect));
}

// Setup mode: count phones on the access point, for the solid-blue cue.
static void ap_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base; (void)data;
    static unsigned n;
    if (id == WIFI_EVENT_AP_STACONNECTED) n++;
    else if (id == WIFI_EVENT_AP_STADISCONNECTED && n) n--;
    printer_state_set_ap_stations(n);
}

// The handlers are registered here, not in wifi_init(), because wifi_event()
// calls esp_wifi_connect() on STA_START -- in setup mode that would send the
// station chasing an empty SSID and drag the access point's channel with it.
static esp_err_t wifi_start(void)
{
    esp_netif_t *netif = s_sta_netif;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                        wifi_event, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                        wifi_event, NULL, NULL));

    wifi_config_t wc = {0};
    strncpy((char *)wc.sta.ssid, s_set.ssid, sizeof wc.sta.ssid);
    strncpy((char *)wc.sta.password, s_set.pass, sizeof wc.sta.password);
    // WPA3 access points may require hash-to-element rather than the older
    // hunting-and-pecking. The default leaves it unspecified, which can
    // associate and then fail to agree a group key -- the station sits
    // associated and never sees the broadcast DHCP offer.
    wc.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    wc.sta.pmf_cfg.capable = true;
    // The default fast scan joins the first access point that answers, and
    // channels are scanned in order. With a mesh, that is often a far node on
    // channel 1: rev A on the bench joined one at -80 to -87 dBm with a node at
    // -46 on channel 11 in the same room, and uploads crawled at 6 KB/s.
    wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    // One failed join sends the driver on to the next access point, and it
    // stays there. Board 1 heard its room's at -55 dBm, timed out in the key
    // handshake with it (reason 15) three joins in four, and each time settled
    // on one at -83 through four walls. Try the strongest three more times
    // first: a failed handshake costs 1 to 2 s.
    wc.sta.failure_retry_cnt = 3;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());

    // A printer is mains powered and has to answer an mDNS query or an IPP
    // request the moment it arrives, so there is nothing to gain from dozing
    // between beacons -- and some APs drop the unicast DHCP reply to a station
    // that is asleep, which strands the device associated but with no lease.
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    // Bounded, because associating and never getting a lease is a real state
    // -- a network that admits the device and then drops its traffic looks
    // exactly like this, and waiting forever means the setup portal never
    // appears and the printer cannot be recovered without a cable.
    ESP_LOGI(TAG, "joining \"%s\"", s_set.ssid);
    for (int waited = 0; waited < 60; waited += 5) {
        EventBits_t bits = xEventGroupWaitBits(s_wifi_events,
                                               WIFI_CONNECTED_BIT | WIFI_FAILED_BIT,
                                               pdFALSE, pdFALSE, pdMS_TO_TICKS(5000));
        if (bits & WIFI_CONNECTED_BIT) return ESP_OK;
        if (bits & WIFI_FAILED_BIT) return ESP_FAIL;

        // Silence here means associated but no lease, which looks identical to
        // a wrong password from the console. Say which it is.
        esp_netif_ip_info_t ip = {0};
        esp_netif_get_ip_info(netif, &ip);
        ESP_LOGW(TAG, "%ds: no lease yet, netif ip " IPSTR, waited, IP2STR(&ip.ip));
    }

    ESP_LOGE(TAG, "joined \"%s\" but never got an address", s_set.ssid);
    return ESP_FAIL;
}

// --------------------------------------------------------------- status
// What the config page shows. Kept here rather than in webui because it is the
// application that knows these things, not the HTTP layer.

static const char *auth_name(wifi_auth_mode_t m)
{
    switch (m) {
    case WIFI_AUTH_OPEN:            return "Open";
    case WIFI_AUTH_WEP:             return "WEP";
    case WIFI_AUTH_WPA_PSK:         return "WPA";
    case WIFI_AUTH_WPA2_PSK:        return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:    return "WPA/WPA2";
    case WIFI_AUTH_WPA3_PSK:        return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK:   return "WPA2/WPA3";
    default:                        return "Secured";
    }
}

static const char *state_text(ps_state_t st)
{
    switch (st) {
    case PS_BOOTING:   return "Starting";
    case PS_SETUP:     return "Waiting for setup";
    case PS_JOINING:   return "Joining Wi-Fi";
    case PS_ATTENTION: return "Needs attention";
    case PS_FAILED:    return "The last job failed";
    case PS_PRINTING:  return "Printing";
    case PS_OFFLINE:   return "Offline";
    case PS_READY:     return "Ready";
    }
    return "?";
}

// Why the chip last started. A reboot on the bench is otherwise a mystery: the
// USB console re-enumerates with the chip and loses the ROM's rst: line, so
// power-on (a pulled cable) and brownout or panic look the same from outside.
static const char *reset_name(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON:   return "power-on";
    case ESP_RST_EXT:       return "reset pin";
    case ESP_RST_SW:        return "software";      // esp_restart: OTA, settings
    case ESP_RST_PANIC:     return "panic";
    case ESP_RST_INT_WDT:   return "interrupt watchdog";
    case ESP_RST_TASK_WDT:  return "task watchdog";
    case ESP_RST_WDT:       return "watchdog";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_BROWNOUT:  return "brownout";
    case ESP_RST_USB:       return "usb";           // a console attach resets
    case ESP_RST_JTAG:      return "jtag";
    default:                return "unknown";
    }
}

// A string for a JSON value: quotes and backslashes escaped, control
// characters dropped. Network names and printer names are the user's.
static const char *json_esc(char *dst, size_t cap, const char *src)
{
    size_t k = 0;
    for (; src && *src && k + 2 < cap; src++) {
        unsigned char c = (unsigned char)*src;
        if (c < 0x20) continue;
        if (c == '"' || c == '\\') dst[k++] = '\\';
        dst[k++] = (char)c;
    }
    dst[k] = '\0';
    return dst;
}

static void status_json(void *ctx, char *buf, size_t cap)
{
    (void)ctx;
    const esp_app_desc_t *app = esp_app_get_description();
    ps_view_t v = printer_state_view();
    int attention = v.state == PS_ATTENTION, offline = v.state == PS_OFFLINE;
    int failed    = v.state == PS_FAILED;
    uint32_t up = (uint32_t)(esp_timer_get_time() / 1000000);

    // Details of the network actually joined, for the Wi-Fi panel. Absent in
    // setup mode, where there is no association to describe.
    wifi_ap_record_t ap;
    int joined = !s_ap_mode && esp_wifi_sta_get_ap_info(&ap) == ESP_OK;

    char e_ssid[80], e_queue[80], e_job[200], e_model[80], e_name[80], e_host[96], e_phost[96], e_uri[200];
    char e_err[96];
    // W-1103/W-1116: the printer on the port, as AirPrint names it, whichever family and
    // model (an ImageWriter by its record's model; the II with no ImageWriter record, as it
    // has always been reported).
    // W-1179: the printer port's (port 1's on rev 2026.11, or port 2's while port 1 does LocalTalk).
    int sk = sock_prints(0) || !sock_prints(1) ? 0 : 1;
    const psock_t *sp = &s_ps[sk];
    const sw_spec_t *swp = sp->fam == PR_FAM_STYLEWRITER ? sw_spec(printers_port_sw_model(sk)) : NULL;
    const printer_caps_t *qdc = sp->fam == PR_FAM_QDLASER ? qd_caps(printers_port_qd_model(sk)) : NULL;
    const char *model = swp ? swp->make_model : qdc ? qdc->make_model
                      : printer_caps_imagewriter_model(printers_port_model(sk))->make_model;

    char laser[300], printers[128], temp[48 + 260];
    chip_temp_json(temp, sizeof temp);
    // W-1179: each socket's job, and what it is set to ("auto", "printer", "localtalk"; "fixed"
    // on rev A and the LC, whose sockets have one job each). W-1186: and whether its PIC runs
    // TashTalk ("lt_chip", as the top-level one, which is the lowest LocalTalk port's).
    {
        size_t n = strlen(temp);
        n += (size_t)snprintf(temp + n, sizeof temp - n, ",\"ports\":[");
        for (int i = 0; i < ports_count() && n < sizeof temp; i++) {
            uint8_t set = s_set.port_set[i];
            n += (size_t)snprintf(temp + n, sizeof temp - n,
                                  "%s{\"port\":%d,\"job\":\"%s\",\"set\":\"%s\",\"lt_chip\":\"%s\"}",
                                  i ? "," : "", i + 1, ports_job_name(ports_job(i)),
                                  !ports_either() ? "fixed" : set == SET_PORT_PRINTER ? "printer"
                                  : set == SET_PORT_LOCALTALK ? "localtalk" : "auto",
                                  lt_chip_name(s_lt_chip[i]));
        }
        if (n < sizeof temp) snprintf(temp + n, sizeof temp - n, "]");
    }
    laser_status_json(laser, sizeof laser);
    printers_status_json(printers, sizeof printers);

    // W-1066: where the AirPrint job in the pipeline (or the last one) has got.
    job_pipe_stats_t pst;
    size_t queued;
    job_pipe_peek(&pst, &queued);

    char job[96];
    if (s_last_job[0])
        snprintf(job, sizeof job, "%s (%u page%s)", s_last_job,
                 (unsigned)s_last_pages, s_last_pages == 1 ? "" : "s");
    else
        snprintf(job, sizeof job, "none yet");

    snprintf(buf, cap,
        "{\"state\":\"%s\",\"ps\":\"%s\",\"asleep\":%s,\"stopped\":%s,\"setup\":%s,\"job\":\"%s\","
        "\"job_error\":\"%s\",\"fault\":%s,\"printer\":%s,\"printing\":%s,\"ribbon\":\"%s\","
        "\"queue\":\"%s\",\"host\":\"%s.local\",\"ip\":\"%s\","
        "\"ssid\":\"%s\",\"dither\":\"%s\",\"gain\":%u,\"top_margin\":%d,\"signal\":\"%s\","
        "\"channel\":\"%s\",\"security\":\"%s\",\"uri\":\"%s\","
        "\"uptime\":\"%uh %02um\",\"reset\":\"%s\",\"version\":\"%s\",\"heap\":\"%u KB\",\"log_errors\":%u,"
        "\"slot\":\"%s\",\"trial\":%s,\"rolled_back\":\"%s\","
        "\"known_good\":\"%s\",\"known_good_version\":\"%s\","
        "\"model\":\"%s\",\"pic\":%s,"
        "\"pmodel\":\"%s\",\"pname\":\"%s\",\"phost\":\"%s\",\"airprint\":%s,"
        "\"lt_port\":%d,\"lt\":%s,\"lt_chip\":\"%s\",\"board\":\"%s\",\"lc\":%s,"
        "\"board_ok\":%s,\"rainbow\":%s,\"stats\":%s,\"theme\":\"%s\",\"ap\":\"AirWriter-%s\",\"pw\":\"%s\","
        "\"laser\":%s,\"printers\":%s,\"fresh\":%s,\"internal\":{\"free\":%u,\"lowest\":%u}%s,"
        "\"pipe\":{\"in\":%u,\"out\":%u,\"queued\":%u,\"upload_ms\":%u,\"rip_ms\":%u,\"ms\":%u}}",
        state_text(v.state),
        ps_name(v.state),
        v.asleep ? "true" : "false",
        attention || offline ? "true" : "false",
        s_ap_mode ? "true" : "false",
        json_esc(e_job, sizeof e_job, job),
        json_esc(e_err, sizeof e_err, s_job_error),
        attention || failed ? "true" : "false",
        sock_prints(sk) && (port_line_speaks(sp) ? serial_out_clear_of(sk) : sp->iw_ready == 1) ? "true" : "false",
        s_printing ? "true" : "false", ribbon_name(sp->ribbon),
        json_esc(e_queue, sizeof e_queue, s_set.queue), json_esc(e_host, sizeof e_host, s_set.hostname), s_ip,
        // in setup mode, the network it could not join ("" if none was set)
        json_esc(e_ssid, sizeof e_ssid, joined ? (char *)ap.ssid : s_set.ssid),
        s_set.dither, (unsigned)s_set.gain, (int)s_set.top_margin,
        joined ? (ap.rssi > -55 ? "Excellent" : ap.rssi > -67 ? "Good"
                : ap.rssi > -75 ? "Fair" : "Weak") : "",
        joined ? "2.4 GHz" : "",
        joined ? auth_name(ap.authmode) : "",
        s_ap_mode ? "" : json_esc(e_uri, sizeof e_uri, ipp_server_uri()),
        (unsigned)(up / 3600), (unsigned)((up / 60) % 60),
        reset_name(esp_reset_reason()), app->version, (unsigned)(esp_get_free_heap_size() / 1024),
        logbook_errors(),
        ota_health_slot(), ota_health_on_trial() ? "true" : "false", ota_health_rolled_back(),
        ota_health_known_good(), ota_health_known_good_version(), model,
        pic_prog_available() ? "true" : "false",
        json_esc(e_model, sizeof e_model, s_saved_model), json_esc(e_name, sizeof e_name, s_saved_name),
        json_esc(e_phost, sizeof e_phost, s_saved_host), s_set.airprint ? "true" : "false", s_set.lt_port,
        localtalk_serving() ? "true" : "false", lt_chip_name(lt_chip_shown()),
        BOARD_NAME, s_board_lc ? "true" : "false", s_board_ok ? "true" : "false",
        s_set.rainbow ? "true" : "false", s_set.stats ? "true" : "false",
        settings_theme_name(s_set.theme), s_suffix, auth_kind_name(),
        laser, printers,
        settings_fresh() ? "true" : "false",
        // Internal RAM is what Wi-Fi and lwIP live on: below ~20 KB, replies stall.
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
        (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
        temp,       // how hot the chip is, and the hottest since boot
        (unsigned)pst.doc_bytes, (unsigned)pst.printer_bytes, (unsigned)queued,
        (unsigned)pst.upload_ms, (unsigned)pst.rip_ms, (unsigned)pst.ms);
}

static int lt_wanted(void);

// GET /api/lt. Its top-level members are the lowest-numbered LocalTalk port's node, as they
// were with one. W-1186: "ports" has a row for each port doing LocalTalk, lowest first, for
// the card: its "port", its "chip" (lt_chip's words) and localtalk_json_port's "phase",
// "node", "on", "laser" and "macs".
static void lt_json(void *ctx, char *buf, size_t cap)
{
    (void)ctx;
    enum { ROWS = 2560 };                    // kept for the rows: 8 named Macs a port
    size_t top = cap > 2 * ROWS ? cap - ROWS : cap;
    int sock = ports_with(PORT_JOB_LOCALTALK);
    // W-1179: two printers on rev 2026.11, no socket for LocalTalk: the card's "on" is its
    // setting, kept for when a socket takes LocalTalk again; nothing is heard meanwhile.
    if (sock < 0 && ports_either())
        snprintf(buf, top, "{\"on\":%s,\"parked\":true,\"macs\":[]}", lt_wanted() ? "true" : "false");
    else
        localtalk_json(sock, buf, top);
    // W-1179: the socket LocalTalk is on, 1 or 2 (0 none), for the LocalTalk card's "On port N".
    size_t n = strlen(buf);
    if (n < 2 || buf[n - 1] != '}' || n + 64 >= cap) return;
    char *p = buf + n - 1, *end = buf + cap - 4;
    p += snprintf(p, end - p, ",\"port\":%d,\"ports\":[", sock + 1);
    for (int k = 0, rows = 0; k < ports_count(); k++) {
        if (ports_job(k) != PORT_JOB_LOCALTALK || end - p < 200) continue;
        p += snprintf(p, end - p, "%s{\"port\":%d,\"chip\":\"%s\",", rows++ ? "," : "", k + 1,
                      lt_chip_name(s_lt_chip[k]));
        p += localtalk_json_port(k, p, (size_t)(end - p));
        *p++ = '}';
    }
    snprintf(p, (size_t)(buf + cap - p), "]}");
}

static const uint8_t *lt_job(void *ctx, size_t *len)
{
    (void)ctx;
    return localtalk_job(len);
}

static void lt_echo(void *ctx, int node)
{
    (void)ctx;
    localtalk_echo(ports_with(PORT_JOB_LOCALTALK), (uint8_t)node);
}

// W-1076: the EtherTalk links on the web page.
static void laser_web_json(void *ctx, char *buf, size_t cap)
{
    (void)ctx;
    laser_json(buf, cap);
}


static void et_json(void *ctx, char *buf, size_t cap)
{
    (void)ctx;
    ethertalk_json(buf, cap);
}

static void et_settings_get(void *ctx, int *tunnel, int *radio, int *infinite, char *zone, size_t cap,
                            int *infinite_off)
{
    (void)ctx;
    ethertalk_settings(tunnel, radio, infinite, zone, cap, infinite_off);
}

static int et_settings_set(void *ctx, int tunnel, int radio, int infinite, const char *zone, int infinite_off)
{
    (void)ctx;
    if (infinite_off >= 0 && !et_zone_off_ok(infinite_off)) return -2;
    esp_err_t err = ethertalk_apply(tunnel, radio, infinite, zone, infinite_off);
    if (err == ESP_ERR_INVALID_ARG) return -1;
    if (err != ESP_OK) ESP_LOGE(TAG, "EtherTalk settings not saved: %s", esp_err_to_name(err));
    offers_apply();                 // W-1088: a way in on or off changes what Macs see
    return 0;
}

// The printer's state as the LocalTalk Option Card's status word, which the
// Mac's driver reads with PAP SendStatus, for a node on `link`.
static uint16_t lt_status(ps_state_t st, at_link_t link)
{
    switch (st) {
    case PS_ATTENTION: return LT_IW_PAPER_OUT | LT_IW_OFFLINE | LT_IW_FAULT;
    case PS_OFFLINE:   return LT_IW_OFFLINE;
    // Busy is for someone else's job. A Mac told "busy" about its own sits on
    // the connection and never sends (W-1051 bench).
    case PS_PRINTING:  return at_job_link() == (int)link ? 0 : LT_IW_BUSY;
    default:           return 0;
    }
}

// W-1049: what the LocalTalk node saw, on the panel. A Chooser asks again
// every second or so while it is open, so "a Mac heard" shows at most every
// 6 s; each one still keeps the panel awake.
#define MAC_BLIP_EVERY_MS 6000

// Both the cables' nodes and the EtherTalk links (W-1076) report here. W-1186: a Mac heard on
// port 1's cable (sock 0, rev 2026.11) shows from J2's socket, with its own 6 s; J4's cable
// and the EtherTalk links (sock -1) from J4's, as before.
static void lt_event_from(int sock, lt_event_t ev)
{
    static uint32_t last[2];
    if (ev == LT_EV_ONLINE) {
        led_grid_blip(LG_BLIP_LT_ON);
        return;
    }
    printer_state_post(PS_EV_ACTIVITY);
    int j2 = sock == 0;
    uint32_t now = uptime_ms();
    if (last[j2] && now - last[j2] < MAC_BLIP_EVERY_MS) return;
    last[j2] = now;
    led_grid_blip_at(LG_BLIP_MAC, j2 ? LG_AT_J2 : LG_AT_J4);
}

static void lt_event(lt_event_t ev) { lt_event_from(-1, ev); }

// The chip the card and /api/status speak of: the lowest-numbered LocalTalk socket's; with no
// LocalTalk socket, the last one known.
static lt_chip_t lt_chip_shown(void)
{
    int sock = ports_with(PORT_JOB_LOCALTALK);
    if (sock >= 0) return s_lt_chip[sock];
    return s_lt_chip[1] != LT_CHIP_UNKNOWN ? s_lt_chip[1] : s_lt_chip[0];
}

#if CONFIG_AIRWRITER_PIC_CLK_PIN >= 0 && CONFIG_AIRWRITER_PIC_DAT_PIN >= 0
// A cable's node reports as the EtherTalk links do, from its own socket.
static void lt_cable_event(int sock, lt_event_t ev)
{
    lt_event_from(sock, ev);
}

// TashTalk took none of the sync, so the pins are free: the PIC's device ID
// tells an empty socket from a PIC without TashTalk, as the cable test does
// (W-1063). The read resets the PIC.
static lt_chip_t lt_chip_check(int sock)
{
    if (cable_test_lt_busy()) return LT_CHIP_SILENT;
    if (ports_job(sock) != PORT_JOB_LOCALTALK) return LT_CHIP_UNKNOWN;
    uint16_t id = 0;
    pic_err_t e = pic_prog_read_id_on(&ports_sock(sock)->pic, &id);
    ESP_LOGW(TAG, "LocalTalk: %s reads 0x%04X: %s", sock ? "U7" : "U10", id, pic_err_str(e));
    switch (e) {
    case PIC_ERR_NO_DEVICE:    return LT_CHIP_NONE;
    case PIC_OK:
    case PIC_ERR_WRONG_DEVICE: return LT_CHIP_NO_TASHTALK;
    default:                   return LT_CHIP_SILENT;
    }
}

// W-1179: rev 2026.11's TashTalks, U10 on J2 and U7 on J4, are soldered and placed blank
// (W-1176), and each is there only for TashTalk. At power-up, after the sockets get their jobs
// and before LocalTalk starts, each PIC that answers is read back, and one without this build's
// TashTalk gets it then, whatever its socket's job, so both are ready before any cable is. A
// socket doing the printer job keeps its PIC in reset after. Rev A's U7, socketed, is left to
// the page's button; the LC has neither PIC.
static void tashtalk_install(void)
{
    if (!ports_either()) return;
    xSemaphoreTake(s_job_lock, portMAX_DELAY);
    for (int i = 0; i < ports_count(); i++) {
        const char *chip = i == 0 ? "U10" : "U7";
        pic_pins_t pins = ports_sock(i)->pic;
        pins.keep_reset = ports_job(i) != PORT_JOB_LOCALTALK;
        pic_result_t r;
        pic_err_t e = pic_prog_check_tashtalk_on(&pins, &r);
        if (e == PIC_OK) {
            ESP_LOGI(TAG, "port %d: %s has TashTalk", i + 1, chip);
            continue;
        }
        if (e != PIC_ERR_VERIFY) {
            ESP_LOGW(TAG, "port %d: %s reads 0x%04X: %s", i + 1, chip, r.devid, pic_err_str(e));
            continue;
        }
        ESP_LOGW(TAG, "port %d: %s has no TashTalk (0x%04X at 0x%04X): installing it", i + 1,
                 chip, r.got, (unsigned)r.bad_addr);
        led_grid_action(LG_ACT_PIC_FLASHING, 0);
        e = pic_prog_flash_tashtalk_on(&pins, &r);
        led_grid_action(e == PIC_OK ? LG_ACT_PIC_OK : LG_ACT_PIC_FAILED, 0);
    }
    xSemaphoreGive(s_job_lock);
}


// W-1186: the UART a socket's LocalTalk node uses. Rev A's is UART2, LocalTalk's alone. On rev
// 2026.11 each socket has one UART for whichever job it does (J2's UART1, J4's UART0), which
// serial_out gives up while the socket is parked; UART2 is spare there.
static int lt_uart(int sock)
{
    const port_sock_t *ps = ports_sock(sock);
    return ports_either() && ps ? ps->uart : CONFIG_AIRWRITER_LT_UART_NUM;
}

// W-1179: on a socket doing LocalTalk (J4 on rev A; either on rev 2026.11).
static localtalk_cfg_t lt_cfg(int sock)
{
    const port_sock_t *ps = ports_sock(sock);
    return (localtalk_cfg_t){
        .uart_num = lt_uart(sock),
        .lent     = ports_either(),
        .tx_pin   = ps ? ps->pic.clk : -1,
        .rx_pin   = ps ? ps->pic.dat : -1,
        .cts_pin  = ps ? ps->lt_cts : -1,
        .object   = s_set.queue,
        .type     = CONFIG_AIRWRITER_LT_NBP_TYPE,
        .status   = lt_status(printer_state_view().state, at_link_of_sock(sock)),
        .printer  = { .begin = lt_print_begin, .write = lt_print_write, .end = lt_print_end },
        .on_event = lt_cable_event,
    };
}
#endif

// W-1051: the LocalTalk node of each socket doing LocalTalk that has none running, with the
// AppleTalk port on or on a bench build. It owns its UART and the PIC's pins from here until
// its socket takes the printer job, unless TashTalk is not there to take them (W-1081): then
// it does not start, and says why. probe_only asks the PIC the same way and leaves the node
// off. W-1179: no socket doing LocalTalk (two printers on rev 2026.11), nothing to start.
static void lt_go(const char *why, int probe_only)
{
#if CONFIG_AIRWRITER_PIC_CLK_PIN >= 0 && CONFIG_AIRWRITER_PIC_DAT_PIN >= 0
    xSemaphoreTake(s_lt_mx, portMAX_DELAY);
    for (int sock = 0; sock < ports_count(); sock++) {
        if (ports_job(sock) != PORT_JOB_LOCALTALK || localtalk_running(sock)) continue;
        // Started mid cable test: let the test give the UART back first.
        for (int i = 0; i < 30 && cable_test_lt_busy(); i++) vTaskDelay(pdMS_TO_TICKS(10));
        localtalk_cfg_t c = lt_cfg(sock);
        esp_err_t err = probe_only ? localtalk_probe(sock, &c) : localtalk_start(sock, &c);
        if (err == ESP_ERR_NOT_FOUND) {
            s_lt_chip[sock] = lt_chip_check(sock);
            ESP_LOGW(TAG, "LocalTalk%s (%s): %s", port_on_tag(sock), why, lt_chip_name(s_lt_chip[sock]));
        } else if (err != ESP_OK) {
            ESP_LOGE(TAG, "LocalTalk%s (%s) did not start: %s", port_on_tag(sock), why,
                     esp_err_to_name(err));
        } else {
            s_lt_chip[sock] = LT_CHIP_OK;
            ESP_LOGI(TAG, "LocalTalk%s %s (%s)", port_on_tag(sock),
                     probe_only ? "chip runs TashTalk" : "on", why);
        }
    }
    xSemaphoreGive(s_lt_mx);
#else
    (void)why;
    (void)probe_only;
#endif
}

static void lt_start(const char *why) { lt_go(why, 0); }

// Whether the node should run: the page's switch. A bench build always runs
// it, quiet while switched off.
static int lt_wanted(void)
{
#if CONFIG_AIRWRITER_LT_BENCH
    return 1;
#else
    return s_set.lt_port == 1;
#endif
}

static SemaphoreHandle_t s_offers_mx;   // offers_apply, one caller at a time

// W-1088: what old Macs see on each AppleTalk way in: on one that is on, every
// printer AirWriter can carry there; on one that is off, only the AirWriter
// marker (a link may run for a printer on it). Again whenever the printer list
// or a way-in switch changes.
static void offers_apply(void)
{
    // Called from httpd, the laser, kick and rip tasks and app_main: one at a
    // time, so no link gets another's offers (review I4).
    static lt_offers_t *o;
    xSemaphoreTake(s_offers_mx, portMAX_DELAY);
    if (!o) o = heap_caps_calloc(1, sizeof *o, MALLOC_CAP_SPIRAM);
    if (!o) {
        xSemaphoreGive(s_offers_mx);
        return;
    }
    int tunnel = 0, radio = 0, infinite = 0, off = 0;
    char zone[40];
    if (ethertalk_running()) ethertalk_settings(&tunnel, &radio, &infinite, zone, sizeof zone, &off);
    // W-1186: each cable its own: what a Mac on one is offered includes the other's printers.
    for (int k = 0; k < ports_count(); k++) {
        if (!ports_sock(k)->can_lt) continue;
        printers_offers(at_link_of_sock(k), lt_wanted(), s_set.hostname, o);
        localtalk_set_offers(k, o);
    }
    if (ethertalk_running()) {
        printers_offers(AT_LINK_TUNNEL, tunnel, s_set.hostname, o);
        ethertalk_set_offers(AT_LINK_TUNNEL, o);
        printers_offers(AT_LINK_ZONE, infinite, s_set.hostname, o);
        ethertalk_set_offers(AT_LINK_ZONE, o);
        printers_offers(AT_LINK_RADIO, radio, s_set.hostname, o);
        ethertalk_set_offers(AT_LINK_RADIO, o);
    }
    xSemaphoreGive(s_offers_mx);
}

// W-1082: whether a LaserWriter needs the cable (laser.c's links callback).
static volatile int s_laser_cable;

// A cable's node runs while the ImageWriter is shared there (the AppleTalk
// Port card's switch, W-1079) or the printers need it (laser.c: always, for
// the lookups). It cannot stop once started; it answers as the ImageWriter
// only while the switch says so. Every LocalTalk socket's alike.
static void lt_roles_apply(void)
{
    int serve = lt_wanted();
    if (!serve && !s_laser_cable) {
        localtalk_set_roles(0, 0);
        return;
    }
    lt_start(serve ? "the settings page" : "the printers");
    localtalk_set_roles(serve, s_laser_cable);
    offers_apply();
}

// W-1079: the AppleTalk port's switch. Off quiets a running node (it cannot
// stop) unless a LaserWriter needs it; on starts one, or wakes a quiet one.
static void lt_port_apply(int on)
{
    (void)on;
    lt_roles_apply();
}

// laser.c: which links a LaserWriter needs, on its own task.
static void laser_links(int cable, int tunnel, int radio)
{
    s_laser_cable = cable;
    lt_roles_apply();
    ethertalk_set_laser(AT_LINK_TUNNEL, tunnel);
    ethertalk_set_laser(AT_LINK_RADIO, radio);
}

// W-1076, W-1078: EtherTalk for Macs on this network, Basilisk II and
// Infinite Mac, whatever the AppleTalk port, once the station has an address. Each
// way in is a setting.
static void et_start(void)
{
    ps_state_t st = printer_state_view().state;
    esp_netif_ip_info_t ip = {0};
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (sta) esp_netif_get_ip_info(sta, &ip);
    ethertalk_cfg_t c = {
        .object        = s_set.queue,
        .type          = CONFIG_AIRWRITER_LT_NBP_TYPE,
        .tunnel_status = lt_status(st, AT_LINK_TUNNEL),
        .zone_status   = lt_status(st, AT_LINK_ZONE),
        .radio_status  = lt_status(st, AT_LINK_RADIO),
        .ip            = ip_host(&ip.ip),
        .printer       = { .begin = lt_print_begin, .write = lt_print_write, .end = lt_print_end },
        .on_event      = lt_event,
    };
    esp_err_t err = ethertalk_start(&c);
    if (err != ESP_OK) ESP_LOGE(TAG, "EtherTalk did not start: %s", esp_err_to_name(err));
}

static void localtalk_flash(void *ctx, int port, char *buf, size_t cap)
{
    (void)ctx;
    // A cable test borrows the same pins, under the job lock, and a socket changes jobs under
    // it: which chip, and whether it is free, are read once it is held.
    const char *why = page_job_lock();
    // W-1179: which TashTalk: port 1 or 2 names a socket's (rev 2026.11), 0 the LocalTalk
    // socket's. Rev A has one, J4's U7.
    int sock = port >= 1 && port <= ports_count() ? port - 1 : ports_with(PORT_JOB_LOCALTALK);
    const port_sock_t *ps = ports_sock(sock);
    int lt_here = ports_job(sock) == PORT_JOB_LOCALTALK;
    if (!why) {
        if (!ps || !ps->can_lt) why = "No TashTalk chip on that port";
        // The node holds the PIC's UART pins; flashing would fight it.
        else if (lt_here && localtalk_running(sock)) why = "TashTalk is already installed";
        if (why) xSemaphoreGive(s_job_lock);
    }
    if (why) {
        // "err", as pic_result_json has it, is what the page shows.
        snprintf(buf, cap, "{\"ok\":false,\"err\":\"%s\"}", why);
        return;
    }
    pic_result_t r;
    on_activity();
    led_grid_action(LG_ACT_PIC_FLASHING, 0);
    // A socket doing the printer job keeps its PIC in reset afterwards (ports.h).
    pic_pins_t pins = ps->pic;
    pins.keep_reset = !lt_here;
    pic_err_t err = pic_prog_flash_tashtalk_on(&pins, &r);
    xSemaphoreGive(s_job_lock);
    led_grid_action(err == PIC_OK ? LG_ACT_PIC_OK : LG_ACT_PIC_FAILED, 0);
    pic_result_json(&r, buf, cap);
    // W-1081: TashTalk is on the chip now. A port that was wanted (or the
    // printers' lookups, W-1088) starts with no restart; otherwise the chip is only
    // asked, for the card.
    if (err == PIC_OK && lt_here) {
        if (!lt_wanted() && !s_laser_cable) lt_go("TashTalk flashed", 1);
        else {
            lt_start("TashTalk flashed");
            lt_roles_apply();
        }
    }
}

// POST /api/cable. A job on refuses it at once (page_job_lock).
static void cable_web(void *ctx, int both, char *buf, size_t cap)
{
    (void)ctx;
    (void)both;
#if CONFIG_AIRWRITER_PIC_CLK_PIN >= 0
    // W-1179: a test cable from port 1 to port 2 shows each socket the other's handshake, so by
    // now both may do the printer job. The socket that isn't the printer line's takes LocalTalk
    // for the test, unless it is set to the printer job (review of #51).
    // W-1186: and with both on LocalTalk, port 1 takes the printer job for the test, unless it
    // is set to LocalTalk; then port 2, unless it is too. A job on keeps both as they are. Which
    // socket does what is read under the lock, as the port task may be moving one; and the lock is
    // let go for what follows a move, then had again within the same wait.
    uint32_t t0 = uptime_ms();
    const char *why = page_job_lock_since(t0);
    if (!why && !cable_possible() && ports_either()) {
        int mv = -1;
        port_job_t job = s_psock >= 0 ? PORT_JOB_LOCALTALK : PORT_JOB_PRINTER;
        if (s_psock >= 0) {
            if (s_set.port_set[1 - s_psock] != SET_PORT_PRINTER) mv = 1 - s_psock;
        } else {
            for (int k = ports_count() - 1; k >= 0; k--)
                if (s_set.port_set[k] != SET_PORT_LOCALTALK) mv = k;
        }
        if (mv >= 0) {
            sock_job_move(mv, job, "the cable test");
            xSemaphoreGive(s_job_lock);
            sock_job_moved(job);
            why = page_job_lock_since(t0);
        }
    }
    // Two sockets set to one job leave nothing to test with, as does one moved again since.
    if (!why && !cable_possible()) {
        xSemaphoreGive(s_job_lock);
        why = "no LocalTalk port";
    }
    if (why) {
        snprintf(buf, cap, "{\"ok\":false,\"error\":\"%s\"}", why);
        return;
    }
    on_activity();
    cable_result_t r;
    int k = cable_test_locked(&r, both);
    xSemaphoreGive(s_job_lock);
    if (k >= 0) {
        snprintf(buf, cap, "{\"ok\":false,\"error\":\"Unplug the printer from %s first\"}",
                 port_tag(k));
        return;
    }
    cable_result_json(&r, buf, cap);
#else
    snprintf(buf, cap, "{\"ok\":false,\"error\":\"no LocalTalk port\"}");
#endif
}

// ---------------------------------------------------------- the sockets
// W-1179: on rev 2026.11 either socket takes either job (ports.h). What each does is decided
// here and handed over under the job lock; the rest of the board follows: the printer line is
// selected on a socket doing the printer job, and a LocalTalk node runs on each socket doing
// LocalTalk. W-1186: each socket by itself, so both may print, both may do LocalTalk (two
// networks; no printer line is selected then, s_psock -1), or one each.

// Socket i's job at boot: its setting if it names one, else what it last did, else J2 the
// printer and J4 LocalTalk (rev A's, and rev 2026.11's before W-1179).
static port_job_t sock_job_saved(int i)
{
    if (s_set.port_set[i] == SET_PORT_PRINTER) return PORT_JOB_PRINTER;
    if (s_set.port_set[i] == SET_PORT_LOCALTALK) return PORT_JOB_LOCALTALK;
    if (s_set.port_job[i] == PORT_JOB_PRINTER || s_set.port_job[i] == PORT_JOB_LOCALTALK)
        return (port_job_t)s_set.port_job[i];
    return i ? PORT_JOB_LOCALTALK : PORT_JOB_PRINTER;
}

// W-1193: what the printer list knows of the sockets' jobs: the lowest LocalTalk socket, for
// /api/printers, and every one of them, so a StyleWriter whose socket went to LocalTalk is
// offered to no Mac.
static void lt_socks_tell(void)
{
    unsigned mask = 0;
    for (int k = 0; k < ports_count(); k++)
        if (ports_job(k) == PORT_JOB_LOCALTALK) mask |= 1u << k;
    printers_set_lt_port(ports_with(PORT_JOB_LOCALTALK) + 1);
    printers_set_lt_socks(mask);
}

// The socket whose printer the job lock's holder talks to: a job its record's, the port task
// each socket in turn. Under the job lock (or before anything runs). Each socket keeps its own
// state (psock_t), so nothing heard on one is lost by selecting the other; only the printer
// line's calls (serial_out) and the QuickDraw LaserWriter's link follow.
static void printer_sock_select(int k)
{
    if (k == s_psock || !sock_prints(k)) return;
    ESP_LOGD(TAG, "%s selected", port_tag(k));
    serial_out_select(k);
    qd_link_init(&s_qd_cfg[k]);
    s_psock = k;
}

// W-1179: a socket takes the printer job (or leaves it): what was heard on it before is not its
// printer's now, as a printer unplugged and another plugged in. Its line is reported afresh by
// serial_out's line task once it is unparked, and it is looked at.
static void psock_reset(int k)
{
    psock_t *p = &s_ps[k];
    iw_link_t link = p->link;
    uint64_t reset_ms = p->sw_reset_ms;
    *p = (psock_t)PSOCK_INIT;
    p->link = link;                          // a stream cut on its printer is still owed its resync
    p->sw_reset_ms = reset_ms;               // and a StyleWriter just reset is still owed its quiet
    p->last_plain_ms = uptime_ms();
    printers_port_clock_gone(k);
    printers_port_unrecognized(k, 0);
    printer_state_port_line(k, 0);
    look_ask_p(p);
}

// The cable test's pins: the printer line's socket, and the LocalTalk socket's TashTalk.
static void cable_cfg_apply(void)
{
#if CONFIG_AIRWRITER_PIC_CLK_PIN >= 0
    const port_sock_t *pr = ports_sock(s_psock), *lt = ports_sock(ports_with(PORT_JOB_LOCALTALK));
    if (!pr || !lt) return;                  // no cable test then (cable_possible)
    cable_test_cfg_t ct = {
        .tx_pin  = pr->tx,       .rx_pin = pr->rx,
        .invert_tx = AW_INVERT_TX,
        .lt_uart = lt_uart(ports_with(PORT_JOB_LOCALTALK)),  .lt_tx  = lt->pic.clk,
        .lt_rx   = lt->pic.dat,  .lt_cts = lt->lt_cts,
        .lt_mclr = lt->pic.mclr,
        .lt_sock = ports_with(PORT_JOB_LOCALTALK),
        // W-1109: rev 2026.11's handshake legs, by socket; -1 on rev A skips them.
        .hsk_j2_out = CONFIG_AIRWRITER_HSKI_DRV_PIN,     .hsk_j2_in = CONFIG_AIRWRITER_CTS_PIN,
        .hsk_j4_out = CONFIG_AIRWRITER_J4_HSKO_DRV_PIN,  .hsk_j4_in = CONFIG_AIRWRITER_J4_HSKI_PIN,
    };
    cable_test_init(&ct);
#endif
}

// A cable test needs a socket on each job.
static int cable_possible(void)
{
    return s_psock >= 0 && ports_with(PORT_JOB_LOCALTALK) >= 0;
}

// Socket i takes `job`, under the job lock: the printer line kept where it is unless its socket
// leaves the job (then the other printing socket's, or none), its LocalTalk node parked, the
// cable test's pins, and the job saved so a restart keeps it. The other socket keeps its job.
// Then sock_job_moved, once the lock is given back.
static void sock_job_move(int i, port_job_t job, const char *why)
{
    int other = 1 - i;
    ESP_LOGW(TAG, "port %d: %s, was %s (%s)", i + 1, ports_job_name(job),
             ports_job_name(ports_job(i)), why);
    xSemaphoreTake(s_lt_mx, portMAX_DELAY);      // no node starts until the socket has its job
    if (job == PORT_JOB_LOCALTALK) {
        // The printer line goes to the other socket if that one prints; with both on
        // LocalTalk none is selected, and nothing is sent to a printer until one prints again.
        if (s_psock == i && sock_prints(other)) printer_sock_select(other);
        else if (s_psock == i) s_psock = -1;
        // Listening on its socket until LocalTalk is heard there or its sense is held clear
        // (sock_detect lets it): set before the socket reads as LocalTalk's.
        localtalk_set_hold(i, 1);
        ports_hw(i, PORT_JOB_LOCALTALK);
        psock_reset(i);
    } else {
        localtalk_park(i);
        psock_reset(i);                          // before its line reports, so nothing is lost
        ports_hw(i, PORT_JOB_PRINTER);
        if (s_psock < 0) printer_sock_select(i);
    }
    xSemaphoreGive(s_lt_mx);
    settings_save_port_job(i, job);
    cable_cfg_apply();
    lt_socks_tell();
}

// What follows a socket's move to `job`, without the job lock, which printers_changed takes.
static void sock_job_moved(port_job_t job)
{
    printers_changed();                      // each socket's family, the panel, what Macs see
    // Its node starts on its socket now, or comes back to it, if it is wanted; else its PIC is
    // only asked, for the card.
    if (job == PORT_JOB_LOCALTALK) lt_roles_apply();
    lt_go("its port changed", 1);
    port_push(printer_state_view().state);
}

// Both, for the port task: 0, or -1 when something held the job lock, which it never waits for.
static int sock_job_set(int i, port_job_t job, const char *why)
{
    if (!ports_either() || i < 0 || i >= ports_count() || ports_job(i) == job) return 0;
    if (xSemaphoreTake(s_job_lock, 0) != pdTRUE) return -1;
    sock_job_move(i, job, why);
    xSemaphoreGive(s_job_lock);
    sock_job_moved(job);
    return 0;
}

// What each socket shows, for port_detect_core: its handshake and clock, LocalTalk frames on a
// LocalTalk socket, framing errors and breaks on a printer socket with no printer showing, and
// W-1185 its port sense. And whether each LocalTalk socket may send: once its sense is held
// clear or LocalTalk has been heard on it, and never while its sense holds a printer, since
// frames sent into a printer print as junk, selected or not.
static pd_t     s_pd;
static int      s_pd_on;

// A printer socket's sense went clear: its printer lost power, or its cable was pulled. A
// printer coming back has forgotten the page and takes where the paper is for top of form, so
// the next job owes it no form feed (iw_link_power_lost). An ImageWriter job that has sent
// bytes ends now: carried on after the printer returned, the rest of a strip would print as
// text. A job that has sent nothing waits for the printer as before. StyleWriters and
// QuickDraw LaserWriters find a printer gone in their own sessions.
static void sock_power_lost(int k)
{
    if (ports_job(k) != PORT_JOB_PRINTER) return;
    s_ps[k].power_lost = 1;
    int iw = s_lt_owns || (s_test_running && !s_sw_test_running) ||
             (s_ipp_owns && s_job_fam == PR_FAM_NONE);    // NONE: the ImageWriter's pipeline
    if (!iw || !job_on(k) || !s_ps[k].link.started) return;
    ESP_LOGW(TAG, "the printer%s lost power mid-job; the job ends here", port_on_tag(k));
    serial_out_set_abort(1);            // the write waiting on it fails, as a stall does
    if (s_ipp_owns) job_pipe_abort();
}

// W-1185: a node's frame may go out unless its socket's sense holds a printer with power, from
// the moment it does, not at sock_detect's next check (localtalk_set_gate).
static int sock_sense_clear(int sock)
{
    return ports_sense(sock) != PD_SENSE_PRINTER;
}
static uint32_t s_pd_frames[PD_SOCKS];      // each socket's own count (localtalk_frames)
static uint8_t  s_pd_sense[PD_SOCKS];       // each socket's sense as last logged

static void sock_detect(void)
{
    uint32_t now = uptime_ms();
    if (!s_pd_on) {
        pd_init(&s_pd, ports_count(), now);
        for (int i = 0; i < ports_count() && i < PD_SOCKS; i++)
            pd_start(&s_pd, i, (uint8_t)ports_job(i), s_set.port_heard[i]);
        for (int i = 0; i < PD_SOCKS; i++) s_pd_frames[i] = localtalk_frames(i);
        s_pd_on = 1;
    }
    uint32_t seq = s_ct_seq, heard[PD_SOCKS];
    for (int i = 0; i < PD_SOCKS; i++) {
        uint32_t ct_frames = s_ct_frames[i], frames = localtalk_frames(i);
        if ((seq & 1) || seq != s_ct_seq) s_pd_frames[i] = frames;    // a cable test's own
        else if ((int32_t)(ct_frames - s_pd_frames[i]) > 0) s_pd_frames[i] = ct_frames;   // counted up to a test's end
        heard[i] = (int32_t)(frames - s_pd_frames[i]) > 0 ? frames - s_pd_frames[i] : 0;
        s_pd_frames[i] = frames;
    }
    int idle = !job_busy() && !s_printing;
    pd_in_t in[PD_SOCKS] = { 0 };
    for (int i = 0; i < ports_count() && i < PD_SOCKS; i++) {
        const port_sock_t *ps = ports_sock(i);
        int hz;
        in[i] = (pd_in_t){
            .job = (uint8_t)ports_job(i), .fixed = s_set.port_set[i] != SET_PORT_AUTO,
            .can_print = ps->can_print, .can_lt = ps->can_lt,
            .ready = (uint8_t)serial_out_clear_of(i), .clocked = (uint8_t)serial_out_clock_of(i, &hz),
        };
        if (in[i].job == PORT_JOB_LOCALTALK)             // its own node's count, its own network's
            in[i].frames = heard[i] && localtalk_running(i) ? 1 : 0;
        else
            in[i].silent = printers_port_heard(i) == PR_HEARD_NONE;
        in[i].sense = ports_sense(i);
        if (in[i].sense != s_pd_sense[i]) {
            ESP_LOGI(TAG, "%s's sense: %s, was %s", port_tag(i), pd_sense_name(in[i].sense),
                     pd_sense_name(s_pd_sense[i]));
            if (in[i].sense == PD_SENSE_CLEAR && s_pd_sense[i] == PD_SENSE_PRINTER)
                sock_power_lost(i);
            s_pd_sense[i] = in[i].sense;
        }
        // The junk is read under the job lock: a question in flight is reading that UART.
        if (idle && in[i].job == PORT_JOB_PRINTER && !in[i].clocked &&
            (!in[i].ready || in[i].silent) &&
            xSemaphoreTake(s_job_lock, 0) == pdTRUE) {
            int n = serial_out_junk_of(i);
            xSemaphoreGive(s_job_lock);
            in[i].junk = (uint8_t)(n > 255 ? 255 : n);
        }
    }
    pd_act_t a;
    int moved = 0;
    if (pd_tick(&s_pd, in, now, idle, &a) && sock_job_set(a.sock, (port_job_t)a.job,
                                                          pd_why_name(a.why)) == 0) {
        pd_applied(&s_pd, &a, uptime_ms());
        moved = 1;                           // sock_job_set left LocalTalk listening
    }
    for (int i = 0; i < ports_count() && i < PD_SOCKS; i++) {
        uint8_t h = (uint8_t)pd_heard(&s_pd, i);
        if (h == s_set.port_heard[i]) continue;
        s_set.port_heard[i] = h;
        settings_save_port_heard(i, h);
    }
    for (int i = 0; !moved && i < ports_count() && i < PD_SOCKS; i++)
        if (ports_job(i) == PORT_JOB_LOCALTALK) localtalk_set_hold(i, !pd_may_send(&s_pd, in, i, now));
}

// Between the port task's questions: a socket set to a job (/api/general's port1, port2) takes
// it once no job holds the lock; the others follow what is plugged into them.
static void sock_jobs_tick(void)
{
    if (!ports_either()) return;
    for (int i = 0; i < ports_count(); i++) {
        uint8_t set = s_set.port_set[i];
        port_job_t want = set == SET_PORT_PRINTER ? PORT_JOB_PRINTER
                        : set == SET_PORT_LOCALTALK ? PORT_JOB_LOCALTALK : PORT_JOB_NONE;
        if (want != PORT_JOB_NONE && ports_job(i) != want) sock_job_set(i, want, "its setting");
    }
    sock_detect();
}

// ----------------------------------------------------------------- main

// Runs on printer_state's poll task, once per change of display state.
// W-1088: the port printer's own state, for AirPrint and old Macs. The panel's
// machine follows the box while idle (box_ready) and
// a LaserWriter during its job; the port's printer is offline when its own line
// is down, whatever else is ready.
// W-1179: socket k's. A job on the other socket is to this one as a LaserWriter's job always
// was: the box's state shows through only where this socket's printer is up.
static ps_state_t port_state(int k, ps_state_t box)
{
    const psock_t *p = &s_ps[k];
    if (job_on(k)) return box;                         // the machine follows the port's line
    if (p->iw_ready == 0) return PS_OFFLINE;
    if (p->iw_ready < 0) return box;                   // not heard from yet
    // W-1116: an ImageWriter's line is up but ESC ? has not named its model yet: offline on the
    // phone until the answer is in (port_live reads the same), so Ready appears with the answer.
    if (port_line_speaks(p) && !p->iw_named) return PS_OFFLINE;
    return box == PS_OFFLINE || box == PS_ATTENTION ? PS_READY : box;
}

// An ImageWriter whose line is down, idle: off, unplugged or deselected. Offline is a status
// name alone, page and phone (Wells, 2026-10-31); what to check is the wiki's.
static const char IW_OFFLINE_WORDS[] = "Offline";

// What the port's own state is, in the words of a port record's family, for its slot: an
// ImageWriter's line, or what a StyleWriter said itself (no paper, a jam, the cartridge, the
// cover..., sw_status.c's words; it has no SELECT; nothing before it has answered, so
// nothing is claimed). `st` is the port's state for the panel (port_state).
static void port_push_own(const psock_t *p, int slot, int kind, ps_state_t st)
{
    if (kind == PR_KIND_STYLEWRITER) {
        sw_ipp_t w = sw_state_ipp(p->sw_state);
        if (p->iw_ready < 0 || !w.reason) ipp_server_set_state_for(slot, NULL, NULL, 0, 0);
        else ipp_server_set_state_for(slot, w.reason, w.message, 1, 0);
        return;
    }
    if (kind == PR_KIND_QDLASER) {
        // W-1102: what the 300 said. Waiting for a sheet in the manual slot is a report, not a
        // stop: the job goes on as soon as one goes in.
        qd_state_t q = p->qd_state;
        qd_ipp_t w = qd_state_ipp(q);
        if (p->iw_ready < 0 || !w.reason) ipp_server_set_state_for(slot, NULL, NULL, 0, 0);
        else ipp_server_set_state_for(slot, w.reason, w.message, q != QDS_MANUAL, 0);
        return;
    }
    // SPEC.md 3.9: a stall mid-job becomes a real alert on the phone.
    // Mid-job stall: media-empty, the real "out of paper" alert. The -error
    // suffix (RFC 8011 5.4.12) says it outright: a stopped printer MUST carry
    // an error reason, and a bare one is only "assumed" to be one.
    // Idle and not ready: printer off, unplugged or deselected: the registered
    // "other", which on a stopped printer reads as an error all the same.
    // (offline-report is CUPS's keyword, not the IANA registry's: it is kept
    // for a record whose port is another's, W-1116's port_push_offline, so a
    // phone that reads reasons can tell the two apart; the words are the same.)
    if (st == PS_ATTENTION)
        ipp_server_set_stopped_for(slot, "media-empty-error", "Needs attention: check paper and SELECT");
    else if (st == PS_OFFLINE)
        ipp_server_set_stopped_for(slot, "other", IW_OFFLINE_WORDS);
    else
        ipp_server_set_stopped_for(slot, NULL, NULL);
}

// What a port record's printer says while it is not the one on the port (W-1116): offline,
// in its family's own offline words whether nothing answers, another printer is connected
// or a Something else record is listed (one kind of Offline, Wells 2026-10-31: the words
// never say why); the reason is `offline-report` while the port is another's
// (PR_PORT_SAY_TAKEN), the family's own with nothing answering. It offers no colour unless
// its model could: the ribbon or cartridge read was another printer's.
static void port_push_offline(int slot, int kind, int model, int say)
{
    if (!colour_offered(kind, model)) ipp_server_set_colour_for(slot, 0);
    ipp_server_set_supply_for(slot, IPP_SUPPLY_NONE);
    int taken = say == PR_PORT_SAY_TAKEN;
    if (kind == PR_KIND_STYLEWRITER) {
        sw_ipp_t w = sw_state_ipp(SWS_OFFLINE);
        ipp_server_set_stopped_for(slot, taken ? "offline-report" : w.reason, w.message);
    } else if (kind == PR_KIND_QDLASER) {
        qd_ipp_t w = qd_state_ipp(QDS_OFFLINE);
        ipp_server_set_stopped_for(slot, taken ? "offline-report" : w.reason, w.message);
    } else {
        ipp_server_set_stopped_for(slot, taken ? "offline-report" : "other", IW_OFFLINE_WORDS);
    }
}

// What a Mac's Supply Levels panel says is in the port's printer (W-1137): the ribbon or
// cartridge last read, while the printer is there. `st` is port_state's: a StyleWriter out of
// paper or ink is offline by that, but still answers, and its ink row has to say so. An
// original ImageWriter never says its ribbon, so the socket's ribbon is another printer's and
// nothing is claimed.
static ipp_supply_t port_supply(const psock_t *p, int kind, int model, ps_state_t st)
{
    if (kind == PR_KIND_QDLASER) return IPP_SUPPLY_NONE;   // W-1102: nothing is claimed about toner
    int gone = kind == PR_KIND_STYLEWRITER ? p->sw_state == SWS_OFFLINE : st == PS_OFFLINE;
    if (gone || p->ribbon == IW_RIBBON_UNKNOWN) return IPP_SUPPLY_NONE;
    int colour = p->ribbon == IW_RIBBON_COLOUR && colour_offered(kind, model);
    if (kind == PR_KIND_STYLEWRITER) return colour ? IPP_SUPPLY_COLOUR_INK : IPP_SUPPLY_BLACK_INK;
    if (!colour_offered(kind, model)) return IPP_SUPPLY_NONE;
    return colour ? IPP_SUPPLY_COLOUR_RIBBON : IPP_SUPPLY_BLACK_RIBBON;
}

// What phones and Macs are told about the printer port: every port record on AirPrint, by
// its slot (W-1116): the printer on the port its own state and the colour it offers (the
// ribbon or cartridge last read), every other port record offline; and the status word the
// AppleTalk nodes answer. Small on the stack: the 4 KB tasks call it (the port task, a
// StyleWriter session's).
// W-1179: each record's own socket; a socket doing LocalTalk holds no printer, so its records
// are offline. The AppleTalk nodes' word is the socket's a vintage Mac's job would go to.
static void port_push(ps_state_t box)
{
    printers_port_slot_t ps[PR_MAX];
    int n = printers_port_slots(ps, PR_MAX);
    for (int i = 0; i < n; i++) {
        const printers_port_slot_t *s = &ps[i];
        int k = s->sock < PORTS_MAX ? s->sock : 0;
        if (s->say == PR_PORT_SAY_OWN && sock_prints(k)) {
            const psock_t *p = &s_ps[k];
            ps_state_t st = port_state(k, box);
            port_push_own(p, s->slot, s->kind, st);
            ipp_server_set_colour_for(s->slot, p->ribbon == IW_RIBBON_COLOUR &&
                                               colour_offered(s->kind, s->model));
            ipp_server_set_supply_for(s->slot, port_supply(p, s->kind, s->model, st));
        } else {
            port_push_offline(s->slot, s->kind, s->model,
                              s->say == PR_PORT_SAY_OWN ? PR_PORT_SAY_OFFLINE : s->say);
        }
    }
    // W-1186: with no printer socket the ImageWriter the nodes answer as is offline.
    int iw = lt_sock();
    ps_state_t st = iw >= 0 ? port_state(iw, box) : PS_OFFLINE;
    for (int k = 0; k < ports_count(); k++) localtalk_set_status(k, lt_status(st, at_link_of_sock(k)));
    ethertalk_set_status(lt_status(st, AT_LINK_TUNNEL), lt_status(st, AT_LINK_ZONE),
                         lt_status(st, AT_LINK_RADIO));
}

// printers_cfg_t.placed: a record was put on AirPrint, moved or taken off, perhaps after the
// job that held its slot: its slot starts with no state, so every port slot is told again.
static void port_placed(void)
{
    port_push(printer_state_view().state);
}

static void on_ps_change(const ps_view_t *v)
{
    ESP_LOGI(TAG, "state -> %s", ps_name(v->state));
    if (s_boot_reset && v->state != PS_BOOTING) {
        s_boot_reset = 0;
        led_grid_action(LG_ACT_RESET_CONFIRM, 0);
    }
    port_push(v->state);
}

// ------------------------------------------------------- firmware updates
// fw_update borrows the job lock: an update holds it to the restart (W-1048).

static int     fwu_waiting(void)    { return s_job_waiting; }
static void    fwu_wait_clear(void) { s_job_waiting = 0; }
static int64_t fwu_last_job(void)   { return s_last_job_s; }

static void fwu_start(int setup_mode)
{
    fw_update_cfg_t fc = {
        .try_lock = job_lock_try, .unlock = job_lock_give, .job_on = real_job_on,
        .job_waiting = fwu_waiting, .job_waiting_clear = fwu_wait_clear,
        .last_job_s = fwu_last_job, .setup_mode = setup_mode, .auto_on = s_set.auto_update,
        .job_busy = job_busy,
        // W-1161: the board as the statistics report names it.
        .board = AW_BOARD_2026_11 && s_board_lc ? BOARD_NAME "-lc" : BOARD_NAME,
    };
    ESP_ERROR_CHECK(fw_update_start(&fc));
}

void app_main(void)
{
    // Before anything else: U9's level-shifter input has no pull, so from
    // power-on until this line the LED chain sees noise (a brief flicker at
    // boot is expected on rev A; rev B adds a 100k pulldown on U9.2). It must
    // run before wifi_start() especially -- the join loop can block for 60s.
    // Compile-time guard: the pin is -1 on a devkit with no strip.
#if CONFIG_AIRWRITER_LED_DATA_PIN >= 0
    gpio_config_t led_clamp = {
        .pin_bit_mask = 1ULL << CONFIG_AIRWRITER_LED_DATA_PIN,
        .mode         = GPIO_MODE_OUTPUT,
    };
    gpio_set_level(CONFIG_AIRWRITER_LED_DATA_PIN, 0);
    gpio_config(&led_clamp);
#endif
    // As early as it can be: everything after this reaches the log (W-1136).
    logbook_start(job_busy, reset_name(esp_reset_reason()));
    // IO4 runs through R15 to the PIC's RA1, TashTalk's UART receive. Left
    // floating, TashTalk can decode noise as host commands and put garbage
    // on a LocalTalk bus. High is the UART idle level; low would be a break.
    // pic_prog borrows the pin for a flash and hands it back as a pulled-up
    // input; a LocalTalk UART driver will own it once that lands. Off the S3
    // the default is -1; a devkit wired to a breadboard PIC sets its own pin
    // and gets the same clamp.
#if CONFIG_AIRWRITER_PIC_CLK_PIN >= 0
    gpio_config_t lt_tx_clamp = {
        .pin_bit_mask = 1ULL << CONFIG_AIRWRITER_PIC_CLK_PIN,
        .mode         = GPIO_MODE_OUTPUT,
    };
    gpio_set_level(CONFIG_AIRWRITER_PIC_CLK_PIN, 1);
    gpio_config(&lt_tx_clamp);
#endif
    // The SP3232's driver inputs have no pull-ups and must be tied: a floating
    // CMOS input can idle at threshold, on the chip that carries the CTS
    // receiver. Low asserts the port's handshake out. J2's: IO35 on rev A
    // (T1OUT reaches only R9, DNP), IO47 on rev 2026.11 (to J2.1). J4's, rev
    // 2026.11 only: IO13. The bootloader hook drove them low already; this
    // keeps them so once the app owns the pins.
#if CONFIG_AIRWRITER_HSKI_DRV_PIN >= 0
    gpio_config_t hski_clamp = {
        .pin_bit_mask = 1ULL << CONFIG_AIRWRITER_HSKI_DRV_PIN,
        .mode         = GPIO_MODE_OUTPUT,
    };
    gpio_set_level(CONFIG_AIRWRITER_HSKI_DRV_PIN, 0);
    gpio_config(&hski_clamp);
#endif
#if CONFIG_AIRWRITER_J4_HSKO_DRV_PIN >= 0
    gpio_config_t j4_hsko_clamp = {
        .pin_bit_mask = 1ULL << CONFIG_AIRWRITER_J4_HSKO_DRV_PIN,
        .mode         = GPIO_MODE_OUTPUT,
    };
    gpio_set_level(CONFIG_AIRWRITER_J4_HSKO_DRV_PIN, 0);
    gpio_config(&j4_hsko_clamp);
#endif
#if CONFIG_AIRWRITER_J2_SENSE_PIN >= 0 && CONFIG_AIRWRITER_J4_SENSE_PIN >= 0
    // W-1185: the port sense pins inputs with their pull-ups from here, so an RS-232 printer
    // pulling one below ground holds it at 0 to -0.35 V, not near -0.4 V on the pad's diode.
    // gpio_config selects the GPIO function: IO39 leaves reset as JTAG's MTCK. The LC fits
    // no sense parts, and its lines just read high. ports_sense_start reads them.
    gpio_config_t sense_pins = {
        .pin_bit_mask = 1ULL << CONFIG_AIRWRITER_J2_SENSE_PIN | 1ULL << CONFIG_AIRWRITER_J4_SENSE_PIN,
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&sense_pins);
#endif
#if CONFIG_AIRWRITER_BOARD_REV_A && CONFIG_IDF_TARGET_ESP32S3
    // Rev A's S1, a bank of eight DIP switches, is still fitted, but nothing
    // reads it. Its legs go straight to GND, and IO39-42 come out of reset in
    // their JTAG function, where MTDO (IO40) is a driven output that a switch
    // left on would short. gpio_config selects the plain GPIO function and
    // turns each pad off, so a switch in either position draws nothing. Do not
    // "simplify" this to gpio_reset_pin or per-pin calls that skip the func-sel.
    gpio_config_t s1_park = {
        .pin_bit_mask = 1ULL << 38 | 1ULL << 39 | 1ULL << 40 | 1ULL << 41 |
                        1ULL << 42 | 1ULL << 47 | 1ULL << 21 | 1ULL << 13,
        .mode         = GPIO_MODE_DISABLE,
    };
    gpio_config(&s1_park);
#endif

    // Before anything that can call doc_begin or print a test page: the test button's
    // poll task starts soon and a press must not race the lock into existence.
    s_job_lock = xSemaphoreCreateBinary();
    xSemaphoreGive(s_job_lock);             // created empty; start it free
    s_offers_mx = xSemaphoreCreateMutex();
    s_lt_mx = xSemaphoreCreateMutex();

    read_straps();

    ps_timing_t tm = PS_TIMING_DEFAULT;
    tm.stall_attention_ms = CONFIG_AIRWRITER_STALL_TIMEOUT * 1000u;
    tm.boot_ms = LG_BOOT_MS;
    tm.boot_out_ms = LG_SPIN_OUT_MS;
    printer_state_start(&tm, on_ps_change);
    // After the clamp above: the RMT driver takes IO48 over from here, and
    // by the first frame the line is driven, never floating.
    ESP_ERROR_CHECK(led_grid_start(s_board_lc));

    ESP_LOGI(TAG, "AirWriter starting after %s reset, %u bytes free",
             reset_name(esp_reset_reason()), (unsigned)esp_get_free_heap_size());
    memdiag_start();                        // W-1094: what holds internal RAM (/api/mem)
    chip_temp_start();                      // the chip's own temperature (/api/status)
    if (bootloader_common_get_rtc_retain_mem_factory_reset_state()) {
        logbook_clear();
        ESP_LOGW(TAG, "power-up reset by the bootloader: settings erased, known-good firmware");
        s_boot_reset = 1;
    }

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    // W-1156: the password, from the chip, the build or NVS, before anything
    // that serves a page or opens the setup network.
    ESP_ERROR_CHECK(auth_init());

    // Default hostname imagewriter-XXXX, the last two MAC bytes. SPEC.md 3.2.
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s_suffix, sizeof s_suffix, "%02x%02x", mac[4], mac[5]);
    settings_load(&s_set, s_suffix);
    logbook_set_names(s_set.ssid, s_set.hostname);
    // W-1088: a board's first boot on the printer list. One set up before
    // (Wi-Fi saved, no list) keeps its host name, and its records are made
    // from what it had; a new one is airwriter-xxxx.
    // Rev 2026.11 has no board from before the list, so Wi-Fi saved there
    // (a bench sdkconfig's) is still a new board.
#if CONFIG_AIRWRITER_BOARD_2026_11
    int has_wifi = 0;
#else
    int has_wifi = s_set.ssid[0] != 0;
#endif
    int updated = has_wifi && !printers_stored();
    settings_first_boot(pr_default_host_fmt(has_wifi), s_suffix);
    settings_load(&s_set, s_suffix);
    logbook_set_names(s_set.ssid, s_set.hostname);
    led_grid_set_gamer(s_set.rainbow);
    jobs_init();                        // before any job can start
    ESP_ERROR_CHECK(stats_start(s_set.stats, job_busy));    // W-1161: before any job can end
    printers_cfg_t pc = {
        .epoch = CONFIG_AIRWRITER_LASER_UUID_EPOCH, .updated_board = updated,
        .legacy = { .model = s_set.model, .name = s_set.name, .airprint = s_set.airprint,
                    .dither = s_set.dither, .gain = s_set.gain, .top_margin = s_set.top_margin,
                    .ribbon = s_set.ribbon },
        .port_sink = { .claim = port_claim, .begin = doc_begin, .data = doc_data, .end = doc_end,
                       .cancel = doc_cancel, .ctx = NULL },
        .at_sink   = { .claim = doc_claim, .begin = laser_doc_begin, .data = doc_data,
                       .end = laser_doc_end, .cancel = laser_doc_cancel },
        .port_live = port_live, .port_job = port_job, .port_screen = port_screen, .look = printers_look,
        .changed = printers_changed, .placed = port_placed,          // W-1116: placed
        .port_model = port_model_changed,                            // W-1116: R10's re-ask
        .clean = sw_clean_web, .confirm_sw = sw_confirm_queue,      // W-1103
        .n_ports = AW_BOARD_2026_11 && !s_board_lc ? 2 : 1,   // W-1179
        .port_names = AW_BOARD_2026_11,
    };
    memcpy(pc.mac, mac, sizeof pc.mac);
    ESP_ERROR_CHECK(printers_start(&pc));
    for (int k = 0; k < PORTS_MAX; k++)    // W-1103: whose answers are each socket's state
        s_ps[k].fam = port_fam_norm(printers_port_family(k));
    if (updated && !s_set.airprint) {
        // W-1079's switch was the ImageWriter's alone: its record took it as
        // Share, and the switch is now the whole box's.
        settings_save_switches(1, -1);
        s_set.airprint = 1;
    }
    {
        char dither[sizeof s_set.dither];
        int gain;
        if (!printers_port_screen(0, dither, sizeof dither, &gain)) {
            snprintf(s_set.dither, sizeof s_set.dither, "%s", dither);
            s_set.gain = (uint8_t)gain;
        }
        // The Chooser's name and mDNS's default instance: the port's one ImageWriter for
        // vintage Macs (W-1116: the oldest ImageWriter record's, fixed across swaps), else
        // the oldest port record's, else AirWriter.
        printers_chooser_name(s_set.queue, sizeof s_set.queue);
    }
    s_ps[0].ribbon = s_set.ribbon;     // W-1179: port 1's is the one kept
    // Wi-Fi saved before this restart: green greets the join (W-1049).
    if (settings_take_wifi_fresh()) printer_state_post(PS_EV_WIFI_FRESH);
    ota_health_start(s_set.ssid[0] != 0);
    snprintf(s_saved_model, sizeof s_saved_model, "%s", s_set.model);
    snprintf(s_saved_name, sizeof s_saved_name, "%s", s_set.name);
    snprintf(s_saved_host, sizeof s_saved_host, "%s", s_set.hostname);
    // W-1179: each socket's job, before LocalTalk starts on its socket and the printer lines
    // come up below.
    {
        port_job_t jobs[PORTS_MAX];
        for (int i = 0; i < PORTS_MAX; i++) jobs[i] = sock_job_saved(i);
        ports_init(s_board_lc, jobs);
        s_psock = ports_with(PORT_JOB_PRINTER);
        s_job_sock = s_psock > 0 ? s_psock : 0;
        lt_socks_tell();
        // W-1179: on rev 2026.11 the node starts listening, sending nothing until sock_detect
        // has seen its socket: LocalTalk heard there, or heard before the restart and no
        // printer showing since, or W-1185 its sense held clear. Frames sent into a printer
        // print as junk.
        for (int i = 0; ports_either() && i < PORTS_MAX; i++) localtalk_set_hold(i, 1);
        ports_sense_start(localtalk_tx_at);      // W-1185: rev 2026.11's full board alone
        localtalk_set_gate(sock_sense_clear);
    }
    // W-1193: the port a Mac's own StyleWriter driver prints through, before any link starts.
    static const at_swa_port_t swa_port = {
        .busy = swa_port_busy, .claim = swa_port_claim, .unclaim = swa_port_unclaim,
        .begin = swa_port_begin, .open = swa_port_open, .write = swa_port_write,
        .flush = swa_port_flush, .read = swa_port_read, .close = swa_port_close,
        .rename = swa_port_rename,
    };
    at_swa_init(&swa_port);
    // W-1301: and the one its LaserWriter 300 driver prints through.
    static const at_lws_port_t lws_port = {
        .claim = lws_port_claim, .unclaim = lws_port_unclaim, .room = lws_port_room,
        .begin = lws_port_begin, .done = lws_port_done,
    };
    at_lws_init(&lws_port);
    // The cables' offers, kept for each node's start: after the sockets are known (the offers
    // are per socket, W-1186), before any node starts.
    offers_apply();
#if CONFIG_AIRWRITER_PIC_CLK_PIN >= 0 && CONFIG_AIRWRITER_PIC_DAT_PIN >= 0
    tashtalk_install();
#endif
#if CONFIG_AIRWRITER_LT_BENCH
    lt_start("bench build");
    if (s_set.lt_port == 0) lt_roles_apply();
#endif
    if (s_set.lt_port == 1) lt_start("the settings page");
    // W-1081: off or not, the card says whether the PIC can run the port.
    lt_go("boot", 1);

    raster_selftest();
    // W-1082: no ImageWriter and a LaserWriter shared: the panel follows the
    // LaserWriter from the first report, not J2's line.


    ht_algo_t algo;
    if (ht_algo_from_name(s_set.dither, &algo)) algo = HT_ATKINSON;

    // W-1179: a printer line on each socket that can print (J2's on
    // UART1, rev 2026.11's J4 on UART0), parked where the socket does LocalTalk. The printer
    // port is the first socket doing the printer job.
    for (int i = 0; i < ports_count(); i++) {
        const port_sock_t *ps = ports_sock(i);
        if (!ps->can_print) continue;
        serial_out_cfg_t ser = {
            .uart_num        = ps->uart,
            .tx_pin          = ps->tx,
            .rx_pin          = ps->rx,
            .cts_pin         = ps->hski,
            .baud            = CONFIG_AIRWRITER_BAUD,
            .invert_tx       = AW_INVERT_TX,
            .invert_rx       = AW_INVERT_RX,
            .invert_cts      = AW_INVERT_CTS,
            .stall_abort_s   = CONFIG_AIRWRITER_STALL_ABORT,
            .on_line         = sock_line,
            .on_clock        = sock_clock,     // W-1102
            .on_line_ctx     = (void *)(intptr_t)i,
            .loopback        = i == 0 ? AW_LOOPBACK : 0,
            .start_parked    = ports_job(i) != PORT_JOB_PRINTER,
        };
        // W-1102: the 300's link, on this socket's pins; it touches nothing until a question
        // opens it.
        s_qd_cfg[i] = (qd_link_cfg_t){ .uart_num = ps->uart, .tx_pin = ps->tx, .rx_pin = ps->rx,
                                       .clk_pin = ps->hski, .invert_tx = AW_INVERT_TX };
        ESP_ERROR_CHECK(serial_out_init_port(i, &ser));
    }
    if (s_psock >= 0) {
        serial_out_select(s_psock);
        qd_link_init(&s_qd_cfg[s_psock]);
    }
    cable_cfg_apply();
    // W-1103: the StyleWriter's line, over the port serial_out just brought up.
    stylewriter_cfg_t swc = { .record_is_sw = sw_record_is_sw, .unheard = sw_job_unheard, .state = sw_state_cb,
                              .cart = sw_cart_seen, .cancelled = sw_cancelled,
                              .swapped = sw_swapped, .reset_sent = sw_reset_sent_cb,
                              .odd = sw_odd_cb };
    stylewriter_start(&swc);
    static const qdlaser_cfg_t qdc = { .state = qd_state_cb, .cancelled = sw_cancelled,
                                       .page = qd_page_cb };
    qdlaser_start(&qdc);
    // 4 KB: a ribbon change saves to NVS and re-announces mDNS from here; the StyleWriter's
    // questions and its model and cartridge saves run here too.
    xTaskCreate(kick_task, "kick", 4096, NULL, 3, &s_kick_handle);

    job_pipe_cfg_t pipe = { .out = printer_out, .dither = algo, .gain = s_set.gain,
                            .top_margin = s_set.top_margin,
                            .done = pipe_done, .colour_ok = colour_ok,
                            .page_out = pipe_page_out };
    ESP_ERROR_CHECK(job_pipe_init(&pipe));

    // Before wifi_start, which can block up to 60s joining.
    test_button_cb_t btn_cb = { .on_tap = test_button, .on_hold = on_hold,
                                .on_poll = tap_look };
    ESP_ERROR_CHECK(test_button_start(&btn_cb));

    // No credentials, or they no longer work: become an access point and let
    // the user fix it from a phone. This is the only path a person who did not
    // build the firmware can take.
    // Joining only when there is a network to try: setup mode after it is a
    // failed join, which the panel opens with two red pulses (W-1049).
    if (s_set.ssid[0]) printer_state_post(PS_EV_WIFI_JOINING);
    wifi_init();
    if (!s_set.ssid[0] || wifi_start() != ESP_OK) {
        char ap[32];
        snprintf(ap, sizeof ap, "AirWriter-%s", s_suffix);
        s_ap_mode = 1;
        strncpy(s_ip, "192.168.4.1", sizeof s_ip - 1);
        printer_state_post(PS_EV_WIFI_SETUP_AP);

        if (!s_set.ssid[0]) ESP_LOGW(TAG, "no wi-fi credentials stored");
        else                ESP_LOGW(TAG, "could not join \"%s\"", s_set.ssid);

        ESP_ERROR_CHECK(esp_event_handler_instance_register(
            WIFI_EVENT, WIFI_EVENT_AP_STACONNECTED, ap_event, NULL, NULL));
        ESP_ERROR_CHECK(esp_event_handler_instance_register(
            WIFI_EVENT, WIFI_EVENT_AP_STADISCONNECTED, ap_event, NULL, NULL));
        ESP_ERROR_CHECK(net_provision_start(ap, auth_password()));
        ota_health_set(OH_AP_UP, 1);
        fwu_start(1);
        webui_cfg_t wcfg = { .status_json = status_json, .general_saved = general_saved, .captive = 1,
                              .restart = web_restart, .erase = web_erase, .test_page = web_test_page,
                              .localtalk_flash = localtalk_flash,
                              .lt_json = lt_json, .lt_job = lt_job, .lt_echo = lt_echo, .sw_job = sw_job,
                              .cable_test = cable_web,     // no EtherTalk: the zone stays off the open AP
                              .printers_json = printers_web_json, .printers_post = printers_web_post,
                              .jobs_post = web_jobs_post };
        ESP_ERROR_CHECK(webui_start(&wcfg));
        ota_health_set(OH_WEB_UP, 1);
        // W-1088: setup shows what is plugged in before there is Wi-Fi: the
        // port answers as its line comes up, and the cable is looked on at once.
        laser_cfg_t lc = { .version = esp_app_get_description()->version, .first_look_ms = 0,
                           .links = laser_links, .found = laser_found, .queried = laser_queried,
                           .changed = laser_changed, .relay = laser_relay };
        if (laser_start(&lc) == ESP_OK) printers_apply();

        for (;;) { vTaskDelay(pdMS_TO_TICKS(1000)); logbook_tick(); chip_temp_sample(); }
    }

    ipp_server_cfg_t cfg = {
        .queue_name   = s_set.queue,
        .hostname     = s_set.hostname,
        .port         = 631,
        .port_printer = printers_port_ipp(),        // W-1088: as its record says
        .on_job_op    = on_activity,
        .colour       = s_ps[0].ribbon == IW_RIBBON_COLOUR && ribbon_offered(),
    };
    ipp_server_set_airprint(s_set.airprint);          // W-1079
    ESP_ERROR_CHECK(ipp_server_start(&cfg));
    // The ribbon or the line may have been read while the server started; push what they are.
    port_push(printer_state_view().state);
    ota_health_set(OH_IPP_UP, 1);
    // wifi_start returned joined, before this could hear the join.
    fwu_start(0);
    fw_update_net_up();

    webui_cfg_t wcfg = { .status_json = status_json, .general_saved = general_saved, .captive = 0,
                          .restart = web_restart, .erase = web_erase, .test_page = web_test_page,
                          .localtalk_flash = localtalk_flash,
                          .lt_json = lt_json, .lt_job = lt_job, .lt_echo = lt_echo, .sw_job = sw_job,
                          .cable_test = cable_web, .et_json = et_json,
                          .et_settings_get = et_settings_get, .et_settings_set = et_settings_set,
                          .laser_json = laser_web_json,
                          .printers_json = printers_web_json, .printers_post = printers_web_post,
                              .jobs_post = web_jobs_post };
    computers_init(ports_count() > 1);          // W-1299: before the page can ask for them
    ESP_ERROR_CHECK(webui_start(&wcfg));
    ota_health_set(OH_WEB_UP, 1);
    et_start();
    offers_apply();

    // W-1082, W-1088: the printers on AppleTalk, each shared on its own slot.
    laser_cfg_t lc = { .version = esp_app_get_description()->version, .first_look_ms = 10000,
                       .links = laser_links, .found = laser_found, .queried = laser_queried,
                       .changed = laser_changed, .relay = laser_relay };
    err = laser_start(&lc);
    if (err != ESP_OK) ESP_LOGE(TAG, "AppleTalk printers did not start: %s", esp_err_to_name(err));
    printers_apply();                           // W-1116: the other slots are placed, and pushed (placed)

    ESP_LOGI(TAG, "ready: %s", ipp_server_uri());
    ESP_LOGI(TAG, "settings at http://%s.local/", s_set.hostname);
    ESP_LOGI(TAG, "%u bytes free after startup", (unsigned)esp_get_free_heap_size());
    memdiag_mark("ready");

    for (;;) { vTaskDelay(pdMS_TO_TICKS(1000)); logbook_tick(); chip_temp_sample(); computers_tick(job_busy()); }
}
