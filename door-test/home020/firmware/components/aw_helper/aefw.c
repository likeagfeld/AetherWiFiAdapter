/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the platform layer (see aefw.h). Portable C, no static data. */
#include "aefw.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "p2_crypto.h"   /* the portable power's interface; the routine itself is linked only once p2_crypto.c exists */

#pragma weak p2_pow_begin
#pragma weak p2_pow_step
#pragma weak p2_pow_result

#define AEFW_SAMPLE_US 10000u    /* while a secure request runs the helper task reads the heap this often */
#define AEFW_STACK_EVERY 64u     /* turns between two readings of the helper task's stack */
#define AEFW_NV_VERSION 1

struct aefw {
    aefw_port_t port;
    aefw_meas_t m;
    aefw_dgram_fn on_dgram;
    void *user;
    uint64_t last_step_us, last_sample_us;
    volatile int game, tls_active, call;
    int stepped;
#ifdef AEFW_KEEP
    aefw_keep_t k;                   /* k.alive: a connection stands; touched only by whoever holds tls_active */
    uint64_t keep_used_us;
    uint32_t keep_fresh_ms, keep_remake_bytes, keep_remake_block;
    char keep_host[AEFW_KEEP_HOST];
#endif
    uint8_t rx[AEFW_RX_BYTES + 1];   /* one more than is taken: a datagram that fills it was longer */
};

aefw_t *aefw_new(const aefw_port_t *port)
{
    aefw_t *fw;
    if (!port || !port->udp_send || !port->udp_recv || !port->now_us || !port->random || !port->https ||
        !port->nv_get || !port->nv_set || !port->heap)
        return NULL;
    fw = (aefw_t *)calloc(1, sizeof *fw);
    if (!fw) return NULL;
    fw->port = *port;
    fw->m.pow_soft_g_us = fw->m.pow_soft_us = fw->m.pow_hw_g_us = fw->m.pow_hw_us = fw->m.pow_agree = -1;
#ifdef AEFW_KEEP
    fw->keep_fresh_ms = AEFW_KEEP_FRESH_MS;
    fw->keep_remake_bytes = AEFW_KEEP_REMAKE_BYTES;
    fw->keep_remake_block = AEFW_KEEP_REMAKE_BLOCK;
#endif
    return fw;
}

#ifdef AEFW_KEEP
void aefw_free(aefw_t *fw)
{
    if (fw && fw->k.alive && fw->port.keep_drop) fw->port.keep_drop(fw->port.ctx);
    free(fw);
}
#else
void aefw_free(aefw_t *fw) { free(fw); }
#endif

static void say(aefw_t *fw, const char *line) { if (fw->port.log) fw->port.log(fw->port.ctx, line); }

/* ---------------------------------------------------------------- datagrams, clock, random */
int aefw_udp_send(aefw_t *fw, uint32_t ip, uint16_t port, const uint8_t *d, size_t n)
{
    int r = fw->port.udp_send(fw->port.ctx, ip, port, d, n);
    if (r == 0) fw->m.tx++; else fw->m.tx_fail++;
    return r;
}
void aefw_on_dgram(aefw_t *fw, aefw_dgram_fn fn, void *user) { fw->on_dgram = fn; fw->user = user; }
uint64_t aefw_now_ms(aefw_t *fw) { return fw->port.now_us(fw->port.ctx) / 1000u; }
void aefw_random(aefw_t *fw, uint8_t *out, size_t n) { fw->port.random(fw->port.ctx, out, n); }

/* ---------------------------------------------------------------- rule 1: no secure request while a game runs.
 * The request's task raises tls_active and THEN reads game; the game's task raises game and THEN reads tls_active
 * (aefw_game): whichever order the two run in, at least one of them sees the other. */
