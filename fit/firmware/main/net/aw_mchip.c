/* SPDX-License-Identifier: GPL-3.0-only
 * Based on SATURNET by shurBAYO (Los SaturninoS): controller port 2 link, modem firmware and game patches.
 * Aether WiFi Adapter: the modem side on the chip. The port core (core 1) gives every look at TH and TR to
 * aw_share: our own link or SATURNET's (aw_wire, aw_frame, aw_modem's console side). A task on core 0 runs the
 * network side (aw_shell): the slot, a classic call's sockets and its questions to the matchmaker.
 * In this image the built-in helper is not joined to the door yet: its number is answered NO CARRIER
 * (helper_make gives nothing); the core's leave and quiet calls are named so that the build checks them. */
#include "aw_mchip.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "aw_net.h"
#include "aw_upload.h"
#include "nvs.h"
#include "aw_shell.h"
#if CONFIG_AW_MODEM_HELPER
#include "aw_help.h"
#include "aw_meas.h"
#endif
#include "aefw.h"
#include "p2_core.h"
#if CONFIG_AW_HEAPWATCH
#include "aw_low.h"
#include "esp_private/cache_utils.h"
#endif
#include "esp_attr.h"
#include "esp_http_client.h"
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
#include "esp_crt_bundle.h"
#endif
#include "esp_log.h"
#if CONFIG_AW_MODEM_HELPER
#include "esp_heap_caps.h"
#include "esp_netif.h"
#endif
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#if CONFIG_AW_MODEM_HELPER
#include "esp_private/wifi.h"
#endif
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#if CONFIG_AW_MODEM_HELPER && CONFIG_MBEDTLS_HARDWARE_MPI
#include "mbedtls/bignum.h"
#endif
#include "lwip/dns.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#if CONFIG_AW_LEG
#include "lwip/icmp.h"
#include "lwip/ip.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/raw.h"
#include "lwip/tcpip.h"
#endif
#include "aw_mchip_cfg.h" /* written by the build from SATURNET's red.h: AW_MCHIP_STUN_HOST, _ASK_HEAD, _ASK_TAIL, _AGENT */

static const char *TAG = "aw_mchip";

/* kept by name in the map: the chip's sizes of the four that are static */
aw_modem_t aw_mchip_modem;
aw_frame_t aw_mchip_frame;
aw_wire_t aw_mchip_w;
aw_shell_t aw_mchip_shell;
static aw_share_t share;
static DRAM_ATTR volatile uint32_t ms_now;
static DRAM_ATTR uint32_t ms_ticks, per_ms;
#if CONFIG_AW_MODEM_STAND
#include "aw_stand.h"
/* A program on the home network stands where the console's library does (aw_stand.h), no game running: measuring images only. */
static DRAM_ATTR volatile uint8_t stand_on;     /* the plug is not looked at: the modem side is the stand's */
static uint8_t stand_stun[4];
static uint16_t stand_stun_port;                /* 0: the address service SATURNET names */
#endif
static int udp = -1;
static uint32_t asks, ask_fails, stack_low;
/* the heap around the last matchmaker question: free before it, and the heap's lowest-ever mark before and after.
 * When the mark fell during the question, before - after is the question's exact peak (no sampling). */
static uint32_t ask_free, ask_mark0, ask_mark1;

void aw_mchip_init(aw_link_t *link, uint32_t ticks_per_ms)
{
    aw_modem_init(&aw_mchip_modem);
    aw_frame_init(&aw_mchip_frame);
    aw_frame_ahead(&aw_mchip_frame, 1);         /* Aether's discs (3C) get a new chunk in every frame */
    aw_wire_init(&aw_mchip_w);
    aw_share_init(&share, link, &aw_mchip_w, &aw_mchip_frame, &aw_mchip_modem);
    per_ms = ticks_per_ms;
}

int IRAM_ATTR aw_mchip_edge(int th, int tr)
{
#if CONFIG_AW_MODEM_STAND
    if (stand_on) {
        return 0;
    }
#endif
    return aw_share_edge(&share, ms_now, th, tr);
}

int IRAM_ATTR aw_mchip_idle(uint32_t now_ticks, int th, int tr)
{
    while (now_ticks - ms_ticks >= per_ms) {        /* called every 100 us or so: one turn at most, as a rule */
        ms_ticks += per_ms;
        ms_now++;
    }
#if CONFIG_AW_MODEM_STAND
    if (stand_on) {
        return 0;
    }
#endif
    return aw_share_idle(&share, ms_now, now_ticks, th, tr);
}

const aw_wire_t *aw_mchip_wire(void) { return &aw_mchip_w; }

/* The port core's own: after each acknowledge, so that no answer waits for it. The page only reads (one word at a time). */
static DRAM_ATTR aw_wire_ans_t answers;
static volatile uint8_t answers_new, lengths_new;
static DRAM_ATTR aw_wire_len_t lengths;
void IRAM_ATTR aw_mchip_answered(uint32_t seen, uint32_t now)
{
    if (answers_new) {
        answers_new = 0;
        memset(&answers, 0, sizeof(answers));
        memset(&lengths, 0, sizeof(lengths));
    }
    if (lengths_new) {                  /* a game begins: its frames alone */
        lengths_new = 0;
        memset(&lengths, 0, sizeof(lengths));
    }
    aw_wire_answered(&answers, now - seen);
    aw_wire_length(&lengths, &aw_mchip_w, &aw_mchip_frame, now);
}
uint32_t IRAM_ATTR aw_mchip_settle(void) { return aw_wire_settle(&aw_mchip_frame, &aw_mchip_modem); }

/* ---- the network side's port */
#if CONFIG_AW_MODEM_HELPER
/* the built-in helper at the door (aw_help): the measuring image's platform layer, the heap, the station's address */
static aw_help_t help;
static aefw_t *t_layer(void *c) { (void)c; return aw_meas_fw(); }   /* made by the measuring pages' start, after ours */
static void *t_take(void *c, size_t n) { (void)c; return heap_caps_calloc(1, n, MALLOC_CAP_8BIT); }
static void t_give(void *c, void *p) { (void)c; heap_caps_free(p); }
static int p_stun(void *c, uint8_t ip[4]);
static int p_name(const char *host, uint8_t ip[4]);
/* the WiFi task's: a private call of ESP-IDF 5.5.7 (esp_private/wifi.h), the driver's word that a frame has left */
static void t_left(uint8_t ifidx, uint8_t *data, uint16_t *len, bool ok)
{
    (void)ifidx; (void)ok;              /* one it gave up waits no longer either */
    if (data != NULL && len != NULL) {
        aw_help_left(&help, data, *len);
    }
}
#if CONFIG_AW_LIVE_PORT
/* The page's server: its name is asked for at the dial and the dial does not wait for the answer, which comes on the
 * network's own task. No answer: nothing is reported. A later one takes the place of the one before. */
static volatile uint32_t live_addr;     /* network order; 0: none came */
static void live_found(const char *name, const ip_addr_t *a, void *c)
{
    (void)name; (void)c;
    if (a != NULL && IP_IS_V4(a) && ip_2_ip4(a)->addr != 0) {
        live_addr = ip_2_ip4(a)->addr;
    }
}
static esp_err_t live_ask(void *c)
{
    ip_addr_t a;

    if (dns_gethostbyname(CONFIG_AW_LIVE_HOST, &a, live_found, c) == ERR_OK) {      /* known already, or written as numbers */
        live_found(NULL, &a, c);
    }
    return ESP_OK;
}
static void live_take(void)
{
    const uint32_t a = live_addr;

    if (a != 0) {
        memcpy(help.cfg.live_ip, &a, 4);
        help.cfg.live_port = CONFIG_AW_LIVE_PORT;
    }
}
#endif
#if CONFIG_AW_LEG
/* Our WiFi alone: while a game runs the router is asked once a second (an echo request of 32 bytes) and its answer timed, all on the
 * network stack's own task, so that the helper's turn is no part of it. Nothing waits for it, and a full mailbox leaves that second out. */
