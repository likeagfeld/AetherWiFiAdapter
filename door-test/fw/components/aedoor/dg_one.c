/* SPDX-License-Identifier: GPL-3.0-only
 * What the full firmware does differently beside the Door, without a change to its own source: its settings lie in our place (the Door put
 * the WiFi there), "confirmed" goes to the start counter, and POST /api/door starts the Door, which has the way back to BlueRetro. */
#include <string.h>
#include "esp_flash.h"
#include "esp_http_server.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "nvs_flash.h"
#include "dg_ops.h"

static esp_partition_t own;
esp_err_t __wrap_nvs_flash_init(void)
{
    own = (esp_partition_t){ .flash_chip = esp_flash_default_chip, .type = ESP_PARTITION_TYPE_DATA, .subtype = ESP_PARTITION_SUBTYPE_DATA_NVS,
        .address = DG_NVS, .size = DG_COUNT - DG_NVS, .erase_size = DG_SECTOR, .label = "nvs" };
    return nvs_flash_init_partition_ptr(&own);
}
esp_err_t __wrap_nvs_flash_erase(void)
{
    nvs_flash_deinit_partition("nvs");
    return esp_flash_erase_region(NULL, DG_NVS, DG_COUNT - DG_NVS);
}
void __wrap_aw_ota_confirm(void) { (void)dg_confirm(&dg_flash); }

static void go(void *a) { (void)a; esp_restart(); }
static esp_err_t h_door(httpd_req_t *q)
{
    char x[32] = ""; int fd = httpd_req_to_sockfd(q); struct timeval w = { .tv_sec = 5 }; esp_timer_handle_t t;
    const esp_timer_create_args_t ta = { .callback = go, .name = "door" };

    if (httpd_req_get_hdr_value_str(q, "X-Aether", x, sizeof(x)) != ESP_OK) { httpd_resp_set_status(q, "403 Forbidden"); return httpd_resp_send(q, NULL, 0); }
    httpd_resp_set_type(q, "application/json"); httpd_resp_set_hdr(q, "Connection", "close");
    if (dg_ask_door(&dg_flash)) return httpd_resp_sendstr(q, "{\"ok\":false,\"msg\":\"That did not work. Try again.\"}");
    /* the answer first, then the restart, at the latest after 20 s (as the Door does: door_web.c) */
    if (esp_timer_create(&ta, &t) != ESP_OK || esp_timer_start_once(t, 20000000) != ESP_OK) esp_restart();
    if (httpd_resp_sendstr(q, "{\"ok\":true,\"msg\":\"\"}") == ESP_OK && !shutdown(fd, SHUT_WR) && !setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &w, sizeof(w)))
        while (recv(fd, x, sizeof(x), 0) > 0) { }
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
