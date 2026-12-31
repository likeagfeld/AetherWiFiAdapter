/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the links to the other helpers, after Rudger's helper (sbhelper.py, class Links).
 * Each function names the one it follows; (h:N) is a line of the reference at 369c47ca. See p2_links.h. */
#include <string.h>
#include "p2_links.h"

#define T(now) ((uint32_t)(now))
static const uint8_t ZERO8[8] = { 0 };

static int32_t ago(uint32_t now, uint32_t t) { return (int32_t)(now - t); }
static void introduce(p2_links_t *l, p2_lpeer_t *n);
static void wipe(void *p, size_t n) { volatile uint8_t *v = (volatile uint8_t *)p; while (n--) *v++ = 0; }
static int addr_eq(const p2_addr_t *a, const p2_addr_t *b) { return !memcmp(a->ip, b->ip, 4) && a->port == b->port; }
static void ev(p2_links_t *l, int what, int peer, const void *arg) { if (l->cb.event) l->cb.event(l->cb.ctx, what, peer, arg); }
static int row_of(const p2_links_t *l, const p2_lpeer_t *p) { return (int)(p - l->peers); }
static uint8_t up(uint8_t c) { return (c >= 'a' && c <= 'z') ? (uint8_t)(c - 32) : c; }

/* ---- small tables ---- */

int p2_links_find(const p2_links_t *l, const uint8_t hid[P2_HID]) {
    for (int k = 0; k < P2_MAX_PEERS; k++)
        if (l->peers[k].state != P2_PS_FREE && !memcmp(l->peers[k].hid, hid, P2_HID)) return k;
    return -1;
}

static p2_lpeer_t *peer_by(p2_links_t *l, const uint8_t *hid) {
    int r = p2_links_find(l, hid);
    return r < 0 ? NULL : &l->peers[r];
}

int p2_links_full(const p2_links_t *l) {                           /* full (h:1975) */
    int n = 0;
    for (int k = 0; k < P2_MAX_PEERS; k++) n += l->peers[k].state != P2_PS_FREE && l->peers[k].state != P2_PS_GONE;
    return n >= P2_MAX_PEERS;
}

static int household(const p2_links_t *l, const p2_lpeer_t *p) {   /* _household_peer (h:3551) */
    return (p->flags & P2_PF_MEMBERS) && (p->flags & P2_PF_EXT_IP) && l->has_ext && !memcmp(p->ext_ip, l->ext.ip, 4) &&
           p->state == P2_PS_LINKED;
}
int p2_links_house_blocked(const p2_links_t *l) {                  /* _house_blocked (h:3566) */
    for (int k = 0; k < P2_MAX_PEERS; k++) {
        const p2_lpeer_t *p = &l->peers[k];
        if (household(l, p) && !(p->lflags & P2_L_PRESENT) && p->absent < P2_HOUSE_BLOCK_S) return 1;
    }
    return 0;
}
int p2_links_house_ok(const p2_links_t *l) {                       /* _house_ok (h:3555) */
    if (p2_links_house_blocked(l)) return 0;
    for (int k = 0; k < P2_MAX_PEERS; k++) {
        const p2_lpeer_t *p = &l->peers[k];
        if (household(l, p) && (p->lflags & (P2_L_LOBBY | P2_L_PRESENT | P2_L_FULL)) == (P2_L_LOBBY | P2_L_PRESENT) &&
            memcmp(p->hid, l->hid, P2_HID) < 0) return 0;
    }
    return 1;
}

static int tri(int a, int b) { return a < b ? b * (b - 1) / 2 + a : a * (a - 1) / 2 + b; }

static void free_row(p2_links_t *l, int r) {
    int at = -1;
    ev(l, P2_LK_FORGOT, r, NULL);
    wipe(&l->peers[r], sizeof l->peers[r]);
    for (int k = 0; k < l->n_order; k++) if (l->order[k] == r) at = k;
    if (at >= 0) {
        memmove(l->order + at, l->order + at + 1, (size_t)(l->n_order - at - 1));
        l->n_order--;
    }
    for (int k = 0; k < P2_MAX_PEERS; k++) if (k != r) l->pair_flags[tri(k, r)] = 0;
    for (int k = 0; k < P2_INTROS_MAX; k++) if (l->intros[k].used && l->intros[k].peer == r) l->intros[k].used = 0;
}

static p2_recent_t *recent_of(p2_links_t *l, const uint8_t *hid) {
    for (int k = 0; k < P2_RECENT_MAX; k++)
        if (l->recent[k].used && !memcmp(l->recent[k].hid, hid, P2_HID)) return &l->recent[k];
    return NULL;
}
static int is_recent(const p2_recent_t *r, uint32_t now) {         /* _is_recent (h:1262) */
    return r != NULL && (uint32_t)(now - r->seen) < P2_RECENT_MS;
}

static p2_hs_t *hs_of(p2_links_t *l, const uint8_t *hid) {
    for (int k = 0; k < P2_HS_MAX; k++)
        if ((l->hs[k].flags & (P2_HS_USED | P2_HS_OLD)) == P2_HS_USED && !memcmp(l->hs[k].hid, hid, P2_HID)) return &l->hs[k];
    return NULL;
}
static p2_hs_t *first_of(p2_links_t *l, const uint8_t *hid) {      /* firsts, where it is not the one hs_of gives */
    for (int k = 0; k < P2_HS_MAX; k++)
        if ((l->hs[k].flags & P2_HS_OLD) && !memcmp(l->hs[k].hid, hid, P2_HID)) return &l->hs[k];
    return NULL;
}
static void hs_free(p2_hs_t *h) { wipe(h, sizeof *h); }
static p2_hs_t *hs_back(p2_links_t *l, p2_hs_t *first) {           /* hs[hid] = firsts[hid] */
    p2_hs_t *h = hs_of(l, first->hid);
    if (h) hs_free(h);
    first->flags &= (uint8_t)~P2_HS_OLD;
    return first;
}
/* First contact and an introduction may reach the same two helpers at once: the lower helper id keeps the one it
 * heard first, for a moment, and the other follows, so both end on one key (_keeps). */
static int keeps(const p2_links_t *l, const p2_hs_t *h, uint32_t now) {
    return memcmp(l->hid, h->hid, P2_HID) < 0 && (h->flags & (P2_HS_PUB | P2_HS_VOUCH)) &&
           (uint16_t)((uint16_t)now - h->t) < P2_HS_KEEP_MS;
}

/* The helper's Handshake(key, n): the one for that id, replacing what was there. n NULL: a new nonce. When the
 * table is full an exchange that is not a first contact or an introduction gives way, the one of a helper we
 * neither hold nor remember first (it only loses its nonce: its next HELLO starts over). A first contact's that
 * another kind replaces stays, as the last first contact; P2_HS_OLD in flags: made as that, beside the one there. */
static p2_hs_t *hs_new(p2_links_t *l, const uint8_t *hid, const uint8_t *key, const uint8_t *n, uint8_t flags,
                       uint32_t until) {
    p2_hs_t *h = hs_of(l, hid), *old = NULL, *idle = NULL;
    uint8_t k32[P2_KEY_LEN], n8[P2_NONCE_LEN];
    memcpy(k32, key, P2_KEY_LEN);                                  /* key may lie in the row we are about to take */
    if (n) memcpy(n8, n, P2_NONCE_LEN); else l->cb.rand(l->cb.ctx, n8, P2_NONCE_LEN);
    if (flags & P2_HS_PUB) {
        p2_hs_t *first = first_of(l, hid);
        if (first) hs_free(first);
        if (flags & P2_HS_OLD) h = NULL;
    } else if (h != NULL && (h->flags & P2_HS_PUB)) { h->flags |= P2_HS_OLD; h = NULL; }
    for (int k = 0; h == NULL && k < P2_HS_MAX; k++) if (!(l->hs[k].flags & P2_HS_USED)) h = &l->hs[k];
    for (int k = 0; h == NULL && k < P2_HS_MAX; k++) {
        p2_hs_t *c = &l->hs[k];
        p2_lpeer_t *p;
        if (c->flags & (P2_HS_PUB | P2_HS_VOUCH)) continue;
        if (old == NULL || (int16_t)(old->age - c->age) > 0) old = c;
        p = peer_by(l, c->hid);
        if ((p == NULL || p->state == P2_PS_GONE) && recent_of(l, c->hid) == NULL &&
            (idle == NULL || (int16_t)(idle->age - c->age) > 0)) idle = c;
    }
    if (h == NULL) h = idle ? idle : old;
    if (h != NULL) {
        memset(h, 0, sizeof *h);
        h->flags = (uint8_t)(P2_HS_USED | flags);
        memcpy(h->hid, hid, P2_HID); memcpy(h->key, k32, P2_KEY_LEN); memcpy(h->n, n8, P2_NONCE_LEN);
        h->until = until; h->age = (uint16_t)++l->age;
    }
    wipe(k32, sizeof k32);
    return h;
}

static void forget_recent(p2_links_t *l, const uint8_t *hid) {     /* _forget_recent (h:1266) */
    p2_hs_t *h = hs_of(l, hid), *first = first_of(l, hid);
    p2_recent_t *r = recent_of(l, hid);
    if (h) hs_free(h);
    if (first) hs_free(first);
    if (r) { wipe(r, sizeof *r); ev(l, P2_LK_SAVE, -1, NULL); }
}

static void save_state(p2_links_t *l, uint32_t now) {              /* _save_state (h:1354): the linked, newest 16 */
    for (int i = 0; i < l->n_order; i++) {
        p2_lpeer_t *p = &l->peers[l->order[i]];
        p2_recent_t *r, *oldest = NULL;
        if (p->state != P2_PS_LINKED) continue;
        r = recent_of(l, p->hid);
        for (int k = 0; r == NULL && k < P2_RECENT_MAX; k++) if (!l->recent[k].used) r = &l->recent[k];
        if (r == NULL) {
            for (int k = 0; k < P2_RECENT_MAX; k++)
                if (oldest == NULL || ago(oldest->seen, l->recent[k].seen) > 0) oldest = &l->recent[k];
            r = oldest;
            r->has_next = 0;
        }
        if (!r->used || memcmp(r->hid, p->hid, P2_HID)) r->has_next = 0;
        r->used = 1; r->played = (p->flags & P2_PF_PLAYED) != 0;
        memcpy(r->hid, p->hid, P2_HID); r->addr = p->addr; r->ext_port = p->ext_port;
        memcpy(r->token, p->token, P2_KEY_LEN);
        r->name_len = p->name_len; memcpy(r->name, p->name, P2_NAME_MAX);
        r->seen = now;
    }
    ev(l, P2_LK_SAVE, -1, NULL);
}

int p2_links_recent_put(p2_links_t *l, uint64_t now, const p2_recent_t *in) {
    p2_recent_t *r = recent_of(l, in->hid);
    (void)now;
    for (int k = 0; r == NULL && k < P2_RECENT_MAX; k++) if (!l->recent[k].used) r = &l->recent[k];
    if (r == NULL) return -1;
    *r = *in;
    r->used = 1; r->has_next = 0;
    return 0;
}

static int hung_up(const p2_links_t *l, const uint8_t *hid, uint32_t now) {
    for (int k = 0; k < P2_HUNG_MAX; k++)
        if (l->hung[k].used && !memcmp(l->hung[k].hid, hid, P2_HID)) return ago(now, l->hung[k].until) < 0;
    return 0;
}

/* ---- member ids ---- */

