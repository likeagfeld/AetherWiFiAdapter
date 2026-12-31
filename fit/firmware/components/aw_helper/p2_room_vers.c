/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: which version of the room's game each player would play. See p2_room_vers.h. */
#include <string.h>

#include "p2_crypto.h"
#include "p2_room_vers.h"
#ifdef P2_ROOM_PROGS_TEST      /* the tests: the same list and two made-up games (gen_vers.py --test-table) */
#include P2_ROOM_PROGS_TEST
#else
#include "p2_room_progs_table.h"
#endif

#define HID    8
#define N_PROG (sizeof(PROGS) / sizeof(PROGS[0]))
#define L_PRESENT 0x02
#define L_LOADING 0x08

static uint32_t rd(const uint8_t *b) { return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]; }
static void     wr(uint8_t *b, uint32_t x) { b[0] = (uint8_t)(x >> 24); b[1] = (uint8_t)(x >> 16); b[2] = (uint8_t)(x >> 8); b[3] = (uint8_t)x; }
static int      same(const uint8_t *a, const uint8_t *b) { return !memcmp(a, b, HID); }
static int      eq(p2_sums_t a, p2_sums_t b) { return a.files == b.files && a.whole == b.whole; }
static uint32_t ms(uint64_t now) { return (uint32_t)(now / 1000); }
static const p2_self_t *self(const p2_vers_t *v) { return v->links->self(v->links->ctx); }
static const p2_peer_t *peer(const p2_vers_t *v, const uint8_t *hid) { return v->links->peer_by_hid(v->links->ctx, hid); }
static int      is_me(const p2_vers_t *v, const uint8_t *hid) { return same(self(v)->hid, hid); }

void p2_vers_init(p2_vers_t *v, const p2_links_if_t *links)
{
    memset(v, 0, sizeof(*v));
    v->links = links;
}

/* ---- the list ---- */

/* The game's rows [first, first + n), in the list's order: the oldest first. */
static unsigned rows(uint32_t game, unsigned *first)
{
    unsigned i, n = 0;
    for (i = 0; i < N_PROG && PROGS[i].game != game; i++) {}
    *first = i;
    while (i + n < N_PROG && PROGS[i + n].game == game) n++;
    return n;
}

int p2_vers_listed(uint32_t game)
{
    unsigned at;
    return rows(game, &at) != 0;
}

int p2_vers_choice(uint32_t game)
{
    unsigned at, i, n = rows(game, &at);
    for (i = 1; i < n; i++) {
        if (PROGS[at + i].prog != PROGS[at].prog) return 1;
    }
    return 0;
}

static int row(uint32_t game, p2_sums_t s)      /* its place among the game's, -1: a disc not on the list */
{
    unsigned at, i, n = rows(game, &at);
    for (i = 0; i < n; i++) {
        if (PROGS[at + i].files == s.files && PROGS[at + i].whole == s.whole) return (int)i;
    }
    return -1;
}

static int state(uint32_t game, int at)         /* 0 retired, 1 fine, 2 the newest */
{
    unsigned first;
    (void)rows(game, &first);
    return PROGS[first + (unsigned)at].state;
}

/* ---- who is kept ---- */

p2_vers_man_t *p2_vers_man(p2_vers_t *v, const uint8_t hid[8], int make)
{
    unsigned i, spare = P2_VERS_PEOPLE;
    for (i = 0; i < P2_VERS_PEOPLE; i++) {
        if (v->man[i].used && same(v->man[i].hid, hid)) return &v->man[i];
    }
    if (!make) return NULL;
    for (i = 0; i < P2_VERS_PEOPLE && v->man[i].used; i++) {
        const p2_vers_man_t *m = &v->man[i];    /* nothing but an old disc's sums, of nobody in our room: may go */
        if (spare == P2_VERS_PEOPLE && !m->waits && !m->silent && !m->benched && !m->gated && !m->claim.files) spare = i;
    }
    if (i == P2_VERS_PEOPLE) i = spare;
    if (i == P2_VERS_PEOPLE) i = v->next_man++ % P2_VERS_PEOPLE;
    memset(&v->man[i], 0, sizeof(v->man[i]));
    memcpy(v->man[i].hid, hid, HID);
    v->man[i].used = 1;
    return &v->man[i];
}