#define LEG_MS 1000u
#define LEG_NONE 0xFFFFFFFFu
static struct raw_pcb *leg_pcb;
static uint16_t leg_seq;                            /* the stack's task's, as leg_us */
static int64_t leg_us;
static volatile uint32_t leg_back = LEG_NONE;       /* the answer's time in us, from the stack's task to the helper's */
static volatile uint8_t leg_open;                   /* one has left and has no answer yet */
static uint32_t leg_ms;
static u8_t leg_came(void *arg, struct raw_pcb *pcb, struct pbuf *p, const ip_addr_t *from)
{
    uint8_t d[72];
    u16_t n = pbuf_copy_partial(p, d, sizeof(d), 0);

    (void)arg; (void)pcb; (void)from;
    if (!aw_fig_echo_is(d, n, leg_seq)) {
        return 0;                                   /* not ours: the stack goes on with it */
    }
    if (leg_open) {
        leg_back = (uint32_t)(esp_timer_get_time() - leg_us);
        leg_open = 0;
    }
    pbuf_free(p);
    return 1;
}
static void leg_ask(void *arg)
{
    struct pbuf *p;
    ip_addr_t to;

    (void)arg;
    if (netif_default == NULL || ip4_addr_isany_val(*netif_ip4_gw(netif_default))) {
        return;
    }
    if (leg_pcb == NULL) {
        leg_pcb = raw_new(IP_PROTO_ICMP);
        if (leg_pcb == NULL) {
            return;
        }
        raw_recv(leg_pcb, leg_came, NULL);
        (void)raw_bind(leg_pcb, IP_ADDR_ANY);
    }
    p = pbuf_alloc(PBUF_IP, AW_FIG_ECHO, PBUF_RAM);
    if (p == NULL) {
        return;
    }
    aw_fig_echo(p->payload, ++leg_seq);
    ip_addr_copy_from_ip4(to, *netif_ip4_gw(netif_default));
    leg_us = esp_timer_get_time();
    leg_open = 1;
    if (raw_sendto(leg_pcb, p, &to) != ERR_OK) {
        leg_open = 0;
    }
    pbuf_free(p);
}
static void leg_step(void)
{
    if (leg_back != LEG_NONE) {
        if (help.fig_on) {
            aw_fig_ms(&help.fig.router, (leg_back + 500u) / 1000u);
        }
        leg_back = LEG_NONE;
    }
    if (help.fig_on && ms_now - leg_ms >= LEG_MS) {
        if (leg_open) {
            help.fig.router.lost++;                 /* a second without an answer */
            leg_open = 0;
        }
        leg_ms = ms_now;
        (void)tcpip_try_callback(leg_ask, NULL);
    } else if (!help.fig_on) {
        leg_open = 0;
    }
}
#endif
static int t_net(void *c, int on)
{
    (void)c;
    if (on) {
        (void)esp_wifi_set_tx_done_cb(t_left);      /* refused: no count, all goes out as it comes */
        /* the address service SATURNET names, for the helper too (its own default is another public one) */
#if CONFIG_AW_MODEM_STAND
        if (stand_stun_port) {
            memcpy(help.cfg.stun_ip, stand_stun, 4);
            help.cfg.stun_port = stand_stun_port;
            return aw_meas_net(on);
        }
#endif
        help.cfg.stun_port = p_stun(NULL, help.cfg.stun_ip) ? AW_CALL_STUN_PORT : 0;
#if CONFIG_AW_LIVE_PORT
        (void)esp_netif_tcpip_exec(live_ask, NULL);
#endif
    }
    return aw_meas_net(on);
}
static void t_ip(void *c, uint8_t ip[4])
{
    esp_netif_ip_info_t info;
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");

    (void)c;
    if (sta != NULL && esp_netif_get_ip_info(sta, &info) == ESP_OK) {
        memcpy(ip, &info.ip.addr, 4);       /* network order: a.b.c.d */
    }
}
static void t_log(void *c, const char *line) { (void)c; ESP_LOGI(TAG, "helper: %s", line); }
/* What the helper could take for ONE session block now, asked twice a second while no block is held: the heap
 * above the floor, and no more than the largest free piece. Nothing is set aside for a secure request: none runs
 * beside a game (the layer's rule 1), and the block is only taken for a game (aw_help.h).
 * Read on the adapter 2026-12-26 (REPORT 17.11): the largest piece is 77,824+ before the first secure request
 * of a start and about 57,344 after one made with the lobby held.
 * AW_MCHIP_REQ: the request's lowest point measured on the measuring image (hw3 6a_meas: 43,720 below the free
 * heap at its start, default buffers): the kept connection's "make it again" figure, not part of the room. */
#define AW_MCHIP_FLOOR 8000u
#define MMQ_STACK_BYTES 6144            /* the question's own task, when the image has one (AEFW_KEEP) */
#define AW_MCHIP_REQ 43720u
#define AW_MCHIP_LS_MOST 53376u         /* the largest block a game needs, and no more (tests/budget/price.c): WarCraft II hosted, bundled, 13
                                         * sources (12 consoles, player 1's seat empty) is 53,320; Per player with 12 is 51,832. More would only
                                         * lengthen a watcher's store, at the cost of the heap a game's packets need */
#define AW_MCHIP_LS_LEAST 11264u        /* the smallest that plays (a two-player seat of a one-byte game, tests/fit) */
#define AW_MCHIP_LS_OVER 16u            /* what the heap adds to the block (its header, rounding): kept off the offer so that the floor stands */
static uint32_t room_free, room_big, room_said;
static size_t t_room(void *c)
{
    size_t fr = heap_caps_get_free_size(MALLOC_CAP_8BIT), big = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    size_t room = fr > AW_MCHIP_FLOOR + AW_MCHIP_LS_OVER ? fr - AW_MCHIP_FLOOR - AW_MCHIP_LS_OVER : 0;

    (void)c;
    if (room > big) {
        room = big;
    }
    room_free = (uint32_t)fr; room_big = (uint32_t)big; room_said = (uint32_t)room;
    return room;
}
#if CONFIG_MBEDTLS_HARDWARE_MPI
/* base ^ exp mod the group's prime by mbedTLS, which hands it to the chip's unit (CONFIG_MBEDTLS_HARDWARE_MPI):
 * 41 ms measured on the measuring image (hw2). Its numbers come from the heap for that long. */
static const uint8_t POW_PRIME[P2_DH_LEN] = {     /* RFC 3526 group 14, as aefw_esp.cpp's PRIME_HEX */
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xC9, 0x0F, 0xDA, 0xA2, 0x21, 0x68, 0xC2, 0x34,
    0xC4, 0xC6, 0x62, 0x8B, 0x80, 0xDC, 0x1C, 0xD1, 0x29, 0x02, 0x4E, 0x08, 0x8A, 0x67, 0xCC, 0x74,
    0x02, 0x0B, 0xBE, 0xA6, 0x3B, 0x13, 0x9B, 0x22, 0x51, 0x4A, 0x08, 0x79, 0x8E, 0x34, 0x04, 0xDD,
    0xEF, 0x95, 0x19, 0xB3, 0xCD, 0x3A, 0x43, 0x1B, 0x30, 0x2B, 0x0A, 0x6D, 0xF2, 0x5F, 0x14, 0x37,
    0x4F, 0xE1, 0x35, 0x6D, 0x6D, 0x51, 0xC2, 0x45, 0xE4, 0x85, 0xB5, 0x76, 0x62, 0x5E, 0x7E, 0xC6,
    0xF4, 0x4C, 0x42, 0xE9, 0xA6, 0x37, 0xED, 0x6B, 0x0B, 0xFF, 0x5C, 0xB6, 0xF4, 0x06, 0xB7, 0xED,
    0xEE, 0x38, 0x6B, 0xFB, 0x5A, 0x89, 0x9F, 0xA5, 0xAE, 0x9F, 0x24, 0x11, 0x7C, 0x4B, 0x1F, 0xE6,
    0x49, 0x28, 0x66, 0x51, 0xEC, 0xE4, 0x5B, 0x3D, 0xC2, 0x00, 0x7C, 0xB8, 0xA1, 0x63, 0xBF, 0x05,
    0x98, 0xDA, 0x48, 0x36, 0x1C, 0x55, 0xD3, 0x9A, 0x69, 0x16, 0x3F, 0xA8, 0xFD, 0x24, 0xCF, 0x5F,
    0x83, 0x65, 0x5D, 0x23, 0xDC, 0xA3, 0xAD, 0x96, 0x1C, 0x62, 0xF3, 0x56, 0x20, 0x85, 0x52, 0xBB,
    0x9E, 0xD5, 0x29, 0x07, 0x70, 0x96, 0x96, 0x6D, 0x67, 0x0C, 0x35, 0x4E, 0x4A, 0xBC, 0x98, 0x04,
    0xF1, 0x74, 0x6C, 0x08, 0xCA, 0x18, 0x21, 0x7C, 0x32, 0x90, 0x5E, 0x46, 0x2E, 0x36, 0xCE, 0x3B,
    0xE3, 0x9E, 0x77, 0x2C, 0x18, 0x0E, 0x86, 0x03, 0x9B, 0x27, 0x83, 0xA2, 0xEC, 0x07, 0xA2, 0x8F,
    0xB5, 0xC5, 0x5D, 0xF0, 0x6F, 0x4C, 0x52, 0xC9, 0xDE, 0x2B, 0xCB, 0xF6, 0x95, 0x58, 0x17, 0x18,
    0x39, 0x95, 0x49, 0x7C, 0xEA, 0x95, 0x6A, 0xE5, 0x15, 0xD2, 0x26, 0x18, 0x98, 0xFA, 0x05, 0x10,
    0x15, 0x72, 0x8E, 0x5A, 0x8A, 0xAC, 0xAA, 0x68, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
};
static uint32_t pow_ms_most;
static int t_pow(void *c, const uint8_t *base, const uint8_t exp[P2_DH_EXP_LEN], uint8_t out[P2_DH_LEN])
{
    mbedtls_mpi b, e, p, r;
    int64_t t0 = esp_timer_get_time();
    uint32_t ms;
    int rc;

    (void)c;
    mbedtls_mpi_init(&b); mbedtls_mpi_init(&e); mbedtls_mpi_init(&p); mbedtls_mpi_init(&r);
    rc = mbedtls_mpi_read_binary(&p, POW_PRIME, sizeof(POW_PRIME));
    if (!rc) {
        rc = base ? mbedtls_mpi_read_binary(&b, base, P2_DH_LEN) : mbedtls_mpi_lset(&b, 2);
    }
    if (!rc) {
        rc = mbedtls_mpi_read_binary(&e, exp, P2_DH_EXP_LEN);
    }
    if (!rc) {
        rc = mbedtls_mpi_exp_mod(&r, &b, &e, &p, NULL);
    }
    if (!rc) {
        rc = mbedtls_mpi_write_binary(&r, out, P2_DH_LEN);
    }
    mbedtls_mpi_free(&b); mbedtls_mpi_free(&e); mbedtls_mpi_free(&p); mbedtls_mpi_free(&r);     /* e, our secret, is wiped by the free */
    ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);
    if (ms > pow_ms_most) {
        pow_ms_most = ms;
    }
    return rc ? -1 : 0;
}
#define T_POW t_pow
#else
static uint32_t pow_ms_most;
#define T_POW NULL
#endif
#if (defined(CONFIG_AW_MM_KEEP) && CONFIG_AW_MM_KEEP) != defined(AEFW_KEEP)
#error "CONFIG_AW_MM_KEEP and AEFW_KEEP disagree: this file and the helper's would lay their structures out differently"
#endif
#define HELP_CTX (&help)
#ifdef AEFW_KEEP
/* The matchmaker's question has its own task while a helper is made: the task above carries the game's bytes and
 * never waits for the network. Made with the helper, deleted with it (a classic call gets the stack back). */
