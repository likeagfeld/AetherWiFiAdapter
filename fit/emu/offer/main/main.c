/* The update as the Saturn is offered it: the image's own look, offer, modem lines, trial and slots (staged source) on an emulated
 * ESP32. Ethernet in the radio's place; the Saturn's lines come in over HTTP; the network task's gate before a dial as in aw_mchip.c. */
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
aw_modem_t aw_mchip_modem;
static volatile int net, call_up, stay;         /* stay: a helper waits for the next dial. 1: its player said goodbye, 2: comes back */
static volatile uint32_t frames, frame_ms, seen, dial_ms, placed_ms, low_free;
static uint32_t ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
int aw_wifi_rssi(void) { return net ? -50 : 0; }
bool aw_httpd_running(void) { return true; }
int aw_upload_hold(void) { return aw_mchip_modem.calls != seen || call_up; }
int aw_mchip_busy(void) { return aw_upload_hold() || stay; }
int aw_mchip_free(int want) { if (want && stay == 1) stay = 0; return stay != 2; }
void aw_mchip_rssi(int dbm) { (void)dbm; }
int32_t aw_mchip_console_ms(uint32_t *n) { *n = frames; return frames ? (int32_t)(ms() - frame_ms) : -1; }
static void rst(void *a) { (void)a; REG_WRITE(TIMG_INT_ENA_TIMERS_REG(0), 0); esp_restart(); }     /* see selfq: the emulated timer */
void aw_restart_soon(void) { esp_timer_create_args_t a = {.callback = rst, .name = "r"}; esp_timer_handle_t t; if (esp_timer_create(&a, &t) == ESP_OK) esp_timer_start_once(t, 1500000); }
static void got_ip(void *a, esp_event_base_t b, int32_t i, void *d) { net = 1; }
static void watcher(void *a) { for (;;) { uint32_t f = heap_caps_get_free_size(MALLOC_CAP_8BIT); if (f < low_free) low_free = f; vTaskDelay(1); } }
static void net_task(void *a)
{
    for (;;) {
        if (aw_mchip_modem.calls != seen && !net) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
        if (aw_mchip_modem.calls != seen && !aw_upd_dial()) { vTaskDelay(1); continue; }
        if (aw_mchip_modem.calls != seen) { call_up = 1; stay = 0; seen = aw_mchip_modem.calls; placed_ms = ms() - dial_ms + 1; }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
static void *pig[60]; static int n_pig;
static esp_err_t h_get(httpd_req_t *r) { return aw_upd_get(r); }
static esp_err_t h_post(httpd_req_t *r) { char b[40]; int n = httpd_req_recv(r, b, sizeof b); return aw_upd_post(r, b, n < 0 ? 0 : (size_t)n); }
static esp_err_t h_do(httpd_req_t *r)           /* GET /do?at:LINE, dial, hang, stay0..2, low, pig=N */
{
    char q[60] = "", o[330], at[90] = "";
    httpd_req_get_url_query_str(r, q, sizeof q);
    if (!strncmp(q, "at:", 3)) {                /* a whole frame of ours with that line in it */
        uint8_t b[16]; unsigned n, k = 0;
        frames++; frame_ms = ms();
        for (const char *p = q + 3; *p; p++) aw_modem_rx(&aw_mchip_modem, ms(), (uint8_t)*p);
        aw_modem_rx(&aw_mchip_modem, ms(), '\r');
        while ((n = aw_modem_take(&aw_mchip_modem, b, sizeof b)) > 0) for (unsigned i = 0; i < n && k < sizeof at - 2; i++) { if (b[i] > ' ') at[k++] = (char)b[i]; else if (k && at[k - 1] != ' ') at[k++] = ' '; }
    }
    if (!strcmp(q, "dial")) { frames++; frame_ms = ms(); placed_ms = 0; dial_ms = ms(); aw_mchip_modem.calls++; aw_mchip_modem.carrier = 1; }     /* as aw_modem.c takes a dial to the helper */
    if (!strcmp(q, "hang")) { aw_mchip_modem.carrier = 0; call_up = 0; }
    if (!strncmp(q, "stay", 4)) stay = q[4] - '0';
    if (!strncmp(q, "pig=", 4)) {
        uint32_t want = (uint32_t)atoi(q + 4);
        while (n_pig) free(pig[--n_pig]);
        while (want && n_pig < 60 && esp_get_free_heap_size() > want + 64) { uint32_t n = esp_get_free_heap_size() - want; if (!(pig[n_pig] = malloc(n > 8192 ? 8192 : n))) break; n_pig++; }
    }
    snprintf(o, sizeof o, "{\"at\":\"%s\",\"placed\":%lu,\"up\":%lu,\"free\":%lu,\"low_free\":%lu,\"slot\":\"%s\",\"v\":\"%s\",\"stay\":%d,\"trial\":%d}", at, (unsigned long)placed_ms, (unsigned long)ms(),
             (unsigned long)esp_get_free_heap_size(), (unsigned long)low_free, aw_ota_running_label(), esp_app_get_description()->version, stay, aw_ota_on_trial());
    if (!strcmp(q, "low")) low_free = 0xffffffffu;
    return httpd_resp_sendstr(r, o);
}
void app_main(void)
{
    aw_store_init(); aw_ota_boot_check(); aw_upd_start(); aw_modem_init(&aw_mchip_modem); aw_mchip_modem.echo = 0;
    printf("BOOT %s in %s, reset %d\n", esp_app_get_description()->version, aw_ota_running_label(), (int)esp_reset_reason());
    if (strstr(esp_app_get_description()->version, "-crashtest")) { vTaskDelay(pdMS_TO_TICKS(1500)); abort(); }
    if (strstr(esp_app_get_description()->version, "-hangtest")) { for (;;) vTaskDelay(100); }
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
    low_free = 0xffffffffu;
    xTaskCreatePinnedToCore(watcher, "watch", 2048, NULL, 10, NULL, 1);
    xTaskCreatePinnedToCore(net_task, "aw_modem", 10240, NULL, 5, NULL, 0);
    for (;;) { vTaskDelay(pdMS_TO_TICKS(1000)); aw_upd_tick(net); }
}
