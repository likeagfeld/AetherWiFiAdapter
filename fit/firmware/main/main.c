/* Aether WiFi Adapter firmware.
 * Core 1: the Saturn port loop (aw_port.c), nothing else. Core 0: log, and in the "net" variant
 * WiFi, the portal and firmware updates. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aw_pins.h"
#include "aw_port.h"
#include "driver/gpio.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#if CONFIG_AW_NET
#include "net/aw_net.h"
#include "net/aw_upload.h"
#if CONFIG_AW_MODEM
#include "net/aw_mchip.h"
#endif
#if CONFIG_AW_SELF
#include "net/aw_upd.h"
#endif
#if CONFIG_AW_MEAS
#include "net/aw_meas.h"
#endif
aw_rates_t aw_rates;
#define VARIANT "net"
#else
#define VARIANT "wiretest"
#endif

static const char *TAG = "aether";

#define HEALTHY_AFTER_S 20  /* portal and network up this long: the firmware counts as good */
#define BUTTON_SETUP_S 5

static void log_port(void)
{
    static aw_link_stats_t last[AW_PORT_MAX_SETS];
    static uint32_t shown_steps[AW_PORT_MAX_SETS], shown_quiet[AW_PORT_MAX_SETS];
    static uint8_t shown_state[AW_PORT_MAX_SETS];
    static int since;
    aw_port_snapshot_t p;
    int moved = 0, state = 0;

    /* A line at once when the link's state changes; every 10 s while the port moves; every 60 s otherwise.
     * The log is a 32 KB ring read over WiFi: a line a second would push the start of a test out of it. */
    for (int s = 0; s < aw_port_count(); s++) {
        uint8_t st;
        aw_port_snapshot(s, &p);
#if CONFIG_AW_NET
        if (s == 0) {
            aw_rates.up_per_s = p.stats.up_bytes - last[s].up_bytes;
            aw_rates.down_per_s = p.stats.down_bytes - last[s].down_bytes;
        }
#endif
        last[s] = p.stats;
        st = (uint8_t)(p.awake | (p.linked << 1) | (p.mode << 2) | ((p.stats.knocks & 3u) << 4) | ((p.stats.sleeps & 3u) << 6));
        state |= st != shown_state[s];
        moved |= p.stats.steps != shown_steps[s] || p.stats.quiet_edges != shown_quiet[s];
    }
    since++;
    if (!state && !(moved && since >= 10) && since < 60) {
        return;
    }
    since = 0;
    for (int s = 0; s < aw_port_count(); s++) {
        aw_port_snapshot(s, &p);
        shown_steps[s] = p.stats.steps;
        shown_quiet[s] = p.stats.quiet_edges;
        shown_state[s] = (uint8_t)(p.awake | (p.linked << 1) | (p.mode << 2) | ((p.stats.knocks & 3u) << 4) | ((p.stats.sleeps & 3u) << 6));
        /* "quiet" counts TH/TR changes seen before any knock: it shows the lines are alive */
        ESP_LOGI(TAG, "port set=%u awake=%u linked=%u mode=%u frames=%lu steps=%lu up=%lu/%luB refused=%lu dup=%lu "
                 "down=%lu/%luB resent=%lu drop=%lu knocks=%lu sleeps=%lu strays=%lu quiet=%lu worst=%lu.%luus",
                 p.pinset_id, p.awake, p.linked, p.mode, (unsigned long)p.stats.frames, (unsigned long)p.stats.steps,
                 (unsigned long)p.stats.up_ok, (unsigned long)p.stats.up_bytes, (unsigned long)p.stats.up_refused,
                 (unsigned long)p.stats.up_dup, (unsigned long)p.stats.down_ok, (unsigned long)p.stats.down_bytes,
                 (unsigned long)p.stats.down_resent, (unsigned long)p.stats.fifo_drop, (unsigned long)p.stats.knocks,
                 (unsigned long)p.stats.sleeps, (unsigned long)p.stats.strays, (unsigned long)p.stats.quiet_edges,
                 (unsigned long)(p.worst_answer_us_x10 / 10), (unsigned long)(p.worst_answer_us_x10 % 10));
    }
}

