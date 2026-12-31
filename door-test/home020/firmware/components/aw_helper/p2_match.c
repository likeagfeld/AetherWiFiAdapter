/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the pair's actions and the start latch. See p2_match.h. */
#include <string.h>
#include "ael_msg.h"
#include "p2_lobby_rows.h"
#include "p2_match.h"

static const uint8_t NO_HID[P2_HID];

static int same(const uint8_t *a, const uint8_t *b) { return !memcmp(a, b, P2_HID); }
static uint32_t max3(uint32_t a, uint32_t b, uint32_t c) { uint32_t m = a > b ? a : b; return m > c ? m : c; }
static void put32(uint8_t *o, uint32_t v) { o[0] = (uint8_t)(v >> 24); o[1] = (uint8_t)(v >> 16); o[2] = (uint8_t)(v >> 8); o[3] = (uint8_t)v; }
static uint32_t get32(const uint8_t *b) { return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]; }

static int by_idx(const p2_match_t *m, uint8_t idx, p2_mt_peer_t *p)    /* _peer_by_idx: not a gone one */
{
    for (unsigned r = 0; r < P2_MAX_PEERS; r++)
        if (m->x->peer(m->x->ctx, r, p) && p->state && p->state != 3 && p->idx == idx) return (int)r;
    return -1;
}
static int by_hid(const p2_match_t *m, const uint8_t *hid, p2_mt_peer_t *p)
{
    for (unsigned r = 0; r < P2_MAX_PEERS; r++)
        if (m->x->peer(m->x->ctx, r, p) && p->state && same(p->hid, hid)) return (int)r;
    return -1;
}

void p2_match_init(p2_match_t *m, p2_pair_t *pr, const p2_mt_if_t *x)
{
    memset(m, 0, sizeof *m);
    m->pr = pr; m->x = x;
}

void p2_match_peer_new(p2_match_t *m, unsigned row)
{
    if (row < P2_MAX_PEERS) memset(&m->peer[row], 0, sizeof m->peer[row]);
}

int p2_match_partner(const p2_match_t *m, p2_mt_peer_t *out)
{
    p2_mt_self_t me;
    int r;
    m->x->self(m->x->ctx, &me);
    if (me.has_mate && m->pr->want) {
        r = by_hid(m, me.mate, out);
        return r >= 0 && out->state == 1 ? r : -1;
    }
    if (!m->pr->has_ask) return -1;
    r = by_hid(m, m->pr->ask, out);
    return r >= 0 && out->state == 1 && out->has_ask && same(out->ask, me.hid) ? r : -1;
}

int p2_match_they_ready(const p2_match_t *m, const p2_mt_peer_t *p)
{
    p2_mt_self_t me;
    if (p->state != 1) return 0;
    m->x->self(m->x->ctx, &me);
    return (p->where == P2_W_SWITCHBOARD && p->ready_us) || (p->where == P2_W_PLAYING && same(p->partner, me.hid));
}

static void no_want(p2_match_t *m) { m->pr->want = 0; m->has_want_until = 0; m->pr->want_launch = 0; }

uint32_t p2_match_end_patch(p2_match_t *m)
{
    p2_patch_t pt = m->patch;
    if (!pt.has) return 0;
    memset(&m->patch, 0, sizeof m->patch);
    if (pt.active) m->x->info_all(m->x->ctx);       /* local["partner"] is nobody again */
    return pt.game;
}

static void commit(p2_match_t *m, int row, const p2_mt_peer_t *p, uint32_t game, uint32_t mine, uint32_t theirs)
{
    p2_mt_self_t me;
    p2_patch_t *pt = &m->patch;
    uint8_t body[17];
    int master;
    m->x->self(m->x->ctx, &me);
    master = mine > theirs || (mine == theirs && memcmp(me.hid, p->hid, P2_HID) > 0);
    memset(pt, 0, sizeof *pt);
    pt->has = 1; pt->idx = p->idx; pt->game = game; pt->master = (uint8_t)master;
    memcpy(pt->hid, p->hid, P2_HID);
    pt->name_len = p->name_len > P2_MT_NAME ? P2_MT_NAME : p->name_len;
    memcpy(pt->name, p->name, pt->name_len);
    pt->seed = master ? mine : theirs;
    pt->pid = (mine ^ theirs) ? (mine ^ theirs) : 1;
    put32(pt->my_go, game); put32(pt->my_go + 4, m->pr->epoch); put32(pt->my_go + 8, p->epoch); put32(pt->my_go + 12, mine);
    pt->theirs = theirs;
    m->has_go_sent = 0;
    memcpy(body, pt->my_go, 16); body[16] = 0;
    m->x->send(m->x->ctx, (unsigned)row, P2_MT_D_GO, body, 17);
    m->go_tx++;
}