static int id_find(const p2_links_t *l, const uint8_t *hid) {
    for (int k = 0; k < P2_IDS_MAX; k++)
        if (((l->ids_used >> k) & 1) && !memcmp(l->ids[k], hid, P2_HID)) return k;
    return -1;
}
static int id_add(p2_links_t *l, const uint8_t *hid, uint64_t keep) {
    int k = id_find(l, hid);
    if (k >= 0) return k;
    if (l->ids_used == ~(uint64_t)0) {                             /* full: the rows no peer's list names go */
        uint64_t named = keep;
        for (int r = 0; r < P2_MAX_PEERS; r++) if (l->peers[r].state != P2_PS_FREE) named |= l->peers[r].members;
        l->ids_used = named;
    }
    for (k = 0; k < P2_IDS_MAX; k++)
        if (!((l->ids_used >> k) & 1)) {
            l->ids_used |= (uint64_t)1 << k;
            memcpy(l->ids[k], hid, P2_HID);
            return k;
        }
    l->stats.ids_full++;
    return -1;
}

/* ---- sending ---- */

static void hello_to(p2_links_t *l, const p2_addr_t *to, const uint8_t *n, const uint8_t *echo, const uint8_t *key,
                     uint8_t flags, uint16_t target) {             /* _hello (h:1577) */
    int len, first = flags & P2_HELLO_FIRST;
    if (first && !l->have_pub) return;
    len = p2_hello_build(l->hid, P2_HELPER_VERSION, flags, target, l->has_ext ? l->ext.port : 0, n,
                         echo ? echo : ZERO8, first ? l->dh_pub : NULL, key, l->tx, sizeof l->tx);
    if (len > 0) { l->cb.send(l->cb.ctx, to, l->tx, (size_t)len); l->stats.hello_tx++; }
}
static void hello(p2_links_t *l, const p2_addr_t *to, const uint8_t *n, const uint8_t *echo, const uint8_t *key,
                  int first, int reply) {
    hello_to(l, to, n, echo, key, (uint8_t)((reply ? P2_HELLO_REPLY : 0) | (first ? P2_HELLO_FIRST : 0)), 0);
}

/* ---- the home network: the setting (h:1385-1445) ---- */

static void save_state(p2_links_t *l, uint32_t now);
static int house_mode(const p2_links_t *l) { return l->house_forced ? P2_HOUSE_AUTO : l->house; }
static const uint8_t *house_ip(const p2_links_t *l) {             /* _house_ip (h:1399) */
    return l->has_ext ? l->ext.ip : l->has_house_ip ? l->house_ip : NULL;
}
/* The setting forbids a new link at a: a LAN address, or (home) our own public one (_path_blocked, h:1403) */
static int path_blocked(const p2_links_t *l, const p2_addr_t *a) {
    int mode = house_mode(l);
    const uint8_t *ip = house_ip(l);
    if (mode == P2_HOUSE_INTERNET) return p2_ip_private(a->ip);
    return mode == P2_HOUSE_HOME && ip != NULL && !memcmp(a->ip, ip, 4);
}
/* Seconds until the public path is tried again after it did not answer from inside this house (h:1408) */
static uint32_t house_inside(p2_links_t *l, uint32_t now) {
    const uint8_t *ip = house_ip(l);
    uint32_t left;
    if (!l->has_dead) return 0;
    if (ip != NULL && memcmp(ip, l->dead_ip, 4)) { l->has_dead = 0; save_state(l, now); return 0; }
    left = l->dead_wall + P2_HOUSE_RETRY_S - l->wall;
    return left <= P2_HOUSE_RETRY_S ? left : 0;                    /* past it, or a clock that went back */
}
/* Automatic puts the public path first (_house_first, h:1428) */
static int house_first(p2_links_t *l, uint32_t now) {
    const uint8_t *ip;
    if (house_mode(l) != P2_HOUSE_AUTO || house_inside(l, now)) return 0;
    ip = house_ip(l);
    if (ip != NULL) return !p2_ip_private(ip);
    if (!l->stun_host) return 0;
    if (l->has_house_stun && (!l->in_lobby || ago(l->house_stun, l->lan_since) >= 0))
        return (uint32_t)(now - l->house_stun) < P2_HOUSE_PUBLIC_MS;
    return l->in_lobby && (uint32_t)(now - l->lan_since) < P2_HOUSE_PUBLIC_MS;
}
static int house_early(p2_links_t *l, uint32_t since, uint32_t now) {   /* _house_early (h:1441) */
    return ago(now, since) < P2_HOUSE_PUBLIC_MS && house_first(l, now);
}
/* HELLO broadcast on our LAN for the helper whose public port is target (_lan_hello, h:3331) */
static void lan_hello(p2_links_t *l, uint16_t target, const uint8_t *n, const uint8_t *key, int first) {
    uint16_t ports[P2_LAN_PORTS_MAX + P2_BCAST_PORTS_MAX + 1];
    int np = 0;
    p2_addr_t to;
    for (int k = 0; k < l->n_lan_ports + l->n_bcast_ports + 1; k++) {
        uint16_t port = k < l->n_lan_ports ? l->lan_ports[k] : k < l->n_lan_ports + l->n_bcast_ports ? l->bcast_ports[k - l->n_lan_ports] : target;
        int dup = 0;
        for (int j = 0; j < np; j++) dup |= ports[j] == port;
        if (!dup) ports[np++] = port;
    }
    memcpy(to.ip, l->lan_addr, 4);
    for (int k = 0; k < np; k++) {
        to.port = ports[k];
        hello_to(l, &to, n, NULL, key, first ? P2_HELLO_FIRST : 0, target);
        l->stats.lan_tx++;
    }
}

static int send_on(p2_links_t *l, p2_lpeer_t *p, uint8_t type, const uint8_t *body, size_t n, uint8_t *buf, size_t cap) {
    int len;                                                       /* _send (h:1569) */
    if (!(p->flags & P2_PF_SESS)) return -1;
    len = p2_dgram_seal(&p->s, type, l->hid, body, n, buf, cap);
    if (len > 0) l->cb.send(l->cb.ctx, &p->addr, buf, (size_t)len);
    return len;
}

int p2_links_send(p2_links_t *l, int peer, uint8_t type, const uint8_t *body, size_t n, uint8_t *buf, size_t cap) {
    if (peer < 0 || peer >= P2_MAX_PEERS || l->peers[peer].state == P2_PS_FREE) return -1;
    return send_on(l, &l->peers[peer], type, body, n, buf, cap);
}

static void info(p2_links_t *l, p2_lpeer_t *p, uint32_t now) {      /* _info (h:1585) */
    p2_info_t i;
    uint8_t members[P2_MEMBERS_MAX * P2_HID];
    const p2_local_t *L = &l->local;
    int n = 0, linked = 0, len;
    memset(&i, 0, sizeof i);
    i.seq = ++l->info_seq;
    i.where = L->where; i.game = L->game; i.epoch = L->epoch;
    i.name_len = L->name_len; i.name = L->name; i.title_len = L->title_len; i.title = L->title;
    if (p->ver >= 6) { if (L->has_ready) { i.n_ready = 1; i.ready = L->ready; } }
    else if (L->has_ask) { i.n_ready = 1; i.ready = L->ask; }      /* an older helper reads it as READY in its game */
    memcpy(i.partner, L->partner, P2_HID); i.pick = L->pick;
    for (int k = 0; k < l->n_order && n < P2_MAX_PEERS; k++) {
        const p2_lpeer_t *q = &l->peers[l->order[k]];
        if (q->state == P2_PS_LINKED && (q->flags & P2_PF_SESS)) memcpy(members + P2_HID * n++, q->hid, P2_HID);
    }
    linked = n;
    for (uint32_t done = 0;;) {                                    /* then those we hung up on, oldest first */
        int best = -1, dup = 0;
        for (int k = 0; k < P2_HUNG_MAX; k++)
            if (l->hung[k].used && l->hung[k].order > done && (best < 0 || l->hung[k].order < l->hung[best].order)) best = k;
        if (best < 0 || n - linked >= P2_MAX_PEERS) break;
        done = l->hung[best].order;
        if (ago(now, l->hung[best].until) >= 0) continue;
        for (int k = 0; k < linked; k++) dup |= !memcmp(members + P2_HID * k, l->hung[best].hid, P2_HID);
        if (!dup) memcpy(members + P2_HID * n++, l->hung[best].hid, P2_HID);
    }
    i.n_members = (uint8_t)n; i.members = members;
    i.lflags = (uint8_t)((L->lflags & ~P2_L_FULL) | (p2_links_full(l) ? P2_L_FULL : 0));
    if (l->decline) i.lflags |= P2_L_FULL;                         /* in a game, and another can be the door */
    i.absent = L->absent;
    if (L->away_counts) {
        uint32_t s = (uint32_t)ago(now, L->away_since) / 1000u;
        i.absent = ago(now, L->away_since) < 0 ? 0 : s > P2_ABSENT_NEVER - 1u ? (uint16_t)(P2_ABSENT_NEVER - 1u) : (uint16_t)s;
    }
    if (l->has_ext) { memcpy(i.ext_ip, l->ext.ip, 4); i.ext_port = l->ext.port; }
    if (L->has_ask) memcpy(i.ask, L->ask, P2_HID);
    i.want = L->want; i.want_t = L->want_t; i.games_gen = L->games_gen;
    i.stamp = now ? now : 1;                                       /* _ms: never 0 */
    i.echo = p->echo;
    if (p->echo) { uint32_t h = now - p->echo_at; i.hold = h > 0xFFFF ? 0xFFFF : (uint16_t)h; }
    i.xflags = L->xflags;
    i.conn = L->conn; i.line4 = L->line_ms > 1020 ? 255 : (uint8_t)((L->line_ms + 3u) / 4u);
    len = p2_info_build(&i, l->body, sizeof l->body);
    if (len > 0) send_on(l, p, P2_D_INFO, l->body, (size_t)len, l->tx, sizeof l->tx);
    l->stats.info_tx++;
    p->next_info = now + P2_INFO_MS;
}

static void info_all(p2_links_t *l, uint32_t now) {                /* _info_all (h:1700) */
    for (int k = 0; k < l->n_order; k++) {
        p2_lpeer_t *p = &l->peers[l->order[k]];
        if (p->state == P2_PS_LINKED || p->state == P2_PS_LOST) info(l, p, now);
    }
}

static void bye(p2_links_t *l, p2_lpeer_t *p, uint8_t reason) {     /* _bye (h:1695) */
    for (int k = 0; k < 3; k++) send_on(l, p, P2_D_BYE, &reason, 1, l->tx, sizeof l->tx);
    l->stats.bye_tx += 3;
}

/* ---- names (shown_name h:1717, _suffix h:1729, adopt_name h:1743) ---- */

