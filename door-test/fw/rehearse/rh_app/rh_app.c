/* SPDX-License-Identifier: GPL-3.0-only
 * In every program the chooser starts: ten seconds after the start it says "this one went well". Three starts without that,
 * and the chooser gives the adapter back to our own firmware. */
#include <stdbool.h>
#include <stddef.h>
#include "dg_core.h"
#include "esp_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifdef RH_BLUERETRO
/* BlueRetro's own check only knows its table. Here: the Door's place and its own settings, nothing else in the flash */
bool __wrap_esp_partition_main_flash_region_safe(size_t at, size_t n)
{
    return n && at + n > at && ((at >= DG_DOOR && at + n <= DG_DOOR_END) || (at >= DG_OD && at + n <= 0x400000));
}
#endif
static void well(void *p)
{
    static uint32_t b[64]; uint32_t last = 0, w = 0, zero = 0; bool end = false;

    (void)p;
    vTaskDelay(pdMS_TO_TICKS(10000));
    for (uint32_t i = 0; i < DG_SECTOR && !end; i += sizeof(b)) {
        if (esp_flash_read(NULL, b, DG_HOME + i, sizeof(b)) != ESP_OK) break;
        for (unsigned k = 0; k < sizeof(b) / 4; k++) {
            if (b[k] == 0xFFFFFFFF) { end = true; break; }
            last = DG_HOME + i + k * 4; w = b[k];
        }
    }
    if (last && w) esp_flash_write(NULL, &zero, last, 4);
    vTaskDelete(NULL);
}
#ifdef RH_OTA_TEST
/* the emulated chip has no Bluetooth: order 20 makes the calls BlueRetro's updater makes (att_cfg.c), with a file that lies ready at DG_FULL */
#include <stdio.h>
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
/* BlueRetro's own released file crashes in the emulator on the radio's first register, as this one would */
int __wrap_esp_bt_controller_init(void *cfg) { (void)cfg; printf("##NO RADIO HERE\n"); fflush(stdout); vTaskSuspend(NULL); return -1; }
static void ota(void *p)
{
    static uint8_t b[244]; uint32_t o[8]; esp_ota_handle_t h = 0; const esp_partition_t *to; esp_err_t e;

    (void)p;
    if (esp_flash_read(NULL, o, DG_ORDERS_AT, sizeof(o)) != ESP_OK || o[0] != 0x54534554 || o[5] != 20) vTaskDelete(NULL);
    vTaskDelay(pdMS_TO_TICKS(3000));
    to = esp_ota_get_next_update_partition(NULL);
    printf("##OTA into %s at %lx\n", to ? to->label : "-", to ? (unsigned long)to->address : 0ul);
    e = esp_ota_begin(to, OTA_SIZE_UNKNOWN, &h); printf("##OTA begin %d\n", e);
    for (uint32_t i = 0; !e && i < o[6]; i += sizeof(b)) {
        uint32_t n = o[6] - i < sizeof(b) ? o[6] - i : sizeof(b);
        if (i % (sizeof(b) * 256) == 0) printf("##OTA at %lx, %lu ms\n", (unsigned long)i, (unsigned long)(esp_log_timestamp()));
        esp_flash_read(NULL, b, DG_FULL + i, (n + 3) & ~3u); e = esp_ota_write(h, b, n);
    }
    printf("##OTA written %d\n", e);
    if (!e && !(e = esp_ota_end(h))) e = esp_ota_set_boot_partition(to);
    printf("##OTA done %d\n", e); fflush(stdout);
    if (!e) esp_restart();
    vTaskDelete(NULL);
}
#endif
void __real_app_main(void);
void __wrap_app_main(void)
{
    xTaskCreatePinnedToCore(well, "well", 2560, NULL, 1, NULL, 0);
#ifdef RH_OTA_TEST
    xTaskCreatePinnedToCore(ota, "ota", 4096, NULL, 1, NULL, 0);
#endif
    __real_app_main();
}