void app_main(void)
{
    const esp_app_desc_t *d = esp_app_get_description();
    int led = 0, held = 0;
    uint32_t up_s = 0;
#if CONFIG_AW_NET
    int healthy_s = 0, confirmed = 0;

    aw_log_start();
    aw_store_init();
    aw_ota_boot_check();
#if CONFIG_AW_SELF
    aw_upd_start();
#endif
#if CONFIG_AW_MEAS
    aw_meas_start();
#endif
#endif
    ESP_LOGI(TAG, "Aether WiFi Adapter %s (%s), built with ESP-IDF %s", d->version,
             VARIANT, d->idf_ver);
    if (strstr(d->version, "-crashtest")) {
        /* Test image only (tools/build-in-container.sh): stands in for a firmware that does not come up. */
        ESP_LOGE(TAG, "crash-test image: stopping on purpose");
        vTaskDelay(pdMS_TO_TICKS(3000));
        abort();
    }

    if (AW_LED_GPIO >= 0) {
        gpio_reset_pin(AW_LED_GPIO);
        gpio_set_direction(AW_LED_GPIO, GPIO_MODE_OUTPUT);
    }
    if (AW_BUTTON_GPIO >= 0) {
        gpio_reset_pin(AW_BUTTON_GPIO);
        gpio_set_direction(AW_BUTTON_GPIO, GPIO_MODE_INPUT);
        gpio_set_pull_mode(AW_BUTTON_GPIO, GPIO_PULLUP_ONLY);
    }
    aw_port_start();
#if CONFIG_AW_MODEM
    aw_mchip_start();
#endif
#if CONFIG_AW_NET
    aw_wifi_start();
    aw_httpd_start();
#endif

    for (;;) {
        aw_port_snapshot_t p = {0};

        vTaskDelay(pdMS_TO_TICKS(250));
        if (aw_port_count() > 0) {
            aw_port_snapshot(0, &p);
        }
        /* LED: fast blink = linked to the Saturn; slow blink = set-up mode; steady = otherwise */
        if (AW_LED_GPIO >= 0) {
            int slow = 0;
#if CONFIG_AW_NET
            slow = !aw_wifi_ready() || aw_wifi_ap_name()[0] != 0;
#endif
            led = p.linked ? !led : (slow ? ((up_s / 2) & 1) : 1);
            gpio_set_level(AW_LED_GPIO, led);
        }
        if ((++up_s & 3) != 0) {
            continue;
        }
        /* once a second */
        log_port();
#if CONFIG_AW_MODEM
        aw_mchip_tick();
#endif
#if CONFIG_AW_NET
#if CONFIG_AW_MEAS_PAGES
        aw_meas_tick();
        confirmed = 1; /* never by itself: any restart goes back to the firmware before (keep=1 changes that) */
#endif
#if CONFIG_AW_SELF
        aw_upd_tick(aw_httpd_running() && aw_wifi_ready());
        confirmed = 1;
#endif
        if (!confirmed && aw_httpd_running() && aw_wifi_ready() && ++healthy_s >= HEALTHY_AFTER_S && !aw_upload_hold()) {
            confirmed = 1;
            aw_ota_confirm();
        }
        if (AW_BUTTON_GPIO >= 0) {
            held = gpio_get_level(AW_BUTTON_GPIO) == 0 ? held + 1 : 0;
            if (held == BUTTON_SETUP_S) {
                /* the button is the owner's way back in: WiFi details and the adapter password both go */
                ESP_LOGW(TAG, "button held: back to set-up mode");
                aw_store_forget_wifi();
                aw_store_forget_admin();
                aw_restart_soon();
            }
        }
#else
        (void)held;
#endif
    }
}
