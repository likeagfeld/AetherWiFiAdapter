#include "aw_net.h"
#include <stdio.h>
#include <string.h>
#include "aw_way.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mdns.h"

static const char *TAG = "aw_wifi";

#define JOIN_TRIES 6            /* failed joins before the set-up access point comes back */
#define RETRY_FAST_US 1000000
#define RETRY_SLOW_US 20000000  /* while the fallback access point is up */

enum { M_SETUP, M_JOINING, M_HOME, M_FALLBACK };

static volatile int mode = M_SETUP;
static int fails;
static bool ap_up, dns_started, mdns_started;
static char ap_name[32];
static esp_netif_t *sta_if, *ap_if;
static esp_timer_handle_t retry_timer;

const char *aw_wifi_mode(void)
{
    static const char *const names[] = {"setup", "joining", "home", "setup-fallback"};

    return names[mode];
}

bool aw_wifi_ready(void)
{
    return mode == M_HOME || ap_up;
}

const char *aw_wifi_ap_name(void)
{
    return ap_up ? ap_name : "";
}

void aw_wifi_ip(char *out, size_t cap)
{
    esp_netif_ip_info_t ip = {0};

    esp_netif_get_ip_info(mode == M_HOME ? sta_if : ap_if, &ip);
    snprintf(out, cap, IPSTR, IP2STR(&ip.ip));
}

int aw_wifi_ap(char bssid[18], int *channel)
{
    wifi_ap_record_t ap;

    bssid[0] = 0;
    *channel = 0;
    if (mode != M_HOME || esp_wifi_sta_get_ap_info(&ap) != ESP_OK) {
        return 0;
    }
    snprintf(bssid, 18, "%02x:%02x:%02x:%02x:%02x:%02x", ap.bssid[0], ap.bssid[1], ap.bssid[2], ap.bssid[3], ap.bssid[4], ap.bssid[5]);
    *channel = ap.primary;
    return ap.rssi;
}

int aw_wifi_rssi(void)
{
    char bssid[18];
    int channel;

    return aw_wifi_ap(bssid, &channel);
}

static bool on_netif(esp_netif_t *nif, uint32_t peer)
{
    esp_netif_ip_info_t ip = {0};

    if (!nif || esp_netif_get_ip_info(nif, &ip) != ESP_OK) {
        return false;
    }
    return aw_same_subnet((const uint8_t *)&ip.ip.addr, (const uint8_t *)&ip.netmask.addr, (const uint8_t *)&peer);
}

bool aw_wifi_peer_is_local(uint32_t peer)
{
    return (mode == M_HOME && on_netif(sta_if, peer)) || (ap_up && on_netif(ap_if, peer));
}

/* Set-up mode name service: every name leads to the adapter, so phones open the set-up page. */
static void dns_task(void *arg)
{
    static uint8_t q[256], r[272];
    esp_netif_ip_info_t ip = {0};
    struct sockaddr_in me = {0}, from;
    int s = socket(AF_INET, SOCK_DGRAM, 0);

    (void)arg;
    esp_netif_get_ip_info(ap_if, &ip);
    me.sin_family = AF_INET;
    me.sin_port = htons(53);
    me.sin_addr.s_addr = ip.ip.addr; /* the access point's own address only: never the home network */
    if (s < 0 || bind(s, (struct sockaddr *)&me, sizeof(me)) != 0) {
        ESP_LOGW(TAG, "set-up name service not started");
        vTaskDelete(NULL);
    }
    for (;;) {
        socklen_t fl = sizeof(from);
        int n = recvfrom(s, q, sizeof(q), 0, (struct sockaddr *)&from, &fl);
        size_t m = n > 0 ? aw_dns_reply(q, (size_t)n, (const uint8_t *)&ip.ip.addr, r, sizeof(r)) : 0;
        if (m) {
            sendto(s, r, m, 0, (struct sockaddr *)&from, fl);
        }
    }
}

static void ap_config(void)
{
    wifi_config_t ap = {0};
    uint8_t mac[6];

    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    snprintf(ap_name, sizeof(ap_name), "Aether-Adapter-%02X%02X", mac[4], mac[5]);
    strlcpy((char *)ap.ap.ssid, ap_name, sizeof(ap.ap.ssid));
    ap.ap.ssid_len = (uint8_t)strlen(ap_name);
    ap.ap.channel = 6;
    ap.ap.max_connection = 2;
    ap.ap.authmode = WIFI_AUTH_OPEN; /* stated in docs/STATUS.md under "not protected" */
    esp_wifi_set_config(WIFI_IF_AP, &ap);
}

