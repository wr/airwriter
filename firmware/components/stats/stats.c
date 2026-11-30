// SPDX-License-Identifier: GPL-3.0-or-later
// Anonymous statistics (W-1161): the counts in RAM and in NVS. See stats.h.
#include "stats.h"
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

static const char *TAG = "stats";
static const char *NS = "stats";

static SemaphoreHandle_t s_mx;      // guards everything below; never held across flash
static stats_t      s_t;
static stats_seen_t s_seen;
static int          s_on;
static int          s_dirty, s_seen_dirty;
static unsigned     s_epoch, s_report_epoch;    // unchecking starts the counts again
static int        (*s_busy)(void);

#define LOCK()   xSemaphoreTake(s_mx, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(s_mx)

esp_err_t stats_start(int on, int (*busy)(void))
{
    s_mx = xSemaphoreCreateMutex();
    if (!s_mx) return ESP_ERR_NO_MEM;
    s_on = on ? 1 : 0;
    s_busy = busy;
    stats_reset(&s_t);
    stats_seen_reset(&s_seen);
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return ESP_OK;     // nothing saved yet
    // Anything that doesn't read as ours is started again from nothing.
    size_t n = sizeof s_t;
    if (nvs_get_blob(h, "counts", &s_t, &n) != ESP_OK || n != sizeof s_t || !stats_valid(&s_t))
        stats_reset(&s_t);
    n = sizeof s_seen;
    if (nvs_get_blob(h, "seen", &s_seen, &n) != ESP_OK || n != sizeof s_seen ||
        !stats_seen_valid(&s_seen))
        stats_seen_reset(&s_seen);
    nvs_close(h);
    if (!s_on) {
        // Unchecked on the setup network, where nothing saves: what an
        // earlier start counted goes now, at the first tick.
        uint32_t day = s_t.last_day;
        for (int i = 0; i < STATS_SLOTS; i++)
            if (s_t.s[i].model[0]) s_dirty = 1;
        stats_reset(&s_t);
        s_t.last_day = day;
    }
    return ESP_OK;
}

int stats_is_on(void)
{
    return s_on;
}

void stats_set_on(int on)
{
    if (!s_mx) return;
    on = on ? 1 : 0;
    LOCK();
    if (on != s_on) {
        s_on = on;
        if (!on) {
            // The day of the last report stays, so that checking it again
            // later doesn't count this AirWriter as a new one.
            uint32_t day = s_t.last_day;
            stats_reset(&s_t);
            s_t.last_day = day;
            s_dirty = 1;
            s_epoch++;
        }
    }
    UNLOCK();
    ESP_LOGI(TAG, "sharing %s", on ? "on" : "off");
}

void stats_note(const char *model, int appletalk, int pages, stats_end_t end, stats_why_t why)
{
    if (!s_mx || !model || !model[0]) return;
    LOCK();
    if (s_on) {
        stats_job(&s_t, &s_seen, model, appletalk, pages, end, why);
        s_dirty = 1;
    }
    UNLOCK();
}

void stats_tick(void)
{
    if (!s_mx || (s_busy && s_busy())) return;
    static stats_t t;               // only fw_update's task comes here
    static stats_seen_t seen;
    LOCK();
    int dirty = s_dirty, seen_dirty = s_seen_dirty;
    s_dirty = s_seen_dirty = 0;
    t = s_t;
    seen = s_seen;
    UNLOCK();
    if (!dirty && !seen_dirty) return;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        if (dirty) err = nvs_set_blob(h, "counts", &t, sizeof t);
        if (err == ESP_OK && seen_dirty) err = nvs_set_blob(h, "seen", &seen, sizeof seen);
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
    }
    if (err != ESP_OK) {
        // Kept in RAM and tried again at the next tick.
        ESP_LOGW(TAG, "not saved: %s", esp_err_to_name(err));
        LOCK();
        s_dirty |= dirty;
        s_seen_dirty |= seen_dirty;
        UNLOCK();
    }
}

int stats_report_begin(const char *fw, const char *board, char *body, size_t cap, stats_t *sent)
{
    if (!s_mx) return -1;
    LOCK();
    int on = s_on;
    *sent = s_t;
    s_report_epoch = s_epoch;
    UNLOCK();
    return on ? stats_body(sent, fw, board, body, cap) : -1;
}

void stats_report_done(const stats_t *sent, uint32_t day)
{
    if (!s_mx) return;
    LOCK();
    // Unchecked while the report was on its way, checked again or not: the
    // counts it carried are gone, and nothing of it is taken from what is
    // counted after.
    if (s_on && s_report_epoch == s_epoch) {
        if (stats_sent(&s_t, &s_seen, sent, day)) s_seen_dirty = 1;
        s_dirty = 1;
    }
    UNLOCK();
}