static void try_match(p2_match_t *m, uint64_t now)
{
    p2_mt_self_t me;
    p2_mt_peer_t p;
    int r;
    m->x->self(m->x->ctx, &me);
    if (m->patch.has || !m->pr->has_ready || me.where != P2_W_SWITCHBOARD) return;
    r = by_hid(m, m->pr->ready, &p);
    if (r < 0 || !p2_match_they_ready(m, &p) || p.game != me.game) { m->has_go_sent = 0; return; }
    if (!m->has_go_sent || !same(m->go_hid, p.hid) || m->go_game != me.game || m->go_epoch != m->pr->epoch || m->go_pepoch != p.epoch) {
        m->has_go_sent = 1;
        memcpy(m->go_hid, p.hid, P2_HID); m->go_game = me.game; m->go_epoch = m->pr->epoch; m->go_pepoch = p.epoch;
        m->go_nonce = m->x->rand32(m->x->ctx) | 1;
        m->go_next = now;
    }
    if (now >= m->go_next) {
        uint8_t body[17];
        m->go_next = now + P2_MT_GO_RESEND_US;
        put32(body, me.game); put32(body + 4, m->pr->epoch); put32(body + 8, p.epoch); put32(body + 12, m->go_nonce);
        body[16] = 0;
        m->x->send(m->x->ctx, (unsigned)r, P2_MT_D_GO, body, 17);
        m->go_tx++;
    }
    if (m->peer[r].has_go && m->peer[r].go[0] == me.game && m->peer[r].go[2] == m->pr->epoch && m->peer[r].go[1] == p.epoch)
        commit(m, r, &p, me.game, m->go_nonce, m->peer[r].go[3]);
}

static int ready_target(const p2_match_t *m, uint8_t hid[P2_HID])       /* _ready_target */
{
    p2_mt_self_t me;
    p2_mt_peer_t p;
    int r = p2_match_partner(m, &p);
    m->x->self(m->x->ctx, &me);
    if (r < 0 || m->patch.has || !me.game || me.where != P2_W_SWITCHBOARD || (me.lobby_on && !me.present)) return 0;
    if (!p.members) {                   /* an older helper: its READY is for its own game */
        if (!(p.game == me.game && (m->pr->want == 0 || m->pr->want == me.game))) return 0;
    } else if (m->pr->want != me.game) return 0;
    memcpy(hid, p.hid, P2_HID);
    return 1;
}

static void update_ready(p2_match_t *m, uint64_t now, int quiet)
{
    uint8_t t[P2_HID];
    int has;
    if (m->patch.has) return;           /* a start is agreed: ready stays as the peer saw it until our GO */
    has = ready_target(m, t);
    if (has == m->pr->has_ready && (!has || same(t, m->pr->ready))) return;
    m->pr->has_ready = (uint8_t)has;
    memcpy(m->pr->ready, has ? t : NO_HID, P2_HID);
    m->pr->epoch++;
    m->has_go_sent = 0;
    if (!quiet) m->x->info_all(m->x->ctx);
    try_match(m, now);
}

static void set_ask(p2_match_t *m, uint64_t now, const uint8_t *hid)
{
    m->pr->has_ask = hid != NULL;
    memcpy(m->pr->ask, hid ? hid : NO_HID, P2_HID);
    no_want(m);
    update_ready(m, now, 0);
    m->x->info_all(m->x->ctx);
}

int p2_match_ask(p2_match_t *m, uint64_t now, uint8_t idx)
{
    p2_mt_peer_t p;
    int r = by_idx(m, idx, &p);
    if (r < 0 || p.state != 1 || p.left) return AEL_E_NO_PEER;
    if (m->patch.has) return AEL_E_BUSY;
    if (!m->pr->has_ask || !same(m->pr->ask, p.hid)) set_ask(m, now, p.hid);
    m->peer[r].hide_ask = 0;
    return 0;
}