static int suffixed(const uint8_t *name, int len, const uint8_t *hid, int nb, uint8_t out[P2_NAME_MAX]) {
    static const char HEX[] = "0123456789ABCDEF";
    int keep = 11 - 2 * nb, o;
    if (len < keep) keep = len;
    memcpy(out, name, (size_t)keep);
    o = keep;
    out[o++] = '-';
    for (int k = 0; k < nb; k++) { out[o++] = (uint8_t)HEX[hid[k] >> 4]; out[o++] = (uint8_t)HEX[hid[k] & 15]; }
    return o;
}
static int same_upper(const uint8_t *a, int an, const uint8_t *b, int bn) {
    if (an != bn) return 0;
    for (int k = 0; k < an; k++) if (up(a[k]) != up(b[k])) return 0;
    return 1;
}
static uint8_t suffix_for(p2_links_t *l, const p2_lpeer_t *p) {
    uint8_t mine[P2_NAME_MAX], theirs[P2_NAME_MAX];
    int nb;
    for (nb = 1; nb < 3; nb++) {
        int ml = suffixed(p->name, p->name_len, p->hid, nb, mine), taken;
        taken = same_upper(mine, ml, l->local.name, l->local.name_len);
        for (int k = 0; !taken && k < P2_MAX_PEERS; k++) {
            const p2_lpeer_t *q = &l->peers[k];
            int qs;
            if (q->state == P2_PS_FREE || q == p) continue;
            if (same_upper(mine, ml, q->name, q->name_len)) { taken = 1; break; }
            qs = q->sfx ? q->sfx : (same_upper(q->name, q->name_len, p->name, p->name_len) ? 1 : 0);
            if (qs) taken = same_upper(mine, ml, theirs, suffixed(q->name, q->name_len, q->hid, qs, theirs));
        }
        if (!taken) break;
    }
    return (uint8_t)nb;
}
int p2_links_shown_name(p2_links_t *l, int peer, uint8_t out[P2_NAME_MAX]) {
    p2_lpeer_t *p = &l->peers[peer];
    if (!p->sfx && p->name_len) {
        int same = same_upper(p->name, p->name_len, l->local.name, l->local.name_len);
        for (int k = 0; !same && k < P2_MAX_PEERS; k++) {
            const p2_lpeer_t *q = &l->peers[k];
            same = q != p && q->state != P2_PS_FREE && q->state != P2_PS_GONE &&
                   same_upper(p->name, p->name_len, q->name, q->name_len);
        }
        if (same) p->sfx = suffix_for(l, p);
    }
    if (p->sfx && p->name_len) return suffixed(p->name, p->name_len, p->hid, p->sfx, out);
    memcpy(out, p->name, p->name_len);
    return p->name_len;
}
/* A new peer named by its introducer: "NAME-1A2B" with our id bytes is its name and suffix, else the name whole. */
static void adopt_name(p2_lpeer_t *p, const uint8_t *shown, int len) {
    uint8_t again[P2_NAME_MAX];
    int dash = -1, nb;
    memcpy(p->name, shown, (size_t)len); p->name_len = (uint8_t)len;
    for (int k = 0; k < len; k++) if (shown[k] == '-') dash = k;
    if (dash < 1) return;
    nb = (len - dash - 1) / 2;
    if ((len - dash - 1) % 2 || nb < 1 || nb > 3) return;
    if (suffixed(shown, dash, p->hid, nb, again) != len || memcmp(again, shown, (size_t)len)) return;
    p->sfx = (uint8_t)nb; p->name_len = (uint8_t)dash;
}

/* ---- strikes (h:2434-2469) ---- */

static const p2_cand_t *loose_candidate(const p2_links_t *l, const p2_addr_t *a, uint16_t ext_port) {
    const p2_cand_t *hit = NULL;                                   /* _loose_candidate (h:2507) */
    int n = 0;
    if (p2_ip_private(a->ip)) return NULL;
    for (int k = 0; k < P2_CANDS_MAX; k++)
        if (l->cands[k].used && !memcmp(l->cands[k].addr.ip, a->ip, 4) && l->cands[k].addr.port == ext_port) { hit = &l->cands[k]; n++; }
    return n == 1 ? hit : NULL;
}
static int known(const p2_links_t *l, const p2_addr_t *a) {        /* _known (h:2436) */
    for (int k = 0; k < P2_MAX_PEERS; k++)
        if (l->peers[k].state != P2_PS_FREE && l->peers[k].state != P2_PS_GONE && addr_eq(&l->peers[k].addr, a)) return 1;
    for (int k = 0; k < P2_CANDS_MAX; k++) if (l->cands[k].used && addr_eq(&l->cands[k].addr, a)) return 1;
    for (int k = 0; k < P2_VOUCH_MAX; k++) if (l->vouch[k].used && addr_eq(&l->vouch[k].addr, a)) return 1;
    for (int k = 0; k < P2_RECENT_MAX; k++) if (l->recent[k].used && addr_eq(&l->recent[k].addr, a)) return 1;
    return 0;
}
static p2_strike_t *strike_of(p2_links_t *l, const uint8_t *ip) {
    for (int k = 0; k < P2_STRIKES_MAX; k++) if (l->strikes[k].used && !memcmp(l->strikes[k].ip, ip, 4)) return &l->strikes[k];
    return NULL;
}
static int ignoring(p2_links_t *l, const p2_addr_t *a, uint32_t now) {   /* _ignoring (h:2446) */
    const p2_strike_t *e = strike_of(l, a->ip);
    if (e == NULL || !e->has_until || ago(now, e->until) >= 0 || known(l, a)) return 0;
    l->stats.blocked++;
    return 1;
}
static void strike(p2_links_t *l, const p2_addr_t *a, uint32_t now, uint16_t ext_port) {   /* _strike (h:2453) */
    p2_strike_t *e;
    int over;
    if (known(l, a) || (ext_port && loose_candidate(l, a, ext_port))) return;
    if (l->held_known) return;                                     /* known when its HELLO came, before its key was made */
    e = strike_of(l, a->ip);
    over = e != NULL && (!e->has_until || ago(now, e->until) >= 0);
    if (e == NULL || (ago(now, e->first) > P2_STRIKE_WINDOW_MS && over)) {
        if (e == NULL) {                                           /* a free row, else the oldest not blocked, else the oldest */
            p2_strike_t *old = NULL, *oldb = NULL;
            for (int k = 0; e == NULL && k < P2_STRIKES_MAX; k++) if (!l->strikes[k].used) e = &l->strikes[k];
            for (int k = 0; e == NULL && k < P2_STRIKES_MAX; k++) {
                p2_strike_t *c = &l->strikes[k];
                if (c->has_until && ago(now, c->until) < 0) { if (oldb == NULL || ago(oldb->first, c->first) > 0) oldb = c; }
                else if (old == NULL || ago(old->first, c->first) > 0) old = c;
            }
            if (e == NULL) e = old ? old : oldb;
        }
        memset(e, 0, sizeof *e);
        e->used = 1; memcpy(e->ip, a->ip, 4); e->first = now;
        over = 1;
    }
    e->n++;
    l->stats.struck++;
    if (e->n >= P2_STRIKES && over) { e->n = 0; e->first = now; e->has_until = 1; e->until = now + P2_STRIKE_BLOCK_MS; }
}

static int dh_ok(p2_links_t *l, const uint8_t *ip, uint32_t now) { /* _dh_ok (h:2478) */
    int total = 0, same = 0, slot = -1;
    for (int k = 0; k < P2_DH_GLOBAL_MAX; k++) {
        if (l->dh_starts[k].used && (uint32_t)(now - l->dh_starts[k].t) >= P2_DH_WINDOW_MS) l->dh_starts[k].used = 0;
        if (!l->dh_starts[k].used) { slot = k; continue; }
        total++; same += !memcmp(l->dh_starts[k].ip, ip, 4);
    }
    if (total >= P2_DH_GLOBAL_MAX || same >= P2_DH_IP_MAX || slot < 0) return 0;
    l->dh_starts[slot].used = 1; l->dh_starts[slot].t = now; memcpy(l->dh_starts[slot].ip, ip, 4);
    return 1;
}

/* ---- HELLO ---- */

/* The matchmaker's answer, or that helper on our own LAN (one NAT, no hairpin) (_first_candidate, h:2499) */
static p2_cand_t *first_candidate(p2_links_t *l, const p2_addr_t *a, uint16_t ext_port) {
    int lan = p2_ip_private(a->ip);
    for (int k = 0; k < P2_CANDS_MAX; k++) {
        p2_cand_t *c = &l->cands[k];
        if (c->used && (addr_eq(&c->addr, a) || (lan && c->lan_target && c->lan_target == ext_port))) return c;
    }
    return NULL;
}
static p2_cand_t *cand_new(p2_links_t *l, const p2_addr_t *addr, uint32_t now, uint16_t lan_target) {
    p2_cand_t *c = NULL;
    for (int k = 0; c == NULL && k < P2_CANDS_MAX; k++) if (!l->cands[k].used) c = &l->cands[k];
    if (c == NULL) return NULL;
    memset(c, 0, sizeof *c);
    c->used = 1; c->addr = *addr; c->lan_target = lan_target;
    c->deadline = now + P2_CANDIDATE_MS; c->next_hello = now; c->since = now;
    l->cb.rand(l->cb.ctx, c->n, P2_NONCE_LEN);
    return c;
}
/* _lobby_cand (h:3699): 0 we are saying HELLO there, -1 no room, 1 not taken */
static int lobby_cand(p2_links_t *l, const p2_addr_t *addr, uint32_t now) {
    for (int k = 0; k < P2_MAX_PEERS; k++) {
        const p2_lpeer_t *p = &l->peers[k];
        if (p->state == P2_PS_FREE || p->state == P2_PS_GONE) continue;
        if (addr_eq(&p->addr, addr) || ((p->flags & P2_PF_EXT_IP) && !memcmp(p->ext_ip, addr->ip, 4) && p->ext_port == addr->port)) return 1;
    }
    for (int k = 0; k < P2_VOUCH_MAX; k++) if (l->vouch[k].used && addr_eq(&l->vouch[k].addr, addr)) return 1;
    for (int k = 0; k < P2_CANDS_MAX; k++) if (l->cands[k].used && addr_eq(&l->cands[k].addr, addr)) return 0;
    return cand_new(l, addr, now, (l->has_ext && !memcmp(addr->ip, l->ext.ip, 4)) ? addr->port : 0) ? 0 : -1;
}
/* First contact on our LAN while we are in the lobby: an announce, or the answer to ours (_lan_ok, h:3496) */
static int lan_ok(const p2_links_t *l, const p2_addr_t *a, uint8_t flags, const uint8_t *echo) {
    return l->in_lobby && p2_ip_private(a->ip) && !p2_links_full(l) &&
           ((flags & P2_HELLO_LAN) || (!memcmp(echo, l->lan_n, 8) && memcmp(echo, ZERO8, 8)));
}
static int lan_cand_ok(p2_links_t *l, const uint8_t *ip, uint32_t now) {   /* _lan_cand_ok (h:2494) */
    int total = 0, same = 0, slot = -1;
    for (int k = 0; k < P2_LAN_CAND_MAX; k++) {
        if (l->lan_starts[k].used && (uint32_t)(now - l->lan_starts[k].t) >= P2_LAN_CAND_WINDOW_MS) l->lan_starts[k].used = 0;
        if (!l->lan_starts[k].used) { slot = k; continue; }
        total++; same += !memcmp(l->lan_starts[k].ip, ip, 4);
    }
    if (total >= P2_LAN_CAND_MAX || same >= P2_LAN_CAND_IP_MAX || slot < 0) return 0;
    l->lan_starts[slot].used = 1; l->lan_starts[slot].t = now; memcpy(l->lan_starts[slot].ip, ip, 4);
    return 1;
}
static int house_try_of(const p2_links_t *l, const uint8_t *hid) {
    for (int k = 0; k < P2_HOUSE_TRY_MAX; k++) if (l->house_try[k].used && !memcmp(l->house_try[k].hid, hid, P2_HID)) return k;
    return -1;
}
static int house_try_new(p2_links_t *l, const uint8_t *hid, uint32_t since, int tried) {
    for (int k = 0; k < P2_HOUSE_TRY_MAX; k++) {
        if (l->house_try[k].used) continue;
        memset(&l->house_try[k], 0, sizeof l->house_try[k]);
        l->house_try[k].used = 1; memcpy(l->house_try[k].hid, hid, P2_HID);
        l->house_try[k].since = since; l->house_try[k].tried = (uint8_t)tried;
        return k;
    }
    return -1;
}
/* Automatic: a HELLO from the home network waits while its helper's public address is tried (_house_hold, h:1447).
 * d: the whole datagram. 1: held. */