int aefw_https(aefw_t *fw, const aefw_req_t *req, aefw_resp_t *resp)
{
    uint64_t t0;
    int r;
    if (!req || !resp || !req->url || !req->method || !resp->buf ||
        (strcmp(req->method, "GET") && strcmp(req->method, "POST")))
        return AEFW_E_ARG;
    if (__atomic_exchange_n(&fw->tls_active, 1, __ATOMIC_SEQ_CST)) return AEFW_E_BUSY;
    if (__atomic_load_n(&fw->game, __ATOMIC_SEQ_CST)) {
        __atomic_store_n(&fw->tls_active, 0, __ATOMIC_SEQ_CST);
        fw->m.tls_refused++;
        return AEFW_E_GAME;
    }
    fw->port.heap(fw->port.ctx, &fw->m.tls_before);
    fw->m.tls_low_free = fw->m.tls_before.free_now;
    fw->m.tls_low_largest = fw->m.tls_before.largest;
    fw->m.tls_samples = 0;
    fw->last_sample_us = 0;
    resp->len = 0; resp->status = 0; resp->truncated = 0;
    t0 = fw->port.now_us(fw->port.ctx);
    r = fw->port.https(fw->port.ctx, req, resp);            /* the only call of the port's https in the tree */
    fw->m.tls_ms = (uint32_t)((fw->port.now_us(fw->port.ctx) - t0) / 1000u);
    fw->port.heap(fw->port.ctx, &fw->m.tls_after);
    fw->m.tls_result = r;
    fw->m.tls_status = r == AEFW_OK ? resp->status : 0;
    fw->m.tls_len = r == AEFW_OK ? (uint32_t)resp->len : 0;
    fw->m.tls_done++;
    __atomic_store_n(&fw->tls_active, 0, __ATOMIC_SEQ_CST);
    return r;
}

#ifdef AEFW_KEEP
/* ---------------------------------------------------------------- the matchmaker's connection, kept (aefw.h).
 * k.alive, keep_host and keep_used_us change only between the raising and the lowering of tls_active, so the one
 * request at a time that flag allows is also the one user of the connection. */
static int keep_host(const char *url, char out[AEFW_KEEP_HOST])     /* "scheme://name[:port]"; 0: none, or too long */
{
    const char *p = strstr(url, "://");
    size_t n;
    if (!p || p == url) return 0;
    for (p += 3; *p && *p != '/' && *p != '?' && *p != '#'; p++) {}
    n = (size_t)(p - url);
    if (n >= AEFW_KEEP_HOST) return 0;
    memcpy(out, url, n); out[n] = 0;
    return 1;
}

static int keep_refuse(aefw_t *fw, uint32_t *count)
{
    (*count)++;
    fw->m.tls_refused++;
    __atomic_store_n(&fw->tls_active, 0, __ATOMIC_SEQ_CST);
    return AEFW_E_GAME;
}