static p2_vers_peer_t *of_peer(p2_vers_t *v, const uint8_t *hid, int make)
{
    static const uint8_t none[HID];
    unsigned             i, spare = P2_VERS_PEERS;
    for (i = 0; i < P2_VERS_PEERS; i++) {
        if (same(v->peer[i].hid, hid)) return &v->peer[i];
        if (spare == P2_VERS_PEERS && (same(v->peer[i].hid, none) || !peer(v, v->peer[i].hid))) spare = i;
    }
    if (!make || same(hid, none)) return NULL;
    i = spare < P2_VERS_PEERS ? spare : v->next_peer++ % P2_VERS_PEERS;
    memset(&v->peer[i], 0, sizeof(v->peer[i]));
    memcpy(v->peer[i].hid, hid, HID);
    return &v->peer[i];
}

void p2_vers_gone(p2_vers_t *v, const uint8_t hid[8])
{
    p2_vers_peer_t *p = of_peer(v, hid, 0);
    if (p) memset(p, 0, sizeof(*p));
}

/* What was said of that player's disc before: wrong (its disc then sent another pair than reported), loaded. */
static int was_wrong(p2_vers_t *v, const uint8_t *hid, uint32_t game, p2_sums_t *out)
{
    p2_vers_man_t *m = p2_vers_man(v, hid, 0);
    if (!m || !m->wrong.files || m->wrong_game != game) return 0;
    *out = m->wrong;
    return 1;
}

static void not_wrong(p2_vers_t *v, const uint8_t *hid)
{
    p2_vers_man_t *m = p2_vers_man(v, hid, 0);
    if (m) memset(&m->wrong, 0, sizeof(m->wrong));
}

static int was_loaded(p2_vers_t *v, const uint8_t *hid, uint32_t game, p2_sums_t *out)
{
    p2_vers_man_t *m = p2_vers_man(v, hid, 0);
    if (!m || !m->loaded.files || m->loaded_game != game) return 0;
    *out = m->loaded;
    return 1;
}

/* ---- our own console ---- */

/* The game and the pair of a disc's 64-byte stamp; 0: something is wrong with it and no part of it is used. */
static int stamp(const uint8_t *f, uint32_t *game, p2_sums_t *s)
{
    static const uint8_t head[8] = { 'A', 'O', 'I', 'D', 0, 1, 0, 60 };
    if (memcmp(f, head, sizeof(head)) || rd(f + 60) != p2_crc32(f, 60, 0)) return 0;
    *game = rd(f + 8);
    s->files = rd(f + 12);
    s->whole = rd(f + 16);
    return *game && s->files && s->whole;
}

static int report_of(const p2_vers_t *v, uint32_t game)
{
    int i;
    for (i = 0; i < P2_VERS_REPORTS; i++) {
        if (v->report[i].game == game) return i;
    }
    return -1;
}

int p2_vers_report(p2_vers_t *v, const uint8_t *b)
{
    uint8_t   st = b[0];
    uint32_t  game = rd(b + 1), of = 0;
    p2_sums_t s = { 0, 0 };
    int       at;
    v->menu_reports = 1;
    if (st > P2_PK_NO_GAME || (st == P2_PK_OK && (!stamp(b + 5, &of, &s) || of != game))) st = P2_PK_NO_STAMP;
    if (st != P2_PK_OK) s.files = s.whole = 0;
    if (!p2_vers_listed(game)) return 0;
    at = report_of(v, game);
    if (at < 0) {
        at = report_of(v, 0);
        if (at < 0) at = v->next_report++ % P2_VERS_REPORTS;
    }
    v->report[at].game = game;
    v->report[at].status = st;
    v->report[at].pair = s;
    return 1;
}

void p2_vers_menu_silent(p2_vers_t *v) { v->menu_reports = 2; }

int p2_vers_hello(p2_vers_t *v, uint32_t game, uint32_t files, uint32_t whole)
{
    p2_sums_t      s, was;
    int            at, send = 0;
    p2_vers_man_t *m;
    if (!game) return 0;                /* the lobby or a menu: no game's disc */
    s.files = files;
    s.whole = whole;
    if (p2_vers_listed(game) && files) {        /* disc_said, h:9368 */
        at = report_of(v, game);
        if (v->cur_game == game && v->has_claim && v->claim.files && !eq(v->claim, s)) {
            m = p2_vers_man(v, self(v)->hid, 1);
            m->wrong_game = game;
            m->wrong = v->claim;
            send = 1;
        } else if (!v->cur_game && at >= 0 && !(v->report[at].status == P2_PK_OK && eq(v->report[at].pair, s)) &&
                   !was_wrong(v, self(v)->hid, game, &was)) {
            memset(&v->report[at], 0, sizeof(v->report[at]));
        }
    }
    if (v->disc_game != game || !eq(v->disc, s)) {
        v->disc_game = game;
        v->disc = s;
        if (!++v->gen_disc) v->gen_disc = 1;
        send |= 2;
    }
    return send;
}