static int house_hold(p2_links_t *l, const uint8_t *hid, const p2_addr_t *from, const uint8_t *d, size_t n,
                      uint16_t port, const p2_lpeer_t *live, uint32_t now) {
    const p2_strike_t *e;
    int k;
    if (!port || !p2_ip_lan(from->ip) || n > P2_HELLO_FIRST_LEN || !house_first(l, now)) return 0;
    e = strike_of(l, from->ip);
    if (e != NULL && e->has_until && ago(now, e->until) < 0 && !known(l, from)) return 0;
    if (live != NULL && addr_eq(&live->addr, from) && live->state == P2_PS_LINKED) return 0;
    k = house_try_of(l, hid);
    if (k < 0) {
        const p2_cand_t *c = NULL;
        for (int j = 0; c == NULL && j < P2_CANDS_MAX; j++) if (l->cands[j].used && l->cands[j].lan_target == port) c = &l->cands[j];
        k = house_try_new(l, hid, c ? c->since : now, c != NULL);
        if (k < 0) return 0;
    }
    if (ago(now, l->house_try[k].since) >= P2_HOUSE_PUBLIC_MS) return 0;
    l->house_try[k].addr = *from; l->house_try[k].has_body = 1; l->house_try[k].known = 0;
    memcpy(l->house_try[k].body, d, n); l->house_try[k].len = (uint16_t)n;
    l->stats.held++;
    return 1;
}
static p2_vouch_t *vouch_by_token(p2_links_t *l, const uint8_t *token) {
    for (int k = 0; k < P2_VOUCH_MAX; k++)
        if (l->vouch[k].used && !memcmp(l->vouch[k].token, token, P2_KEY_LEN)) return &l->vouch[k];
    return NULL;
}
static void pub_tag(const uint8_t *pub, uint8_t out[16]) {
    uint8_t d[32];
    const uint8_t *parts[1]; size_t lens[1];
    parts[0] = pub; lens[0] = P2_DH_LEN;
    p2_mac((const uint8_t *)"pub", 3, parts, lens, 1, d);
    memcpy(out, d, 16);
}
static int new_idx(p2_links_t *l) {                                /* _new_idx (h:2800) */
    for (;;) {
        int used = l->next_idx == 0 || l->next_idx == 0xFF;
        for (int k = 0; !used && k < P2_MAX_PEERS; k++) used = l->peers[k].state != P2_PS_FREE && l->peers[k].idx == l->next_idx;
        if (!used) break;
        l->next_idx = (uint8_t)(l->next_idx % 254 + 1);
    }
    { int idx = l->next_idx; l->next_idx = (uint8_t)(idx % 254 + 1); return idx; }
}

/* _establish (h:2631): hid proved the token on a HELLO answering our nonce: a new link, or a new session. */
static void establish(p2_links_t *l, const uint8_t *hid, const p2_addr_t *from, p2_hs_t *h, const uint8_t *theirs,
                      uint16_t ext_port, uint8_t ver, int reply, uint32_t now) {
    uint8_t sess[P2_KEY_LEN], key[P2_KEY_LEN], mine[P2_NONCE_LEN];
    uint8_t hflags = h->flags;
    p2_addr_t vaddr = (h->flags & P2_HS_VOUCH) ? h->vaddr : *from;
    p2_lpeer_t *p = peer_by(l, hid);
    int how = 0, r, late = 0, t = house_try_of(l, hid);
    memcpy(key, h->key, P2_KEY_LEN); memcpy(mine, h->n, P2_NONCE_LEN);
    p2_session_key(key, l->hid, mine, hid, theirs, sess);
    if (t >= 0) {                                                  /* (h:2636-2644) */
        late = l->house_try[t].tried == 1 && p2_ip_private(from->ip);
        wipe(&l->house_try[t], sizeof l->house_try[t]);
    }
    if (house_mode(l) == P2_HOUSE_AUTO && l->has_ext) {
        if (late) {                    /* the next links do not wait for it (stored: P2_LK_SAVE below) */
            l->has_dead = 1; memcpy(l->dead_ip, l->ext.ip, 4); l->dead_wall = l->wall;
        } else if (!memcmp(from->ip, l->ext.ip, 4) && l->has_dead) l->has_dead = 0;   /* it answers from inside after all */
    }
    if (p != NULL && p->state != P2_PS_GONE) {
        if (p->state == P2_PS_LOST) { p->state = P2_PS_LINKED; p->since = now; ev(l, P2_LK_BACK, row_of(l, p), NULL); }
    } else {
        if (p2_links_full(l)) { l->stats.refused++; goto out; }
        if (p != NULL) free_row(l, row_of(l, p));
        for (r = 0; r < P2_MAX_PEERS && l->peers[r].state != P2_PS_FREE; r++) { }
        if (r == P2_MAX_PEERS) { l->stats.refused++; goto out; }   /* 20 rows, all gone but kept: as full */
        p = &l->peers[r];
        memset(p, 0, sizeof *p);
        p->state = P2_PS_LINKED; p->idx = (uint8_t)new_idx(l);
        memcpy(p->hid, hid, P2_HID); memcpy(p->token, key, P2_KEY_LEN);
        p->addr = *from; p->last_rx = p->since = p->next_info = now;
        p->absent = P2_ABSENT_NEVER; p->ext_port = ext_port;
        l->order[l->n_order++] = (uint8_t)r;
        if (hflags & P2_HS_PUB) {
            p->flags |= P2_PF_FOUND;
            p->intro_due = 1;
            how = P2_HOW_FIRST;
            for (int k = 0; k < P2_CANDS_MAX; k++) {               /* _lobby_linked (h:3712) */
                p2_cand_t *c = &l->cands[k];
                if (!c->used) continue;
                if ((!memcmp(c->addr.ip, from->ip, 4) && (c->addr.port == from->port || c->addr.port == ext_port)) ||
                    (c->lan_target && c->lan_target == ext_port)) c->used = 0;
            }
        } else if (hflags & P2_HS_VOUCH) {
            p2_vouch_t *v = vouch_by_token(l, key);
            how = P2_HOW_VOUCH;
            if (v != NULL) adopt_name(p, v->name, v->name_len);
            for (int k = 0; k < P2_LAN_TRIES_MAX; k++)             /* lan_tries.pop (h:2672) */
                if (l->lan_tries[k].used && l->lan_tries[k].port == vaddr.port) l->lan_tries[k].used = 0;
        } else {
            const p2_recent_t *rc = recent_of(l, hid);
            how = P2_HOW_RELINK;
            if (rc != NULL) {
                memcpy(p->name, rc->name, P2_NAME_MAX); p->name_len = rc->name_len;
                if (rc->played) p->flags |= P2_PF_PLAYED;
            }
            l->stats.relinks++;
        }
    }
    p2_session_begin(&p->s, sess);
    memcpy(p->n_theirs, theirs, P2_NONCE_LEN); memcpy(p->n_mine, mine, P2_NONCE_LEN);
    p->flags |= P2_PF_SESS; p->ver = ver; p->rekey = 0; p->reply_left = 0;
    p->addr = *from; p->last_rx = now; p->ext_port = ext_port; p->house_late = (uint8_t)late;
    for (int k = 0; k < P2_VOUCH_MAX; k++) {                       /* its vouchers are done with (n:2689) */
        p2_vouch_t *v = &l->vouch[k];
        if (v->used && ((v->has_hid && !memcmp(v->hid, hid, P2_HID)) || addr_eq(&v->addr, from) || addr_eq(&v->addr, &vaddr)))
            wipe(v, sizeof *v);
    }
    if ((h = first_of(l, hid)) != NULL) hs_free(h);                /* firsts.pop */
    if ((h = hs_of(l, hid)) != NULL) hs_free(h);
    hs_new(l, hid, key, NULL, 0, 0);                               /* a fresh nonce: a replay proves nothing */
    save_state(l, now);
    if (!reply) {
        hello(l, from, mine, theirs, key, 0, 1);
        if (!memcmp(key, p->token, P2_KEY_LEN)) { p->reply_left = P2_REPLY_TRIES; p->reply_next = now + P2_HELLO_MS; }
    }
    info(l, p, now);
    if (how) ev(l, P2_LK_LINKED, row_of(l, p), &how); else ev(l, P2_LK_SESSION, row_of(l, p), NULL);
out:
    wipe(sess, sizeof sess); wipe(key, sizeof key);
}

