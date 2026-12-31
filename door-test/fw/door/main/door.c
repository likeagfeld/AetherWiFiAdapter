/* SPDX-License-Identifier: GPL-3.0-only
 * The Door, once the guard has let it run. */
#include "door.h"
#include "dg_ops.h"
#include "driver/gpio.h"
#include "esp_app_desc.h"
#include "esp_flash.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "esp_timer.h"
#include "freertos/task.h"

#define BUTTON 0                /* [SRC] BlueRetro HW1: the button is on IO0, the light on IO17 */
#define LIGHT  17
#define BACK_S 15               /* held this long: back to BlueRetro */
#define WELL_S 10
#define LEAVE_S 600             /* an adapter we may not stay on: BlueRetro comes back by itself */

static int pressed(void)
{
#ifdef DG_TEST                          /* the emulated chip has no button. Order 9: held from 2 s to 20 s after the first look; 10: from 2 s for ever; 11: from the start to 20 s */
    static int64_t first; dg_orders o; int64_t t;

    if (!first) first = esp_timer_get_time();
    t = (esp_timer_get_time() - first) / 1000000;

    if (esp_flash_read(NULL, &o, DG_ORDERS, sizeof(o)) != ESP_OK || o.magic != 0x54534554 || o.todo < 9 || o.todo > 11) return 0;
    return (o.todo == 11 || t >= 2) && (o.todo == 10 || t < 20);
#else
    return gpio_get_level(BUTTON) == 0;
#endif
}
/* Held for 15 s and let go: back to BlueRetro. It acts on letting go, for the button is the chip's boot pin (a restart while it is held may end in
 * the chip's download mode: unconfirmed). A button that is stuck, or held since the start, does nothing. 1: the light says "let go now" */
static int button(void)
{
    static int64_t since = -1; int64_t now = esp_timer_get_time(); int long_enough = since > 0 && now - since >= BACK_S * 1000000LL;

    if (pressed()) { if (!since) since = now; return since > 0 && long_enough; }
    since = 0;
    if (long_enough && !door_busy() && !door_back()) { door_store_wipe(); esp_restart(); }
    return 0;
}
void app_main(void)
{
    door_look();
    esp_rom_printf("\nAether Door %s: %s\n", esp_app_get_description()->version, door_seen.ok ? "ok" : door_seen.why);
    door_store_init();                          /* writes; on an adapter we do not know nothing is written */
    gpio_reset_pin(LIGHT); gpio_set_direction(LIGHT, GPIO_MODE_OUTPUT);
    gpio_reset_pin(BUTTON); gpio_set_direction(BUTTON, GPIO_MODE_INPUT); gpio_set_pull_mode(BUTTON, GPIO_PULLUP_ONLY);
    door_net_start();
    door_web_start();
#ifdef DG_TEST
    esp_rom_printf("\n##DOOR UP ok %d why '%s' blueretro '%s' full '%s' kept %d start %d at %d ms\n", door_seen.ok, door_seen.why, door_seen.blueretro, door_full(), door_kept(), dg_started.why, (int)(esp_timer_get_time() / 1000));
#endif
    for (int s = 1;; s++) {
        for (int i = 0; i < 4; i++) { int now = button(); gpio_set_level(LIGHT, now || i < 2); vTaskDelay(pdMS_TO_TICKS(250)); }
        if (s == WELL_S) door_well();
        if (!door_seen.ok && s == LEAVE_S) { (void)door_back(); esp_restart(); }
    }
}