#define MMQ_STACK MMQ_STACK_BYTES          /* the measuring image's request used 2,676 of its 12,288 (hw3 6a_meas) */
static TaskHandle_t mmq;
static uint32_t mmq_stack_low, mmq_no_task;
static void mmq_task(void *arg)
{
    (void)arg;
    for (;;) {
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
        (void)aw_help_mm_job(&help);
        mmq_stack_low = (uint32_t)uxTaskGetStackHighWaterMark(NULL);
    }
}
static void t_wake(void *c)
{
    (void)c;
    if (mmq != NULL) {
        xTaskNotifyGive(mmq);
    } else {
        (void)aw_help_mm_job(&help);    /* no task could be made: from here, as without the option */
    }
}
static struct p2_core *k_make(void *c)
{
    struct p2_core *core = aw_help_make(c);

    if (core != NULL && mmq == NULL && xTaskCreatePinnedToCore(mmq_task, "aw_mmq", MMQ_STACK, NULL, 1, &mmq, 0) != pdPASS) {
        mmq = NULL;
        mmq_no_task++;
    }
    return core;
}
static void k_free(void *c)
{
    aw_help_free(c);                    /* the shell waited for aw_help_tls_active: the task is not in a question */
    if (mmq != NULL) {
        vTaskDelete(mmq);
        mmq = NULL;
    }
}
#define H_MAKE k_make
#define H_FREE k_free
#else
#define H_MAKE aw_help_make
#define H_FREE aw_help_free
#endif
#define H_TLS aw_help_tls_active
#define H_CONSOLE aw_help_console
#define H_BYTES aw_help_console_bytes
#else   /* an image without the helper at the door: its number gets NO CARRIER */
static struct p2_core *no_make(void *c) { (void)c; return NULL; }
static int no_tls(void *c) { (void)c; return 0; }
static void no_free(void *c) { (void)c; }
static void no_console(void *c, int up, uint64_t us) { (void)c; (void)up; (void)us; }
static void no_bytes(void *c, uint64_t us, const uint8_t *d, size_t n) { (void)c; (void)us; (void)d; (void)n; }
static const struct { uint32_t made, no_mem, no_net, freed, mm_asked, mm_failed, con_lost; } help = {0};  /* the status page's zeros */
#define aw_help_bytes(h) ((size_t)0)
#define HELP_CTX NULL
#define H_MAKE no_make
#define H_TLS no_tls
#define H_FREE no_free
#define H_CONSOLE no_console
#define H_BYTES no_bytes
#endif
static aw_call_t *c_make(void *c) { (void)c; return (aw_call_t *)malloc(sizeof(aw_call_t)); }
static void c_free(void *c, aw_call_t *call) { (void)c; free(call); }
/* The classic calls' record (aw_calls.h): only while there is plenty, and never for longer than until the helper comes. The page reads
 * a copy of it made under this lock, some microseconds: whoever gives it back never waits for a page. */
#define AW_MCHIP_REC_FREE 32768u        /* so much is free with it, or there is no record */
static portMUX_TYPE rec_mux = portMUX_INITIALIZER_UNLOCKED;
static aw_calls_t *r_make(void *c)
{
    (void)c;
    return heap_caps_get_free_size(MALLOC_CAP_8BIT) < AW_MCHIP_REC_FREE + sizeof(aw_calls_t) ? NULL : calloc(1, sizeof(aw_calls_t));
}
static void r_free(void *c, aw_calls_t **at)
{
    aw_calls_t *r;

    (void)c;
    portENTER_CRITICAL(&rec_mux);
    r = *at;
    *at = NULL;
    portEXIT_CRITICAL(&rec_mux);
    free(r);
}
static void h_game(void *c, int on)
{
#if CONFIG_AW_MODEM_HELPER
    aw_help_game(c, on);                /* the platform layer makes no secure request while it runs */
#else
    (void)c;
#endif
    ESP_LOGI(TAG, "classic game %s", on ? "up" : "over");
}

/* One clock for everything the modem side times: the port core's milliseconds (counted from the cycle counter
 * in its idle looks), which is what the frames' last-good time is written in. */
static uint32_t p_now(void *c) { (void)c; return ms_now; }
#if CONFIG_AW_MODEM_STAND
static uint32_t p_seen(void *c) { (void)c; return stand_on ? ms_now : aw_mchip_frame.last_good_ms; }   /* the stand is no frame's */
#else
static uint32_t p_seen(void *c) { (void)c; return aw_mchip_frame.last_good_ms; }
#endif
static int p_online(void *c) { (void)c; return aw_wifi_rssi() != 0; }
static int p_name(const char *host, uint8_t ip[4])
{
    struct addrinfo hint = {0}, *res = NULL;
    int ok = 0;

    hint.ai_family = AF_INET;
    hint.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, NULL, &hint, &res) == 0 && res != NULL) {
        memcpy(ip, &((struct sockaddr_in *)res->ai_addr)->sin_addr.s_addr, 4);
        ok = 1;
    }
    if (res != NULL) {
        freeaddrinfo(res);
    }
    return ok;
}
static int p_stun(void *c, uint8_t ip[4]) { (void)c; return p_name(AW_MCHIP_STUN_HOST, ip); }
static uint32_t p_random(void *c) { (void)c; return esp_random(); }
static void p_close(void *c)
{
    (void)c;
    if (udp >= 0) {
        aefw_sock_close(udp);
        udp = -1;
    }
}
static void p_open(void *c, uint16_t port)
{
    p_close(c);
    udp = aefw_sock_open(port);
}
static uint32_t ip_of(const uint8_t ip[4]) { return (uint32_t)ip[0] << 24 | (uint32_t)ip[1] << 16 | (uint32_t)ip[2] << 8 | ip[3]; }
static int p_send(void *c, const uint8_t ip[4], uint16_t port, const uint8_t *d, int n)
{
    (void)c;
    if (udp < 0 || n <= 0) {
        return EBADF;
    }
    errno = 0;
    return (port == AW_CALL_STUN_PORT ? aefw_sock_send : aefw_sock_send_first)(udp, ip_of(ip), port, d, (size_t)n) == 0 ? 0 : errno ? errno : EIO;     /* the game's bytes first */
}
static int p_recv(void *c, uint8_t *buf, int cap)
{
    uint32_t ip;
    uint16_t port;

    (void)c;
    return udp >= 0 && cap > 0 ? aefw_sock_recv(udp, buf, (size_t)cap, &ip, &port) : 0;
}
/* SATURNET asks the same way (red.h:66-80): a GET over TLS with no check of the server's certificate
 * (sdkconfig: CONFIG_ESP_TLS_SKIP_SERVER_CERT_VERIFY), 8 s at most. */
