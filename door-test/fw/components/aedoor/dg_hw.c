/* SPDX-License-Identifier: GPL-3.0-only
 * The Door's entry point, called by BlueRetro's bootloader in place of ESP-IDF's start-up: guard, then either the
 * full firmware, the Door, or a restart into BlueRetro. Runs from RAM, on the bootloader's stack, one CPU, no RTOS. */
#include <string.h>
#include "esp_attr.h"
#include "esp_rom_sys.h"
#include "esp_rom_spiflash.h"
#include "hal/cache_ll.h"
#include "hal/rwdt_ll.h"
#include "soc/dport_reg.h"
#include "soc/rtc_cntl_struct.h"
#include "dg_ops.h"

#ifdef AEDOOR_CHOOSER
#include "ch_core.h"
#endif

extern void call_start_cpu0(void) __attribute__((noreturn));
extern void Cache_Read_Disable_rom(int cpu);
extern void Cache_Read_Enable_rom(int cpu);
extern void Cache_Flush_rom(int cpu);

#ifndef AEDOOR_CHOOSER
DRAM_ATTR dg_info dg_started = { DG_NO_ENTRY, 1, 0 };       /* initialised: start-up clears only .bss */
#endif

#ifdef DG_TEST
#ifdef AEDOOR_CHOOSER
static DRAM_ATTR uint32_t ops = 0x7E57 + 0x200;     /* the chooser's writes have numbers of their own */
#else
static DRAM_ATTR uint32_t ops = 0x7E57;
#endif
static DRAM_ATTR dg_orders ord = { 1, 0, 0, 0, 0, 0 };
static void cut_here(void) { esp_rom_printf("\n##CUT\n"); for (;;) ; }
static void stage(uint32_t n)
{
    if (ord.magic != 0x54534554 || ord.stage != n) return;
    esp_rom_printf("\n##STAGE %d %s\n", n, ord.kind == 1 ? "crash" : "hang");
    if (ord.kind == 1) *(volatile uint32_t *)0 = 0;
    for (;;) ;
}
#else
#define stage(n) ((void)0)
#endif

static int rom_rd(uint32_t at, void *to, uint32_t n)
{
    uint32_t w[64];
    if (!(at % 4) && !(n % 4) && !((uint32_t)to % 4)) return esp_rom_spiflash_read(at, to, n) != ESP_ROM_SPIFLASH_RESULT_OK;
    if (at % 4 || n % 4 || n > sizeof w || esp_rom_spiflash_read(at, w, n) != ESP_ROM_SPIFLASH_RESULT_OK) return 1;
    memcpy(to, w, n); return 0;
}
/* From the first write on: a hang restarts the chip after 9 s, counted anew from every write. Until then the bootloader's own runs. */
static void watchdog(void)
{
    rwdt_ll_write_protect_disable(&RTCCNTL);
    rwdt_ll_disable(&RTCCNTL);
    rwdt_ll_disable_stage(&RTCCNTL, WDT_STAGE1); rwdt_ll_disable_stage(&RTCCNTL, WDT_STAGE2); rwdt_ll_disable_stage(&RTCCNTL, WDT_STAGE3);
    rwdt_ll_config_stage(&RTCCNTL, WDT_STAGE0, 9 * 150000, WDT_STAGE_ACTION_RESET_RTC);
    rwdt_ll_feed(&RTCCNTL);
    rwdt_ll_enable(&RTCCNTL);
    rwdt_ll_write_protect_enable(&RTCCNTL);
}

