/* As much of ESP-IDF as aw_wifi.c and aw_store.c touch: settings kept in RAM, a WiFi driver that keeps what it is told. */
#ifndef JOIN_STUB_H
#define JOIN_STUB_H
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
typedef int esp_err_t;
enum { ESP_OK = 0, ESP_ERR_NVS_NOT_FOUND = 0x1102, ESP_ERR_NVS_INVALID_LENGTH = 0x110C, ESP_ERR_NVS_NO_FREE_PAGES = 0x110D,
       ESP_ERR_NVS_NEW_VERSION_FOUND = 0x1110 };
#define ESP_LOGI(t, ...) do { (void)(t); if (0) printf(__VA_ARGS__); } while (0)
#define ESP_LOGW ESP_LOGI

/* nvs */
typedef int nvs_handle_t;
enum { NVS_READONLY, NVS_READWRITE };
esp_err_t nvs_flash_init(void);
esp_err_t nvs_flash_erase(void);
esp_err_t nvs_open(const char *ns, int how, nvs_handle_t *h);
void nvs_close(nvs_handle_t h);
esp_err_t nvs_commit(nvs_handle_t h);
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *v, size_t n);
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *v, size_t *n);
esp_err_t nvs_erase_key(nvs_handle_t h, const char *key);

/* events, timer, tasks */
typedef const char *esp_event_base_t;
static const char WIFI_EVENT[] = "wifi", IP_EVENT[] = "ip";
enum { ESP_EVENT_ANY_ID = -1, WIFI_EVENT_STA_START = 2, WIFI_EVENT_STA_DISCONNECTED = 5, WIFI_EVENT_AP_START = 12, WIFI_EVENT_AP_STOP, IP_EVENT_STA_GOT_IP = 0 };
typedef void (*esp_event_handler_t)(void *, esp_event_base_t, int32_t, void *);
static inline int esp_event_loop_create_default(void) { return 0; }
static inline int esp_event_handler_register(esp_event_base_t b, int id, esp_event_handler_t f, void *a) { (void)b; (void)id; (void)f; (void)a; return 0; }
typedef struct { void (*callback)(void *); const char *name; } esp_timer_create_args_t;
typedef int esp_timer_handle_t;
static inline int esp_timer_create(const esp_timer_create_args_t *a, esp_timer_handle_t *h) { (void)a; *h = 1; return 0; }
static inline int esp_timer_stop(esp_timer_handle_t h) { return (int)h * 0; }
static inline int esp_timer_start_once(esp_timer_handle_t h, uint64_t us) { (void)us; return (int)h * 0; }
static inline int xTaskCreatePinnedToCore(void (*f)(void *), const char *n, int s, void *a, int p, void *h, int c) { (void)f; (void)n; (void)s; (void)a; (void)p; (void)h; return c; }
static inline void vTaskDelete(void *t) { (void)t; }
enum { ESP_MAC_WIFI_SOFTAP };
static inline int esp_read_mac(uint8_t *m, int which) { (void)which; memset(m, 0, 6); return 0; }

/* netif, mdns */
typedef struct { int unused; } esp_netif_t;
typedef struct { uint32_t addr; } esp_ip4_addr_t;
typedef struct { esp_ip4_addr_t ip, netmask, gw; } esp_netif_ip_info_t;
typedef struct { esp_netif_ip_info_t ip_info; } ip_event_got_ip_t;
#define IPSTR "%u"
#define IP2STR(a) (unsigned)(a)->addr
#define ESP_IPADDR_TYPE_V4 0
typedef struct { struct { int type; union { esp_ip4_addr_t ip4; } u_addr; } addr; } mdns_ip_addr_t;
static inline int esp_netif_init(void) { return 0; }
static inline esp_netif_t *esp_netif_create_default_wifi_sta(void) { return NULL; }
static inline esp_netif_t *esp_netif_create_default_wifi_ap(void) { return NULL; }
static inline int esp_netif_set_hostname(esp_netif_t *n, const char *h) { (void)n; (void)h; return 0; }
static inline int esp_netif_get_ip_info(esp_netif_t *n, esp_netif_ip_info_t *i) { (void)n; (void)i; return 0; }
static inline int mdns_init(void) { return 0; }
static inline int mdns_hostname_set(const char *n) { (void)n; return 0; }
static inline int mdns_instance_name_set(const char *n) { (void)n; return 0; }
static inline int mdns_service_add(const char *i, const char *s, const char *p, int port, void *t, int n) { (void)i; (void)s; (void)p; (void)port; (void)t; return n; }
static inline int mdns_delegate_hostname_add(const char *n, const mdns_ip_addr_t *a) { (void)n; (void)a; return 0; }
static inline int mdns_delegate_hostname_set_address(const char *n, const mdns_ip_addr_t *a) { (void)n; (void)a; return 0; }

/* wifi: the field sizes are the driver's own */
typedef struct { int unused; } wifi_init_config_t;
#define WIFI_INIT_CONFIG_DEFAULT() {0}
enum { WIFI_IF_STA, WIFI_IF_AP, WIFI_MODE_STA, WIFI_MODE_AP, WIFI_MODE_APSTA, WIFI_STORAGE_RAM, WIFI_PS_NONE, WIFI_AUTH_OPEN, WIFI_ALL_CHANNEL_SCAN, WIFI_CONNECT_AP_BY_SIGNAL };
typedef struct { uint8_t bssid[6]; uint8_t primary; int8_t rssi; } wifi_ap_record_t;
typedef union {
    struct { uint8_t ssid[32], password[64]; uint8_t ssid_len, channel; int authmode; uint8_t max_connection; } ap;
    struct { uint8_t ssid[32], password[64]; int scan_method, sort_method; } sta;
} wifi_config_t;
esp_err_t esp_wifi_set_config(int which, wifi_config_t *c);
esp_err_t esp_wifi_set_mode(int mode);
static inline int esp_wifi_init(wifi_init_config_t *c) { (void)c; return 0; }
static inline int esp_wifi_set_storage(int s) { return s * 0; }
static inline int esp_wifi_start(void) { return 0; }
static inline int esp_wifi_connect(void) { return 0; }
static inline int esp_wifi_set_ps(int p) { return p * 0; }
static inline int esp_wifi_sta_get_ap_info(wifi_ap_record_t *a) { (void)a; return -1; }

static inline size_t join_strlcpy(char *d, const char *s, size_t cap)
{
    size_t n = strlen(s), k = n < cap ? n : cap - 1;

    if (cap) { memcpy(d, s, k); d[k] = 0; }
    return n;
}
#define strlcpy join_strlcpy
#endif
