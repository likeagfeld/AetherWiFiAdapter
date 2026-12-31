/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: the MEASURING image (CONFIG_AW_MEAS, tools/build-meas.sh). Not a feature: it answers how much
 * memory the built-in helper would have in this firmware, with real allocations of the helper's real structures.
 *   GET  /api/meas          numbers: heap (what malloc can use), largest block, every task's unused stack, the helper
 *                           task's turns, the last allocation set piece by piece, the last secure request
 *   POST /api/meas/do?      helper=0|1   the helper's task and UDP socket (the shell of saturnet/aether/fw)
 *                           set=lobby|lobby3|pair|seat72|seat72go|host72|host212|host72x16|host212x16|free
 *                                        lobby: the idle lobby's memory as built (lobby3: its state in three pieces;
 *                                        pair: the relay as its own piece); the others: that game's memory on top of
 *                                        the lobby as built; free: everything back. Each piece is a real malloc of
 *                                        the real structure's size; the one estimate of the lobby's row
 *                                        (packets, identity, timers: 10,624) is its own piece, marked.
 *                           set=rlobby|rpair|rseat22|rhost22|rseat72x16|rhost72x16|rhost212x16
 *                                        the REDESIGNED layout: what is always held ("lobby"),
 *                                        the game tables and home-network tries ("tables": sized for titles=N
 *                                        games, 64 unless said, 278 is the wire's maximum; held in a game too
 *                                        unless tables=0), and one game's side ("game"). g=1: accepted, takes nothing
 *                                        off (the library's block has the pool since df3a587). split=1: the block in its
 *                                        three parts. cycle=N: lobby and that game N times over, then the game.
 *                           oom=MS       every free byte is taken for MS ms (100..10000) and given back: does
 *                                        the firmware live through allocations that fail in other tasks?
 *                           rec=0|1      the crash record: OFF unless switched on, and on only from the next start.
 *                                        Off, this image writes nothing to the kept memory, so another image's
 *                                        record there can still be read: GET /api/meas/lastlog?raw=1 gives the
 *                                        2,296 bytes at 0x50000200 as they are ("record" in /api/meas: 1 armed
 *                                        in this run, 2 switched on for the next, 3 both)
 *                           classic=0|1|2  (2: only the part an Aether disc's call needs too) what shurBAYO's modem and calls hold for a classic disc's call (SATURNET 0.7's
 *                                        sizes, taken here as plain blocks): held beside any set, so that "both at
 *                                        once" and "one mode at a time" can each be read
 *                           tls=1 [url=https://...] [give=1]   one secure request, the libraries' own error codes
 *                                        kept; give=1: the lobby-only tables are given back for it, taken again after
 *                           keep=1       this image is told it works (only then does a restart come back to it)
 *                           back=1       the other slot's firmware is started again (the way back after keep=1)
 *                           crash=1      a crash on purpose, to prove the record below
 *                           "history" in /api/meas: the last 24 sets as [name, titles, options (1 g, 2 split,
 *                           4 tables given up), pieces not had, which (bit 0 up: game, tables, always), bytes
 *                           asked, free before, free after, largest block after]
 *   GET  /api/meas/last     what the run before left: reset reason, and of a crash the reason, place and call chain,
 *                           heap, stacks; /api/meas/lastlog: the log's last 2 KB
 * The record takes no heap and no lock: it lives in memory a restart does not clear while the adapter has power
 * (two blocks: this run's, and the run before's as found at start). An image that was not kept goes
 * back to the other slot at any restart, so the record is read only after keep=1. There is no core dump: no flash
 * area for one. Nothing of the helper runs here but its task's empty turn: no lobby is joined, no game starts. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "aw_meas.h"
#include "aw_net.h"
#include "aw_rec.h"
#include "esp_attr.h"
#include "esp_cpu_utils.h"
#include "esp_debug_helpers.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
#include "esp_crt_bundle.h"
#endif
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_private/panic_internal.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "xtensa_context.h"
#include "aefw.h"
#include "ael_con.h"
#include "p2_core.h"
#include "p2_dgram.h"
#include "p2_ls.h"
#include "p2_ls_feed.h"
#include "p2_ls_relay.h"
#if CONFIG_AW_MEAS_PAGES
#include "aw_meas_ca.h" /* written by tools/build-meas-in-container.sh: AW_MEAS_CA, AW_MEAS_URL */

#endif

#if CONFIG_AW_MEAS_PAGES
static const char *TAG = "aw_meas";
#else             /* a firmware for players: only the platform layer of this file, none of the pages, sets and records */
static const char *TAG = "aw_fw";
#endif

#if CONFIG_AW_MEAS_PAGES
#define JOB_STACK 12288
#define PIECES 12
#define EST_CARRIED 10624 /* 18,816 less the task's 8,192 B stack, which the real task has */

static const char *const TASKS[] = {"awm_help", "awm_job", "aw_port", "httpd", "main", "wifi", "tiT",
                                    "sys_evt", "esp_timer", "mdns", "ipc0", "ipc1", "aw_dns"};
#define N_TASKS (sizeof(TASKS) / sizeof(TASKS[0]))

typedef struct { const char *name; uint32_t want; void *p; uint8_t est; } piece_t;

#endif

static aefw_t *fw;
static int sock = -1;
#if CONFIG_AW_MEAS_PAGES
static volatile int helper_wanted, helper_runs, job_runs;
static piece_t lobby[PIECES], tabs[PIECES], game[PIECES], classic[PIECES];
static int n_lobby, n_tabs, n_game, n_classic;
static int lobby_redesigned; /* lobby[] holds the redesigned "always" pieces, not the as-built lobby */
static int cycles_done, cycles_not_had, give_not_had;
static uint32_t cycle_min_largest;
static volatile int oom_runs;
static uint32_t oom_done, oom_blocks, oom_took, oom_low_free, oom_ms;
static char set_name[16] = "none";
static aefw_heap_t set_before, set_after;
static int set_failed;
static char url[200];
#endif
static int tls_err, tls_code, tls_flags, tls_sock_errno, tls_stage;
static aefw_heap_t own_before, own_after;
#if CONFIG_AW_MEAS_PAGES
static uint32_t job_stack_left;
#endif

static void heap_now(aefw_heap_t *h)
{
    h->total = (uint32_t)heap_caps_get_total_size(MALLOC_CAP_8BIT);
    h->free_now = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_8BIT);
    h->lowest = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT);
    h->largest = (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
}

#if CONFIG_AW_MEAS_PAGES
/* Bytes of the task's stack never used; -1: no task of that name now. */
static int32_t stack_of(const char *name)
{
    TaskHandle_t t = xTaskGetHandle(name);
    return t ? (int32_t)uxTaskGetStackHighWaterMark(t) : -1;
}
#endif

/* ---------------------------------------------------------------- the shell's port */
static int port_send(void *c, uint32_t ip, uint16_t port, const uint8_t *d, size_t n)
{
    (void)c;
    return sock >= 0 ? aefw_sock_send(sock, ip, port, d, n) : -1;
}
static int port_recv(void *c, uint8_t *buf, size_t cap, uint32_t *ip, uint16_t *port)
{
    (void)c;
    return sock >= 0 ? aefw_sock_recv(sock, buf, cap, ip, port) : 0;
}
static uint64_t port_now(void *c) { (void)c; return (uint64_t)esp_timer_get_time(); }
static void port_random(void *c, uint8_t *out, size_t n) { (void)c; esp_fill_random(out, n); }
static void port_heap(void *c, aefw_heap_t *h) { (void)c; heap_now(h); }
static uint32_t port_stack(void *c) { (void)c; return (uint32_t)uxTaskGetStackHighWaterMark(NULL); }
static void port_log(void *c, const char *line) { (void)c; ESP_LOGI(TAG, "%s", line); }

static int port_nv_get(void *c, const char *key, void *out, size_t cap)
{
    nvs_handle_t h;
    size_t n = cap;
    esp_err_t e;

    (void)c;
    if (nvs_open("awm", NVS_READONLY, &h) != ESP_OK) {
        return -1;
    }
    e = nvs_get_blob(h, key, out, &n);
    nvs_close(h);
    return e == ESP_OK ? (int)n : -1;
}
static int port_nv_set(void *c, const char *key, const void *d, size_t n)
{
    nvs_handle_t h;
    esp_err_t e;

    (void)c;
    if (nvs_open("awm", NVS_READWRITE, &h) != ESP_OK) {
        return -1;
    }
    e = nvs_set_blob(h, key, d, n);
    if (e == ESP_OK) {
        e = nvs_commit(h);
    }
    nvs_close(h);
    return e == ESP_OK ? 0 : -1;
}

/* One connection, opened and closed here. The certificate is checked against the root the list's server uses.
 * tls_stage says how far it came: 1 no client, 2 not connected (name, TCP or the secure handshake), 3 no answer's
 * head, 4 reading the body failed, 5 done. The libraries' own codes are kept at every failure. */
static void https_codes(esp_http_client_handle_t h, int e)
{
    tls_err = e;
    esp_http_client_get_and_clear_last_tls_error(h, &tls_code, &tls_flags);
    tls_sock_errno = esp_http_client_get_errno(h);
}
static int port_https(void *c, const aefw_req_t *q, aefw_resp_t *a)
{
    esp_http_client_config_t cfg = {0};
    esp_http_client_handle_t h;
    esp_err_t e;
    int64_t head;
    int n = 0;

    (void)c;
    cfg.url = q->url;
    cfg.cert_pem = q->ca_pem;
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
    if (!q->ca_pem) {
        cfg.crt_bundle_attach = esp_crt_bundle_attach; /* CERT=1 builds: a request that names no root is checked against the bundle */
    }
#endif
    cfg.timeout_ms = (int)(q->timeout_ms ? q->timeout_ms : 10000);
    cfg.user_agent = q->agent ? q->agent : "aether-adapter";
    cfg.keep_alive_enable = false;
    tls_err = tls_code = tls_flags = tls_sock_errno = 0;
    tls_stage = 1;
    h = esp_http_client_init(&cfg);
    if (!h) {
        tls_err = -1;
        return AEFW_E_IO;
    }
    tls_stage = 2;
    e = esp_http_client_open(h, 0);
    if (e != ESP_OK) {
        https_codes(h, (int)e);
        esp_http_client_cleanup(h);
        return AEFW_E_IO;
    }
    tls_stage = 3;
    head = esp_http_client_fetch_headers(h);
    if (head < 0) {
        https_codes(h, (int)head);
        esp_http_client_cleanup(h);
        return AEFW_E_IO;
    }
    a->status = esp_http_client_get_status_code(h);
    tls_stage = 4;
    while (a->len < a->cap && (n = esp_http_client_read(h, (char *)a->buf + a->len, (int)(a->cap - a->len))) > 0) {
        a->len += (size_t)n;
    }
    if (n < 0) {
        https_codes(h, n);
        esp_http_client_cleanup(h);
        return AEFW_E_IO;
    }
    if (a->len == a->cap && !esp_http_client_is_complete_data_received(h)) {
        a->truncated = 1;
    }
    tls_stage = 5;
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    return AEFW_OK;
}

#if CONFIG_AW_MM_KEEP
#ifndef AEFW_KEEP
#error "CONFIG_AW_MM_KEEP is set but AEFW_KEEP did not reach this file: the port's table would be laid out differently"
#endif
/* ---------------------------------------------------------------- the matchmaker's connection, left standing
 * (aefw.h, AEFW_KEEP). esp_http_client_perform leaves a connection open when the answer allows it and closes it
 * itself otherwise; it makes one only from its first state, which is where kc_up is 0 (the two events below are
 * sent by the client's connect and close, esp_http_client.c v5.5). So a question with connect 0 is only ever
 * handed to perform while kc_up is 1: nothing secure is made in a game. Redirects are off for the same reason. */
static esp_http_client_handle_t kc;
static volatile int kc_up;
static aefw_resp_t *kc_resp;
static uint32_t kc_heap[5];     /* free before the last making and after it; before the last question on a standing
                                 * connection, and the heap's lowest-ever mark before and after that question */
static esp_err_t kc_event(esp_http_client_event_t *e)
{
    if (e->event_id == HTTP_EVENT_ON_CONNECTED) {
        kc_up = 1;
    } else if (e->event_id == HTTP_EVENT_DISCONNECTED) {
        kc_up = 0;
    } else if (e->event_id == HTTP_EVENT_ON_DATA && kc_resp != NULL && e->data_len > 0) {
        size_t room = kc_resp->cap - kc_resp->len, n = (size_t)e->data_len;

        if (n > room) {
            n = room;
            kc_resp->truncated = 1;     /* the rest is read and dropped; the layer never uses this connection again */
        }
        memcpy(kc_resp->buf + kc_resp->len, e->data, n);
        kc_resp->len += n;
    }
    return ESP_OK;
}
static void port_keep_drop(void *c)
{
    (void)c;
    if (kc != NULL) {
        esp_http_client_cleanup(kc);    /* closes, and gives back the client and its secure session */
        kc = NULL;
    }
    kc_up = 0;
}
static int port_keep_ask(void *c, const aefw_req_t *q, aefw_resp_t *a, int connect, int *alive)
{
    int ms = (int)(q->timeout_ms ? q->timeout_ms : 10000), made = 0;
    esp_err_t e;

    tls_err = tls_code = tls_flags = tls_sock_errno = 0;
    if (kc == NULL || !kc_up) {
        esp_http_client_config_t cfg = {0};

        if (!connect) {
            return AEFW_E_CLOSED;       /* a game runs and nothing stands: nothing is made, nothing is sent */
        }
        port_keep_drop(c);
        cfg.url = q->url;
        cfg.cert_pem = q->ca_pem;
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
        if (!q->ca_pem) {
            cfg.crt_bundle_attach = esp_crt_bundle_attach;
        }
#endif
        cfg.timeout_ms = ms;
        cfg.user_agent = q->agent ? q->agent : "aether-adapter";
        cfg.event_handler = kc_event;
        cfg.disable_auto_redirect = true;
        cfg.buffer_size = 512;
        cfg.buffer_size_tx = 512;
        cfg.keep_alive_enable = true;   /* TCP's own probes: the home router keeps the path, a dead one is noticed */
        cfg.keep_alive_idle = 20;
        cfg.keep_alive_interval = 5;
        cfg.keep_alive_count = 3;
        tls_stage = 1;
        kc_heap[0] = esp_get_free_heap_size();
        kc = esp_http_client_init(&cfg);
        if (kc == NULL) {
            tls_err = -1;
            return AEFW_E_IO;
        }
        made = 1;
    } else {
        (void)esp_http_client_set_url(kc, q->url);      /* the same server (the layer compared): path and question */
        (void)esp_http_client_set_timeout_ms(kc, ms);
        if (!kc_up && !connect) {       /* the client closed it over the new address after all: not in a game */
            port_keep_drop(c);
            return AEFW_E_CLOSED;
        }
        kc_heap[2] = esp_get_free_heap_size();
        kc_heap[3] = esp_get_minimum_free_heap_size();
    }
    (void)esp_http_client_set_method(kc, strcmp(q->method, "POST") ? HTTP_METHOD_GET : HTTP_METHOD_POST);
    (void)esp_http_client_set_post_field(kc, (const char *)q->body, (int)q->body_len);
    tls_stage = 2;
    kc_resp = a;
    e = esp_http_client_perform(kc);
    kc_resp = NULL;
    if (e != ESP_OK) {
        https_codes(kc, (int)e);
        port_keep_drop(c);
        return made ? AEFW_E_IO : AEFW_E_CLOSED;
    }
    a->status = esp_http_client_get_status_code(kc);
    tls_stage = 5;
    if (made) {
        kc_heap[1] = esp_get_free_heap_size();
    } else {
        kc_heap[4] = esp_get_minimum_free_heap_size();
    }
    *alive = kc_up && !a->truncated;
    return AEFW_OK;
}
void aw_meas_keep_heap(uint32_t out[5]) { memcpy(out, kc_heap, sizeof(kc_heap)); }
#endif

#if CONFIG_AW_MEAS_PAGES
/* ---------------------------------------------------------------- the helper's task: one turn a tick, never waits */
static void helper_task(void *arg)
{
    (void)arg;
    while (helper_wanted) {
        aefw_step(fw);
        vTaskDelay(1); /* one tick: 1 ms with CONFIG_FREERTOS_HZ=1000 (meas2), 10 ms at 100 */
    }
    helper_runs = 0;
    vTaskDelete(NULL);
}
#endif
static int modem_net; /* the modem side's helper has the socket and steps the layer: the page's helper task stays off */

#if CONFIG_AW_MEAS_PAGES
static int helper_on(void)
{
    if (helper_runs) {
        return 1;
    }
    if (modem_net) {
        return 0;
    }
    if (sock < 0) {
        sock = aefw_sock_open((uint16_t)AEFW_UDP_PORT);
    }
    if (sock < 0) {
        return 0;
    }
    helper_wanted = helper_runs = 1;
    if (xTaskCreatePinnedToCore(helper_task, "awm_help", AEFW_STACK_BYTES, NULL, 2, NULL, 0) != pdPASS) {
        helper_wanted = helper_runs = 0;
        aefw_sock_close(sock);
        sock = -1;
        return 0;
    }
    return 1;
}
static void helper_off(void)
{
    helper_wanted = 0;
    for (int i = 0; i < 50 && helper_runs; i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (!helper_runs) {
        aefw_sock_close(sock);
        sock = -1;
        aefw_rest(fw);                  /* the time it is off is not a late turn of the next task */
    }
}

#endif

#if CONFIG_AW_MODEM_HELPER
struct aefw *aw_meas_fw(void) { return fw; }

int aw_meas_net(int on)
{
#if CONFIG_AW_MEAS_PAGES
    if (helper_runs) {
        return 0;
    }
#endif
    if (!fw) {
        return 0;
    }
    if (on) {
        if (sock < 0) {
            sock = aefw_sock_open((uint16_t)AEFW_UDP_PORT);
        }
        modem_net = sock >= 0;
        return modem_net;
    }
    if (sock >= 0) {
        aefw_sock_close(sock);
        sock = -1;
    }
    modem_net = 0;
    aefw_rest(fw);
    return 1;
}
#endif

/* ---------------------------------------------------------------- the allocation sets: real sizes, really taken */
#if CONFIG_AW_MEAS_PAGES
static void drop(piece_t *s, int *n)
{
    for (int i = 0; i < *n; i++) {
        free(s[i].p);
        s[i].p = NULL;
    }
    *n = 0;
}
static void take(piece_t *s, int *n, const char *name, size_t want, int est)
{
    if (*n >= PIECES) {
        return;
    }
    s[*n].name = name;
    s[*n].want = (uint32_t)want;
    s[*n].est = (uint8_t)est;
    s[*n].p = want ? malloc(want) : NULL;
    if (s[*n].p) {
        memset(s[*n].p, 0xA5, want); /* touched, so that it is really there */
    } else if (want) {
        set_failed++;
    }
    (*n)++;
}
/* how: 0 as built (one piece of p2_core_t), 1 in three pieces (change H), 2 the relay apart (change B) */
static void take_lobby(int how)
{
    drop(game, &n_game);
    drop(tabs, &n_tabs);
    drop(lobby, &n_lobby);
    lobby_redesigned = 0;
    if (how == 1) {
        take(lobby, &n_lobby, "p2_links_t", sizeof(p2_links_t), 0);
        take(lobby, &n_lobby, "p2_rooms_t", sizeof(p2_rooms_t), 0);
        take(lobby, &n_lobby, "p2_core_t less links and rooms", sizeof(p2_core_t) - sizeof(p2_links_t) - sizeof(p2_rooms_t), 0);
    } else if (how == 2) {
        take(lobby, &n_lobby, "p2_core_t less relay", sizeof(p2_core_t) - sizeof(p2_relay_t), 0);
        take(lobby, &n_lobby, "p2_relay_t", sizeof(p2_relay_t), 0);
    } else {
        take(lobby, &n_lobby, "p2_core_t", sizeof(p2_core_t), 0);
    }
    take(lobby, &n_lobby, "card game list", (size_t)P2_GAMES_MAX * sizeof(p2_game_t), 0);
    take(lobby, &n_lobby, "peers' game table", (size_t)P2_GL_GAMES * sizeof(p2_gl_game_t), 0);
#ifdef P2_PICKS_ROWS
    take(lobby, &n_lobby, "pick list", (size_t)P2_PICKS_ROWS * sizeof(p2_pick_t), 0);
#endif
    take(lobby, &n_lobby, "datagram buffer", P2_DGRAM_MAX, 0);
    take(lobby, &n_lobby, "ael_con_t", sizeof(ael_con_t), 0);
    take(lobby, &n_lobby, "packets, identity, timers (the plan's estimate)", EST_CARRIED, 1);
}
static void take_game(int seats, int width, int nsrc, int host, int saves)
{
    p2_ls_cfg_t c;

    drop(game, &n_game);
    if (!n_lobby || lobby_redesigned) {
        take_lobby(0);
    }
    memset(&c, 0, sizeof(c));
    c.seats = (uint8_t)seats;
    c.width = (uint8_t)width;
    c.nsrc = (uint8_t)nsrc;
#ifndef P2_PICKS_ROWS /* since the lockstep join these three are inside p2_core_t */
    take(game, &n_game, "p2_ls_t", sizeof(p2_ls_t), 0);
    take(game, &n_game, "engine tx", P2_LS_BODY_MAX, 0);
    take(game, &n_game, "engine out", P2_LS_FEED_OUT, 0);
#endif
    take(game, &n_game, "engine block", p2_ls_size(&c, host), 0);
    take(game, &n_game, "save", P2_LS_SAVE_MAX, 0);
    if (saves > 1) {
        take(game, &n_game, "host's save", P2_LS_SAVE_MAX, 0);
    }
}

/* ---- the redesigned layout. Sizes are the structures' own where this library has them; the
 * head after the lockstep join (p2_core_t 65,216) names its members, an older library gets the integrator's figures. */
#define SZ_HOUSE sizeof(((p2_links_t *)0)->house_try)
#define SZ_ROOMS_IO sizeof(((p2_rooms_t *)0)->io)
#define SZ_IN_PLACE 1596u /* page and body built in place (change D): an estimate */
#ifdef P2_PICKS_ROWS
#define JOINED 1
#define SZ_LS_SIDE                                                                                                     \
    (sizeof(((p2_core_t *)0)->ls) + sizeof(((p2_core_t *)0)->ls_tx) + sizeof(((p2_core_t *)0)->ls_out) +                \
     sizeof(((p2_core_t *)0)->rcfg) + sizeof(((p2_core_t *)0)->ls_hids) + sizeof(((p2_core_t *)0)->ls_dec))
#define SZ_PICKS ((size_t)P2_PICKS_ROWS * sizeof(p2_pick_t))
#define SZ_CORE_REST (sizeof(p2_core_t) - sizeof(p2_links_t) - sizeof(p2_rooms_t) - sizeof(p2_relay_t) - SZ_LS_SIDE - SZ_IN_PLACE)
#else
#define JOINED 0
#define SZ_LS_SIDE (sizeof(p2_ls_t) + P2_LS_BODY_MAX + P2_LS_FEED_OUT + 656u)
#define SZ_PICKS 8832u
#define SZ_CORE_REST (sizeof(p2_core_t) - sizeof(p2_links_t) - sizeof(p2_rooms_t) - sizeof(p2_relay_t) - SZ_IN_PLACE)
#endif
static void take_always(void)
{
    if (n_lobby && lobby_redesigned) {
        return;
    }
    drop(game, &n_game);
    drop(tabs, &n_tabs);
    drop(lobby, &n_lobby);
    lobby_redesigned = 1;
    take(lobby, &n_lobby, "links less the home-network tries", sizeof(p2_links_t) - SZ_HOUSE, 0);
    take(lobby, &n_lobby, "rooms less their scratch", sizeof(p2_rooms_t) - SZ_ROOMS_IO, 0);
    take(lobby, &n_lobby, "core's rest (page and body in place: estimate 1,596 less)", SZ_CORE_REST, 1);
    take(lobby, &n_lobby, "datagram buffer", P2_DGRAM_MAX, 0);
    take(lobby, &n_lobby, "ael_con_t", sizeof(ael_con_t), 0);
    take(lobby, &n_lobby, "packets, identity, timers (the plan's estimate)", EST_CARRIED, 1);
}
/* The three game tables for `opt_titles` different games: 278 is the wire's maximum and what the
 * library is built for today, 64 is every title of both feeds on 2026-12-25. */
static int opt_titles = 64, tabs_titles;
static void take_tabs(void)
{
    size_t t = (size_t)opt_titles;

    if (n_tabs && tabs_titles == opt_titles) {
        return;
    }
    drop(tabs, &n_tabs);
    tabs_titles = opt_titles;
    take(tabs, &n_tabs, "card game list (the half kept; the other only while pages arrive)", t * sizeof(p2_game_t), 0);
    take(tabs, &n_tabs, "peers' game table", t * sizeof(p2_gl_game_t), 0);
    take(tabs, &n_tabs, "pick list", SZ_PICKS / 276u * (t > 276 ? 276 : t), !JOINED);
    take(tabs, &n_tabs, "home-network tries", SZ_HOUSE, 0);
}
/* what: 0 the lobby, 1 a pair's relayed game, 2 a room's game. g: the watcher pool's saving in bytes (0: as built). */
static void take_redesigned(int what, int seats, int width, int nsrc, int host, int saves, int keep_tabs, int g, int split)
{
    p2_ls_cfg_t c;
    size_t block;

    take_always();
    drop(game, &n_game);
    take_tabs(); /* the lobby was there before any game: the same order of allocations as in use */
    if (what == 0) {
        return;
    }
    if (what == 1) {
        take(game, &n_game, "p2_relay_t", sizeof(p2_relay_t), 0);
        return;
    }
    if (!keep_tabs) {
        drop(tabs, &n_tabs);
    }
    memset(&c, 0, sizeof(c));
    c.seats = (uint8_t)seats;
    c.width = (uint8_t)width;
    c.nsrc = (uint8_t)nsrc;
    block = p2_ls_size(&c, host);
    take(game, &n_game, "lockstep side of the core", SZ_LS_SIDE, !JOINED);
    if (split) {
        size_t feed = p2_ls_feed_size(seats, width, 0), relay = host ? p2_ls_relay_size(seats, width, nsrc) : 0;

        if (g && relay > (size_t)g) {
            relay -= (size_t)g;
        }
        take(game, &n_game, "engine: feed", feed, 0);
        if (host) {
            take(game, &n_game, g ? "engine: relay less the watcher pool's saving" : "engine: relay", relay, g ? 1 : 0);
        }
        take(game, &n_game, "engine: the rest", block > feed + (host ? p2_ls_relay_size(seats, width, nsrc) : 0)
                                                    ? block - feed - (host ? p2_ls_relay_size(seats, width, nsrc) : 0) : 0, 0);
    } else {
        take(game, &n_game, g ? "engine block less the watcher pool's saving" : "engine block", block - (size_t)g, g ? 1 : 0);
    }
    take(game, &n_game, "save", P2_LS_SAVE_MAX, 0);
    if (saves > 1) {
        take(game, &n_game, "host's save", P2_LS_SAVE_MAX, 0);
    }
}
static int opt_tables, opt_g, opt_split;
/* The last sets' results, kept in static memory: the report page needs 6 KB of heap and cannot answer when a set
 * left less, so the tight rows are read from here after the next set that fits. */
#define HIST 24
static struct { char name[16]; uint8_t titles_div2, opts, not_had; uint16_t mask; uint32_t bytes, before, after, largest; } hist[HIST];
static int n_hist;
static void hist_put(const char *name)
{
    int at = n_hist % HIST, bit = 0;
    uint32_t bytes = 0;
    uint16_t mask = 0;
    const piece_t *sets[3] = {game, tabs, lobby};
    const int counts[3] = {n_game, n_tabs, n_lobby};

    for (int k = 0; k < 3; k++) {
        for (int i = 0; i < counts[k]; i++, bit++) {
            bytes += sets[k][i].want;
            if (!sets[k][i].p && sets[k][i].want && bit < 16) {
                mask |= (uint16_t)(1u << bit); /* bit 0 up: the game's pieces, then the tables, then what is always held */
            }
        }
    }
    strlcpy(hist[at].name, name, sizeof(hist[at].name));
    hist[at].titles_div2 = (uint8_t)(tabs_titles / 2);
    hist[at].opts = (uint8_t)((opt_g ? 1 : 0) | (opt_split ? 2 : 0) | (opt_tables ? 0 : 4));
    hist[at].not_had = (uint8_t)set_failed;
    hist[at].mask = mask;
    hist[at].bytes = bytes;
    hist[at].before = set_before.free_now;
    hist[at].after = set_after.free_now;
    hist[at].largest = set_after.largest;
    n_hist++;
}
static int do_rset(const char *name)
{
    if (!strcmp(name, "rlobby")) {
        take_redesigned(0, 0, 0, 0, 0, 0, 0, 0, 0);
    } else if (!strcmp(name, "rpair")) {
        take_redesigned(1, 0, 0, 0, 0, 0, 0, 0, 0);
    } else if (!strcmp(name, "rseat22")) {
        take_redesigned(2, 2, 2, 2, 0, 2, opt_tables, 0, opt_split);
    } else if (!strcmp(name, "rhost22")) {
        take_redesigned(2, 2, 2, 2, 1, 1, opt_tables, 0, opt_split);
    } else if (!strcmp(name, "rseat72x16")) {
        take_redesigned(2, 7, 2, 16, 0, 2, opt_tables, 0, opt_split);
    } else if (!strcmp(name, "rhost72x16")) {
        take_redesigned(2, 7, 2, 16, 1, 1, opt_tables, 0, opt_split);
    } else if (!strcmp(name, "rhost212x16")) {
        take_redesigned(2, 2, 12, 16, 1, 1, opt_tables, 0, opt_split);
    } else if (!strcmp(name, "rhost212x17")) { /* WarCraft II, the host on its last port, 15 watching */
        take_redesigned(2, 2, 12, 17, 1, 1, opt_tables, 0, opt_split);
    } else if (!strcmp(name, "rhost101x25")) { /* Saturn Bomberman, the same */
        take_redesigned(2, 10, 1, 25, 1, 1, opt_tables, 0, opt_split);
    } else {
        return 0;
    }
    return 1;
}
/* SATURNET 0.7: modem.h:12, :24-31 (the queues, static there), red.h:167-168 (the tunnel's own), saturnet_07.ino:438-439
 * (the tasks' stacks). "both": the modem is also what an Aether disc's call comes through today. */
static void take_classic(int on)
{
    int failed = set_failed;

    drop(classic, &n_classic);
    if (on) {
        take(classic, &n_classic, "both: modem queues 2 x (4,096 + 8)", 2 * (4096 + 8), 0);
        take(classic, &n_classic, "both: modem answers 1,024 + frames 2 x 22 + pending 16", 1024 + 44 + 16, 0);
    }
    if (on == 1) {
        take(classic, &n_classic, "classic: tunnel packet 1,024 + history 5 x 72", 1024 + 360, 0);
        take(classic, &n_classic, "classic: call task's stack", 12288, 0);
        take(classic, &n_classic, "classic: ping task's stack", 4096, 0);
    }
    ESP_LOGI(TAG, "classic %d: %d piece(s) not had", on, set_failed - failed);
}
static int do_set(const char *name)
{
    heap_now(&set_before);
    set_failed = 0;
    if (!strcmp(name, "free")) {
        drop(game, &n_game);
        drop(tabs, &n_tabs);
        drop(lobby, &n_lobby);
        lobby_redesigned = 0;
    } else if (do_rset(name)) {
    } else if (!strcmp(name, "lobby")) {
        take_lobby(0);
    } else if (!strcmp(name, "lobby3")) {
        take_lobby(1);
    } else if (!strcmp(name, "pair")) {
        take_lobby(2);
    } else if (!strcmp(name, "seat72")) {
        take_game(7, 2, 7, 0, 1);
    } else if (!strcmp(name, "seat72go")) {
        take_game(7, 2, 7, 0, 2);
    } else if (!strcmp(name, "host72")) {
        take_game(7, 2, 7, 1, 1);
    } else if (!strcmp(name, "host212")) {
        take_game(2, 12, 2, 1, 1);
    } else if (!strcmp(name, "host72x16")) {
        take_game(7, 2, 16, 1, 1);
    } else if (!strcmp(name, "host212x16")) {
        take_game(2, 12, 16, 1, 1);
    } else {
        return 0;
    }
    strlcpy(set_name, name, sizeof(set_name));
    heap_now(&set_after);
    hist_put(name);
    ESP_LOGI(TAG, "set %s: %d piece(s) not had; heap %lu -> %lu, largest %lu -> %lu", set_name, set_failed,
             (unsigned long)set_before.free_now, (unsigned long)set_after.free_now, (unsigned long)set_before.largest,
             (unsigned long)set_after.largest);
    return 1;
}

/* ---------------------------------------------------------------- the secure request, in a task of its own */
static int give_wanted;
static void job_task(void *arg)
{
    int gave = give_wanted && n_tabs;
    uint8_t *buf;
    if (gave) {
        drop(tabs, &n_tabs);
    }
    buf = malloc(2048);
    aefw_req_t q = {"GET", url, NULL, AW_MEAS_CA, NULL, 0, 10000};
    aefw_resp_t r = {buf, 2048, 0, 0, 0};
    int res = buf ? aefw_https(fw, &q, &r) : AEFW_E_IO;
    const aefw_meas_t *m = aefw_meas(fw);

    (void)arg;
    ESP_LOGI(TAG, "secure request: result %d, status %d, %lu B in %lu ms; heap before %lu (largest %lu), lowest seen %lu "
             "(largest %lu, %lu samples), after %lu; stage %d, client error 0x%x, TLS library -0x%x, flags 0x%x, errno %d",
             res, (int)m->tls_status, (unsigned long)m->tls_len, (unsigned long)m->tls_ms,
             (unsigned long)m->tls_before.free_now, (unsigned long)m->tls_before.largest, (unsigned long)m->tls_low_free,
             (unsigned long)m->tls_low_largest, (unsigned long)m->tls_samples, (unsigned long)m->tls_after.free_now,
             tls_stage, (unsigned)tls_err, (unsigned)-tls_code, (unsigned)tls_flags, tls_sock_errno);
    free(buf);
    if (gave) {
        int failed = set_failed;

        take_tabs();
        give_not_had = set_failed - failed;
        set_failed = failed;
    }
    job_stack_left = (uint32_t)uxTaskGetStackHighWaterMark(NULL);
    job_runs = 0;
    vTaskDelete(NULL);
}

/* ---------------------------------------------------------------- every free byte taken for a while
 * Nothing is printed and nothing else allocated here while the heap is held: the question is what the OTHER tasks do
 * (lwIP, mDNS, WiFi, the web server) when their allocations fail. */
typedef struct oom_node { struct oom_node *next; } oom_node_t;
static void oom_task(void *arg)
{
    oom_node_t *head = NULL;
    uint32_t blocks = 0, took = 0;
    int64_t until;

    (void)arg;
    for (size_t want = 16384; want >= sizeof(oom_node_t); ) {
        oom_node_t *n = malloc(want);

        if (n) {
            n->next = head;
            head = n;
            blocks++;
            took += (uint32_t)want;
        } else {
            want /= 2;
        }
    }
    oom_low_free = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_8BIT);
    until = esp_timer_get_time() + (int64_t)oom_ms * 1000;
    while (esp_timer_get_time() < until) {
        oom_node_t *n = malloc(sizeof(oom_node_t)); /* what others gave back meanwhile is taken too */

        if (n) {
            n->next = head;
            head = n;
            blocks++;
            took += (uint32_t)sizeof(oom_node_t);
        } else {
            vTaskDelay(1);
        }
    }
    while (head) {
        oom_node_t *n = head->next;

        free(head);
        head = n;
    }
    oom_blocks = blocks;
    oom_took = took;
    oom_done++;
    ESP_LOGI(TAG, "oom: %lu ms with nothing free (%lu B in %lu blocks; %lu B were left that no block fits); alive",
             (unsigned long)oom_ms, (unsigned long)took, (unsigned long)blocks, (unsigned long)oom_low_free);
    oom_runs = 0;
    vTaskDelete(NULL);
}

/* ---------------------------------------------------------------- what a restart leaves behind */
#define LAST_MAGIC AW_REC_MAGIC
#define LAST_LOG AW_REC_LOG
#define LAST_BT AW_REC_BT
#define REC_ON AW_REC_ON
typedef aw_rec_t last_t; /* aw_rec.h: the record and its logic, host-tested (tests/test_rec.c) */
_Static_assert(N_TASKS == AW_REC_TASKS, "the record holds one stack mark a task named in TASKS");
static RTC_NOINIT_ATTR last_t last_now;
static RTC_NOINIT_ATTR last_t last_kept; /* the run before's, as found at start: no heap for it */
static RTC_NOINIT_ATTR uint32_t rec_switch; /* REC_ON: keep a record. Anything else (a power-up's noise too): off */
static int rec_armed;                       /* this run's own word for it, read in the crash */
static last_t *last_was;
static int last_from_store;
/* The first bytes of the kept memory as this start found them, before anything here wrote there: a trial image's
 * record begins at this address, and its reader image overwrites exactly these bytes with its own variables. */
#ifndef RTC_KEPT_AT /* the PC test puts a block of its own there */
#define RTC_KEPT_AT 0x50000200u
#endif
static uint8_t rtc_head[64];

void __real_esp_panic_handler(panic_info_t *info);
/* In the crash itself: no lock, nothing that waits, no heap, nothing printed; only kept memory is written. */
void IRAM_ATTR __wrap_esp_panic_handler(panic_info_t *info)
{
    if (aw_rec_crash_begin(&last_now, rec_armed, info->reason, (uint32_t)info->core, (uint32_t)(uintptr_t)info->addr)) {
        XtExcFrame *x = (XtExcFrame *)info->frame;
        uint32_t flags = 0;

        if (x) {
            esp_backtrace_frame_t f = {.pc = (uint32_t)x->pc, .sp = (uint32_t)x->a1, .next_pc = (uint32_t)x->a0, .exc_frame = x};
            int left = 100, room = aw_rec_crash_pc(&last_now, esp_cpu_process_stack_pc(f.pc));

            while (room && left-- > 0 && f.next_pc != 0) {
                if (!esp_backtrace_get_next_frame(&f)) {
                    flags |= 1u; /* the chain is damaged from here */
                    break;
                }
                room = aw_rec_crash_pc(&last_now, esp_cpu_process_stack_pc(f.pc));
            }
            if (!room) {
                flags |= 2u; /* it goes on */
            }
        }
        aw_rec_crash_end(&last_now, flags);
    }
    __real_esp_panic_handler(info);
}

static void last_init(void)
{
    int got = aw_rec_start(&last_now, &last_kept, rec_switch, (uint32_t)esp_reset_reason());

    rec_armed = rec_switch == REC_ON;
    last_was = got ? &last_kept : NULL;
    last_from_store = got == 2;
}

/* Once a second from main.c's loop. */
void aw_meas_tick(void)
{
    static char skip_probe[1];
    aefw_heap_t h;
    size_t have = 0;

    if (!fw || !rec_armed) {
        return;
    }
    heap_now(&h);
    last_now.uptime_ms = (uint32_t)(esp_timer_get_time() / 1000);
    last_now.heap_free = h.free_now;
    last_now.heap_largest = h.largest;
    last_now.heap_min = h.lowest;
    last_now.helper = helper_runs ? 1u : 0u;
    for (size_t i = 0; i < N_TASKS; i++) {
        last_now.stacks[i] = stack_of(TASKS[i]);
    }
    strlcpy(last_now.set, set_name, sizeof(last_now.set));
    for (size_t skip = 32768; skip > 0; skip /= 2) { /* how much the ring holds (32,768 at most), found by halving */
        if (aw_log_copy(skip_probe, 1, have + skip) == 1) {
            have += skip;
        }
    }
    aw_rec_log(&last_now, aw_log_copy, aw_log_copy(skip_probe, 1, 0) == 1 ? have + 1 : 0);
    last_now.marks++;
}

/* ---------------------------------------------------------------- the pages (aw_httpd.c guards and registers them) */
static int put_set(char *o, size_t cap, int n, const char *key, const piece_t *s, int count)
{
    uint32_t sum = 0;

    for (int i = 0; i < count; i++) {
        sum += s[i].want;
    }
    n += snprintf(o + n, cap - (size_t)n, ",\"%s_bytes\":%lu", key, (unsigned long)sum);
    n += snprintf(o + n, cap - (size_t)n, ",\"%s\":[", key);
    for (int i = 0; i < count && (size_t)n < cap - 96; i++) {
        n += snprintf(o + n, cap - (size_t)n, "%s{\"what\":\"%s\",\"bytes\":%lu,\"had\":%s%s}", i ? "," : "", s[i].name,
                      (unsigned long)s[i].want, s[i].p ? "true" : "false", s[i].est ? ",\"estimate\":true" : "");
    }
    n += snprintf(o + n, cap - (size_t)n, "]");
    return n;
}

esp_err_t aw_meas_get(httpd_req_t *req)
{
    const size_t cap = 8192;
    char *o = malloc(cap);
    aefw_heap_t h;
    const aefw_meas_t *m;
    int n;

    httpd_resp_set_type(req, "application/json");
    if (!o || !fw) {
        free(o);
        return httpd_resp_sendstr(req, "{\"ready\":false}\n");
    }
    heap_now(&h); /* taken while this page's own 8,192 B are held */
    m = aefw_meas(fw);
    n = snprintf(o, cap,
                 "{\"ready\":true,\"heap_total\":%lu,\"heap_free\":%lu,\"heap_largest\":%lu,\"heap_min\":%lu,"
                 "\"heap_default_free\":%lu,\"heap_internal_free\":%lu,\"heap_32bit_free\":%lu,\"page_holds\":%u,"
                 "\"reset_reason\":%d,\"uptime_ms\":%lu,\"helper\":%d,\"steps\":%lu,\"late\":%lu,\"late_worst_us\":%lu,"
                 "\"rx\":%lu,\"rx_max\":%lu,\"helper_stack_left\":%lu,"
                 "\"set\":\"%s\",\"set_not_had\":%d,\"set_before_free\":%lu,\"set_before_largest\":%lu,"
                 "\"set_after_free\":%lu,\"set_after_largest\":%lu,"
                 "\"tls_done\":%lu,\"tls_result\":%d,\"tls_status\":%d,\"tls_ms\":%lu,\"tls_len\":%lu,"
                 "\"tls_before_free\":%lu,\"tls_before_largest\":%lu,\"tls_low_free\":%lu,\"tls_low_largest\":%lu,"
                 "\"tls_samples\":%lu,\"tls_after_free\":%lu,\"tls_client_error\":%d,\"tls_library_error\":%d,"
                 "\"tls_flags\":%d,\"tls_errno\":%d,\"tls_stage\":%d,\"own_cost\":%ld,\"job\":%d,\"job_stack_size\":%d,\"job_stack_left\":%lu,"
                 "\"sizeof\":{\"p2_core_t\":%u,\"p2_links_t\":%u,\"p2_rooms_t\":%u,\"p2_ls_t\":%u,\"p2_game_t\":%u,"
                 "\"p2_gl_game_t\":%u,\"ael_con_t\":%u,\"p2_relay_t\":%u},\"stacks\":{",
                 (unsigned long)h.total, (unsigned long)h.free_now, (unsigned long)h.largest, (unsigned long)h.lowest,
                 (unsigned long)heap_caps_get_free_size(MALLOC_CAP_DEFAULT),
                 (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned long)heap_caps_get_free_size(MALLOC_CAP_32BIT), (unsigned)cap, (int)esp_reset_reason(),
                 (unsigned long)(esp_timer_get_time() / 1000), helper_runs ? 1 : 0, (unsigned long)m->steps,
                 (unsigned long)m->late, (unsigned long)m->late_worst_us, (unsigned long)m->rx, (unsigned long)m->rx_max,
                 (unsigned long)m->stack_left, set_name, set_failed, (unsigned long)set_before.free_now,
                 (unsigned long)set_before.largest, (unsigned long)set_after.free_now, (unsigned long)set_after.largest,
                 (unsigned long)m->tls_done, (int)m->tls_result, (int)m->tls_status, (unsigned long)m->tls_ms,
                 (unsigned long)m->tls_len, (unsigned long)m->tls_before.free_now, (unsigned long)m->tls_before.largest,
                 (unsigned long)m->tls_low_free, (unsigned long)m->tls_low_largest, (unsigned long)m->tls_samples,
                 (unsigned long)m->tls_after.free_now, tls_err, tls_code, tls_flags, tls_sock_errno, tls_stage,
                 (long)own_before.free_now - (long)own_after.free_now, job_runs ? 1 : 0,
                 JOB_STACK, (unsigned long)job_stack_left, (unsigned)sizeof(p2_core_t), (unsigned)sizeof(p2_links_t),
                 (unsigned)sizeof(p2_rooms_t), (unsigned)sizeof(p2_ls_t), (unsigned)sizeof(p2_game_t),
                 (unsigned)sizeof(p2_gl_game_t), (unsigned)sizeof(ael_con_t), (unsigned)sizeof(p2_relay_t));
    for (size_t i = 0; i < N_TASKS && n > 0 && (size_t)n < cap - 48; i++) {
        n += snprintf(o + n, cap - (size_t)n, "%s\"%s\":%ld", i ? "," : "", TASKS[i], (long)stack_of(TASKS[i]));
    }
    if (n > 0 && (size_t)n < cap - 2) {
        o[n++] = '}';
    }
    if (n > 0 && (size_t)n < cap - 200) {
        n = put_set(o, cap, n, "lobby", lobby, n_lobby);
    }
    if (n > 0 && (size_t)n < cap - 200) {
        n = put_set(o, cap, n, "tables", tabs, n_tabs);
    }
    if (n > 0 && (size_t)n < cap - 320) {
        n += snprintf(o + n, cap - (size_t)n,
                      ",\"redesigned\":%d,\"titles\":%d,\"joined_library\":%d,\"tick_hz\":%d,\"cycles\":%d,"
                      "\"cycles_not_had\":%d,\"cycle_min_largest\":%lu,\"give_not_had\":%d,\"oom\":%d,\"oom_done\":%lu,"
                      "\"oom_ms\":%lu,\"oom_took\":%lu,\"oom_blocks\":%lu,\"oom_left\":%lu,\"record\":%d",
                      lobby_redesigned, tabs_titles, JOINED, (int)configTICK_RATE_HZ, cycles_done, cycles_not_had,
                      (unsigned long)cycle_min_largest, give_not_had, oom_runs ? 1 : 0, (unsigned long)oom_done,
                      (unsigned long)oom_ms, (unsigned long)oom_took, (unsigned long)oom_blocks,
                      (unsigned long)oom_low_free, rec_armed + (rec_switch == REC_ON ? 2 : 0));
    }
    if (n > 0 && (size_t)n < cap - 200) {
        n = put_set(o, cap, n, "game", game, n_game);
    }
    if (n > 0 && (size_t)n < cap - 200) {
        n = put_set(o, cap, n, "classic", classic, n_classic);
    }
    if (n > 0 && (size_t)n < cap - 16) {
        n += snprintf(o + n, cap - (size_t)n, ",\"history\":[");
        for (int i = n_hist > HIST ? n_hist - HIST : 0; i < n_hist && (size_t)n < cap - 120; i++) {
            int at = i % HIST;

            n += snprintf(o + n, cap - (size_t)n, "%s[\"%s\",%u,%u,%u,%u,%lu,%lu,%lu,%lu]", i > (n_hist > HIST ? n_hist - HIST : 0) ? "," : "",
                          hist[at].name, (unsigned)hist[at].titles_div2 * 2u, (unsigned)hist[at].opts, (unsigned)hist[at].not_had,
                          (unsigned)hist[at].mask, (unsigned long)hist[at].bytes, (unsigned long)hist[at].before,
                          (unsigned long)hist[at].after, (unsigned long)hist[at].largest);
        }
        n += snprintf(o + n, cap - (size_t)n, "]");
    }
    if (n > 0 && (size_t)n < cap - 3) {
        o[n++] = '}';
        o[n++] = '\n';
    }
    if (n > 0 && (size_t)n < cap) {
        httpd_resp_send(req, o, n);
    } else {
        httpd_resp_sendstr(req, "{\"ready\":false,\"msg\":\"the report did not fit\"}\n");
    }
    free(o);
    return ESP_OK;
}

/* ---- the heap looked at block by block (meas3): what stands in the middle of the largest region.
 * GET /api/meas/walk[?big=<bytes>]: text. Per heap region one line "H start end first_big last_big" (the first and
 * the last free block of <big> bytes or more; 16,384 when not given: a smaller figure lists the many small
 * blocks of the network between two small holes, and the table is filled with the blocks in use first), then "F addr size" for every free block of 256 B or more and "U addr size"
 * for every block in use that lies between a region's first and last big free block: with nothing held these
 * are the pieces that split the region. With heap tracing in the image (TRACE=1) and a trace taken (do?trace=1,
 * the thing to look at, do?trace=0): "T addr size caller ..." for every block allocated meanwhile and not freed.
 * The walk's callback runs with the heap locked: it only fills a fixed table (1,600 B of static memory). */
#define WALK_MAX 200
#define WALK_BIG 16384u
static struct { uint32_t ptr, size; } walk_rows[WALK_MAX];
static struct { uint32_t start, end, lo, hi; } walk_heaps[8];
static int walk_nh, walk_n, walk_over, walk_pass;
static uint32_t walk_big;

static bool walk_cb(walker_heap_into_t hi, walker_block_info_t b, void *u)
{
    int k;

    (void)u;
    for (k = 0; k < walk_nh && walk_heaps[k].start != (uint32_t)hi.start; k++) { }
    if (k == walk_nh) {
        if (walk_nh == 8) {
            return false;
        }
        walk_heaps[k].start = (uint32_t)hi.start; walk_heaps[k].end = (uint32_t)hi.end; walk_heaps[k].lo = walk_heaps[k].hi = 0;
        walk_nh++;
    }
    if (walk_pass == 0) {
        if (!b.used && b.size >= walk_big) {
            if (!walk_heaps[k].lo) {
                walk_heaps[k].lo = (uint32_t)(uintptr_t)b.ptr;
            }
            walk_heaps[k].hi = (uint32_t)(uintptr_t)b.ptr;
        }
        return true;
    }
    if (walk_pass == 2 ? (!b.used && b.size >= 256u)
                       : (b.used && walk_heaps[k].lo && (uint32_t)(uintptr_t)b.ptr > walk_heaps[k].lo && (uint32_t)(uintptr_t)b.ptr < walk_heaps[k].hi)) {
        if (walk_n < WALK_MAX) {
            walk_rows[walk_n].ptr = (uint32_t)(uintptr_t)b.ptr;
            walk_rows[walk_n].size = ((uint32_t)b.size & 0x7fffffffu) | (b.used ? 0x80000000u : 0u);
            walk_n++;
        } else {
            walk_over++;
        }
    }
    return true;
}

#if CONFIG_HEAP_TRACING_STANDALONE
#include "esp_heap_trace.h"
#define TRACE_N 250             /* 64 B a record at five callers: 16,000 B of static memory in this variant only */
static heap_trace_record_t trace_recs[TRACE_N];
static int trace_state;         /* 0 never, 1 running, 2 stopped */
#endif

esp_err_t aw_meas_walk(httpd_req_t *req)
{
    char line[200], q[40], v[16];
    int n;

    walk_big = WALK_BIG;
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK && httpd_query_key_value(q, "big", v, sizeof(v)) == ESP_OK && atoi(v) >= 256) {
        walk_big = (uint32_t)atoi(v);
    }
    walk_nh = walk_n = walk_over = 0;
    for (walk_pass = 0; walk_pass < 3; walk_pass++) {  /* the bounds; the blocks in use between them; the free ones */
        heap_caps_walk(MALLOC_CAP_8BIT, walk_cb, NULL);
    }
    for (int i = 1; i < walk_n; i++) {                  /* by address */
        uint32_t p = walk_rows[i].ptr, z = walk_rows[i].size;
        int j = i;

        for (; j > 0 && walk_rows[j - 1].ptr > p; j--) {
            walk_rows[j] = walk_rows[j - 1];
        }
        walk_rows[j].ptr = p; walk_rows[j].size = z;
    }
    httpd_resp_set_type(req, "text/plain");
    n = snprintf(line, sizeof(line), "walk: %d heaps, %d rows, %d rows more than the table; big %lu; free %lu, largest %lu\n", walk_nh, walk_n, walk_over, (unsigned long)walk_big,
                 (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT), (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    httpd_resp_send_chunk(req, line, n);
    for (int k = 0; k < walk_nh; k++) {
        n = snprintf(line, sizeof(line), "H 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n", (unsigned long)walk_heaps[k].start, (unsigned long)walk_heaps[k].end,
                     (unsigned long)walk_heaps[k].lo, (unsigned long)walk_heaps[k].hi);
        httpd_resp_send_chunk(req, line, n);
    }
    for (int k = 0; k < walk_n; k++) {
        n = snprintf(line, sizeof(line), "%c 0x%08lx %lu\n", (walk_rows[k].size & 0x80000000u) ? 'U' : 'F', (unsigned long)walk_rows[k].ptr,
                     (unsigned long)(walk_rows[k].size & 0x7fffffffu));
        httpd_resp_send_chunk(req, line, n);
    }
#if CONFIG_HEAP_TRACING_STANDALONE
    if (trace_state == 2) {
        size_t c = heap_trace_get_count();
        heap_trace_summary_t sum;

        memset(&sum, 0, sizeof(sum));
        (void)heap_trace_summary(&sum);
        n = snprintf(line, sizeof(line), "trace: %u still allocated of %u allocations and %u frees seen; table %u, most used %u, overflowed %u\n",
                     (unsigned)c, (unsigned)sum.total_allocations, (unsigned)sum.total_frees, (unsigned)sum.capacity,
                     (unsigned)sum.high_water_mark, (unsigned)sum.has_overflowed);
        httpd_resp_send_chunk(req, line, n);
        for (size_t i = 0; i < c; i++) {
            heap_trace_record_t r;

            if (heap_trace_get(i, &r) != ESP_OK || !r.address) {
                continue;
            }
            n = snprintf(line, sizeof(line), "T 0x%08lx %lu", (unsigned long)(uintptr_t)r.address, (unsigned long)r.size);
            for (int d = 0; d < CONFIG_HEAP_TRACING_STACK_DEPTH && r.alloced_by[d] && n < (int)sizeof(line) - 14; d++) {
                n += snprintf(line + n, sizeof(line) - (size_t)n, " 0x%08lx", (unsigned long)(uintptr_t)r.alloced_by[d]);
            }
            line[n++] = '\n';
            httpd_resp_send_chunk(req, line, n);
        }
    } else {
        n = snprintf(line, sizeof(line), "trace: %s\n", trace_state ? "still running (do?trace=0 first)" : "none taken");
        httpd_resp_send_chunk(req, line, n);
    }
#else
    httpd_resp_send_chunk(req, "trace: not in this image\n", 25);
#endif
    return httpd_resp_send_chunk(req, NULL, 0);
}

/* ---- the other slot read back (the way back): GET /api/meas/slot sends every byte of the update slot that is
 * NOT running, as it lies in the flash (1,966,080 B). Right after this image was installed that slot still holds
 * the firmware that ran before, so a PC can keep it: tools/slot_image.py cuts the image out of the dump and
 * checks its checksum and its own SHA-256. Nothing is written. The first upload made from this image
 * overwrites that slot: read it before. */
esp_err_t aw_meas_slot(httpd_req_t *req)
{
    const esp_partition_t *other = esp_ota_get_next_update_partition(NULL);
    char *buf;
    uint32_t off = 0;
    esp_err_t e = ESP_OK;

    if (!other || !(buf = malloc(2048))) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"no other slot, or no memory for the read\"}\n");
    }
    httpd_resp_set_type(req, "application/octet-stream");
    while (off < other->size && e == ESP_OK) {
        uint32_t n = other->size - off < 2048u ? other->size - off : 2048u;

        e = esp_partition_read(other, off, buf, n);
        if (e == ESP_OK) {
            e = httpd_resp_send_chunk(req, buf, (ssize_t)n);
        }
        off += n;
    }
    free(buf);
    if (e != ESP_OK) {
        return ESP_FAIL;                /* the connection is closed: the PC sees a short body, never a wrong one */
    }
    return httpd_resp_send_chunk(req, NULL, 0);
}

