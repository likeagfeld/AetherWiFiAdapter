/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the rooms. See p2_rooms.h. Written from the Rooms class of Rudger's helper
 * (sbhelper.py at 369c47ca); h:line names the helper's line a rule comes from. */
#include <string.h>

#include "p2_room_games.h"
#include "p2_rooms.h"

#if P2_ROOMS_MAX >= 254
#error "a room's handle is one byte, 1..254: P2_ROOMS_MAX must stay under 254"
#endif

#define HID P2_RW_HID

static const p2_self_t *self(const p2_rooms_t *t) { return t->links->self(t->links->ctx); }
static int same(const uint8_t *a, const uint8_t *b) { return !memcmp(a, b, HID); }
static int is_me(const p2_rooms_t *t, const uint8_t *hid) { return same(hid, self(t)->hid); }

/* A copy of what the peers' side knows of hid: its pointer does not outlast the next question. */
static int peer(const p2_rooms_t *t, const uint8_t *hid, p2_peer_t *out)
{
    const p2_peer_t *p = t->links->peer_by_hid(t->links->ctx, hid);
    if (!p) return 0;
    *out = *p;
    return 1;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t get32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

/* ---- who is who ---- */

/* Rooms._linked, h:8992. */
static int linked(const p2_rooms_t *t, const uint8_t *hid)
{
    p2_peer_t p;
    if (is_me(t, hid)) return 1;
    return peer(t, hid, &p) && p.state == P2_PEER_LINKED && p.sess && !(p.lflags & P2_L_LEFT);
}

/* Rooms.reconnecting, h:9463. */
static int reconnecting(const p2_rooms_t *t, const uint8_t *hid)
{
    p2_peer_t p;
    if (is_me(t, hid)) return self(t)->away_said;
    return peer(t, hid, &p) && p.state == P2_PEER_LINKED && (p.xflags & P2_X_RECONNECTING);
}

/* Rooms._idx, h:10781: the console's number for a player, -1 none. */
static int idx_of(const p2_rooms_t *t, const uint8_t *hid)
{
    p2_peer_t p;
    if (is_me(t, hid)) return 0;
    return peer(t, hid, &p) && p.state != P2_PEER_GONE ? p.idx : -1;
}

/* Rooms.name_of, h:8984: ours, a peer's as shown, else the room's own for it, else PLAYER. */
static uint8_t name_of(p2_rooms_t *t, const uint8_t *hid, const uint8_t *room_name, uint8_t room_len, uint8_t *out)
{
    p2_peer_t p;
    if (is_me(t, hid)) {
        const p2_self_t *me = self(t);
        memcpy(out, me->name, me->name_len);
        return me->name_len;
    }
    if (peer(t, hid, &p) && p.name_len) return (uint8_t)p2_people_name(t->people, t->links, &p, out);
    if (room_len) {
        memcpy(out, room_name, room_len);
        return room_len;
    }
    memcpy(out, "PLAYER", 6);
    return 6;
}

/* ---- the rooms kept ---- */

static p2_room_entry_t *find(p2_rooms_t *t, uint32_t rid)
{
    unsigned i;
    for (i = 0; i < P2_ROOMS_MAX; i++) {
        if (t->e[i].used && t->e[i].rid == rid) return &t->e[i];
    }
    return NULL;
}

/* The rooms in the order the helper's dict holds them: by when each was first kept. after: the last one seen. */
static p2_room_entry_t *next_kept(p2_rooms_t *t, const p2_room_entry_t *after)
{
    p2_room_entry_t *best = NULL;
    unsigned         i;
    for (i = 0; i < P2_ROOMS_MAX; i++) {
        p2_room_entry_t *e = &t->e[i];
        if (!e->used || (after && e->born <= after->born)) continue;
        if (!best || e->born < best->born) best = e;
    }
    return best;
}

/* Rooms._forget, h:9149. */
static void forget(p2_room_entry_t *e) { memset(e, 0, sizeof(*e)); }

static int is_mine(const p2_rooms_t *t, uint32_t rid) { return t->has_mine && t->mine == rid; }

/* ---- the starts of the listed rooms ---- */

static p2_rooms_start_t *start_of(p2_rooms_t *t, uint32_t rid)
{
    unsigned i;
    for (i = 0; i < P2_ROOMS_STARTS; i++) {
        if (t->starts[i].used && t->starts[i].rid == rid) return &t->starts[i];
    }
    return NULL;
}

/* The place for rid's start, made if there is one: a free place, else that of a room no longer listed, else,
 * for the room we are in, another room's. */
static p2_rooms_start_t *start_keep(p2_rooms_t *t, uint32_t rid)
{
    p2_rooms_start_t *s = start_of(t, rid);
    unsigned          i;
    for (i = 0; i < P2_ROOMS_STARTS && !s; i++) {
        if (!t->starts[i].used || !find(t, t->starts[i].rid)) s = &t->starts[i];
    }
    if (!s && is_mine(t, rid)) s = &t->starts[0];
    if (!s) return NULL;
    if (!s->used || s->rid != rid) {
        memset(s, 0, sizeof(*s));
        s->used = 1;
        s->rid = rid;
    }
    return s;
}

static p2_room_entry_t *keep(p2_rooms_t *t, uint32_t rid)
{
    p2_rooms_start_t *s = start_of(t, rid);         /* Rooms._forget's done.pop, h:9153: this is a new room */
    p2_room_entry_t *e = NULL, *old = NULL;
    unsigned         i;
    for (i = 0; i < P2_ROOMS_MAX && !e; i++) {
        if (!t->e[i].used) e = &t->e[i];
    }
    for (i = 0; i < P2_ROOMS_MAX && !e; i++) {      /* full, which the helper's never is: the one heard longest ago */
        p2_room_entry_t *x = &t->e[i];
        if (is_mine(t, x->rid) || (t->has_joining && t->joining == x->rid)) continue;
        if (!old || x->heard < old->heard) old = x;
    }
    if (!e) e = old;
    if (!e) return NULL;
    if (s) s->used = 0;
    if (t->born == 0xFFFF) {            /* the count is at its end: the rooms kept are numbered from 1, in order */
        p2_room_entry_t *x = NULL;
        uint16_t         n = 0;
        while ((x = next_kept(t, x)) != NULL) x->born = ++n;    /* each new number is at most its old one */
        t->born = n;
    }
    memset(e, 0, sizeof(*e));
    e->used = 1;
    e->rid = rid;
    e->born = ++t->born;
    e->told_out = P2_ROOMS_NEVER;
    return e;
}

/* Rooms.handle, h:9138: a room's number for the console, given when it is first shown. */
static uint8_t handle_of(p2_rooms_t *t, p2_room_entry_t *e)
{
    unsigned i, taken = 1;
    if (e->handle) return e->handle;
    while (taken) {
        taken = t->next_handle == 0 || t->next_handle == 0xFF;
        for (i = 0; i < P2_ROOMS_MAX && !taken; i++) taken = t->e[i].used && t->e[i].handle == t->next_handle;
        if (taken) t->next_handle = (uint8_t)(t->next_handle % 254 + 1);
    }
    e->handle = t->next_handle;
    t->next_handle = (uint8_t)(t->next_handle % 254 + 1);
    return e->handle;
}

static const uint8_t NOBODY[HID];

/* ---- the ids of the listed rooms' members, each kept once ---- */

static const uint8_t *id_at(const p2_rooms_t *t, uint8_t at) { return at < P2_ROOMS_IDS ? t->ids[at] : NOBODY; }

static void ids_in_use(const p2_rooms_t *t, uint8_t used[P2_ROOMS_IDS])
{
    unsigned i, k;
    memset(used, 0, P2_ROOMS_IDS);
    for (i = 0; i < P2_ROOMS_MAX; i++) {
        const p2_room_entry_t *e = &t->e[i];
        for (k = 0; e->used && k < e->n_members; k++) {
            if (e->members[k] < P2_ROOMS_IDS) used[e->members[k]] = 1;
        }
    }
}

/* The place of hid, given one if it has none. With every place taken by a member of a listed room, one that is
 * no peer of ours gives its place to one that is (or to us); another that is no peer gets none. */
static uint8_t id_of(p2_rooms_t *t, const uint8_t *hid)
{
    uint8_t   used[P2_ROOMS_IDS];
    p2_peer_t p;
    unsigned  i, k;
    if (same(hid, NOBODY)) return P2_ROOMS_NO_ID;
    for (i = 0; i < P2_ROOMS_IDS; i++) {
        if (same(t->ids[i], hid)) return (uint8_t)i;
    }
    for (i = 0; i < P2_ROOMS_IDS && !same(t->ids[i], NOBODY); i++) {}
    if (i == P2_ROOMS_IDS) {            /* none free: the places no listed room names any more are */
        ids_in_use(t, used);
        for (k = 0; k < P2_ROOMS_IDS; k++) {
            if (!used[k]) {
                memset(t->ids[k], 0, HID);
                if (i == P2_ROOMS_IDS) i = k;
            }
        }
    }
    if (i == P2_ROOMS_IDS && (is_me(t, hid) || peer(t, hid, &p))) {
        for (i = 0; i < P2_ROOMS_IDS && (is_me(t, t->ids[i]) || peer(t, t->ids[i], &p)); i++) {}
        for (k = 0; i < P2_ROOMS_IDS && k < P2_ROOMS_MAX; k++) {
            unsigned m;
            for (m = 0; m < t->e[k].n_members; m++) {
                if (t->e[k].members[m] == i) t->e[k].members[m] = P2_ROOMS_NO_ID;
            }
        }
    }
    if (i == P2_ROOMS_IDS) return P2_ROOMS_NO_ID;
    for (k = 0; k < P2_ROOMS_STARTS; k++)       /* the place was another's before */
        t->starts[k].played[i >> 3] = (uint8_t)(t->starts[k].played[i >> 3] & ~(1u << (i & 7)));
    memcpy(t->ids[i], hid, HID);
    return (uint8_t)i;
}

static int entry_place(const p2_rooms_t *t, const p2_room_entry_t *e, const uint8_t *hid)  /* -1: not a member */
{
    unsigned i;
    for (i = 0; i < e->n_members; i++) {
        if (e->members[i] < P2_ROOMS_IDS && same(t->ids[e->members[i]], hid)) return (int)i;
    }
    return -1;
}

static int entry_has(const p2_rooms_t *t, const p2_room_entry_t *e, const uint8_t *hid)
{
    return entry_place(t, e, hid) >= 0;
}

static int room_member(const p2_room_t *r, const uint8_t *hid)
{
    unsigned i;
    for (i = 0; i < r->n_members; i++) {
        if (same(r->members[i].hid, hid)) return (int)i;
    }
    return -1;
}

static int in_list(const uint8_t (*list)[HID], unsigned n, const uint8_t *hid)
{
    unsigned i;
    for (i = 0; i < n; i++) {
        if (same(list[i], hid)) return (int)i;
    }
    return -1;
}

static int seat_of(const p2_room_t *r, const uint8_t *hid)
{
    unsigned i;
    for (i = 0; i < r->n_seats; i++) {
        if (same(r->seats[i].hid, hid)) return (int)i;
    }
    return -1;
}

static int seat_taken(const p2_room_t *r, unsigned i) { return !same(r->seats[i].hid, NOBODY); }

/* What the list and the rules read of a room as it was just sent. */
static void entry_from(p2_rooms_t *t, p2_room_entry_t *e, const p2_room_t *r, const uint8_t *me, uint64_t now)
{
    unsigned i;
    int      host;
    p2_rooms_start_t *s = r->start.stamp ? start_keep(t, e->rid) : start_of(t, e->rid);
    e->ver = r->ver;
    e->game = r->game;
    memcpy(e->host, r->host, HID);
    e->is_private = r->is_private;
    e->playing = r->playing;
    e->phase = r->phase;
    e->n_seats = r->n_seats;
    e->taken = 0;
    for (i = 0; i < r->n_seats; i++) e->taken = (uint8_t)(e->taken + seat_taken(r, i));
    e->n_members = 0;                   /* its old members' places are free for its new ones */
    for (i = 0; i < r->n_members; i++) {
        e->members[i] = id_of(t, r->members[i].hid);
        e->n_members = (uint8_t)(i + 1);
    }
    if (s) {
        if (s->stamp != r->start.stamp) memset(s->played, 0, sizeof(s->played));     /* who played: of one start */
        s->stamp = r->start.stamp;
        s->game = r->start.game;
        s->in_start = 0;
    }
    for (i = 0; s && i < r->n_members; i++) {
        const uint8_t *hid = r->members[i].hid;
        if (r->start.stamp && (in_list(r->start.plays, r->start.n_plays, hid) >= 0 ||
                               in_list(r->start.watchers, r->start.n_watchers, hid) >= 0))
            s->in_start = (uint16_t)(s->in_start | 1u << i);
    }
    e->invites_us = in_list(r->invites, r->n_invites, me) >= 0;
    host = room_member(r, r->host);
    e->host_name_len = host < 0 ? 0 : r->members[host].name_len;
    if (host >= 0) memcpy(e->host_name, r->members[host].name, e->host_name_len);
    e->heard = now;
    e->told_out = P2_ROOMS_NEVER;
}

/* ---- what our player is told ---- */

/* Rooms._tell, h:9240. */
static void tell(p2_rooms_t *t, uint64_t now, const uint8_t *text, size_t n)
{
    t->news_seq = (uint8_t)(t->news_seq % 255 + 1);
    t->news_len = (uint8_t)(n < P2_ROOM_NEWS ? n : P2_ROOM_NEWS);
    memcpy(t->news, text, t->news_len);
    t->news_inf = t->news_held;
    t->news_until = now + P2_ROOM_NEWS_US;
}

static size_t add(uint8_t *out, size_t at, size_t cap, const void *text, size_t n)
{
    if (n > cap - at) n = cap - at;
    memcpy(out + at, text, n);
    return at + n;
}

#define ADD(s) at = add(line, at, sizeof(line), s, sizeof(s) - 1)

static void note(p2_rooms_t *t, uint64_t now, uint8_t code)
{
    t->note = code;
    t->note_inf = 0;
    t->note_until = now + P2_ROOM_NOTE_US;
}

/* ---- asking a room's host (Rooms._req, h:9890) ---- */
static int req(p2_rooms_t *t, uint64_t now, const uint8_t *host, uint32_t rid, uint32_t game, uint8_t op, uint8_t a)
{
    p2_peer_t p;
    uint8_t   body[6 + P2_VERS_PICK_LEN];
    unsigned  i, n = 0;
    size_t    len;
    if (!peer(t, host, &p) || !p.sess) return AEL_E_NO_PEER;
    put32(body, rid);
    body[4] = op;
    body[5] = a;
    len = 6 + p2_vers_trailer(&t->vers, game, body + 6);       /* a listed game: which disc our console has */
    for (i = 0; i < 3; i++) t->links->send(t->links->ctx, host, P2_D_ROOM_REQ, body, len);
    for (i = 0; i < t->n_req_to; i++) {         /* its refusal is listened for this long */
        if (t->req_to[i].until > now && !same(t->req_to[i].hid, host)) t->req_to[n++] = t->req_to[i];
    }
    if (n == P2_ROOMS_REQ_TO) n--;
    memcpy(t->req_to[n].hid, host, HID);
    t->req_to[n].until = now + P2_ROOM_NOTE_US;
    t->n_req_to = (uint8_t)(n + 1);
    return 0;
}

static int declined(const p2_rooms_t *t, uint32_t rid)
{
    unsigned i;
    for (i = 0; i < t->n_declined; i++) {
        if (t->declined[i] == rid) return 1;
    }
    return 0;
}

static void undecline(p2_rooms_t *t, uint32_t rid)
{
    unsigned i, n = 0;
    for (i = 0; i < t->n_declined; i++) {
        if (t->declined[i] != rid) t->declined[n++] = t->declined[i];
    }
    t->n_declined = (uint8_t)n;
}

/* Rooms.invited, h:9170. */
static int invited(const p2_rooms_t *t, const p2_room_entry_t *e)
{
    const p2_self_t *me = self(t);
    return !(me->lobby_on && !me->in_lobby) && e->invites_us && !declined(t, e->rid) && !is_mine(t, e->rid);
}

static int busy(uint8_t phase)                  /* Rooms._busy, h:9651 */
{
    return phase == P2_PH_LOADING || phase == P2_PH_WAITING ? AEL_E_STARTING : phase == P2_PH_PLAYING ? AEL_E_PLAYING : 0;
}

/* ---- text: n counts every byte said; those past cap are not kept ---- */
typedef struct {
    uint8_t *b;
    size_t   cap, n;
} txt_t;

static void tx(txt_t *x, const void *s, size_t n)
{
    size_t room = x->n < x->cap ? x->cap - x->n : 0;
    memcpy(x->b + (room ? x->n : 0), s, n < room ? n : room);
    x->n += n;
}

static void txs(txt_t *x, const char *s) { tx(x, s, strlen(s)); }

static void txnum(txt_t *x, unsigned v)
{
    uint8_t  d[10];
    unsigned n = 0;
    do d[n++] = (uint8_t)('0' + v % 10); while ((v /= 10) != 0);
    while (n) tx(x, &d[--n], 1);
}

static void txhex8(txt_t *x, uint32_t v)        /* %08X */
{
    uint8_t  d[8];
    unsigned i;
    for (i = 0; i < 8; i++) d[i] = (uint8_t)"0123456789ABCDEF"[(v >> (28 - 4 * i)) & 15];
    tx(x, d, 8);
}

static size_t kept_len(const txt_t *x) { return x->n < x->cap ? x->n : x->cap; }

/* ---- a room we host (the helper's "the host's side", h:9189-9887) ---- */

#define M_NO_GAME 0x01                  /* a member's flags (h:640) */
#define M_HOST    0x02
#define M_WANTS   0x04
#define M_LOST    0x10
#define M_OLD     0x20
#define M_LOADING 0x40                  /* in the room's start: not on the game's disc yet */
#define M_LOADED  0x80                  /* ... there */
#define P2_L_ROOMS 0x40                 /* INFO: its console shows rooms (h:150) */
#define P2_ROOM_INFO_US 1000000u        /* INFO_S, h:209 */
#define OUT_SMALL       4               /* OUT_SMALL, h:597: counted, but its helper has no memory for the game */
#define P2_ROOM_SEND_US 2000000u        /* ROOM_S, h:538: a room is sent again this often */

static int next_host(const p2_rooms_t *t, const uint8_t (*members)[HID], unsigned n, const uint8_t *host,
                     const uint8_t *passed);
static int  no_games(const p2_rooms_t *t, const uint8_t *hid);
static unsigned used(const p2_room_t *r);
static int  ready(const p2_rooms_t *t, const uint8_t *hid);
static int  silent(p2_rooms_t *t, const uint8_t *hid);
static void news_now(p2_rooms_t *t, uint64_t now, ael_room_t *out);
static void move(p2_rooms_t *t, uint64_t now, const uint8_t *hid, int seat);
static void unstart(p2_rooms_t *t, int back);
static void cancel(p2_rooms_t *t, uint64_t now, int send);
static int  set_game(p2_rooms_t *t, uint64_t now, uint32_t game);
static void set_phase(p2_rooms_t *t, uint64_t now, uint8_t phase);
static int  leave(p2_rooms_t *t, uint64_t now);
static void drop(p2_rooms_t *t, const uint8_t (*hids)[HID], unsigned n);
static void end_here(p2_rooms_t *t, uint32_t sid, uint8_t kind, uint32_t game, uint32_t stamp);
static int  included(const p2_room_start_t *st, const uint8_t *hid);

/* The name a room's news gives hid (Rooms.name_of with our room). */
static void txname(p2_rooms_t *t, txt_t *x, const uint8_t *hid)
{
    uint8_t name[P2_ROOM_NAME];
    int     m = room_member(&t->room, hid);
    tx(x, name, name_of(t, hid, m < 0 ? NULL : t->room.members[m].name, m < 0 ? 0 : t->room.members[m].name_len, name));
}

static int has_game(const p2_rooms_t *t, const uint8_t *hid, uint32_t game)     /* Rooms.has_game, h:8998 */
{
    return t->links->peer_has_game(t->links->ctx, hid, game);
}

static int list_due(const p2_rooms_t *t, const uint8_t *hid)                    /* Links.list_due, h:1862 */
{
    p2_peer_t p;
    if (is_me(t, hid)) return self(t)->list_due;
    return peer(t, hid, &p) ? p.list_due : 0;
}

static int out_why(const p2_rooms_t *t, const uint8_t *hid)                     /* Links.out_why, h:1883 */
{
    p2_peer_t p;
    if (is_me(t, hid)) return self(t)->out_why;
    return peer(t, hid, &p) ? p.out_why : 0;
}

/* Rooms._small, h:9923: that player's helper says it has no memory for game, its room's. */
static int small(const p2_rooms_t *t, const uint8_t *hid, uint32_t game)
{
    p2_peer_t p;
    return game && !is_me(t, hid) && peer(t, hid, &p) && p.small_for == game;
}

static int rooms_client(const p2_rooms_t *t, const uint8_t *hid)                /* Rooms.rooms_client, h:9132 */
{
    p2_peer_t p;
    if (is_me(t, hid)) return self(t)->rooms_client;
    return peer(t, hid, &p) && p.ver >= P2_ROOMS_HELPER_VER && (p.lflags & P2_L_ROOMS);
}

static int in_game_seat(const p2_room_t *r, const uint8_t *hid)                 /* h:9493 */
{
    int s = seat_of(r, hid);
    return s >= 0 && (unsigned)s < used(r);
}

static void drop_hid(uint8_t (*list)[HID], uint8_t *n, const uint8_t *hid)
{
    unsigned i, k = 0;
    for (i = 0; i < *n; i++) {
        if (!same(list[i], hid)) memmove(list[k++], list[i], HID);
    }
    *n = (uint8_t)k;
}

static void drop_request(p2_room_t *r, const uint8_t *hid)
{
    unsigned i, k = 0;
    for (i = 0; i < r->n_requests; i++) {
        if (!same(r->requests[i].hid, hid)) r->requests[k++] = r->requests[i];
    }
    r->n_requests = (uint8_t)k;
}

static void put_seat(p2_room_t *r, unsigned i, const uint8_t *hid)
{
    memcpy(r->seats[i].hid, hid, HID);
    r->seats[i].v = 0;
}

static int spare_seat(const p2_room_t *r, unsigned from)        /* the first open seat from `from` up, -1 none */
{
    unsigned i;
    for (i = from; i < r->n_seats; i++) {
        if (!seat_taken(r, i)) return (int)i;
    }
    return -1;
}

/* Rooms._flags, h:9296. */
static void flags(p2_rooms_t *t)
{
    p2_room_t *r = &t->room;
    unsigned   i, k = 0;
    for (i = 0; i < r->n_line; i++) {
        if (room_member(r, r->line[i]) >= 0 && !in_game_seat(r, r->line[i])) memmove(r->line[k++], r->line[i], HID);
    }
    r->n_line = (uint8_t)k;
    for (i = 0; i < r->n_members; i++) {
        p2_member_t *m = &r->members[i];
        p2_peer_t    p;
        uint8_t      name[P2_ROOM_NAME];
        unsigned     f = m->flags & P2_M_DETACHED, q;
        if (same(m->hid, r->host)) f |= M_HOST;
        if (r->game && !has_game(t, m->hid, r->game) && !list_due(t, m->hid)) f |= M_NO_GAME;
        for (q = 0; q < r->n_requests; q++) {
            if (same(r->requests[q].hid, m->hid)) f |= M_WANTS;
        }
        if (!rooms_client(t, m->hid)) f |= M_OLD;
        if (!is_me(t, m->hid) && !(peer(t, m->hid, &p) && p.state == P2_PEER_LINKED)) f |= M_LOST;
        if ((r->phase == P2_PH_LOADING || r->phase == P2_PH_WAITING) && r->start.stamp && included(&r->start, m->hid))
            f |= ready(t, m->hid) && !silent(t, m->hid) ? M_LOADED : M_LOADING;
        m->flags = (uint8_t)f;
        memcpy(name, m->name, m->name_len);
        m->name_len = name_of(t, m->hid, name, m->name_len, m->name);
    }
}

/* What the list reads of the room we keep whole: after every change to it. */
static void sync_entry(p2_rooms_t *t)
{
    p2_room_entry_t *e = find(t, t->room.rid);
    uint64_t         heard;
    if (!e) return;
    heard = e->heard;
    entry_from(t, e, &t->room, self(t)->hid, heard);
}

/* Rooms._send_room(r, to): to one who asked; the time it is next sent to all stands. */
static void send_room_to(p2_rooms_t *t, uint64_t now, const uint8_t *to)
{
    p2_peer_t p;
    size_t    n;
    if (!t->io) return;
    p2_vers_send(&t->vers, now, &t->room, to, 1);
    if (!peer(t, to, &p) || p.state != P2_PEER_LINKED || !p.sess || p.ver < P2_ROOMS_HELPER_VER) return;
    n = p2_room_pack(&t->room, now, t->io->out, sizeof(t->io->out));
    t->links->send(t->links->ctx, to, P2_D_ROOM, t->io->out, n);
}

/* Rooms._send_room, h:9679. */
static void send_room(p2_rooms_t *t, uint64_t now)
{
    size_t           n;
    const p2_peer_t *p;
    unsigned         k;
    if (!t->io) goto done;              /* no room lent: nothing is sent, the next try at the usual time */
    p2_vers_send(&t->vers, now, t->has_mine ? &t->room : NULL, NULL, 1);  /* first: a guest judges the game by it */
    n = p2_room_pack(&t->room, now, t->io->out, sizeof(t->io->out));
    for (k = 0; (p = t->links->peer_at(t->links->ctx, k)) != NULL; k++) {
        uint8_t hid[HID];
        if (p->state != P2_PEER_LINKED || !p->sess || p->ver < P2_ROOMS_HELPER_VER) continue;
        memcpy(hid, p->hid, HID);
        t->links->send(t->links->ctx, hid, P2_D_ROOM, t->io->out, n);
    }
done:
    t->next_send = now + P2_ROOM_SEND_US;
}

/* Rooms._changed, h:9671. */
static void changed(p2_rooms_t *t, uint64_t now)
{
    flags(t);
    t->room.ver++;
    send_room(t, now);
    sync_entry(t);
}

/* Rooms._say, h:9246: news for everyone in the room, sent with it. */
static void say(p2_rooms_t *t, uint64_t now, const txt_t *x, int me_too)
{
    p2_room_t *r = &t->room;
    size_t     n = kept_len(x);
    r->news_seq = (uint8_t)(r->news_seq % 255 + 1);
    r->news_len = (uint8_t)(n < P2_ROOM_NEWS ? n : P2_ROOM_NEWS);
    memcpy(r->news, x->b, r->news_len);
    if (me_too) tell(t, now, x->b, n);
}

/* ---- a player's disc and the room's (p2_room_vers.h) ---- */

/* RoomVersions.too_far, h:9525: the way between that player and the host in ms, when it is over the room's limit and
 * the player has no seat in the game yet, else 0. Only those two know it. */
static unsigned too_far(const p2_rooms_t *t, const p2_room_t *r, const uint8_t *hid)
{
    const p2_peer_t *p;
    p2_peer_t        q;
    if (!r->ping10 || same(hid, r->host) || (!is_me(t, hid) && !is_me(t, r->host)) || in_game_seat(r, hid)) return 0;
    p = peer(t, is_me(t, hid) ? r->host : hid, &q) ? &q : NULL;
    return p && p->rtt_ms > 10u * r->ping10 && p->rtt_ms < 0xFFFF ? p->rtt_ms : 0;
}
static int gate_in(p2_rooms_t *t, uint64_t now, const p2_room_t *r, const uint8_t *hid)
{
    return too_far(t, r, hid) ? P2_G_PING : p2_vers_gate(&t->vers, now, r, hid);
}
static int gate(p2_rooms_t *t, uint64_t now, const uint8_t *hid) { return gate_in(t, now, &t->room, hid); }

/* The lines of RoomVersions.own_line and .line: \1 the player's (our own line: the host's) name, \2 the game's
 * title, \3 the player's ping, \4 the room's limit; the whole line and one that fits the console's news. */
static const char *const OWN_LINE[P2_G_PING + 1][2] = {
    [0] = { "Your disc is still being checked", NULL },        /* P2_G_WAIT */
    [P2_G_BEHIND] = { "You need to update \2", "You need to update the game" },
    [P2_G_HOST_BEHIND] = { "Waiting for \1 to update \2", "Waiting for \1 to update it" },
    [P2_G_OTHER] = { "\1 has another version of \2", "\1 has another version" },
    [P2_G_BAD] = { "Your disc has changed: make it again", NULL },     /* the page's whole line never fits */
    [P2_G_NO_CARD] = { "Your card did not answer", NULL },
    [P2_G_NO_GAME] = { "You don't have \2", "You don't have this game" },
    [P2_G_CANT] = { "Update your card in the Card Manager", NULL },
    [P2_G_NO_HOST] = { "No answer from \1", NULL },
    [P2_G_OLD_HOST] = { "\1's DreamPi or PC is out of date", "Update \1's DreamPi or PC" },
    [P2_G_PING] = { "Your ping is \3 ms, the limit is \4", NULL },
};
static const char *const DISC_LINE[P2_G_PING + 1][2] = {
    [0] = { "Checking \1's disc", NULL },
    [P2_G_BEHIND] = { "\1 needs to update \2", "\1 needs to update it" },
    [P2_G_HOST_BEHIND] = { "\1 has a newer version of \2", "\1 has a newer version" },
    [P2_G_OTHER] = { "\1 has another version of \2", "\1 has another version" },
    [P2_G_BAD] = { "\1 needs to make \2 again", "\1 needs to make the disc again" },
    [P2_G_NO_CARD] = { "\1's card did not answer", NULL },
    [P2_G_NO_GAME] = { "\1 doesn't have \2", "\1 doesn't have it" },
    [P2_G_CANT] = { "\1 needs to update the card in the Card Manager", "\1 needs to update the card" },
    [P2_G_SILENT] = { "No answer from \1", NULL },
    [P2_G_OLD] = { "\1's DreamPi or PC is out of date", "Update \1's DreamPi or PC" },
    [P2_G_NO_HOST] = { "No answer from \1", NULL },                    /* this and the next: \1 is the host */
    [P2_G_OLD_HOST] = { "\1's DreamPi or PC is out of date", "Update \1's DreamPi or PC" },
    [P2_G_PING] = { "\1: \3 ms, the limit is \4", NULL },
};
static const char *const HOST_LINE[2] = { "Update \2 to play with \1", "Update yours to play with \1" };

typedef struct { const uint8_t *hid; int why; } gated_t;

static void txline(txt_t *x, const char *s, const uint8_t *name, size_t name_len, const p2_room_t *r, unsigned far)
{
    for (; *s; s++) {
        if (*s == 1) tx(x, name, name_len);
        else if (*s == 2 && r->title_len) tx(x, r->title, r->title_len);
        else if (*s == 2) txs(x, "the game");
        else if (*s == 3) txnum(x, far);
        else if (*s == 4) txnum(x, 10u * r->ping10);
        else tx(x, s, 1);
    }
}

/* RoomVersions._fit of one line: into x, what fits of the two, else the second, cut. */
static void txfit(txt_t *x, const char *const two[2], const uint8_t *name, size_t name_len, const p2_room_t *r,
                  unsigned far)
{
    size_t at = x->n;
    txline(x, two[0], name, name_len, r, far);
    if (x->n - at <= P2_ROOM_NEWS || !two[1]) return;
    x->n = at;
    txline(x, two[1], name, name_len, r, far);
    if (x->n - at > P2_ROOM_NEWS) x->n = at + P2_ROOM_NEWS;
}

/* RoomVersions.own_line, the console's: to our player, about itself. */
static void own_line(p2_rooms_t *t, txt_t *x, const p2_room_t *r, int why, const uint8_t *host, size_t host_len)
{
    if (why == P2_G_SILENT) why = t->vers.menu_reports == 1 ? P2_G_NO_CARD : P2_G_CANT;
    if (why == P2_G_NO_STAMP) why = P2_G_BEHIND;
    x->n = 0;
    if (why <= P2_G_PING && OWN_LINE[why < 0 ? 0 : why][0]) txfit(x, OWN_LINE[why < 0 ? 0 : why], host, host_len, r, too_far(t, r, self(t)->hid));
}

static void tell_own(p2_rooms_t *t, uint64_t now, const p2_room_t *r, int why)
{
    uint8_t text[P2_ROOM_NEWS + 8], name[P2_ROOM_NAME];
    txt_t   x;
    int     m = room_member(r, r->host);
    size_t  n = name_of(t, r->host, m < 0 ? NULL : r->members[m].name, m < 0 ? 0 : r->members[m].name_len, name);
    x.b = text;
    x.cap = sizeof(text);
    own_line(t, &x, r, why, name, n);
    tell(t, now, text, kept_len(&x));
}

/* RoomVersions.line, the console's: about these players, to the host (what to do about it) or to everyone. The helper
 * says equal lines once; ours never has two (host_fault_script in gen_rooms.py). */
static void disc_line(p2_rooms_t *t, txt_t *x, const p2_room_t *r, const gated_t *g, unsigned n, int to_host)
{
    unsigned part, i;
    for (part = 0; part < 2; part++) {
        x->n = 0;
        for (i = 0; i < n; i++) {
            uint8_t            name[P2_ROOM_NAME];
            const char *const *s = DISC_LINE[g[i].why < 0 ? 0 : g[i].why == P2_G_NO_STAMP ? P2_G_BEHIND : g[i].why];
            const uint8_t     *who = g[i].why == P2_G_NO_HOST || g[i].why == P2_G_OLD_HOST ? r->host : g[i].hid;
            int                m = room_member(r, who);
            size_t             len = name_of(t, who, m < 0 ? NULL : r->members[m].name,
                                             m < 0 ? 0 : r->members[m].name_len, name);
            if (to_host && g[i].why == P2_G_HOST_BEHIND) s = HOST_LINE;
            else if (to_host && g[i].why == P2_G_NO_HOST)   /* that is our own card's silence, not that member's fault */
                s = OWN_LINE[t->vers.menu_reports == 1 ? P2_G_NO_CARD : P2_G_CANT];
            if (!s[0]) continue;
            if (i) txs(x, "; ");
            if (part) txfit(x, s, name, len, r, too_far(t, r, g[i].hid));
            else txline(x, s[0], name, len, r, too_far(t, r, g[i].hid));
        }
        if (x->n <= P2_ROOM_NEWS) return;
    }
    x->n = 0;
    txnum(x, n);
    txs(x, " players can't play");
}

/* Both lines about these: to the room, and to our player, who hosts it. */
static void say_discs(p2_rooms_t *t, uint64_t now, const gated_t *g, unsigned n)
{
    uint8_t text[P2_ROOM_NEWS + 8];
    txt_t   x;
    x.b = text;
    x.cap = sizeof(text);
    disc_line(t, &x, &t->room, g, n, 0);
    say(t, now, &x, 0);
    disc_line(t, &x, &t->room, g, n, 1);
    tell(t, now, text, kept_len(&x));
}

static void say_silent(p2_rooms_t *t, uint64_t now, const uint8_t (*hids)[HID], unsigned n)
{
    gated_t  g[P2_ROOM_SEATS + P2_ROOM_MEMBERS];
    uint8_t  text[P2_ROOM_NEWS + 8];
    txt_t    x;
    unsigned i;
    for (i = 0; i < n; i++) {
        g[i].hid = hids[i];
        g[i].why = P2_G_SILENT;
    }
    x.b = text;
    x.cap = sizeof(text);
    disc_line(t, &x, &t->room, g, n, 0);
    say(t, now, &x, 1);
}

/* What the host notes of its members' discs is of the room it has now (Room.gated, .benched). */
static void no_gates(p2_rooms_t *t, int benched_too)
{
    unsigned i;
    for (i = 0; i < P2_VERS_PEOPLE; i++) {
        t->vers.man[i].gated = 0;
        if (benched_too) t->vers.man[i].benched = 0;
    }
}

/* Rooms._note_gate: between games, who may not sit for its disc is said; a countdown that loses a player stops:
 * the host decides. 1 when something was said. */
static int note_gate(p2_rooms_t *t, uint64_t now)
{
    p2_room_t *r = &t->room;
    gated_t    g[P2_ROOM_MEMBERS];
    uint8_t    fresh[P2_ROOM_MEMBERS], text[P2_ROOM_NEWS + 8];
    unsigned   i, n = 0, any = 0, stops = 0;
    int        ours = -1;
    txt_t      x;
    if (r->playing) return 0;
    for (i = 0; i < r->n_members; i++) {
        int                  why = gate(t, now, r->members[i].hid);
        const p2_vers_man_t *m;
        if (why <= 0) continue;
        m = p2_vers_man(&t->vers, r->members[i].hid, 0);
        fresh[n] = !m || m->gated != why;
        any |= fresh[n];
        if (fresh[n]) stops |= (unsigned)in_game_seat(r, r->members[i].hid);
        if (is_me(t, r->members[i].hid)) ours = (int)n;
        g[n].hid = r->members[i].hid;
        g[n++].why = why;
    }
    no_gates(t, 0);
    for (i = 0; i < n; i++) p2_vers_man(&t->vers, g[i].hid, 1)->gated = (int8_t)g[i].why;
    if (!any) return 0;
    x.b = text;
    x.cap = sizeof(text);
    if (ours >= 0) {                    /* nobody can sit: only what keeps the host is said (our own words: the tick) */
        if (fresh[ours]) {
            disc_line(t, &x, r, &g[ours], 1, 0);
            say(t, now, &x, 0);
        }
    } else {
        disc_line(t, &x, r, g, n, 1);
        tell(t, now, text, kept_len(&x));
        disc_line(t, &x, r, g, n, 0);
        say(t, now, &x, 0);
    }
    if (stops) r->has_count = 0;
    return 1;
}

/* Rooms._cannot_sit: whom a move of hid to seat would put in a seat of the game that its disc does not allow. */
static int cannot_sit(p2_rooms_t *t, uint64_t now, const uint8_t *hid, int seat, gated_t *who)
{
    p2_room_t *r = &t->room;
    int        u = r->game ? (int)used(r) : 0, old = seat_of(r, hid), i;
    for (i = 0; i < 2; i++) {
        const uint8_t *h = i ? r->seats[seat].hid : hid;
        int            to = i ? old : seat, was = i ? seat : old;
        if (same(h, NOBODY) || to < 0 || to >= u || (was >= 0 && was < u)) continue;
        who->hid = h;
        who->why = gate(t, now, h);
        if (who->why) return 1;
    }
    return 0;
}

static int refuse_seat(p2_rooms_t *t, uint64_t now, const gated_t *who)        /* Rooms._refuse_seat */
{
    if (is_me(t, who->hid)) {
        tell_own(t, now, &t->room, who->why);
    } else {
        uint8_t text[P2_ROOM_NEWS + 8];
        txt_t   x;
        x.b = text;
        x.cap = sizeof(text);
        disc_line(t, &x, &t->room, who, 1, 1);
        tell(t, now, text, kept_len(&x));
        disc_line(t, &x, &t->room, who, 1, 0);
        say(t, now, &x, 0);
    }
    changed(t, now);
    return AEL_E_DISC;
}

/* Rooms._fill, h:9197. */
static void fill(p2_rooms_t *t, uint64_t now)
{
    p2_room_t *r = &t->room;
    unsigned   u = used(r), i, s;
    for (i = 0; i < r->n_members; i++) {
        const uint8_t *h = r->members[i].hid;
        int            plays = -1, out = -1, owner;
        if (seat_of(r, h) >= 0 || (r->members[i].flags & P2_M_DETACHED)) continue;
        for (s = 0; s < r->n_seats; s++) {
            if (seat_taken(r, s)) continue;
            if (s < u && plays < 0) plays = (int)s;
            if (s >= u && out < 0) out = (int)s;
        }
        if (plays < 0 && out < 0) return;
        owner = !r->game || ((has_game(t, h, r->game) || list_due(t, h)) && gate(t, now, h) == 0);
        put_seat(r, (unsigned)(owner ? (plays >= 0 ? plays : out) : (out >= 0 ? out : plays)), h);
    }
}

/* Rooms._add, h:9687. */
static void add_member(p2_rooms_t *t, uint64_t now, const uint8_t *hid, int watch)
{
    p2_room_t   *r = &t->room;
    p2_member_t *m;
    uint8_t      name[P2_ROOM_NAME];
    int          i = room_member(r, hid);
    if (i < 0) {
        if (r->n_members == P2_ROOM_MEMBERS) return;
        i = r->n_members++;
        memset(&r->members[i], 0, sizeof(r->members[i]));
        memcpy(r->members[i].hid, hid, HID);
    }
    m = &r->members[i];
    memcpy(name, m->name, m->name_len);
    m->name_len = name_of(t, hid, name, m->name_len, m->name);
    m->flags = watch ? P2_M_DETACHED : 0;
    m->pads = 1;
    drop_hid(r->invites, &r->n_invites, hid);
    fill(t, now);
}

/* Rooms._move, h:9731: hid into seat (swapping with whoever is there), or to watch (seat -1). */
static void move(p2_rooms_t *t, uint64_t now, const uint8_t *hid, int seat)
{
    p2_room_t *r = &t->room;
    p2_seat_t  there;
    int        old = seat_of(r, hid), m = room_member(r, hid), o;
    p2_vers_man_t *man = p2_vers_man(&t->vers, hid, 0);
    if (man) man->benched = 0;
    if (m < 0) return;
    if (seat < 0) {
        if (old >= 0) memset(&r->seats[old], 0, sizeof(r->seats[old]));
        r->members[m].flags |= P2_M_DETACHED;
        fill(t, now);
        return;
    }
    there = r->seats[seat];
    put_seat(r, (unsigned)seat, hid);
    r->members[m].flags = (uint8_t)(r->members[m].flags & ~P2_M_DETACHED);
    if (old >= 0 && old != seat) {
        r->seats[old] = there;
    } else if (!same(there.hid, NOBODY) && !same(there.hid, hid)) {
        o = room_member(r, there.hid);
        if (o >= 0) r->members[o].flags |= P2_M_DETACHED;
    }
}

/* Rooms._seat_owners, h:9212: members with the game who sit out go into the game's seats that are open or held
 * by a member without it, when there are enough for all of them. The moves: who (a member's place), where. */
static unsigned seat_owners(p2_rooms_t *t, uint64_t now, uint8_t who[P2_ROOM_MEMBERS], uint8_t where[P2_ROOM_MEMBERS])
{
    p2_room_t *r = &t->room;
    uint8_t    out[P2_ROOM_MEMBERS], freeat[P2_ROOM_SEATS];
    unsigned   u, i, n_out = 0, n_free = 0;
    if (!r->game) return 0;
    u = used(r);
    for (i = 0; i < r->n_members; i++) {
        const uint8_t *h = r->members[i].hid;
        int            s = seat_of(r, h);
        if (has_game(t, h, r->game) && !(r->members[i].flags & P2_M_DETACHED) && (s < 0 || (unsigned)s >= u) &&
            gate(t, now, h) == 0)
            out[n_out++] = (uint8_t)i;
    }
    for (i = 0; i < u; i++) {
        if (!seat_taken(r, i) || !has_game(t, r->seats[i].hid, r->game) || gate(t, now, r->seats[i].hid) > 0) freeat[n_free++] = (uint8_t)i;
    }
    if (!n_out || n_out > n_free) return 0;
    for (i = 0; i < n_out; i++) {
        const uint8_t *h = r->members[out[i]].hid;
        p2_seat_t      there = r->seats[freeat[i]];
        int            old = seat_of(r, h), sp, o;
        put_seat(r, freeat[i], h);
        if (old >= 0) {
            r->seats[old] = there;
        } else if (!same(there.hid, NOBODY)) {
            sp = spare_seat(r, u);
            if (sp >= 0) r->seats[sp] = there;
            else if ((o = room_member(r, there.hid)) >= 0) r->members[o].flags |= P2_M_DETACHED;
        }
        who[i] = out[i];
        where[i] = freeat[i];
    }
    return n_out;
}

/* Rooms._no_game, h:10005: who does not have title (small: has no memory for it), in the NEWS_MAX a console gets. */
static void no_game_line(p2_rooms_t *t, txt_t *x, const uint8_t *const *hids, unsigned n, const uint8_t *title,
                         size_t title_len, int small)
{
    uint8_t  buf[P2_ROOM_MEMBERS * (P2_ROOM_NAME + 2) + 24];
    txt_t    line;
    unsigned i;
    line.b = buf;
    line.cap = sizeof(buf);
    line.n = 0;
    for (i = 0; i < n; i++) {
        if (i) txs(&line, ", ");
        txname(t, &line, hids[i]);
    }
    txs(&line, small ? (n == 1 ? " has no memory for " : " have no memory for ") : n == 1 ? " doesn't have " : " don't have ");
    if (line.n + title_len <= P2_ROOM_NEWS) {
        tx(x, buf, line.n);
        tx(x, title, title_len);
    } else if (line.n + 2 <= P2_ROOM_NEWS) {
        tx(x, buf, line.n);
        txs(x, "it");
    } else {
        txnum(x, n);
        txs(x, small ? " players have no memory for it" : " players don't have it");
    }
}

/* Rooms._out_line, h:9095: who is not counted and why, in NEWS_MAX. */
static void out_line(p2_rooms_t *t, txt_t *x, const uint8_t *const *hids, unsigned n, int why)
{
    uint8_t     buf[P2_ROOM_MEMBERS * (P2_ROOM_NAME + 4) + 32];
    const char *s = why == P2_OUT_NONE ? "" : "'s";
    const char *said = why == P2_OUT_NONE ? (n == 1 ? " has no online games" : " have no online games")
                       : why == P2_OUT_CARD ? (n == 1 ? " SD card isn't answering" : " SD cards aren't answering")
                       : " games are not read yet";
    txt_t       line;
    unsigned    i;
    line.b = buf;
    line.cap = sizeof(buf);
    line.n = 0;
    for (i = 0; i < n; i++) {
        if (i) txs(&line, ", ");
        txname(t, &line, hids[i]);
        txs(&line, s);
    }
    txs(&line, said);
    if (line.n <= P2_ROOM_NEWS) {
        tx(x, buf, line.n);
    } else {
        txnum(x, n);
        txs(x, " players");
        tx(x, s, s[0] ? 1 : 0);
        txs(x, said);
    }
}

/* Rooms._who_lacks, h:9104: why each of hids cannot play title, by name, in NEWS_MAX. */
static void who_lacks(p2_rooms_t *t, txt_t *x, const uint8_t *const *hids, unsigned n, const uint8_t *title,
                      size_t title_len, uint32_t game)
{
    const uint8_t *of[P2_ROOM_MEMBERS];
    unsigned       i, k, parts = 0;
    int            why;
    for (why = 0; why <= OUT_SMALL; why++) {
        for (i = k = 0; i < n; i++) {
            int w = out_why(t, hids[i]);
            if ((w ? w : small(t, hids[i], game) ? OUT_SMALL : 0) == why) of[k++] = hids[i];
        }
        if (!k) continue;
        if (parts++) txs(x, "; ");
        if (why && why != OUT_SMALL) out_line(t, x, of, k, why);
        else no_game_line(t, x, of, k, title, title_len, why != 0);
    }
    if (x->n > P2_ROOM_NEWS) {
        x->n = 0;
        txnum(x, n);
        txs(x, " players can't play");
    }
}

/* Rooms.lacking, h:9118: how many of those who count for a pick (hids NULL), or of hids, cannot load game; x: the
 * line that names them. */
static unsigned lacking(p2_rooms_t *t, txt_t *x, uint32_t game, const uint8_t *title, size_t title_len,
                        const uint8_t *const *hids, unsigned n)
{
    const p2_room_t *r = &t->room;
    const uint8_t   *all[P2_ROOM_MEMBERS], *lack[P2_ROOM_MEMBERS], *sure[P2_ROOM_MEMBERS];
    unsigned         i, n_lack = 0, n_sure = 0;
    if (!hids) {                        /* Rooms.counted, h:9010 */
        for (i = n = 0; i < r->n_members; i++) {
            if (!no_games(t, r->members[i].hid)) all[n++] = r->members[i].hid;
        }
        hids = all;
    }
    for (i = 0; i < n; i++) {
        if (!has_game(t, hids[i], game)) lack[n_lack++] = hids[i];
    }
    for (i = 0; i < n_lack; i++) {
        if (!list_due(t, lack[i])) sure[n_sure++] = lack[i];
    }
    if (n_sure) who_lacks(t, x, sure, n_sure, title, title_len, game);
    else who_lacks(t, x, lack, n_lack, title, title_len, game);
    for (i = 0; i < n_lack; i++) {      /* the adapter's own limit is said as what it is */
        if (!is_me(t, lack[i]) || !t->links->own_short || !t->links->own_short(t->links->ctx, game)) continue;
        x->n = 0;
        txs(x, P2_NOMEM_TEXT);
    }
    return n_lack;
}

/* Rooms._sit_out: between games, a member who is not counted, or whose disc is not the room's, leaves the seats the
 * game uses, and is seated again once it may be. 1 when anyone moved. */
static int sit_out(p2_rooms_t *t, uint64_t now)
{
    p2_room_t     *r = &t->room;
    uint8_t        out[P2_ROOM_MEMBERS][HID], moved[P2_ROOM_SEATS][HID], text[P2_ROOM_NEWS + 8];
    uint8_t        who[P2_ROOM_MEMBERS], where[P2_ROOM_MEMBERS];
    int8_t         why[P2_ROOM_MEMBERS];        /* a member's gate; one that is not counted is not looked at: 0 */
    const uint8_t *others[P2_ROOM_SEATS];
    unsigned       u, i, n_out = 0, n_moved = 0, n_others = 0, back = 0;
    if (!r->game || r->playing) return 0;
    u = used(r);
    for (i = 0; i < r->n_members; i++) {
        why[i] = 0;
        if (no_games(t, r->members[i].hid)) memcpy(out[n_out++], r->members[i].hid, HID);
        else why[i] = (int8_t)gate(t, now, r->members[i].hid);
    }
    for (i = 0; i < u; i++) {
        int m = seat_taken(r, i) ? room_member(r, r->seats[i].hid) : -1;
        if (m >= 0 && (why[m] > 0 || in_list((const uint8_t (*)[HID])out, n_out, r->seats[i].hid) >= 0))
            memcpy(moved[n_moved++], r->seats[i].hid, HID);
    }
    for (i = 0; i < n_moved; i++) {
        int s = seat_of(r, moved[i]), sp, m = room_member(r, moved[i]);
        memset(&r->seats[s], 0, sizeof(r->seats[s]));
        sp = spare_seat(r, u);
        if (sp >= 0) {
            put_seat(r, (unsigned)sp, moved[i]);
        } else {
            r->members[m].flags |= P2_M_DETACHED;
            if (why[m] > 0) p2_vers_man(&t->vers, moved[i], 1)->benched = 1;
        }
        if (!is_me(t, moved[i]) && why[m] <= 0) others[n_others++] = moved[i];
    }
    if (n_others) {
        txt_t x;
        x.b = text;
        x.cap = sizeof(text);
        x.n = 0;
        who_lacks(t, &x, others, n_others, r->title, r->title_len, r->game);
        tell(t, now, text, kept_len(&x));
    }
    for (i = 0; i < r->n_members; i++) {        /* one whose disc is not known yet and has no seat: once it is */
        if (why[i] > 0 || (why[i] == P2_G_WAIT && !in_game_seat(r, r->members[i].hid)))
            memcpy(out[n_out++], r->members[i].hid, HID);
    }
    for (i = 0; i < t->n_sat_out; i++) {        /* its card answers now: it sits out until the list is read */
        if (room_member(r, t->sat_out[i]) >= 0 && list_due(t, t->sat_out[i]) &&
            in_list((const uint8_t (*)[HID])out, n_out, t->sat_out[i]) < 0)
            memcpy(out[n_out++], t->sat_out[i], HID);
    }
    for (i = 0; i < t->n_sat_out; i++) {
        p2_vers_man_t *man;
        int            m;
        if (in_list((const uint8_t (*)[HID])out, n_out, t->sat_out[i]) >= 0) continue;
        back = 1;
        man = p2_vers_man(&t->vers, t->sat_out[i], 0);
        if (!man || !man->benched) continue;
        man->benched = 0;               /* it watches only because no seat was left to sit out in */
        m = room_member(r, t->sat_out[i]);
        if (m >= 0) r->members[m].flags = (uint8_t)(r->members[m].flags & ~P2_M_DETACHED);
    }
    memcpy(t->sat_out, out, (size_t)n_out * HID);
    t->n_sat_out = (uint8_t)n_out;
    return ((n_moved || back) && seat_owners(t, now, who, where)) || n_moved;
}

/* Rooms._say_away, h:9470: the room hears who is reconnecting and who is back. 1 when it was told something. */
static void away_line(p2_rooms_t *t, txt_t *x, const uint8_t (*back)[HID], unsigned n_back,
                      const uint8_t (*gone)[HID], unsigned n_gone, int named)
{
    unsigned part, i, parts = 0;
    for (part = 0; part < 2; part++) {
        const uint8_t (*hs)[HID] = part ? gone : back;
        unsigned n = part ? n_gone : n_back;
        if (!n) continue;
        if (parts++) txs(x, ", ");
        if (n == 1) {
            txname(t, x, hs[0]);
            txs(x, " is ");
        } else {
            if (named) {
                for (i = 0; i < n; i++) {
                    if (i) txs(x, i + 1 == n ? " and " : ", ");
                    txname(t, x, hs[i]);
                }
            } else {
                txnum(x, n);
                txs(x, " players");
            }
            txs(x, " are ");
        }
        txs(x, part ? "reconnecting..." : "back");
    }
}

static int say_away(p2_rooms_t *t, uint64_t now)
{
    p2_room_t *r = &t->room;
    uint8_t    away[P2_ROOM_MEMBERS][HID], gone[P2_ROOM_MEMBERS][HID], back[P2_ROOM_MEMBERS][HID];
    uint8_t    text[P2_ROOM_MEMBERS * (P2_ROOM_NAME + 2) + 48];
    unsigned   i, n_away = 0, n_gone = 0, n_back = 0, others = 0;
    txt_t      x;
    for (i = 0; i < r->n_members; i++) {
        const uint8_t *h = r->members[i].hid;
        int            is = reconnecting(t, h), was = in_list((const uint8_t (*)[HID])t->away, t->n_away, h) >= 0;
        if (is) memcpy(away[n_away++], h, HID);
        if (is && !was) memcpy(gone[n_gone++], h, HID);
        if (!is && was) memcpy(back[n_back++], h, HID);
    }
    memcpy(t->away, away, (size_t)n_away * HID);
    t->n_away = (uint8_t)n_away;
    if (!n_gone && !n_back) return 0;
    x.b = text;
    x.cap = sizeof(text);
    x.n = 0;
    away_line(t, &x, (const uint8_t (*)[HID])back, n_back, (const uint8_t (*)[HID])gone, n_gone, 1);
    if (x.n > P2_ROOM_NEWS) {           /* one news slot: every member that changed is in the one line */
        x.n = 0;
        away_line(t, &x, (const uint8_t (*)[HID])back, n_back, (const uint8_t (*)[HID])gone, n_gone, 0);
    }
    for (i = 0; i < n_gone; i++) others |= !is_me(t, gone[i]);
    for (i = 0; i < n_back; i++) others |= !is_me(t, back[i]);
    say(t, now, &x, others != 0);
    return 1;
}

/* Rooms._remove, h:9697. news: what the room is told instead of the usual line (n 0: the usual). */
static void remove_member(p2_rooms_t *t, uint64_t now, const uint8_t *who, const uint8_t *news, size_t news_len)
{
    p2_room_t *r = &t->room;
    uint8_t    hid[HID], text[2 * P2_ROOM_NAME + 32];
    txt_t      x;
    unsigned   i;
    int        m = room_member(r, who), was_host;
    if (m < 0) return;
    memcpy(hid, who, HID);
    x.b = text;
    x.cap = sizeof(text);
    x.n = 0;
    txname(t, &x, hid);
    for (i = (unsigned)m; i + 1 < r->n_members; i++) r->members[i] = r->members[i + 1];
    r->n_members--;
    drop_hid(r->ready, &r->n_ready, hid);
    for (i = 0; i < r->n_seats; i++) {
        if (same(r->seats[i].hid, hid)) memset(&r->seats[i], 0, sizeof(r->seats[i]));
    }
    drop_request(r, hid);
    was_host = same(hid, r->host);
    if (r->start.stamp && (r->phase == P2_PH_LOADING || r->phase == P2_PH_WAITING)) {
        if (was_host) cancel(t, now, 0);        /* the host left */
        else drop(t, (const uint8_t (*)[HID])&hid, 1);
    }
    if (was_host) {
        r->has_count = 0;               /* the host's countdown goes with it: the new host starts again */
        if (r->n_members) {
            uint8_t members[P2_ROOM_MEMBERS][HID];
            int     nh;
            for (i = 0; i < r->n_members; i++) memcpy(members[i], r->members[i].hid, HID);
            nh = next_host(t, (const uint8_t (*)[HID])members, r->n_members, hid, NULL);
            memcpy(r->host, members[nh < 0 ? 0 : nh], HID);
            if (!news_len) {
                txs(&x, " left - ");
                txname(t, &x, r->host);
                txs(&x, " is host now");
            }
        } else {
            r->closed = 1;
        }
    } else if (!news_len) {
        txs(&x, " left the room");
    }
    if (news_len) {
        x.n = 0;
        tx(&x, news, news_len);
    }
    if (!r->closed) say(t, now, &x, !was_host);
    fill(t, now);
    changed(t, now);
    if (r->closed) {
        p2_room_entry_t *e = find(t, r->rid);
        send_room(t, now);
        send_room(t, now);
        if (e) forget(e);
    }
}

/* Rooms._wait, h:9521: hid joins (yes) or leaves the wait line; a member in a game seat cannot wait. */
static int wait_line(p2_rooms_t *t, uint64_t now, const uint8_t *hid, int yes)
{
    p2_room_t *r = &t->room;
    if (yes == (in_list((const uint8_t (*)[HID])r->line, r->n_line, hid) >= 0)) return 0;
    if (yes) {
        if (in_game_seat(r, hid)) return AEL_E_SEAT;
        if (r->n_line < P2_ROOM_MEMBERS) memcpy(r->line[r->n_line++], hid, HID);
    } else {
        drop_hid(r->line, &r->n_line, hid);
    }
    changed(t, now);
    return 0;
}

/* Rooms._mark_ready, h:10696: hid is ready (or not); refused while a start loads or the game plays. */
static int mark_ready(p2_rooms_t *t, uint64_t now, const uint8_t *hid, int yes)
{
    p2_room_t *r = &t->room;
    if (busy(r->phase)) return busy(r->phase);
    if (yes == (in_list((const uint8_t (*)[HID])r->ready, r->n_ready, hid) >= 0)) return 0;
    if (yes) {
        if (r->n_ready < P2_ROOM_MEMBERS) memcpy(r->ready[r->n_ready++], hid, HID);
    } else {
        drop_hid(r->ready, &r->n_ready, hid);
    }
    changed(t, now);
    return 0;
}

static int hosting(const p2_rooms_t *t)         /* Rooms._host_room, h:10303: 0, or why not */
{
    if (!t->has_mine) return AEL_E_NO_ROOM;
    return is_me(t, t->room.host) ? 0 : AEL_E_NOT_HOST;
}


/* ---- our part in a room's start ---- */

/* Rooms._why_me, h:9113: what our own player reads when it is not counted. */
static const char *why_me(const p2_rooms_t *t)
{
    const p2_self_t *me = self(t);
    return me->out_why == 1 ? (me->menu ? "No online games on your card" : "No online games on this console")
           : me->out_why == 2 ? "The SD card isn't answering"
           : me->out_why == 3 ? "Your games are not read yet" : "";
}

static int included(const p2_room_start_t *st, const uint8_t *hid)     /* Rooms._included, h:9314 */
{
    return in_list(st->plays, st->n_plays, hid) >= 0 || in_list(st->watchers, st->n_watchers, hid) >= 0;
}

/* Rooms._unstart: our part in the room's start ends. back: a console already on a listed game's disc returns to the
 * room (one whose own screen is the room stays: it is a rooms client). */
static void unstart(p2_rooms_t *t, int back)
{
    const p2_part_if_t *x = t->part;
    uint32_t            game = t->cur.game, sid = t->cur.sid;
    if (!t->cur.has) return;
    t->cur.has = 0;
    p2_vers_unstart(&t->vers);
    x->discs_end(x->ctx);
    x->ls_release(x->ctx, sid);
    x->end_patch(x->ctx, game);
    if (self(t)->want == game) {
        x->want_done(x->ctx);
        x->ready_changed(x->ctx);
        x->info(x->ctx);
    }
    t->has_mate = 0;
    x->on_unstart(x->ctx, game);
    if (back && p2_vers_listed(game) && !self(t)->rooms_client) x->start_cancelled(x->ctx, game);
}

/* Rooms._end_here, h:10569: the room's game ends on this console. */
static void end_here(p2_rooms_t *t, uint32_t sid, uint8_t kind, uint32_t game, uint32_t stamp)
{
    t->part->end_here(t->part->ctx, sid, kind, game);
    if (t->cur.has && t->cur.stamp == stamp) unstart(t, 0);
}

/* Rooms._leave_old_host: its helper checks nobody's disc. */
static void leave_old_host(p2_rooms_t *t, uint64_t now)
{
    uint8_t name[P2_ROOM_NAME], text[P2_ROOM_NEWS + 8];
    int     m = room_member(&t->room, t->room.host);
    size_t  n = name_of(t, t->room.host, m < 0 ? NULL : t->room.members[m].name, m < 0 ? 0 : t->room.members[m].name_len, name);
    txt_t   x;
    x.b = text;
    x.cap = sizeof(text);
    own_line(t, &x, &t->room, P2_G_OLD_HOST, name, n);
    leave(t, now);
    tell(t, now, text, kept_len(&x));
}

/* Rooms._maybe_start, h:10024: a start of r that we have not acted on yet. */
static void maybe_start(p2_rooms_t *t, uint64_t now, const p2_room_t *r)
{
    p2_rooms_start_t      *e = start_of(t, r->rid);
    const p2_part_if_t    *x = t->part;
    const p2_room_start_t *st = &r->start;
    uint8_t                me[HID];
    unsigned               i;
    if (!e || !st->stamp || (r->phase != P2_PH_LOADING && r->phase != P2_PH_WAITING) || e->done == st->stamp) return;
    memcpy(me, self(t)->hid, HID);
    if (included(st, me) && !same(r->host, me)) {
        int old = p2_vers_host_old(&t->vers, now, r->host, r->game);
        if (old > 0) {
            leave_old_host(t, now);
            return;
        }
        if (old < 0) return;            /* nothing loads yet: its next D_ROOM is looked at again */
    }
    e->done = st->stamp;
    if (!included(st, me)) {
        const char *why = why_me(t);
        x->end_wait(x->ctx, me);
        if (room_member(r, me) < 0) return;
        if (why[0]) {
            tell(t, now, (const uint8_t *)why, strlen(why));
        } else if (!has_game(t, me, st->game)) {
            uint8_t line[16 + P2_ROOM_TITLE];
            size_t  at = add(line, 0, sizeof(line), "You don't have ", 15);
            at = r->title_len ? add(line, at, sizeof(line), r->title, r->title_len) : add(line, at, sizeof(line), "the game", 8);
            tell(t, now, line, at);
        }
        return;
    }
    if (t->cur.has) unstart(t, 0);         /* a new start */
    x->want(x->ctx, st->game, now);
    p2_vers_starting(&t->vers, st->game, t->has_mine && is_me(t, t->room.host));
    t->cur.has = 1;
    t->cur.rid = r->rid;
    t->cur.stamp = st->stamp;
    t->cur.game = st->game;
    t->cur.sid = st->sid;
    t->cur.ended = r->ended;
    t->cur.has_expires = r->has_expires;
    t->cur.expires = r->expires;
    if (st->kind == P2_K_RELAY) {
        t->has_mate = 0;
        for (i = 0; i < st->n_plays && !t->has_mate; i++) {
            if (same(st->plays[i], NOBODY) || same(st->plays[i], me)) continue;
            memcpy(t->mate, st->plays[i], HID);
            t->has_mate = 1;
        }
    } else {
        x->ls_configure(x->ctx, r->rid, st, r->dmode, now);
    }
    x->discs_begin(x->ctx, r->rid, r->title, r->title_len, st);
    x->ready_changed(x->ctx);
    x->info(x->ctx);
    x->on_start(x->ctx, st->game);
}

/* ---- the host's side of a start ---- */

/* Rooms._can_play: linked, and its console not reconnecting: a start includes it. */
static int can_play(const p2_rooms_t *t, const uint8_t *hid) { return linked(t, hid) && !reconnecting(t, hid); }

/* Rooms._ready: that console is in the start's game's switchboard, or already in the session. */
static int ready(const p2_rooms_t *t, const uint8_t *hid)
{
    const p2_room_start_t *st = &t->room.start;
    const p2_self_t       *me = self(t);
    p2_peer_t              p;
    if (is_me(t, hid)) {
        if (me->ls_sid && me->ls_sid == st->sid) return 1;
        return me->present && me->where == P2_W_SWITCHBOARD && me->game == st->game;
    }
    if (!peer(t, hid, &p) || p.state != P2_PEER_LINKED || !p.sess || p.game != st->game) return 0;
    /* playing counts only when it went in after this start: else it is still in the last game */
    return p.where == P2_W_SWITCHBOARD || (p.where == P2_W_PLAYING && p.play_t && p.play_t >= t->start_t);
}

/* Rooms._silent: on the disc of a listed game, or in the game, and that disc has not said which it is. */
static int silent(p2_rooms_t *t, const uint8_t *hid)
{
    uint32_t  game = t->room.start.game;
    p2_sums_t s;
    return p2_vers_listed(game) && ready(t, hid) && !p2_vers_sent(&t->vers, hid, game, &s);
}

/* Rooms.missing: those of the start not ready or silent; their ids when out is given. */
static unsigned missing(p2_rooms_t *t, const uint8_t *out[P2_ROOM_SEATS + P2_ROOM_MEMBERS])
{
    const p2_room_start_t *st = &t->room.start;
    unsigned               i, n = 0;
    if (!st->stamp) return 0;
    for (i = 0; i < st->n_plays; i++) {
        if (!same(st->plays[i], NOBODY) && (!ready(t, st->plays[i]) || silent(t, st->plays[i]))) {
            if (out) out[n] = st->plays[i];
            n++;
        }
    }
    for (i = 0; i < st->n_watchers; i++) {
        if (!ready(t, st->watchers[i]) || silent(t, st->watchers[i])) {
            if (out) out[n] = st->watchers[i];
            n++;
        }
    }
    return n;
}

/* Rooms._still_loading: that console's helper says it is loading a disc. */
static int still_loading(const p2_rooms_t *t, const uint8_t *hid)
{
    p2_peer_t p;
    if (is_me(t, hid)) return self(t)->loading;
    return peer(t, hid, &p) && p.state == P2_PEER_LINKED && (p.lflags & P2_L_LOADING);
}

/* Rooms._hung_up: that console cannot be on its way. */
static int hung_up(const p2_rooms_t *t, const uint8_t *hid)
{
    p2_peer_t p;
    if (still_loading(t, hid)) return 0;
    if (is_me(t, hid)) {                /* Links._where_out() == W_AWAY */
        const p2_self_t *me = self(t);
        return me->where == P2_W_AWAY || (me->lobby_on && me->where == P2_W_SWITCHBOARD && !me->present);
    }
    return !peer(t, hid, &p) || p.state != P2_PEER_LINKED || p.where == P2_W_AWAY || reconnecting(t, hid);
}

/* Rooms._live: the room's game runs: its lockstep host's console is in the session; a relay game: either seat
 * plays it. */
static int live(const p2_rooms_t *t)
{
    const p2_room_start_t *st = &t->room.start;
    const p2_self_t       *me = self(t);
    p2_peer_t              p;
    unsigned               i;
    if (st->kind != P2_K_LOCKSTEP) {
        for (i = 0; i < st->n_plays; i++) {
            const uint8_t *h = st->plays[i];
            if (same(h, NOBODY)) continue;
            if (is_me(t, h)) {
                if (me->patch_active && me->patch_game == st->game) return 1;
            } else if (peer(t, h, &p) && p.state == P2_PEER_LINKED && p.where == P2_W_PLAYING && p.game == st->game) {
                return 1;
            }
        }
        return 0;
    }
    if (is_me(t, st->lshost)) return me->ls_sid && me->ls_sid == st->sid && me->ls_active;
    return peer(t, st->lshost, &p) && p.state == P2_PEER_LINKED && p.where == P2_W_PLAYING && p.game == st->game;
}

/* Rooms._still_playing: a relay game's consoles are still in it. */
static int still_playing(const p2_rooms_t *t)
{
    const p2_room_start_t *st = &t->room.start;
    unsigned               i;
    for (i = 0; i < (unsigned)st->n_plays + st->n_watchers; i++) {
        const uint8_t *h = i < st->n_plays ? st->plays[i] : st->watchers[i - st->n_plays];
        p2_peer_t      p;
        unsigned       where, loading;
        uint32_t       game;
        if (same(h, NOBODY)) continue;
        if (is_me(t, h)) {
            where = self(t)->where;
            game = self(t)->game;
            loading = self(t)->loading;
        } else {
            if (!peer(t, h, &p) || p.state != P2_PEER_LINKED) continue;
            where = p.where;
            game = p.game;
            loading = p.lflags & P2_L_LOADING;
        }
        /* a game disc's switchboard that is the lobby panel is back in the lobby, not in the game */
        if (where == P2_W_PLAYING || loading || (where == P2_W_SWITCHBOARD && game == st->game && !rooms_client(t, h)))
            return 1;
    }
    return 0;
}

/* Rooms._rotate: a game over with someone waiting: its players go to the back of the line in seat order, then the
 * game's free seats, lowest first, go to whoever has waited longest (and has the game). */
static void rotate(p2_rooms_t *t, uint64_t now)
{
    p2_room_t *r = &t->room;
    unsigned   i, k, n_used = used(r);
    for (i = 0; i < n_used; i++) {
        uint8_t h[HID];
        int     m;
        if (same(r->seats[i].hid, NOBODY)) continue;
        memcpy(h, r->seats[i].hid, HID);
        memset(&r->seats[i], 0, sizeof(r->seats[i]));
        m = room_member(r, h);
        if (m >= 0) r->members[m].flags |= P2_M_DETACHED;
        if (in_list((const uint8_t (*)[HID])r->line, r->n_line, h) < 0) memcpy(r->line[r->n_line++], h, HID);
    }
    for (i = 0; i < n_used; i++) {
        uint8_t h[HID];
        for (k = 0; k < r->n_line; k++) {
            if (room_member(r, r->line[k]) >= 0 && (!r->game || (has_game(t, r->line[k], r->game) && gate(t, now, r->line[k]) == 0)))
                break;
        }
        if (k == r->n_line) break;
        if (!same(r->seats[i].hid, NOBODY)) continue;
        memcpy(h, r->line[k], HID);
        memmove(r->line[k], r->line[k + 1], (size_t)(r->n_line - k - 1) * HID);
        r->n_line--;
        move(t, now, h, (int)i);
    }
    fill(t, now);
}

static void set_phase(p2_rooms_t *t, uint64_t now, uint8_t phase)        /* Rooms._set_phase */
{
    p2_room_t *r = &t->room;
    int        over = r->phase == P2_PH_PLAYING && phase == P2_PH_IDLE;
    r->phase = phase;
    r->playing = phase != P2_PH_IDLE;
    if (phase == P2_PH_IDLE) r->has_deadline = r->has_expires = 0;
    if (over && r->n_line) rotate(t, now);
}

static void say_s(p2_rooms_t *t, uint64_t now, const char *s, int me_too)
{
    uint8_t text[P2_ROOM_NEWS + 16];
    txt_t   x;
    x.b = text;
    x.cap = sizeof(text);
    x.n = 0;
    txs(&x, s);
    say(t, now, &x, me_too);
}

/* Rooms._save_time: the question waits for the shared save too, once a start, and the room hears why past
 * START_LOAD_S. A room's host that is not the lockstep host is in no session: the size never reaches it. */
static void save_time(p2_rooms_t *t, uint64_t now, int any_silent)
{
    p2_room_t             *r = &t->room;
    const p2_room_start_t *st = &r->start;
    const p2_self_t       *me = self(t);
    ael_room_t             shown;
    if (st->kind != P2_K_LOCKSTEP || !is_me(t, st->lshost) || me->game != st->game) return;
    if (me->save_total && !t->save_timed) {
        t->save_timed = 1;
        r->deadline += (uint64_t)me->save_total * (2000000u / P2_START_SAVE_BPS);
        changed(t, now);
    }
    if (t->ask_t > now || now >= r->deadline || t->save_said) return;
    if (any_silent || (!me->save_due && !(me->ls_sid && me->ls_sid == st->sid))) return;    /* a disc's line wins */
    news_now(t, now, &shown);
    if (shown.news_seq) return;         /* a disc's line wins */
    t->save_said = 1;
    {
        uint8_t text[20 + P2_ROOM_NAME];
        txt_t   x;
        x.b = text;
        x.cap = sizeof(text);
        x.n = 0;
        txs(&x, "Sending ");
        txname(t, &x, me->hid);
        txs(&x, "'s save");
        say(t, now, &x, 1);
    }
    changed(t, now);
}

/* Rooms._drop: they leave the start that is loading; their helpers take their consoles back to the room. hids: not
 * of the start itself, which changes. */
static void drop(p2_rooms_t *t, const uint8_t (*hids)[HID], unsigned n)
{
    p2_room_start_t *st = &t->room.start;
    unsigned         i, k = 0;
    for (i = 0; i < st->n_plays; i++) {
        if (in_list(hids, n, st->plays[i]) >= 0) memset(st->plays[i], 0, HID);
    }
    for (i = 0; i < st->n_watchers; i++) {
        if (in_list(hids, n, st->watchers[i]) < 0) memmove(st->watchers[k++], st->watchers[i], HID);
    }
    st->n_watchers = (uint8_t)k;
    t->part->ls_sync(t->part->ctx, st);
    if (in_list(hids, n, self(t)->hid) >= 0) unstart(t, 1);    /* our disc is not the others' */
}

/* Rooms._check_discs: a listed game's discs loading: what each console's disc sent, against its report and the
 * others'. A player's that differs ends the start, a watcher's leaves it. 1 when either happened. */
static int check_discs(p2_rooms_t *t, uint64_t now)
{
    p2_room_t       *r = &t->room;
    p2_room_start_t *st = &r->start;
    uint8_t          odd[P2_ROOM_SEATS + P2_ROOM_MEMBERS][HID];
    p2_sums_t        first = { 0, 0 };
    unsigned         i, part, n_odd = 0, have = 0, watch_only = 1, n = (unsigned)st->n_plays + st->n_watchers;
    gated_t          g[P2_ROOM_SEATS + P2_ROOM_MEMBERS];
    if (!p2_vers_listed(st->game)) return 0;
    for (part = 0; part < 4; part++) {  /* the room's host and the lockstep host first, then the others; twice: whose is
                                         * odd, and, when any is, what every disc was */
        for (i = 0; i < n && (part < 2 || n_odd); i++) {
            const uint8_t *h = i < st->n_plays ? st->plays[i] : st->watchers[i - st->n_plays];
            p2_sums_t      s;
            p2_vers_man_t *m;
            int            other;
            if (same(h, NOBODY) || (same(h, r->host) || same(h, st->lshost)) != !(part & 1)) continue;
            if (!ready(t, h) || !p2_vers_sent(&t->vers, h, st->game, &s)) continue;
            m = p2_vers_man(&t->vers, h, part > 1);
            other = m && m->claim.files && (m->claim.files != s.files || m->claim.whole != s.whole);
            if (part > 1) {
                if (other) {
                    m->wrong_game = st->game;
                    m->wrong = m->claim;
                }
                m->loaded_game = st->game;
                m->loaded = s;
                continue;
            }
            if (!have) first = s;
            have = 1;
            if (!other && s.files == first.files && s.whole == first.whole) continue;
            if (i < st->n_plays || same(h, st->lshost)) watch_only = 0;
            memcpy(odd[n_odd++], h, HID);
        }
    }
    if (!n_odd) return 0;
    if (watch_only || (self(t)->ls_sid && self(t)->ls_sid == st->sid)) {
        drop(t, (const uint8_t (*)[HID])odd, n_odd);
    } else {
        cancel(t, now, 0);              /* the discs are not the same */
        if (note_gate(t, now)) return 1;
    }
    for (i = 0; i < n_odd; i++) {       /* Rooms._say_gates: why these are not in the start */
        g[i].hid = odd[i];
        g[i].why = gate(t, now, odd[i]);
        if (!g[i].why) g[i].why = P2_G_OTHER;
    }
    say_discs(t, now, g, n_odd);
    return 1;
}

/* Rooms._mute: those of the silent the host is asked about: on the disc PICK_WAIT_S, or the question is due anyway.
 * Into out; how many. */
static unsigned mute_of(p2_rooms_t *t, uint64_t now, const uint8_t *const *miss, unsigned n, uint8_t (*out)[HID])
{
    const p2_room_t *r = &t->room;
    uint32_t         ms = (uint32_t)(now / 1000);
    unsigned         i, k, n_out = 0;
    for (i = 0; i < P2_VERS_PEOPLE; i++) {      /* who is silent no more starts anew */
        p2_vers_man_t *m = &t->vers.man[i];
        for (k = 0; k < n && !same(miss[k], m->hid); k++) {}
        if (m->silent && (k == n || !silent(t, m->hid))) m->silent = 0;
    }
    for (i = 0; i < n; i++) {
        p2_vers_man_t *m;
        if (!silent(t, miss[i])) continue;
        m = p2_vers_man(&t->vers, miss[i], 1);
        if (!m->silent) {
            m->silent = 1;
            m->silent_ms = ms;
        }
        if (now >= r->deadline || (now >= t->ask_t && ms - m->silent_ms >= P2_VERS_WAIT_MS)) memcpy(out[n_out++], miss[i], HID);
    }
    return n_out;
}

/* Rooms._step: the start's phase from where its consoles are. */
static void step(p2_rooms_t *t, uint64_t now)
{
    p2_room_t             *r = &t->room;
    const p2_room_start_t *st = &r->start;
    const uint8_t         *miss[P2_ROOM_SEATS + P2_ROOM_MEMBERS];
    unsigned               i, n;
    if (r->phase == P2_PH_LOADING || r->phase == P2_PH_WAITING) {
        int      asks, any = 0;
        uint8_t  mute[P2_ROOM_SEATS + P2_ROOM_MEMBERS][HID], out[P2_ROOM_MEMBERS][HID];
        unsigned n_mute = 0, n_out = 0;
        if (live(t)) {
            set_phase(t, now, P2_PH_PLAYING);
            return;
        }
        if (r->has_expires && now >= r->expires) {
            say_s(t, now, "The start was cancelled: not everyone loaded", 1);
            cancel(t, now, 0);
            return;
        }
        if (check_discs(t, now)) {
            changed(t, now);
            return;
        }
        asks = r->phase == P2_PH_LOADING && !st->go && r->has_deadline;
        n = missing(t, miss);
        if (asks) {
            for (i = 0; i < n && !any; i++) any = silent(t, miss[i]);
            save_time(t, now, any);
            n_mute = mute_of(t, now, miss, n, mute);
            for (i = 0; i < n_mute; i++) {
                if (in_list((const uint8_t (*)[HID])st->watchers, st->n_watchers, mute[i]) >= 0 && !same(mute[i], st->lshost))
                    memcpy(out[n_out++], mute[i], HID);
            }
            if (n_out) {                /* watchers whose disc did not say which it is are left out */
                drop(t, (const uint8_t (*)[HID])out, n_out);
                say_silent(t, now, (const uint8_t (*)[HID])out, n_out);
                changed(t, now);
                return;
            }
        }
        any = n_mute != 0;
        for (i = 0; i < n && !any; i++) any = hung_up(t, miss[i]);
        if (asks && n && (now >= r->deadline || (now >= t->ask_t && any))) {
            uint8_t text[P2_ROOM_MEMBERS * 20 + 32];
            txt_t   x;
            x.b = text;
            x.cap = sizeof(text);
            x.n = 0;
            for (i = 0; i < n; i++) {
                if (!still_loading(t, miss[i])) continue;
                if (x.n) txs(&x, ", ");
                txname(t, &x, miss[i]);
            }
            if (n_mute) {
                say_silent(t, now, (const uint8_t (*)[HID])mute, n_mute);
            } else if (x.n) {
                txs(&x, " still loading - seat held");
                say(t, now, &x, 1);
            }
            set_phase(t, now, P2_PH_WAITING);
        }
    } else if (r->phase == P2_PH_PLAYING) {
        if (st->kind == P2_K_LOCKSTEP ? live(t) : still_playing(t)) {
            t->has_over = 0;
            return;
        }
        if (!t->has_over) {
            t->has_over = 1;
            t->over_since = now;
        }
        if (now - t->over_since >= P2_ROOM_OVER_US || is_me(t, st->lshost)) {
            set_phase(t, now, P2_PH_IDLE);
            say_s(t, now, "The game is over - back to the room", 1);
            if (t->cur.has && t->cur.rid == r->rid) unstart(t, 0);
        }
    }
}

/* Rooms._cancel. */
static void cancel(p2_rooms_t *t, uint64_t now, int send)
{
    p2_room_t *r = &t->room;
    r->phase = P2_PH_IDLE;
    r->playing = 0;
    r->has_deadline = r->has_expires = r->has_count = 0;
    r->start.go = 0;
    if (send) changed(t, now);
    if (t->cur.has && t->cur.rid == r->rid) unstart(t, 1);
}

static void say_cancelled(p2_rooms_t *t, uint64_t now)     /* Rooms._say_cancelled */
{
    uint8_t text[12 + 24];
    txt_t   x;
    x.b = text;
    x.cap = sizeof(text);
    x.n = 0;
    txname(t, &x, self(t)->hid);
    txs(&x, " cancelled the start");
    say(t, now, &x, 0);
    tell(t, now, (const uint8_t *)"Start cancelled", 15);      /* else our own "Starting in" stands */
}

static void ended_line(p2_rooms_t *t, uint64_t now)
{
    uint8_t text[40 + 12];
    txt_t   x;
    x.b = text;
    x.cap = sizeof(text);
    x.n = 0;
    txname(t, &x, self(t)->hid);
    txs(&x, " ended the game - back to the room");
    say(t, now, &x, 0);
}

static int stop_count(p2_rooms_t *t, uint64_t now)         /* Rooms._stop_count */
{
    t->room.has_count = 0;
    say_cancelled(t, now);
    changed(t, now);
    return 0;
}

/* Rooms._start_lacking: lacking() of those a start of the room's game puts on its pads; a list still on its way
 * waits for the countdown's end (which comes only when none is: the helper's "count and" changes nothing). */
static unsigned start_lacking(p2_rooms_t *t, txt_t *x)
{
    p2_room_t     *r = &t->room;
    const uint8_t *hids[P2_ROOM_MEMBERS];
    unsigned       i, n, n_used = used(r);
    for (i = n = 0; i < n_used; i++) {
        const uint8_t *h = r->seats[i].hid;
        if (!same(h, NOBODY) && can_play(t, h) && !no_games(t, h) && !list_due(t, h)) hids[n++] = h;
    }
    x->n = 0;
    return lacking(t, x, r->game, r->title_len ? r->title : (const uint8_t *)"the game", r->title_len ? r->title_len : 8,
                   hids, n);
}

/* Rooms._unchecked: the players in a seat of the game whose disc is not known yet; it ends (p2_vers_gate). */
static unsigned unchecked(p2_rooms_t *t, uint64_t now, gated_t out[P2_ROOM_SEATS])
{
    const p2_room_t *r = &t->room;
    unsigned         i, n = 0, n_used = used(r);
    for (i = 0; i < n_used; i++) {
        const uint8_t *h = r->seats[i].hid;
        if (same(h, NOBODY) || !can_play(t, h) || gate(t, now, h) != P2_G_WAIT) continue;
        if (out) {
            out[n].hid = h;
            out[n].why = P2_G_WAIT;
        }
        n++;
    }
    return n;
}

/* A Per player start (h:11441-11457): refused with a helper too old for it among these, or with two that are not linked
 * to each other and whose pads the game's host cannot pass on (Rooms._apart). 0, or the code; the room is told. */
static int pp_refused(p2_rooms_t *t, uint64_t now, const uint8_t *const *all, unsigned n, const uint8_t *host)
{
    const uint8_t *one = NULL, *two = NULL;
    uint8_t        text[P2_ROOM_NEWS + 8];
    p2_peer_t      p, q;
    unsigned       i, j, err;
    int            passes = is_me(t, host) || (peer(t, host, &q) && (q.xflags & P2_X_VIA));
    txt_t          x;
    for (i = 0; i < n && !one; i++) if (peer(t, all[i], &p) && p.ver < P2_PER_PLAYER_VERSION) one = all[i];
    err = one ? AEL_E_OLD_HELPER : AEL_E_NOT_LINKED;
    for (i = 0; i < n && !one; i++) {
        int far;                        /* its pads go by its own links alone */
        if (is_me(t, all[i]) || !peer(t, all[i], &p)) continue;
        far = !passes || !(p.xflags & P2_X_VIA) || same(all[i], host);
        for (j = i + 1; j < n && !one; j++) {
            if (t->links->names(t->links->ctx, all[i], all[j]) || !peer(t, all[j], &q) ||
                t->links->names(t->links->ctx, all[j], all[i])) continue;
            if (!far && (q.xflags & P2_X_VIA) && !same(all[j], host)) continue;
            one = all[i];
            two = all[j];
        }
    }
    if (!one) return 0;
    x.b = text;
    x.cap = sizeof(text);
    x.n = 0;
    if (!two) txs(&x, "Update ");
    txname(t, &x, one);
    if (two) {
        txs(&x, " and ");
        txname(t, &x, two);
        txs(&x, " not linked");
    } else {
        txs(&x, "'s DreamPi or PC");
    }
    say(t, now, &x, 1);
    changed(t, now);
    return (int)err;
}

/* Rooms._start. count: a countdown comes first. *arg: how many play, or how many lack the game. */
static int start_now(p2_rooms_t *t, uint64_t now, int count, uint8_t *arg)
{
    p2_room_t       *r = &t->room;
    p2_room_start_t *st = &r->start;
    p2_room_game_t   g;
    const uint8_t   *hids[P2_ROOM_MEMBERS];
    gated_t          gates[P2_ROOM_MEMBERS + 1];
    uint8_t          plays[P2_ROOM_SEATS][HID], text[P2_ROOM_MEMBERS * 20 + 24], me[HID];
    unsigned         i, k, n, n_plays, players = 0, n_used, n_gates = 0;
    int              in_it;
    txt_t            x;
    *arg = 0;
    if (!r->game) return AEL_E_NO_GAME;
    if (r->phase == P2_PH_LOADING || r->phase == P2_PH_WAITING) {      /* pressed again: the start stands */
        for (i = 0; i < st->n_plays; i++) *arg = (uint8_t)(*arg + !same(st->plays[i], NOBODY));
        return 0;
    }
    if (r->playing) return AEL_E_PLAYING;
    if (sit_out(t, now)) changed(t, now);
    p2_room_game(r->title, r->title_len, r->game, &g);
    n_used = used(r);
    x.b = text;
    x.cap = sizeof(text);
    n = start_lacking(t, &x);
    if (n) {
        r->has_count = 0;
        say(t, now, &x, 0);
        tell(t, now, text, kept_len(&x));
        changed(t, now);
        *arg = (uint8_t)n;
        return AEL_E_NOT_IN_GAME;
    }
    n_plays = n_used;
    for (i = 0; i < n_used; i++) {
        const uint8_t *h = r->seats[i].hid;
        if (!same(h, NOBODY) && can_play(t, h)) {
            memcpy(plays[i], h, HID);
            players++;
        } else {
            memset(plays[i], 0, HID);
        }
    }
    /* the pads past the last seated player are not plugged in */
    while (g.kind == P2_K_LOCKSTEP && n_plays > 1 && same(plays[n_plays - 1], NOBODY)) n_plays--;
    memcpy(me, self(t)->hid, HID);
    /* every other member with the game runs it too, so the host can seat it while it plays */
    for (i = k = 0; i < r->n_members && g.kind == P2_K_LOCKSTEP; i++) {
        const uint8_t *h = r->members[i].hid;
        if (in_list((const uint8_t (*)[HID])plays, n_plays, h) < 0 && can_play(t, h) && has_game(t, h, r->game) &&
            gate(t, now, h) == 0)
            hids[k++] = h;
    }
    /* a host alone waits for someone (a relay game has no watchers: its two seats) */
    if (!players || players + k < 2) return AEL_E_NOBODY;
    in_it = in_list((const uint8_t (*)[HID])plays, n_plays, me) >= 0;
    for (i = 0; i < k && !in_it; i++) in_it = same(hids[i], me);
    if (g.kind == P2_K_LOCKSTEP && r->dmode == P2_DM_PER_PLAYER) {
        const uint8_t *all[P2_ROOM_SEATS + P2_ROOM_MEMBERS];
        int            err;
        for (i = n = 0; i < n_plays; i++) if (!same(plays[i], NOBODY)) all[n++] = plays[i];
        for (i = 0; i < k; i++) all[n++] = hids[i];
        if ((err = pp_refused(t, now, all, n, in_it ? me : all[0])) != 0) return err;
    }
    if (unchecked(t, now, NULL) || count) {
        r->has_count = 1;
        r->count_end = now + P2_START_COUNT_US;
        t->count_n = (uint8_t)players;
        t->count_late = 0;
        x.n = 0;
        txs(&x, "Starting in 5 s");     /* a disc that shows no idle seconds reads this */
        say(t, now, &x, 1);
        changed(t, now);
        *arg = (uint8_t)players;
        return 0;
    }
    r->has_count = 0;
    {
        uint32_t stamp = st->stamp + 1;
        uint8_t  watchers[P2_ROOM_MEMBERS][HID];
        for (i = 0; i < k; i++) memcpy(watchers[i], hids[i], HID);     /* hids point into the room: copied first */
        memset(st, 0, sizeof(*st));
        st->stamp = stamp;
        st->sid = t->links->rand32(t->links->ctx) | 1;
        st->game = r->game;
        st->kind = g.kind;
        st->delay = g.delay;
        st->pad = g.pad;
        st->n_plays = (uint8_t)n_plays;
        memcpy(st->plays, plays, n_plays * HID);
        st->n_watchers = (uint8_t)k;
        memcpy(st->watchers, watchers, k * HID);
        if (in_it) {
            memcpy(st->lshost, me, HID);
        } else {
            for (i = 0; i < n_plays; i++) {
                if (!same(plays[i], NOBODY)) break;
            }
            memcpy(st->lshost, plays[i], HID);
        }
    }
    p2_vers_begin(&t->vers, st);
    for (i = 0; i < P2_VERS_PEOPLE; i++) t->vers.man[i].silent = 0;
    t->ask_t = now + P2_START_LOAD_US;
    t->start_t = now;
    t->has_over = t->save_timed = t->save_said = 0;
    r->phase = P2_PH_LOADING;
    r->playing = 1;
    r->n_ready = 0;                     /* said for this game: the next one is asked afresh */
    r->has_deadline = r->has_expires = 1;
    r->deadline = now + P2_START_LOAD_US;
    r->expires = now + P2_START_EXPIRE_US;
    for (i = n = 0; i < r->n_members; i++) {        /* those left out for lack of the game are named */
        const uint8_t *h = r->members[i].hid;
        if (included(st, h)) continue;
        if (!has_game(t, h, r->game)) {
            hids[n++] = h;
        } else if ((gates[n_gates].why = gate(t, now, h)) > 0) {
            gates[n_gates++].hid = h;
        }
    }
    no_gates(t, 0);
    for (i = 0; i < n_gates; i++) p2_vers_man(&t->vers, gates[i].hid, 1)->gated = (int8_t)gates[i].why;
    if (!n && n_gates) {                /* one line either way: the host's */
        x.n = 0;
        disc_line(t, &x, r, gates, n_gates, 1);
        say(t, now, &x, 0);
        tell(t, now, text, kept_len(&x));
    } else if (n) {
        x.n = 0;
        who_lacks(t, &x, hids, n, r->title_len ? r->title : (const uint8_t *)"the game", r->title_len ? r->title_len : 8, r->game);
        say(t, now, &x, 0);
        tell(t, now, text, kept_len(&x));
    }
    changed(t, now);
    maybe_start(t, now, r);
    *arg = (uint8_t)players;
    return 0;
}

/* Rooms.start: the countdown first; pressed again, it stands. */
static int start(p2_rooms_t *t, uint64_t now, uint8_t *arg)
{
    int err = hosting(t);
    if (err) return err;
    if (t->room.has_count) {
        *arg = t->count_n;
        return 0;
    }
    return start_now(t, now, 1, arg);
}

/* Rooms.decide: while the start waits for consoles that did not load. */
static int decide(p2_rooms_t *t, uint64_t now, uint8_t what, uint8_t *arg)
{
    p2_room_t *r = &t->room;
    int        err = hosting(t);
    if (err) return err;
    *arg = 0;
    if (r->has_count && what == P2_DEC_CANCEL) return stop_count(t, now);
    if ((r->phase != P2_PH_LOADING && r->phase != P2_PH_WAITING) || !r->start.stamp) return 0;
    *arg = (uint8_t)missing(t, NULL);
    if (what == P2_DEC_CANCEL) {
        say_cancelled(t, now);
        cancel(t, now, 1);
    } else if (what == P2_DEC_GO) {
        const uint8_t *miss[P2_ROOM_SEATS + P2_ROOM_MEMBERS];
        uint8_t        mute[P2_ROOM_SEATS + P2_ROOM_MEMBERS][HID];
        unsigned       i, n = missing(t, miss), n_mute = 0;
        for (i = 0; i < n; i++) {
            if (silent(t, miss[i])) memcpy(mute[n_mute++], miss[i], HID);
        }
        if (in_list((const uint8_t (*)[HID])mute, n_mute, r->start.lshost) >= 0) {
            say_silent(t, now, (const uint8_t (*)[HID])&r->start.lshost, 1);
            cancel(t, now, 1);
            return 0;
        }
        if (n_mute) {
            drop(t, (const uint8_t (*)[HID])mute, n_mute);
            say_silent(t, now, (const uint8_t (*)[HID])mute, n_mute);
        }
        r->start.go = 1;
        r->phase = P2_PH_LOADING;
        t->part->ls_sync(t->part->ctx, &r->start);
        changed(t, now);
    } else if (what == P2_DEC_WAIT) {
        r->phase = P2_PH_LOADING;
        r->deadline = t->ask_t = now + P2_START_LOAD_US;
        changed(t, now);
    } else {
        *arg = 0;
        return AEL_E_BAD_BODY;
    }
    return 0;
}

/* Rooms.end_game. */
static int end_game(p2_rooms_t *t, uint64_t now, uint8_t *arg)
{
    p2_room_t *r = &t->room;
    int        err = hosting(t);
    if (err) return err;
    *arg = 0;
    t->switching = 0;
    if (r->has_count && r->phase == P2_PH_IDLE) return stop_count(t, now);     /* an older disc's way to cancel */
    if (r->phase == P2_PH_LOADING || r->phase == P2_PH_WAITING) {
        say_cancelled(t, now);
        cancel(t, now, 1);
        return 0;
    }
    if (r->phase != P2_PH_PLAYING) return 0;
    r->ended = r->start.stamp;
    ended_line(t, now);
    set_phase(t, now, P2_PH_IDLE);
    changed(t, now);
    end_here(t, r->start.sid, r->start.kind, r->start.game, r->start.stamp);
    send_room(t, now);
    send_room(t, now);
    return 0;
}

/* Rooms._too_many: the host picks game for more people than it takes: told why. Nobody is put out of the room. */
static int too_many(p2_rooms_t *t, uint64_t now, uint32_t game, const uint8_t *title, size_t title_len)
{
    uint8_t        text[P2_ROOM_TITLE + 32];
    p2_room_game_t g;
    txt_t          x;
    p2_room_game(title, title_len, game, &g);
    if (t->room.n_members <= g.members) return 0;
    x.b = text;
    x.cap = sizeof(text);
    x.n = 0;
    tx(&x, title, title_len);
    txs(&x, " rooms hold ");
    txnum(&x, g.members);
    txs(&x, " players");
    if (x.n > P2_ROOM_NEWS) {
        x.n = 0;
        txs(&x, "That game's rooms hold ");
        txnum(&x, g.members);
        txs(&x, " players");
    }
    tell(t, now, text, kept_len(&x));
    return 1;
}

/* Rooms._switch_go: the switch's start: the room's game, then a start as the host's Start press makes. */
static int switch_go(p2_rooms_t *t, uint64_t now, uint32_t rid, uint8_t *arg)
{
    p2_room_t *r = &t->room;
    uint32_t   game = t->switch_game;
    int        err, on = t->switching && t->switch_rid == rid;
    t->switching = 0;
    *arg = 0;
    if (!on || hosting(t) || r->rid != rid) return AEL_E_NO_ROOM;
    if (r->phase != P2_PH_IDLE) set_phase(t, now, P2_PH_IDLE);
    if (game != r->game && (err = set_game(t, now, game)) != 0) return err;
    return start(t, now, arg);
}

/* Rooms.switch: every console in the room leaves its game and starts game (0: the room's game again). */
static int do_switch(p2_rooms_t *t, uint64_t now, uint32_t game, uint8_t *arg)
{
    p2_room_t *r = &t->room;
    uint8_t    title[P2_ROOM_TITLE], text[P2_ROOM_MEMBERS * 20 + 24];
    size_t     title_len;
    unsigned   n;
    txt_t      x;
    int        err = hosting(t), same_game;
    if (err) return err;
    if (!game) game = r->game;
    if (!game) return AEL_E_NO_GAME;
    same_game = game == r->game;
    x.b = text;
    x.cap = sizeof(text);
    x.n = 0;
    if (same_game) {
        title_len = r->title_len;
        memcpy(title, r->title, title_len);
        n = start_lacking(t, &x);
    } else {
        title_len = t->links->title_for(t->links->ctx, game, title);
        n = lacking(t, &x, game, title_len ? title : (const uint8_t *)"that game", title_len ? title_len : 9, NULL, 0);
    }
    if (n) {
        tell(t, now, text, kept_len(&x));
        return AEL_E_NOT_IN_GAME;
    }
    if (!same_game && too_many(t, now, game, title, title_len)) return AEL_E_TOO_MANY;
    x.n = 0;
    txname(t, &x, self(t)->hid);
    txs(&x, same_game ? " restarts " : " switches everyone to ");
    if (title_len) tx(&x, title, title_len);
    else if (same_game) txs(&x, "the game");
    else txhex8(&x, game);
    if (r->phase == P2_PH_PLAYING && r->start.stamp) {
        const p2_self_t *me = self(t);
        /* a lockstep game our session carries: every console stops at one frame first (p2_rooms_switch_go follows) */
        if (r->start.kind == P2_K_LOCKSTEP && me->ls_sid == r->start.sid && me->ls_hosts) {
            int again = t->switching && t->switch_rid == r->rid;
            t->switching = 1;
            t->switch_rid = r->rid;
            t->switch_game = game;
            if (!again) {
                say(t, now, &x, 0);
                changed(t, now);
            }
            t->part->ls_stop_all(t->part->ctx, game);
            *arg = 0;
            return 0;
        }
        end_game(t, now, arg);          /* else the game ends for everyone first */
        say(t, now, &x, 0);
    } else if (r->phase == P2_PH_LOADING || r->phase == P2_PH_WAITING) {
        say(t, now, &x, 0);
        cancel(t, now, 1);
    }
    t->switching = 1;
    t->switch_rid = r->rid;
    t->switch_game = game;
    return switch_go(t, now, r->rid, arg);
}

void p2_rooms_switch_go(p2_rooms_t *t, uint64_t now, uint32_t rid)
{
    uint8_t arg;
    (void)switch_go(t, now, rid, &arg);     /* why nothing started is nobody's to hear (the helper logs it) */
}

/* Rooms.on_session_end: our lockstep session ended: in a room we host, that game is over (or its start is).
 * news: nobody played it any more, as the room is told (NULL: none). */
void p2_rooms_session_end(p2_rooms_t *t, uint64_t now, uint32_t sid, const char *news)
{
    p2_room_t *r = &t->room;
    if (!t->has_mine || hosting(t) || !r->start.stamp || r->start.sid != sid) return;
    if (r->phase == P2_PH_PLAYING) {
        set_phase(t, now, P2_PH_IDLE);
        if (news) say_s(t, now, news, 1);
        else if (!(t->switching && t->switch_rid == r->rid)) ended_line(t, now);
        changed(t, now);
        if (t->cur.has && t->cur.rid == r->rid) unstart(t, 0);
    } else if (r->phase == P2_PH_LOADING || r->phase == P2_PH_WAITING) {
        if (news) say_s(t, now, "The start stopped: nobody to play", 1);
        cancel(t, now, 1);
    }
}

/* Rooms.create, h:10218. */
static int create(p2_rooms_t *t, uint64_t now, int is_private, uint8_t *arg)
{
    p2_room_t       *r = &t->room;
    p2_room_entry_t *e;
    uint8_t          me[HID];
    uint32_t         rid;
    if (self(t)->playing) return AEL_E_BUSY;
    if (t->has_mine) leave(t, now);
    rid = t->links->rand32(t->links->ctx) | 1;
    e = keep(t, rid);
    if (!e) return AEL_E_FULL;
    memcpy(me, self(t)->hid, HID);
    memset(r, 0, sizeof(*r));
    r->rid = rid;
    memcpy(r->host, me, HID);
    r->n_seats = P2_ROOM_SEATS;
    r->is_private = (uint8_t)(is_private != 0);
    e->heard = now;
    memcpy(e->host, me, HID);
    t->has_mine = 1; t->game_t = 0;
    t->mine = rid;
    t->has_joining = 0;
    t->n_sat_out = t->n_away = 0;
    no_gates(t, 1);
    memset(t->passed, 0, sizeof(t->passed));
    add_member(t, now, me, 0);
    changed(t, now);
    *arg = handle_of(t, e);
    return 0;
}

static unsigned room_takes(const p2_room_t *r)          /* game_members: the people a room with its game holds */
{
    p2_room_game_t g;
    p2_room_game(r->title, r->title_len, r->game, &g);
    return g.members;
}

/* Rooms.invite, h:10279. */
static int invite(p2_rooms_t *t, uint64_t now, const uint8_t *hid, uint8_t *arg)
{
    p2_room_t *r = &t->room;
    p2_peer_t  p;
    int        err;
    if (!peer(t, hid, &p) || p.state != P2_PEER_LINKED || (p.lflags & P2_L_LEFT)) return AEL_E_NO_PEER;
    if (!rooms_client(t, hid)) {        /* its console shows no rooms: it is asked to play instead */
        *arg = 1;
        return t->links->ask(t->links->ctx, p.idx, 1);
    }
    if (!t->has_mine && (err = create(t, now, 1, arg)) != 0) return err;
    *arg = 0;
    if (!is_me(t, r->host)) return AEL_E_NOT_HOST;
    if (room_member(r, hid) >= 0) return 0;
    if (in_list((const uint8_t (*)[HID])r->invites, r->n_invites, hid) < 0) {
        if (r->n_members + r->n_invites >= room_takes(r)) return AEL_E_FULL;
        memcpy(r->invites[r->n_invites++], hid, HID);
        changed(t, now);
    }
    return 0;
}

/* Rooms.set_game, h:10311. */
static int set_game(p2_rooms_t *t, uint64_t now, uint32_t game)
{
    p2_room_t *r = &t->room;
    uint8_t    title[P2_ROOM_TITLE], text[P2_ROOM_MEMBERS * 20 + 24], who[P2_ROOM_MEMBERS], where[P2_ROOM_MEMBERS];
    size_t     title_len;
    unsigned   i, n;
    txt_t      x;
    int        err = hosting(t);
    if (err) return err;
    if (r->phase == P2_PH_PLAYING) return AEL_E_PLAYING;
    title_len = t->links->title_for(t->links->ctx, game, title);
    x.b = text;
    x.cap = sizeof(text);
    x.n = 0;
    n = lacking(t, &x, game, title_len ? title : (const uint8_t *)"that game", title_len ? title_len : 9, NULL, 0);
    if (game && n) {
        tell(t, now, text, kept_len(&x));
        return AEL_E_NOT_IN_GAME;
    }
    if (game && too_many(t, now, game, title, title_len)) return AEL_E_TOO_MANY;
    p2_vers_forget(&t->vers, NULL);
    if (r->phase != P2_PH_IDLE || r->has_count) cancel(t, now, 0);      /* the host picked another game */
    if (game != r->game) t->game_t = now;
    r->game = game;
    r->title_len = (uint8_t)title_len;
    memcpy(r->title, title, title_len);
    fill(t, now);
    n = seat_owners(t, now, who, where);
    if (n) {
        x.n = 0;
        for (i = 0; i < n; i++) {
            if (i) txs(&x, ", ");
            txname(t, &x, r->members[who[i]].hid);
            txs(&x, " to P");
            txnum(&x, where[i] + 1u);
        }
        txs(&x, ": has the game");
        say(t, now, &x, 1);
    }
    sit_out(t, now);
    changed(t, now);
    return 0;
}

/* ---- seats moved while the room's lockstep game plays ---- */

typedef struct {
    unsigned n;                         /* the ports the game has */
    uint16_t off;                       /* those with no pad plugged in, a bit each */
    int      ours;                      /* our session carries it, its relay up: who runs the game is its to say */
} live_t;

/* Rooms._live_ports: 1 while the room's lockstep game plays. */
static int live_ports(const p2_rooms_t *t, live_t *lv)
{
    const p2_room_t       *r = &t->room;
    const p2_room_start_t *st = &r->start;
    const p2_self_t       *me = self(t);
    if (r->phase != P2_PH_PLAYING || !st->stamp || st->kind != P2_K_LOCKSTEP) return 0;
    lv->n = st->n_plays;
    lv->ours = me->ls_sid == st->sid && me->ls_hosts;
    lv->off = me->ls_off;
    if (!lv->ours) {                    /* else the ports are the start's */
        unsigned i;
        for (i = lv->off = 0; i < st->n_plays; i++) {
            if (same(st->plays[i], NOBODY)) lv->off = (uint16_t)(lv->off | 1u << i);
        }
    }
    return 1;
}

/* Rooms._send_ports: the session's host is told the ports (D_LS_SEAT h:138: sid, n, n helper ids). */
static void send_ports(p2_rooms_t *t, const uint8_t (*hids)[HID], unsigned n)
{
    const p2_room_start_t *st = &t->room.start;
    uint8_t                body[5 + P2_ROOM_SEATS * HID];
    p2_peer_t              p;
    unsigned               i;
    if (is_me(t, st->lshost)) {
        if (self(t)->ls_sid == st->sid) t->part->ls_seat_ports(t->part->ctx, hids, n);
        return;
    }
    if (!peer(t, st->lshost, &p) || !p.sess) return;
    put32(body, st->sid);
    body[4] = (uint8_t)n;
    memcpy(body + 5, hids, n * HID);
    for (i = 0; i < 3; i++) t->links->send(t->links->ctx, st->lshost, P2_D_LS_SEAT, body, 5 + n * HID);
}

static void port_hids(const p2_room_t *r, const live_t *lv, uint8_t out[P2_ROOM_SEATS][HID])   /* Rooms._port_hids */
{
    unsigned p;
    for (p = 0; p < lv->n; p++) {
        memcpy(out[p], p < r->n_seats && !(lv->off >> p & 1) ? r->seats[p].hid : NOBODY, HID);
    }
}

/* Rooms._move_live: the move (or swap, or watch) and the ports it changes, which every console's game takes at
 * the same frame. */
static int move_live(p2_rooms_t *t, uint64_t now, const uint8_t *hid, int seat, const live_t *lv)
{
    p2_room_t *r = &t->room;
    uint8_t    before[P2_ROOM_SEATS][HID], after[P2_ROOM_SEATS][HID], text[P2_ROOM_SEATS * 2 * 22 + 8];
    uint8_t    who[2 * P2_ROOM_SEATS][HID], to[2 * P2_ROOM_SEATS];
    txt_t      x;
    p2_seat_t  seats[P2_ROOM_SEATS];
    uint8_t    flags[P2_ROOM_MEMBERS];
    unsigned   p, k, n = lv->n, n_moves = 0;
    if (seat >= 0 && (unsigned)seat < n && (lv->off >> seat & 1)) return AEL_E_PORT_OFF;
    memcpy(seats, r->seats, sizeof(seats));
    for (k = 0; k < r->n_members; k++) flags[k] = r->members[k].flags;
    port_hids(r, lv, before);
    move(t, now, hid, seat);
    port_hids(r, lv, after);
    for (p = 0; p < n; p++) {           /* a console that does not run the game gets no port it did not have */
        if (same(after[p], NOBODY) || same(after[p], before[p])) continue;
        if (lv->ours ? t->part->ls_in_game(t->part->ctx, after[p]) : included(&r->start, after[p])) continue;
        memcpy(r->seats, seats, sizeof(seats));
        for (k = 0; k < r->n_members; k++) r->members[k].flags = flags[k];
        return AEL_E_NOT_IN_GAME;
    }
    for (p = 0; p < n && lv->ours && is_me(t, r->start.lshost); p++) {  /* nor one that everyone would wait for */
        int why;
        if (same(after[p], NOBODY) || in_list((const uint8_t (*)[HID])before, n, after[p]) >= 0) continue;
        why = t->part->ls_port_wait(t->part->ctx, after[p]);
        if (!why) continue;
        memcpy(r->seats, seats, sizeof(seats));
        for (k = 0; k < r->n_members; k++) r->members[k].flags = flags[k];
        x.b = text;
        x.cap = sizeof(text);
        x.n = 0;
        txname(t, &x, after[p]);
        txs(&x, why == 1 ? "'s game is still starting" : "'s game is too far behind");
        say(t, now, &x, 1);
        changed(t, now);
        return AEL_E_NOT_READY;
    }
    drop_request(r, hid);
    for (p = 0; p < 2 * n; p++) {       /* everyone on a port before or after, once: the port it has now, in order */
        const uint8_t *h = p < n ? before[p] : after[p - n];
        int            a, b;
        if (same(h, NOBODY)) continue;
        a = in_list((const uint8_t (*)[HID])after, n, h);
        b = in_list((const uint8_t (*)[HID])before, n, h);
        if (a == b || (p < n ? b != (int)p : b >= 0 || a != (int)(p - n))) continue;
        for (k = n_moves; k > 0 && to[k - 1] > (a < 0 ? n : (unsigned)a); k--) {
            to[k] = to[k - 1];
            memcpy(who[k], who[k - 1], HID);
        }
        to[k] = (uint8_t)(a < 0 ? n : (unsigned)a);
        memcpy(who[k], h, HID);
        n_moves++;
    }
    if (n_moves) {
        send_ports(t, (const uint8_t (*)[HID])after, n);
        x.b = text;
        x.cap = sizeof(text);
        x.n = 0;
        txs(&x, "Now: ");
        for (k = 0; k < n_moves; k++) {
            if (k) txs(&x, ", ");
            txname(t, &x, who[k]);
            if (to[k] == n) {
                txs(&x, " out");
            } else {
                txs(&x, " to P");
                txnum(&x, to[k] + 1u);
            }
        }
        say(t, now, &x, 1);
    }
    changed(t, now);
    return 0;
}

/* Rooms.grant, h:10433: give a member the seat it asked for (swapping), or ignore the request. */
static int grant(p2_rooms_t *t, uint64_t now, const uint8_t *hid, int yes)
{
    p2_room_t *r = &t->room;
    live_t     lv;
    gated_t    who;
    unsigned   i;
    int        err = hosting(t), to = -1;
    if (err) return err;
    for (i = 0; i < r->n_requests; i++) {
        if (same(r->requests[i].hid, hid)) to = r->requests[i].v;
    }
    if (to < 0) return AEL_E_NO_PEER;
    if (yes && to < r->n_seats && live_ports(t, &lv)) return move_live(t, now, hid, to, &lv);
    if (yes && r->playing) return busy(r->phase);
    if (yes && to >= r->n_seats) return AEL_E_SEAT;     /* only in a room taken over: its host kept what it was sent */
    drop_request(r, hid);
    if (yes) {
        if (cannot_sit(t, now, hid, to, &who)) return refuse_seat(t, now, &who);
        move(t, now, hid, to);
    }
    changed(t, now);
    return 0;
}

/* Rooms.kick, h:10673. */
static int kick(p2_rooms_t *t, uint64_t now, const uint8_t *hid)
{
    p2_room_t *r = &t->room;
    uint8_t    text[2 * P2_ROOM_NAME + 32], me[HID];
    txt_t      x;
    int        err = hosting(t);
    if (err) return err;
    if (is_me(t, hid) || room_member(r, hid) < 0) return AEL_E_SEAT;
    if (r->phase == P2_PH_PLAYING) return AEL_E_PLAYING;
    memcpy(me, self(t)->hid, HID);
    x.b = text;
    x.cap = sizeof(text);
    x.n = 0;
    txname(t, &x, me);
    txs(&x, " removed ");
    txname(t, &x, hid);
    txs(&x, " from the room");
    remove_member(t, now, hid, text, kept_len(&x));
    return 0;
}

/* Rooms._on_req, h:9811, of the room we host. */
static void refuse(p2_rooms_t *t, const uint8_t *to, const uint8_t *body, uint8_t code)     /* Rooms._no, h:9884 */
{
    uint8_t no[6];
    memcpy(no, body, 5);
    no[5] = code;
    t->links->send(t->links->ctx, to, P2_D_ROOM_NO, no, sizeof(no));
    t->links->send(t->links->ctx, to, P2_D_ROOM_NO, no, sizeof(no));
}

/* from's place in t->ctr, taken if it has none: a slot of a peer no longer known is free, one slot a peer is enough. */
static unsigned ctr_of(p2_rooms_t *t, const uint8_t *from)
{
    p2_peer_t gone;
    unsigned  i, spare = P2_ROOMS_CTRS;
    for (i = 0; i < P2_ROOMS_CTRS; i++) {
        int used = t->ctr[i].used || t->ctr[i].told;
        if (used && same(t->ctr[i].hid, from)) return i;
        if (spare == P2_ROOMS_CTRS && (!used || !peer(t, t->ctr[i].hid, &gone))) spare = i;
    }
    i = spare < P2_ROOMS_CTRS ? spare : (t->ctr_next++ % P2_ROOMS_CTRS);
    memset(&t->ctr[i], 0, sizeof(t->ctr[i]));
    memcpy(t->ctr[i].hid, from, HID);
    return i;
}

static void host_req(p2_rooms_t *t, uint64_t now, const uint8_t *from, const uint8_t *body, size_t n)
{
    p2_room_t *r = &t->room;
    uint8_t    op = body[4], a = body[5], text[P2_ROOM_NAME + 32];
    txt_t      x;
    int        member, err;
    gated_t    who;
    x.b = text;
    x.cap = sizeof(text);
    x.n = 0;
    if (op == P2_RQ_ASK) {              /* a member or not: at most once a second each */
        unsigned at = ctr_of(t, from);
        uint32_t ms = (uint32_t)(now / 1000u);
        if (t->ctr[at].told && ms - t->ctr[at].told_ms < P2_ROOM_LEAVE_AGAIN_US / 1000u) return;
        t->ctr[at].told = 1;
        t->ctr[at].told_ms = ms;
        send_room_to(t, now, from);
        return;
    }
    if (op == P2_RQ_JOIN || op == P2_RQ_LEAVE) {    /* one sent before the join or leave already taken is dropped */
        uint32_t ctr = t->links->rx_ctr(t->links->ctx, from);
        unsigned at = ctr_of(t, from);
        if (t->ctr[at].used && t->ctr[at].rid == r->rid && ctr < t->ctr[at].ctr) return;
        t->ctr[at].used = 1;
        t->ctr[at].rid = r->rid;
        t->ctr[at].ctr = ctr;
    }
    member = room_member(r, from) >= 0;
    p2_vers_on_pick(&t->vers, from, body + 6, n - 6);
    if (op == P2_RQ_JOIN) {
        int invited_in = in_list((const uint8_t (*)[HID])r->invites, r->n_invites, from) >= 0;
        if (member) return;
        if (r->is_private && !invited_in) {
            refuse(t, from, body, AEL_E_PRIVATE);
        } else if (r->phase == P2_PH_LOADING || r->phase == P2_PH_WAITING) {
            refuse(t, from, body, (uint8_t)busy(r->phase));
        } else if (r->n_members >= room_takes(r)) {
            refuse(t, from, body, AEL_E_FULL);
        } else {                        /* while the game runs: in as a watcher, not into that game */
            p2_vers_forget(&t->vers, from);
            if (n == 6 && p2_vers_listed(r->game)) p2_vers_no_answer(&t->vers, now, r, from);   /* an older helper */
            add_member(t, now, from, a || r->phase == P2_PH_PLAYING);
            txname(t, &x, from);
            txs(&x, invited_in ? " accepted the invite" : " joined the room");
            say(t, now, &x, 1);
            changed(t, now);
        }
    } else if (op == P2_RQ_DECLINE) {
        if (in_list((const uint8_t (*)[HID])r->invites, r->n_invites, from) >= 0) {
            drop_hid(r->invites, &r->n_invites, from);
            txname(t, &x, from);
            txs(&x, " declined the invite");
            tell(t, now, text, kept_len(&x));
            changed(t, now);
        }
    } else if (!member) {
        if (op != P2_RQ_LEAVE) refuse(t, from, body, AEL_E_NO_ROOM);
    } else if (op == P2_RQ_LEAVE) {
        remove_member(t, now, from, NULL, 0);
    } else if (op == P2_RQ_WAIT || op == P2_RQ_UNWAIT) {
        if ((err = wait_line(t, now, from, op == P2_RQ_WAIT)) != 0) refuse(t, from, body, (uint8_t)err);
    } else if (op == P2_RQ_READY || op == P2_RQ_UNREADY) {
        if ((err = mark_ready(t, now, from, op == P2_RQ_READY)) != 0) refuse(t, from, body, (uint8_t)err);
    } else if (r->playing && (op == P2_RQ_TAKE || op == P2_RQ_DETACH)) {
        refuse(t, from, body, (uint8_t)busy(r->phase));
    } else if (op == P2_RQ_TAKE) {
        if (a >= r->n_seats || (seat_taken(r, a) && !same(r->seats[a].hid, from))) {
            refuse(t, from, body, AEL_E_SEAT);
        } else if (cannot_sit(t, now, from, a, &who)) {
            refuse(t, from, body, (uint8_t)refuse_seat(t, now, &who));
        } else {
            move(t, now, from, a);
            drop_request(r, from);
            changed(t, now);
        }
    } else if (op == P2_RQ_DETACH) {
        move(t, now, from, -1);
        changed(t, now);
    } else if (op == P2_RQ_REQUEST) {
        unsigned i;
        if (a == P2_SEAT_NONE) {
            drop_request(r, from);
        } else if (a < r->n_seats) {
            for (i = 0; i < r->n_requests && !same(r->requests[i].hid, from); i++) {}
            if (i == r->n_requests && i < P2_ROOM_MEMBERS) {
                memcpy(r->requests[i].hid, from, HID);
                r->n_requests++;
            }
            if (i < r->n_requests) r->requests[i].v = a;
        } else {
            refuse(t, from, body, AEL_E_SEAT);
            return;
        }
        changed(t, now);
    }
}

/* Rooms.tick's part for the room we host, h:10072-10115. */
static void host_tick(p2_rooms_t *t, uint64_t now)
{
    p2_room_t *r = &t->room;
    uint8_t    hids[P2_ROOM_MEMBERS][HID], before[P2_ROOM_MEMBERS];
    unsigned   i, n = 0, k = 0, differ = 0, n_wait;
    gated_t    wait[P2_ROOM_SEATS];
    uint8_t    phase;
    for (i = 0; i < r->n_members; i++) {
        if (!is_me(t, r->members[i].hid)) memcpy(hids[n++], r->members[i].hid, HID);
    }
    for (i = 0; i < n; i++) {           /* a member whose helper is gone, left the lobby or stays lost leaves */
        p2_peer_t p;
        if (!peer(t, hids[i], &p) || p.state == P2_PEER_GONE || (p.lflags & P2_L_LEFT) ||
            (p.state == P2_PEER_LOST && now - p.since >= P2_ROOM_LOST_US))
            remove_member(t, now, hids[i], NULL, 0);
    }
    for (i = 0; i < r->n_invites; i++) {
        if (linked(t, r->invites[i])) memmove(r->invites[k++], r->invites[i], HID);
    }
    r->n_invites = (uint8_t)k;
    differ = (unsigned)note_gate(t, now);
    if (sit_out(t, now) || differ) changed(t, now);
    differ = 0;
    n_wait = unchecked(t, now, wait);           /* a list, or which disc a player has, on its way holds the count */
    if (r->has_count && now >= r->count_end) {      /* the countdown ended: the load starts now */
        const uint8_t *due[P2_ROOM_SEATS];
        unsigned       n_due = 0, n_used = used(r);
        uint8_t        arg;
        for (i = 0; i < r->n_members; i++) t->part->end_wait(t->part->ctx, r->members[i].hid);
        for (i = 0; i < n_used; i++) {
            const uint8_t *h = r->seats[i].hid;
            if (!same(h, NOBODY) && can_play(t, h) && list_due(t, h)) due[n_due++] = h;
        }
        if ((n_due || n_wait) && !t->count_late) {      /* said once */
            uint8_t text[P2_ROOM_NEWS + 8];
            txt_t   x;
            x.b = text;
            x.cap = sizeof(text);
            x.n = 0;
            t->count_late = 1;
            if (n_due) who_lacks(t, &x, due, n_due, r->title, r->title_len, r->game);
            else disc_line(t, &x, r, wait, n_wait, 1);
            say(t, now, &x, 0);
            tell(t, now, text, kept_len(&x));
            changed(t, now);
        }
        if (!n_due && !n_wait) {
            int err = start_now(t, now, 0, &arg);
            if (err) {
                r->has_count = 0;
                if (err == AEL_E_NOBODY) {
                    uint8_t text[40];
                    txt_t   x;
                    x.b = text;
                    x.cap = sizeof(text);
                    x.n = 0;
                    txs(&x, "The start stopped: nobody to play");
                    say(t, now, &x, 1);
                }
                changed(t, now);
            }
        }
    }
    if (say_away(t, now)) changed(t, now);
    for (i = 0; i < r->n_members; i++) before[i] = r->members[i].flags;
    phase = r->phase;
    step(t, now);
    flags(t);
    for (i = 0; i < r->n_members; i++) differ |= before[i] != r->members[i].flags;
    if (differ || phase != r->phase) {
        r->ver++;
        send_room(t, now);
    } else if (now >= t->next_send) {
        send_room(t, now);
    }
    sync_entry(t);
}

/* ---- our player's actions ---- */

static int leave(p2_rooms_t *t, uint64_t now)   /* Rooms.leave, h:10254 */
{
    uint8_t me[HID];
    t->has_joining = 0;
    if (!t->has_mine) return AEL_E_NO_ROOM;
    unstart(t, 0);                         /* we left the room */
    t->has_mine = 0;
    t->has_mate = 0;
    if (is_me(t, t->room.host)) {
        memcpy(me, self(t)->hid, HID);
        remove_member(t, now, me, NULL, 0);
    } else {
        req(t, now, t->room.host, t->room.rid, t->room.game, P2_RQ_LEAVE, 0);
    }
    return 0;
}

static int join(p2_rooms_t *t, uint64_t now, p2_room_entry_t *e, int watch)     /* Rooms.join, h:10233 */
{
    uint32_t rid = e->rid, game;
    uint8_t  host[HID];
    if (is_mine(t, rid)) return 0;
    if (e->is_private && !invited(t, e)) return AEL_E_PRIVATE;
    if (e->phase == P2_PH_LOADING || e->phase == P2_PH_WAITING) return busy(e->phase);
    memcpy(host, e->host, HID);
    game = e->game;
    if (p2_vers_host_old(&t->vers, now, host, game) > 0) {
        uint8_t   name[P2_ROOM_NAME], text[P2_ROOM_NEWS + 8];
        txt_t     x;
        x.b = text;
        x.cap = sizeof(text);
        own_line(t, &x, &t->room, P2_G_OLD_HOST, name, name_of(t, host, e->host_name, e->host_name_len, name));
        tell(t, now, text, kept_len(&x));       /* the line names no game */
        return AEL_E_DISC;
    }
    if (t->has_mine) leave(t, now);
    undecline(t, rid);
    t->has_joining = 1;
    t->joining = rid;
    t->joining_until = now + P2_ROOM_LOST_US;
    return req(t, now, host, rid, game, P2_RQ_JOIN, (uint8_t)(watch != 0));
}

static int answer(p2_rooms_t *t, uint64_t now, p2_room_entry_t *e, int yes)     /* Rooms.answer, h:10269 */
{
    if (yes) return join(t, now, e, 0);
    if (!declined(t, e->rid)) {
        if (t->n_declined == P2_ROOMS_DECLINED) undecline(t, t->declined[0]);   /* full: the oldest is forgotten */
        t->declined[t->n_declined++] = e->rid;
    }
    return req(t, now, e->host, e->rid, e->game, P2_RQ_DECLINE, 0);
}

/* Rooms._no_seat_for_us: a guest, before it asks: our player told why when its disc keeps it from that seat. */
static int no_seat_for_us(p2_rooms_t *t, uint64_t now, int to)
{
    const p2_room_t *r = &t->room;
    int              why = r->game && (unsigned)to < used(r) ? gate(t, now, self(t)->hid) : 0;
    if (why) tell_own(t, now, r, why);
    return why != 0;
}

static int seat(p2_rooms_t *t, uint64_t now, const uint8_t *hid, int to)        /* Rooms.seat, h:10363 */
{
    const p2_room_t *r = &t->room;
    live_t           lv;
    if (!t->has_mine) return AEL_E_NO_ROOM;
    if (room_member(r, hid) < 0 || (to >= 0 && to >= r->n_seats)) return AEL_E_SEAT;
    if (is_me(t, r->host) && live_ports(t, &lv)) return move_live(t, now, hid, to, &lv);
    if (r->playing) return busy(r->phase);
    if (is_me(t, r->host)) {            /* the host moves anyone */
        gated_t who;
        if (to >= 0 && cannot_sit(t, now, hid, to, &who)) return refuse_seat(t, now, &who);
        move(t, now, hid, to);
        drop_request(&t->room, hid);
        changed(t, now);
        return 0;
    }
    if (!is_me(t, hid)) return AEL_E_NOT_HOST;
    if (to < 0) return req(t, now, r->host, r->rid, r->game, P2_RQ_DETACH, 0);
    if (seat_taken(r, (unsigned)to) && !is_me(t, r->seats[to].hid)) return AEL_E_SEAT;
    if (no_seat_for_us(t, now, to)) return AEL_E_DISC;
    return req(t, now, r->host, r->rid, r->game, P2_RQ_TAKE, (uint8_t)to);
}

static int request(p2_rooms_t *t, uint64_t now, int to)                         /* Rooms.request, h:10399 */
{
    const p2_room_t *r = &t->room;
    if (!t->has_mine) return AEL_E_NO_ROOM;
    if (is_me(t, r->host)) return AEL_E_NOT_HOST;
    if (to >= 0 && to >= r->n_seats) return AEL_E_SEAT;
    if (to >= 0 && no_seat_for_us(t, now, to)) return AEL_E_DISC;
    t->has_asked = to >= 0;
    t->asked_rid = r->rid;
    t->asked_seat = (uint8_t)to;
    t->asked_t = now;
    t->asked_seen = 0;
    return req(t, now, r->host, r->rid, r->game, P2_RQ_REQUEST, to < 0 ? P2_SEAT_NONE : (uint8_t)to);
}

static int ask_host(p2_rooms_t *t, uint64_t now, uint8_t op)    /* Rooms.wait h:10709, set_ready h:10687 */
{
    uint8_t me[HID];
    if (!t->has_mine) return AEL_E_NO_ROOM;
    if (!is_me(t, t->room.host)) return req(t, now, t->room.host, t->room.rid, t->room.game, op, 0);
    memcpy(me, self(t)->hid, HID);
    if (op == P2_RQ_WAIT || op == P2_RQ_UNWAIT) return wait_line(t, now, me, op == P2_RQ_WAIT);
    return mark_ready(t, now, me, op == P2_RQ_READY);
}

/* Helper._room_do's hid_of, h:13172: the player the console's number names (0: ours). */
static int hid_of(p2_rooms_t *t, uint8_t who, uint8_t hid[HID])
{
    const p2_peer_t *p;
    unsigned         i;
    if (!who) {
        memcpy(hid, self(t)->hid, HID);
        return 1;
    }
    for (i = 0; (p = t->links->peer_at(t->links->ctx, i)) != NULL; i++) {       /* Links._peer_by_idx, h:2937 */
        if (p->idx == who && p->state != P2_PEER_GONE) {
            memcpy(hid, p->hid, HID);
            return 1;
        }
    }
    return 0;
}

int p2_rooms_do(p2_rooms_t *t, uint64_t now, const ael_roomdo_t *d, uint8_t *arg)
{
    p2_room_entry_t *e = NULL;
    uint8_t          hid[HID];
    unsigned         i;
    int              to = d->a == P2_SEAT_NONE ? -1 : d->a, err;
    *arg = 0;
    if (d->report && p2_vers_report(&t->vers, d->report))
        p2_vers_send(&t->vers, now, t->has_mine ? &t->room : NULL, NULL, 0);
    switch (d->op) {
    case P2_RO_JOIN: case P2_RO_ANSWER:
        for (i = 0; i < P2_ROOMS_MAX && !e; i++) {      /* Rooms.by_handle, h:9162 */
            if (t->e[i].used && t->e[i].handle == d->a) e = &t->e[i];
        }
        if (!e) return AEL_E_NO_ROOM;
        return d->op == P2_RO_JOIN ? join(t, now, e, d->b != 0) : answer(t, now, e, d->b != 0);
    case P2_RO_LEAVE:
        return leave(t, now);
    case P2_RO_SEAT:
        if (!hid_of(t, (uint8_t)(d->b & 0xFF), hid)) return AEL_E_NO_PEER;
        return seat(t, now, hid, to);
    case P2_RO_CREATE:
        return create(t, now, d->a != 0, arg);
    case P2_RO_INVITE:
        if (!hid_of(t, d->a, hid)) return AEL_E_NO_PEER;
        return invite(t, now, hid, arg);
    case P2_RO_GAME:
        return set_game(t, now, d->b);
    case P2_RO_PRIVATE:                 /* Rooms.set_private, h:10354 */
        if ((err = hosting(t)) != 0) return err;
        if (t->room.is_private != (d->a != 0)) {
            t->room.is_private = (uint8_t)(d->a != 0);
            changed(t, now);
        }
        return 0;
    case P2_RO_DELAY:                   /* Rooms.set_delay_mode, h:10337 */
        if ((err = hosting(t)) != 0) return err;
        if (d->a >= P2_DM_MODES) return AEL_E_BAD_BODY;
        if (t->room.dmode != d->a) {
            t->room.dmode = d->a;
            changed(t, now);
        }
        *arg = d->a;
        return 0;
    case P2_RO_PINGS:                   /* Rooms.set_ping_limit, h:11269 */
        if ((err = hosting(t)) != 0) return err;
        if (d->a != 0 && d->a != 15 && d->a != 20 && d->a != 30) return AEL_E_BAD_BODY;     /* PING_LIMITS */
        if (t->room.ping10 != d->a) {
            t->room.ping10 = d->a;
            changed(t, now);
        }
        *arg = d->a;
        return 0;
    case P2_RO_GRANT:
        if (!hid_of(t, d->a, hid)) return AEL_E_NO_PEER;
        return grant(t, now, hid, d->b != 0);
    case P2_RO_KICK:
        if (!hid_of(t, d->a, hid)) return AEL_E_NO_PEER;
        return kick(t, now, hid);
    case P2_RO_START:
        return start(t, now, arg);
    case P2_RO_DECIDE:
        return decide(t, now, d->a, arg);
    case P2_RO_END:
        return end_game(t, now, arg);
    case P2_RO_SWITCH:
        return do_switch(t, now, d->b, arg);
    case P2_RO_REQUEST:
        return request(t, now, to);
    case P2_RO_WAIT: case P2_RO_UNWAIT:
        return ask_host(t, now, d->op == P2_RO_WAIT ? P2_RQ_WAIT : P2_RQ_UNWAIT);
    case P2_RO_READY: case P2_RO_UNREADY:
        return ask_host(t, now, d->op == P2_RO_READY ? P2_RQ_READY : P2_RQ_UNREADY);
    case P2_RO_DISC:
        return 0;
    default:
        return AEL_E_BAD_BODY;
    }
}

int p2_rooms_hello(p2_rooms_t *t, uint64_t now, uint32_t game, uint32_t files, uint32_t whole)
{
    int res = p2_vers_hello(&t->vers, game, files, whole);
    if (res & 1) p2_vers_send(&t->vers, now, t->has_mine ? &t->room : NULL, NULL, 0);
    return res >> 1;
}

void p2_rooms_leave_all(p2_rooms_t *t, uint64_t now)
{
    if (t->has_mine) leave(t, now);
}

void p2_rooms_hold_news(p2_rooms_t *t, uint64_t now)
{
    t->news_held = 1;
    if (t->news_seq && (t->news_inf || now < t->news_until)) t->news_inf = 1;
}

/* ---- a room's next host (Rooms.next_host, h:9176): -1 none ---- */
static int next_host(const p2_rooms_t *t, const uint8_t (*members)[HID], unsigned n, const uint8_t *host,
                     const uint8_t *passed)
{
    int      first = -1;
    unsigned i;
    for (i = 0; i < n; i++) {
        if (same(members[i], host) || !linked(t, members[i]) || (passed && passed[i] >= P2_ROOM_HOST_TRIES)) continue;
        if (!reconnecting(t, members[i])) return (int)i;
        if (first < 0) first = (int)i;
    }
    return first;
}

/* Rooms._host_here: another's room still has its host. Our own may be lost on its way for longer than the list's time
 * while all else arrives: it ends once its host is silent altogether, or said since that it holds it no more. */
static int host_here(const p2_rooms_t *t, uint64_t now, const p2_room_entry_t *e)
{
    p2_peer_t p;
    if (!peer(t, e->host, &p) || p.state != P2_PEER_LINKED) return 0;
    return now - e->heard < P2_ROOM_LOST_US ||
           (is_mine(t, e->rid) && t->host_no < e->heard && now - p.heard < P2_ROOM_LOST_US);
}

/* Rooms._ask_host */
static void ask_for_room(p2_rooms_t *t, uint64_t now, const p2_room_entry_t *e)
{
    p2_peer_t p;
    uint8_t   body[6];
    if (now - e->heard < P2_ROOM_SILENT_US || (t->host_asked && now - t->host_asked < P2_ROOM_ASK_US) ||
        !peer(t, e->host, &p) || !p.sess)
        return;
    t->host_asked = now;
    put32(body, e->rid);
    body[4] = P2_RQ_ASK;
    body[5] = 0;
    t->links->send(t->links->ctx, e->host, P2_D_ROOM_REQ, body, sizeof(body));
}

/* ---- a D_ROOM (Rooms._on_room, h:9902) ---- */

/* Rooms._cap, h:9155: before rid becomes host's room here, its rooms heard longest ago go. */
static void cap_host(p2_rooms_t *t, const uint8_t *host, uint32_t rid)
{
    for (;;) {
        p2_room_entry_t *e = NULL, *old = NULL;
        unsigned         n = 0;
        while ((e = next_kept(t, e)) != NULL) {
            if (!same(e->host, host) || e->rid == rid || is_mine(t, e->rid) || (t->has_joining && t->joining == e->rid))
                continue;
            n++;
            if (!old || e->heard < old->heard) old = e;
        }
        if (n < P2_ROOMS_PER_HOST) return;
        forget(old);
    }
}

/* Rooms._not_in, h:9994: a room that lists us though we never asked is kept without us, and its host told. */
static void not_in(p2_rooms_t *t, uint64_t now, p2_room_t *r, const uint8_t *from, const p2_room_entry_t *old,
                   int *has_told, uint64_t *told)
{
    const uint8_t *me = self(t)->hid;
    unsigned       i, n;
    for (i = n = 0; i < r->n_members; i++) {
        if (!same(r->members[i].hid, me)) r->members[n++] = r->members[i];
    }
    r->n_members = (uint8_t)n;
    for (i = 0; i < r->n_seats; i++) {
        if (same(r->seats[i].hid, me)) memset(&r->seats[i], 0, sizeof(r->seats[i]));
    }
    for (i = n = 0; i < r->n_line; i++) {
        if (!same(r->line[i], me)) memcpy(r->line[n++], r->line[i], HID);
    }
    r->n_line = (uint8_t)n;
    for (i = n = 0; i < r->n_ready; i++) {
        if (!same(r->ready[i], me)) memcpy(r->ready[n++], r->ready[i], HID);
    }
    r->n_ready = (uint8_t)n;
    for (i = n = 0; i < r->n_requests; i++) {
        if (!same(r->requests[i].hid, me)) r->requests[n++] = r->requests[i];
    }
    r->n_requests = (uint8_t)n;
    if (r->start.stamp) {
        for (i = 0; i < r->start.n_plays; i++) {
            if (same(r->start.plays[i], me)) memset(r->start.plays[i], 0, HID);
        }
        for (i = n = 0; i < r->start.n_watchers; i++) {
            if (!same(r->start.watchers[i], me)) memcpy(r->start.watchers[n++], r->start.watchers[i], HID);
        }
        r->start.n_watchers = (uint8_t)n;
    }
    *has_told = old && old->told_out != P2_ROOMS_NEVER;
    *told = *has_told ? old->told_out : 0;
    if (same(r->host, from) && (!*has_told || now - *told >= P2_ROOM_LEAVE_AGAIN_US)) {
        uint8_t body[6];
        *has_told = 1;      /* every ROOM that lists us is answered: a leave has no other acknowledgement */
        *told = now;
        put32(body, r->rid);
        body[4] = P2_RQ_LEAVE;
        body[5] = 0;
        t->links->send(t->links->ctx, from, P2_D_ROOM_REQ, body, sizeof(body));
    }
}

/* Rooms._to_us: the room's news as our player reads it: what it says keeps us from a seat, in our own words. */
static void to_us(p2_rooms_t *t, uint64_t now, const p2_room_t *r)
{
    const p2_self_t *me = self(t);
    int              why = gate_in(t, now, r, me->hid), m;
    if (why > 0) {
        uint8_t        want[P2_ROOM_NEWS + 8], said[P2_ROOM_NEWS + P2_ROOM_NAME];
        const uint8_t *was = me->name;  /* our name as its helper wrote it: it may have added id bytes */
        size_t         was_len = me->name_len, i;
        gated_t        g;
        txt_t          x, y;
        m = room_member(r, me->hid);
        if (m >= 0 && r->members[m].name_len) {
            was = r->members[m].name;
            was_len = r->members[m].name_len;
        }
        g.hid = me->hid;
        g.why = why;
        x.b = want;
        x.cap = sizeof(want);
        disc_line(t, &x, r, &g, 1, 0);
        y.b = said;
        y.cap = sizeof(said);
        y.n = 0;
        for (i = 0; was_len && i + was_len <= r->news_len && memcmp(r->news + i, was, was_len); i++) {}
        if (was_len && i + was_len <= r->news_len) {
            tx(&y, r->news, i);
            tx(&y, me->name, me->name_len);
            tx(&y, r->news + i + was_len, r->news_len - i - was_len);
        } else {
            tx(&y, r->news, r->news_len);
        }
        if (x.n && x.n == y.n && !memcmp(want, said, x.n)) {
            tell_own(t, now, r, why);
            return;
        }
    }
    tell(t, now, r->news, r->news_len);
}

static void on_room(p2_rooms_t *t, uint64_t now, const uint8_t *from, const uint8_t *body, size_t n)
{
    p2_room_t       *r = t->io ? &t->io->in : NULL;
    p2_room_entry_t *old;
    uint8_t          me[HID];
    int              res, has_told = 0, mine;
    uint64_t         told = 0;
    unsigned         i;
    if (!t->io) return;                 /* no room lent: the D_ROOM is not read */
    res = p2_room_unpack(r, body, n, now);
    if (res == P2_ROOM_CUT) return;
    old = find(t, r->rid);
    if (res == P2_ROOM_BIG) {       /* more than is kept (p2_room_wire.h): its host is heard, the room stands */
        if (old && same(old->host, from)) old->heard = now;
        return;
    }
    memcpy(me, self(t)->hid, HID);
    mine = is_mine(t, r->rid);
    if (same(r->host, from)) p2_vers_heard(&t->vers, now, from, r->game);
    if (!same(r->host, from) && (!old || !same(old->host, from))) return;   /* only the host sends its room (or hands it on) */
    if (old && !same(from, old->host)) {
        int       here = same(old->host, me) || host_here(t, now, old);
        uint8_t   were[P2_ROOM_MEMBERS][HID];
        int       nxt;
        for (i = 0; i < old->n_members; i++) memcpy(were[i], id_at(t, old->members[i]), HID);
        nxt = here ? -1 : next_host(t, (const uint8_t (*)[HID])were, old->n_members, old->host,
                                    mine ? t->passed : NULL);
        if (r->ver <= old->ver || nxt < 0 || !same(were[nxt], from)) return;    /* Rooms._follows, h:9985 */
    }
    if (old && same(r->host, old->host) && r->ver < old->ver) {
        old->heard = now;           /* an older copy that arrived late */
        return;
    }
    if (!same(r->host, from) && !r->closed &&
        !(room_member(r, r->host) >= 0 && entry_has(t, old, r->host) && linked(t, r->host)))
        return;                     /* handed on only to a member we could hear it from */
    if (same(r->host, me) && !mine) return;
    if (room_member(r, me) >= 0 && !mine && !(t->has_joining && t->joining == r->rid && now < t->joining_until))
        not_in(t, now, r, from, old, &has_told, &told);
    if (mine && old) {
        if (r->news_seq != t->room.news_seq && r->news_len) {
            to_us(t, now, r);
        } else if (!same(r->host, old->host) && !same(r->host, me)) {
            uint8_t line[2 * P2_ROOM_NAME + 40], name[P2_ROOM_NAME];
            size_t  at = 0;
            int     m = room_member(&t->room, old->host);
            at = add(line, at, sizeof(line), name,
                     name_of(t, old->host, m < 0 ? NULL : t->room.members[m].name, m < 0 ? 0 : t->room.members[m].name_len, name));
            ADD(" is gone - ");
            m = room_member(r, r->host);
            at = add(line, at, sizeof(line), name,
                     name_of(t, r->host, m < 0 ? NULL : r->members[m].name, m < 0 ? 0 : r->members[m].name_len, name));
            ADD(" is the host now");
            tell(t, now, line, at);
        }
    }
    if (r->ended && old && t->cur.has && t->cur.rid == r->rid && t->cur.ended != r->ended && t->cur.stamp == r->ended)
        end_here(t, t->cur.sid, 0, t->cur.game, t->cur.stamp);     /* the host ended the game (h:9930) */
    if (r->closed) {
        if (old) forget(old);
        if (mine) {
            t->has_mine = 0;
            note(t, now, AEL_E_NO_ROOM);
        }
        if (t->cur.has && t->cur.rid == r->rid) unstart(t, 0);     /* the room closed */
        return;
    }
    if (!old || !same(old->host, r->host)) {
        uint32_t rid = r->rid;
        uint8_t  host[HID];
        memcpy(host, r->host, HID);
        cap_host(t, host, rid);
        old = find(t, rid);
    }
    if (!old) old = keep(t, r->rid);
    if (!old) return;
    entry_from(t, old, r, me, now);
    old->told_out = has_told ? told : P2_ROOMS_NEVER;
    if (!old->invites_us) undecline(t, r->rid);
    if (room_member(r, me) >= 0) {
        if (t->has_mine && t->mine != r->rid) {
            leave(t, now);
            (void)p2_room_unpack(r, body, n, now);      /* a room we hosted was sent from where this one was read */
        }
        /* what a room's host keeps beside a start and never sends (start_watch, h:9751): this D_ROOM may make us the
         * host of one that still loads */
        if (!t->has_mine || t->room.start.stamp != r->start.stamp) t->start_t = now;
        t->ask_t = r->has_deadline ? r->deadline : now;
        t->save_timed = t->save_said = t->has_over = 0;
        for (i = 0; i < P2_VERS_PEOPLE; i++) t->vers.man[i].silent = 0;
        t->host_asked = t->host_no = 0;
        t->has_mine = 1; t->game_t = 0;            /* joining stands: ROOMs from before the join may still say we are out */
        t->mine = r->rid;
        t->room = *r;
        memset(t->passed, 0, sizeof(t->passed));
        no_gates(t, 1);
        t->n_sat_out = t->n_away = 0;       /* a host's notes are of the room it had: this one is new (h:8802) */
        for (i = 0; i < r->n_members; i++) {    /* a member made host does not say again who reconnects (h:9944) */
            if (reconnecting(t, r->members[i].hid)) memcpy(t->away[t->n_away++], r->members[i].hid, HID);
        }
    } else if (mine) {
        t->has_mine = 0;
    }
    if (t->cur.has && t->cur.rid == r->rid) {
        const p2_room_start_t *st = &r->start;
        t->cur.ended = r->ended;
        t->cur.has_expires = r->has_expires;
        t->cur.expires = r->expires;
        if (!is_mine(t, r->rid) || st->stamp != t->cur.stamp || !included(st, me)) unstart(t, is_mine(t, r->rid));
        else if (r->phase == P2_PH_IDLE) unstart(t, 1);            /* the game is over, or the start cancelled */
        else t->part->ls_sync(t->part->ctx, st);
    }
    maybe_start(t, now, r);
}

/* Rooms._on_no, h:10013. */
static void on_no(p2_rooms_t *t, uint64_t now, const uint8_t *from, const uint8_t *body, size_t n)
{
    p2_room_entry_t *e;
    unsigned         i;
    int              why;
    if (n < 6) return;
    if (body[4] == P2_RQ_ASK) {         /* noted only: our player sees nothing of it */
        e = find(t, get32(body));
        if (e && is_mine(t, e->rid) && same(e->host, from)) t->host_no = now;
        return;
    }
    for (i = 0; i < t->n_req_to; i++) {
        if (same(t->req_to[i].hid, from) && now < t->req_to[i].until) break;
    }
    if (i == t->n_req_to) return;       /* no request of ours to it is out */
    e = find(t, get32(body));
    if (body[4] == P2_RQ_JOIN && t->has_joining && t->joining == get32(body) && e && same(e->host, from)) t->has_joining = 0;
    note(t, now, body[5]);
    if (body[5] == AEL_E_DISC && is_mine(t, get32(body)) && (why = gate(t, now, self(t)->hid)) != 0)
        tell_own(t, now, &t->room, why);
}

/* Rooms._on_req, h:9811, of a room we do not host: refused, twice (Rooms._no, h:9884). */
static void on_req(p2_rooms_t *t, uint64_t now, const uint8_t *from, const uint8_t *body, size_t n)
{
    p2_room_entry_t *e;
    if (n < 6) return;
    e = find(t, get32(body));
    if (e && is_me(t, e->host)) host_req(t, now, from, body, n);
    else if (body[4] != P2_RQ_LEAVE) refuse(t, from, body, AEL_E_NO_ROOM);
}

void p2_rooms_dgram(p2_rooms_t *t, uint64_t now, const uint8_t from[P2_RW_HID], uint8_t type, const uint8_t *body,
                    size_t n)
{
    if (type == P2_D_ROOM) on_room(t, now, from, body, n);
    else if (type == P2_D_PICK) p2_vers_on_pick(&t->vers, from, body, n);
    else if (type == P2_D_DISC) p2_vers_on_disc(&t->vers, from, body, n);
    else if (type == P2_D_ROOM_REQ) on_req(t, now, from, body, n);
    else if (type == P2_D_ROOM_NO) on_no(t, now, from, body, n);
}

/* ---- every second or so (Rooms.tick, h:10069) ---- */

/* Rooms._watch_ask, h:10414: our seat request, told when the host ignores it, withdrawn when it goes unanswered. */
static void watch_ask(p2_rooms_t *t, uint64_t now)
{
    const p2_room_t *r = &t->room;
    const uint8_t   *me = self(t)->hid;
    uint8_t          line[40], num[3];
    size_t           at = 0, nn = 0;
    unsigned         p = t->asked_seat + 1u, i, asking = 0;
    if (!t->has_mine || r->rid != t->asked_rid || is_me(t, r->host) || seat_of(r, me) == t->asked_seat) {
        t->has_asked = 0;
        return;
    }
    for (i = 0; i < r->n_requests; i++) asking |= (unsigned)same(r->requests[i].hid, me);
    if (p >= 100) num[nn++] = (uint8_t)('0' + p / 100);
    if (p >= 10) num[nn++] = (uint8_t)('0' + p / 10 % 10);
    num[nn++] = (uint8_t)('0' + p % 10);
    if (asking) {
        t->asked_seen = 1;
        if (now - t->asked_t >= P2_ROOM_REQ_WAIT_US) {
            t->has_asked = 0;
            req(t, now, r->host, r->rid, r->game, P2_RQ_REQUEST, P2_SEAT_NONE);
            ADD("No answer from the host for P");
            at = add(line, at, sizeof(line), num, nn);
            tell(t, now, line, at);
        }
    } else if (t->asked_seen) {
        t->has_asked = 0;
        ADD("The host did not give you P");
        at = add(line, at, sizeof(line), num, nn);
        tell(t, now, line, at);
    } else if (now - t->asked_t >= P2_ROOM_REQ_WAIT_US) {
        t->has_asked = 0;
    }
}

static void succeed(p2_rooms_t *t, uint64_t now, p2_room_entry_t *e);

/* Rooms._tell_gate: our player hears what keeps it from a seat; a room whose host's helper checks nobody is left. */
static void tell_gate(p2_rooms_t *t, uint64_t now)
{
    p2_vers_t *v = &t->vers;
    p2_room_t *r = &t->room;
    int        why;
    if (r->playing) return;
    if (p2_vers_host_old(v, now, r->host, r->game) > 0) {
        leave_old_host(t, now);
        return;
    }
    why = gate(t, now, self(t)->hid);
    if (why > 0 && !(v->told_why == why && v->told_rid == r->rid && v->told_game == r->game)) tell_own(t, now, r, why);
    v->told_why = (int8_t)(why > 0 ? why : 0);
    v->told_rid = r->rid;
    v->told_game = r->game;
}

void p2_rooms_tick(p2_rooms_t *t, uint64_t now)
{
    p2_room_entry_t *e = NULL, *nx;
    const p2_self_t *me;
    unsigned         i;
    for (e = next_kept(t, NULL); e; e = nx) {
        nx = next_kept(t, e);
        if (is_me(t, e->host)) {
            if (is_mine(t, e->rid)) host_tick(t, now);
            continue;
        }
        me = self(t);
        if (is_mine(t, e->rid) && (e->phase == P2_PH_LOADING || e->phase == P2_PH_WAITING) && t->room.start.stamp &&
            me->ls_active && me->ls_sid == t->room.start.sid) {     /* our own game runs, though no room said so yet */
            t->room.phase = e->phase = P2_PH_PLAYING;
            t->room.playing = e->playing = 1;
        }
        if (t->cur.has && t->cur.rid == e->rid && (e->phase == P2_PH_LOADING || e->phase == P2_PH_WAITING) &&
            t->cur.has_expires && now >= t->cur.expires + P2_ROOM_LOST_US)
            unstart(t, 0);                                 /* the start lapsed (h:10116) */
        if (host_here(t, now, e)) {
            if (is_mine(t, e->rid)) ask_for_room(t, now, e);
            continue;
        }
        if (!is_mine(t, e->rid)) forget(e);             /* its host is gone */
        else succeed(t, now, e);
    }
    p2_vers_tick(&t->vers, t->has_mine ? &t->room : NULL);
    p2_vers_send(&t->vers, now, t->has_mine ? &t->room : NULL, NULL, 0);
    if (t->has_mine) tell_gate(t, now);
    me = self(t);
    if (t->has_mine && me->no_games) {                  /* our player hears why it is not counted (h:10160) */
        if (!(t->told_none && t->told_rid == t->room.rid && t->told_game == t->room.game && t->told_why == me->no_games)) {
            const char *text = why_me(t);
            t->told_rid = t->room.rid;
            t->told_game = t->room.game;
            t->told_why = me->no_games;
            t->told_none = 1;
            tell(t, now, (const uint8_t *)text, strlen(text));
        }
    } else {
        t->told_none = 0;
    }
    for (i = 0; i < P2_ROOMS_STARTS; i++) {             /* who played is kept for the starts that stand (h:10171) */
        p2_rooms_start_t *s = &t->starts[i];
        const p2_room_entry_t *room = s->used ? find(t, s->rid) : NULL;
        if (!room || !s->stamp || room->phase == P2_PH_IDLE) memset(s->played, 0, sizeof(s->played));
    }
    if (t->has_mate && !me->want) t->has_mate = 0;
    if (t->has_asked) watch_ask(t, now);
}

/* ---- what the console is shown ---- */

/* Rooms.listed, h:9165: ours first, then the ones that invited us, then by host name. */
static int before(p2_rooms_t *t, const p2_room_entry_t *a, const uint8_t *ka, unsigned na, const p2_room_entry_t *b)
{
    int      am = !is_mine(t, a->rid), bm = !is_mine(t, b->rid), ai = !invited(t, a), bi = !invited(t, b), c;
    uint8_t  kb[P2_ROOM_NAME];
    unsigned nb;
    if (am != bm) return am < bm;
    if (ai != bi) return ai < bi;
    nb = name_of(t, b->host, b->host_name, b->host_name_len, kb);
    c = memcmp(ka, kb, na < nb ? na : nb);
    if (c) return c < 0;
    if (na != nb) return na < nb;
    return a->rid < b->rid;
}

static void put_in_order(p2_rooms_t *t)
{
    p2_room_entry_t *e = NULL;
    unsigned         n = 0, i;
    while ((e = next_kept(t, e)) != NULL) {     /* each host's name as shown is asked for in the order kept: a name
                                                 * shown with id bytes gets them when it is first asked for */
        uint8_t name[P2_ROOM_NAME];
        (void)name_of(t, e->host, e->host_name, e->host_name_len, name);
        t->order[n++] = (uint8_t)(e - t->e);
    }
    for (i = 1; i < n; i++) {           /* each into its place among those before it, found by halving */
        uint8_t  x = t->order[i], key[P2_ROOM_NAME];
        unsigned lo = 0, hi = i, j;
        unsigned len = name_of(t, t->e[x].host, t->e[x].host_name, t->e[x].host_name_len, key);
        while (lo < hi) {
            unsigned mid = (lo + hi) / 2;
            if (before(t, &t->e[x], key, len, &t->e[t->order[mid]])) hi = mid;
            else lo = mid + 1;
        }
        for (j = i; j > lo; j--) t->order[j] = t->order[j - 1];
        t->order[lo] = x;
    }
    t->n_order = (uint8_t)n;
}

int p2_rooms_row(p2_rooms_t *t, unsigned i, ael_rooms_row_t *out)
{
    p2_room_entry_t *e;
    unsigned         k;
    int              host;
    if (!i) put_in_order(t);
    if (i >= t->n_order) return 0;
    e = &t->e[t->order[i]];
    memset(out, 0, sizeof(*out));
    out->handle = handle_of(t, e);
    out->flags = (uint8_t)((e->is_private ? P2_RF_PRIVATE : 0) | (e->playing ? P2_RF_PLAYING : 0) |
                           (is_mine(t, e->rid) ? P2_RF_MINE : 0) | (is_me(t, e->host) ? P2_RF_HOST : 0) |
                           (invited(t, e) ? P2_RF_INVITED : 0));
    out->game = e->game;
    out->seats = e->n_seats;
    out->taken = e->taken;
    out->members = e->n_members;
    host = idx_of(t, e->host);
    out->host = host < 0 ? 0xFF : (uint8_t)host;
    for (k = 0; k < e->n_members && out->n_idx < AEL_ROOM_MEMBERS; k++) {
        int x = idx_of(t, id_at(t, e->members[k]));
        if (x >= 0) out->idx[out->n_idx++] = (uint8_t)x;
    }
    out->name_len = name_of(t, e->host, e->host_name, e->host_name_len, out->name);
    return 1;
}

/* Rooms.used, h:9194: the seats the room's game uses. */
static unsigned used(const p2_room_t *r)
{
    p2_room_game_t g;
    if (!r->game) return r->n_seats;
    p2_room_game(r->title, r->title_len, r->game, &g);
    return r->n_seats < g.seats ? r->n_seats : g.seats;
}

/* Rooms._seat_shown, h:10830: -1 watching. */
static int seat_shown(const p2_room_t *r, const p2_view_t *v, int s)
{
    return v->pings && s >= 0 && (unsigned)s >= used(r) ? -1 : s;
}

static int no_games(const p2_rooms_t *t, const uint8_t *hid)
{
    p2_peer_t p;
    if (is_me(t, hid)) return self(t)->no_games;
    return peer(t, hid, &p) ? p.no_games : 0;
}

static uint32_t sum_of(uint32_t h, const void *p, size_t n)         /* FNV-1a */
{
    const uint8_t *b = (const uint8_t *)p;
    while (n--) h = (h ^ *b++) * 16777619u;
    return h;
}

/* Rooms._needs, h:9260: the line while our player waits alone for others in a room with a game picked. */
static size_t needs(p2_rooms_t *t, uint64_t now, uint8_t out[P2_ROOM_NEWS], uint32_t *sum)
{
    const p2_room_t *r = &t->room;
    unsigned         i, n = 0;
    gated_t          g[P2_VERS_PEOPLE];
    uint8_t          text[P2_ROOM_NEWS + 8], name[P2_ROOM_NAME];
    txt_t            x;
    int              why, titled = 0;       /* the whole line names the game */
    *sum = 2166136261u;
    if (!t->has_mine || !r->game || r->playing || r->phase != P2_PH_IDLE || r->has_count || self(t)->no_games) return 0;
    x.b = text;
    x.cap = sizeof(text);
    x.n = 0;
    if ((why = gate(t, now, self(t)->hid)) > 0) {       /* somebody's disc keeps them from a seat: that first */
        int m = room_member(r, r->host);
        titled = why == P2_G_BAD || why == P2_G_NO_STAMP || (OWN_LINE[why][0] && strchr(OWN_LINE[why][0], 2));
        own_line(t, &x, r, why, name, name_of(t, r->host, m < 0 ? NULL : r->members[m].name, m < 0 ? 0 : r->members[m].name_len, name));
    } else if (is_me(t, r->host)) {
        for (i = 0; i < P2_VERS_PEOPLE; i++) {
            const p2_vers_man_t *man = i < r->n_members ? p2_vers_man(&t->vers, r->members[i].hid, 0) : NULL;
            const char          *line;
            uint8_t              kind;
            if (!man || !man->gated) continue;
            g[n].hid = man->hid;
            g[n++].why = man->gated;
            kind = (uint8_t)(man->gated == P2_G_NO_STAMP ? P2_G_BEHIND : man->gated < 0 ? 0 : man->gated);
            line = DISC_LINE[kind][0];
            titled |= line && strchr(line, 2);
            *sum = sum_of(*sum, &kind, 1);
            if (kind == P2_G_PING) {        /* its line names both */
                uint32_t n2[2];
                n2[0] = too_far(t, r, man->hid);
                n2[1] = r->ping10;
                *sum = sum_of(*sum, n2, sizeof n2);
            }
            *sum = sum_of(*sum, name, name_of(t, man->hid, r->members[i].name, r->members[i].name_len, name));
        }
        if (n) disc_line(t, &x, r, g, n, 1);
        n = 0;
    }
    if (x.n) {
        size_t len = x.n < P2_ROOM_NEWS ? x.n : P2_ROOM_NEWS;
        memcpy(out, text, len);
        *sum = sum_of(*sum, text, len);
        if (titled) *sum = sum_of(*sum, r->title, r->title_len);
        return len;
    }
    for (i = 0; i < r->n_members; i++) {
        if (!no_games(t, r->members[i].hid) && !(r->members[i].flags & P2_M_DETACHED)) n++;
    }
    if (n >= P2_MIN_PLAYERS) return 0;
    memcpy(out, r->title, r->title_len);
    memcpy(out + r->title_len, " needs 2 players", 16);
    *sum = sum_of(*sum, out, r->title_len + 16u);
    return r->title_len + 16u;
}

/* Rooms.tick's part for our room when its host is not heard (h:10125-10156): the next member takes it, we or
 * another; with nobody left the room is gone. */
static void succeed(p2_rooms_t *t, uint64_t now, p2_room_entry_t *e)
{
    p2_room_t *r = &t->room;
    uint8_t    members[P2_ROOM_MEMBERS][HID], old[HID], text[2 * P2_ROOM_NAME + 40];
    unsigned   i;
    txt_t      x;
    int        m = room_member(r, r->host), nxt, over;
    if (m >= 0 && t->passed[m] < 255) t->passed[m]++;
    for (i = 0; i < r->n_members; i++) memcpy(members[i], r->members[i].hid, HID);
    nxt = next_host(t, (const uint8_t (*)[HID])members, r->n_members, r->host, t->passed);
    if (nxt < 0) {
        uint32_t rid = e->rid;
        forget(e);
        t->has_mine = 0;
        if (t->cur.has && t->cur.rid == rid) unstart(t, 0);        /* the room's host is gone */
        return;
    }
    memcpy(old, r->host, HID);
    e->heard = now;
    memcpy(r->host, members[nxt], HID);
    memcpy(e->host, members[nxt], HID);
    x.b = text;
    x.cap = sizeof(text);
    x.n = 0;
    txname(t, &x, old);
    txs(&x, " is gone - ");
    if (is_me(t, r->host)) {
        txs(&x, "you are");
    } else {
        txname(t, &x, r->host);
        txs(&x, " is");
    }
    txs(&x, " the host now");
    tell(t, now, text, kept_len(&x));
    if (!is_me(t, r->host)) return;
    x.n = 0;                            /* said while the old host's name is still the room's */
    txname(t, &x, old);
    txs(&x, " is gone - game over, ");
    txname(t, &x, r->host);
    txs(&x, " hosts");
    memset(t->passed, 0, sizeof(t->passed));    /* we host it now, without the old host */
    t->n_sat_out = t->n_away = 0;
    if (m >= 0) {                       /* m: the old host's place, when it was a member of its room */
        for (i = (unsigned)m; i + 1 < r->n_members; i++) r->members[i] = r->members[i + 1];
        r->n_members--;
    }
    for (i = 0; i < r->n_seats; i++) {
        if (same(r->seats[i].hid, old)) memset(&r->seats[i], 0, sizeof(r->seats[i]));
    }
    drop_request(r, old);
    r->has_count = 0;                   /* the old host's countdown: the new host starts again */
    no_gates(t, 1);
    t->has_over = 0;                    /* a game of this room was never seen over here */
    if (r->phase == P2_PH_LOADING || r->phase == P2_PH_WAITING) cancel(t, now, 0);
    over = r->phase == P2_PH_PLAYING && r->start.stamp;
    /* a relay game the host only watched runs on between its two seats */
    if (over && r->start.kind != P2_K_LOCKSTEP && in_list((const uint8_t (*)[HID])r->start.plays, r->start.n_plays, old) < 0)
        over = 0;
    if (over) {                         /* its game ends for everyone */
        r->ended = r->start.stamp;
        say(t, now, &x, 0);
        set_phase(t, now, P2_PH_IDLE);
    }
    fill(t, now);
    changed(t, now);
    if (over) {
        end_here(t, r->start.sid, r->start.kind, r->start.game, r->start.stamp);
        send_room(t, now);
        send_room(t, now);
    }
}

/* Rooms.news_now, h:9276, as the console reads it. */
static void news_now(p2_rooms_t *t, uint64_t now, ael_room_t *out)
{
    uint8_t  need[P2_ROOM_TITLE + 16];
    uint32_t sum;
    size_t   n;
    out->news_seq = 0;
    out->news_len = 0;
    if (t->news_seq && (t->news_inf || now < t->news_until)) {
        out->news_seq = t->news_seq;
        out->news_len = t->news_len;
        memcpy(out->news, t->news, t->news_len);
        return;
    }
    n = needs(t, now, need, &sum);
    if (!n) {
        t->has_need = 0;
        return;
    }
    if (!t->has_need || t->need_sum != sum || t->need_seq != t->news_seq) {
        t->news_seq = (uint8_t)(t->news_seq % 255 + 1);    /* one sequence per appearance, from the news' counter */
        t->news_len = 0;
        t->news_inf = 0;
        t->news_until = 0;
        t->has_need = 1;
        t->need_seq = t->news_seq;
        t->need_sum = sum;
    }
    out->news_seq = t->news_seq;
    out->news_len = (uint8_t)n;
    memcpy(out->news, need, n);
}

/* The member rows' ids in the rows' order: the seated by seat, then the others as they joined. */
static unsigned row_ids(const p2_room_t *r, const uint8_t *ids[P2_ROOM_SEATS + P2_ROOM_MEMBERS])
{
    unsigned i, n = 0;
    for (i = 0; i < r->n_seats; i++) {
        if (seat_taken(r, i)) ids[n++] = r->seats[i].hid;
    }
    for (i = 0; i < r->n_members; i++) {
        if (seat_of(r, r->members[i].hid) < 0) ids[n++] = r->members[i].hid;
    }
    return n;
}

/* Rooms.game_news, h:9775. */
void p2_rooms_game_news(p2_rooms_t *t, uint64_t now, const uint8_t *text, size_t n)
{
    if (t->has_mine && is_me(t, t->room.host)) {
        uint8_t buf[P2_ROOM_NEWS];
        txt_t   x;
        x.b = buf;
        x.cap = sizeof(buf);
        x.n = n;
        memcpy(buf, text, kept_len(&x));
        say(t, now, &x, 0);
        changed(t, now);
    }
    tell(t, now, text, n);
}

/* Rooms._tell (h:10150): our own player reads it, nobody else. */
void p2_rooms_tell(p2_rooms_t *t, uint64_t now, const char *text) { tell(t, now, (const uint8_t *)text, strlen(text)); }

/* Our room's side of the pick list (Helper.room_rows, h:13064). */
int p2_rooms_mine_member(const p2_rooms_t *t, unsigned i, uint8_t hid[P2_RW_HID])
{
    if (!t->has_mine || i >= t->room.n_members) return 0;
    memcpy(hid, t->room.members[i].hid, HID);
    return 1;
}

uint8_t p2_rooms_game_flags(const p2_rooms_t *t, uint32_t game)
{
    const p2_room_t *r = &t->room;
    uint8_t          fl = 0x04;         /* GAME_PLAYABLE until a member that counts lacks it */
    unsigned         i;
    if (!t->has_mine) return 0;
    if (has_game(t, self(t)->hid, game)) fl |= 0x01;            /* GAME_HERE */
    for (i = 0; i < r->n_members; i++) {
        const uint8_t *h = r->members[i].hid;
        int            has = has_game(t, h, game);
        if (has && !is_me(t, h)) fl |= 0x02;                    /* GAME_THEIRS */
        if (!has && !no_games(t, h)) fl &= (uint8_t)~0x04;
    }
    return fl;
}

int p2_rooms_room(p2_rooms_t *t, const p2_view_t *v, uint64_t now, ael_room_t *out)
{
    const p2_room_t *r = &t->room;
    const uint8_t   *ids[P2_ROOM_SEATS + P2_ROOM_MEMBERS];
    p2_room_entry_t *e;
    unsigned         i, n;
    int              x;
    memset(out, 0, sizeof(*out));
    out->note = t->note_inf || now < t->note_until ? t->note : 0;
    t->shown = now;                     /* the member rows that follow are of this moment */
    out->my_seat = P2_SEAT_NONE;
    out->next = 0xFF;
    e = t->has_mine ? find(t, t->mine) : NULL;
    if (!e) {                           /* Rooms.room_head and room_tail of no room, h:10835, h:10855 */
        news_now(t, now, out);
        return 0;
    }
    out->handle = handle_of(t, e);
    out->flags = (uint8_t)((r->is_private ? P2_RF_PRIVATE : 0) | (r->playing ? P2_RF_PLAYING : 0) | P2_RF_MINE |
                           (is_me(t, r->host) ? P2_RF_HOST : 0));
    out->game = r->game;
    out->seats = r->n_seats;
    x = seat_shown(r, v, seat_of(r, self(t)->hid));
    out->my_seat = x < 0 ? P2_SEAT_NONE : (uint8_t)x;
    x = idx_of(t, r->host);
    out->host = x < 0 ? 0xFF : (uint8_t)x;
    news_now(t, now, out);
    {
        uint8_t members[P2_ROOM_MEMBERS][HID];
        for (i = 0; i < r->n_members; i++) memcpy(members[i], r->members[i].hid, HID);
        x = next_host(t, (const uint8_t (*)[HID])members, r->n_members, r->host, t->passed);
        if (x >= 0) x = idx_of(t, members[x]);
        out->next = x < 0 ? 0xFF : (uint8_t)x;
    }
    out->phase = r->phase;
    out->used = (uint8_t)(r->game ? used(r) : P2_ROOM_SEATS);
    out->dmode = r->dmode;
    if (!r->n_line && !r->n_ready && !v->pings) return 1;
    n = row_ids(r, ids);
    if (n > P2_ROOM_MEMBERS) n = P2_ROOM_MEMBERS;
    out->n_line = (uint8_t)n;
    for (i = 0; i < n; i++) out->line[i] = (uint8_t)(in_list(r->line, r->n_line, ids[i]) + 1);
    out->n_ping = (uint8_t)(n < AEL_ROOM_PINGS ? n : AEL_ROOM_PINGS);
    for (i = 0; i < out->n_ping; i++) {
        p2_peer_t p;
        out->ping[i] = !is_me(t, ids[i]) && peer(t, ids[i], &p) && p.state == P2_PEER_LINKED ? p.rtt_ms : P2_PING_UNKNOWN;
    }
    out->n_ready = (uint8_t)n;
    for (i = 0; i < n; i++) {
        if (in_list(r->ready, r->n_ready, ids[i]) >= 0) out->ready_mask = (uint16_t)(out->ready_mask | (1u << i));
    }
    out->start_ms = (uint16_t)p2_room_count_ms(r, now);
    return r->n_line || r->n_ready ? 2 : 1;
}

static uint8_t view_handle(void *ctx, uint32_t rid)
{
    p2_rooms_t      *t = ctx;
    p2_room_entry_t *e = find(t, rid);
    return e ? handle_of(t, e) : 0;
}

static int view_room_of(void *ctx, const uint8_t hid[P2_HID], p2_room_fact_t *out) { return p2_rooms_room_of(ctx, hid, out); }
static int view_mate(void *ctx, uint8_t hid[P2_HID]) { return p2_rooms_mate(ctx, hid); }

int p2_rooms_member(p2_rooms_t *t, const p2_view_t *v, unsigned i, ael_member_t *out)
{
    const p2_room_t *r = &t->room;
    const uint8_t   *ids[P2_ROOM_SEATS + P2_ROOM_MEMBERS], *hid;
    unsigned         n, k;
    int              x, m;
    if (!t->has_mine) return 0;
    n = row_ids(r, ids);
    memset(out, 0, sizeof(*out));
    out->req = P2_SEAT_NONE;
    if (i < n) {
        hid = ids[i];
        x = seat_shown(r, v, seat_of(r, hid));
        out->seat = x < 0 ? P2_SEAT_NONE : (uint8_t)x;
        m = room_member(r, hid);
        out->flags = m < 0 ? 0 : r->members[m].flags;
    } else if (i - n < r->n_invites) {
        hid = r->invites[i - n];
        out->seat = P2_SEAT_INVITED;
        m = room_member(r, hid);
    } else {
        return 0;
    }
    x = idx_of(t, hid);
    out->idx = x < 0 ? 0xFF : (uint8_t)x;
    for (k = 0; k < r->n_requests; k++) {
        if (same(r->requests[k].hid, hid)) out->req = r->requests[k].v;
    }
    if (v->status) {                    /* an older reader takes this byte as the name's length */
        p2_rooms_view_t view;
        uint8_t         where;
        uint32_t        game;
        view.ctx = t;
        view.room_of = view_room_of;
        view.mate = view_mate;
        view.handle = view_handle;
        p2_people_status(t->links, &view, hid, 1, &where, &game);
        out->status = (uint8_t)((where == P2_W_WITH_OTHER ? P2_W_PLAYING : where) | 
                                p2_vers_status(&t->vers, t->shown, r, hid, too_far(t, r, hid) != 0));
    }
    out->name_len = name_of(t, hid, m < 0 ? NULL : r->members[m].name, m < 0 ? 0 : r->members[m].name_len, out->name);
    return 1;
}

void p2_rooms_read(p2_rooms_t *t, uint64_t now)         /* Rooms.room_body's marks, h:10867 */
{
    t->news_held = 0;
    if (t->news_inf) {
        t->news_inf = 0;
        t->news_until = now + P2_ROOM_NEWS_US;
    }
    if (t->note_inf) {
        t->note_inf = 0;
        t->note_until = now + P2_ROOM_NOTE_US;
    }
}

uint32_t p2_rooms_small_for(p2_rooms_t *t, uint64_t now, const uint8_t hid[P2_RW_HID])
{
    p2_room_fact_t in;
    if (!p2_rooms_room_of(t, hid, &in)) return 0;
    if (!t->has_mine || in.rid != t->room.rid) return in.game;
    return t->game_t && now - t->game_t < P2_ROOM_INFO_US ? 0 : t->room.game;     /* so soon after a pick: the game before */
}

int p2_rooms_room_of(p2_rooms_t *t, const uint8_t hid[P2_RW_HID], p2_room_fact_t *out)   /* Rooms.room_of, h:9186 */
{
    p2_room_entry_t *e = NULL;
    while ((e = next_kept(t, e)) != NULL) {
        const p2_rooms_start_t *s;
        int k = entry_place(t, e, hid);
        if (k < 0) continue;
        s = start_of(t, e->rid);
        memset(out, 0, sizeof(*out));
        out->rid = e->rid;
        out->handle = e->handle;
        out->game = e->game;
        out->phase = e->phase;
        if (s && s->stamp) {
            out->has_start = 1;
            out->start_game = s->game;
            out->included = (uint8_t)(s->in_start >> k & 1);
            out->played = (uint8_t)(s->played[e->members[k] >> 3] >> (e->members[k] & 7) & 1);
        }
        return 1;
    }
    return 0;
}

void p2_rooms_peer_linked(p2_rooms_t *t, const uint8_t hid[P2_RW_HID])
{
    unsigned i;
    for (i = 0; i < P2_ROOMS_CTRS; i++) {
        if (t->ctr[i].used && same(t->ctr[i].hid, hid)) t->ctr[i].used = 0;
    }
}

void p2_rooms_part(p2_rooms_t *t, const p2_part_if_t *part) { t->part = part; }

void p2_rooms_note_play(p2_rooms_t *t, const uint8_t hid[P2_RW_HID])
{
    p2_room_entry_t *e = NULL;
    while ((e = next_kept(t, e)) != NULL) {         /* Rooms.room_of: the first room it is in */
        p2_rooms_start_t *s;
        int k = entry_place(t, e, hid);
        if (k < 0) continue;
        s = start_of(t, e->rid);
        if (s && s->stamp) s->played[e->members[k] >> 3] = (uint8_t)(s->played[e->members[k] >> 3] | 1u << (e->members[k] & 7));
        return;
    }
}

int p2_rooms_cur(const p2_rooms_t *t, uint32_t out[4])
{
    if (!t->cur.has) return 0;
    out[0] = t->cur.rid;
    out[1] = t->cur.stamp;
    out[2] = t->cur.game;
    out[3] = t->cur.sid;
    return 1;
}

int p2_rooms_mate(const p2_rooms_t *t, uint8_t hid[P2_RW_HID])
{
    if (!t->has_mate) return 0;
    memcpy(hid, t->mate, HID);
    return 1;
}

void p2_rooms_init(p2_rooms_t *t, const p2_links_if_t *links, p2_people_t *people)
{
    memset(t, 0, sizeof(*t));
    t->links = links;
    p2_vers_init(&t->vers, links);
    t->people = people;
    t->next_handle = 1;
}

void p2_rooms_scratch(p2_rooms_t *t, p2_rooms_io_t *io)
{
    t->io = io;
}
