/* SPDX-License-Identifier: GPL-3.0-only
 * One firmware file for two layouts. In the usual one with two slots everything here hands the call straight on. Beside the Door the settings lie in
 * our own place (the Door put the WiFi there), "confirmed" goes to the start counter, only our own places may be written, every restart is one of the
 * whole chip, and POST /api/door starts the Door, which has the way back to BlueRetro. */
#include <stdlib.h>
#include <string.h>
#include <sys/lock.h>
#include "aedoor.h"
#include "esp_app_desc.h"
#include "esp_cache.h"
#include "esp_flash.h"
#include "esp_http_server.h"
#include "esp_image_format.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_private/esp_mmu_map_private.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_mmu_map.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "nvs_flash.h"
#include "dg_ops.h"

/* -1 not looked yet, 0 the usual two slots, 1 beside the Door, -2 in the Door's place for us but the table is not BlueRetro's or can't be read:
 * then nothing at all is written (dg_gate.c), and after three starts like that the Door comes by itself */
DRAM_ATTR int dg_here = -1;
int aedoor_here(void)
{
    if (dg_here == -1) {
        esp_paddr_t at = 0; mmu_target_t t;
        /* no slot of the two-slot table begins at DG_FULL */
        int in = esp_mmu_vaddr_to_paddr((void *)esp_app_get_description(), &at, &t) == ESP_OK && at >= DG_FULL && at < DG_FULL + 0x10000;

        dg_here = !in ? 0 : dg_layout(&dg_flash) ? 1 : -2;
    }
    return dg_here == 1;
}
static int with_buffer(int (*what)(const dg_ops *))
{
    static _lock_t one; uint32_t *b = malloc(DG_SECTOR); int bad = 1;      /* the main task, a dial and the page may ask at once */

    _lock_acquire(&one);
    if (b) { dg_lend(b); bad = what(&dg_flash); dg_lend(NULL); }
    _lock_release(&one); free(b);
    return bad;
}

esp_err_t __real_nvs_flash_init(void);
esp_err_t __wrap_nvs_flash_init(void)
{
    static esp_partition_t own;

    if (!aedoor_here()) return dg_here ? ESP_ERR_NOT_FOUND : __real_nvs_flash_init();
    own = (esp_partition_t){ .flash_chip = esp_flash_default_chip, .type = ESP_PARTITION_TYPE_DATA, .subtype = ESP_PARTITION_SUBTYPE_DATA_NVS,
        .address = DG_NVS, .size = DG_COUNT - DG_NVS, .erase_size = DG_SECTOR, .label = "nvs" };
    return nvs_flash_init_partition_ptr(&own);
}
esp_err_t __real_nvs_flash_erase(void);
esp_err_t __wrap_nvs_flash_erase(void)
{
    if (!aedoor_here()) return dg_here ? ESP_ERR_NOT_FOUND : __real_nvs_flash_erase();
    nvs_flash_deinit_partition("nvs");
    return esp_flash_erase_region(NULL, DG_NVS, DG_COUNT - DG_NVS);
}
/* The full firmware notes only a version on trial as good, once: its page and the WiFi up for 20 s in all, or the Saturn dials (aw_upd.c). Beside the Door every
 * start is on trial. NOTE_S after the page has started, about 10 s after the power, this one is good without the WiFi too: a router that is off, or a player who switches
 * off after half a minute, must not look like a firmware that does not start. Not written: the start stays counted, after three the Door comes */
#define NOTE_S 7
static volatile int sure;
static int note(void)
{
    int bad = sure ? 0 : with_buffer(dg_confirm);

    if (!bad) sure = 1;
    return bad;
}
int __real_aw_ota_on_trial(void);
int __wrap_aw_ota_on_trial(void) { return aedoor_here() ? !sure : dg_here ? 0 : __real_aw_ota_on_trial(); }
int __real_aw_ota_confirm(void);                                    /* 0: noted */
int __wrap_aw_ota_confirm(void) { return aedoor_here() ? note() : dg_here ? -1 : __real_aw_ota_confirm(); }
static int64_t page_us;                                             /* when the page started */
/* from the main task once a second (aedoor_button): it writes the full firmware's own note too. Never while the Saturn is online: a flash write stops the
 * core of its cable. So it is asked again a second later */
static void note_late(int online)
{
    int64_t t = esp_timer_get_time();

    if (sure || online || !page_us || t - page_us < NOTE_S * 1000000LL || !aedoor_here() || note()) return;
    ESP_LOGI("aedoor", "this start is good, %d us; %u bytes of this task's stack never used", (int)(esp_timer_get_time() - t), (unsigned)uxTaskGetStackHighWaterMark(NULL));
}