static void retry_cb(void *arg)
{
    (void)arg;
    esp_wifi_connect();
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (mode == M_SETUP) {
            return;
        }
        fails++;
        if (mode == M_HOME) {
            mode = M_JOINING;
            fails = 1;
        }
        if (mode == M_JOINING && fails >= JOIN_TRIES) {
            ESP_LOGW(TAG, "home network not reachable: set-up access point is back");
            mode = M_FALLBACK;
            ap_config();
            esp_wifi_set_mode(WIFI_MODE_APSTA);
        }
        esp_timer_stop(retry_timer);
        esp_timer_start_once(retry_timer, mode == M_FALLBACK ? RETRY_SLOW_US : RETRY_FAST_US);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_START) {
        ap_up = true;
        if (!dns_started) {
            dns_started = true;
            xTaskCreatePinnedToCore(dns_task, "aw_dns", 3072, NULL, 4, NULL, 0);
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STOP) {
        ap_up = false;
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        fails = 0;
        if (mode == M_FALLBACK) {
            esp_wifi_set_mode(WIFI_MODE_STA);
        }
        mode = M_HOME;
        {
            /* Two names: aether.local, and the first firmware's aether-adapter.local as a second name. */
            const ip_event_got_ip_t *got = data;
            mdns_ip_addr_t addr = {0};

            addr.addr.type = ESP_IPADDR_TYPE_V4;
            addr.addr.u_addr.ip4.addr = got->ip_info.ip.addr;
            if (!mdns_started && mdns_init() == ESP_OK) {
                mdns_started = true;
                mdns_hostname_set("aether");
                mdns_instance_name_set("Aether WiFi Adapter");
                mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
                mdns_delegate_hostname_add("aether-adapter", &addr);
            } else if (mdns_started) {
                mdns_delegate_hostname_set_address("aether-adapter", &addr);
            }
        }
        ESP_LOGI(TAG, "on the home network");
    }
}

void aw_wifi_start(void)
{
    static const esp_timer_create_args_t targs = {.callback = retry_cb, .name = "aw_retry"};
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    wifi_config_t sta = {0};
    char ssid[33] = "", pass[65];

    esp_netif_init();
    esp_event_loop_create_default();
    sta_if = esp_netif_create_default_wifi_sta();
    ap_if = esp_netif_create_default_wifi_ap();
    esp_netif_set_hostname(sta_if, "aether");
    aw_way_init_cfg(&cfg);
    esp_wifi_init(&cfg);
    esp_wifi_set_storage(WIFI_STORAGE_RAM); /* the network details live in our own settings only */
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    esp_timer_create(&targs, &retry_timer);

    aw_store_get_str(AW_K_SSID, ssid, sizeof(ssid));
    aw_store_get_str(AW_K_PASS, pass, sizeof(pass));
    if (!ssid[0]) {
        mode = M_SETUP;
        esp_wifi_set_mode(WIFI_MODE_AP);
        ap_config();
        ESP_LOGI(TAG, "set-up mode: join the WiFi network \"%s\" and open http://192.168.4.1", ap_name);
    } else {
        mode = M_JOINING;
        _Static_assert(sizeof(ssid) > sizeof(sta.sta.ssid), "the name and its 0");
        memcpy(sta.sta.ssid, ssid, sizeof(sta.sta.ssid));      /* 32 characters have no 0 there; a shorter one brings its own */
        strlcpy((char *)sta.sta.password, pass, sizeof(sta.sta.password));
        /* a home may have several access points of one name: hear them all, take the strongest (a fast scan takes the first) */
        sta.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
        sta.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
        esp_wifi_set_mode(WIFI_MODE_STA);
        aw_way_sta();
        esp_wifi_set_config(WIFI_IF_STA, &sta);
        ESP_LOGI(TAG, "joining the saved home network"); /* neither name nor password is logged */
    }
    memset(pass, 0, sizeof(pass));
    memset(&sta, 0, sizeof(sta));
    esp_wifi_start();
    esp_wifi_set_ps(WIFI_PS_NONE); /* modem sleep would add up to a beacon interval of delay to every byte */
}