/* the last word on where this program may write, whatever its callers think */
static int allowed(uint32_t at, uint32_t n)
{
#ifdef AEDOOR_CHOOSER
    if (at % DG_SECTOR == 24 && n == 4 && (at == 0xD018 || at == 0xE018)) return 1;     /* the mark in a start entry; never with an erase */
    return at >= DG_OD && at + n <= DG_ORDERS_AT;
#elif defined(AEDOOR_REHEARSE)
    return at >= DG_COUNT && at + n <= DG_OD + 2 * DG_SECTOR;
#else
    if (dg_far != DG_FAR_NONE && ((at == dg_far + 24 && n == 4) || (at == dg_far && n == DG_SECTOR))) return 1;      /* the one entry that started us, wherever a strange table has it */
    return at >= 0x9000 && at + n <= DG_OWN_END;                    /* a table we do not know can have its entries elsewhere */
#endif
}
static int rom_wr(uint32_t at, const void *from, uint32_t n)
{
    uint32_t w[8];
    if (!allowed(at, n)) return 1;
    if (at % 4 || n % 4 || n > sizeof w) return 1;
    memcpy(w, from, n);
#ifdef DG_TEST
    if (ord.magic == 0x54534554 && ops++ - 0x7E57 == ord.cut_op) {
        if (ord.cut_how == 2) for (unsigned i = 0; i < n / 4; i++) w[i] |= 0x55555555;
        if (ord.cut_how) esp_rom_spiflash_write(at, w, ord.cut_how == 1 && n > 4 ? n / 2 : n);
        cut_here();
    }
#endif
    int bad = esp_rom_spiflash_write(at, w, n) != ESP_ROM_SPIFLASH_RESULT_OK;
    watchdog(); return bad;
}
static int rom_er(uint32_t at)
{
    if (at % DG_SECTOR || !allowed(at, DG_SECTOR)) return 1;
#ifdef DG_TEST
    if (ord.magic == 0x54534554 && ops++ - 0x7E57 == ord.cut_op) { if (ord.cut_how) esp_rom_spiflash_erase_sector(at / DG_SECTOR); cut_here(); }
#endif
    int bad = esp_rom_spiflash_erase_sector(at / DG_SECTOR) != ESP_ROM_SPIFLASH_RESULT_OK;
    watchdog(); return bad;
}

/* The full firmware's RAM parts lie where the guard itself runs, so the last step runs from the second CPU's cache RAM,
 * as the bootloader does, and like it copies out of mapped flash. Copied there: no calls and no constants outside
 * itself, everything comes in with g. */
#define STUB_AT 0x40078000u
#define MMU     ((volatile uint32_t *)0x3FF10000)       /* this CPU's flash map, 64 KB an entry; the other CPU's: */
#define MMU_2   ((volatile uint32_t *)0x3FF12000)
#define UNUSED  0x100u
#define WINDOW  40                                      /* the full firmware as a whole, for the copy: from this entry on */
#define WINDOW_AT (0x3F400000u + (WINDOW << 16))
typedef struct {
    uint32_t entry; int n; dg_seg s[16];
    void (*off)(int), (*flush)(int), (*on)(int);
    volatile uint32_t *window; int pages;
} last_step;
static void __attribute__((noinline, noclone, section(".iram1.dgstub"))) stub(const last_step *g)
{
    for (int i = 0; i < g->n; i++) {
        const volatile uint32_t *from = (const volatile uint32_t *)g->s[i].at; volatile uint32_t *to = (volatile uint32_t *)g->s[i].to;
        for (uint32_t k = g->s[i].n / 4; k; k--) *to++ = *from++;
    }
    g->off(0); g->flush(0);
    for (int i = 0; i < g->pages; i++) g->window[i] = UNUSED;
    g->on(0);
    __asm__ volatile("memw\nisync");
    ((void (*)(void))g->entry)();
    for (;;) ;
}
static void __attribute__((noinline, section(".iram1.dgstub_end"))) stub_end(void) { __asm__ volatile("nop"); }