static int p_ask(void *c, const char *query, char *body, int cap)
{
    static char url[224];
    esp_http_client_config_t cfg = {0};
    esp_http_client_handle_t h;
    int status = 0, len = 0, n = 0;

    (void)c;
    asks++;
    ask_free = esp_get_free_heap_size();
    ask_mark0 = ask_mark1 = esp_get_minimum_free_heap_size();
    if (cap < 2 || snprintf(url, sizeof(url), "%s%s%s", AW_MCHIP_ASK_HEAD, query, AW_MCHIP_ASK_TAIL) >= (int)sizeof(url)) {
        ask_fails++;
        return 0;
    }
    cfg.url = url;
    cfg.timeout_ms = 8000;
    cfg.user_agent = AW_MCHIP_AGENT;
    cfg.keep_alive_enable = false;
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
    cfg.crt_bundle_attach = esp_crt_bundle_attach;  /* CERT=1 builds: the matchmaker's certificate is checked */
#endif                                              /* otherwise as upstream (red.h:70 setInsecure): not checked */
    h = esp_http_client_init(&cfg);
    if (!h) {
        ask_fails++;
        return 0;
    }
    if (esp_http_client_open(h, 0) != ESP_OK || esp_http_client_fetch_headers(h) < 0) {
        esp_http_client_cleanup(h);
        ask_fails++;
        return 0;
    }
    status = esp_http_client_get_status_code(h);
    while (len < cap - 1 && (n = esp_http_client_read(h, body + len, cap - 1 - len)) > 0) {
        len += n;
    }
    body[len] = 0;
    ask_mark1 = esp_get_minimum_free_heap_size();    /* read while the connection still stands */
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    return status;
}
/* red.h:242-246: TCP to the other tunnel, "readyip", 5 bytes back */
static int p_tcp(void *c, const uint8_t ip[4])
{
    struct sockaddr_in a = {0};
    struct timeval tv = {5, 0};
    char r[5];
    int fd = socket(AF_INET, SOCK_STREAM, 0), got = 0, n, res = 1;

    (void)c;
    if (fd < 0) {
        return 1;
    }
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    a.sin_family = AF_INET;
    a.sin_port = htons(65432);
    memcpy(&a.sin_addr.s_addr, ip, 4);
    if (connect(fd, (struct sockaddr *)&a, sizeof(a)) == 0 && send(fd, "readyip", 7, 0) == 7) {
        while (got < 5 && (n = (int)recv(fd, r + got, (size_t)(5 - got), 0)) > 0) {
            got += n;
        }
        res = got == 5 && memcmp(r, "g2gip", 5) == 0 ? 0 : 2;
    }
    closesocket(fd);
    return res;
}
static const aw_call_port_t call_port = { NULL, p_now, p_seen, p_online, p_stun, p_random, p_open, p_close, p_send, p_recv, p_ask, p_tcp };
static const aw_shell_port_t shell_port = { HELP_CTX, H_MAKE, p2_core_leave, p2_core_quiet, H_TLS, H_FREE,
                                            H_CONSOLE, H_BYTES, c_make, c_free, h_game, &call_port, r_make, r_free };

/* A disc's next program calls anew: the game after the lobby, the lobby after the game. The helper waits that long
 * for it: what a room's start waits at most for its players (the helper's START_EXPIRE_S). */
#define AW_MCHIP_STAY_MS 300000u

/* ---- what only the chip can tell: how deep each task's stack went, and the heap at its lowest while a session's block is
 * held. On the state page and in the log (whose end a restart keeps), so the first sitting reads both. */
#ifdef AEFW_KEEP
#define NET_STACK_BYTES 10240           /* the matchmaker's question has its own task. 7,392 deep at the most (calculated, without the C library
                                         * and an interrupt's frame); 8,192 once the chip has read it */
#else
#define NET_STACK_BYTES 12288           /* what SATURNET gives the task that asks the matchmaker (saturnet_071.ino:471) and what
                                         * the measuring pages give their secure request (JOB_STACK) */
#endif
static const char *const OTHERS[] = { "main", "httpd", "aw_port", "tiT", "wifi", "sys_evt", "esp_timer", "mdns", "ipc0", "ipc1" };
#define N_OTHERS (sizeof(OTHERS) / sizeof(OTHERS[0]))
#if CONFIG_AW_MODEM_HELPER
static uint32_t judged_n, judged_bad, judge_n, judge_bad;   /* as a room's host: consoles' checks compared and desyncs, games over and the one that runs */
static uint32_t game_free, game_big, games_seen;    /* of the block held now or last: the heap's lowest free and largest piece */
#endif

/* ,"stacks":{...}: bytes never used, per task; -1: no such task now. Ours by the figure each task reads of itself */
static int stacks_text(char *o, size_t cap)
{
    int n = snprintf(o, cap, "\"aw_mdm\":[%lu,%u]", (unsigned long)stack_low, (unsigned)NET_STACK_BYTES);

#ifdef AEFW_KEEP
    n += snprintf(o + n, cap - (size_t)n, ",\"aw_mmq\":[%lu,%u]", (unsigned long)mmq_stack_low, (unsigned)MMQ_STACK);
#endif
    for (size_t k = 0; k < N_OTHERS && (size_t)n + 24 < cap; k++) {
        TaskHandle_t t = xTaskGetHandle(OTHERS[k]);

        n += snprintf(o + n, cap - (size_t)n, ",\"%s\":%ld", OTHERS[k], t != NULL ? (long)uxTaskGetStackHighWaterMark(t) : -1L);
    }
    return n;
}

/* once a second, from the main task */
void aw_mchip_tick(void)
{
#if CONFIG_AW_MODEM_HELPER
    static uint8_t held;
    static uint32_t secs, asked0, not_got0;
    char t[AW_WIRE_CUTS_TEXT];

    if (help.ls_lent != 0) {
        uint32_t fr = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_8BIT), big = (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);

        if (!held) {
            held = 1;
            secs = 0;
            lengths_new = 1;
            asked0 = aw_mchip_frame.asked;
            not_got0 = aw_mchip_frame.not_got;
            games_seen++;
            game_free = fr;
            game_big = big;
        }
        game_free = fr < game_free ? fr : game_free;
        game_big = big < game_big ? big : game_big;
        if (++secs % 60u != 10u) {      /* 10 s into a game, then each minute */
            return;
        }
    } else if (held) {
        held = 0;                       /* and when its block is back */
        if (aw_wire_cuts(t, sizeof(t), &lengths, per_ms / 1000u)) {
            ESP_LOGI(TAG, "frames of game %lu: given up %lu, bytes not got %lu of %lu%s", (unsigned long)games_seen, (unsigned long)lengths.cuts,
                     (unsigned long)(aw_mchip_frame.not_got - not_got0), (unsigned long)(aw_mchip_frame.asked - asked0), t);
        }
    } else {
        return;
    }
    (void)stacks_text(t, sizeof(t));
    ESP_LOGI(TAG, "game %lu %s: heap at its lowest %lu free, %lu in one piece; stack bytes never used: %s", (unsigned long)games_seen,
             held ? "runs" : "over", (unsigned long)game_free, (unsigned long)game_big, t);
#endif
}

