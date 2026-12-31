#include "aw_port.h"
#include <string.h>
#include "net/aw_way.h"
#include "aw_pins.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/gpio_reg.h"
#include "soc/soc.h"
#include "esp_heap_caps.h"
#include "aw_words.h"
#include "sdkconfig.h"
#if CONFIG_AW_MODEM
#include "esp_rom_sys.h"
#include "net/aw_mchip.h"
#endif

static const char *TAG = "aw_port";

static const aw_pinset_t sets[] = {
#if CONFIG_AW_PINSET_P1
    AW_PINSET_P1,
#endif
#if CONFIG_AW_PINSET_P2
    AW_PINSET_P2,
#endif
};
#define NSETS ((int)(sizeof(sets) / sizeof(sets[0])))

static DRAM_ATTR aw_link_t links[AW_PORT_MAX_SETS];
static DRAM_ATTR uint32_t d_set[AW_PORT_MAX_SETS][16]; /* GPIO0-31 bits to set for a nibble */
static DRAM_ATTR uint32_t d_clr[AW_PORT_MAX_SETS][16];
static DRAM_ATTR uint32_t in_mask0, in_mask1;
static DRAM_ATTR volatile int64_t last_linked_us[AW_PORT_MAX_SETS];
static DRAM_ATTR volatile uint32_t *cap;           /* AW_CAP_MAX records of two words, in word memory */
static DRAM_ATTR volatile int cap_n, cap_armed, stats_reset;
static DRAM_ATTR volatile uint32_t worst_answer_ticks; /* TH/TR sample to TL written, worst case */

static inline uint32_t IRAM_ATTR level(uint32_t in0, uint32_t in1, uint8_t pin)
{
    return pin < 32 ? (in0 >> pin) & 1u : (in1 >> (pin - 32)) & 1u;
}

static inline void IRAM_ATTR set_pin(uint8_t pin, uint32_t lvl)
{
    if (pin < 32) {
        REG_WRITE(lvl ? GPIO_OUT_W1TS_REG : GPIO_OUT_W1TC_REG, 1u << pin);
    } else {
        REG_WRITE(lvl ? GPIO_OUT1_W1TS_REG : GPIO_OUT1_W1TC_REG, 1u << (pin - 32));
    }
}

/* Nibble first, acknowledge after: the console reads the data lines when it sees TL change. */
static inline void IRAM_ATTR apply(int s)
{
    uint8_t d = links[s].out.d & 0xFu;

    REG_WRITE(GPIO_OUT_W1TS_REG, d_set[s][d]);
    REG_WRITE(GPIO_OUT_W1TC_REG, d_clr[s][d]);
    set_pin(sets[s].tl, links[s].out.tl);
}

#if CONFIG_AW_MODEM
/* Set 0 is the plug: our link and SATURNET's share it (aw_share.h). D then, after the wait (4 us for SATURNET's games), U: enlace2.h:17-19. */
static inline int IRAM_ATTR link_edge(int s, int th, int tr, uint32_t t_in)
{
    int r;

    if (s) {
        return aw_link_on_inputs(&links[s], th, tr);
    }
    r = aw_mchip_edge(th, tr);
    if ((r & 3) == AW_WIRE_BIT) {
        const aw_wire_t *w = aw_mchip_wire();

        set_pin(sets[0].d1, w->ret);
        esp_rom_delay_us(aw_mchip_settle());
        set_pin(sets[0].d0, w->ack);
        aw_mchip_answered(t_in, esp_cpu_get_cycle_count());
    } else if ((r & 3) == AW_WIRE_REST) {
        set_pin(sets[0].d1, 1);
        set_pin(sets[0].d0, 1);
    }
    return r & AW_SHARE_LINK;
}
static inline int IRAM_ATTR link_idle(int s, uint32_t ticks, int th, int tr)
{
    int r;

    if (s) {
        return aw_link_poll(&links[s], ticks);
    }
    r = aw_mchip_idle(ticks, th, tr);
    if ((r & 3) == AW_WIRE_REST) {
        set_pin(sets[0].d1, 1);
        set_pin(sets[0].d0, 1);
    }
    return r & AW_SHARE_LINK;
}
#else
#define link_edge(s, th, tr, t) aw_link_on_inputs(&links[s], th, tr)
#define link_idle(s, ticks, th, tr) aw_link_poll(&links[s], ticks)
#endif

static void IRAM_ATTR port_task(void *arg)
{
    uint32_t prev0 = REG_READ(GPIO_IN_REG) & in_mask0;
    uint32_t prev1 = REG_READ(GPIO_IN1_REG) & in_mask1;
    uint32_t spins = 0, slow = 0;

    (void)arg;
    for (;;) {
        uint32_t t_in = esp_cpu_get_cycle_count();
        uint32_t in1 = REG_READ(GPIO_IN1_REG);  /* TH, the clock, first, as SATURNET does: if it has moved, the data on TR stands since before */
        uint32_t in0 = REG_READ(GPIO_IN_REG);
        uint32_t cur0 = in0 & in_mask0, cur1 = in1 & in_mask1;

        if (cur0 != prev0 || cur1 != prev1) {
            prev0 = cur0;
            prev1 = cur1;
            for (int s = 0; s < NSETS; s++) {
                if (link_edge(s, (int)level(in0, in1, sets[s].th), (int)level(in0, in1, sets[s].tr), t_in)) {
                    uint32_t dt;
                    apply(s);
                    dt = esp_cpu_get_cycle_count() - t_in;
                    if (dt > worst_answer_ticks) {
                        worst_answer_ticks = dt;
                    }
                }
            }
            if (cap_armed) {
                aw_wrec_set(cap, cap_n, esp_cpu_get_cycle_count(), (level(in0, in1, sets[0].th) << 1) | level(in0, in1, sets[0].tr),
                            (uint32_t)(links[0].out.tl << 4) | (links[0].out.d & 0xFu), links[0].awake);
                if (++cap_n >= AW_CAP_MAX) {
                    cap_armed = 0;
                }
            }
        } else if (++spins >= 256) {
            /* idle housekeeping, a few times per 100 us: time-outs, and the slower jobs now and then */
            spins = 0;
            for (int s = 0; s < NSETS; s++) {
                if (link_idle(s, t_in, (int)level(in0, in1, sets[s].th), (int)level(in0, in1, sets[s].tr))) {
                    apply(s);
                }
            }
            if ((++slow & 63u) == 0) {
                int64_t now = esp_timer_get_time();
                if (stats_reset) {
                    stats_reset = 0;
                    worst_answer_ticks = 0;
                    for (int s = 0; s < NSETS; s++) {
                        memset(&links[s].stats, 0, sizeof(links[s].stats));
                    }
                }
                for (int s = 0; s < NSETS; s++) {
                    if (links[s].awake) {
                        last_linked_us[s] = now;
                    }
                }
            }
        }
    }
}

