/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the relayed game of a pair (p2_relay.h). Line numbers: sbhelper.py at d1e8b425a. */
#include "p2_relay.h"

#include <string.h>

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static unsigned get16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }

/* The relay's state is the Patch's: a start with another id is a new Patch. 1: there is a start. */
static int sync(p2_relay_t *r)
{
    if (!r->pt->has) { r->has = 0; return 0; }
    if (!r->has || r->pid != r->pt->pid) {
        r->has = 1; r->pid = r->pt->pid;
        r->held = r->lost_drop = r->joined = r->left = 0;
        r->n_hist = r->hist_at = 0;
        r->tx_seq = r->rx_next = r->tx_bytes = r->rx_bytes = r->lost = r->dropped = 0;
        r->drops = r->peer_drops = r->resumes = r->early_len = 0;
        r->held_since = 0;
    }
    return 1;
}

void p2_relay_init(p2_relay_t *r, const p2_patch_t *pt, const p2_rl_if_t *x)
{
    memset(r, 0, sizeof *r);
    r->pt = pt; r->x = x;
}

void p2_relay_out(p2_relay_t *r, const uint8_t *d, size_t n, uint8_t *buf)
{
    int st = sync(r) && r->pt->active ? r->x->peer_state(r->x->ctx, r->pt->hid) : 0;
    if (st == 0 || st == 3) { r->relay_dropped += (uint32_t)n; return; }
    for (size_t i = 0; i < n; i += P2_RL_CHUNK) {
        size_t len = n - i > P2_RL_CHUNK ? P2_RL_CHUNK : n - i, at = 4;
        r->hist_at = (uint8_t)((r->hist_at + P2_RL_HISTORY - 1) % P2_RL_HISTORY);      /* appendleft: the newest first */
        memcpy(r->hist[r->hist_at], d + i, len);
        r->hist_len[r->hist_at] = (uint16_t)len; r->hist_seq[r->hist_at] = r->tx_seq++;
        if (r->n_hist < P2_RL_HISTORY) r->n_hist++;
        r->tx_bytes += (uint32_t)len;
        put32(buf, r->pid);
        for (unsigned k = 0; k < r->n_hist; k++) {
            unsigned h = (r->hist_at + k) % P2_RL_HISTORY;
            put32(buf + at, r->hist_seq[h]);
            buf[at + 4] = (uint8_t)(r->hist_len[h] >> 8); buf[at + 5] = (uint8_t)r->hist_len[h];
            memcpy(buf + at + 6, r->hist[h], r->hist_len[h]);
            at += 6u + r->hist_len[h];
        }
        for (int k = 0; k < 2; k++) r->x->send(r->x->ctx, r->pt->hid, P2_RL_D_DATA, buf, at);
        r->data_tx += 2;
    }
}

/* Python's order of (seq, payload) pairs: the seq, then the bytes, a prefix before the longer one. */
static int before(uint32_t qa, const uint8_t *a, size_t na, uint32_t qb, const uint8_t *b, size_t nb)
{
    int c;
    if (qa != qb) return qa < qb;
    c = memcmp(a, b, na < nb ? na : nb);
    return c ? c < 0 : na < nb;
}

