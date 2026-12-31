/* The measuring build's switches on an emulated ESP32: the image's own aw_way.c, slots, store and socket; Ethernet in the radio's place. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_eth.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_ota_ops.h"
#include "esp_http_server.h"
#include "soc/soc.h"
#include "soc/timer_group_reg.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/sockets.h"
#include "aw_net.h"
#include "aw_way.h"
#include "aefw.h"
static volatile int net, nojoin, held;
int aw_upload_hold(void) { return held; }          /* a call is up */
static wifi_init_config_t cfg;
static netif_linkoutput_fn out0;
static err_t out1(struct netif *n, struct pbuf *p) { err_t r = out0(n, p); if (p->len >= 42) aw_way_left(p->payload, p->tot_len, 1); return r; }     /* the driver's word */
static void rst(void *a) { (void)a; REG_WRITE(TIMG_INT_ENA_TIMERS_REG(0), 0); esp_restart(); }
void aw_restart_soon(void) { esp_timer_create_args_t a = {.callback = rst, .name = "r"}; esp_timer_handle_t t; if (esp_timer_create(&a, &t) == ESP_OK) esp_timer_start_once(t, 1500000); }
static void got_ip(void *a, esp_event_base_t b, int32_t i, void *d)
{
    net = 1;
    if (!nojoin) (void)esp_event_post(IP_EVENT, IP_EVENT_STA_GOT_IP, NULL, 0, 0);
    if (netif_default && !out0) { out0 = netif_default->linkoutput; netif_default->linkoutput = out1; }
}
static int tos(int fd) { int v = -1; socklen_t n = sizeof v; (void)getsockopt(fd, IPPROTO_IP, IP_TOS, &v, &n); return v; }
static esp_err_t h_way(httpd_req_t *r) { static char t[1800]; aw_way_text(t, sizeof t); return httpd_resp_sendstr(r, t); }
static esp_err_t h_do(httpd_req_t *r)
{
    char q[60] = "", w[8] = "", b[4] = "", e[6] = "", ar[4] = "", di[4] = "", o[330];
    const char *bad = "-";
    int restart = 0, k[6] = {0};
    httpd_req_get_url_query_str(r, q, sizeof q);
    (void)httpd_query_key_value(q, "way", w, sizeof w); (void)httpd_query_key_value(q, "back", b, sizeof b); (void)httpd_query_key_value(q, "echo", e, sizeof e);
    (void)httpd_query_key_value(q, "air", ar, sizeof ar); (void)httpd_query_key_value(q, "dir", di, sizeof di);
    if (w[0] || b[0] || e[0] || ar[0] || di[0]) { bad = aw_way_do(w, b, e, ar, di, &restart); if (restart) aw_restart_soon(); }
    if (!strncmp(q, "nojoin=", 7)) aw_store_set_u8("nojoin", (uint8_t)(q[7] - '0'));
    if (!strcmp(q, "crash")) abort();
    if (!strncmp(q, "held=", 5)) held = q[5] - '0';
    if (!strcmp(q, "drop")) (void)esp_event_post(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, NULL, 0, 0);
    if (!strcmp(q, "join")) (void)esp_event_post(IP_EVENT, IP_EVENT_STA_GOT_IP, NULL, 0, 0);
    if (!strcmp(q, "go")) {                     /* as aw_ota.c's o_boot after an upload */
        const esp_partition_t *p = esp_ota_get_next_update_partition(NULL);
        aw_store()->set_str(NULL, "u_slot", p->label); if (esp_ota_set_boot_partition(p) == ESP_OK) aw_restart_soon();
    }
    if (!strcmp(q, "tos")) {
        static const uint8_t kind[6] = {12, 1, 13, 25, 26, 12}; uint8_t d[40] = "SBL2"; int fd = aefw_sock_open(20011);
        for (int i = 0; i < 6; i++) { d[4] = kind[i]; (void)aefw_sock_send(fd, 0x0A000202, 9, d, sizeof d); k[i] = tos(fd); }
        close(fd);
    }
    esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED; (void)esp_ota_get_state_partition(esp_ota_get_running_partition(), &st);
    snprintf(o, sizeof o, "{\"bad\":\"%s\",\"restart\":%d,\"v\":\"%s\",\"slot\":\"%s\",\"state\":%d,\"up\":%lu,\"tx\":%d,\"rx\":%d,\"tos\":[%d,%d,%d,%d,%d,%d]}", bad ? bad : "", restart,
             esp_app_get_description()->version, aw_ota_running_label(), (int)st, (unsigned long)(esp_timer_get_time() / 1000), cfg.ampdu_tx_enable, cfg.ampdu_rx_enable, k[0], k[1], k[2], k[3], k[4], k[5]);
    return httpd_resp_sendstr(r, o);
}
static void idle_port(void *a) { (void)a; for (;;) vTaskDelay(1000); }
void app_main(void)
{
    cfg = (wifi_init_config_t)WIFI_INIT_CONFIG_DEFAULT();
    int meas = strstr(esp_app_get_description()->version, "measuring") != NULL, good = 0;
    aw_store_init(); aw_ota_boot_check(); nojoin = aw_store_get_u8("nojoin");
    { static const char L[] = "0123456789abcdef0123456789abcdef"; char g[33] = ""; aw_store()->set_str(NULL, "t_name", L); aw_store_get_str("t_name", g, sizeof g); printf("NAME32 %s\n", strcmp(g, L) ? "LOST" : "kept"); }
    printf("BOOT %s in %s\n", esp_app_get_description()->version, aw_ota_running_label());
    if (!meas || aw_way_port()) xTaskCreatePinnedToCore(idle_port, "aw_port", 2048, NULL, 1, NULL, 1);     /* as aw_port.c after apply_way.py */
    esp_netif_init(); esp_event_loop_create_default();
    if (meas) { aw_way_init_cfg(&cfg); aw_way_sta(); }
    esp_netif_config_t nc = ESP_NETIF_DEFAULT_ETH(); esp_netif_t *n = esp_netif_new(&nc);
    eth_mac_config_t mc = ETH_MAC_DEFAULT_CONFIG(); eth_phy_config_t pc = ETH_PHY_DEFAULT_CONFIG(); pc.autonego_timeout_ms = 100;
    esp_eth_mac_t *mac = esp_eth_mac_new_openeth(&mc); esp_eth_phy_t *phy = esp_eth_phy_new_dp83848(&pc);
    esp_eth_config_t ec = ETH_DEFAULT_CONFIG(mac, phy); esp_eth_handle_t h = NULL;
    ESP_ERROR_CHECK(esp_eth_driver_install(&ec, &h)); ESP_ERROR_CHECK(esp_netif_attach(n, esp_eth_new_netif_glue(h)));
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, got_ip, NULL); ESP_ERROR_CHECK(esp_eth_start(h));
    httpd_config_t hc = HTTPD_DEFAULT_CONFIG(); hc.stack_size = 8192; httpd_handle_t sv; ESP_ERROR_CHECK(httpd_start(&sv, &hc));
    const httpd_uri_t u[] = {{.uri = "/way", .method = HTTP_GET, .handler = h_way}, {.uri = "/do", .method = HTTP_GET, .handler = h_do}};
    for (int i = 0; i < 2; i++) httpd_register_uri_handler(sv, &u[i]);
    for (;;) { vTaskDelay(pdMS_TO_TICKS(1000)); if (net && ++good == 10) aw_ota_confirm(); }
}
