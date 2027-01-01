/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the people list's rows. See p2_lobby_rows.h. Written from Rudger's helper
 * (sbhelper.py at 369c47ca); the line of each rule is given. */
#include <string.h>

#include "p2_lobby_rows.h"

#define PH_IDLE    0
#define PH_PLAYING 3
enum { LB_OFF = 0, LB_LOOKING = 1, LB_IN = 2, LB_IDLE_LEFT = 3, LB_OFFLINE = 4, LB_FULL = 5, LB_GONE_LEFT = 6 };

/* A roster console's ping, ms: the step's top (PING_STEPS, h:236), and how far past each edge a ping still shows
 * as the step it was in: 10% of the edge, 15 ms at least (PING_HOLD h:237, ping_in_step h:11888). */
#define STEPS 11
static const uint16_t STEP_TOP[STEPS] = { 50, 100, 150, 200, 250, 300, 400, 500, 1000, 2000, 0xFFFE };
static const uint16_t STEP_HOLD[STEPS] = { 15, 15, 15, 20, 25, 30, 40, 50, 100, 200, 6553 };

static int same_hid(const uint8_t *a, const uint8_t *b) { return !memcmp(a, b, P2_HID); }

static uint8_t up(uint8_t c) { return (uint8_t)(c >= 'a' && c <= 'z' ? c - 32 : c); }

static int same_name(const uint8_t *a, size_t an, const uint8_t *b, size_t bn)
{
    size_t i;
    if (an != bn) return 0;
    for (i = 0; i < an; i++)
        if (up(a[i]) != up(b[i])) return 0;
    return 1;
}

void p2_people_init(p2_people_t *t, p2_shown_t *e, size_t cap)
{
    t->e = e;
    t->cap = cap;
    memset(e, 0, cap * sizeof(*e));
}

static p2_shown_t *kept(const p2_people_t *t, const uint8_t *hid)
{
    size_t i;
    for (i = 0; i < t->cap; i++)
        if (t->e[i].used && same_hid(t->e[i].hid, hid)) return &t->e[i];
    return NULL;
}

/* The entry for that peer, made if need be: a free one, else one of a peer the peers' side no longer has. */
static p2_shown_t *keep(p2_people_t *t, const p2_links_if_t *links, const uint8_t *hid)
{
    p2_shown_t *e = kept(t, hid);
    size_t      i;
    if (e) return e;
    for (i = 0; i < t->cap && !e; i++)
        if (!t->e[i].used) e = &t->e[i];
    for (i = 0; i < t->cap && !e; i++)
        if (!links->peer_by_hid(links->ctx, t->e[i].hid)) e = &t->e[i];
    if (!e) return NULL;
    memcpy(e->hid, hid, P2_HID);
    e->used = 1;
    e->sfx = 0;
    e->step = 0xFF;
    return e;
}

/* name[:11 - 2n] + "-" + the first n bytes of the id in hex (_suffixed, h:8830). */
static size_t suffixed(const uint8_t *name, size_t len, const uint8_t *hid, unsigned n, uint8_t out[12])
{
    static const char HEX[] = "0123456789ABCDEF";
    size_t            k = len < 11 - 2 * n ? len : 11 - 2 * n;
    unsigned          i;
    memcpy(out, name, k);
    out[k++] = '-';
    for (i = 0; i < n; i++) {
        out[k++] = (uint8_t)HEX[hid[i] >> 4];
        out[k++] = (uint8_t)HEX[hid[i] & 15];
    }
    return k;
}

/* As few id bytes as keep p's shown name apart from every other name shown, or due to be (Links._suffix, h:1729). */
static uint8_t suffix_for(const p2_people_t *t, const p2_links_if_t *links, const p2_peer_t *p)
{
    const p2_self_t *me = links->self(links->ctx);
    uint8_t          own[12], own_len = me->name_len;
    unsigned         n;
    memcpy(own, me->name, sizeof(own));
    for (n = 1; n < 3; n++) {
        uint8_t          cand[12], other[12];
        size_t           cn = suffixed(p->name, p->name_len, p->hid, n, cand), on;
        const p2_peer_t *q;
        unsigned         i;
        int              taken = same_name(cand, cn, own, own_len);
        for (i = 0; !taken && (q = links->peer_at(links->ctx, i)) != NULL; i++) {
            const p2_shown_t *e;
            unsigned          qn;
            if (same_hid(q->hid, p->hid)) continue;
            if (same_name(cand, cn, q->name, q->name_len)) taken = 1;
            e = kept(t, q->hid);
            qn = e && e->sfx ? e->sfx : same_name(q->name, q->name_len, p->name, p->name_len) ? 1u : 0u;
            if (!qn) continue;
            on = suffixed(q->name, q->name_len, q->hid, qn, other);
            if (same_name(cand, cn, other, on)) taken = 1;
        }
        if (!taken) break;
    }
    return (uint8_t)n;
}