int aefw_https_keep(aefw_t *fw, const aefw_req_t *req, aefw_resp_t *resp)
{
    char host[AEFW_KEEP_HOST];
    aefw_req_t q;
    aefw_heap_t hp;
    uint64_t t0, t1;
    int game, stood, connect = 1, alive = 0, r;

    if (!req || !resp || !req->url || !req->method || !resp->buf ||
        (strcmp(req->method, "GET") && strcmp(req->method, "POST")))
        return AEFW_E_ARG;
    if (!fw->port.keep_ask || !fw->port.keep_drop || !keep_host(req->url, host)) return aefw_https(fw, req, resp);
    if (__atomic_exchange_n(&fw->tls_active, 1, __ATOMIC_SEQ_CST)) return AEFW_E_BUSY;
    game = __atomic_load_n(&fw->game, __ATOMIC_SEQ_CST);
    t0 = fw->port.now_us(fw->port.ctx);
    stood = fw->k.alive && !strcmp(host, fw->keep_host);
    q = *req;
    if (game) {
        if (fw->k.alive && !stood) return keep_refuse(fw, &fw->k.other_host);    /* the standing one is not given up for it */
        if (!fw->k.alive) {
            fw->port.heap(fw->port.ctx, &hp);
            if (!fw->keep_remake_bytes || hp.free_now < fw->keep_remake_bytes + AEFW_KEEP_FLOOR ||
                hp.largest < fw->keep_remake_block)
                return keep_refuse(fw, &fw->k.not_remade);
        } else {
            connect = 0;
        }
        if (!q.timeout_ms || q.timeout_ms > AEFW_KEEP_GAME_MS) q.timeout_ms = AEFW_KEEP_GAME_MS;
    } else if (fw->k.alive && (!stood || !fw->keep_fresh_ms || (t0 - fw->keep_used_us) / 1000u > fw->keep_fresh_ms)) {
        if (stood) fw->k.stale++;
        fw->port.keep_drop(fw->port.ctx);
        fw->k.alive = 0;
        stood = 0;
    }
    if (stood && (!q.timeout_ms || q.timeout_ms > AEFW_KEEP_GAME_MS)) q.timeout_ms = AEFW_KEEP_GAME_MS;
    fw->port.heap(fw->port.ctx, &fw->m.tls_before);
    fw->m.tls_low_free = fw->m.tls_before.free_now;
    fw->m.tls_low_largest = fw->m.tls_before.largest;
    fw->m.tls_samples = 0;
    fw->last_sample_us = 0;
    resp->len = 0; resp->status = 0; resp->truncated = 0;
    r = fw->port.keep_ask(fw->port.ctx, &q, resp, connect, &alive);
    if (r != AEFW_OK && stood && !game && !strcmp(req->method, "GET") && !__atomic_load_n(&fw->game, __ATOMIC_SEQ_CST)) {
        fw->k.lost_idle++;                  /* the server closed it meanwhile: once more, on a new one */
        fw->port.keep_drop(fw->port.ctx);
        stood = alive = 0;
        q.timeout_ms = req->timeout_ms;
        resp->len = 0; resp->status = 0; resp->truncated = 0;
        r = fw->port.keep_ask(fw->port.ctx, &q, resp, 1, &alive);
    }
    t1 = fw->port.now_us(fw->port.ctx);
    if (r != AEFW_OK || resp->truncated) alive = 0;        /* what was not read whole is never spoken on again */
    if (r == AEFW_OK) {
        if (stood) fw->k.kept++; else if (game) fw->k.remade++; else fw->k.made++;
        if (game) fw->k.in_game++;
        if (game && !alive) fw->k.lost_game++;
    } else if (stood) {
        if (game) fw->k.lost_game++; else fw->k.lost_idle++;
    }
    if (!alive) fw->port.keep_drop(fw->port.ctx);
    fw->k.alive = alive ? 1u : 0u;
    fw->k.asked = !alive ? 0 : stood ? fw->k.asked + 1u : 1u;
    if (alive) { memcpy(fw->keep_host, host, sizeof host); fw->keep_used_us = t1; }
    fw->m.tls_ms = (uint32_t)((t1 - t0) / 1000u);
    if (r == AEFW_OK && !stood && !game && fw->m.tls_ms > fw->k.made_ms) fw->k.made_ms = fw->m.tls_ms;
    fw->port.heap(fw->port.ctx, &fw->m.tls_after);
    fw->m.tls_result = r;
    fw->m.tls_status = r == AEFW_OK ? resp->status : 0;
    fw->m.tls_len = r == AEFW_OK ? (uint32_t)resp->len : 0;
    fw->m.tls_done++;
    __atomic_store_n(&fw->tls_active, 0, __ATOMIC_SEQ_CST);
    return r;
}

int aefw_keep_ready(aefw_t *fw)
{
    return !__atomic_load_n(&fw->tls_active, __ATOMIC_SEQ_CST) && fw->k.alive && fw->keep_fresh_ms &&
           (fw->port.now_us(fw->port.ctx) - fw->keep_used_us) / 1000u <= fw->keep_fresh_ms;
}

int aefw_keep_drop(aefw_t *fw)
{
    if (__atomic_exchange_n(&fw->tls_active, 1, __ATOMIC_SEQ_CST)) return AEFW_E_BUSY;
    if (fw->k.alive) {
        fw->k.dropped++;
        fw->k.alive = 0;
        if (fw->port.keep_drop) fw->port.keep_drop(fw->port.ctx);
    }
    __atomic_store_n(&fw->tls_active, 0, __ATOMIC_SEQ_CST);
    return AEFW_OK;
}

void aefw_keep_set(aefw_t *fw, uint32_t fresh_ms, uint32_t remake_bytes, uint32_t remake_block)
{
    fw->keep_fresh_ms = fresh_ms; fw->keep_remake_bytes = remake_bytes; fw->keep_remake_block = remake_block;
}

void aefw_keep_get(aefw_t *fw, aefw_keep_t *out)
{
    *out = fw->k;
    out->idle_ms = fw->k.alive ? (uint32_t)((fw->port.now_us(fw->port.ctx) - fw->keep_used_us) / 1000u) : 0;
}
#endif

