/* SPDX-License-Identifier: GPL-3.0-only */
#include "esp_flash.h"
#include "dg_ops.h"
#ifdef DG_TEST
#include <string.h>
#include "esp_rom_sys.h"
static uint32_t ops = 0x100;            /* the guard counts its own from 0: a cut can be aimed at either */
static dg_orders ord;
static void cut_here(void) { esp_rom_printf("\n##CUT\n"); for (;;) ; }
static int due(void)
{
    if (ops == 0x100) esp_flash_read(NULL, &ord, DG_ORDERS, sizeof ord);
    return ord.magic == 0x54534554 && ops++ == ord.cut_op;
}
#endif
static int rd(uint32_t at, void *to, uint32_t n) { return esp_flash_read(NULL, to, at, n) != ESP_OK; }
static int wr(uint32_t at, const void *from, uint32_t n)
{
#ifdef DG_TEST
    if (due()) {
        uint32_t w[8]; memcpy(w, from, n);
        if (ord.cut_how == 2) for (unsigned i = 0; i < n / 4; i++) w[i] |= 0x55555555;
        if (ord.cut_how) esp_flash_write(NULL, w, at, ord.cut_how == 1 ? n / 2 : n);
        cut_here();
    }
#endif
    return esp_flash_write(NULL, from, at, n) != ESP_OK;
}
static int er(uint32_t at)
{
#ifdef DG_TEST
    if (due()) { if (ord.cut_how) esp_flash_erase_region(NULL, at, DG_SECTOR); cut_here(); }
#endif
    return esp_flash_erase_region(NULL, at, DG_SECTOR) != ESP_OK;
}
const dg_ops dg_flash = { rd, wr, er };
