// SPDX-License-Identifier: GPL-3.0-or-later
#include "computers.h"
#include <stdio.h>
#include <string.h>
#include "at_macs.h"
#include "ethertalk.h"
#include "localtalk.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "computers";
static const char *NS = "computers";

#define SAVE_GAP_S 60

// In PSRAM: internal RAM is Wi-Fi's (docs/traps.md).
typedef struct {
    cp_list_t list;
    at_mac_t  macs[AT_MACS_MAX];
    cp_item_t items[AT_MACS_MAX];
    uint8_t   blob[CP_BLOB_MAX];
} big_t;
static big_t *s_b;
static SemaphoreHandle_t s_mx;
static int s_two;
static uint32_t s_saved_s;

static uint32_t now_s(void) { return (uint32_t)(esp_timer_get_time() / 1000000); }
static int lock(void) { return s_b && xSemaphoreTake(s_mx, portMAX_DELAY) == pdTRUE; }
static void unlock(void) { xSemaphoreGive(s_mx); }

void computers_init(int two_ports)
{
    if (s_b) return;
    s_two = two_ports;
    s_mx = xSemaphoreCreateMutex();
    big_t *b = heap_caps_calloc(1, sizeof *b, MALLOC_CAP_SPIRAM);
    if (!s_mx || !b) return;                    // without both there is no list
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        size_t n = sizeof b->blob;
        esp_err_t err = nvs_get_blob(h, "list", b->blob, &n);
        nvs_close(h);
        if (err != ESP_ERR_NVS_NOT_FOUND && (err != ESP_OK || cp_load(&b->list, b->blob, n)))
            ESP_LOGW(TAG, "the stored list does not read back: starting a new one");
    }
    s_b = b;
}

static void hear(cp_where_t where, int port, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        const at_mac_t *m = &s_b->macs[i];
        cp_item_t *c = &s_b->items[i];
        memset(c, 0, sizeof *c);
        c->ago_s = m->ago_s;
        c->iigs = m->iigs;
        c->rom = m->about.rom;
        c->model = m->about.model;
        c->answers = m->about.answers;
        c->mute = m->about.mute;
        c->called = m->about.called;
        c->fresh = !m->printer && m->about.first_s < CP_SETTLE_S;
        c->printer = m->printer;
        c->said_s = m->about.said_s;
        c->asked = m->about.said_s > m->ago_s;
        snprintf(c->name, sizeof c->name, "%s", m->name);
        if (where == CP_CABLE) {
            c->key[0] = m->node;
            snprintf(c->addr, sizeof c->addr, "Node %u", m->node);
        } else {
            memcpy(c->key, m->hw, CP_KEY);
            // A Basilisk II peer's MAC is "B2" and its computer's IP.
            if (where == CP_TUNNEL && m->hw[0] == 'B' && m->hw[1] == '2')
                snprintf(c->addr, sizeof c->addr, "%u.%u.%u.%u", m->hw[2], m->hw[3], m->hw[4], m->hw[5]);
            else snprintf(c->addr, sizeof c->addr, "%u.%u", m->net, m->node);
        }
    }
    if (!lock()) return;
    cp_hear(&s_b->list, where, port, s_b->items, (int)n, now_s());
    unlock();
}

static void save(void)
{
    if (!lock()) return;
    size_t n = cp_save(&s_b->list, s_b->blob, sizeof s_b->blob);
    int count = s_b->list.n;
    s_b->list.dirty = 0;
    unlock();
    s_saved_s = now_s();
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_blob(h, "list", s_b->blob, n);
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
    }
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "%d in the list, saved (%u bytes)", count, (unsigned)n);
        return;
    }
    ESP_LOGW(TAG, "list not saved: %s", esp_err_to_name(err));
    if (!lock()) return;
    s_b->list.dirty |= CP_DIRTY_HEARD;          // again in a minute
    unlock();
}

void computers_tick(int busy)
{
    if (!s_b) return;
    // The links' locks are taken and let go inside each call, before this list's.
    for (int k = 0; k < LT_SIDES; k++)
        hear(CP_CABLE, s_two ? k + 1 : 0, localtalk_macs(k, s_b->macs, AT_MACS_MAX));
    hear(CP_NETWORK, 0, ethertalk_macs(AT_LINK_RADIO, s_b->macs, AT_MACS_MAX));
    hear(CP_TUNNEL, 0, ethertalk_macs(AT_LINK_TUNNEL, s_b->macs, AT_MACS_MAX));
    hear(CP_ZONE, 0, ethertalk_macs(AT_LINK_ZONE, s_b->macs, AT_MACS_MAX));

    if (busy || !lock()) return;
    int dirty = s_b->list.dirty;
    unlock();
    if ((dirty & CP_DIRTY_PERSON) || (dirty && now_s() - s_saved_s >= SAVE_GAP_S)) save();
}

void computers_takes_serial(void)
{
    if (!lock()) return;
    s_b->list.serial = 1;
    unlock();
}

void computers_serial_job(int port)
{
    if (!lock()) return;
    cp_serial(&s_b->list, port, now_s());
    unlock();
}

void computers_web_json(char *out, size_t cap)
{
    if (cap) out[0] = '\0';
    if (!lock()) return;
    cp_json(&s_b->list, now_s(), out, cap);
    unlock();
}

int computers_post(const char *body, char *err, size_t cap)
{
    if (!lock()) {
        snprintf(err, cap, "no memory");
        return 503;
    }
    int rc = cp_post(&s_b->list, body, now_s(), err, cap);
    unlock();
    return rc ? 400 : 0;
}