esp_err_t aw_meas_do(httpd_req_t *req)
{
    char q[300] = "", v[200] = "", msg[240];
    int ok = 1, started = 0;

    httpd_resp_set_type(req, "application/json");
    if (!fw) {
        return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"not ready\"}\n");
    }
    httpd_req_get_url_query_str(req, q, sizeof(q));
    if (httpd_query_key_value(q, "helper", v, sizeof(v)) == ESP_OK) {
        if (v[0] == '1') {
            ok = helper_on();
        } else {
            helper_off();
        }
    }
    if (httpd_query_key_value(q, "classic", v, sizeof(v)) == ESP_OK) {
        set_failed = 0;
        take_classic(v[0] == '1' ? 1 : v[0] == '2' ? 2 : 0);
        ok = !set_failed && ok;
    }
    opt_tables = !(httpd_query_key_value(q, "tables", v, sizeof(v)) == ESP_OK && v[0] == '0');
    if (httpd_query_key_value(q, "titles", v, sizeof(v)) == ESP_OK && atoi(v) >= 1 && atoi(v) <= 278) {
        opt_titles = atoi(v);
    }
    opt_g = httpd_query_key_value(q, "g", v, sizeof(v)) == ESP_OK && v[0] == '1';
    opt_split = httpd_query_key_value(q, "split", v, sizeof(v)) == ESP_OK && v[0] == '1';
    if (httpd_query_key_value(q, "rec", v, sizeof(v)) == ESP_OK) {
        rec_switch = v[0] == '1' ? REC_ON : 0; /* taken up at the next start: this run writes nothing more there */
        if (v[0] != '1') {
            rec_armed = 0;
        }
    }
    if (httpd_query_key_value(q, "set", v, sizeof(v)) == ESP_OK) {
        char c[8] = "";
        int cyc = httpd_query_key_value(q, "cycle", c, sizeof(c)) == ESP_OK ? atoi(c) : 0;

        cycles_done = cycles_not_had = 0;
        cycle_min_largest = 0;
        for (int i = 0; i < cyc && i < 50 && v[0] == 'r'; i++) { /* the game, then the lobby again, over and over */
            if (!do_set(v)) {
                break;
            }
            cycles_not_had += set_failed;
            if (!cycle_min_largest || set_after.largest < cycle_min_largest) {
                cycle_min_largest = set_after.largest;
            }
            do_set("rlobby");
            cycles_not_had += set_failed;
            cycles_done++;
        }
        ok = do_set(v) && ok;
    }
