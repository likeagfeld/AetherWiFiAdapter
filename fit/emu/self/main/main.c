/* The image's own self-update (aw_self.c, ae_upd.c, aw_upd.c, aw_ota.c, aw_store.c as staged) with the image's settings on an
 * emulated ESP32: real flash slots, bootloader and TLS; Ethernet in the radio's place, no plug, no helper. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_eth.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "soc/soc.h"
#include "soc/timer_group_reg.h"
#include "esp_http_server.h"
#include "aw_net.h"
#include "aw_upload.h"
#include "aw_mchip.h"
#include "aw_upd.h"
static volatile int net, busy; static volatile uint32_t frames, frame_ms;
static volatile uint32_t low_free, low_big;
int aw_wifi_rssi(void) { return net ? -50 : 0; }
int aw_mchip_busy(void) { return busy; }
int32_t aw_mchip_console_ms(uint32_t *n) { *n = frames; return frames ? (int32_t)((uint32_t)(esp_timer_get_time() / 1000) - frame_ms) : -1; }
static void rst(void *a) {
    (void)a;
    /* The emulated timer keeps a raised interrupt and its enable bit over a software restart, and the next start dies in ESP-IDF's timer
     * before its handler is set. The chip resets that block (esp_timer_impl_early_init), so nothing is left there to hide. */
    REG_WRITE(TIMG_INT_ENA_TIMERS_REG(0), 0);
    esp_restart();
}
void aw_restart_soon(void) { esp_timer_create_args_t a = {.callback = rst, .name = "r"}; esp_timer_handle_t t; if (esp_timer_create(&a, &t) == ESP_OK) esp_timer_start_once(t, 1500000); }
static void got_ip(void *a, esp_event_base_t b, int32_t i, void *d) { net = 1; }
static void watcher(void *a)
{
    for (;;) {
        uint32_t f = heap_caps_get_free_size(MALLOC_CAP_8BIT), g = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
        if (f < low_free) low_free = f;
        if (g < low_big) low_big = g;
        vTaskDelay(1);
    }
}
static void *pig[60]; static int n_pig;
static esp_err_t h_get(httpd_req_t *r) { return aw_upd_get(r); }
static esp_err_t h_post(httpd_req_t *r) { char b[40]; int n = httpd_req_recv(r, b, sizeof b); return aw_upd_post(r, b, n < 0 ? 0 : (size_t)n); }
static esp_err_t h_do(httpd_req_t *r)          /* GET /do?knock, busy0, busy1, low, pig=N */
{
    char q[40] = "", o[120];
    httpd_req_get_url_query_str(r, q, sizeof q);
    if (!strcmp(q, "knock")) { frames++; frame_ms = (uint32_t)(esp_timer_get_time() / 1000); }
    if (!strncmp(q, "busy", 4)) busy = q[4] == '1';
    if (!strncmp(q, "pig=", 4)) {
        uint32_t want = (uint32_t)atoi(q + 4);
        while (n_pig) free(pig[--n_pig]);
        while (want && n_pig < 60 && esp_get_free_heap_size() > want + 64) { uint32_t n = esp_get_free_heap_size() - want; if (!(pig[n_pig] = malloc(n > 8192 ? 8192 : n))) break; n_pig++; }
    }
    snprintf(o, sizeof o, "{\"free\":%lu,\"big\":%lu,\"low_free\":%lu,\"low_big\":%lu,\"slot\":\"%s\"}", (unsigned long)esp_get_free_heap_size(),
             (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), (unsigned long)low_free, (unsigned long)low_big, aw_ota_running_label());
    low_free = low_big = 0xffffffffu;
    return httpd_resp_sendstr(r, o);
}
void app_main(void)
{
    int s = 0, confirmed = 0;
    aw_store_init(); aw_ota_boot_check(); aw_upd_start();
    printf("BOOT %s in %s\n", esp_app_get_description()->version, aw_ota_running_label());
    if (strstr(esp_app_get_description()->version, "-crashtest")) { vTaskDelay(pdMS_TO_TICKS(1500)); abort(); }
    esp_netif_init(); esp_event_loop_create_default();
    esp_netif_config_t nc = ESP_NETIF_DEFAULT_ETH(); esp_netif_t *n = esp_netif_new(&nc);
    eth_mac_config_t mc = ETH_MAC_DEFAULT_CONFIG(); eth_phy_config_t pc = ETH_PHY_DEFAULT_CONFIG(); pc.autonego_timeout_ms = 100;
    esp_eth_mac_t *mac = esp_eth_mac_new_openeth(&mc); esp_eth_phy_t *phy = esp_eth_phy_new_dp83848(&pc);
    esp_eth_config_t ec = ETH_DEFAULT_CONFIG(mac, phy); esp_eth_handle_t h = NULL;
    ESP_ERROR_CHECK(esp_eth_driver_install(&ec, &h)); ESP_ERROR_CHECK(esp_netif_attach(n, esp_eth_new_netif_glue(h)));
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, got_ip, NULL); ESP_ERROR_CHECK(esp_eth_start(h));
    httpd_config_t hc = HTTPD_DEFAULT_CONFIG(); hc.stack_size = 8192; httpd_handle_t sv; ESP_ERROR_CHECK(httpd_start(&sv, &hc));
    const httpd_uri_t u[] = {{.uri = "/api/self", .method = HTTP_GET, .handler = h_get}, {.uri = "/api/self", .method = HTTP_POST, .handler = h_post}, {.uri = "/do", .method = HTTP_GET, .handler = h_do}};
    for (int i = 0; i < 3; i++) httpd_register_uri_handler(sv, &u[i]);
    low_free = low_big = 0xffffffffu;
    xTaskCreatePinnedToCore(watcher, "watch", 2048, NULL, 10, NULL, 1);
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (net && ++s == 5) { confirmed = 1; aw_ota_confirm(); }
        aw_upd_tick(confirmed);
    }
}