/* AT%K's text (aw_modem.h), kept over a power cut. A flash write holds the port core as well: only while nobody calls. */
static void kept(int load)
{
    char t[sizeof(aw_mchip_modem.kept)] = "";
    size_t n = sizeof(t);
    nvs_handle_t h;

    if (nvs_open("aw", load ? NVS_READONLY : NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    if (load) {
        if (nvs_get_blob(h, "wire", t, &n) == ESP_OK && !aw_mchip_modem.kept_new) {
            t[sizeof(t) - 1] = 0;
            memcpy(aw_mchip_modem.kept, t, sizeof(t));
        }
    } else {
        aw_mchip_modem.kept_new = 0;
        memcpy(t, aw_mchip_modem.kept, sizeof(t));
        if (nvs_set_blob(h, "wire", t, sizeof(t)) != ESP_OK || nvs_commit(h) != ESP_OK) {
            ESP_LOGE(TAG, "the console's text was not stored");
        }
    }
    nvs_close(h);
}

#if defined P2_CTL && CONFIG_AW_MODEM_HELPER
static void press_take(void);
#endif

#if CONFIG_AW_SELF
#include "aw_upd.h"
#endif
static volatile uint8_t slot_free = 1, slot_want;

/* Is the slot free, or held by a helper that only stays in case the console dials again? Not when its player is in a game, on
 * the way back from one, loading, or was cut off: a goodbye is asked for. */
static void slot_look(void)
{
    const aw_side_t *s = &aw_mchip_shell.side;
    int gone = 0;

#if CONFIG_AW_MODEM_HELPER
    const p2_core_t *c = help.core;

    gone = c != NULL && c->away.bye && !c->away.returning && !c->away.loading && !c->away.playing && !c->ls.active && help.ls_lent == 0;
#endif
    if (slot_want && gone) {
        aw_side_rest(&aw_mchip_shell.side);
    }
    slot_free = s->have == AW_SIDE_NONE || (s->have == AW_SIDE_HELPER && s->staying && gone) || (s->have == AW_SIDE_HELPER && s->want == AW_SIDE_NONE && !s->dial);
}
int aw_mchip_free(int want_)
{
    slot_want = want_ != 0;
    return slot_free;
}

static void net_task(void *arg)
{
    (void)arg;
    kept(1);
    for (;;) {
        if (aw_shell_waits(&aw_mchip_shell, aw_wifi_ready())) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
#if CONFIG_AW_SELF
        if (aw_mchip_modem.calls == aw_mchip_shell.seen_calls) {
            aw_upd_no_dial();
        } else if (!aw_upd_dial(aw_mchip_modem.dialled, (int32_t)(ms_now - aw_mchip_modem.dial_ms))) {
            aw_shell_hold(&aw_mchip_shell);
            vTaskDelay(1);              /* the look lets go of its memory first, or the note is due */
            continue;
        }
#endif
        slot_look();
        if (aw_mchip_modem.kept_new && aw_mchip_shell.side.have == AW_SIDE_NONE && !aw_upload_hold()) {
            kept(0);
        }
        int64_t us = esp_timer_get_time();

        aw_shell_step(&aw_mchip_shell, ms_now, (uint64_t)us);    /* us: the door's pace (ael_con) and the helper's clock */
#if CONFIG_AW_MODEM_HELPER
#if CONFIG_AW_LIVE_PORT
        live_take();
#endif
        aw_help_step(&help, (uint64_t)esp_timer_get_time());
#if CONFIG_AW_LEG
        leg_step();
#endif
#ifdef P2_CTL
        press_take();
#endif
        if (help.core != NULL && help.core->ls.on && help.core->ls.active) {
            judge_n = help.core->ls.relay.checked_n;
            judge_bad = help.core->ls.relay.desync;
        } else if (judge_n | judge_bad) {
            judged_n += judge_n;
            judged_bad += judge_bad;
            judge_n = judge_bad = 0;
        }
#endif
        stack_low = (uint32_t)uxTaskGetStackHighWaterMark(NULL);
        vTaskDelay(aw_mchip_shell.side.have != AW_SIDE_NONE ? 1 : pdMS_TO_TICKS(20));   /* red.h:284: 20 ms between looks for a dial; a helper or a call: every tick */
    }
}

#if CONFIG_AW_HEAPWATCH && CONFIG_AW_MODEM_HELPER
/* ESP-IDF's hook, after every allocation and on its task: what is free now, for the true low point (aw_low.h). */
static aw_low_t low;
static volatile uint8_t low_on;
static portMUX_TYPE low_mux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t low_blind;              /* allocations while the flash was not to be read: not looked at */
static IRAM_ATTR int low_may(void)
{
    if (!low_on) {
        return 0;
    }
    if (xPortInIsrContext() || !spi_flash_cache_enabled()) {
        low_blind++;
        return 0;
    }
    return 1;
}
static const char *low_who(void) { return xTaskGetCurrentTaskHandle() ? pcTaskGetName(NULL) : "boot"; }
static int low_phase(void) { return aw_low_phase(&low, aw_wifi_ready(), help.core != NULL, help.ls_lent != 0, help.plays); }
IRAM_ATTR void esp_heap_trace_alloc_hook(void *ptr, size_t size, uint32_t caps)
{
    (void)caps;
    if (ptr != NULL && low_may()) {
        uint32_t fr = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_8BIT), ms = (uint32_t)(esp_timer_get_time() / 1000);
        const char *who = low_who();

        portENTER_CRITICAL(&low_mux);
        aw_low_took(&low, low_phase(), fr, (uint32_t)size, ms, who);
        portEXIT_CRITICAL(&low_mux);
    }
}
static IRAM_ATTR void low_refused(size_t size, uint32_t caps, const char *fn)
{
    (void)fn;
    if ((caps & MALLOC_CAP_EXEC) == 0 && low_may()) {
        uint32_t fr = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_8BIT), big = (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
        uint32_t ms = (uint32_t)(esp_timer_get_time() / 1000);
        const char *who = low_who();

        portENTER_CRITICAL(&low_mux);
        aw_low_refused(&low, low_phase(), fr, big, (uint32_t)size, ms, who);
        portEXIT_CRITICAL(&low_mux);
    }
}
#endif
void aw_mchip_start(void)
{
#if CONFIG_AW_HEAPWATCH && CONFIG_AW_MODEM_HELPER
    aw_low_init(&low);
    low_on = 1;
    (void)heap_caps_register_failed_alloc_callback(low_refused);
#endif
#if CONFIG_AW_MODEM_HELPER
#ifdef AEFW_KEEP
    static const aw_help_port_t hp = { NULL, t_take, t_give, t_net, t_ip, T_POW, t_log, t_layer, t_room, t_wake };
#else
    static const aw_help_port_t hp = { NULL, t_take, t_give, t_net, t_ip, T_POW, t_log, t_layer, t_room };
#endif
    aw_help_cfg_t cfg;

    memset(&cfg, 0, sizeof(cfg));
    cfg.mm_url = AW_MCHIP_MM_URL;       /* the helper asks the matchmaker SATURNET's file names (the reference helper's default too) */
    cfg.mm_ca = NULL;                   /* not checked, as the classic question; a CERT=1 image checks both against the bundle */
    cfg.udp_port = (uint16_t)AEFW_UDP_PORT;
    memset(cfg.lan_ip, 255, sizeof(cfg.lan_ip));
    cfg.work_bits = 2;                  /* when the chip's unit is not asked (a game, a secure request open): 3 ms of a group power per turn */
    cfg.ls_bytes = AW_MCHIP_LS_MOST;    /* a session's block: taken for a game only; what t_room finds, this at the most */
    cfg.ls_min = AW_MCHIP_LS_LEAST;
    cfg.titles = (uint16_t)CONFIG_AW_MODEM_TITLES;      /* the tables' size; 0: the wire's most (278) */
    memcpy(cfg.name, "ADAPTER", 8);     /* until the player gives one (the settings page, or the disc's menu) */
    aw_help_init(&help, NULL, &aw_mchip_shell, &hp, &cfg);
#endif
    aw_shell_init(&aw_mchip_shell, &aw_mchip_modem, &shell_port, 0);
    aw_shell_stay(&aw_mchip_shell, AW_MCHIP_STAY_MS);
    if (xTaskCreatePinnedToCore(net_task, "aw_mdm", NET_STACK_BYTES, NULL, 2, NULL, 0) != pdPASS) {
        ESP_LOGE(TAG, "no task for the modem's network side");
    }
}

esp_err_t aw_mchip_get(httpd_req_t *req)
{
#ifdef AEFW_KEEP
    static char js[2572];       /* 500 more for the "keep" member, 340 for the helper's name, block and powers */
    int n = aw_shell_status(&aw_mchip_shell, &aw_mchip_w, &aw_mchip_frame, js + 1, sizeof(js) - 1642);
#else
    static char js[2072];
    int n = aw_shell_status(&aw_mchip_shell, &aw_mchip_w, &aw_mchip_frame, js + 1, sizeof(js) - 1142);
#endif

    js[0] = '{';
    if (n <= 0) {
        n = snprintf(js + 1, 40, "\"modem\":null");
    }
    snprintf(js + 1 + n, sizeof(js) - 1 - (size_t)n,
             ",\"answers\":%lu,\"answer_mid_ns\":%lu,\"answer_worst_ns\":%lu,\"visit_worst_us\":%lu,\"visit_edge_ns\":%lu,\"cut_worst_us\":%lu,\"cuts\":%lu,\"settle_us\":%u,\"kept\":%s,\"th_edges\":%lu,\"tr_edges\":%lu,\"link_let_go\":%lu,\"asks\":%lu,\"ask_fails\":%lu,\"ask_free\":%lu,\"ask_mark_before\":%lu,\"ask_mark_after\":%lu,\"task_stack_left\":%lu,\"help\":{\"made\":%lu,\"no_mem\":%lu,\"no_net\":%lu,\"freed\":%lu,\"mm_asked\":%lu,\"mm_failed\":%lu,\"con_lost\":%lu,\"bytes\":%lu},\"sizes\":[%u,%u,%u,%u,%u,%u,%u]}",
             (unsigned long)answers.n, (unsigned long)(aw_wire_ans_mid(&answers) * 1000u / (per_ms / 1000u)),
             (unsigned long)((uint64_t)answers.worst * 1000u / (per_ms / 1000u)), (unsigned long)(lengths.whole / (per_ms / 1000u)), (unsigned long)(lengths.edges ? (uint64_t)lengths.slow * 1000u / (per_ms / 1000u) / lengths.edges : 0), (unsigned long)(lengths.cut / (per_ms / 1000u)), (unsigned long)lengths.cuts,
             (unsigned)aw_mchip_modem.settle, aw_mchip_modem.kept[0] ? "true" : "false",
             (unsigned long)aw_mchip_w.th_edges, (unsigned long)aw_mchip_w.tr_edges, (unsigned long)share.let_go,
             (unsigned long)asks, (unsigned long)ask_fails, (unsigned long)ask_free, (unsigned long)ask_mark0, (unsigned long)ask_mark1,
             (unsigned long)stack_low, (unsigned long)help.made, (unsigned long)help.no_mem, (unsigned long)help.no_net,
             (unsigned long)help.freed, (unsigned long)help.mm_asked, (unsigned long)help.mm_failed, (unsigned long)help.con_lost,
             (unsigned long)aw_help_bytes(&help), (unsigned)sizeof(aw_modem_t), (unsigned)sizeof(aw_frame_t), (unsigned)sizeof(aw_door_t),
             (unsigned)sizeof(aw_call_t), (unsigned)sizeof(aw_side_t), (unsigned)sizeof(aw_wire_t), (unsigned)sizeof(aw_shell_t));
#if CONFIG_AW_MODEM_HELPER
    {   /* the helper's name, its session block and the group powers the chip's unit made */
        char nm[P2_NAME_MAX + 1];
        size_t at = strlen(js);

        /* Read only (this is the page's task): the name last asked for or set by the disc, else the stored one.
         * Only A-Z 0-9 space . ! ? _ - can be in it: nothing a JSON text must escape. */
        memcpy(nm, help.name_new[0] ? help.name_new : help.name_cur, sizeof(nm));
        nm[P2_NAME_MAX] = 0;
        for (size_t k = 0; nm[k]; k++) {
            if (nm[k] == '"' || nm[k] == '\\' || (unsigned char)nm[k] < 0x20) {
                nm[k] = '?';            /* a copy read while the other task wrote it */
            }
        }
        if (at > 0 && at + 510 < sizeof(js)) {
            snprintf(js + at - 1, sizeof(js) - at + 1,
                     ",\"player\":{\"name\":\"%s\",\"waits\":%u,\"saved\":%lu,\"refused\":%lu},\"ls\":{\"held\":%lu,\"cap\":%lu,"
                     "\"taken\":%lu,\"given\":%lu,\"not_yet\":%lu,\"none\":%lu,\"save_none\":%lu,\"saves\":[%lu,%lu],\"place\":%d,\"titles\":%u,\"rows\":[%u,%u,%u],"
                     "\"heap_free\":%lu,\"heap_largest\":%lu,\"room\":%lu},\"pow\":{\"unit\":%lu,\"failed\":%lu,"
                     "\"waited\":%lu,\"ms_most\":%lu}}",
                     nm, (unsigned)help.name_wait, (unsigned long)help.name_saved, (unsigned long)help.name_refused,
                     (unsigned long)help.ls_lent, (unsigned long)help.ls_cap, (unsigned long)help.ls_taken, (unsigned long)help.ls_given,
                     (unsigned long)help.ls_not_yet, (unsigned long)help.ls_none, (unsigned long)help.save_none,
                     (unsigned long)help.saves_taken, (unsigned long)help.saves_given, help.save != NULL,
                     (unsigned)help.titles_most, (unsigned)help.rows_games, (unsigned)help.rows_lists, (unsigned)help.rows_picks, (unsigned long)room_free,
                     (unsigned long)room_big, (unsigned long)room_said, (unsigned long)help.pow_hw, (unsigned long)help.pow_hw_failed,
                     (unsigned long)help.pow_waited, (unsigned long)pow_ms_most);
        }
    }
#endif
#ifdef AEFW_KEEP
    {   /* the matchmaker's kept connection: the layer's counters, the question task's stack, the heap around it */
        aefw_keep_t k;
        uint32_t hp[5] = {0, 0, 0, 0, 0};
        size_t at = strlen(js);

        memset(&k, 0, sizeof(k));
        if (aw_meas_fw() != NULL) {
            aefw_keep_get(aw_meas_fw(), &k);
        }
        aw_meas_keep_heap(hp);
        if (at > 0 && at + 480 < sizeof(js)) {
            snprintf(js + at - 1, sizeof(js) - at + 1,
                     ",\"keep\":{\"alive\":%lu,\"idle_ms\":%lu,\"made\":%lu,\"kept\":%lu,\"in_game\":%lu,\"lost_game\":%lu,\"lost_idle\":%lu,"
                     "\"stale\":%lu,\"remade\":%lu,\"not_remade\":%lu,\"mm_kept_game\":%lu,\"mm_in_game\":%lu,\"task_stack\":%u,\"task_stack_left\":%lu,"
                     "\"no_task\":%lu,\"made_before\":%lu,\"made_after\":%lu,\"ask_before\":%lu,\"ask_mark_before\":%lu,\"ask_mark_after\":%lu}}",
                     (unsigned long)k.alive, (unsigned long)k.idle_ms, (unsigned long)k.made, (unsigned long)k.kept, (unsigned long)k.in_game,
                     (unsigned long)k.lost_game, (unsigned long)k.lost_idle, (unsigned long)k.stale, (unsigned long)k.remade,
                     (unsigned long)k.not_remade, (unsigned long)help.mm_kept_game, (unsigned long)help.mm_in_game, (unsigned)MMQ_STACK,
                     (unsigned long)mmq_stack_low, (unsigned long)mmq_no_task, (unsigned long)hp[0], (unsigned long)hp[1],
                     (unsigned long)hp[2], (unsigned long)hp[3], (unsigned long)hp[4]);
        }
    }
#endif
    {   /* every task's stack and the last game's heap: the end of the same object, sent on its own */
        char t[560];
        size_t at = strlen(js);
        int k = 0;
        wifi_ps_type_t ps = WIFI_PS_MAX_MODEM;
        uint8_t chan = 0;
        wifi_second_chan_t second;

        if (at > 0) {
            js[at - 1] = 0;             /* its closing brace comes with the second part */
        }
#if CONFIG_AW_MODEM_HELPER
        k = snprintf(t, sizeof(t), ",\"game_heap\":{\"games\":%lu,\"free_low\":%lu,\"piece_low\":%lu,\"checked\":%lu,\"desyncs\":%lu}",
                     (unsigned long)games_seen, (unsigned long)game_free, (unsigned long)game_big, (unsigned long)(judged_n + judge_n),
                     (unsigned long)(judged_bad + judge_bad));
        /* the longest the helper's task was kept from its socket: in the lobby, in a game */
        k += snprintf(t + k, sizeof(t) - (size_t)k, ",\"away_us\":[%lu,%lu]", (unsigned long)help.away_us[0], (unsigned long)help.away_us[1]);
#ifdef AEFW_KEEP
        {   /* what a connection made in a game would cost: the longest one made in the lobby; how often a room renewed it */
            aefw_keep_t q;

            memset(&q, 0, sizeof(q));
            if (aw_meas_fw() != NULL) {
                aefw_keep_get(aw_meas_fw(), &q);
            }
            k += snprintf(t + k, sizeof(t) - (size_t)k, ",\"mm_made_ms\":%lu,\"mm_renewed\":%lu", (unsigned long)q.made_ms, (unsigned long)help.mm_renewed);
        }
#endif
#endif
        esp_wifi_get_ps(&ps);           /* asked of the driver: aw_wifi.c switches power save off, and a series of pings counts only if it is */
        esp_wifi_get_channel(&chan, &second);
        k += snprintf(t + k, sizeof(t) - (size_t)k, ",\"wifi\":{\"ps\":%d,\"channel\":%u,\"second\":%d},\"stacks\":{", (int)ps, chan, (int)second);
        k += stacks_text(t + k, sizeof(t) - 3 - (size_t)k);
        snprintf(t + k, sizeof(t) - (size_t)k, "}}");
        httpd_resp_set_type(req, "application/json");
        if (httpd_resp_send_chunk(req, js, HTTPD_RESP_USE_STRLEN) != ESP_OK) {
            return ESP_FAIL;
        }
#if CONFIG_AW_MODEM_HELPER
        t[strlen(t) - 1] = 0;           /* its last brace comes after this: what the socket refused, by kind; the longest between two room lists */
        if (httpd_resp_send_chunk(req, t, HTTPD_RESP_USE_STRLEN) != ESP_OK) {
            return ESP_FAIL;
        }
        snprintf(t, sizeof(t), ",\"tx_fail\":{\"lists\":%lu,\"pads\":%lu,\"info\":%lu,\"other\":%lu,\"errno\":%lu},\"unsent\":[%lu,%lu,%lu,%u],\"sent_words\":{\"pads\":%lu,\"left\":%lu,\"no_word\":%lu,\"unknown\":%lu,\"frames\":%lu,\"late\":[%lu,%lu,%lu]},\"rssi\":[%ld,%d,%lu],\"list_gap_ms\":%lu}",
                 (unsigned long)help.tx_fail_by[0], (unsigned long)help.tx_fail_by[1], (unsigned long)help.tx_fail_by[2],
                 (unsigned long)help.tx_fail_by[3], (unsigned long)help.tx_errno,
                 (unsigned long)help.pads_most, (unsigned long)help.pads_shut, (unsigned long)help.pads_lost, help.pads_known,
                 (unsigned long)help.pads_out, (unsigned long)help.pads_left, (unsigned long)help.pads_none, (unsigned long)help.pads_odd, (unsigned long)help.pads_all,
                 (unsigned long)help.word_over[0], (unsigned long)help.word_over[1], (unsigned long)help.word_most,
                 (long)(help.rssi_n ? help.rssi_sum / (int32_t)help.rssi_n : 0), help.rssi_low, (unsigned long)help.rssi_n, (unsigned long)help.list_gap_ms);
        t[strlen(t) - 1] = 0;
        if (httpd_resp_send_chunk(req, t, HTTPD_RESP_USE_STRLEN) != ESP_OK) {
            return ESP_FAIL;
        }
        {   /* the console's waits in the last game; read while it runs they are a word at a time, a figure and not a promise */
            const p2_ls_waits_t *w = &help.waits;
            unsigned from = w->last_at, many = w->last_n;

            k = snprintf(t, sizeof(t), ",\"waits\":{\"game\":%lu,\"n\":%lu,\"over\":[%lu,%lu,%lu],\"most_us\":%lu,\"sum_us\":%lu,\"lost\":%lu,\"early\":[%lu,%lu],\"held\":[%d,%d],\"own\":[%lu,%lu,%lu],\"shut\":[%lu,%lu,%lu,%lu],\"last\":[",
                         (unsigned long)w->game, (unsigned long)w->waits, (unsigned long)w->over[0], (unsigned long)w->over[1],
                         (unsigned long)w->over[2], (unsigned long)w->most_us, (unsigned long)w->sum_us, (unsigned long)w->lost, (unsigned long)w->early, (unsigned long)w->early_us, p2_ls_waits_held(w, 0), p2_ls_waits_held(w, 50),
                         (unsigned long)w->own_over[0], (unsigned long)w->own_over[1], (unsigned long)w->own_most_us,
                         (unsigned long)w->shut_n, (unsigned long)w->shut_most_us, (unsigned long)w->shut_sum_us, (unsigned long)w->joined);
            for (unsigned i = 0; i < many; i++) {
                k += snprintf(t + k, sizeof(t) - (size_t)k, "%s[%ld,%lu]", i ? "," : "", (long)w->last[(from + i) % P2_LS_WAITS_KEEP].run,
                              (unsigned long)w->last[(from + i) % P2_LS_WAITS_KEEP].us);
                if (k > (int)sizeof(t) - 40) {
                    if (httpd_resp_send_chunk(req, t, HTTPD_RESP_USE_STRLEN) != ESP_OK) {
                        return ESP_FAIL;
                    }
                    k = 0;
                    t[0] = 0;
                }
            }
            snprintf(t + k, sizeof(t) - (size_t)k, "]},\"figs\":");
            if (httpd_resp_send_chunk(req, t, HTTPD_RESP_USE_STRLEN) != ESP_OK) {
                return ESP_FAIL;
            }
            k = (int)aw_fig_text(&help.fig, t, sizeof(t) - 2u);
            if (k == 0) {
                k = snprintf(t, sizeof(t), "null");
            }
            if (httpd_resp_send_chunk(req, t, HTTPD_RESP_USE_STRLEN) != ESP_OK) {
                return ESP_FAIL;
            }
            snprintf(t, sizeof(t), ",\"disc\":[\"%08lX\",\"%08lX\",\"%08lX\"]", (unsigned long)help.disc_fig[0], (unsigned long)help.disc_fig[1], (unsigned long)help.disc_fig[2]);
            if (httpd_resp_send_chunk(req, t, HTTPD_RESP_USE_STRLEN) != ESP_OK) {
                return ESP_FAIL;
            }
            k = aw_wire_cuts(t, sizeof(t) - 2u, &lengths, per_ms / 1000u);      /* where the console gave frames up */
            t[k] = '}';
            t[k + 1] = 0;
#if CONFIG_AW_HEAPWATCH
            t[strlen(t) - 1] = 0;
            if (httpd_resp_send_chunk(req, t, HTTPD_RESP_USE_STRLEN) != ESP_OK) {
                return ESP_FAIL;
            }
            k = snprintf(js, sizeof(js), ",\"low_blind\":%lu,\"low\":", (unsigned long)low_blind);     /* js is long since sent */
            k += (int)aw_low_text(&low, js + k, sizeof(js) - 2u - (size_t)k);
            if (js[k - 1] == ':') {
                k += snprintf(js + k, sizeof(js) - (size_t)k, "null");
            }
            js[k] = '}';
            js[k + 1] = 0;
            if (httpd_resp_send_chunk(req, js, HTTPD_RESP_USE_STRLEN) != ESP_OK) {
                return ESP_FAIL;
            }
            return httpd_resp_send_chunk(req, NULL, 0);
#endif
        }
#endif
        if (httpd_resp_send_chunk(req, t, HTTPD_RESP_USE_STRLEN) != ESP_OK) {
            return ESP_FAIL;
        }
    }
    return httpd_resp_send_chunk(req, NULL, 0);
}

esp_err_t aw_mchip_calls(httpd_req_t *req)
{
    const char *why = aw_shell_no_record(aw_mchip_shell.rec_why);
    aw_calls_t *r = NULL;
    char *t;
    int is = 0;
    esp_err_t e;

    if (why == NULL && (r = malloc(sizeof(*r))) != NULL) {
        portENTER_CRITICAL(&rec_mux);
        if (aw_mchip_shell.calls != NULL) {
            memcpy(r, aw_mchip_shell.calls, sizeof(*r));
            is = 1;
        }
        portEXIT_CRITICAL(&rec_mux);
        why = is ? NULL : aw_shell_no_record(AW_SHELL_REC_HELPER);      /* given back this moment */
    }
    if (why != NULL) {
        char no[160];

        free(r);
        snprintf(no, sizeof(no), "{\"record\":\"no record\",\"why\":\"%s\",\"calls\":[],\"dials\":[]}", why);
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, no);
    }
    t = r != NULL ? malloc(AW_CALLS_TEXT) : NULL;
    if (t == NULL) {
        free(r);
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "Not enough free memory just now.");
    }
    httpd_resp_set_type(req, "application/json");
    e = httpd_resp_sendstr_chunk(req, "{\"record\":\"yes\",\"calls\":[");
    for (unsigned i = 0; e == ESP_OK && i < AW_CALLS_KEPT; i++) {
        if (aw_calls_text(r, i, t, AW_CALLS_TEXT) > 0) {
            if (i > 0) {
                e = httpd_resp_sendstr_chunk(req, ",");
            }
            if (e == ESP_OK) {
                e = httpd_resp_sendstr_chunk(req, t);
            }
        }
    }
    if (e == ESP_OK) {
        e = httpd_resp_sendstr_chunk(req, "],\"dials\":[");
    }
    for (unsigned i = 0; e == ESP_OK && aw_calls_dial_text(r, i, t + 1, AW_CALLS_TEXT - 1) > 0; i++) {
        t[0] = ',';
        e = httpd_resp_sendstr_chunk(req, i > 0 ? t : t + 1);
    }
    free(t);
    free(r);
    if (e == ESP_OK) {
        e = httpd_resp_sendstr_chunk(req, "]}");
    }
    return e == ESP_OK ? httpd_resp_sendstr_chunk(req, NULL) : ESP_FAIL;
}

