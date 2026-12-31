/* SPDX-License-Identifier: GPL-3.0-only
 * The port core's loop as the image has it (the base's aw_port.c after apply_modem.py, its #include lines of the chip taken off:
 * run-pc.sh), with the image's wire, frame and link code, on a made-up clock of 240 ticks a us. Core 1's own tick (once a ms, 1 to 3 us)
 * is laid on every place of a console's frame in turn, also between the loop's two reads of the pins.
 *   test_port.exe     The console leaves its data until it sees the acknowledge: no place of the tick may spoil a frame, at any wait.
 *   test_port.exe data-first     the loop with the two reads the other way round: must spoil frames at the shortest wait and none at today's.
 * The costs are assumed (a pin register 20 ticks, a decision 120): this shows the order of things, not the chip's time. PC only. */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aw_share.h"

#define US 240u
#define TURN 71u / 2u           /* one turn of the disc's wait loop: 4 cycles of the SH-2 */
#define P_TH 35
#define P_TR 27
#define P_D1 5
#define P_D0 3
static uint64_t pins;
#define lv(p) ((int)(pins >> (p) & 1))
#define put(p, v) ((void)(pins = (v) ? pins | 1ull << (p) : pins & ~(1ull << (p))))
static uint32_t t, tick_at, tick_len;
static jmp_buf done;

/* ---- the console: one frame, or our own link's knock */
enum { START, DATA, CLOCK, ACK, LOOK, END, KNOCK };
static struct { int at, i, bit, clk, tries, up[22], n, failed, down; uint32_t next, setup, hold, gap, t0, t1; } K;
static void con_step(void)
{
    switch (K.at) {
    case KNOCK:
        if (K.i == 32) { K.at = END; K.next += 20 * US; return; }
        { int p = (AW_KNOCK_WORD >> (31 - K.i++) & 1) ? P_TR : P_TH; put(p, !lv(p)); }
        K.next += K.gap;
        return;
    case START:                                 /* both high, then TR falls four times */
        put(P_TH, 1);
        put(P_TR, K.i == 0 || !(K.i & 1));
        K.next += K.i ? 100 * TURN : US;
        if (++K.i == 9) { K.i = K.bit = 0; K.clk = 1; K.at = DATA; K.t0 = K.next; }
        return;
    case DATA:
        if (K.i == K.n) { K.at = END; K.t1 = K.next; K.next += 20 * US; return; }
        put(P_TR, K.up[K.i] >> (7 - K.bit) & 1);
        K.next += K.setup;
        K.at = CLOCK;
        return;
    case CLOCK:
        K.clk ^= 1;
        put(P_TH, K.clk);
        K.next += US / 2;
        K.tries = 1500;
        K.at = ACK;
        return;
    case ACK:
        if (lv(P_D0) == K.clk) { K.next += K.hold; K.at = LOOK; return; }
        if (!--K.tries) { K.failed = 1; K.at = END; return; }
        K.next += US / 2;
        return;
    case LOOK:
        K.down = K.down << 1 | lv(P_D1);
        if (K.i == 0 && K.bit == 7 && (K.down & 255) != 0x5A) K.failed = 1;
        if (++K.bit == 8) K.bit = 0, K.i++;
        K.next += 2 * US;
        K.at = DATA;
        return;
    default:
        longjmp(done, 1);
    }
}
static void console(void) { while ((int32_t)(t - K.next) >= 0) con_step(); }

