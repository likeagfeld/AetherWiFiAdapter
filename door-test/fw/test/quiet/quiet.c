/* SPDX-License-Identifier: GPL-3.0-only
 * For the emulator, which has no radio: the full firmware as it is, only ESP-IDF's WiFi driver answers "done" and never hears a network. Its set-up network
 * "opens" at once; a saved home network is never found (the router is off). Never part of a file for an adapter. */
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
static wifi_mode_t mode;
esp_err_t __wrap_esp_wifi_init(const wifi_init_config_t *c) { (void)c; return ESP_OK; }
esp_err_t __wrap_esp_wifi_set_storage(wifi_storage_t s) { (void)s; return ESP_OK; }
esp_err_t __wrap_esp_wifi_set_config(wifi_interface_t i, wifi_config_t *c) { (void)i; (void)c; return ESP_OK; }
esp_err_t __wrap_esp_wifi_set_ps(wifi_ps_type_t t) { (void)t; return ESP_OK; }
esp_err_t __wrap_esp_wifi_connect(void) { return ESP_OK; }
esp_err_t __wrap_esp_wifi_sta_get_ap_info(wifi_ap_record_t *r) { (void)r; return ESP_ERR_WIFI_NOT_CONNECT; }
esp_err_t __wrap_esp_wifi_set_mode(wifi_mode_t m) { mode = m; return ESP_OK; }
esp_err_t __wrap_esp_wifi_start(void) { return esp_event_post(WIFI_EVENT, mode == WIFI_MODE_AP ? WIFI_EVENT_AP_START : WIFI_EVENT_STA_START, NULL, 0, portMAX_DELAY); }
/* ESP-IDF's own make these with handlers that ask the driver */
esp_netif_t *__wrap_esp_netif_create_default_wifi_sta(void) { esp_netif_config_t c = ESP_NETIF_DEFAULT_WIFI_STA(); return esp_netif_new(&c); }
esp_netif_t *__wrap_esp_netif_create_default_wifi_ap(void) { esp_netif_config_t c = ESP_NETIF_DEFAULT_WIFI_AP(); return esp_netif_new(&c); }