/* _on_hello (h:2528). d: the whole datagram, n >= 13. */
static int on_hello(p2_links_t *l, uint32_t now, const p2_addr_t *from, const uint8_t *d, size_t n) {
    p2_hello_t m;
    const uint8_t *hid = d + 5, *keys[3];
    uint8_t kbuf[P2_KEY_LEN], tag[16];
    const uint8_t *key = NULL;
    p2_lpeer_t *p, *live;
    p2_hs_t *h, *old;
    const p2_recent_t *rc;
    int nk = 0, authed = 0, first, reply, busy = 0;
    uint16_t target, ext_port;

    if (n < P2_DGRAM_HEAD + 22) {
        if (!ignoring(l, from, now)) strike(l, from, now, 0);
        return 0;
    }
    target = (uint16_t)((d[15] << 8) | d[16]);
    if (target && (!l->has_ext || target != l->ext.port)) return 0;   /* a LAN call for another helper */
    ext_port = (uint16_t)((d[17] << 8) | d[18]);
    if (!p2_hello_parse(d, n, &m)) {
        if (!ignoring(l, from, now)) strike(l, from, now, ext_port);
        return 0;
    }
    first = m.flags & P2_HELLO_FIRST; reply = m.flags & P2_HELLO_REPLY;
    p = peer_by(l, hid);
    live = (p != NULL && p->state != P2_PS_GONE) ? p : NULL;
    if (path_blocked(l, from) && !(live && live->state == P2_PS_LINKED && addr_eq(&live->addr, from))) {
        if (live == NULL || live->state != P2_PS_LINKED) l->stats.refused++;   /* the setting (h:2548) */
        return 0;
    }
    if (house_hold(l, hid, from, d, n, ext_port, live, now)) return 0;
    h = hs_of(l, hid);
    rc = recent_of(l, hid);
    if (live) keys[nk++] = live->token;                            /* _tokens (h:1271) */
    else if (is_recent(rc, now)) keys[nk++] = rc->token;
    if (h != NULL && (h->flags & (P2_HS_PUB | P2_HS_VOUCH)) && !(nk && !memcmp(keys[0], h->key, P2_KEY_LEN))) keys[nk++] = h->key;
    if ((old = first_of(l, hid)) != NULL) keys[nk++] = old->key;
    for (int k = 0; k < nk && !authed; k++) if (p2_hello_verify(&m, keys[k])) { key = keys[k]; authed = 1; }
    if (!authed && nk) key = keys[0];
    if (key) { memcpy(kbuf, key, P2_KEY_LEN); key = kbuf; }

    if (!authed && first) {
        const p2_cand_t *cand = first_candidate(l, from, ext_port), *loose;
        static const p2_cand_t taken = { 0 };
        if (live) goto out;                                        /* a player already linked: no second link */
        if (h != NULL && (h->flags & P2_HS_VOUCH) && keeps(l, h, now)) goto out;
        /* ours: back from the group power, it was taken as a candidate's HELLO when it came; that candidate may
         * have ended meanwhile, which the helper, whose key is made at once, never sees */
        if (cand == NULL && l->reentry) cand = &taken;
        loose = cand ? NULL : loose_candidate(l, from, ext_port);
        if (cand == NULL) cand = loose;
        if (cand == NULL && ignoring(l, from, now)) goto out;
        if (cand == NULL && lan_ok(l, from, m.flags, m.echo)) {    /* a helper of our house announces itself (h:2565) */
            p2_cand_t *c;
            if (!lan_cand_ok(l, from->ip, now)) { l->stats.lan_capped++; l->stats.refused++; goto out; }
            c = cand_new(l, from, now, 0);
            if (c != NULL && !memcmp(m.echo, l->lan_n, 8)) memcpy(c->n, l->lan_n, 8);   /* it answers our announce */
            cand = c;
        }
        if (cand == NULL) { l->stats.refused++; goto out; }        /* not from the player we are reaching */
        if (!p2_dh_pub_ok(m.pub)) { l->stats.refused++; strike(l, from, now, ext_port); goto out; }
        pub_tag(m.pub, tag);
        if ((h == NULL || !(h->flags & P2_HS_PUB) || memcmp(h->pub_tag, tag, 16)) && old != NULL && !memcmp(old->pub_tag, tag, 16)) {
            h = hs_back(l, old);                                   /* the key is there: no second group power */
            h->t = (uint16_t)now;
        } else if (h == NULL || !(h->flags & P2_HS_PUB) || memcmp(h->pub_tag, tag, 16)) {
            int waiting = 0;                                       /* its key needs the group power: one at a time */
            if (!l->have_pub) goto out;
            if (l->pow_job) { l->stats.dh_busy++; busy = 1; goto out; }
            for (int k = 0; k < P2_HS_MAX; k++) waiting += (l->hs[k].flags & P2_HS_PUB) && memcmp(l->hs[k].hid, hid, P2_HID);
            if (waiting >= P2_FIRST_MAX) { l->stats.first_full++; goto out; }
            if (!dh_ok(l, from->ip, now)) { l->stats.dh_capped++; l->stats.refused++; goto out; }
            p2_pow_begin(&l->pow, m.pub, l->dh_x);
            l->pow_job = 2;
            memcpy(l->held, d, P2_HELLO_FIRST_LEN); l->held_from = *from;
            l->held_was_known = (uint8_t)(l->held_known || known(l, from) || (ext_port && loose_candidate(l, from, ext_port) != NULL));
            memcpy(l->held_n, cand->n, P2_NONCE_LEN); l->held_until = now + P2_PENDING_MS;
            goto out;                                              /* p2_links_work brings this HELLO back */
        }
        memcpy(kbuf, h->key, P2_KEY_LEN); key = kbuf;
        authed = p2_hello_verify(&m, key);
        if (memcmp(m.echo, ZERO8, 8) && !authed) { l->stats.refused++; strike(l, from, now, ext_port); goto out; }
    } else if (!authed) {                                          /* (n:2604-2625) */
        p2_vouch_t *v = NULL;                                      /* _vouch_for (h:2521) */
        int was = h != NULL && (h->flags & P2_HS_VOUCH) && live == NULL;   /* an introduction of it is under way */
        int met = h != NULL && (h->flags & P2_HS_PUB) && live == NULL;     /* in a first contact with it */
        /* it may not have our token: an introduction counts beside the one we kept, from where it last linked
         * (or its forwarded port there) and only while it is not linked or lost here (_recent_at, h:1535 of
         * 3e9116826) */
        int alone = live == NULL && !was && rc != NULL && !memcmp(from->ip, rc->addr.ip, 4) &&
                    (from->port == rc->addr.port || (rc->ext_port && from->port == rc->ext_port));
        for (int k = 0; (key == NULL || was || met || alone) && k < P2_VOUCH_MAX && v == NULL; k++) {
            p2_vouch_t *c = &l->vouch[k];
            if (c->used && ago(now, c->until) < 0 && (!c->has_hid || !memcmp(c->hid, hid, P2_HID)) && p2_hello_verify(&m, c->token)) v = c;
        }
        if (was && v != NULL && !addr_eq(&v->addr, &h->vaddr)) v = NULL;   /* not another introduction of the same helper */
        if (v == NULL) {
            if (!ignoring(l, from, now)) { l->stats.refused++; strike(l, from, now, ext_port); }
            goto out;
        }
        if (hung_up(l, hid, now)) { l->stats.refused++; goto out; }
        /* introduced twice: the lower helper id keeps the first token it hears, the other follows it */
        if (was && memcmp(l->hid, hid, P2_HID) < 0) goto out;
        if (met && keeps(l, h, now)) goto out;
        if (!v->has_hid) { v->has_hid = 1; memcpy(v->hid, hid, P2_HID); v->next_hello = now + P2_RELINK_FAST_MS; }
        authed = 1; memcpy(kbuf, v->token, P2_KEY_LEN); key = kbuf;
        if (h == NULL || memcmp(h->key, key, P2_KEY_LEN)) {
            p2_addr_t va = v->addr;
            h = hs_new(l, hid, key, v->n, P2_HS_VOUCH | P2_HS_UNTIL, v->until);
            if (h != NULL) { h->vaddr = va; h->t = (uint16_t)now; }
        }
        if (h == NULL) goto out;
    }
    if (h == NULL || memcmp(h->key, key, P2_KEY_LEN)) {
        old = first_of(l, hid);
        h = old != NULL && !memcmp(old->key, key, P2_KEY_LEN) ? hs_back(l, old) : hs_new(l, hid, key, NULL, 0, 0);
    }
    if (h == NULL) goto out;
    if (live && authed && !memcmp(live->n_theirs, m.n, 8) && !memcmp(live->n_mine, m.echo, 8)) {
        if (!reply) hello(l, from, m.echo, m.n, key, 0, 1);       /* its copy of our session's HELLO went missing */
        goto out;
    }
    if (authed && !memcmp(m.echo, h->n, 8)) {
        establish(l, hid, from, h, m.n, ext_port, m.ver, reply, now);
        goto out;
    }
    hello(l, from, h->n, m.n, key, (h->flags & P2_HS_PUB) != 0, 0);
out:
    wipe(kbuf, sizeof kbuf);
    return busy;
}

/* A LAN announce we hold (or the answer to ours): a candidate at that helper's public address, and our own
 * announce now, so that it tries ours (_house_reach, h:1478). 1: the public address is being tried. */
static int house_reach(p2_links_t *l, int k, uint32_t now) {
    const uint8_t *d = l->house_try[k].body, *ip = house_ip(l);
    const p2_lpeer_t *p = peer_by(l, l->house_try[k].hid);
    uint8_t flags = d[14];
    p2_addr_t pub;
    if (p != NULL && p->state == P2_PS_LINKED) return 0;
    memcpy(pub.ip, ip, 4); pub.port = (uint16_t)((d[17] << 8) | d[18]);
    for (int j = 0; j < P2_CANDS_MAX; j++) if (l->cands[j].used && addr_eq(&l->cands[j].addr, &pub)) return 1;
    if (!((flags & P2_HELLO_FIRST) && lan_ok(l, &l->house_try[k].addr, flags, d + 27) && lan_cand_ok(l, l->house_try[k].addr.ip, now))) return 0;
    if (ago(l->lan_next, now) > 0) l->lan_next = now;
    return lobby_cand(l, &pub, now) == 0;
}
/* _house_tick (h:1467). Returns how many held HELLOs wait for the group power. */
static int house_tick(p2_links_t *l, uint32_t now) {
    int waits = 0;
    for (int k = 0; k < P2_HOUSE_TRY_MAX; k++) {
        if (!l->house_try[k].used) continue;
        if (!l->house_try[k].has_body) {
            if (ago(now, l->house_try[k].since) >= P2_HOUSE_PUBLIC_MS + P2_CANDIDATE_MS) wipe(&l->house_try[k], sizeof l->house_try[k]);
        } else if (!house_early(l, l->house_try[k].since, now)) {  /* the public address did not answer: as it always was */
            uint8_t d[P2_HELLO_FIRST_LEN];
            p2_addr_t from = l->house_try[k].addr;
            size_t n = l->house_try[k].len;
            /* ours: its key needs the group power, which is busy: it waits a tick, and is judged (for a strike)
             * by what was known now, before the candidates of this tick end */
            if (!l->house_try[k].known) l->house_try[k].known = (uint8_t)(1 + known(l, &from));
            if (l->pow_job) { waits++; continue; }
            l->held_known = l->house_try[k].known == 2;
            memcpy(d, l->house_try[k].body, n);
            l->house_try[k].has_body = 0;
            wipe(l->house_try[k].body, sizeof l->house_try[k].body);
            on_hello(l, now, &from, d, n);
            l->held_known = 0;
        } else if (l->house_try[k].tried == 0 && house_ip(l) != NULL)
            l->house_try[k].tried = house_reach(l, k, now) ? 1 : 2;   /* 2: nothing to try there */
    }
    return waits;
}
static void vouch_lan(p2_links_t *l, p2_vouch_t *v, uint32_t now) {   /* _vouch_lan (h:3316) */
    int busy = 0, slot = -1, at = -1, used = 0;
    uint16_t port = v->addr.port;
    if (ago(now, v->lan_next) < 0 || v->lan_rounds >= P2_LAN_HELLO_ROUNDS) return;
    for (int k = 0; k < P2_LAN_TRIES_MAX; k++) {
        if (!l->lan_tries[k].used) { slot = k; continue; }
        used++;
        if (l->lan_tries[k].port == port) at = k;
    }
    if (at >= 0 && l->lan_tries[at].n >= P2_LAN_HELLO_MAX) return;
    for (int k = 0; k < P2_VOUCH_MAX; k++) {
        const p2_vouch_t *w = &l->vouch[k];
        busy += w->used && w != v && !w->has_hid && w->lan_rounds && ago(now, w->lan_next) < 0;
    }
    if (!v->lan_rounds && busy >= P2_LAN_HELLO_TARGETS) return;
    v->lan_next = now + P2_LAN_HELLO_MS; v->lan_rounds++;
    if (at < 0) {
        if (used >= P2_LAN_TRIES_MAX) { memset(l->lan_tries, 0, sizeof l->lan_tries); slot = 0; }
        at = slot;
        l->lan_tries[at].used = 1; l->lan_tries[at].port = port; l->lan_tries[at].n = 0;
    }
    l->lan_tries[at].n++;
    lan_hello(l, port, v->n, v->token, 0);
}
static void lan_announce(p2_links_t *l, uint32_t now) {            /* _lan_announce (h:3501) */
    p2_addr_t to;
    uint16_t own = l->has_bound ? l->bound.port : 0;
    int said_own = own == 0;
    if (ago(now, l->lan_next) < 0 || house_mode(l) == P2_HOUSE_INTERNET) return;
    if (!l->has_ext && house_early(l, l->lan_since, now)) return;  /* Automatic: STUN first, so that it names our public port */
    l->lan_next = now + ((uint32_t)(now - l->lan_since) < P2_LAN_FAST_FOR_MS ? P2_LAN_FAST_MS : P2_LAN_SLOW_MS);
    memcpy(to.ip, l->lan_addr, 4);
    for (int k = 0; k <= l->n_lan_ports; k++) {
        if (k == l->n_lan_ports) { if (said_own) break; to.port = own; }
        else { to.port = l->lan_ports[k]; said_own |= to.port == own; }
        hello_to(l, &to, l->lan_n, NULL, NULL, P2_HELLO_FIRST | P2_HELLO_LAN, 0);
        l->stats.lan_tx++;
    }
}