esp_err_t aw_mchip_reset(httpd_req_t *req)
{
    aw_shell_marks_reset(&aw_mchip_shell);
    answers_new = 1;
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, "{\"ok\":true}", HTTPD_RESP_USE_STRLEN);
}

/* POST /api/modem/end: ends the classic game that is up (aw_shell_end_game): some discs offer no way to leave a call but the match's end */
esp_err_t aw_mchip_end(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, aw_shell_end_game(&aw_mchip_shell) ? "{\"ok\":true,\"ended\":true}\n" : "{\"ok\":true,\"ended\":false}\n");
}

/* POST /api/modem/wait?us=<0..4>: the port's wait between data and acknowledge for Aether's discs, as AT%W sets it: at once, in a call
 * too. Not stored: nothing is written, and a restart ends it. Without us: how it stands. */
esp_err_t aw_mchip_wait(httpd_req_t *req)
{
    char q[16] = "", v[4] = "", o[40];

    httpd_req_get_url_query_str(req, q, sizeof(q));
    if (httpd_query_key_value(q, "us", v, sizeof(v)) == ESP_OK && v[0] >= '0' && v[0] <= '4' && v[1] == 0) {
        aw_mchip_modem.settle = (uint8_t)(v[0] - '0');
    }
    snprintf(o, sizeof(o), "{\"ok\":true,\"us\":%u}\n", (unsigned)aw_mchip_modem.settle);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, o);
}