int aefw_game(aefw_t *fw, int running)
{
    __atomic_store_n(&fw->game, running ? 1 : 0, __ATOMIC_SEQ_CST);
    return running && __atomic_load_n(&fw->tls_active, __ATOMIC_SEQ_CST) ? 1 : 0;
}
int aefw_tls_active(const aefw_t *fw) { return __atomic_load_n(&fw->tls_active, __ATOMIC_SEQ_CST); }
void aefw_call(aefw_t *fw, int up) { __atomic_store_n(&fw->call, up ? 1 : 0, __ATOMIC_SEQ_CST); }

/* ---------------------------------------------------------------- stored values */
uint32_t aefw_crc32(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

int aefw_nv_load(aefw_t *fw, const char *key, uint8_t *out, size_t n)
{
    uint8_t b[1 + AEFW_NV_MAX + 4];
    uint32_t c;
    int got;
    if (!key || !out || !n || n > AEFW_NV_MAX) return AEFW_E_ARG;
    got = fw->port.nv_get(fw->port.ctx, key, b, sizeof b);
    if (got != (int)(n + 5) || b[0] != AEFW_NV_VERSION) return AEFW_E_NONE;
    c = aefw_crc32(b, n + 1);
    if (b[n + 1] != (uint8_t)c || b[n + 2] != (uint8_t)(c >> 8) || b[n + 3] != (uint8_t)(c >> 16) || b[n + 4] != (uint8_t)(c >> 24))
        return AEFW_E_NONE;
    memcpy(out, b + 1, n);
    return (int)n;
}

/* Rule 2: no write to flash while a call is up. */
int aefw_nv_save(aefw_t *fw, const char *key, const uint8_t *d, size_t n)
{
    uint8_t b[1 + AEFW_NV_MAX + 4];
    uint32_t c;
    if (!key || !d || !n || n > AEFW_NV_MAX) return AEFW_E_ARG;
    if (__atomic_load_n(&fw->call, __ATOMIC_SEQ_CST)) { fw->m.nv_refused++; return AEFW_E_BUSY; }
    b[0] = AEFW_NV_VERSION;
    memcpy(b + 1, d, n);
    c = aefw_crc32(b, n + 1);
    b[n + 1] = (uint8_t)c; b[n + 2] = (uint8_t)(c >> 8); b[n + 3] = (uint8_t)(c >> 16); b[n + 4] = (uint8_t)(c >> 24);
    if (fw->port.nv_set(fw->port.ctx, key, b, n + 5) != 0) return AEFW_E_IO;
    fw->m.nv_saved++;
    return AEFW_OK;
}

int aefw_ident_load(aefw_t *fw, aefw_ident_t *id) { return aefw_nv_load(fw, "id", id->hid, sizeof id->hid) < 0 ? AEFW_E_NONE : AEFW_OK; }
int aefw_ident_save(aefw_t *fw, const aefw_ident_t *id) { return aefw_nv_save(fw, "id", id->hid, sizeof id->hid); }

int aefw_settings_load(aefw_t *fw, aefw_settings_t *s)
{
    uint8_t b[4];
    s->mode = 0; s->udp_port = (uint16_t)AEFW_UDP_PORT;
    if (aefw_nv_load(fw, "set", b, sizeof b) < 0) return AEFW_E_NONE;
    s->mode = b[0]; s->udp_port = (uint16_t)((b[2] << 8) | b[3]);
    return AEFW_OK;
}
int aefw_settings_save(aefw_t *fw, const aefw_settings_t *s)
{
    uint8_t b[4] = {s->mode, 0, (uint8_t)(s->udp_port >> 8), (uint8_t)s->udp_port};
    return aefw_nv_save(fw, "set", b, sizeof b);
}

/* ---------------------------------------------------------------- the helper task's turn */
static int home_address(uint32_t ip)   /* 10/8, 172.16/12, 192.168/16, 169.254/16, and the machine itself */
{
    return (ip >> 24) == 10u || (ip >> 20) == 0xAC1u || (ip >> 16) == 0xC0A8u || (ip >> 16) == 0xA9FEu || (ip >> 24) == 127u;
}

void aefw_rest(aefw_t *fw) { fw->stepped = 0; }

int aefw_step(aefw_t *fw)
{
    uint64_t now = fw->port.now_us(fw->port.ctx);
    int n_read = 0;
    if (fw->stepped) {
        uint64_t gap = now - fw->last_step_us;
        if (gap > fw->m.late_worst_us) fw->m.late_worst_us = gap > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)gap;
        if (gap >= AEFW_LATE_US) fw->m.late++;
    }
    fw->stepped = 1; fw->last_step_us = now;
    if (__atomic_load_n(&fw->tls_active, __ATOMIC_SEQ_CST) && (!fw->m.tls_samples || now - fw->last_sample_us >= AEFW_SAMPLE_US)) {
        aefw_heap_t h;
        fw->port.heap(fw->port.ctx, &h);
        if (h.free_now < fw->m.tls_low_free) fw->m.tls_low_free = h.free_now;
        if (h.largest < fw->m.tls_low_largest) fw->m.tls_low_largest = h.largest;
        fw->m.tls_samples++; fw->last_sample_us = now;
    }
    for (; n_read < AEFW_READS; n_read++) {
        uint32_t ip = 0; uint16_t port = 0;
        int n = fw->port.udp_recv(fw->port.ctx, fw->rx, sizeof fw->rx, &ip, &port);
        if (n <= 0) break;
        if ((size_t)n > AEFW_RX_BYTES) { fw->m.rx_over++; continue; }    /* dropped whole, never cut */
        fw->m.rx++; fw->m.rx_bytes += (uint32_t)n;
        if ((uint32_t)n > fw->m.rx_max) fw->m.rx_max = (uint32_t)n;
        if (n >= 5 && n <= 64 && !memcmp(fw->rx, "AEFW?", 5) && home_address(ip)) {   /* the bench's echo */
            fw->rx[4] = '!';
            fw->m.echo++;
            aefw_udp_send(fw, ip, port, fw->rx, (size_t)n);
            continue;
        }
        if (fw->on_dgram) fw->on_dgram(fw->user, ip, port, fw->rx, (size_t)n);
    }
    if (fw->port.stack_left && (fw->m.steps % AEFW_STACK_EVERY == 0 || fw->m.steps < 8)) {
        uint32_t left = fw->port.stack_left(fw->port.ctx);
        if (!fw->m.stack_left || left < fw->m.stack_left) fw->m.stack_left = left;
    }
    fw->m.steps++;
    return n_read;
}