static void pow_finish(p2_links_t *l, uint64_t now64, const uint8_t *r);
int p2_links_work(p2_links_t *l, uint64_t now64, int max_bits) {
    if (!l->pow_job) return 0;
    if (l->pow_out == 1) return 1;                                 /* a worker has it */
    if (!p2_pow_step(&l->pow, max_bits)) return 1;
    p2_pow_result(&l->pow, l->shared);
    pow_finish(l, now64, l->shared);
    return 0;
}
int p2_links_pow_take(p2_links_t *l, uint8_t base[P2_DH_LEN], uint8_t exp[P2_DH_EXP_LEN]) {
    if (!l->pow_job || l->pow_out) return 0;                       /* bits made here meanwhile are kept for a NULL */
    l->pow_out = 1;
    memcpy(exp, l->dh_x, P2_DH_EXP_LEN);
    if (l->pow_job == 1) return 2;
    memcpy(base, l->held + P2_DGRAM_HEAD + 22, P2_DH_LEN);
    return 1;
}
void p2_links_pow_done(p2_links_t *l, uint64_t now64, const uint8_t *out) {
    if (l->pow_out != 1) return;
    l->pow_out = 2;                                                /* given back: this power is made here */
    if (out != NULL && l->pow_job) pow_finish(l, now64, out);
}
static void pow_finish(p2_links_t *l, uint64_t now64, const uint8_t *r) {
    l->pow_out = 0;
    if (l->pow_job == 1) {
        memcpy(l->dh_pub, r, P2_DH_LEN);              /* our public value: nothing to wipe in the copy it came in */
        l->have_pub = 1;
        wipe(&l->pow, sizeof l->pow);
        l->pow_job = 0;
    } else {
        uint8_t key[P2_KEY_LEN], tag[16];
        p2_addr_t from = l->held_from;
        p2_pair_key(r, l->hid, l->held + 5, key);
        wipe(l->shared, sizeof l->shared);
        wipe(&l->pow, sizeof l->pow);
        l->pow_job = 0;
        pub_tag(l->held + P2_DGRAM_HEAD + 22, tag);
        {
            /* what came while the power was made: a link (this HELLO is then dropped), or an introduction's
             * exchange, which the lower id keeps (this one waits beside it) */
            const p2_lpeer_t *p = peer_by(l, l->held + 5);
            p2_hs_t *h = hs_of(l, l->held + 5);
            int beside = h != NULL && (h->flags & P2_HS_VOUCH) && keeps(l, h, T(now64));
            h = p != NULL && p->state != P2_PS_GONE ? NULL :
                hs_new(l, l->held + 5, key, l->held_n, (uint8_t)(P2_HS_PUB | P2_HS_UNTIL | (beside ? P2_HS_OLD : 0)), l->held_until);
            if (h != NULL) {
                memcpy(h->pub_tag, tag, 16); h->t = (uint16_t)T(now64);
                l->held_known = l->held_was_known; l->reentry = 1;
                on_hello(l, T(now64), &from, l->held, P2_HELLO_FIRST_LEN);
                l->held_known = 0; l->reentry = 0;
            }
        }
        wipe(key, sizeof key);
        wipe(l->held, sizeof l->held); wipe(l->held_n, sizeof l->held_n);
    }
}

/* ---- INFO, INTRO, BYE in ---- */

static void on_info(p2_links_t *l, p2_lpeer_t *p, const uint8_t *body, size_t n, uint32_t now) {   /* _on_info (h:2809) */
    p2_info_t i;
    int they = 0;
    if (!p2_info_parse(body, n, &i)) return;
    for (int k = 0; k < i.n_ready; k++) they |= !memcmp(i.ready + P2_HID * k, l->hid, P2_HID);
    if (i.has_lobby) {
        uint64_t m = 0;
        for (int k = 0; k < i.n_members; k++) {
            int ix = id_add(l, i.members + P2_HID * k, m);
            if (ix >= 0) m |= (uint64_t)1 << ix;
        }
        p->members = m;
        p->flags |= P2_PF_MEMBERS;
        if (i.has_stamp) {
            uint32_t x = (now ? now : 1) - i.echo - i.hold;
            p->echo = i.stamp; p->echo_at = now;
            if (i.echo && x < 60000) {
                if (p->flags & P2_PF_RTT) p->rtt = 0.8 * p->rtt + 0.2 * x / 1000.0; else p->rtt = x / 1000.0;
                p->flags |= P2_PF_RTT;
                p->rtt_ring[p->rtt_at % P2_RTT_RING] = (uint16_t)x;
                p->rtt_at++;
                if (p->rtt_n < P2_RTT_RING) p->rtt_n++;
            }
        }
        p->xflags = i.xflags; p->conn = i.conn; p->line4 = i.line4;
        if (i.ext_port) p->ext_port = i.ext_port;
        p->lflags = i.lflags; p->absent = i.absent;
        memcpy(p->ext_ip, i.ext_ip, 4);
        p->flags &= (uint8_t)~P2_PF_EXT_IP;
        if (memcmp(i.ext_ip, ZERO8, 4) && !(memcmp(i.ext_ip, p->addr.ip, 4) && p2_ip_global(p->addr.ip))) p->flags |= P2_PF_EXT_IP;
        memcpy(p->ask, i.ask, P2_HID);
        p->want = i.want; p->want_t = i.want_t; p->games_gen = i.games_gen;
    } else {                                                       /* an older helper */
        p->flags &= (uint8_t)~(P2_PF_MEMBERS | P2_PF_EXT_IP);
        p->members = 0; p->lflags = 0; p->absent = P2_ABSENT_NEVER; p->xflags = 0;
        p->conn = p->line4 = 0;
        memset(p->ask, 0, P2_HID);
        if (they) memcpy(p->ask, l->hid, P2_HID); else if (i.n_ready) memcpy(p->ask, i.ready, P2_HID);
        p->want = they ? i.game : 0;
    }
    l->stats.info_rx++;
    p2_shown(p->name, i.name, i.name_len); p->name_len = i.name_len;
    p->where = i.where; p->game = i.game; p->pick = i.pick; p->epoch = i.epoch;
    memcpy(p->partner, i.partner, P2_HID);
    if (they) p->flags |= P2_PF_THEY; else p->flags &= (uint8_t)~P2_PF_THEY;
    ev(l, P2_LK_INFO, row_of(l, p), &i);
}

static void on_intro(p2_links_t *l, p2_lpeer_t *p, const uint8_t *body, size_t n, uint32_t now) {  /* _on_intro (h:2747) */
    p2_intro_t t;
    p2_addr_t a;
    uint8_t token[P2_KEY_LEN];
    p2_vouch_t *v = NULL;
    int from_p = 0, slot = -1, live = 0;
    if (n < 47 || (l->local.lflags & P2_L_LEFT)) return;
    if (!((p->flags & (P2_PF_MEMBERS | P2_PF_PLAYED)) ||
          ((p->flags & P2_PF_FOUND) && (uint32_t)(now - p->since) < P2_INTRO_WINDOW_MS))) return;
    if (!p2_intro_parse(body, n, &t)) return;
    p2_intro_mask(p->s.sess, t.salt, t.masked, token);
    memcpy(a.ip, t.ip, 4); a.port = t.port;
    if (vouch_by_token(l, token)) goto out;
    if (!p2_addr_helper(a.ip, a.port) || (l->has_ext && addr_eq(&a, &l->ext)) || (l->has_bound && addr_eq(&a, &l->bound))) goto out;
    for (int k = 0; k < P2_MAX_PEERS; k++)                         /* that address is a linked peer's already */
        if (l->peers[k].state == P2_PS_LINKED && addr_eq(&l->peers[k].addr, &a)) goto out;
    if (p2_links_full(l)) goto out;
    for (int k = 0; k < P2_INTROS_MAX; k++) {                      /* at most 19 from one peer in 30 s */
        if (l->intros[k].used && (uint32_t)(now - l->intros[k].t) >= P2_VOUCH_MS) l->intros[k].used = 0;
        if (!l->intros[k].used) slot = k; else from_p += l->intros[k].peer == row_of(l, p);
    }
    if (from_p >= P2_INTROS_PER_PEER) goto out;
    if (slot < 0) { l->stats.intros_full++; goto out; }
    l->intros[slot].used = 1; l->intros[slot].peer = (uint8_t)row_of(l, p); l->intros[slot].t = now;
    l->stats.intro_rx++;
    for (;;) {                                                     /* the live ones, the newest 19, and this one */
        p2_vouch_t *oldest = NULL;
        live = 0; v = NULL;
        for (int k = 0; k < P2_VOUCH_MAX; k++) {
            p2_vouch_t *c = &l->vouch[k];
            if (c->used && ago(now, c->until) >= 0) wipe(c, sizeof *c);
            if (!c->used) { v = c; continue; }
            live++;
            if (oldest == NULL || c->order < oldest->order) oldest = c;
        }
        if (live <= P2_MAX_PEERS - 1 && v != NULL) break;
        wipe(oldest, sizeof *oldest);
    }
    v->used = 1; memcpy(v->token, token, P2_KEY_LEN); v->addr = a;
    p2_shown(v->name, t.name, t.name_len); v->name_len = t.name_len;
    memcpy(v->by, p->hid, P2_HID);
    v->until = now + P2_VOUCH_MS; v->next_hello = now; v->order = ++l->vouch_order;
    l->cb.rand(l->cb.ctx, v->n, P2_NONCE_LEN);
    for (int k = 0; k < P2_CANDS_MAX; k++) if (l->cands[k].used && addr_eq(&l->cands[k].addr, &a)) l->cands[k].used = 0;
    ev(l, P2_LK_INTRO, row_of(l, p), &a);
out:
    wipe(token, sizeof token);
}

void p2_links_rx(p2_links_t *l, uint64_t now64, const p2_addr_t *from, const uint8_t *d, size_t n) {   /* _datagram (h:2322) */
    uint32_t now = T(now64), ctr = 0;
    uint8_t type = 0;
    const uint8_t *hid = NULL, *body = NULL;
    size_t blen = 0;
    p2_lpeer_t *p;
    p2_dg_result_t r = p2_dgram_head(d, n, &type, &hid);
    if (r == P2_DG_NOT_OURS) { l->stats.ignored++; return; }
    if (r != P2_DG_OK) {
        if (!ignoring(l, from, now)) { l->stats.ignored++; strike(l, from, now, 0); }
        return;
    }
    if (!memcmp(hid, l->hid, P2_HID)) return;
    if (type == P2_D_HELLO) { (void)on_hello(l, now, from, d, n); return; }
    p = peer_by(l, hid);
    if (p == NULL || p->state == P2_PS_GONE || !(p->flags & P2_PF_SESS) || n < P2_DGRAM_OVERHEAD) { l->stats.ignored++; return; }
    r = p2_dgram_open(&p->s, d, n, &body, &blen, &ctr);
    if (r == P2_DG_BAD_TAG) {
        if (!ignoring(l, from, now)) { l->stats.bad_tag++; strike(l, from, now, 0); }
        return;
    }
    if (r == P2_DG_REPLAY) { l->stats.replayed++; return; }
    if (r != P2_DG_OK) { l->stats.ignored++; return; }
    l->stats.rx++;
    p->last_rx = now; p->reply_left = 0;
    if (!addr_eq(&p->addr, from)) p->addr = *from;
    if (p->state == P2_PS_LOST && type != P2_D_BYE) {
        p->state = P2_PS_LINKED; p->since = now;
        ev(l, P2_LK_BACK, row_of(l, p), NULL);
    }
    if (type == P2_D_INFO) {
        on_info(l, p, body, blen, now);
        if (p->intro_due) { p->intro_due = 0; introduce(l, p); }   /* its first INFO: it holds the session too (h:2404) */
    }
    else if (type == P2_D_INTRO) on_intro(l, p, body, blen, now);
    else if (type == P2_D_BYE) {
        if (blen >= 1 && body[0] == P2_BYE_STOPPING) {
            if (p->state == P2_PS_LINKED) {
                p->state = P2_PS_LOST; p->since = now; p->last_rx = now - P2_LOSS_MS;
                ev(l, P2_LK_LOST, row_of(l, p), NULL);
            }
            return;
        }
        p->state = P2_PS_GONE; p->since = now;
        ev(l, P2_LK_GONE, row_of(l, p), NULL);
        forget_recent(l, p->hid);
    } else {
        p2_lk_dgram_t g;
        g.type = type; g.body = body; g.len = blen; g.ctr = ctr;
        ev(l, P2_LK_DGRAM, row_of(l, p), &g);
    }
}