/* ---- the chip */
static void spend(uint32_t n)
{
    if (tick_at - t < n) n += tick_len;         /* the tick falls in here: core 1 is away for its length */
    t += n;
    console();
}
enum { GPIO_IN_REG, GPIO_IN1_REG, GPIO_OUT_W1TS_REG, GPIO_OUT_W1TC_REG, GPIO_OUT1_W1TS_REG, GPIO_OUT1_W1TC_REG };
static uint32_t reg_read(int r)
{
    uint32_t v;

    spend(10);
    v = (uint32_t)(r == GPIO_IN_REG ? pins : pins >> 32);
    spend(10);
    return v;
}
static void reg_write(int r, uint32_t v)
{
    spend(20);
    uint64_t m = r >= GPIO_OUT1_W1TS_REG ? (uint64_t)v << 32 : v;

    pins = r == GPIO_OUT_W1TS_REG || r == GPIO_OUT1_W1TS_REG ? pins | m : pins & ~m;
}
#define REG_READ(r) reg_read(r)
#define REG_WRITE(r, v) reg_write(r, v)
static uint32_t esp_cpu_get_cycle_count(void) { spend(16); return t; }
static int64_t esp_timer_get_time(void) { return t / US; }
static void esp_rom_delay_us(uint32_t us) { spend(us * US + 10); }
#define DRAM_ATTR
#define IRAM_ATTR
#define ESP_LOGI(...) ((void)TAG)
#define MALLOC_CAP_32BIT 0
static uint32_t cap_room[16384];
static void *heap_caps_malloc(size_t n, int how) { (void)how; return n <= sizeof(cap_room) ? cap_room : NULL; }
#define configASSERT(x) ((void)(x))
#define gpio_get_level(p) lv(p)
#define gpio_set_level(p, v) put(p, v)
typedef struct { uint64_t pin_bit_mask; int mode, pull_up_en, pull_down_en, intr_type; } gpio_config_t;
enum { GPIO_MODE_OUTPUT, GPIO_MODE_INPUT, GPIO_PULLUP_DISABLE, GPIO_PULLUP_ENABLE, GPIO_PULLDOWN_DISABLE, GPIO_INTR_DISABLE };
#define gpio_config(c) ((void)(c))
#define xTaskCreatePinnedToCore(...) ((void)port_task)

/* ---- the image's glue for the plug, its clock and its figures left out (chip/aw_mchip.c) */
static aw_wire_t W;
static aw_frame_t F;
static aw_modem_t M;
static aw_share_t SH;
static uint32_t settle;
static uint32_t worst;
static void aw_mchip_init(aw_link_t *l, uint32_t per_ms) { (void)per_ms; aw_wire_init(&W); aw_frame_init(&F); aw_share_init(&SH, l, &W, &F, &M); }
static int aw_mchip_edge(int th, int tr) { spend(120); return aw_share_edge(&SH, t / (1000 * US), th, tr); }
static int aw_mchip_idle(uint32_t now, int th, int tr) { return aw_share_idle(&SH, now / (1000 * US), now, th, tr); }
static const aw_wire_t *aw_mchip_wire(void) { return &W; }
static uint32_t aw_mchip_settle(void) { return settle; }
static void aw_mchip_answered(uint32_t seen, uint32_t now) { if (now - seen > worst) worst = now - seen; }
void aw_modem_tick(aw_modem_t *m, uint32_t n) { (void)m; (void)n; }
int aw_modem_carrier(const aw_modem_t *m) { (void)m; return 1; }
void aw_modem_fresh(aw_modem_t *m) { (void)m; }
void aw_modem_console_dropped(aw_modem_t *m) { (void)m; }
static int got;
void aw_modem_rx(aw_modem_t *m, uint32_t n, uint8_t c) { (void)m; (void)n; got += c == K.up[4 + got]; }
unsigned aw_modem_take(aw_modem_t *m, uint8_t *d, unsigned n) { (void)m; (void)d; (void)n; return 0; }

#define CONFIG_AW_MODEM 1
#define CONFIG_AW_PINSET_P1 1
#include "port_staged.c"