int p2_vers_mine(p2_vers_t *v, uint32_t game, p2_sums_t *out)
{
    const p2_self_t *me = self(v);
    int              at = report_of(v, game);
    p2_sums_t        wrong;
    out->files = out->whole = 0;
    if (!game) return P2_PK_WAIT;
    if (was_wrong(v, me->hid, game, &wrong)) {  /* until its menu reports another disc; there is no disc file here */
        if (at < 0 || (v->report[at].status == P2_PK_OK && eq(v->report[at].pair, wrong))) return P2_PK_BAD;
        not_wrong(v, me->hid);
    } else if (v->has_claim && v->cur_game == game) {
        *out = v->claim;
        return v->claim_status;
    }
    if (at >= 0) {
        *out = v->report[at].pair;
        return v->report[at].status;
    }
    if (me->present && me->game == game && v->disc_game == game) {
        if (!v->disc.files) return P2_PK_NO_STAMP;      /* it is on that disc, which sent no checksums */
        *out = v->disc;
        return P2_PK_OK;
    }
    if (was_loaded(v, me->hid, game, out)) return P2_PK_OK;
    return v->menu_reports == 2 ? P2_PK_CANT : P2_PK_WAIT;
}

size_t p2_vers_trailer(p2_vers_t *v, uint32_t game, uint8_t out[P2_VERS_PICK_LEN])
{
    p2_sums_t s;
    if (!p2_vers_listed(game)) return 0;
    wr(out, game);
    out[4] = (uint8_t)p2_vers_mine(v, game, &s);
    wr(out + 5, s.files);
    wr(out + 9, s.whole);
    return P2_VERS_PICK_LEN;
}

/* ---- between helpers ---- */

static int pick_at(const p2_vers_peer_t *p, uint32_t game)
{
    int i;
    for (i = 0; p && i < P2_VERS_PICKS; i++) {
        if (p->game[i] == game) return i;
    }
    return -1;
}

void p2_vers_on_pick(p2_vers_t *v, const uint8_t hid[8], const uint8_t *b, size_t n)
{
    p2_vers_peer_t *p;
    p2_sums_t       s;
    uint32_t        game;
    uint8_t         st;
    int             at;
    if (n < P2_VERS_PICK_LEN) return;
    game = rd(b);
    st = b[4];
    s.files = rd(b + 5);
    s.whole = rd(b + 9);
    if (!p2_vers_listed(game) || !(p = of_peer(v, hid, 1))) return;
    if (st > P2_PK_BAD || (st == P2_PK_OK && !(s.files && s.whole))) st = P2_PK_NO_STAMP;
    if (st != P2_PK_OK) s.files = s.whole = 0;
    at = pick_at(p, game);
    if (at != 0) {                      /* the newest first; the one before it stays */
        p->game[1] = p->game[0];
        p->pair[1] = p->pair[0];
        p->status[1] = p->status[0];
    }
    p->game[0] = game;
    p->pair[0] = s;
    p->status[0] = st;
}

void p2_vers_on_disc(p2_vers_t *v, const uint8_t hid[8], const uint8_t *b, size_t n)
{
    p2_vers_peer_t *p;
    if (n < 20 || !(p = of_peer(v, hid, 1))) return;
    p->disc_game = rd(b);
    p->disc.files = rd(b + 4);
    p->disc.whole = rd(b + 8);
}