#if CONFIG_AW_MM_KEEP
    /* game=0|1 [fresh=MS]: the layer's game flag raised by hand, so that the matchmaker's kept connection can be
     * read carrying questions "in a game" before a room's game exists in an image; fresh: aefw_keep_set's time */
    if (fw != NULL && httpd_query_key_value(q, "game", v, sizeof(v)) == ESP_OK) {
        (void)aefw_game(fw, v[0] == '1');
    }
    if (fw != NULL && httpd_query_key_value(q, "fresh", v, sizeof(v)) == ESP_OK) {
        aefw_keep_set(fw, (uint32_t)atoi(v), AEFW_KEEP_REMAKE_BYTES, AEFW_KEEP_REMAKE_BLOCK);
    }
#endif
    /* take=<bytes>,<bytes>,...: up to six pieces taken in that order on top of whatever is held (the order a
     * shell would take a block and its saves in); what was taken by the take before is given back first.
     * take=0: only that. The answer says, piece by piece, whether it was had and the heap after it. */
    if (httpd_query_key_value(q, "take", v, sizeof(v)) == ESP_OK) {
        static void *tk[6];
        char o[560];
        int n, k = 0;
        const char *p = v;

        for (int i = 0; i < 6; i++) {
            free(tk[i]);
            tk[i] = NULL;
        }
        n = snprintf(o, sizeof(o), "{\"ok\":true,\"before_free\":%lu,\"before_largest\":%lu,\"take\":[",
                     (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT), (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        while (k < 6 && *p) {
            unsigned long want = strtoul(p, NULL, 10);

            if (want) {
                tk[k] = heap_caps_malloc(want, MALLOC_CAP_8BIT);
                n += snprintf(o + n, sizeof(o) - (size_t)n, "%s{\"bytes\":%lu,\"had\":%d,\"free\":%lu,\"largest\":%lu}", k ? "," : "", want,
                              tk[k] ? 1 : 0, (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                              (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
                k++;
            }
            while (*p && *p != ',') {
                p++;
            }
            if (*p == ',') {
                p++;
            }
        }
        snprintf(o + n, sizeof(o) - (size_t)n, "]}\n");
        return httpd_resp_sendstr(req, o);
    }
#if CONFIG_HEAP_TRACING_STANDALONE
    /* trace=1: from here every allocation that is not freed again is kept (who asked for it); trace=0: stop.
     * /api/meas/walk shows them. */
    if (httpd_query_key_value(q, "trace", v, sizeof(v)) == ESP_OK) {
        if (v[0] == '1') {
            if (trace_state == 1) {
                (void)heap_trace_stop();
            }
            ok = heap_trace_init_standalone(trace_recs, TRACE_N) == ESP_OK && heap_trace_start(HEAP_TRACE_LEAKS) == ESP_OK && ok;
            trace_state = ok ? 1 : 0;
        } else if (trace_state == 1) {
            (void)heap_trace_stop();
            trace_state = 2;
        }
    }
#endif
    if (httpd_query_key_value(q, "oom", v, sizeof(v)) == ESP_OK) {
        int ms = atoi(v);

        if (oom_runs || ms < 100 || ms > 10000) {
            ok = 0;
        } else {
            oom_ms = (uint32_t)ms;
            oom_runs = 1;
            if (xTaskCreatePinnedToCore(oom_task, "awm_oom", 3072, NULL, 1, NULL, 0) != pdPASS) {
                oom_runs = 0;
                ok = 0;
            }
        }
    }
    if (httpd_query_key_value(q, "keep", v, sizeof(v)) == ESP_OK && v[0] == '1') {
        aw_ota_confirm();
    }
    if (httpd_query_key_value(q, "back", v, sizeof(v)) == ESP_OK && v[0] == '1') {
        const esp_partition_t *other = esp_ota_get_next_update_partition(NULL);

        if (!other || esp_ota_set_boot_partition(other) != ESP_OK) { /* refused when no whole firmware is there */
            return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"the other slot holds no firmware\"}\n");
        }
        httpd_resp_sendstr(req, "{\"ok\":true,\"msg\":\"Starting the other slot's firmware.\"}\n");
        vTaskDelay(pdMS_TO_TICKS(1000));
        esp_restart();
    }
    if (httpd_query_key_value(q, "crash", v, sizeof(v)) == ESP_OK && v[0] == '1') {
        httpd_resp_sendstr(req, "{\"ok\":true,\"msg\":\"Crashing on purpose in 1 s.\"}\n");
        vTaskDelay(pdMS_TO_TICKS(1000));
        abort();
    }
    if (httpd_query_key_value(q, "tls", v, sizeof(v)) == ESP_OK && v[0] == '1') {
        if (job_runs) {
            httpd_resp_set_status(req, "409 Conflict");
            return httpd_resp_sendstr(req, "{\"ok\":false,\"msg\":\"a request is still running\"}\n");
        }
        give_wanted = httpd_query_key_value(q, "give", v, sizeof(v)) == ESP_OK && v[0] == '1';
        give_not_had = 0;
        strlcpy(url, httpd_query_key_value(q, "url", v, sizeof(v)) == ESP_OK && !strncmp(v, "https://", 8) ? v : AW_MEAS_URL,
                sizeof(url));
        job_runs = 1;
        if (xTaskCreatePinnedToCore(job_task, "awm_job", JOB_STACK, NULL, 1, NULL, 0) != pdPASS) {
            job_runs = 0;
            ok = 0;
        } else {
            started = 1;
        }
    }
    snprintf(msg, sizeof(msg),
             "{\"ok\":%s,\"helper\":%d,\"set\":\"%s\",\"set_not_had\":%d,\"free\":%lu,\"largest\":%lu,\"cycles\":%d,"
             "\"cycles_not_had\":%d,\"job\":%d,\"oom\":%d}\n",
             ok ? "true" : "false", helper_runs ? 1 : 0, set_name, set_failed, (unsigned long)set_after.free_now,
             (unsigned long)set_after.largest, cycles_done, cycles_not_had, started, oom_runs ? 1 : 0);
    return httpd_resp_sendstr(req, msg);
}

esp_err_t aw_meas_last(httpd_req_t *req)
{
    const size_t cap = 1800;
    char *o = malloc(cap);
    int n;

    httpd_resp_set_type(req, "application/json");
    if (!o) {
        return httpd_resp_sendstr(req, "{\"ready\":false}\n");
    }
    n = snprintf(o, cap, "{\"ready\":true,\"reset_reason\":%d,\"kept_memory_head_at_start\":\"", (int)esp_reset_reason());
    for (size_t i = 0; i < sizeof(rtc_head); i++) {
        n += snprintf(o + n, cap - (size_t)n, "%02x", rtc_head[i]);
    }
    n += snprintf(o + n, cap - (size_t)n, "\",\"have\":%s", last_was ? "true" : "false");
    if (last_was) {
        const last_t *l = last_was;

        n += snprintf(o + n, cap - (size_t)n,
                      ",\"from\":\"%s\",\"found_at_reset_reason\":%lu,\"marks\":%lu,\"uptime_ms\":%lu,\"heap_free\":%lu,"
                      "\"heap_largest\":%lu,\"heap_min\":%lu,\"helper\":%lu,\"set\":\"%s\",\"crashed\":%lu,\"core\":%lu,"
                      "\"pc\":\"0x%08lx\",\"backtrace_flags\":%lu,\"why\":\"",
                      last_from_store ? "an earlier start" : "memory", (unsigned long)l->reset_reason, (unsigned long)l->marks,
                      (unsigned long)l->uptime_ms, (unsigned long)l->heap_free, (unsigned long)l->heap_largest,
                      (unsigned long)l->heap_min, (unsigned long)l->helper, l->set, (unsigned long)l->crashed,
                      (unsigned long)l->core, (unsigned long)l->pc, (unsigned long)l->bt_flags);
        for (const char *w = l->why; *w && (size_t)n < cap - 8; w++) {
            o[n++] = (*w >= 0x20 && *w < 0x7f && *w != '"' && *w != '\\') ? *w : '?';
        }
        n += snprintf(o + n, cap - (size_t)n, "\",\"backtrace\":[");
        for (uint32_t i = 0; i < l->bt_len && (size_t)n < cap - 40; i++) {
            n += snprintf(o + n, cap - (size_t)n, "%s\"0x%08lx\"", i ? "," : "", (unsigned long)l->bt[i]);
        }
        n += snprintf(o + n, cap - (size_t)n, "],\"log_bytes\":%lu,\"stacks\":{", (unsigned long)l->log_len);
        for (size_t i = 0; i < N_TASKS && (size_t)n < cap - 40; i++) {
            n += snprintf(o + n, cap - (size_t)n, "%s\"%s\":%ld", i ? "," : "", TASKS[i], (long)l->stacks[i]);
        }
        if ((size_t)n < cap - 2) {
            o[n++] = '}';
        }
    }
    if (n > 0 && (size_t)n < cap - 3) {
        o[n++] = '}';
        o[n++] = '\n';
    }
    httpd_resp_send(req, o, n);
    free(o);
    return ESP_OK;
}

esp_err_t aw_meas_lastlog(httpd_req_t *req)
{
    char q[32] = "", v[4] = "";

    httpd_req_get_url_query_str(req, q, sizeof(q));
    if (httpd_query_key_value(q, "raw", v, sizeof(v)) == ESP_OK && v[0] == '1') { /* a trial image's record, untouched */
        httpd_resp_set_type(req, "application/octet-stream");
        return httpd_resp_send(req, (const char *)RTC_KEPT_AT, 0x8f8);
    }
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    return last_was && last_was->log_len ? httpd_resp_send(req, last_was->log, (ssize_t)last_was->log_len)
                                         : httpd_resp_sendstr(req, "");
}

/* For /api/diag: fields put after the ones it has; returns the bytes written. */
int aw_meas_diag(char *o, size_t cap)
{
    aefw_heap_t h;
    int n;

    heap_now(&h);
    n = snprintf(o, cap, ",\"heap_8bit_total\":%lu,\"heap_8bit_free\":%lu,\"heap_largest\":%lu,\"heap_8bit_min\":%lu,"
                 "\"heap_internal_free\":%lu,\"meas_own_cost\":%ld,\"stacks\":{",
                 (unsigned long)h.total, (unsigned long)h.free_now, (unsigned long)h.largest, (unsigned long)h.lowest,
                 (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (long)own_before.free_now - (long)own_after.free_now);
    for (size_t i = 0; i < N_TASKS && n > 0 && (size_t)n < cap - 40; i++) {
        n += snprintf(o + n, cap - (size_t)n, "%s\"%s\":%ld", i ? "," : "", TASKS[i], (long)stack_of(TASKS[i]));
    }
    if (n > 0 && (size_t)n < cap - 2) {
        o[n++] = '}';
        o[n] = 0;
    }
    return n > 0 && (size_t)n < cap ? n : 0;
}

#endif

void aw_meas_start(void)
{
#if CONFIG_AW_MM_KEEP
    aefw_port_t p = {NULL, port_send, port_recv, port_now, port_random, port_https, port_nv_get, port_nv_set,
                     port_heap, port_stack, NULL, port_log, port_keep_ask, port_keep_drop};
#else
    aefw_port_t p = {NULL, port_send, port_recv, port_now, port_random, port_https, port_nv_get, port_nv_set,
                     port_heap, port_stack, NULL, port_log};
#endif

    heap_now(&own_before);
#if CONFIG_AW_MEAS_PAGES
    memcpy(rtc_head, (const void *)RTC_KEPT_AT, sizeof(rtc_head));
    last_init();
#endif
    fw = aefw_new(&p);
    heap_now(&own_after); /* what this file holds from now on: the shell (the record takes no heap) */
#if CONFIG_AW_MEAS_PAGES
    ESP_LOGI(TAG, "measuring image: %s; the run before: %s; own cost %ld B", fw ? "ready" : "NO MEMORY for the shell",
             last_was ? (last_was->crashed ? "left a crash record" : "left a record") : "no record",
             (long)own_before.free_now - (long)own_after.free_now);
#else
    ESP_LOGI(TAG, "the helper's platform layer: %s, %ld B", fw ? "ready" : "NO MEMORY", (long)own_before.free_now - (long)own_after.free_now);
#endif
}