static void go(void *a) { (void)a; esp_restart(); }
int aw_upload_hold(void);
extern bool aw_store_get_admin(uint8_t blob[48]);
extern int aw_portal_auth_ok(const char *header, const uint8_t blob[48]);
extern bool aw_wifi_peer_is_local(uint32_t peer);
static esp_err_t no(httpd_req_t *q, const char *status, const char *msg)
{
    char b[120];

    snprintf(b, sizeof(b), "{\"ok\":false,\"msg\":\"%s\"}", msg);
    httpd_resp_set_status(q, status); httpd_resp_set_type(q, "application/json");
    return httpd_resp_sendstr(q, b);
}
/* the same rules as every change on the adapter's page (aw_httpd.c: guard, in_call) */
static esp_err_t h_door(httpd_req_t *q)
{
    struct sockaddr_in p = { 0 }; socklen_t n = sizeof(p); uint8_t admin[48]; char h[200]; int fd = httpd_req_to_sockfd(q); struct timeval w = { .tv_sec = 5 }; esp_timer_handle_t t;
    const esp_timer_create_args_t ta = { .callback = go, .name = "door" };

    if (getpeername(fd, (struct sockaddr *)&p, &n) || p.sin_family != AF_INET || !aw_wifi_peer_is_local(p.sin_addr.s_addr) || !httpd_req_get_hdr_value_len(q, "X-Aether")) return no(q, "403 Forbidden", "Not from here.");
    if (aw_store_get_admin(admin) && (httpd_req_get_hdr_value_str(q, "Authorization", h, sizeof(h)) != ESP_OK || !aw_portal_auth_ok(h, admin))) {
        httpd_resp_set_hdr(q, "WWW-Authenticate", "Basic realm=\"Aether WiFi Adapter\""); return no(q, "401 Unauthorized", "adapter password needed");
    }
    if (!aedoor_here()) return no(q, "200 OK", "There is no BlueRetro beside this firmware.");
    if (aw_upload_hold()) return no(q, "200 OK", "The Saturn is online. Do this after the game.");
    if (with_buffer(dg_ask_door)) return no(q, "200 OK", "That did not work. Try again.");
    /* the answer first, then the restart, at the latest after 20 s (as the Door does: door_web.c) */
    if (esp_timer_create(&ta, &t) != ESP_OK || esp_timer_start_once(t, 20000000) != ESP_OK) esp_restart();
    httpd_resp_set_type(q, "application/json"); httpd_resp_set_hdr(q, "Connection", "close");
    if (httpd_resp_sendstr(q, "{\"ok\":true,\"msg\":\"\"}") == ESP_OK && !shutdown(fd, SHUT_WR) && !setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &w, sizeof(w)))
        while (recv(fd, h, sizeof(h), 0) > 0) { }
    esp_restart();
    return ESP_OK;
}
esp_err_t __real_httpd_start(httpd_handle_t *h, const httpd_config_t *c);
esp_err_t __wrap_httpd_start(httpd_handle_t *h, const httpd_config_t *c)
{
    static const httpd_uri_t u = { .uri = "/api/door", .method = HTTP_POST, .handler = h_door };
    httpd_config_t m = *c; esp_err_t e;

    m.max_uri_handlers++;
    e = __real_httpd_start(h, &m);
    if (e == ESP_OK) httpd_register_uri_handler(*h, &u);
    if (e == ESP_OK && !page_us) page_us = esp_timer_get_time();
    return e;
}

/* ---- the Saturn's own way back: the original is checked as a whole before anything is written */
static volatile uint8_t back_is;
static int whole(const dg_ops *f) { dg_image m; return dg_image_check(f, DG_FACTORY, DG_FACTORY_END, NULL, &m); }
static void back_task(void *a)
{
    const esp_partition_pos_t at = { .offset = DG_FACTORY, .size = DG_FACTORY_END - DG_FACTORY }; esp_image_metadata_t *m = calloc(1, sizeof(*m));
    int good = m && !with_buffer(whole) && esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &at, m) == ESP_OK && m->image.hash_appended == 1;

    (void)a; free(m); back_is = good ? AEDOOR_BACK_READY : AEDOOR_BACK_BAD;
    vTaskDelete(NULL);
}
int aedoor_back_state(void) { return back_is; }
int aedoor_back_check(void)
{
    if (!aedoor_here()) return 1;
    if (back_is == AEDOOR_BACK_CHECKING || back_is == AEDOOR_BACK_READY) return 0;
    back_is = AEDOOR_BACK_CHECKING;
    if (xTaskCreatePinnedToCore(back_task, "back", 4096, NULL, 1, NULL, 0) == pdPASS) return 0;
    back_is = AEDOOR_BACK_BAD;
    return 1;
}
int aedoor_back(void)
{
    if (!aedoor_here() || back_is != AEDOOR_BACK_READY || aw_upload_hold() || with_buffer(dg_back)) return 1;
    nvs_flash_deinit_partition("nvs"); (void)esp_flash_erase_region(NULL, DG_NVS, DG_COUNT - DG_NVS);       /* the WiFi, as the Door does it on its way back */
    return 0;
}

int aedoor_button(int down, int online)
{
    static int held = -1; int was = held;                           /* -1: down since the start, or not looked yet */

    note_late(online);
    if (down) { if (held >= 0) held++; return 0; }
    held = 0;
    if (was >= 15 && !online && aedoor_here() && !with_buffer(dg_ask_door)) esp_restart();
    return was >= 5 && was < 15;
}
