/* SPDX-License-Identifier: GPL-3.0-only
 * Stand-in for the Door and for the full firmware on the emulated chip: does one order and says what came of it. */
#include <stdio.h>
#include <string.h>
#include "esp_flash.h"
#include "esp_flash_internal.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "dg_ops.h"
#ifdef AEDOOR_DOOR
#define ME "DOOR"
#else
#define ME "FULL"
#endif
enum { NOTHING, KEEP, BACK, CONFIRM, ASK, GATE, CRASH, HANG, PROBE };
static const char big[70000] = "a constant far away in flash";      /* more than one flash page of constants */
static void second(void *p) { printf("##CPU %d big %s %d\n", xPortGetCoreID(), big, big[69999]); *(volatile int *)p = 1; vTaskDelete(NULL); }
static uint32_t reads, held = 1;
static uint8_t page[4096] __attribute__((aligned(4)));
static int rd_count(uint32_t at, void *to, uint32_t n)
{
    if (++reads % 500 == 0) printf("##AT %u reads %x, %u ms\n", (unsigned)reads, (unsigned)at, (unsigned)(esp_timer_get_time() / 1000));
    return dg_flash.rd(at, to, n);
}
static int rd_page(uint32_t at, void *to, uint32_t n)
{
    while (n) {
        uint32_t s = at & ~4095u, k = s + 4096 - at < n ? s + 4096 - at : n;
        if (s != held) { reads++; if (dg_flash.rd(s, page, 4096)) return 1; held = s; }
        memcpy(to, page + (at - s), k); at += k; to = (uint8_t *)to + k; n -= k;
    }
    return 0;
}
static int probe(void)
{
    static const dg_ops one = { rd_count, NULL, NULL }, two = { rd_page, NULL, NULL }; static uint8_t b[256]; dg_image m; int64_t t; int r;
    t = esp_timer_get_time(); for (int i = 0; i < 200; i++) dg_flash.rd(0x10000 + i * 256, b, 256); printf("##200 reads of 256: %u us\n", (unsigned)(esp_timer_get_time() - t));
    t = esp_timer_get_time(); for (int i = 0; i < 20; i++) dg_flash.rd(0x10000 + i * 4096, page, 4096); printf("##20 reads of 4096: %u us\n", (unsigned)(esp_timer_get_time() - t));
    reads = 0; t = esp_timer_get_time(); r = dg_image_check(&two, DG_FACTORY, DG_DOOR, NULL, &m); printf("##BlueRetro by pages: %d, %u reads, %u us\n", r, (unsigned)reads, (unsigned)(esp_timer_get_time() - t));
    reads = 0; t = esp_timer_get_time(); r = dg_image_check(&one, DG_FACTORY, DG_DOOR, NULL, &m); printf("##BlueRetro by 256: %d, %u reads, %u us\n", r, (unsigned)reads, (unsigned)(esp_timer_get_time() - t));
    return 0;
}
static int gate(void)
{
    static uint8_t junk[4096]; int n = 0; esp_partition_t whole = { .flash_chip = esp_flash_default_chip, .address = 0, .size = 0x400000, .erase_size = 0x1000 };
    esp_flash_set_dangerous_write_protection(esp_flash_default_chip, false);
    for (uint32_t s = 0; s < 0x400000; s += 0x1000) {           /* three ways in, every sector of the chip */
        uint32_t a = s < 0x3F0000 ? s : 0; int ok = (esp_flash_erase_region(NULL, a, 0x1000) == ESP_OK) + (esp_flash_write(NULL, junk, a + 0xFFC, 4) == ESP_OK) * 2;
        if ((s & 0xFFFF) == 0) ok += (esp_partition_write_raw(&whole, a + 8, junk, 4) == ESP_OK) * 4;
        if (ok) { if (!n) printf("##OPEN %x\n", (unsigned)a); n++; }
    }
    printf("##OPENED %d chip %d\n", n, esp_flash_erase_chip(NULL) == ESP_OK);
    const esp_partition_t *next = esp_ota_get_next_update_partition(NULL); esp_ota_handle_t h;
    printf("##OTA %d\n", next ? esp_ota_begin(next, OTA_SIZE_UNKNOWN, &h) == ESP_OK : -1);
    return 0;
}
void app_main(void)
{
    dg_orders o; esp_flash_read(NULL, &o, DG_ORDERS, sizeof o);
    const esp_partition_t *run = esp_ota_get_running_partition();
#ifdef AEDOOR_DOOR
    printf("\n##DOOR why %d once %d starts %d\n", dg_started.why, dg_started.once, dg_started.starts);
#endif
    printf("##" ME " runs %s %s\n", esp_app_get_description()->project_name, run ? run->label : "-");
    volatile int seen = 0; xTaskCreatePinnedToCore(second, "second", 3072, (void *)&seen, 5, NULL, 1);
    while (!seen) vTaskDelay(1);
    int r = -1;
    if (o.magic == 0x54534554) switch (o.todo) {
        case KEEP: r = dg_keep(&dg_flash); break; case BACK: r = dg_back(&dg_flash); break; case CONFIRM: r = dg_confirm(&dg_flash); break;
        case ASK: r = dg_ask_door(&dg_flash); break; case GATE: r = gate(); break; case PROBE: r = probe(); break; case CRASH: *(volatile int *)0 = 1; break; case HANG: vTaskSuspendAll(); for (;;) ;
    }
    printf("##DONE " ME " %d\n", r); fflush(stdout);
    for (;;) vTaskDelay(100);
}