static uint32_t length;
static int clock_low;       /* the frame before was given up with the clock low: it goes up just before the start's first fall */
static void begin(int at)
{
    memset(&K, 0, sizeof(K));
    K.next = 1u << 30;                          /* the console waits until the port stands */
    t = 1000 * US, tick_at = 0, worst = 0, got = 0;
    memset(d_set, 0, sizeof(d_set)), memset(d_clr, 0, sizeof(d_clr));
    put(P_TH, !clock_low), put(P_TR, 1);
    aw_port_start();
    K.at = at, K.next = t + 20 * US;
}
/* one frame of 7 bytes, 1 good */
static int frame(uint32_t setup, uint32_t hold, uint32_t at, uint32_t len)
{
    static const uint8_t body[7] = { 0x55, 0xA3, 0x0F, 0xCA, 0x31, 0x96, 0x5C };
    uint8_t b[13] = { AW_FRAME_MARK2, 0x01, 7 };
    uint16_t c;

    begin(START);
    b[3] = aw_frame_head(1, b[1], b[2]);
    memcpy(b + 4, body, 7);
    c = aw_frame_check(b, 11);
    b[11] = (uint8_t)(c >> 8), b[12] = (uint8_t)c;
    K.n = 13;
    for (int i = 0; i < 13; i++) K.up[i] = b[i];
    K.setup = setup * TURN, K.hold = hold * TURN;
    tick_at = at, tick_len = len;
    if (!setjmp(done)) port_task(NULL);
    length = K.t1 - K.t0;
    return !K.failed && F.frames == 1 && !F.bad && got == 7;
}
static int knock(uint32_t gap, uint32_t at, uint32_t len)
{
    begin(KNOCK);
    K.gap = gap, tick_at = at, tick_len = len;
    if (!setjmp(done)) port_task(NULL);
    return links[0].awake;
}

int main(int c, char **v)
{
    static const struct { const char *name; uint32_t settle, setup, hold; int short_setup, low; } R[] = {
        { "today's waits", 4, 25, 40, 0, 0 }, { "the same, the clock low before the start", 4, 25, 40, 0, 1 },
        { "the adapter's wait 0", 0, 25, 40, 0, 0 }, { "the console's second wait short", 4, 25, 5, 0, 0 },
        { "both of the console's short", 4, 5, 5, 1, 0 }, { "all three short", 0, 5, 5, 1, 0 } };
    int data_first = c > 1 && !strcmp(v[1], "data-first"), fails = 0;

    for (unsigned i = 0; i < sizeof(R) / sizeof(R[0]); i++) {
        unsigned n = 0, bad = 0, plain;
        uint32_t w;

        settle = R[i].settle, clock_low = R[i].low;
        plain = frame(R[i].setup, R[i].hold, 0, 0);
        w = length;
        if (!plain) fails++, printf("FAIL: %s: not even a frame without a tick\n", R[i].name);
        printf("%s: a frame %.3f ms, slowest answer %.2f us;", R[i].name, w / (1000.0 * US), worst / (double)US);
        for (uint32_t len = US; len <= 3 * US; len += US)
            for (uint32_t at = 1010 * US; at < 1000 * US + 160 * US + w; at += 211) n++, bad += !frame(R[i].setup, R[i].hold, at, len);
        printf(" the tick at %u places: %u frames spoiled (%.2f of 100 ticks)\n", n, bad, 100.0 * bad / n);
        if (data_first && R[i].short_setup ? !bad : bad != 0) fails++, printf("FAIL: %s: %u spoiled\n", R[i].name, bad);
    }
    clock_low = 0;
    for (uint32_t gap = 4 * US; gap <= 16 * US; gap *= 2) {     /* our own link's knock, which nobody answers: longer apart than the tick */
        unsigned n = 0, bad = !knock(gap, 0, 0);

        for (uint32_t len = US; len <= 3 * US; len += US)
            for (uint32_t at = 1010 * US; at < 1030 * US + 33 * gap; at += 23) n++, bad += !knock(gap, at, len);
        printf("our own link's knock, %u us apart: the tick at %u places, %u not heard\n", gap / US, n, bad);
        if (bad) fails++;
    }
    printf("test_port%s: %d failed\n", data_first ? " (data first)" : "", fails);
    return fails != 0;
}