#if CONFIG_AW_MODEM_STAND
/* ---- the stand: POST /api/modem/stand?on=1[&mm=https://<home address>:<port>/<path>&stun=<home address>:<port>][&every=<ms>][&for=<s>]
 * opens TCP port 7926 for one program, which is then the console's call to the helper; on=0 closes it; neither: how it stands.
 * mm, stun: the matchmaker and the address service are a PC's in the same home, so that nothing leaves it; they stay until the next
 * restart, for the helper outlives a call. While it is on the plug answers nobody: a disc finds no adapter and takes its modem. for: it
 * ends by itself after so many seconds (10 to 7200), whatever the PC does; without power it is off too. Only home addresses are taken. Behind the adapter's password; the port itself is open to the
 * home network while the stand is on. */
#define STAND_STACK 3072u
static aw_stand_t stand;
static volatile uint8_t stand_runs;
static uint16_t stand_every;
static uint32_t stand_from, stand_for;          /* ms; stand_for 0: until it is told */
static uint32_t stand_stack_low;
#if CONFIG_AW_MODEM_HELPER
static char stand_mm[80];
#endif

static int home(const char *s, uint8_t ip[4], unsigned *port)
{
    unsigned a[4], p;
    int n = 0;

    if (sscanf(s, "%3u.%3u.%3u.%3u:%5u%n", &a[0], &a[1], &a[2], &a[3], &p, &n) != 5 || n == 0 || a[0] > 255 || a[1] > 255 || a[2] > 255 ||
        a[3] > 255 || p == 0 || p > 65535 || !(a[0] == 10 || (a[0] == 192 && a[1] == 168) || (a[0] == 172 && a[1] >= 16 && a[1] < 32))) {
        return 0;
    }
    for (int i = 0; i < 4; i++) {
        ip[i] = (uint8_t)a[i];
    }
    *port = p;
    return n;
}