void p2_relay_data(p2_relay_t *r, const uint8_t hid[P2_HID], const uint8_t *body, size_t n)
{
    size_t end = 4;
    if (n < 4) return;
    if (!sync(r) || r->pt->pid != get32(body) || memcmp(r->pt->hid, hid, P2_HID)) { r->ignored++; return; }
    r->data_rx++;
    while (end + 6 <= n && end + 6 + get16(body + end + 4) <= n) end += 6 + get16(body + end + 4);
    for (;;) {                          /* "for q, payload in sorted(entries)": the least one not yet passed, each time */
        size_t off, best = 0, len;
        uint32_t q = 0;
        for (off = 4; off < end; off += 6 + get16(body + off + 4)) {
            uint32_t qo = get32(body + off);
            if (qo < r->rx_next) continue;
            if (!best || before(qo, body + off + 6, get16(body + off + 4), q, body + best + 6, get16(body + best + 4))) { best = off; q = qo; }
        }
        if (!best) break;
        len = get16(body + best + 4);
        r->lost += q - r->rx_next;
        r->rx_next = q + 1;
        if (r->pt->active) {
            r->rx_bytes += (uint32_t)len;
            if (!r->x->deliver(r->x->ctx, body + best + 6, len)) r->dropped += (uint32_t)len;
        } else if (r->early_len + len <= P2_RL_EARLY) {
            r->rx_bytes += (uint32_t)len;
            memcpy(r->early + r->early_len, body + best + 6, len);
            r->early_len = (uint16_t)(r->early_len + len);
        } else r->dropped += (uint32_t)len;
        if (q == 0xFFFFFFFFu) break;    /* rx_next wrapped: nothing can be newer */
    }
}

void p2_relay_flush_early(p2_relay_t *r)
{
    if (sync(r) && r->pt->active && r->early_len) {
        size_t len = r->early_len;
        r->early_len = 0;
        if (!r->x->deliver(r->x->ctx, r->early, len)) r->dropped += (uint32_t)len;
    }
}

static void send_hangup(p2_relay_t *r)
{
    int st = r->x->peer_state(r->x->ctx, r->pt->hid);
    uint8_t b[7];
    if (st == 0 || st == 3) return;
    put32(b, r->pid); b[4] = (uint8_t)(r->drops >> 8); b[5] = (uint8_t)r->drops; b[6] = r->lost_drop;
    for (int k = 0; k < 3; k++) r->x->send(r->x->ctx, r->pt->hid, P2_RL_D_HANGUP, b, 7);
}

void p2_relay_hold(p2_relay_t *r, uint64_t now, int tell, int hang_up, int lost)
{
    if (!sync(r) || !r->pt->active || r->held) return;
    r->held = 1; r->held_since = now;
    if (tell) {
        r->drops++;
        r->lost_drop = lost != 0;
        send_hangup(r);
    }
    if (hang_up) r->x->hang_up(r->x->ctx);
}

uint32_t p2_relay_resume(p2_relay_t *r)
{
    if (!sync(r) || !r->pt->active) return 0;
    r->held = 0;
    r->resumes++;
    return r->pt->game;
}

void p2_relay_hangup(p2_relay_t *r, uint64_t now, const uint8_t hid[P2_HID], const uint8_t *body, size_t n)
{
    unsigned drops;
    if (n < 7) return;
    drops = get16(body + 4);
    if (!sync(r) || !r->pt->active || r->pid != get32(body) || memcmp(r->pt->hid, hid, P2_HID) || drops <= r->peer_drops) return;
    r->peer_drops = (uint16_t)drops;
    if (body[6] && r->lost_drop) { r->lost_drop = 0; return; }     /* it dropped its call for the same silence */
    p2_relay_hold(r, now, 0, 1, 0);
}

void p2_relay_back(p2_relay_t *r, const uint8_t hid[P2_HID])
{
    if (sync(r) && r->pt->active && !memcmp(r->pt->hid, hid, P2_HID) && r->drops) send_hangup(r);
}

void p2_relay_info(p2_relay_t *r, const uint8_t hid[P2_HID], int playing_us)
{
    if (!sync(r) || memcmp(r->pt->hid, hid, P2_HID)) return;
    if (playing_us) {
        r->joined = 1;
        if (r->pt->active) r->x->played(r->x->ctx, hid);
    } else if (r->joined && r->held) {
        r->x->end(r->x->ctx, 1);        /* _end_held "it left the game" */
    } else if (r->joined && r->pt->active && !r->left) {
        r->left = 1;
        r->x->game_over(r->x->ctx, r->pt->game);
    }
}

void p2_relay_tick(p2_relay_t *r, uint64_t now)
{
    if (sync(r) && r->held && now - r->held_since > P2_RL_HELD_US) r->x->end(r->x->ctx, 1);    /* the game did not call back */
}