static void map(const dg_seg *s, cache_bus_mask_t bus)
{
    /* the ROM's function for this is not the same in every chip revision: the entries are written here. Constants start at
     * entry 0 (0x3F400000), code at 64 (0x40000000) */
    uint32_t e = (s->to < 0x40000000u ? 0 : 64) + ((s->to & 0x3FFFFF) >> 16), n = (s->n + (s->to & 0xFFFF) + 0xFFFF) >> 16;
    for (uint32_t i = 0; i < n; i++) MMU[e + i] = MMU_2[e + i] = (s->at >> 16) + i;
    cache_ll_l1_enable_bus(0, bus); cache_ll_l1_enable_bus(1, bus);
}
static void load(uint32_t at, uint32_t limit, const char *name)         /* returns only if it did not even begin */
{
    int pages = (int)((limit - at + 0xFFFF) >> 16);
    dg_image m; last_step g; uint32_t from = (uint32_t)stub & ~3u, len = (uint32_t)stub_end - from;
    if ((uint32_t)&g < 0x3FFE0000 || (uint32_t)&g >= 0x40000000 || len > 1024) return;      /* the stack must be out of the way */
    if (dg_image_check(&(const dg_ops){ rom_rd, rom_wr, rom_er }, at, limit, name, &m)) return;
    if (m.drom.to + m.drom.n > WINDOW_AT) return;
    g.entry = m.entry; g.n = m.nram; memcpy(g.s, m.ram, sizeof g.s);
    for (int i = 0; i < g.n; i++) g.s[i].at += WINDOW_AT - at;
    g.off = Cache_Read_Disable_rom; g.flush = Cache_Flush_rom; g.on = Cache_Read_Enable_rom; g.window = MMU + WINDOW; g.pages = pages;
    stage(3);
    for (int i = 0; i < 256; i++) MMU[i] = MMU_2[i] = UNUSED;
    map(&m.drom, CACHE_BUS_DBUS0); map(&m.irom, CACHE_BUS_IBUS0);
    for (int i = 0; i < pages; i++) MMU[WINDOW + i] = (at >> 16) + i;
    for (uint32_t i = 0; i < len; i += 4) *(volatile uint32_t *)(STUB_AT + i) = *(volatile uint32_t *)(from + i);
    Cache_Flush_rom(0); Cache_Read_Enable_rom(0);
    __asm__ volatile("memw\nisync");
    ((void (*)(const last_step *))(STUB_AT + ((uint32_t)stub - from)))(&g);
}

#ifdef AEDOOR_CHOOSER
uint32_t esp_dport_access_reg_read(uint32_t at) { return *(volatile uint32_t *)at; }      /* ESP-IDF's way round a fault that needs both CPUs running: here is one */
static int mark(uint32_t at)
{
    uint32_t w = 0;
    return rom_wr(at, &w, 4) || rom_rd(at, &w, 4) || w;
}
void __attribute__((noreturn)) ch_entry(void)
{
    static const DRAM_ATTR dg_ops rom = { rom_rd, rom_wr, rom_er };
    ch_info i;
    Cache_Read_Disable_rom(0); Cache_Flush_rom(0);
#ifdef DG_TEST
    rom_rd(DG_ORDERS, &ord, sizeof ord);
#endif
    stage(1);
    dg_let_go();                                            /* a program of ours that restarted may have left the second CPU halted */
    ch_go go = ch_start(&rom, mark, &i);
    watchdog();
#ifdef DG_TEST
    esp_rom_printf("\n##CHOOSER go %d why %d starts %d\n", go, i.why, i.starts);
#endif
    stage(2);
    if (go == CH_BLUERETRO) load(DG_FACTORY, DG_FACTORY_END, CH_BLUERETRO_NAME);
    if (go == CH_DOOR) load(DG_DOOR, DG_DOOR_END, CH_DOOR_NAME);
    esp_rom_delay_us(1000); dg_let_go(); esp_rom_software_reset_system();
    for (;;) ;
}
#else
void __attribute__((noreturn)) dg_entry(void)
{
    static const DRAM_ATTR dg_ops rom = { rom_rd, rom_wr, rom_er };
    uint32_t page = MMU[0];       /* where the bootloader mapped us from */
    Cache_Read_Disable_rom(0); Cache_Flush_rom(0);
#ifdef DG_TEST
    rom_rd(DG_ORDERS, &ord, sizeof ord);
    esp_rom_printf("\n##ENTRY page %x stack %x\n", page, &page);
#endif
    stage(1);
    dg_go go = dg_start(&rom, page << 16, &dg_started);
    watchdog();                                             /* also when nothing was written */
#ifdef DG_TEST
    esp_rom_printf("\n##GUARD go %d why %d once %d starts %d\n", go, dg_started.why, dg_started.once, dg_started.starts);
#endif
    stage(2);
    if (go == DG_GO_FULL) { load(DG_FULL, DG_NVS, DG_NAME_ONE); dg_started.why = DG_NO_FULL; }
    if (go == DG_GO_BLUERETRO) { esp_rom_delay_us(1000); dg_let_go(); esp_rom_software_reset_system(); for (;;) ; }
    Cache_Flush_rom(0); Cache_Read_Enable_rom(0);
    call_start_cpu0();
}
#endif