/* ---- the clock's work ---- */

static int intro_addr(const p2_links_t *l, const p2_lpeer_t *to, const p2_lpeer_t *about, p2_addr_t *a) {   /* _intro_addr (h:2711) */
    *a = about->addr;
    if (p2_ip_private(a->ip) && !p2_ip_private(to->addr.ip)) {
        if (!(l->has_ext && about->ext_port)) return 0;
        memcpy(a->ip, l->ext.ip, 4); a->port = about->ext_port;    /* a helper on our LAN, as the outside reaches it */
    } else if (about->ext_port && (about->flags & P2_PF_EXT_IP) && !memcmp(a->ip, about->ext_ip, 4)) {
        a->port = about->ext_port;
    }
    return 1;
}

static void send_intro(p2_links_t *l, p2_lpeer_t *to, p2_lpeer_t *about, const uint8_t *token) {   /* _send_intro (h:2733) */
    p2_intro_t t;
    p2_addr_t a;
    uint8_t body[47 + P2_NAME_MAX], name[P2_NAME_MAX];
    int len;
    if (!intro_addr(l, to, about, &a)) return;
    l->cb.rand(l->cb.ctx, t.salt, 8);
    p2_intro_mask(to->s.sess, t.salt, token, t.masked);
    memcpy(t.ip, a.ip, 4); t.port = a.port;
    t.name_len = (uint8_t)p2_links_shown_name(l, row_of(l, about), name); t.name = name;
    len = p2_intro_build(&t, body, sizeof body);
    for (int k = 0; k < 3; k++) send_on(l, to, P2_D_INTRO, body, (size_t)len, l->tx, sizeof l->tx);
    l->stats.intro_tx++;
}

/* Introduce a and b to each other; nothing is sent unless both halves can be (_intro_pair, h:2724) */
static int intro_pair(p2_links_t *l, p2_lpeer_t *a, p2_lpeer_t *b) {
    p2_addr_t x;
    uint8_t token[P2_KEY_LEN];
    if (!intro_addr(l, a, b, &x) || !intro_addr(l, b, a, &x)) return 0;
    l->cb.rand(l->cb.ctx, token, sizeof token);
    send_intro(l, a, b, token);
    send_intro(l, b, a, token);
    wipe(token, sizeof token);
    return 1;
}
static int mesh_peer(const p2_lpeer_t *q) {
    return q->state == P2_PS_LINKED && (q->flags & P2_PF_SESS) && (q->flags & P2_PF_MEMBERS) &&
           !(q->lflags & (P2_L_FULL | P2_L_LEFT));
}

static void mesh(p2_links_t *l, uint32_t now) {                    /* _mesh (h:3820) */
    for (int i = 0; i < l->n_order; i++) {
        p2_lpeer_t *a = &l->peers[l->order[i]];
        if (!mesh_peer(a)) continue;
        for (int j = i + 1; j < l->n_order; j++) {
            p2_lpeer_t *b = &l->peers[l->order[j]];
            uint64_t common;
            int key, ia, ib, lower = 0;
            if (!mesh_peer(b)) continue;
            key = tri(l->order[i], l->order[j]);
            ia = id_find(l, a->hid); ib = id_find(l, b->hid);
            if ((ib >= 0 && ((a->members >> ib) & 1)) || (ia >= 0 && ((b->members >> ia) & 1))) {
                l->pair_flags[key] &= (uint8_t)~1;
                continue;
            }
            common = a->members & b->members;
            for (int k = 0; k < P2_IDS_MAX && !lower; k++)
                lower = ((common >> k) & 1) && memcmp(l->ids[k], l->hid, P2_HID) < 0;
            if (lower) continue;                                   /* a lower id linked to both does it */
            if (!(l->pair_flags[key] & 1)) { l->pair_flags[key] |= 1; l->pair_seen[key] = now; }
            if ((uint32_t)(now - l->pair_seen[key]) < P2_MESH_SETTLE_MS) continue;
            if ((l->pair_flags[key] & 2) && (uint32_t)(now - l->pair_sent[key]) < P2_MESH_RETRY_MS) continue;
            if (!intro_pair(l, a, b)) continue;
            l->pair_flags[key] |= 2; l->pair_sent[key] = now;
        }
    }
}

/* An older helper (no member list) is introduced the version 5 way, on its first INFO: to the players we have
 * played with (_introduce, h:2703) */
static void introduce(p2_links_t *l, p2_lpeer_t *n) {
    int done = 0;
    if (n->flags & P2_PF_MEMBERS) return;
    for (int k = 0; k < l->n_order && done < P2_MAX_PEERS - 1; k++) {
        p2_lpeer_t *q = &l->peers[l->order[k]];
        if (q == n || !(q->flags & P2_PF_PLAYED) || q->state != P2_PS_LINKED || !(q->flags & P2_PF_SESS)) continue;
        done++;
        intro_pair(l, n, q);
    }
}

static void relink(p2_links_t *l, uint32_t now) {                  /* _relink (h:3340), without the house's part */
    if (p2_links_full(l)) return;
    for (int k = 0; k < P2_RECENT_MAX; k++) {
        p2_recent_t *r = &l->recent[k];
        p2_lpeer_t *p;
        p2_hs_t *h;
        p2_addr_t addr, real;
        int has_real, held = 0, fast;
        if (!r->used || !is_recent(r, now)) continue;
        p = peer_by(l, r->hid);
        if (p != NULL && p->state == P2_PS_LINKED) continue;
        addr = p ? p->addr : r->addr;
        real = addr; real.port = p ? p->ext_port : r->ext_port;
        has_real = real.port != 0 && !addr_eq(&real, &addr) && !p2_ip_private(addr.ip);
        for (int q = 0; q < P2_MAX_PEERS; q++) {
            const p2_lpeer_t *o = &l->peers[q];
            p2_addr_t oreal;
            if (o->state != P2_PS_LINKED) continue;
            oreal = o->addr; oreal.port = o->ext_port;
            held |= addr_eq(&o->addr, &addr);
            if (addr_eq(&o->addr, &real) || addr_eq(&oreal, &real)) has_real = 0;
        }
        if (held && !has_real) { forget_recent(l, r->hid); continue; }   /* another holds its address now */
        if (path_blocked(l, &addr)) continue;
        if (r->has_next && ago(now, r->relink_next) < 0) continue;
        fast = (uint32_t)(now - l->started) < P2_RELINK_FAST_FOR_MS || (p != NULL && (uint32_t)(now - p->since) < P2_RELINK_FAST_FOR_MS);
        r->has_next = 1; r->relink_next = now + (fast ? P2_RELINK_FAST_MS : P2_RELINK_SLOW_MS);
        h = hs_of(l, r->hid);
        if (h != NULL && (h->flags & P2_HS_VOUCH)) continue;       /* an introduction's exchange with it is under way (h:3417 of 3e9116826) */
        if (h == NULL || memcmp(h->key, r->token, P2_KEY_LEN)) h = hs_new(l, r->hid, r->token, NULL, 0, 0);
        if (h == NULL) continue;
        if (p2_ip_lan(addr.ip) && house_mode(l) == P2_HOUSE_AUTO && house_ip(l) == NULL && l->stun_host &&
            !l->has_house_stun && !l->mm_busy && !house_inside(l, now)) {
            l->has_house_stun = 1; l->house_stun = now;            /* Automatic: our public address first, and we do not know it yet */
            ev(l, P2_LK_STUN, -1, NULL);
        }
        if (p2_ip_lan(addr.ip) && house_first(l, now)) {
            /* Automatic: a helper last linked on our LAN is called at our public address first, on its forwarded
             * port (h:3371) */
            const uint8_t *ip = house_ip(l);
            int t = house_try_of(l, r->hid);
            if (t < 0) t = house_try_new(l, r->hid, now, 0);
            if (t >= 0) {
                if (ip != NULL) {
                    p2_addr_t pub;
                    int taken = 0;
                    memcpy(pub.ip, ip, 4);
                    pub.port = (p ? p->ext_port : r->ext_port) ? (p ? p->ext_port : r->ext_port) : addr.port;
                    for (int q = 0; q < P2_MAX_PEERS; q++) {
                        const p2_lpeer_t *o = &l->peers[q];
                        p2_addr_t oreal;
                        if (o->state != P2_PS_LINKED) continue;
                        oreal = o->addr; oreal.port = o->ext_port;
                        taken |= addr_eq(&o->addr, &pub) || addr_eq(&oreal, &pub);
                    }
                    if (!taken) { l->house_try[t].tried = 1; hello(l, &pub, h->n, NULL, h->key, 0, 0); }
                }
                if (ago(now, l->house_try[t].since) < P2_HOUSE_PUBLIC_MS) {
                    if (ago(r->relink_next, l->house_try[t].since + P2_HOUSE_PUBLIC_MS) > 0) r->relink_next = l->house_try[t].since + P2_HOUSE_PUBLIC_MS;
                    continue;
                }
            }
        }
        if (!held) hello(l, &addr, h->n, NULL, h->key, 0, 0);
        if (has_real) hello(l, &real, h->n, NULL, h->key, 0, 0);
    }
}

static int door_candidate(const p2_links_t *l, const p2_lpeer_t *p, uint32_t now) {   /* _door_candidate (h:3537) */
    if (p->state != P2_PS_LINKED || !(p->flags & P2_PF_SESS) || !(p->flags & P2_PF_MEMBERS) || ago(now, p->last_rx) > P2_DOOR_QUIET_MS) return 0;
    if ((p->lflags & (P2_L_LOBBY | P2_L_PRESENT | P2_L_FULL | P2_L_LEFT)) != (P2_L_LOBBY | P2_L_PRESENT)) return 0;
    if (!(p->flags & P2_PF_EXT_IP)) return 1;
    for (int k = 0; k < P2_MAX_PEERS; k++) {                       /* its household's console may be in a stock wait */
        const p2_lpeer_t *q = &l->peers[k];
        if (q != p && q->state == P2_PS_LINKED && (q->flags & P2_PF_EXT_IP) && (q->flags & P2_PF_MEMBERS) &&
            !memcmp(q->ext_ip, p->ext_ip, 4) && !(q->lflags & P2_L_PRESENT) && q->absent < P2_HOUSE_BLOCK_S) return 0;
    }
    return 1;
}

static void update_door(p2_links_t *l, uint32_t now) {             /* _update_door (h:3546) */
    int door = 1, others = 0, decline;
    for (int k = 0; k < P2_MAX_PEERS; k++) {
        p2_lpeer_t *p = &l->peers[k];
        if (p->state == P2_PS_FREE) continue;
        if (!door_candidate(l, p, now)) { p->flags &= (uint8_t)~P2_PF_DOOR_SEEN; continue; }
        others = 1;
        if (!(p->flags & P2_PF_DOOR_SEEN)) { p->flags |= P2_PF_DOOR_SEEN; p->door_seen = now; }
        if (memcmp(p->hid, l->hid, P2_HID) <= 0 && (uint32_t)(now - p->door_seen) >= P2_DOOR_SETTLE_MS) door = 0;
    }
    decline = l->in_game && others;
    if (decline != l->decline) { l->decline = (uint8_t)decline; info_all(l, now); }
    if (decline) door = 0;                                         /* we say "full": every helper passes us over */
    if (door != l->door) { l->door = (uint8_t)door; ev(l, P2_LK_DOOR, -1, &door); }
}