int p2_vers_of(p2_vers_t *v, const uint8_t hid[8], uint32_t game, p2_sums_t *out)
{
    const p2_peer_t *lp;
    p2_vers_peer_t  *p;
    p2_sums_t        wrong;
    int              at, st = P2_PK_NONE;
    if (is_me(v, hid)) return p2_vers_mine(v, game, out);
    out->files = out->whole = 0;
    lp = peer(v, hid);
    if (!lp) return P2_PK_NONE;
    p = of_peer(v, hid, 0);
    at = game ? pick_at(p, game) : -1;
    if (at >= 0) {
        st = p->status[at];
        *out = p->pair[at];
    }
    if (st == P2_PK_OK && was_wrong(v, hid, game, &wrong)) {
        if (eq(*out, wrong)) {
            out->files = out->whole = 0;
            return P2_PK_BAD;
        }
        not_wrong(v, hid);
    }
    if (st == P2_PK_CANT || st == P2_PK_WAIT || st == P2_PK_NONE) {
        if (p && lp->game == game && p->disc_game == game && p->disc.files) {
            *out = p->disc;
            return P2_PK_OK;
        }
        if (was_loaded(v, hid, game, out)) return P2_PK_OK;
    }
    return st;
}

void p2_vers_send(p2_vers_t *v, uint64_t now, const p2_room_t *r, const uint8_t *to, int again)
{
    uint8_t          b[P2_VERS_PICK_LEN], hid[HID];
    p2_sums_t        s;
    p2_vers_peer_t  *p;
    const p2_peer_t *lp;
    unsigned         i;
    int              st;
    if (!r || !p2_vers_trailer(v, r->game, b)) return;
    st = b[4];                          /* as the packet says it: asked again, our pick may read otherwise already */
    s.files = rd(b + 5);
    s.whole = rd(b + 9);
    if (!v->gen || v->pick.game != r->game || v->pick.status != st || !eq(v->pick.pair, s)) {
        if (!++v->gen) v->gen = 1;
        v->pick.game = r->game;
        v->pick.status = (uint8_t)st;
        v->pick.pair = s;
    }
    for (i = 0; (lp = to ? (i ? NULL : peer(v, to)) : v->links->peer_at(v->links->ctx, i)) != NULL; i++) {
        if (lp->state != P2_PEER_LINKED || !lp->sess || lp->ver < 7) continue;
        memcpy(hid, lp->hid, HID);
        p = of_peer(v, hid, 1);
        if (!p || !(again || p->sent_gen != v->gen || ms(now) - p->sent_ms >= P2_VERS_RESEND_MS)) continue;
        v->links->send(v->links->ctx, hid, P2_D_PICK, b, sizeof(b));
        p->sent_gen = v->gen;
        p->sent_ms = ms(now);
    }
}

void p2_vers_send_disc(p2_vers_t *v, uint64_t now, const uint8_t hid[8], int again)
{
    uint8_t         b[20] = { 0 };
    p2_vers_peer_t *p;
    if (!v->disc_game || !(p = of_peer(v, hid, 1))) return;
    if (!again && p->disc_gen == v->gen_disc && ms(now) - p->disc_ms < P2_VERS_RESEND_MS) return;
    wr(b, v->disc_game);
    wr(b + 4, v->disc.files);
    wr(b + 8, v->disc.whole);
    v->links->send(v->links->ctx, hid, P2_D_DISC, b, sizeof(b));
    p->disc_gen = v->gen_disc;
    p->disc_ms = ms(now);
}

/* ---- who may sit ---- */

/* That player's Saturn is on its menu, which can say what is on its card. */
static int here(p2_vers_t *v, const uint8_t *hid)
{
    const p2_peer_t *p;
    if (is_me(v, hid)) {
        const p2_self_t *me = self(v);
        return me->present && !me->loading && !me->returning && !me->game;
    }
    p = peer(v, hid);
    return p && (p->lflags & (L_PRESENT | L_LOADING)) == L_PRESENT && !p->game;
}

static void waits_of(p2_vers_t *v, const p2_room_t *r)
{
    unsigned i;
    if (v->waits_rid == r->rid && v->waits_game == r->game) return;
    for (i = 0; i < P2_VERS_PEOPLE; i++) v->man[i].waits = 0;
    v->waits_rid = r->rid;
    v->waits_game = r->game;
}

/* It has had its time to say which disc it has. */
static int late(p2_vers_t *v, uint64_t now, const p2_room_t *r, const uint8_t *hid)
{
    p2_vers_man_t *m;
    waits_of(v, r);
    m = p2_vers_man(v, hid, 1);
    if (!m->waits) {
        m->waits = 1;
        m->on_menu = m->over = 0;
        m->since_ms = ms(now);
    }
    if (!here(v, hid)) m->on_menu = 0;
    else if (!m->on_menu) {
        m->on_menu = 1;
        m->menu_ms = ms(now);
    }
    if (ms(now) - m->since_ms >= P2_VERS_MAX_MS || (m->on_menu && ms(now) - m->menu_ms >= P2_VERS_WAIT_MS)) m->over = 1;
    return m->over;
}