static void stand_task(void *arg)
{
    struct sockaddr_in a = {0};
    uint8_t out[AW_FRAME_MAX], in[AW_FRAME_MAX];
    unsigned have = 0;
    int lis = socket(AF_INET, SOCK_STREAM, 0), con = -1, one = 1, k;

    (void)arg;
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons(AW_STAND_PORT);
    if (lis >= 0) {
        setsockopt(lis, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    }
    if (lis < 0 || bind(lis, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(lis, 1) != 0 || fcntl(lis, F_SETFL, O_NONBLOCK) != 0) {
        ESP_LOGE(TAG, "stand: no port");
        stand_on = 0;
    }
    vTaskDelay(pdMS_TO_TICKS(10));              /* the port core has seen stand_on */
    while (stand_on == 1 || stand.st != AW_STAND_NONE) {
        if (con < 0 && stand.st == AW_STAND_NONE && (con = accept(lis, NULL, NULL)) >= 0) {
            setsockopt(con, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
            have = 0;
            aw_stand_call(&stand);
        }
        if (stand_on == 1 && stand_for && ms_now - stand_from >= stand_for) {
            stand_on = 2;
            ESP_LOGI(TAG, "stand: its time is over");
        }
        if (stand_on != 1 && stand.st != AW_STAND_HANG) {
            aw_stand_hang(&stand);
        }
        if (con >= 0 && have == 0) {            /* what the call gave has gone to the PC: the next visit */
            if (aw_stand_ready(&stand)) {
                k = (int)recv(con, in, sizeof(in), MSG_DONTWAIT);
                if (k > 0) {
                    aw_stand_put(&stand, in, (unsigned)k);
                } else if (k == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
                    aw_stand_hang(&stand);      /* the PC's program ended: the console hangs up */
                }
            }
            have = aw_stand_visit(&stand, &aw_mchip_frame, &aw_mchip_modem, ms_now, out);
        }
        if (con >= 0 && have > 0) {
            k = (int)send(con, out, have, MSG_DONTWAIT);
            if (k > 0 && (unsigned)k < have) {
                memmove(out, out + k, have - (unsigned)k);
            }
            if (k > 0) {
                have -= (unsigned)k;
            } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != ENOMEM) {
                aw_stand_hang(&stand);
                have = 0;
            }
        }
        if (con >= 0 && stand.st == AW_STAND_NONE && have == 0) {
            closesocket(con);
            con = -1;
        }
        stand_stack_low = (uint32_t)uxTaskGetStackHighWaterMark(NULL);
        vTaskDelay(pdMS_TO_TICKS(stand_every));
    }
    if (con >= 0) {
        closesocket(con);
    }
    if (lis >= 0) {
        closesocket(lis);
    }
    aw_wire_init(&aw_mchip_w);                  /* the plug as at the start */
    stand_on = 0;
    stand_runs = 0;
    vTaskDelete(NULL);
}

static const char *stand_open(const char *mm, const char *stun, unsigned every, int plug, unsigned secs)       /* plug 0: only the addresses; the console stays */
{
    uint8_t ip[4];
    unsigned port;

    if (stand_runs) {
        return "It is on already.";
    }
    if (aw_mchip_shell.side.dial || aw_mchip_shell.door_up || aw_mchip_shell.side.have != AW_SIDE_NONE) {
        return "The console has a call up, or a helper is still there: restart the adapter.";
    }
#if CONFIG_AW_MODEM_HELPER
    if (mm[0]) {
        if (strncmp(mm, "https://", 8) || strlen(mm) >= sizeof(stand_mm) || !home(mm + 8, ip, &port)) {
            return "mm: not a home address.";
        }
        strcpy(stand_mm, mm);
        help.cfg.mm_url = stand_mm;
    }
#else
    (void)mm;
#endif
    if (stun[0]) {
        if (!home(stun, ip, &port)) {
            return "stun: not a home address.";
        }
        memcpy(stand_stun, ip, 4);
        stand_stun_port = (uint16_t)port;
    }
    if (!plug) {
        return NULL;
    }
    if (secs && (secs < 10 || secs > 7200)) {
        return "for: 10 to 7200 seconds.";
    }
    stand_from = ms_now;
    stand_for = secs * 1000u;
    stand_every = (uint16_t)(every >= 1 && every <= 50 ? every : 5);
    aw_stand_init(&stand);
    stand_runs = stand_on = 1;
    if (xTaskCreatePinnedToCore(stand_task, "aw_stand", STAND_STACK, NULL, 2, NULL, 0) != pdPASS) {
        stand_runs = stand_on = 0;
        return "No memory for it.";
    }
    return NULL;
}

esp_err_t aw_mchip_stand(httpd_req_t *req)
{
    char q[240] = "", v[8] = "", mm[96] = "", stun[32] = "", every[8] = "", secs[8] = "", o[448];
    const char *no = NULL;

    httpd_req_get_url_query_str(req, q, sizeof(q));
    if (httpd_query_key_value(q, "on", v, sizeof(v)) == ESP_OK) {
        if (v[0] == '1' || v[0] == '2') {
            httpd_query_key_value(q, "mm", mm, sizeof(mm));
            httpd_query_key_value(q, "stun", stun, sizeof(stun));
            httpd_query_key_value(q, "every", every, sizeof(every));
            httpd_query_key_value(q, "for", secs, sizeof(secs));
            no = stand_open(mm, stun, (unsigned)atoi(every), v[0] == '1', (unsigned)atoi(secs));
        } else if (stand_runs) {
            stand_on = 2;                       /* the task hangs up, closes and gives the plug back */
        }
    }
    httpd_resp_set_type(req, "application/json");
    snprintf(o, sizeof(o),
             "{\"ok\":%s,\"msg\":\"%s\",\"on\":%u,\"port\":%u,\"st\":%u,\"calls\":%lu,\"connects\":%lu,\"no_carriers\":%lu,\"visits\":%lu,"
             "\"bad\":%lu,\"up\":%lu,\"down\":%lu,\"stack_left\":%lu,\"home_services\":%u,\"left_s\":%lu}\n",
             no ? "false" : "true", no ? no : "", stand_runs, AW_STAND_PORT, stand.st, (unsigned long)stand.calls, (unsigned long)stand.connects,
             (unsigned long)stand.no_carriers, (unsigned long)stand.visits, (unsigned long)stand.bad, (unsigned long)stand.up,
             (unsigned long)stand.down, (unsigned long)stand_stack_low, stand_stun_port != 0,
             (unsigned long)(stand_runs && stand_for > ms_now - stand_from ? (stand_for - (ms_now - stand_from)) / 1000u : 0));
    return httpd_resp_sendstr(req, o);
}
#endif

#if defined P2_CTL && CONFIG_AW_MODEM_HELPER
/* A press for the console's own seat, from this PC's script: said by the page's task, done by the core's (net_task). */
static struct { uint16_t pad; int runs, answer; int32_t first; } press;
static volatile uint8_t press_ask;              /* 1 asked, 2 answered */

static void press_take(void)
{
    if (__atomic_load_n(&press_ask, __ATOMIC_ACQUIRE) == 1) {
        press.first = -1;
        press.answer = help.core == NULL ? P2_CTL_NO_GAME : p2_core_ctl_pad(help.core, press.pad, press.runs, &press.first);
        __atomic_store_n(&press_ask, 2, __ATOMIC_RELEASE);
    }
}

/* pad: smpcpad.h's bits. 0 and the first run, P2_CTL_NO_..., or -9: no answer. *at: the run the console is at, -1 without a game */
int aw_mchip_press(uint16_t pad, int runs, int32_t *first, int32_t *at)
{
    p2_core_t *c = help.core;           /* a word read while the core's task may write it: a figure, not a promise */
    int r = 0, k;

    *first = -1;
    *at = c != NULL && aw_mchip_shell.side.have == AW_SIDE_HELPER ? p2_core_ctl_run(c) : -1;
    if (runs >= 0) {
        press.pad = pad;
        press.runs = runs;
        __atomic_store_n(&press_ask, 1, __ATOMIC_RELEASE);
        for (k = 0; k < 50 && __atomic_load_n(&press_ask, __ATOMIC_ACQUIRE) == 1; k++) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        r = __atomic_exchange_n(&press_ask, 0, __ATOMIC_ACQ_REL) == 2 ? press.answer : -9;
        *first = press.first;
    }
    return r;
}

/* POST /api/modem/pad?pad=<hex>&runs=<n>; without runs only the run is told */
esp_err_t aw_mchip_pad(httpd_req_t *req)
{
    char q[64] = "", pad[8] = "0", runs[8] = "-1", o[96];
    int32_t first, at;
    int r;

    httpd_req_get_url_query_str(req, q, sizeof(q));
    httpd_query_key_value(q, "pad", pad, sizeof(pad));
    httpd_query_key_value(q, "runs", runs, sizeof(runs));
    r = aw_mchip_press((uint16_t)strtoul(pad, NULL, 16), atoi(runs), &first, &at);
    snprintf(o, sizeof(o), "{\"ok\":%s,\"why\":%d,\"first\":%ld,\"run\":%ld}\n", r == 0 ? "true" : "false", r, (long)first, (long)at);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, o);
}
#endif

/* aw_upload.c's question before it writes the flash: not while the console has a call up, to the helper's number
 * or a classic one (the platform layer's rule 2: no flash write during a call). The sender tries again. */
int aw_upload_hold(void)
{
    const aw_shell_t *sh = &aw_mchip_shell;

    /* a helper that only waits for the console's next call is no call: an upload need not wait it out */
    return aw_mchip_modem.calls != sh->seen_calls || sh->side.dial || sh->door_up || sh->side.have == AW_SIDE_CALL;
}

/* the self-update's question: stricter, for a waiting helper holds memory the update needs, and its console may be back at once */
int aw_mchip_busy(void) { return aw_upload_hold() || aw_mchip_shell.side.have != AW_SIDE_NONE; }

void aw_mchip_rssi(int dbm)
{
#if CONFIG_AW_MODEM_HELPER
    aw_help_rssi(&help, dbm);
#else
    (void)dbm;
#endif
}

int32_t aw_mchip_console_ms(uint32_t *frames)
{
    *frames = aw_mchip_frame.frames;
    return aw_shell_console_ms(&aw_mchip_frame, ms_now);
}

int aw_mchip_name(const char *text, size_t n)
{
#if CONFIG_AW_MODEM_HELPER
    return aw_help_name_ask(&help, text, n);
#else
    (void)text; (void)n;
    return -2;
#endif
}
