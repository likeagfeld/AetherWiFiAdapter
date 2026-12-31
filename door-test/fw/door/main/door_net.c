/* SPDX-License-Identifier: GPL-3.0-only
 * The Door's own WiFi network, the home network beside it, and our settings, which lie in our own place. */
#include "door.h"
#include <stdio.h>
#include <string.h>
#include "dg_ops.h"
#include "esp_rom_crc.h"
#include "esp_rom_sys.h"
#include "esp_event.h"
#include "esp_flash.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "nvs.h"
#include "nvs_flash.h"
#ifdef DOOR_ETH
#include "esp_eth.h"
#endif

/* BlueRetro's table says "nvs" is at 0x9000, and that is BlueRetro's. Ours has the same name, so WiFi and the full firmware find it */
static esp_partition_t own;
static const aw_store_t store;            /* below */
static char lent[2][65];                  /* on an adapter we may not write to: the WiFi that came with the Door, only until the power goes, so that the PC can read why. Never shown: not on the page, not in the state, not in a log */
/* The WiFi came with the Door itself: 4 KB behind its image, at the next 4 KB border. It goes into our settings, then that part is erased.
 * A power cut in between: the same again at the next start. On an adapter we do not know it is only read. */
static void wifi_take(void)
{
    static uint8_t b[DG_SECTOR]; dg_image m; uint32_t at; char ssid[33] = "", pass[65] = "";

    if (dg_image_check(&dg_flash, DG_DOOR, DG_FULL, NULL, &m)) return;
    at = (m.end + DG_SECTOR - 1) / DG_SECTOR * DG_SECTOR;
    if (at + DG_SECTOR > DG_FULL || esp_flash_read(NULL, b, at, sizeof(b)) != ESP_OK || memcmp(b, "AETHWIFI", 8)) return;
    uint32_t c = (uint32_t)b[106] | (uint32_t)b[107] << 8 | (uint32_t)b[108] << 16 | (uint32_t)b[109] << 24;
    int good = b[8] >= 1 && b[8] <= 32 && (b[9] == 0 || (b[9] >= 8 && b[9] <= 63)) && esp_rom_crc32_le(0, b, 106) == c;

    if (good) {
        memcpy(ssid, b + 10, b[8]); memcpy(pass, b + 42, b[9]);
        if (!door_seen.ok) { memcpy(lent[0], ssid, sizeof(ssid)); memcpy(lent[1], pass, sizeof(pass)); }
        else if (store.set_str(NULL, AW_K_SSID, ssid) || store.set_str(NULL, AW_K_PASS, pass)) return;
    }
    dg_wifi_at = at;
    if (door_seen.ok && esp_flash_erase_region(NULL, at, DG_SECTOR) != ESP_OK) memset(b, 0, 1);
    dg_wifi_at = 0;
    memset(b, 0, sizeof(b)); memset(pass, 0, sizeof(pass));
#ifdef DG_TEST
    if (door_seen.ok) esp_rom_printf("\n##WIFI %d '%s' at %x\n", good, ssid, at);
    else esp_rom_printf("\n##WIFI %d lent at %x\n", good && lent[0][0], at);
#endif
}
void door_store_init(void)
{
    if (!door_seen.ok) { wifi_take(); return; }         /* there nothing is written */
    own = (esp_partition_t){ .flash_chip = esp_flash_default_chip, .type = ESP_PARTITION_TYPE_DATA, .subtype = ESP_PARTITION_SUBTYPE_DATA_NVS,
        .address = DG_NVS, .size = DG_COUNT - DG_NVS, .erase_size = DG_SECTOR, .label = "nvs" };
    if (nvs_flash_init_partition_ptr(&own) != ESP_OK) {
        door_store_wipe();
        nvs_flash_init_partition_ptr(&own);
    }
    wifi_take();
}
void door_store_wipe(void)
{
    if (!door_seen.ok) return;          /* on an adapter we do not know nothing is ours */
    nvs_flash_deinit_partition("nvs");
    esp_flash_erase_region(NULL, DG_NVS, DG_COUNT - DG_NVS);
}
static int set_blob(void *c, const char *k, const uint8_t *v, size_t n)
{
    nvs_handle_t h; esp_err_t e;

    (void)c;
    if (nvs_open("aw", NVS_READWRITE, &h) != ESP_OK) return -1;
    e = nvs_set_blob(h, k, v, n);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e == ESP_OK ? 0 : -1;
}
static int set_str(void *c, const char *k, const char *v) { return set_blob(c, k, (const uint8_t *)v, strlen(v) + 1); }
static int erase(void *c, const char *k)
{
    nvs_handle_t h; esp_err_t e;

    (void)c;
    if (nvs_open("aw", NVS_READWRITE, &h) != ESP_OK) return -1;
    e = nvs_erase_key(h, k);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e == ESP_OK || e == ESP_ERR_NVS_NOT_FOUND ? 0 : -1;
}
static const aw_store_t store = { set_str, set_blob, erase, NULL };
const aw_store_t *door_store(void) { return &store; }
static size_t get(const char *k, void *out, size_t cap)
{
    nvs_handle_t h; size_t n = cap;

    if (nvs_open("aw", NVS_READONLY, &h) != ESP_OK) return 0;
    if (nvs_get_blob(h, k, out, &n) != ESP_OK) n = 0;
    nvs_close(h);
    return n;
}
void door_store_get(const char *k, char *out, size_t cap) { size_t n = get(k, out, cap); out[n < cap ? n : cap - 1] = 0; }      /* stored with their final 0 */
bool door_store_admin(uint8_t blob[AW_ADMIN_BLOB]) { return get(AW_K_ADMIN, blob, AW_ADMIN_BLOB) == AW_ADMIN_BLOB; }