void p2_vers_no_answer(p2_vers_t *v, uint64_t now, const p2_room_t *r, const uint8_t hid[8])
{
    p2_vers_man_t *m;
    waits_of(v, r);
    m = p2_vers_man(v, hid, 1);
    m->waits = m->over = 1;
    m->on_menu = 0;
    m->since_ms = ms(now);
}

void p2_vers_tick(p2_vers_t *v, const p2_room_t *r)
{
    unsigned i, k;
    if (r) waits_of(v, r);
    for (i = 0; i < P2_VERS_PEOPLE; i++) {
        for (k = 0; r && k < r->n_members && !same(r->members[k].hid, v->man[i].hid); k++) {}
        if (!r || k == r->n_members) v->man[i].waits = 0;
    }
}

/* Why its own disc keeps hid from a seat, whatever the host's is. */
static int own_fault(p2_vers_t *v, uint64_t now, const p2_room_t *r, const uint8_t *hid)
{
    p2_sums_t s;
    int       st = p2_vers_of(v, hid, r->game, &s), at, choice = p2_vers_choice(r->game);
    switch (st) {
    case P2_PK_OK:
        at = row(r->game, s);
        return at >= 0 && state(r->game, at) == 0 ? P2_G_BEHIND : 0;
    case P2_PK_BAD:      return P2_G_BAD;
    case P2_PK_NO_STAMP: return P2_G_NO_STAMP;
    case P2_PK_NO_CARD:  return choice ? P2_G_NO_CARD : 0;      /* one room program is out: it can only be that one */
    case P2_PK_NO_GAME:  return P2_G_NO_GAME;
    default: break;
    }
    if (!choice) return 0;              /* a menu that cannot say sits as it always did */
    if (st == P2_PK_CANT) return P2_G_CANT;
    return !late(v, now, r, hid) ? P2_G_WAIT : st == P2_PK_NONE ? P2_G_OLD : P2_G_SILENT;
}

int p2_vers_gate(p2_vers_t *v, uint64_t now, const p2_room_t *r, const uint8_t hid[8])
{
    p2_sums_t a, b;
    int       why, x, y;
    if (!p2_vers_listed(r->game)) return 0;
    why = own_fault(v, now, r, hid);
    if (why || same(hid, r->host)) return why;
    why = own_fault(v, now, r, r->host);
    if (why) {
        return why == P2_G_WAIT ? P2_G_WAIT : why == P2_G_OLD ? P2_G_OLD_HOST :
               why == P2_G_SILENT || why == P2_G_NO_CARD ? P2_G_NO_HOST : P2_G_HOST_BEHIND;
    }
    if (p2_vers_of(v, hid, r->game, &a) != P2_PK_OK || p2_vers_of(v, r->host, r->game, &b) != P2_PK_OK || eq(a, b)) return 0;
    x = row(r->game, a);
    y = row(r->game, b);
    return x < 0 || y < 0 ? P2_G_OTHER : x < y ? P2_G_BEHIND : P2_G_HOST_BEHIND;
}

int p2_vers_host_old(p2_vers_t *v, uint64_t now, const uint8_t host[8], uint32_t game)
{
    p2_vers_peer_t *p;
    if (is_me(v, host) || !p2_vers_choice(game) || !peer(v, host)) return 0;
    p = of_peer(v, host, 0);
    if (pick_at(p, game) >= 0) return 0;
    return p && p->unpicked_n && p->unpicked_game == game && p->unpicked_n >= P2_VERS_OLD_ROOMS &&
           ms(now) - p->unpicked_ms >= P2_VERS_OLD_MS ? 1 : -1;
}

void p2_vers_heard(p2_vers_t *v, uint64_t now, const uint8_t host[8], uint32_t game)
{
    p2_vers_peer_t *p = of_peer(v, host, 1);
    if (!p) return;
    if (!p2_vers_choice(game) || pick_at(p, game) >= 0) {
        p->unpicked_n = 0;
    } else if (!p->unpicked_n || p->unpicked_game != game) {
        p->unpicked_game = game;
        p->unpicked_n = 1;
        p->unpicked_ms = ms(now);
    } else if (p->unpicked_n < 255) {
        p->unpicked_n++;
    }
}