int p2_match_decline(p2_match_t *m, uint64_t now, uint8_t idx)
{
    p2_mt_peer_t p;
    int r = by_idx(m, idx, &p);
    if (r < 0) return AEL_E_NO_PEER;
    if (p.state == 1)
        for (int k = 0; k < 3; k++) m->x->send(m->x->ctx, (unsigned)r, P2_MT_D_DECLINE, NULL, 0);
    m->peer[r].hide_ask = 1;
    if (m->pr->has_ask && same(m->pr->ask, p.hid)) set_ask(m, now, NULL);
    return 0;
}

int p2_match_pick(p2_match_t *m, uint64_t now, uint32_t game)
{
    p2_mt_peer_t p;
    if (p2_match_partner(m, &p) < 0) return AEL_E_NOT_PARTNER;
    if (m->patch.has) return AEL_E_BUSY;
    m->want_t = max3(m->want_t, p.want_t, m->want_done_t) + 1;
    m->pr->want = game; m->has_want_until = 1; m->want_until = now + P2_MT_WANT_US; m->pr->want_launch = 0; m->want_pick = 1;
    update_ready(m, now, 0);
    m->x->info_all(m->x->ctx);
    return 0;
}

void p2_match_drop_want(p2_match_t *m, uint64_t now)
{
    p2_mt_peer_t p;
    int r;
    if (!m->pr->want) return;
    r = p2_match_partner(m, &p);
    m->want_done_t = max3(m->want_t, r >= 0 ? p.want_t : 0, m->want_done_t);
    no_want(m);
    update_ready(m, now, 0);
    m->x->info_all(m->x->ctx);
}

static void adopt_want(p2_match_t *m, uint64_t now, unsigned row)
{
    p2_mt_self_t me;
    p2_mt_peer_t p;
    if (p2_match_partner(m, &p) != (int)row || !p.want || p.want == m->pr->want || p.want_t <= m->want_done_t) return;
    m->x->self(m->x->ctx, &me);
    if (p.want_t < m->want_t || (p.want_t == m->want_t && memcmp(p.hid, me.hid, P2_HID) <= 0)) return;
    m->pr->want = p.want; m->want_t = p.want_t; m->want_pick = 1;
    m->has_want_until = 1; m->want_until = now + P2_MT_WANT_US; m->pr->want_launch = 0;
    m->x->on_want(m->x->ctx, p.want);
}

int p2_match_ready(p2_match_t *m, uint64_t now, uint8_t idx, uint32_t game)
{
    p2_mt_self_t me;
    p2_mt_peer_t p;
    int r = by_idx(m, idx, &p);
    if (r < 0 || p.state != 1) return AEL_E_NO_PEER;
    m->x->self(m->x->ctx, &me);
    if (game != me.game) return AEL_E_OTHER_GAME;
    if (m->patch.has) return AEL_E_BUSY;
    if (!m->pr->has_ask || !same(m->pr->ask, p.hid) || m->pr->want != game) {
        m->pr->has_ask = 1; memcpy(m->pr->ask, p.hid, P2_HID);
        m->pr->want = game; m->has_want_until = 0; m->pr->want_launch = 0; m->want_pick = 0;
        update_ready(m, now, 0);
        m->x->info_all(m->x->ctx);
    }
    try_match(m, now);
    return 0;
}

void p2_match_clear_ready(p2_match_t *m, uint64_t now, int forget)
{
    if (m->patch.has && !m->patch.active) p2_match_end_patch(m);
    if (forget && (m->pr->has_ask || m->pr->want)) {
        m->pr->has_ask = 0; memset(m->pr->ask, 0, P2_HID);
        no_want(m);
    }
    m->pr->has_ready = 0; memset(m->pr->ready, 0, P2_HID);
    m->has_go_sent = 0;
    m->pr->epoch++;
    update_ready(m, now, 1);
    m->x->info_all(m->x->ctx);
}

int p2_match_unready(p2_match_t *m, uint64_t now)
{
    if (m->patch.has) return AEL_E_BUSY;
    set_ask(m, now, NULL);
    p2_match_clear_ready(m, now, 0);
    return 0;
}