static esp_netif_t *sta, *ap;
static char name[32];
static volatile int state;              /* 0 none, 1 joining, 2 home, 3 failed */
static int fails;
const char *door_net_state(void) { static const char *const t[] = { "none", "joining", "home", "failed" }; return t[state]; }
const char *door_net_name(void) { return name; }
static bool on(esp_netif_t *n, uint32_t peer, esp_netif_ip_info_t *ip)
{
    return n && esp_netif_get_ip_info(n, ip) == ESP_OK && ip->ip.addr && aw_same_subnet((const uint8_t *)&ip->ip.addr, (const uint8_t *)&ip->netmask.addr, (const uint8_t *)&peer);
}
bool door_net_local(uint32_t peer) { esp_netif_ip_info_t ip; return on(ap, peer, &ip) || on(sta, peer, &ip); }
void door_net_ip(uint32_t peer, char *out, size_t cap)
{
    esp_netif_ip_info_t ip = { 0 };

    if (!on(sta, peer, &ip) && ap) esp_netif_get_ip_info(ap, &ip);
    snprintf(out, cap, IPSTR, IP2STR(&ip.ip));
}

/* every name leads to the adapter, so phones open the page by themselves */
static void dns_task(void *arg)
{
    static uint8_t q[256], r[272];
    esp_netif_ip_info_t ip = { 0 }; struct sockaddr_in me = { 0 }, from;
    int s = socket(AF_INET, SOCK_DGRAM, 0);

    (void)arg;
    esp_netif_get_ip_info(ap, &ip);
    me.sin_family = AF_INET; me.sin_port = htons(53); me.sin_addr.s_addr = ip.ip.addr;
    if (s < 0 || bind(s, (struct sockaddr *)&me, sizeof(me)) != 0) vTaskDelete(NULL);
    for (;;) {
        socklen_t fl = sizeof(from);
        int n = recvfrom(s, q, sizeof(q), 0, (struct sockaddr *)&from, &fl);
        size_t m = n > 0 ? aw_dns_reply(q, (size_t)n, (const uint8_t *)&ip.ip.addr, r, sizeof(r)) : 0;

        if (m) sendto(s, r, m, 0, (struct sockaddr *)&from, fl);
        else if (n < 0) vTaskDelay(pdMS_TO_TICKS(100));
    }
}
/* A PC on the home network asks who is there; the adapter answers that PC alone */
static void ask_task(void *arg)
{
    char q[16], r[32]; uint8_t mac[6]; struct sockaddr_in me = { 0 }, from; int s = socket(AF_INET, SOCK_DGRAM, 0);

    (void)arg;
    me.sin_family = AF_INET; me.sin_port = htons(8793);
    if (s < 0 || bind(s, (struct sockaddr *)&me, sizeof(me)) != 0) vTaskDelete(NULL);
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(r, sizeof(r), "AETHER!1 %02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    for (;;) {
        socklen_t fl = sizeof(from); int n = recvfrom(s, q, sizeof(q), 0, (struct sockaddr *)&from, &fl);

        if (n == 8 && !memcmp(q, "AETHER?1", 8) && door_net_local(from.sin_addr.s_addr)) sendto(s, r, strlen(r), 0, (struct sockaddr *)&from, fl);
        else if (n < 0) vTaskDelay(pdMS_TO_TICKS(100));
    }
}
static void ask_start(void) { xTaskCreatePinnedToCore(ask_task, "ask", 3072, NULL, 3, NULL, 0); }
#ifdef DOOR_ETH                         /* the emulator has no radio: its network card stands in for the home network */
static esp_eth_handle_t card;
static void card_stop(void) { esp_eth_stop(card); }     /* before a restart, as the WiFi driver does by itself */
static void got_ip(void *a, esp_event_base_t b, int32_t i, void *d) { (void)a; (void)b; (void)i; (void)d; state = 2; }
void door_net_join(void) { }
void door_net_start(void)
{
    esp_netif_config_t nc = ESP_NETIF_DEFAULT_ETH(); eth_mac_config_t mc = ETH_MAC_DEFAULT_CONFIG(); eth_phy_config_t pc = ETH_PHY_DEFAULT_CONFIG();
    esp_eth_handle_t h = NULL;

    pc.autonego_timeout_ms = 100; (void)dns_task; (void)fails;
    esp_netif_init(); esp_event_loop_create_default();
    sta = esp_netif_new(&nc); strcpy(name, "emulated");
    esp_eth_config_t ec = ETH_DEFAULT_CONFIG(esp_eth_mac_new_openeth(&mc), esp_eth_phy_new_dp83848(&pc));
    ESP_ERROR_CHECK(esp_eth_driver_install(&ec, &h)); ESP_ERROR_CHECK(esp_netif_attach(sta, esp_eth_new_netif_glue(h)));
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, got_ip, NULL); ESP_ERROR_CHECK(esp_eth_start(h));
    card = h; esp_register_shutdown_handler(card_stop); ask_start();
}
#else
static esp_timer_handle_t again;
static void again_cb(void *a) { (void)a; esp_wifi_connect(); }
static void on_event(void *a, esp_event_base_t b, int32_t id, void *d)
{
    static bool dns;

    (void)a; (void)d;
    if (b == WIFI_EVENT && id == WIFI_EVENT_AP_START && !dns) {
        dns = true;
        xTaskCreatePinnedToCore(dns_task, "dns", 3072, NULL, 4, NULL, 0);
    } else if (b == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED && state) {
        fails = state == 2 ? 1 : fails + 1;
        state = fails >= 5 ? 3 : 1;
        esp_timer_stop(again);
        esp_timer_start_once(again, state == 3 ? 20000000 : 1000000);
    } else if (b == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        fails = 0; state = 2;
    }
}
void door_net_join(void)
{
    wifi_config_t c = { 0 }; char pass[65] = "", ssid[33] = "";

    door_store_get(AW_K_SSID, ssid, sizeof(ssid));
    door_store_get(AW_K_PASS, pass, sizeof(pass));
    if (!door_seen.ok) { memcpy(ssid, lent[0], sizeof(ssid)); memcpy(pass, lent[1], sizeof(pass)); }
    memcpy(c.sta.ssid, ssid, 32);
    if (!c.sta.ssid[0]) return;
    memcpy(c.sta.password, pass, sizeof(c.sta.password));
    memset(pass, 0, sizeof(pass));
    c.sta.scan_method = WIFI_ALL_CHANNEL_SCAN; c.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    esp_timer_stop(again);
    state = 0; esp_wifi_disconnect();
    esp_wifi_set_config(WIFI_IF_STA, &c);
    memset(&c, 0, sizeof(c));
    fails = 0; state = 1; esp_timer_start_once(again, 500000);
}
void door_net_start(void)
{
    static const esp_timer_create_args_t t = { .callback = again_cb, .name = "join" };
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT(); wifi_config_t a = { 0 }; uint8_t mac[6];

    esp_netif_init(); esp_event_loop_create_default();
    sta = esp_netif_create_default_wifi_sta(); ap = esp_netif_create_default_wifi_ap();
    esp_netif_set_hostname(sta, "aether-adapter");
    cfg.nvs_enable = 0;                     /* it keeps nothing, and on an adapter we do not know there is no store at all: esp_wifi_init would fail and nobody could read why */
    esp_wifi_init(&cfg); esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    esp_timer_create(&t, &again);
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    snprintf(name, sizeof(name), "Aether-Setup-%02X%02X", mac[4], mac[5]);
    strlcpy((char *)a.ap.ssid, name, sizeof(a.ap.ssid));
    a.ap.ssid_len = (uint8_t)strlen(name); a.ap.channel = 6; a.ap.max_connection = 3; a.ap.authmode = WIFI_AUTH_OPEN;
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    esp_wifi_set_config(WIFI_IF_AP, &a);
    esp_wifi_start(); esp_wifi_set_ps(WIFI_PS_NONE);
    ask_start();
    door_net_join();
}
#endif