/* ---------------------------------------------------------------- one 2048-bit power, each way that exists */
static int32_t us_since(aefw_t *fw, uint64_t t0) { return (int32_t)(fw->port.now_us(fw->port.ctx) - t0); }

int aefw_measure_pow(aefw_t *fw)
{
    int soft = p2_pow_begin && p2_pow_step && p2_pow_result, hw = fw->port.pow_hw != NULL, ok = 1;
    uint8_t exp[P2_DH_EXP_LEN], *v;   /* v: four values of 256 bytes: soft 2^x, hw 2^x, soft y^x, hw y^x */
    char line[120];
    uint64_t t0;
    if (!soft && !hw) return AEFW_E_NONE;
    v = (uint8_t *)calloc(4, P2_DH_LEN);
    if (!v) return AEFW_E_IO;
    fw->port.random(fw->port.ctx, exp, sizeof exp);
    if (soft) {
        p2_pow_t *w = (p2_pow_t *)calloc(1, sizeof *w);
        if (!w) { free(v); return AEFW_E_IO; }
        t0 = fw->port.now_us(fw->port.ctx);
        p2_pow_begin(w, NULL, exp);
        while (!p2_pow_step(w, 256)) {}
        p2_pow_result(w, v);
        fw->m.pow_soft_g_us = us_since(fw, t0);
        t0 = fw->port.now_us(fw->port.ctx);
        p2_pow_begin(w, v, exp);                              /* a full-size base: the pair key's power */
        while (!p2_pow_step(w, 256)) {}
        p2_pow_result(w, v + 2 * P2_DH_LEN);
        fw->m.pow_soft_us = us_since(fw, t0);
        memset(w, 0, sizeof *w); free(w);
    }
    if (hw) {
        t0 = fw->port.now_us(fw->port.ctx);
        if (fw->port.pow_hw(fw->port.ctx, NULL, exp, v + P2_DH_LEN) != 0) ok = 0;
        fw->m.pow_hw_g_us = ok ? us_since(fw, t0) : -1;
        t0 = fw->port.now_us(fw->port.ctx);
        if (ok && fw->port.pow_hw(fw->port.ctx, soft ? v : v + P2_DH_LEN, exp, v + 3 * P2_DH_LEN) != 0) ok = 0;
        fw->m.pow_hw_us = ok ? us_since(fw, t0) : -1;
    }
    fw->m.pow_agree = soft && hw && ok ? (!memcmp(v, v + P2_DH_LEN, P2_DH_LEN) && !memcmp(v + 2 * P2_DH_LEN, v + 3 * P2_DH_LEN, P2_DH_LEN)) : -1;
    memset(v, 0, 4 * P2_DH_LEN); memset(exp, 0, sizeof exp); free(v);
    snprintf(line, sizeof line, "[fw] one 2048-bit power: portable %ld us, chip's own %ld us, same result %ld",
             (long)fw->m.pow_soft_us, (long)fw->m.pow_hw_us, (long)fw->m.pow_agree);
    say(fw, line);
    return ok ? AEFW_OK : AEFW_E_IO;
}