uint8_t p2_vers_status(p2_vers_t *v, uint64_t now, const p2_room_t *r, const uint8_t hid[8], int far)
{
    p2_sums_t s;
    int       at;
    if (!p2_vers_listed(r->game)) return 0;
    at = p2_vers_of(v, hid, r->game, &s) == P2_PK_OK ? row(r->game, s) : -1;
    return (uint8_t)((far || p2_vers_gate(v, now, r, hid) > 0 ? P2_W_CANT_START : 0) |
                     (at >= 0 && state(r->game, at) != 2 ? P2_W_UPDATE : 0));
}

/* ---- a start: what the discs themselves send ---- */

static void new_discs(p2_vers_t *v, uint32_t game)
{
    unsigned i;
    for (i = 0; i < P2_VERS_PEERS; i++) {
        const p2_peer_t *lp = v->peer[i].disc_game ? peer(v, v->peer[i].hid) : NULL;
        if (lp && lp->game != game) {
            v->peer[i].disc_game = 0;
            memset(&v->peer[i].disc, 0, sizeof(v->peer[i].disc));
        }
    }
}

static void no_claims(p2_vers_t *v)
{
    unsigned i;
    for (i = 0; i < P2_VERS_PEOPLE; i++) memset(&v->man[i].claim, 0, sizeof(v->man[i].claim));
}

void p2_vers_begin(p2_vers_t *v, const p2_room_start_t *st)
{
    static const uint8_t none[HID];
    unsigned             i;
    no_claims(v);
    if (!p2_vers_listed(st->game)) return;
    for (i = 0; i < (unsigned)st->n_plays + st->n_watchers; i++) {
        const uint8_t *hid = i < st->n_plays ? st->plays[i] : st->watchers[i - st->n_plays];
        p2_sums_t      s;
        if (same(hid, none) || p2_vers_of(v, hid, st->game, &s) != P2_PK_OK) continue;
        p2_vers_man(v, hid, 1)->claim = s;
    }
    new_discs(v, st->game);
}

void p2_vers_starting(p2_vers_t *v, uint32_t game, int hosting)
{
    v->has_claim = 0;
    if (p2_vers_listed(game)) {
        p2_sums_t s;
        int       st = p2_vers_mine(v, game, &s);
        v->claim = s;
        v->claim_status = (uint8_t)st;
        v->has_claim = 1;
        new_discs(v, game);
        if (self(v)->game != game) { /* until its disc is in, what an earlier one sent does not count */
            v->disc_game = 0;
            memset(&v->disc, 0, sizeof(v->disc));
        }
    }
    if (!hosting) no_claims(v);
    v->cur_game = game;
}

void p2_vers_unstart(p2_vers_t *v) { v->cur_game = v->has_claim = 0; }

void p2_vers_forget(p2_vers_t *v, const uint8_t *hid)
{
    unsigned i;
    for (i = 0; i < P2_VERS_PEOPLE; i++) {
        if (!hid || same(v->man[i].hid, hid)) memset(&v->man[i].loaded, 0, sizeof(v->man[i].loaded));
    }
}

int p2_vers_sent(p2_vers_t *v, const uint8_t hid[8], uint32_t game, p2_sums_t *out)
{
    const p2_vers_peer_t *p;
    uint32_t              of = v->disc_game;
    out->files = out->whole = 0;
    if (is_me(v, hid)) {
        *out = v->disc;
    } else {
        p = peer(v, hid) ? of_peer(v, hid, 0) : NULL;
        if (!p) return 0;
        of = p->disc_game;
        *out = p->disc;
    }
    if (of == game && out->files) return 1;
    out->files = out->whole = 0;
    return 0;
}

int p2_vers_held(p2_vers_t *v, uint32_t game, const uint8_t hid[8])
{
    p2_sums_t            ours, s;
    const p2_vers_man_t *m;
    if (!p2_vers_listed(game)) return 0;
    if (!p2_vers_sent(v, self(v)->hid, game, &ours) || !p2_vers_sent(v, hid, game, &s) || !eq(s, ours)) return 1;
    m = p2_vers_man(v, hid, 0);
    return m && m->claim.files && !eq(m->claim, ours);
}