void aw_port_capture_arm(void)
{
    cap_armed = 0;
    cap_n = 0;
    cap_armed = NSETS > 0 && cap != NULL;
}

int aw_port_capture_count(int *armed)
{
    *armed = cap_armed;
    return cap_n;
}

aw_cap_t aw_port_capture_at(int i)
{
    aw_cap_t c = {0};
    uint8_t v[3];

    if (cap != NULL && i >= 0 && i < AW_CAP_MAX) {
        aw_wrec_get(cap, i, &c.ticks, v);
        c.in = v[0]; c.out = v[1]; c.awake = v[2];
    }
    return c;
}

void aw_port_reset_stats(void)
{
    stats_reset = 1;
}

int aw_port_count(void)
{
    return NSETS;
}

void aw_port_snapshot(int set, aw_port_snapshot_t *out)
{
    const aw_link_t *l = &links[set];

    /* Read from another core without a lock: each counter is one aligned 32-bit word; a snapshot may
     * mix counters from two neighbouring steps, which is fine for a display. */
    out->pinset_id = sets[set].id;
    out->linked = l->linked;
    out->awake = l->awake;
    out->mode = l->mode;
    out->stats = l->stats;
    out->worst_answer_us_x10 = worst_answer_ticks / (AW_CAP_TICKS_PER_US / 10u);
    out->last_contact_ms = l->ever_linked ? (int32_t)((esp_timer_get_time() - last_linked_us[set]) / 1000) : -1;
}

void aw_port_set_helper_up(int up)
{
    for (int s = 0; s < NSETS; s++) {
        links[s].flags = up ? AW_FLAG_HELPER : 0; /* one byte, read by the port core at the next frame */
    }
}

void aw_port_start(void)
{
    for (int s = 0; s < NSETS; s++) {
        const aw_pinset_t *p = &sets[s];
        const uint8_t outs[5] = {p->tl, p->d3, p->d2, p->d1, p->d0};
        const uint8_t ins[2] = {p->th, p->tr};
        gpio_config_t io = {0};

        /* outputs: level first, then direction, so the line never shows a low pulse */
        for (int i = 0; i < 5; i++) {
            gpio_set_level(outs[i], AW_IDLE_LEVEL);
            io.pin_bit_mask = 1ULL << outs[i];
            io.mode = GPIO_MODE_OUTPUT;
            io.pull_up_en = GPIO_PULLUP_DISABLE;
            io.pull_down_en = GPIO_PULLDOWN_DISABLE;
            io.intr_type = GPIO_INTR_DISABLE;
            gpio_config(&io);
            gpio_set_level(outs[i], AW_IDLE_LEVEL);
        }
        for (int i = 0; i < 2; i++) {
            io.pin_bit_mask = 1ULL << ins[i];
            io.mode = GPIO_MODE_INPUT;
            io.pull_up_en = ins[i] < 34 ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE; /* 34-39 have none */
            gpio_config(&io);
            if (ins[i] < 32) {
                in_mask0 |= 1u << ins[i];
            } else {
                in_mask1 |= 1u << (ins[i] - 32);
            }
        }
        for (int n = 0; n < 16; n++) {
            const uint8_t dp[4] = {p->d0, p->d1, p->d2, p->d3};
            for (int b = 0; b < 4; b++) {
                configASSERT(dp[b] < 32);
                if (n & (1 << b)) {
                    d_set[s][n] |= 1u << dp[b];
                } else {
                    d_clr[s][n] |= 1u << dp[b];
                }
            }
        }
        aw_link_init(&links[s], gpio_get_level(p->th), gpio_get_level(p->tr), AW_CAP_TICKS_PER_US);
#if CONFIG_AW_MODEM
        if (s == 0) {
            aw_mchip_init(&links[0], AW_CAP_TICKS_PER_US * 1000u);
        }
#endif
        apply(s);
        ESP_LOGI(TAG, "pin set %d: TH=%d TR=%d in; TL=%d R=%d L=%d D=%d U=%d out", p->id, p->th, p->tr, p->tl,
                 p->d3, p->d2, p->d1, p->d0);
    }
    /* Priority below the IPC task (24) so flash writes on core 0 can still park this core. */
    cap = heap_caps_malloc(AW_CAP_MAX * AW_WREC_BYTES, MALLOC_CAP_32BIT);   /* not cleared: a memset may store bytes */
    if (aw_way_port()) xTaskCreatePinnedToCore(port_task, "aw_port", 3072, NULL, 20, NULL, 1);
}