/* ---------------------------------------------------------------- the report */
const aefw_meas_t *aefw_meas(const aefw_t *fw) { return &fw->m; }

int aefw_report(aefw_t *fw, const char *extra, char *out, size_t cap)
{
    const aefw_meas_t *m = &fw->m;
    aefw_heap_t h;
    int n;
    fw->port.heap(fw->port.ctx, &h);
    n = snprintf(out, cap,
        "{\"heap_total\":%lu,\"heap_free\":%lu,\"heap_min\":%lu,\"heap_largest\":%lu,"
        "\"game\":%d,\"call\":%d,\"tls_active\":%d,"
        "\"stack_size\":%lu,\"stack_left\":%lu,\"steps\":%lu,\"late\":%lu,\"late_worst_us\":%lu,"
        "\"rx\":%lu,\"rx_bytes\":%lu,\"rx_max\":%lu,\"rx_over\":%lu,\"tx\":%lu,\"tx_fail\":%lu,\"echo\":%lu,"
        "\"tls_done\":%lu,\"tls_refused\":%lu,\"tls_result\":%ld,\"tls_status\":%ld,\"tls_ms\":%lu,\"tls_len\":%lu,"
        "\"tls_before_free\":%lu,\"tls_before_largest\":%lu,\"tls_before_min\":%lu,"
        "\"tls_low_free\":%lu,\"tls_low_largest\":%lu,\"tls_samples\":%lu,"
        "\"tls_after_free\":%lu,\"tls_after_largest\":%lu,\"tls_after_min\":%lu,"
        "\"pow_soft_g_us\":%ld,\"pow_soft_us\":%ld,\"pow_hw_g_us\":%ld,\"pow_hw_us\":%ld,\"pow_agree\":%ld,"
        "\"nv_saved\":%lu,\"nv_refused\":%lu%s%s}\n",
        (unsigned long)h.total, (unsigned long)h.free_now, (unsigned long)h.lowest, (unsigned long)h.largest,
        (int)fw->game, (int)fw->call, (int)fw->tls_active,
        (unsigned long)AEFW_STACK_BYTES, (unsigned long)m->stack_left, (unsigned long)m->steps, (unsigned long)m->late, (unsigned long)m->late_worst_us,
        (unsigned long)m->rx, (unsigned long)m->rx_bytes, (unsigned long)m->rx_max, (unsigned long)m->rx_over, (unsigned long)m->tx, (unsigned long)m->tx_fail, (unsigned long)m->echo,
        (unsigned long)m->tls_done, (unsigned long)m->tls_refused, (long)m->tls_result, (long)m->tls_status, (unsigned long)m->tls_ms, (unsigned long)m->tls_len,
        (unsigned long)m->tls_before.free_now, (unsigned long)m->tls_before.largest, (unsigned long)m->tls_before.lowest,
        (unsigned long)m->tls_low_free, (unsigned long)m->tls_low_largest, (unsigned long)m->tls_samples,
        (unsigned long)m->tls_after.free_now, (unsigned long)m->tls_after.largest, (unsigned long)m->tls_after.lowest,
        (long)m->pow_soft_g_us, (long)m->pow_soft_us, (long)m->pow_hw_g_us, (long)m->pow_hw_us, (long)m->pow_agree,
        (unsigned long)m->nv_saved, (unsigned long)m->nv_refused, extra ? "," : "", extra ? extra : "");
    if (n < 0 || (size_t)n >= cap) { if (cap) out[0] = 0; return -1; }
    return n;
}
