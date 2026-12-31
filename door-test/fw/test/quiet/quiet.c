/* SPDX-License-Identifier: GPL-3.0-only
 * For the emulator, which has no radio: the full firmware as it is, only ESP-IDF's WiFi driver answers "done" and never hears a network. Its set-up network
 * "opens" at once; a saved home network is never found (the router is off). Never part of a file for an adapter. */
#include <stdbool.h>
#include <stdio.h>
#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
/* from the full firmware (aw_net.h) */
bool aw_httpd_running(void);
bool aw_wifi_ready(void);
const char *aw_wifi_mode(void);
/* once a second what is free, and where the firmware is. No WiFi driver here, so none of its buffers either: a real adapter has less */
static void look(void *p)
{
    static int n; static bool page; int ms = (int)(esp_timer_get_time() / 1000);

    (void)p;
    if (!page && aw_httpd_running()) { page = true; printf("##PAGE up at %d ms\n", ms); }
    if (n++ % 10 == 0) printf("##HEAP %d ms free %u lowest %u piece %u, WiFi %s%s, page %s\n", ms, (unsigned)esp_get_free_heap_size(), (unsigned)esp_get_minimum_free_heap_size(),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), aw_wifi_mode(), aw_wifi_ready() ? " ready" : "", page ? "up" : "not yet");
    fflush(stdout);
}
/* the emulated chip's pin 0 reads low: a button held from the first second on, which with two slots means "forget the WiFi and restart". Not pressed, then */
int __real_gpio_get_level(gpio_num_t n);
int __wrap_gpio_get_level(gpio_num_t n) { return n == GPIO_NUM_0 ? 1 : __real_gpio_get_level(n); }
static wifi_mode_t mode;
esp_err_t __wrap_esp_wifi_init(const wifi_init_config_t *c)
{
    static const esp_timer_create_args_t a = {.callback = look, .name = "look"}; esp_timer_handle_t t;

    (void)c;
    return esp_timer_create(&a, &t) == ESP_OK ? esp_timer_start_periodic(t, 100000) : ESP_FAIL;
}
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