size_t p2_people_name(p2_people_t *t, const p2_links_if_t *links, const p2_peer_t *p, uint8_t out[12])
{
    p2_peer_t   me_p = *p;                  /* ours: the peers' side's pointer does not outlast the next question */
    p2_shown_t *e = kept(t, me_p.hid);
    uint8_t     sfx = e ? e->sfx : 0;
    size_t      i, n;
    if (!sfx && me_p.name_len) {            /* h:1719: a name that is ours, or another player's not gone */
        const p2_self_t *me = links->self(links->ctx);
        const p2_peer_t *q;
        int              clash = same_name(me_p.name, me_p.name_len, me->name, me->name_len);
        unsigned         k;
        for (k = 0; !clash && (q = links->peer_at(links->ctx, k)) != NULL; k++)
            clash = !same_hid(q->hid, me_p.hid) && q->state != P2_PEER_GONE &&
                    same_name(q->name, q->name_len, me_p.name, me_p.name_len);
        if (clash) {
            sfx = suffix_for(t, links, &me_p);
            e = keep(t, links, me_p.hid);
            if (e) e->sfx = sfx;
        }
    }
    if (sfx && me_p.name_len) n = suffixed(me_p.name, me_p.name_len, me_p.hid, sfx, out);
    else {
        n = me_p.name_len < 12 ? me_p.name_len : 12;
        memcpy(out, me_p.name, n);
    }
    for (i = 0; i < n; i++)
        if (out[i] >= 0x80) out[i] = '?';
    return n;
}

/* Links._row_where, h:1774. */
static void row_where(const p2_self_t *me, const p2_peer_t *p, int switching, int lobby, uint8_t *where,
                      uint32_t *game)
{
    uint8_t w = p->state == P2_PEER_LOST ? P2_W_LOST : p->state == P2_PEER_GONE ? P2_W_GONE : p->where;
    int     linked = p->state == P2_PEER_LINKED;
    int     idle = w == P2_W_CONNECTING || w == P2_W_SWITCHBOARD || w == P2_W_AWAY;
    if (w == P2_W_PLAYING && !same_hid(p->partner, me->hid)) w = P2_W_WITH_OTHER;
    *where = w;
    *game = p->game;
    if (lobby && linked && (p->xflags & P2_X_RETURNING)) {
        *where = p->xflags & P2_X_RECONNECTING ? P2_W_RECONNECTING : P2_W_RETURNING;
        *game = 0;
    } else if (lobby && linked && (p->xflags & P2_X_RECONNECTING) && idle) {
        *where = P2_W_RECONNECTING;
        *game = 0;
    } else if (lobby && linked && (p->lflags & P2_L_LOADING) && idle) {
        *where = P2_W_LOADING;
        *game = p->pick ? p->pick : p->want ? p->want : p->game;
    } else if (switching && p->pick && idle) {
        *where = P2_W_SWITCHING;
        *game = p->pick;
    } else if (lobby && w == P2_W_SWITCHBOARD && (p->lflags & P2_L_IDLE)) {
        *where = P2_W_IDLE;
    }
}

void p2_people_status(const p2_links_if_t *links, const p2_rooms_view_t *rooms, const uint8_t hid[P2_HID],
                      int switching, uint8_t *where, uint32_t *game)
{
    const p2_self_t *me = links->self(links->ctx);
    uint8_t          h[P2_HID];
    uint16_t         away;
    p2_room_fact_t   r;
    memcpy(h, hid, P2_HID);
    if (same_hid(h, me->hid)) {
        if (me->returning) {
            *where = P2_W_RETURNING;
            *game = 0;
            return;
        }
        *where = me->lobby_on && me->where == P2_W_SWITCHBOARD && !me->present ? P2_W_AWAY : me->where;  /* h:1665 */
        *game = me->game;
        if (me->loading) {
            *where = P2_W_LOADING;
            *game = me->want ? me->want : me->game;
            return;
        }
        away = me->absent;
    } else {
        const p2_peer_t *p = links->peer_by_hid(links->ctx, h);
        if (!p) {
            *where = P2_W_OFFLINE;
            *game = 0;
            return;
        }
        away = p->absent;
        row_where(me, p, switching, 1, where, game);
    }
    if (*where == P2_W_AWAY || *where == P2_W_RECONNECTING) {
        *where = away < P2_AWAY_GRACE_S ? P2_W_RECONNECTING : P2_W_OFFLINE;
        *game = 0;
        return;
    }
    if (*where == P2_W_LOST) {
        *where = P2_W_OFFLINE;
        *game = 0;
        return;
    }
    if (*where != P2_W_CONNECTING && *where != P2_W_SWITCHBOARD && *where != P2_W_IDLE) return;
    if (!rooms->room_of(rooms->ctx, h, &r)) return;
    if (r.has_start && r.phase != PH_IDLE && r.included && (r.phase != PH_PLAYING || *game == r.start_game) &&
        !r.played) {
        *where = P2_W_LOADING;
        *game = r.game;
        return;
    }
    *where = P2_W_IN_ROOM;
    *game = rooms->handle ? rooms->handle(rooms->ctx, r.rid) : r.handle;
}

