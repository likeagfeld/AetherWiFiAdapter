/* SPDX-License-Identifier: GPL-3.0-only
 * One firmware file for two layouts. In the usual one with two slots everything here hands the call straight on. Beside the Door the settings lie in
 * our own place (the Door put the WiFi there), "confirmed" goes to the start counter, only our own places may be written, every restart is one of the
 * whole chip, and POST /api/door starts the Door, which has the way back to BlueRetro. */
#include <stdlib.h>
#include <string.h>
#include "aedoor.h"
#include "esp_app_desc.h"
#include "esp_cache.h"
#include "esp_flash.h"
#include "esp_http_server.h"
#include "esp_partition.h"
#include "esp_private/esp_mmu_map_private.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_mmu_map.h"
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
    uint32_t *b = malloc(DG_SECTOR); int bad = 1;

    if (b) { dg_lend(b); bad = what(&dg_flash); dg_lend(NULL); free(b); }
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
void __real_aw_ota_confirm(void);
void __wrap_aw_ota_confirm(void)
{
    if (aedoor_here()) (void)with_buffer(dg_confirm);              /* not written: the start stays counted, after three the Door comes */
    else if (!dg_here) __real_aw_ota_confirm();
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
    return e;
}

int aedoor_button(int down, int online)
{
    static int held = -1; int was = held;                           /* -1: down since the start, or not looked yet */

    if (down) { if (held >= 0) held++; return 0; }
    held = 0;
    if (was >= 15 && !online && aedoor_here() && !with_buffer(dg_ask_door)) esp_restart();
    return was >= 5 && was < 15;
}