void p2_links_tick(p2_links_t *l, uint64_t now64) {                /* tick (h:3209) */
    uint32_t now = T(now64);
    uint8_t rows[P2_MAX_PEERS];
    int n_rows = l->n_order, any = 0;
    int waits = house_tick(l, now);
    for (int k = 0; k < P2_CANDS_MAX; k++) {
        p2_cand_t *c = &l->cands[k];
        if (!c->used) continue;
        /* ours: while a held HELLO waits for the group power no candidate ends: it is decided next tick as the
         * helper decides it in this one */
        if (ago(now, c->deadline) >= 0 && waits) continue;
        if (ago(now, c->deadline) >= 0) {
            p2_addr_t a = c->addr;
            c->used = 0;
            ev(l, P2_LK_CAND_DEAD, -1, &a);
        } else if (ago(now, c->next_hello) >= 0) {
            c->next_hello = now + P2_HELLO_MS;
            if (!path_blocked(l, &c->addr)) hello(l, &c->addr, c->n, NULL, NULL, 1, 0);
            if (c->lan_target && house_mode(l) != P2_HOUSE_INTERNET && !house_early(l, c->since, now))
                lan_hello(l, c->lan_target, c->n, NULL, 1);
        }
    }
    for (int k = 0; k < P2_VOUCH_MAX; k++) {
        p2_vouch_t *v = &l->vouch[k];
        if (!v->used) continue;
        if (ago(now, v->until) >= 0) wipe(v, sizeof *v);
        else if (ago(now, v->next_hello) >= 0) {                   /* heard already: an answer was lost (n:3265) */
            v->next_hello = now + (v->has_hid ? P2_RELINK_FAST_MS : P2_HELLO_MS);
            if (!path_blocked(l, &v->addr)) hello(l, &v->addr, v->n, NULL, v->token, 0, 0);
            if (!v->has_hid && l->has_ext && !memcmp(v->addr.ip, l->ext.ip, 4) && house_mode(l) != P2_HOUSE_INTERNET &&
                !house_early(l, v->until - P2_VOUCH_MS, now))
                vouch_lan(l, v, now);                              /* one household: our router may not hairpin */
        }
    }
    for (int k = 0; k < P2_HS_MAX; k++)
        if ((l->hs[k].flags & P2_HS_USED) && (l->hs[k].flags & P2_HS_UNTIL) && ago(now, l->hs[k].until) >= 0) hs_free(&l->hs[k]);
    memcpy(rows, l->order, sizeof rows);
    for (int k = 0; k < n_rows; k++) {
        p2_lpeer_t *p = &l->peers[rows[k]];
        if (p->state == P2_PS_LINKED && ago(now, p->last_rx) > P2_LOSS_MS) {
            p->state = P2_PS_LOST; p->since = now;
            save_state(l, now);
            ev(l, P2_LK_LOST, rows[k], NULL);
        } else if (p->state == P2_PS_LOST && ago(now, p->since) > P2_LOST_KEEP_MS) {
            free_row(l, rows[k]);
            continue;
        } else if (p->state == P2_PS_GONE && ago(now, p->since) > P2_GONE_KEEP_MS) {
            free_row(l, rows[k]);
            continue;
        }
        if (p->state != P2_PS_GONE && ago(now, p->next_info) >= 0) {
            /* our last HELLO may be lost: again, until the first datagram of that session arrives (h:3338 of
             * 3e9116826; a helper that has the session ignores it). A session made by a HELLO exchange has its
             * nonces (the helper's p.sess_nonces): one given by hand, as the tests' twin gives it, has none */
            if (p->state == P2_PS_LINKED && !p->s.rx_max && (p->flags & P2_PF_SESS) && memcmp(p->n_mine, ZERO8, 8))
                hello(l, &p->addr, p->n_mine, p->n_theirs, p->token, 0, 1);
            info(l, p, now);
        }
        if (p->state != P2_PS_LINKED) continue;
        any = 1;
        /* ours, beside the helper's once-a-second one above: after a session by the kept token the HELLO that
         * ended our side is said again every half second until the peer is heard on it. A helper older than
         * 3e9116826 says nothing again itself, and a new session under loss costs it the link without this
         * (measured: the groups scenes at 10% loss; to the helper a repeat of it is nothing, h:2620-2625) */
        if (p->reply_left && ago(now, p->reply_next) >= 0) {
            p->reply_left--; p->reply_next = now + P2_HELLO_MS;
            hello(l, &p->addr, p->n_mine, p->n_theirs, p->token, 0, 1);
        }
        /* ours: a new session before either counter ends (the helper's own sender stops at its end) */
        if (!p->rekey && (p->s.tx_ctr >= l->rekey_at || p->s.rx_max >= l->rekey_at)) {
            p->rekey = 1; p->rekey_next = now; l->stats.rekeys++;
        }
        if (p->rekey && ago(now, p->rekey_next) >= 0) {
            p2_hs_t *h = hs_of(l, p->hid);
            p->rekey_next = now + P2_HELLO_MS;
            if (h == NULL || memcmp(h->key, p->token, P2_KEY_LEN)) h = hs_new(l, p->hid, p->token, NULL, 0, 0);
            if (h != NULL) hello(l, &p->addr, h->n, NULL, p->token, 0, 0);
        }
    }
    relink(l, now);
    update_door(l, now);
    mesh(l, now);
    if (l->in_lobby) lan_announce(l, now);                         /* (h:3746) */
    if (ago(now, l->next_save) >= 0) {
        l->next_save = now + P2_SAVE_MS;
        if (any) save_state(l, now);
    }
}

/* ---- the caller's calls ---- */

void p2_links_init(p2_links_t *l, const p2_links_cb_t *cb, const uint8_t hid[P2_HID],
                   const uint8_t dh_x[P2_DH_EXP_LEN], uint64_t now) {
    memset(l, 0, sizeof *l);
    l->cb = *cb;
    memcpy(l->hid, hid, P2_HID); memcpy(l->dh_x, dh_x, P2_DH_EXP_LEN);
    l->next_idx = 1;
    l->started = T(now); l->next_save = T(now) + P2_SAVE_MS;
    l->rekey_at = P2_REKEY_AT;
    l->local.absent = P2_ABSENT_NEVER;
    memset(l->lan_addr, 255, 4);
    for (int k = 0; k < 9; k++) l->lan_ports[k] = (uint16_t)(20011 + k);   /* LAN_PORTS (h:192) */
    l->n_lan_ports = 9;
    l->bcast_ports[0] = 20011; l->n_bcast_ports = 1;                /* DEFAULT_UDP_PORT */
    p2_pow_begin(&l->pow, NULL, l->dh_x);
    l->pow_job = 1;
}

void p2_links_set_ext(p2_links_t *l, const p2_addr_t *ext) {
    l->has_ext = ext != NULL;
    if (ext) l->ext = *ext;
}

void p2_links_local_changed(p2_links_t *l, uint64_t now) { info_all(l, T(now)); }

void p2_links_set_game(p2_links_t *l, uint64_t now, int on) {
    l->in_game = on != 0;
    update_door(l, T(now));
}

int p2_links_candidate(p2_links_t *l, uint64_t now64, const p2_addr_t *addr) { return lobby_cand(l, addr, T(now64)); }

void p2_links_join_lobby(p2_links_t *l, uint64_t now) {           /* join_lobby (h:3452) */
    l->in_lobby = 1;
    l->cb.rand(l->cb.ctx, l->lan_n, P2_NONCE_LEN);
    l->lan_since = l->lan_next = T(now);
    lan_announce(l, T(now));                                       /* at once, as the helper's lobby tick does (h:3745-3747) */
}
void p2_links_set_house(p2_links_t *l, uint64_t now, int mode) {   /* set_house (h:1387) */
    if (mode < P2_HOUSE_AUTO || mode > P2_HOUSE_HOME || mode == l->house) return;
    l->house = (uint8_t)mode;
    save_state(l, T(now));
}
void p2_links_set_wall(p2_links_t *l, uint32_t wall_s) { l->wall = wall_s; }
void p2_links_set_stun(p2_links_t *l, int host, int busy) { l->stun_host = host != 0; l->mm_busy = busy != 0; }

static void hang_up(p2_links_t *l, int r, uint32_t now, int remember) {
    p2_lpeer_t *p = &l->peers[r];
    uint8_t hid[P2_HID];
    int slot = -1, oldest = -1;
    memcpy(hid, p->hid, P2_HID);
    if (p->state != P2_PS_GONE) bye(l, p, P2_BYE_HANGUP);
    free_row(l, r);
    forget_recent(l, hid);
    if (!remember) return;
    for (int k = 0; k < P2_HUNG_MAX; k++) {                        /* hung_up[hid] = now + RECENT_S (h:1971) */
        if (l->hung[k].used && ago(now, l->hung[k].until) >= 0) l->hung[k].used = 0;
        if (l->hung[k].used && !memcmp(l->hung[k].hid, hid, P2_HID)) { l->hung[k].until = now + P2_RECENT_MS; return; }
        if (!l->hung[k].used) slot = k;
        else if (oldest < 0 || l->hung[k].order < l->hung[oldest].order) oldest = k;
    }
    if (slot < 0) slot = oldest;
    l->hung[slot].used = 1; memcpy(l->hung[slot].hid, hid, P2_HID);
    l->hung[slot].until = now + P2_RECENT_MS; l->hung[slot].order = ++l->vouch_order;
}

void p2_links_played(p2_links_t *l, uint64_t now, int peer) {     /* mark_played (h:2697) */
    if (peer < 0 || peer >= P2_MAX_PEERS || l->peers[peer].state == P2_PS_FREE || (l->peers[peer].flags & P2_PF_PLAYED)) return;
    l->peers[peer].flags |= P2_PF_PLAYED;
    save_state(l, T(now));
}

int p2_links_drop(p2_links_t *l, uint64_t now, int peer) {         /* drop (h:1966) */
    int hit = 0;
    for (int r = 0; r < P2_MAX_PEERS; r++)
        if (l->peers[r].state != P2_PS_FREE && (peer < 0 || peer == r)) { hang_up(l, r, T(now), 1); hit = 1; }
    return hit;
}

void p2_links_leave_lobby(p2_links_t *l, uint64_t now, const uint8_t *partner) {      /* leave_lobby (h:3475) */
    l->in_lobby = 0;
    for (int r = 0; r < P2_MAX_PEERS; r++) {
        const p2_lpeer_t *p = &l->peers[r];
        if (partner != NULL && !memcmp(p->hid, partner, P2_HID)) continue;
        /* household links stay: they carry the stock-session guard (_household_peer, h:3518) */
        if (p->state != P2_PS_FREE && p->state != P2_PS_GONE && !household(l, p)) hang_up(l, r, T(now), 0);
    }
    memset(l->cands, 0, sizeof l->cands);
    wipe(l->vouch, sizeof l->vouch);
    info_all(l, T(now));
}

void p2_links_shutdown(p2_links_t *l, uint64_t now) {              /* shutdown (h:2121) */
    (void)now;
    for (int k = 0; k < l->n_order; k++) {
        p2_lpeer_t *p = &l->peers[l->order[k]];
        if (p->state != P2_PS_GONE) bye(l, p, P2_BYE_STOPPING);
    }
}

uint16_t p2_links_ping_ms(const p2_links_t *l, int peer) {         /* ping_ms (h:1844): the whole way, console to console */
    const p2_lpeer_t *p;
    double v;
    uint32_t f;
    if (peer < 0 || peer >= P2_MAX_PEERS) return 0xFFFF;
    p = &l->peers[peer];
    if (p->state != P2_PS_LINKED || !(p->flags & P2_PF_RTT) || !l->local.line_ms || !p->line4) return 0xFFFF;
    v = p->rtt * 1000.0;
    f = (uint32_t)v;
    if (v - f > 0.5 || (v - f == 0.5 && (f & 1))) f++;             /* Python's round: to the even one at a half */
    f += l->local.line_ms + 4u * p->line4;
    return f > 0xFFFE ? 0xFFFE : (uint16_t)f;
}