/* Links._they_ready, h:2986. */
static int they_ready(const p2_self_t *me, const p2_peer_t *p)
{
    if (p->state != P2_PEER_LINKED) return 0;
    return (p->where == P2_W_SWITCHBOARD && p->ready_for_us) ||
           (p->where == P2_W_PLAYING && same_hid(p->partner, me->hid));
}

uint8_t p2_people_partner(const p2_links_if_t *links, const p2_rooms_view_t *rooms)
{
    const p2_self_t *me = links->self(links->ctx);
    const p2_peer_t *p;
    uint8_t          mate[P2_HID];
    if (me->want && rooms->mate(rooms->ctx, mate)) {
        p = links->peer_by_hid(links->ctx, mate);
        return p && p->state == P2_PEER_LINKED ? p->idx : 0;
    }
    if (!me->has_ask) return 0;
    p = links->peer_by_hid(links->ctx, me->ask);
    return p && p->state == P2_PEER_LINKED && p->has_ask && same_hid(p->ask, me->hid) ? p->idx : 0;
}

uint8_t p2_people_lobby_state(const p2_self_t *me)
{
    if (!me->lobby_on) return LB_OFF;
    if (!me->online) return LB_OFFLINE;
    if (me->idle_left) return LB_IDLE_LEFT;
    if (me->gone_left) return LB_GONE_LEFT;
    if (!me->in_lobby) return LB_OFF;
    if (me->full) return LB_FULL;
    return me->looking ? LB_LOOKING : LB_IN;
}

/* Links.ping_stepped, h:1654: the step moves only once the ping has left it by its hold. */
static uint16_t ping_stepped(p2_people_t *t, const p2_links_if_t *links, const uint8_t *hid, uint16_t ms)
{
    p2_shown_t *e = ms == P2_PING_UNKNOWN ? kept(t, hid) : keep(t, links, hid);
    uint8_t     i = e ? e->step : 0xFF;
    if (ms == P2_PING_UNKNOWN) {
        if (e) e->step = 0xFF;
        return ms;
    }
    if (i < STEPS) {
        uint16_t lo = i ? STEP_TOP[i - 1] : 0, hold = i ? STEP_HOLD[i - 1] : 15;
        if (!((int32_t)ms > (int32_t)lo - hold && (uint32_t)ms <= (uint32_t)STEP_TOP[i] + STEP_HOLD[i])) i = 0xFF;
    }
    if (i >= STEPS)
        for (i = 0; ms > STEP_TOP[i]; i++) {}
    if (e) e->step = i;
    return STEP_TOP[i];
}

int p2_people_row(p2_people_t *t, const p2_links_if_t *links, const p2_rooms_view_t *rooms, const p2_view_t *v,
                  unsigned i, uint64_t now_us, p2_person_t *out)
{
    p2_self_t        me = *links->self(links->ctx);
    const p2_peer_t *q;
    p2_peer_t        p;
    unsigned         k, seen = 0;
    int              found = 0, ready, asked, partner;
    for (k = 0; !found && (q = links->peer_at(links->ctx, k)) != NULL; k++)     /* Links.shown, h:1766 */
        if (!(q->lflags & P2_L_LEFT) && seen++ == i) {
            p = *q;
            found = 1;
        }
    if (!found) return 0;
    memset(out, 0, sizeof(*out));
    out->idx = p.idx;
    if (v->lobby && v->status) p2_people_status(links, rooms, p.hid, v->switching, &out->where, &out->game);
    else {              /* an older menu reads 12 and 13 as the lobby and 11 not at all (h:1928) */
        row_where(&me, &p, v->switching, v->lobby, &out->where, &out->game);
        if (out->where == P2_W_RECONNECTING) out->where = P2_W_RETURNING;
    }
    ready = me.has_ready && same_hid(me.ready_for, p.hid);
    asked = me.has_ask && same_hid(me.ask, p.hid);
    if (v->lobby) {
        partner = p2_people_partner(links, rooms) == p.idx && p.state == P2_PEER_LINKED;
        out->mine = (uint8_t)((asked ? P2_R_ASKED : 0) | (partner ? P2_R_PARTNER : 0) | (ready ? P2_R_READY : 0));
        out->theirs = (uint8_t)((p.has_ask && same_hid(p.ask, me.hid) && !p.hide_ask ? P2_R_THEY_ASKED : 0) |
                                (now_us < p.declined_until_us ? P2_R_DECLINED : 0) |
                                (they_ready(&me, &p) ? P2_R_THEY_READY : 0));
    } else {
        out->mine = (uint8_t)(ready || asked);
        out->theirs = (uint8_t)(they_ready(&me, &p) ||
                                (p.state == P2_PEER_LINKED && p.has_ask && same_hid(p.ask, me.hid)));
    }
    out->name_len = (uint8_t)p2_people_name(t, links, &p, out->name);
    out->ping = p.state == P2_PEER_LINKED ? p.rtt_ms : P2_PING_UNKNOWN;            /* Links.ping_ms, h:1648 */
    out->ping_step = v->roster && v->pings ? ping_stepped(t, links, p.hid, out->ping) : P2_PING_UNKNOWN;
    return 1;
}