size_t p2_match_start(const p2_match_t *m, uint8_t out[P2_MT_START_LEN])
{
    const p2_patch_t *pt = &m->patch;
    if (!pt->has || pt->active) return 0;
    memset(out, 0, P2_MT_START_LEN);
    out[0] = pt->idx; put32(out + 1, pt->game); out[5] = pt->master; put32(out + 6, pt->seed);
    memcpy(out + 10, pt->name, pt->name_len);
    return P2_MT_START_LEN;
}

int p2_match_go(p2_match_t *m, uint8_t idx, uint32_t game)
{
    p2_patch_t *pt = &m->patch;
    p2_mt_peer_t p;
    if (!pt->has || pt->active || pt->idx != idx || pt->game != game || by_hid(m, pt->hid, &p) < 0) return 0;
    pt->active = 1;
    m->pr->has_ready = 0; memset(m->pr->ready, 0, P2_HID);
    m->want_done_t = max3(m->want_t, p.want_t, m->want_done_t);
    no_want(m);                         /* the pick is used up */
    m->x->playing(m->x->ctx);
    m->x->info_all(m->x->ctx);          /* set_local says it (h:1726) */
    return 1;
}

void p2_match_info(p2_match_t *m, uint64_t now, unsigned row)
{
    p2_mt_self_t me;
    p2_mt_peer_t p;
    if (row >= P2_MAX_PEERS || !m->x->peer(m->x->ctx, row, &p) || !p.state) return;
    m->x->self(m->x->ctx, &me);
    if (!(p.has_ask && same(p.ask, me.hid))) m->peer[row].hide_ask = 0;
    if (m->patch.has && !m->patch.active && same(m->patch.hid, p.hid) && !p2_match_they_ready(m, &p))
        p2_match_end_patch(m);          /* it is no longer ready */
    adopt_want(m, now, row);
    update_ready(m, now, 0);
    try_match(m, now);
}

void p2_match_dgram(p2_match_t *m, uint64_t now, unsigned row, uint8_t type, const uint8_t *body, size_t n)
{
    p2_mt_peer_t p;
    if (row >= P2_MAX_PEERS || !m->x->peer(m->x->ctx, row, &p) || !p.state) return;
    if (type == P2_MT_D_DECLINE) {                                  /* _on_decline */
        if (!m->pr->has_ask || !same(m->pr->ask, p.hid)) return;
        m->peer[row].declined_until = now + P2_MT_DECLINED_US;
        set_ask(m, now, NULL);
    } else if (type == P2_MT_D_GO) {                                /* _on_go */
        const p2_patch_t *pt = &m->patch;
        if (n < 16) return;
        if (pt->has && same(pt->hid, p.hid)) {
            /* it has not seen ours yet; a reply is never answered */
            if (get32(body + 12) == pt->theirs && !(n > 16 && body[16] == P2_MT_GO_REPLY)) {
                uint8_t out[17];
                memcpy(out, pt->my_go, 16); out[16] = P2_MT_GO_REPLY;
                m->x->send(m->x->ctx, row, P2_MT_D_GO, out, 17);
                m->go_tx++;
            }
            return;
        }
        m->peer[row].has_go = 1;
        for (int k = 0; k < 4; k++) m->peer[row].go[k] = get32(body + 4 * k);
        try_match(m, now);
    }
}

void p2_match_peer_ended(p2_match_t *m, uint64_t now, const uint8_t hid[P2_HID])
{
    if (m->patch.has && same(m->patch.hid, hid)) p2_match_end_patch(m);
    if (m->pr->has_ask && same(m->pr->ask, hid)) {
        m->pr->has_ask = 0; memset(m->pr->ask, 0, P2_HID);
        no_want(m);
    }
    if (m->pr->has_ready && same(m->pr->ready, hid)) p2_match_clear_ready(m, now, 0);
}

void p2_match_ready_changed(p2_match_t *m, uint64_t now) { update_ready(m, now, 0); }

void p2_match_local(p2_match_t *m, uint64_t now)
{
    update_ready(m, now, 1);
    m->x->info_all(m->x->ctx);
    try_match(m, now);
}

void p2_match_tick(p2_match_t *m, uint64_t now)
{
    if (m->pr->want && m->has_want_until && now >= m->want_until) {
        no_want(m);
        update_ready(m, now, 0);
    }
    try_match(m, now);
}
