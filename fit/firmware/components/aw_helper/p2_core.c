/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the built-in helper joined (p2_core.h says what). Line numbers h:N are Rudger's
 * sbhelper.py at d1e8b425a (md5 ad4c5d6af90072d66e417a3526d63e4e). */
#include <string.h>
#include "ael_msg.h"
#include "p2_core.h"
#include "p2_room_games.h"

/* The two pieces' sizes on the chip: over these the build stops (p2_core.h). */
_Static_assert(sizeof(void *) != 4 || sizeof(p2_core_t) <= P2_CORE_PIECE_MAX, "p2_core_t grew over P2_CORE_PIECE_MAX");
_Static_assert(sizeof(void *) != 4 || sizeof(p2_links_t) <= P2_LINKS_PIECE_MAX, "p2_links_t grew over P2_LINKS_PIECE_MAX");

#define MS(us) ((uint64_t)(us) / 1000u)
#define ROOMS_TICK_US 100000u
static const uint8_t NO_HID[P2_HID] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

#define F_FINDING    0x01   /* STATE's first byte (h:109) */
#define F_FIND_ERROR 0x08
#define P2_D_GAMES_Q 9          /* D_GAMES_Q, D_GAMES (h:134) */
#define P2_D_GAMES   10
#define P2_X_EDGE    0x04       /* INFO's capability bits (h:155-158): it takes Per player; */
#define P2_X_PADW4   0x08       /* it plays four-byte pads; */
static double secs_of(uint64_t us) { return (double)us / 1e6; }
static void wipe(void *p, size_t n) { volatile uint8_t *v = (volatile uint8_t *)p; while (n--) *v++ = 0; }
static void console_in(p2_core_t *c, uint64_t now_us, const uint8_t *d, size_t n);
static void say(p2_core_t *c, const char *line) { if (c->port.log) c->port.log(c->port.ctx, line); }
static int zero8(const uint8_t *p) { static const uint8_t z[P2_HID]; return !memcmp(p, z, P2_HID); }
static int in_room(const p2_core_t *c) { return c->rooms.has_mine != 0; }

/* ---- our console's game list as peers are told it (Helper.mine h:12862, games_source h:12870) ---- */
static int own_plain(const p2_core_t *c)       /* no list to say: the card did not answer, or no list was sent (the
                                                * adapter has no folder of discs of its own) */
{
    return c->card_unread || !c->lobby.has_list;
}
static uint8_t menu_flags(const p2_core_t *c)  /* Links._menu_flags, h:1868 */
{
    return (uint8_t)((c->menu_ver >= AEL_STATUS_SATURN_VERSION ? P2_GL_X_SENDS_LIST : 0) |
                     (c->card_unread ? P2_GL_X_NO_CARD : 0));
}
static void fits_look(p2_core_t *c);
static int fits_not(const p2_core_t *c, unsigned k) { return c->fit_no[k >> 3] >> (k & 7) & 1; }
static void list_sync(p2_core_t *c)            /* the generation counts on when the list is another one */
{
    uint32_t h = 2166136261u;
    int      plain = own_plain(c);
    unsigned n = plain ? 0 : c->lobby.n_games;
    fits_look(c);
    if (!c->list_stale && c->has_list_key) return;
    c->list_stale = 0;
#define MIX(b) (h = (h ^ (uint8_t)(b)) * 16777619u)
    MIX(c->lobby.has_list); MIX(plain); MIX(n); MIX(n >> 8);
    for (unsigned k = 0; k < n; k++) {
        const p2_game_t *g = &c->lobby.games[k];
        MIX(fits_not(c, k)); MIX(g->id >> 24); MIX(g->id >> 16); MIX(g->id >> 8); MIX(g->id); MIX(g->title_len);
        for (unsigned j = 0; j < g->title_len; j++) MIX(g->title[j]);
    }
#undef MIX
    if (c->has_list_key && h == c->list_key) return;
    c->has_list_key = 1;
    c->list_key = h;
    c->list_gen++;
}
static void who_of(const p2_core_t *c, int row, p2_gl_who_t *w)     /* row < 0: ourselves */
{
    memset(w, 0, sizeof *w);
    if (row < 0) {
        w->known = 1; w->here = c->away.present; w->game = c->lobby.game != 0; w->plain = (uint8_t)own_plain(c);
        w->own = !w->plain && c->lobby.n_games != 0; w->xflags = menu_flags(c);
    } else {
        const p2_lpeer_t *p = &c->links->peers[row];
        if (p->state == P2_PS_FREE) return;
        w->known = 1; w->here = (p->lflags & P2_L_PRESENT) != 0; w->game = p->game != 0;
        w->plain = (p->lflags & P2_L_PLAIN) != 0; w->xflags = p->xflags;
    }
}

/* ---- what INFO says of us (Links.local, _where_out h:1683, _lflags h:1689, _absent_out h:1701) ---- */
static void local_sync(p2_core_t *c)
{
    p2_local_t *L = &c->links->local;
    const p2_lobby_t *s = &c->lobby;
    uint8_t lf;
    L->name_len = s->name_len > P2_NAME_MAX ? P2_NAME_MAX : s->name_len;
    memcpy(L->name, s->name, L->name_len);
    L->title_len = s->title_len > P2_TITLE_MAX ? P2_TITLE_MAX : s->title_len;
    memcpy(L->title, s->title, L->title_len);
    L->game = s->game;
    L->where = c->where;
    if (c->away.lobby_on && c->where == P2_W_SWITCHBOARD && !c->away.present) L->where = P2_W_AWAY;
    lf = p2_away_lflags(&c->away, c->now);
    if (c->rooms_client) lf |= P2_L_ROOMS;
    list_sync(c);
    if (own_plain(c)) lf |= P2_L_PLAIN;
    L->lflags = lf;
    /* Links._info, h:1625: with the menu's bits the two capabilities a helper always announces (xcaps, h:1256)
     * and Per player when it is the setting */
    L->xflags = (uint8_t)(p2_away_xflags(&c->away, c->now, in_room(c)) | menu_flags(c) | P2_X_PADW4 | P2_X_VIA |
                          (c->sync_edge ? P2_X_EDGE : 0) | (c->say_small && c->fit_room_no ? P2_X_NO_MEMORY : 0));
    L->games_gen = c->list_gen;
    L->conn = P2_CONN_WIFI;
    L->line_ms = c->dte.rtt;
    L->pick = s->load.pick;
    L->has_ask = c->pair.has_ask; memcpy(L->ask, c->pair.ask, P2_HID);
    L->has_ready = c->pair.has_ready; memcpy(L->ready, c->pair.ready, P2_HID);
    L->want = c->pair.want; L->epoch = c->pair.epoch;
    L->want_t = c->match.want_pick ? c->match.want_t : 0;              /* h:1619 */
    memcpy(L->partner, c->match.patch.has && c->match.patch.active ? c->match.patch.hid : NO_HID, P2_HID);
    if (c->ls_partner && c->ls.on && c->where == P2_W_PLAYING)         /* Lockstep.go, h:6763: the game's host */
        memcpy(L->partner, c->ls_hids[c->ls.c.host_src], P2_HID);
    if (!c->away.ever_present) { L->absent = P2_ABSENT_NEVER; L->away_counts = 0; }
    else if (c->away.present) { L->absent = 0; L->away_counts = 0; }
    else { L->absent = 0; L->away_counts = 1; L->away_since = (uint32_t)MS(c->away.absent_since); }
}

static void ls_pass(p2_core_t *c);
/* The rooms' round as Links.tick runs its chores (h:3342): in every pass, but only every CHORES_S while our console
 * is in a lockstep game that nobody starts or stops (_game_runs, h:3347) and nothing changed here (chores_t = 0 of
 * set_local, set_present and Rooms._changed: our own change is c->dirty, a room's is rooms_next = 0). A room that is not playing yet is looked
 * over in every pass: that is how its phase turns to playing in the pass of the console's GO. */
static void rooms_round(p2_core_t *c)
{
    int runs = c->ls.on && c->ls.active && !c->ls.stop.on &&
               (!c->rooms.has_mine || c->rooms.room.phase == P2_PH_PLAYING);
    if (runs && !c->dirty && c->now < c->rooms_next) return;
    c->rooms_next = c->now + ROOMS_TICK_US;
    c->stats.rooms_rounds++;
    c->in_round = 1;
    p2_rooms_tick(&c->rooms, c->now);
    c->in_round = 0;
}
static uint32_t text_hash(const uint8_t *s, size_t n) { uint32_t h = 2166136261u; while (n--) h = (h ^ *s++) * 16777619u; return h; }
/* Links.set_local (h:1902): one INFO for each call of it that changes something. The helper makes one for the game and
 * its title, one for the pick, and one for the name and where our console is; c->dirty counts them and every other
 * _info_all of the helper's. */
static void said_local(p2_core_t *c)
{
    uint32_t name = text_hash(c->lobby.name, c->lobby.name_len), title = text_hash(c->lobby.title, c->lobby.title_len);
    if (c->said_game != c->lobby.game || c->said_title != title) c->dirty++;
    if (c->said_pick != c->lobby.load.pick) c->dirty++;
    if (c->said_where != c->where || c->said_name != name) c->dirty++;
    c->said_game = c->lobby.game; c->said_title = title; c->said_pick = c->lobby.load.pick;
    c->said_where = c->where; c->said_name = name;
}
static void flush(p2_core_t *c)        /* what changed in this call goes out */
{
    ls_pass(c);
    fits_look(c);
    said_local(c);
    if (c->rooms_next != c->now + ROOMS_TICK_US) rooms_round(c);    /* every pass ends with it, the step's too */
    /* set_local and set_present: when our game, place or presence is another, the latch looks again (h:1725, h:3437) */
    if (!c->mt_seen || c->mt_game != c->lobby.game || c->mt_where != c->where || c->mt_present != c->away.present ||
        c->mt_lobby_on != c->away.lobby_on) {
        c->mt_seen = 1; c->mt_game = c->lobby.game; c->mt_where = c->where; c->mt_present = c->away.present;
        c->mt_lobby_on = c->away.lobby_on;
        { uint8_t n = c->dirty; p2_match_local(&c->match, c->now); c->dirty = n; }     /* its INFO is counted: said_local, set_present */
    }
    local_sync(c);
    /* one INFO for each thing that changed, as the helper's _info_all: three when a console is back from a game, so one of
     * them lost is no second in which the others see it still playing */
    for (unsigned k = c->dirty; k; k--) p2_links_local_changed(c->links, MS(c->now));
    c->dirty = 0;
}

/* ---- the peers' side as the console's side reads it (p2_iface.h) ---- */
static const p2_peer_t *peer_view(p2_core_t *c, int row)
{
    const p2_lpeer_t *p = &c->links->peers[row];
    p2_peer_t *o = &c->peer;
    memset(o, 0, sizeof *o);
    memcpy(o->hid, p->hid, P2_HID);
    o->idx = p->idx;
    o->state = p->state == P2_PS_LOST ? P2_PEER_LOST : p->state == P2_PS_GONE ? P2_PEER_GONE : P2_PEER_LINKED;
    o->ver = p->ver; o->where = p->where; o->lflags = p->lflags; o->xflags = p->xflags;
    o->absent = p->absent; o->game = p->game; o->pick = p->pick; o->want = p->want;
    memcpy(o->partner, p->partner, P2_HID);
    if (!zero8(p->ask)) { o->has_ask = 1; memcpy(o->ask, p->ask, P2_HID); }
    o->ready_for_us = (p->flags & P2_PF_THEY) != 0;
    o->hide_ask = c->match.peer[row].hide_ask;
    o->declined_until_us = c->match.peer[row].declined_until;
    o->name_len = p->name_len > 12 ? 12 : p->name_len;
    memcpy(o->name, p->name, o->name_len);
    o->rtt_ms = p2_links_ping_ms(c->links, row);
    o->sess = (p->flags & P2_PF_SESS) != 0;
    {
        p2_gl_who_t w;
        who_of(c, row, &w);
        o->no_games = (uint8_t)p2_glist_no_games(&c->gl, c->now, (unsigned)row, &w);
        o->out_why = (uint8_t)p2_glist_out_why(&c->gl, c->now, (unsigned)row, &w);
        o->list_due = (uint8_t)p2_glist_list_due(&c->gl, c->now, (unsigned)row, &w);
    }
    o->small_for = p->small_for;
    o->since = (uint64_t)p->since * 1000u;
    {
        uint64_t ago = (uint64_t)(uint32_t)((uint32_t)(c->now / 1000u) - p->last_rx) * 1000u;
        o->heard = c->now > ago ? c->now - ago : 0;
    }
    return o;
}

static const p2_self_t *if_self(void *ctx)
{
    p2_core_t *c = (p2_core_t *)ctx;
    p2_self_t *m = &c->self;
    const p2_away_t *a = &c->away;
    memset(m, 0, sizeof *m);
    memcpy(m->hid, c->links->hid, P2_HID);
    m->where = c->where; m->game = c->lobby.game;
    m->lobby_on = a->lobby_on; m->online = a->online; m->in_lobby = a->in_lobby;
    m->idle_left = a->idle_left; m->gone_left = a->gone_left;
    m->full = (uint8_t)p2_links_full(c->links);
    m->present = a->present; m->loading = a->loading; m->returning = a->returning;
    m->absent = p2_away_absent(a, c->now);
    m->has_ask = c->pair.has_ask; memcpy(m->ask, c->pair.ask, P2_HID);
    m->has_ready = c->pair.has_ready; memcpy(m->ready_for, c->pair.ready, P2_HID);
    m->want = c->pair.want;
    m->name_len = c->lobby.name_len > 12 ? 12 : c->lobby.name_len;
    memcpy(m->name, c->lobby.name, m->name_len);
    {
        p2_gl_who_t w;
        who_of(c, -1, &w);
        m->no_games = (uint8_t)p2_glist_no_games(&c->gl, c->now, P2_GL_SELF, &w);
        m->out_why = (uint8_t)p2_glist_out_why(&c->gl, c->now, P2_GL_SELF, &w);
        m->list_due = (uint8_t)p2_glist_list_due(&c->gl, c->now, P2_GL_SELF, &w);
    }
    m->menu = c->menu_ver != 0;
    m->away_said = (uint8_t)p2_away_said(a, c->now, in_room(c));
    m->rooms_client = c->rooms_client;
    m->looking = c->mm.phase == P2_MM_PH_LOOK;      /* Links.phase == "look" (lobby_state, h:1959) */
    /* what a room's host reads of its own side (Lockstep.sid, .active, .host and its relay, relay.absent) */
    m->save_due = c->save_due; m->save_total = c->save_total;
    m->ls_sid = c->ls.on ? c->ls.c.sid : 0;
    m->ls_active = c->ls.on && c->ls.active;
    m->ls_hosts = c->ls.on && c->ls.host;
    m->ls_off = m->ls_hosts ? c->ls.relay.absent : 0;
    return m;
}

static const p2_peer_t *if_peer_at(void *ctx, unsigned i)      /* Links.listed: by idx */
{
    p2_core_t *c = (p2_core_t *)ctx;
    int best, last = -1;
    for (unsigned k = 0;; k++) {
        best = -1;
        for (int r = 0; r < P2_MAX_PEERS; r++) {
            const p2_lpeer_t *p = &c->links->peers[r];
            if (p->state == P2_PS_FREE || (int)p->idx <= last) continue;
            if (best < 0 || p->idx < c->links->peers[best].idx) best = r;
        }
        if (best < 0) return NULL;
        if (k == i) return peer_view(c, best);
        last = c->links->peers[best].idx;
    }
}

static const p2_peer_t *if_peer_by_hid(void *ctx, const uint8_t hid[P2_HID])
{
    p2_core_t *c = (p2_core_t *)ctx;
    int r = p2_links_find(c->links, hid);
    return r < 0 ? NULL : peer_view(c, r);
}

static uint32_t if_rx_ctr(void *ctx, const uint8_t hid[P2_HID])
{
    p2_core_t *c = (p2_core_t *)ctx;
    return !memcmp(hid, c->rx_hid, P2_HID) ? c->rx_ctr : 0;
}

/* Rooms.title_of (our own list, h:12839), then Links.title_for (h:1974): our disc, then each peer's disc and list.
 * The helper walks its peers in the order they linked; this walks the rows. */
static size_t if_title_for(void *ctx, uint32_t game, uint8_t title[24])
{
    p2_core_t *c = (p2_core_t *)ctx;
    for (unsigned k = 0; !own_plain(c) && k < c->lobby.n_games; k++)
        if (c->lobby.games[k].id == game) {
            memcpy(title, c->lobby.games[k].title, c->lobby.games[k].title_len);
            return c->lobby.games[k].title_len;
        }
    if (game == c->lobby.game) { memcpy(title, c->lobby.title, c->lobby.title_len); return c->lobby.title_len; }
    for (unsigned r = 0; r < P2_MAX_PEERS; r++) {
        const p2_lpeer_t *p = &c->links->peers[r];
        size_t n;
        if (p->state == P2_PS_FREE) continue;
        if (p->game == game && c->disc_len[r]) { memcpy(title, c->disc[r], c->disc_len[r]); return c->disc_len[r]; }
        if (p2_glist_has(&c->gl, r, game) && (n = p2_glist_title(&c->gl, 1u << r, game, title)) != 0) return n;
    }
    return 0;
}

static int own_fits(const p2_core_t *c, uint32_t game, const uint8_t *title, size_t tn, size_t spare);
static int if_own_short(void *ctx, uint32_t game)
{
    const p2_core_t *c = (const p2_core_t *)ctx;
    if (own_plain(c)) return game && game == c->lobby.game && !own_fits(c, game, NULL, 0, 0);
    for (unsigned k = 0; k < c->lobby.n_games; k++) if (c->lobby.games[k].id == game) return fits_not(c, k);
    return 0;
}
static int if_peer_has_game(void *ctx, const uint8_t hid[P2_HID], uint32_t game)   /* Rooms.has_game, h:9521 */
{
    p2_core_t *c = (p2_core_t *)ctx;
    const p2_lpeer_t *p;
    p2_room_game_t rg;
    int r;
    if (!memcmp(hid, c->links->hid, P2_HID)) {
        if (own_plain(c)) return game && game == c->lobby.game && own_fits(c, game, NULL, 0, 0);
        for (unsigned k = 0; k < c->lobby.n_games; k++) if (c->lobby.games[k].id == game) return !fits_not(c, k);
        return 0;
    }
    r = p2_links_find(c->links, hid);
    if (r < 0) return 0;
    p = &c->links->peers[r];
    if (game && p->small_for == game) return 0;                             /* its helper has no memory for it (Rooms._small) */
    p2_room_game(NULL, 0, game, &rg);
    if (rg.found && rg.pad == 4 && !(p->xflags & P2_X_PADW4)) return 0;    /* an older helper cannot play its pads */
    if (p2_glist_use(&c->gl, (unsigned)r, (p->flags & P2_PF_MEMBERS) != 0, p->lflags, p->games_gen, p->game != 0))
        return p2_glist_has(&c->gl, (unsigned)r, game);
    return p->game && p->game == game;                                      /* Links.peer_games' last line */
}

static int names(const p2_core_t *c, const p2_lpeer_t *a, const uint8_t *hid)      /* a's last INFO lists it */
{
    for (int k = 0; k < P2_IDS_MAX; k++) if ((a->members >> k & 1) && !memcmp(c->links->ids[k], hid, P2_HID)) return 1;
    return 0;
}
static int if_names(void *ctx, const uint8_t a[P2_HID], const uint8_t b[P2_HID])
{
    const p2_core_t *c = (const p2_core_t *)ctx;
    int r = p2_links_find(c->links, a);
    if (r < 0 || !(c->links->peers[r].flags & P2_PF_MEMBERS)) return -1;
    return names(c, &c->links->peers[r], b);
}
static uint32_t if_rand32(void *ctx)
{
    p2_core_t *c = (p2_core_t *)ctx;
    uint8_t b[4];
    c->port.random(c->port.ctx, b, 4);
    return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
}

static int if_send(void *ctx, const uint8_t hid[P2_HID], uint8_t type, const uint8_t *body, size_t n)
{
    p2_core_t *c = (p2_core_t *)ctx;
    int r = p2_links_find(c->links, hid), len;
    if (r < 0) return -1;
    len = p2_links_send(c->links, r, type, body, n, c->tx, sizeof c->tx);     /* it goes out there, through lk_send */
    if (len < 0) return -1;
    if (c->in_round) { c->stats.rooms_round_tx++; c->stats.rooms_round_bytes += (uint32_t)len; }
    return 0;
}

static void if_local_changed(void *ctx) { ((p2_core_t *)ctx)->dirty++; }
static void if_touch(void *ctx) { p2_core_t *c = (p2_core_t *)ctx; p2_away_touch(&c->away, c->now); }
static void if_set_present(void *ctx, int on)
{
    p2_core_t *c = (p2_core_t *)ctx;
    if (p2_away_present(&c->away, on, c->now)) c->dirty++;
}
static void if_set_returning(void *ctx, int on)
{
    p2_core_t *c = (p2_core_t *)ctx;
    if (p2_away_returning(&c->away, on, c->now)) c->dirty++;
}
static void if_set_online(void *ctx, int on) { p2_away_online(&((p2_core_t *)ctx)->away, on); }
static void if_clear_ready(void *ctx, int forget)
{
    p2_core_t *c = (p2_core_t *)ctx;
    p2_match_clear_ready(&c->match, c->now, forget);
}
/* ---- the pair's actions (Helper.handle h:13714-13745) ---- */
static int if_ask(void *ctx, uint8_t idx, int yes)
{
    p2_core_t *c = (p2_core_t *)ctx;
    return yes ? p2_match_ask(&c->match, c->now, idx) : p2_match_decline(&c->match, c->now, idx);
}
static int if_ready(void *ctx, uint8_t idx, uint32_t game) { p2_core_t *c = (p2_core_t *)ctx; return p2_match_ready(&c->match, c->now, idx, game); }
static int if_unready(void *ctx) { p2_core_t *c = (p2_core_t *)ctx; return p2_match_unready(&c->match, c->now); }
static int if_drop(void *ctx, uint8_t idx)                  /* Links.drop, h:1984: FF is everybody */
{
    p2_core_t *c = (p2_core_t *)ctx;
    int hit = 0;
    for (int r = 0; r < P2_MAX_PEERS; r++) {
        const p2_lpeer_t *p = &c->links->peers[r];
        uint8_t hid[P2_HID];
        if (p->state == P2_PS_FREE || !(idx == 0xFF || p->idx == idx)) continue;
        memcpy(hid, p->hid, P2_HID);
        p2_match_peer_ended(&c->match, c->now, hid);
        p2_links_drop(c->links, MS(c->now), r);
        hit = 1;
    }
    if (hit) c->rooms_next = 0;                             /* no INFO: Links.drop sends BYE */
    return hit ? 0 : AEL_E_NO_PEER;
}
static void mm_in(p2_core_t *c, p2_mm_in_t *in);
static int if_find(void *ctx, const uint8_t *body, size_t n)       /* Helper._find h:13822, Links.start_find h:2108 */
{
    p2_core_t *c = (p2_core_t *)ctx;
    p2_mm_in_t in;
    if (n < 3 || body[2] > 3) return AEL_E_BAD_BODY;
    if (!(body[0] == 0 && body[1] == 0) && !(body[0] >= '0' && body[0] <= '9' && body[1] >= '0' && body[1] <= '9')) return AEL_E_BAD_BODY;
    if (body[2] == 3) {                 /* ROLE_DIRECT: an address in text, 32 bytes at most */
        if (n < 4 || body[3] > 32 || 4u + body[3] > n) return AEL_E_BAD_BODY;
        c->stats.part_later++;          /* a call by address is not joined: counted, refused as a bad address */
        return AEL_E_BAD_BODY;
    }
    if (p2_links_full(c->links)) return AEL_E_FULL;
    mm_in(c, &in);
    p2_mm_relook(&c->mm, c->now, &in);  /* the lobby is on: FIND is a new look (h:2116) */
    return 0;
}
static void if_cancel_find(void *ctx) { (void)ctx; }       /* with the lobby on there is no Find to stop (h:2131) */

/* ---- p2_relay's callbacks ---- */
static int rl_peer_state(void *ctx, const uint8_t hid[P2_HID])
{
    p2_core_t *c = (p2_core_t *)ctx;
    int r = p2_links_find(c->links, hid);
    if (r < 0) return 0;
    return c->links->peers[r].state == P2_PS_LINKED ? 1 : c->links->peers[r].state == P2_PS_LOST ? 2 : c->links->peers[r].state == P2_PS_GONE ? 3 : 0;
}
static void rl_send(void *ctx, const uint8_t hid[P2_HID], uint8_t type, const uint8_t *body, size_t n) { if_send(ctx, hid, type, body, n); }
static int rl_deliver(void *ctx, const uint8_t *d, size_t n)   /* Server._to_saturn: 0 with no call */
{
    p2_core_t *c = (p2_core_t *)ctx;
    if (!c->call.up) return 0;
    c->port.con_send(c->port.ctx, d, n, 1);                 /* a relayed game's bytes: the shell paces them */
    return 1;
}
static void rl_hang_up(void *ctx) { ((p2_core_t *)ctx)->stats.relay_hang_ups++; }   /* the adapter has no line to drop */
static void rl_played(void *ctx, const uint8_t hid[P2_HID])
{
    p2_core_t *c = (p2_core_t *)ctx;
    int r = p2_links_find(c->links, hid);
    if (r >= 0) p2_links_played(c->links, MS(c->now), r);
}
static void rl_game_over(void *ctx, uint32_t game) { (void)game; ((p2_core_t *)ctx)->stats.relay_over++; }
static void rl_end(void *ctx, int away)                     /* end_patch; _end_held: and where is W_AWAY */
{
    p2_core_t *c = (p2_core_t *)ctx;
    p2_match_end_patch(&c->match);
    if (away) c->where = P2_W_AWAY;
    c->rooms_next = 0;
}

/* ---- p2_match's view of the peers and of us ---- */
static int mt_peer(void *ctx, unsigned row, p2_mt_peer_t *o)
{
    p2_core_t *c = (p2_core_t *)ctx;
    const p2_lpeer_t *p = &c->links->peers[row];
    memset(o, 0, sizeof *o);
    if (p->state == P2_PS_FREE) return 0;
    o->state = p->state == P2_PS_LINKED ? 1 : p->state == P2_PS_LOST ? 2 : 3;
    o->idx = p->idx; o->left = (p->lflags & P2_L_LEFT) != 0; o->members = (p->flags & P2_PF_MEMBERS) != 0;
    o->where = p->where; o->ready_us = (p->flags & P2_PF_THEY) != 0;
    o->has_ask = !zero8(p->ask);
    memcpy(o->hid, p->hid, P2_HID); memcpy(o->ask, p->ask, P2_HID); memcpy(o->partner, p->partner, P2_HID);
    o->name_len = p->name_len > P2_MT_NAME ? P2_MT_NAME : p->name_len;
    memcpy(o->name, p->name, o->name_len);
    o->game = p->game; o->want = p->want; o->want_t = p->want_t; o->epoch = p->epoch;
    return 1;
}
static void mt_self(void *ctx, p2_mt_self_t *o)
{
    p2_core_t *c = (p2_core_t *)ctx;
    memset(o, 0, sizeof *o);
    memcpy(o->hid, c->links->hid, P2_HID);
    o->game = c->lobby.game; o->where = c->where; o->lobby_on = c->away.lobby_on; o->present = c->away.present;
    o->has_mate = (uint8_t)p2_rooms_mate(&c->rooms, o->mate);       /* the other seat of a relay game our room starts (Rooms.mate) */
}
static void mt_send(void *ctx, unsigned row, uint8_t type, const uint8_t *body, size_t n)
{
    p2_core_t *c = (p2_core_t *)ctx;
    if_send(c, c->links->peers[row].hid, type, body, n);
}
static void mt_info_all(void *ctx) { ((p2_core_t *)ctx)->dirty++; }
static void mt_on_want(void *ctx, uint32_t game) { (void)ctx; (void)game; }  /* no INFO (_adopt_want); the load's side reads want in md_play */
static void mt_playing(void *ctx) { p2_core_t *c = (p2_core_t *)ctx; c->where = c->said_where = P2_W_PLAYING; }     /* p2_match_go says it */

/* ---- the rooms as the people's rows read them ---- */
static int rv_room_of(void *ctx, const uint8_t hid[P2_HID], p2_room_fact_t *out)
{
    return p2_rooms_room_of(&((p2_core_t *)ctx)->rooms, hid, out);
}
static int rv_mate(void *ctx, uint8_t hid[P2_HID]) { return p2_rooms_mate(&((p2_core_t *)ctx)->rooms, hid); }

/* ---- the console's session's model (p2_lobby.h) ---- */
static int md_person(void *ctx, const p2_view_t *v, unsigned i, p2_person_t *out)
{
    p2_core_t *c = (p2_core_t *)ctx;
    return p2_people_row(&c->people, &c->lif, &c->rview, v, i, c->now, out);
}
static void md_trailer(void *ctx, const p2_view_t *v, p2_trailer_t *out)
{
    p2_core_t *c = (p2_core_t *)ctx;
    (void)v;
    memset(out, 0, sizeof *out);
    /* STATE's first byte (h:1828): a look runs; the matchmaker did not answer */
    out->flags = (uint8_t)((c->mm.phase == P2_MM_PH_LOOK ? F_FINDING : 0) | (c->away.lobby_on && c->mm.error ? F_FIND_ERROR : 0));
    out->lobby_state = p2_people_lobby_state(if_self(c));
    out->partner = p2_people_partner(&c->lif, &c->rview);
    out->want = c->pair.want;
    out->want_launch = c->pair.want_launch;
    out->games_gen = 0;                 /* the lobby says its pick list's own (p2_lobby.c) */
    out->secs = 0xFF;
}
static int md_rooms_row(void *ctx, const p2_view_t *v, unsigned i, ael_rooms_row_t *out)
{
    (void)v;
    return p2_rooms_row(&((p2_core_t *)ctx)->rooms, i, out);
}
static int md_room(void *ctx, const p2_view_t *v, ael_room_t *out)
{
    p2_core_t *c = (p2_core_t *)ctx;
    return p2_rooms_room(&c->rooms, v, c->now, out);
}
static int md_room_member(void *ctx, const p2_view_t *v, unsigned i, ael_member_t *out)
{
    return p2_rooms_member(&((p2_core_t *)ctx)->rooms, v, i, out);
}
static void md_room_read(void *ctx) { p2_core_t *c = (p2_core_t *)ctx; p2_rooms_read(&c->rooms, c->now); }
static int md_room_do(void *ctx, const ael_roomdo_t *d, int no_report, uint8_t *arg)
{
    p2_core_t *c = (p2_core_t *)ctx;
    int r;
    if (no_report) p2_vers_menu_silent(&c->rooms.vers);
    r = p2_rooms_do(&c->rooms, c->now, d, arg);
    c->rooms_next = 0;                                      /* Rooms._changed, h:10585: chores_t = 0 and no INFO */
    if (r == P2_ROOMS_LATER) { say(c, "ROOM_DO: an action of a later slice"); return AEL_E_BUSY; }
    return r;
}
/* Helper._pending, h:13248: the game the partner and we agreed on, waiting for both discs. (A lockstep start
 * that waits, Lockstep.pending_start, comes with the engine.) */
static uint32_t ls_pending_game(const p2_core_t *c)     /* a room's start for the disc in the console includes us */
{
    const p2_room_start_t *st = &c->rcfg.st;
    if (!c->rcfg.on || st->game != c->lobby.game) return 0;
    for (unsigned i = 0; i < st->n_plays; i++) if (!memcmp(st->plays[i], c->links->hid, P2_HID)) return st->game;
    for (unsigned i = 0; i < st->n_watchers; i++) if (!memcmp(st->watchers[i], c->links->hid, P2_HID)) return st->game;
    return 0;
}
static int md_pending(void *ctx, uint32_t *game, uint8_t name[AEL_NAME_MAX], uint8_t *len)
{
    p2_core_t *c = (p2_core_t *)ctx;
    p2_mt_peer_t q;
    if (p2_match_partner(&c->match, &q) < 0 || !c->pair.want) {    /* Lockstep.pending_start, h:6645 */
        static const char digits[] = "0123456789";
        unsigned n = 0, k = 0;
        if (!ls_pending_game(c)) return 0;
        for (unsigned i = 0; i < c->rcfg.st.n_plays; i++) n += !zero8(c->rcfg.st.plays[i]);
        if (n >= 10) name[k++] = (uint8_t)digits[n / 10];
        name[k++] = (uint8_t)digits[n % 10];
        memcpy(name + k, " PLAYERS", 8);
        *len = (uint8_t)(k + 8);
        *game = c->rcfg.st.game;
        return 1;
    }
    *game = c->pair.want;
    *len = q.name_len > AEL_NAME_MAX ? AEL_NAME_MAX : q.name_len;
    memcpy(name, q.name, *len);
    return 1;
}
static int md_name_store(void *ctx, const uint8_t *name, uint8_t len) { (void)ctx; (void)name; (void)len; return 0; }

/* Links.set_disc's news to the helpers, and _info's: which disc our console is on, when it changed and every few
 * seconds (p2_vers_send_disc looks). */
static void discs_said(p2_core_t *c, int now)
{
    unsigned r;
    for (r = 0; r < P2_MAX_PEERS; r++) {
        const p2_lpeer_t *p = &c->links->peers[r];
        if (p->state == P2_PS_LINKED && (p->flags & P2_PF_SESS)) p2_vers_send_disc(&c->rooms.vers, c->now, p->hid, now);
    }
}

static void md_event(void *ctx, int what, const void *arg)
{
    p2_core_t *c = (p2_core_t *)ctx;
    switch (what) {
    case P2_EV_HELLO: {                 /* Helper.handle's HELLO, the peers' side's part (h:13520-13545) */
        const p2_hello_ev_t *e = (const p2_hello_ev_t *)arg;
        const ael_hello_t *h = e->hello;
        /* Helper._hello_disc: the disc's own two checksums, before INFO says it is here */
        if (p2_rooms_hello(&c->rooms, c->now, h->game, h->has_disc ? h->disc : 0, h->has_disc ? h->build : 0))
            discs_said(c, 1);
        c->rooms_client = (h->caps & AEL_CAP_ROOMS) != 0;
        c->slow_back = h->game && !(h->caps & (AEL_CAP_MENU_RETURN | AEL_CAP_LOADS_DISCS));
        c->menu_ver = (h->caps & AEL_CAP_LOADS_DISCS) && !h->game ? h->ver : 0;
        c->card_unread = c->card_unread && c->menu_ver >= AEL_STATUS_SATURN_VERSION;       /* h:13527 */
        c->list_stale = 1;
        if (!e->again) p2_match_end_patch(&c->match);      /* L.end_patch("re-attach"), h:13545; clear_ready follows */
        if (!e->again) {
            c->my_save_has = 0; c->save_in_on = 0; c->save_total = 0;       /* h:13587 */
            c->save_due = (h->caps & AEL_CAP_SAVE) != 0;
            c->reset_needed = 0;                            /* h:13543 */
            if (!p2_ls_reattach(&c->ls, secs_of(c->now)) && c->ls.on && c->ls.active)
                p2_ls_end(&c->ls, secs_of(c->now), P2_LS_WHY_CALLER, 1, 1);     /* "our Saturn re-attached", h:13547 */
        }
        c->away.slow_back = c->slow_back;
        c->away.touch_counts = h->ver >= 5 && !(h->caps & AEL_CAP_UNATTENDED);
        p2_away_touch(&c->away, c->now);
        c->away.loading = 0;
        c->pair.want_launch = 0;
        if (!e->again) if_clear_ready(c, h->ver < 5);
        c->where = P2_W_SWITCHBOARD;
        if (p2_away_present(&c->away, 1, c->now)) c->dirty++;
        break; }
    case P2_EV_TOUCH: p2_away_touch(&c->away, c->now); break;
    case P2_EV_NAME: case P2_EV_GAME: break;                /* said_local */
    case P2_EV_CLEAR_READY: if_clear_ready(c, 0); break;
    case P2_EV_GAMES: c->list_stale = 1; break;             /* no INFO of its own (_my_games): the next one has the list's number */
    case P2_EV_CARD: c->card_unread = *(const uint8_t *)arg; c->list_stale = 1; break;   /* h:13338 */
    case P2_EV_ROOMS_CLIENT: c->rooms_client = 1; c->dirty++; break;
    case P2_EV_CALL_ENDED: default: break;
    }
}
static uint8_t md_random(void *ctx)
{
    p2_core_t *c = (p2_core_t *)ctx;
    uint8_t b = 0;
    while (!b) c->port.random(c->port.ctx, &b, 1);
    return b;
}
static void tables_for(p2_core_t *c, size_t card, size_t peers);
/* ---- the pick list's other side (p2_lobby_picks.h; Helper.room_rows h:13064, Helper.pick_list h:13086) ---- */
static void pk_set(p2_pick_t *out, uint32_t id, const uint8_t *title, size_t n)
{
    memset(out, 0, sizeof *out);
    out->id = id;
    out->title_len = (uint8_t)(n > P2_PICK_TITLE ? P2_PICK_TITLE : n);
    memcpy(out->title, title, out->title_len);
}
/* The partner's games, as Links.peer_games has them (h:1847): its list when that stands for what its console
 * can load, else the disc it announced under the title it said, or the one we know it by. */
static int pk_pair(p2_core_t *c, unsigned i, p2_pick_t *out)
{
    unsigned r = c->pk_slot;
    const p2_lpeer_t *p = &c->links->peers[r];
    const p2_gl_game_t *g;
    uint8_t t[P2_PICK_TITLE];
    size_t n;
    if (p2_glist_use(&c->gl, r, (p->flags & P2_PF_MEMBERS) != 0, p->lflags, p->games_gen, p->game != 0)) {
        if (i < c->pk_i) c->pk_i = c->pk_it = 0;            /* asked from the start again */
        for (;;) {
            unsigned it = c->pk_it;
            if (!(g = p2_glist_next(&c->gl, r, &it))) return 0;
            if (c->pk_i == i) { pk_set(out, g->id, g->title, g->title_len); return 1; }
            c->pk_i++; c->pk_it = it;
        }
    }
    if (i || !p->game) return 0;
    if (c->disc_len[r]) { pk_set(out, p->game, c->disc[r], c->disc_len[r]); return 1; }
    n = if_title_for(c, p->game, t);
    pk_set(out, p->game, t, n);
    return 1;
}
/* Our room's members' lists as their helpers sent them (Peer.games), member by member in the room's order. */
static int pk_room(p2_core_t *c, unsigned i, p2_pick_t *out)
{
    uint8_t hid[P2_HID];
    if (i < c->pk_i) c->pk_i = c->pk_m = c->pk_it = 0;      /* asked from the start again */
    while (p2_rooms_mine_member(&c->rooms, c->pk_m, hid)) {
        int r = memcmp(hid, c->links->hid, P2_HID) ? p2_links_find(c->links, hid) : -1;
        for (; r >= 0;) {
            unsigned it = c->pk_it;
            const p2_gl_game_t *g = p2_glist_next(&c->gl, (unsigned)r, &it);
            if (!g) break;
            if (c->pk_i == i) { pk_set(out, g->id, g->title, g->title_len); return 1; }
            c->pk_i++; c->pk_it = it;
        }
        c->pk_m++; c->pk_it = 0;
    }
    return 0;
}
static int pk_theirs(void *ctx, unsigned i, p2_pick_t *out)
{
    p2_core_t *c = (p2_core_t *)ctx;
    return c->pk_mode == P2_PICKS_ROOM ? pk_room(c, i, out) : c->pk_mode == P2_PICKS_PAIR ? pk_pair(c, i, out) : 0;
}
static uint8_t pk_flags(void *ctx, uint32_t game) { return p2_rooms_game_flags(&((p2_core_t *)ctx)->rooms, game); }
static int md_picks(void *ctx, unsigned *who, p2_picks_src_t *src)
{
    p2_core_t *c = (p2_core_t *)ctx;
    p2_mt_peer_t q;
    uint8_t hid[P2_HID];
    int r;
    src->ctx = c; src->theirs = pk_theirs; src->room_flags = pk_flags;
    c->pk_i = c->pk_m = c->pk_it = 0;
    *who = 0;
    if (p2_rooms_mine_member(&c->rooms, 0, hid)) return c->pk_mode = P2_PICKS_ROOM;
    if ((r = p2_match_partner(&c->match, &q)) < 0) return c->pk_mode = P2_PICKS_ALONE;
    c->pk_slot = (unsigned)r;
    *who = q.idx;
    return c->pk_mode = P2_PICKS_PAIR;
}
static void md_play(void *ctx, p2_play_t *f)
{
    p2_core_t *c = (p2_core_t *)ctx;
    memset(f, 0, sizeof *f);
    f->returning = c->away.returning; f->loading = c->away.loading; f->present = c->away.present;
    f->switchboard = c->where == P2_W_SWITCHBOARD;
    f->want = c->pair.want;
    f->want_t = c->match.want_t;
    { p2_mt_peer_t q; f->has_partner = p2_match_partner(&c->match, &q) >= 0; }
    f->ls_start = ls_pending_game(c);
    f->has_ls = 1; f->reload_sent = c->ls_reload_sent;
    f->reloading = p2_ls_reloading(&c->ls);
    f->kept_line = c->kept_line;
    f->away_us = c->has_away_since ? c->now - c->away_since : 0;
}
/* Its SAVE? and GO go through (_ls_offered, h:14036): the session is the one whose START this call last had, its save here. */
static int ls_offered(const p2_core_t *c) { return !c->ls.save_wait && (!c->ls_offered || c->ls_offered == c->ls.c.sid); }
static int md_start(void *ctx, uint32_t *game, uint8_t body[AEL_MAX_BODY], uint8_t *len)
{
    p2_core_t *c = (p2_core_t *)ctx;                        /* Links.start_body at a POLL, h:13640 */
    if (c->ls.on && !c->ls.save_wait && c->ls.c.game == c->lobby.game && p2_ls_pending(&c->ls, body)) {   /* h:13642 */
        *game = c->ls.c.game; *len = P2_LS_START_LEN;
        c->ls_offered = c->ls.c.sid;
        return 1;
    }
    if (!p2_match_start(&c->match, body)) return 0;
    *game = c->match.patch.game; *len = P2_MT_START_LEN;
    return 1;
}
static int md_title_for(void *ctx, uint32_t game, uint8_t title[AEL_TITLE_MAX], uint8_t *len)
{
    *len = (uint8_t)if_title_for(ctx, game, title);
    return *len != 0;
}
static int md_partner_name(void *ctx, uint8_t name[AEL_NAME_MAX], uint8_t *len)
{
    p2_core_t *c = (p2_core_t *)ctx;
    p2_mt_peer_t q;
    *len = 0;
    if (p2_match_partner(&c->match, &q) < 0) return 0;
    *len = q.name_len > AEL_NAME_MAX ? AEL_NAME_MAX : q.name_len;
    memcpy(name, q.name, *len);
    return 1;
}
/* The flags of game's row in the pair's list (pick_rows, h:11783): 01 here, 02 the partner has it, 04 both; -1
 * when neither lists it. The "another version" flag (08) is not worked out: PICK reads only 04. */
static int md_pick_row(void *ctx, uint32_t game)
{
    p2_core_t *c = (p2_core_t *)ctx;
    p2_mt_peer_t q;
    int r = p2_match_partner(&c->match, &q), here, there = 0;
    here = if_peer_has_game(c, c->links->hid, game);
    if (own_plain(c)) here = game && game == c->lobby.game;
    if (r >= 0) {
        const p2_lpeer_t *p = &c->links->peers[r];
        there = p2_glist_use(&c->gl, (unsigned)r, (p->flags & P2_PF_MEMBERS) != 0, p->lflags, p->games_gen, p->game != 0) ?
                p2_glist_has(&c->gl, (unsigned)r, game) : (p->game && p->game == game);
    }
    if (!here && !there) return -1;
    return (here ? 0x01 : 0) | (there ? 0x02 : 0) | (here && there ? P2_GAME_PLAYABLE : 0);
}
static int md_pick_want(void *ctx, uint32_t game) { p2_core_t *c = (p2_core_t *)ctx; return p2_match_pick(&c->match, c->now, game); }
static void md_acts(void *ctx, unsigned bits)     /* p2_lobby_load.h's P2_LD_ bits, in their order */
{
    p2_core_t *c = (p2_core_t *)ctx;
    if (bits & P2_LD_RETURNING_OFF) if_set_returning(c, 0);
    if (bits & P2_LD_RETURNING_ON) if_set_returning(c, 1);
    if (bits & P2_LD_DROP_WANT) p2_match_drop_want(&c->match, c->now);     /* h:13399 */
    if (bits & P2_LD_HOLD_NEWS) p2_rooms_hold_news(&c->rooms, c->now);
    if (bits & P2_LD_LOADING) c->away.loading = 1;
    if (bits & P2_LD_LOADED) c->away.loading = 0;
    if (bits & P2_LD_LAUNCH_ON) c->pair.want_launch = 1;
    if (bits & P2_LD_LAUNCH_OFF) c->pair.want_launch = 0;
    if (bits & P2_LD_BYE) c->away.bye = 1;
    if (bits & P2_LD_LEAVE_ALL) p2_rooms_leave_all(&c->rooms, c->now);
    if (bits & P2_LD_RELOAD_SENT) c->ls_reload_sent = 1;
    if (bits & P2_LD_RESET_NEWS) c->stats.part_later++;    /* the room's news "Reset pressed": p2_rooms has no call for it yet */
    if (bits & P2_LD_INFO) c->dirty++;                      /* a pick's end: said_local */
}

/* ---- the peers' side's callbacks ---- */
static void lk_send(void *ctx, const p2_addr_t *to, const uint8_t *d, size_t n)
{
    p2_core_t *c = (p2_core_t *)ctx;
    c->port.udp_send(c->port.ctx, to->ip, to->port, d, n);
}
static void lk_rand(void *ctx, uint8_t *out, size_t n)
{
    p2_core_t *c = (p2_core_t *)ctx;
    c->port.random(c->port.ctx, out, n);
}
/* The list our peers are told: the card's less the games this adapter has no memory for. A room whose host reads that
 * a player has not the game starts nothing (Rooms._start_lacking), so nobody is sent to load it; the helper says the
 * same of a player whose helper cannot play a game's pads (Rooms.has_game, X_PADW4). */
static unsigned own_nth(const p2_core_t *c, unsigned i)
{
    unsigned k = 0;
    for (;; k++) if (!fits_not(c, k) && !i--) return k;
}
static unsigned own_total(const p2_core_t *c)
{
    unsigned n = 0;
    for (unsigned k = 0; k < c->lobby.n_games; k++) n += !fits_not(c, k);
    return n;
}
static uint32_t own_id(void *ctx, unsigned i) { return ((p2_core_t *)ctx)->lobby.games[own_nth((p2_core_t *)ctx, i)].id; }
static size_t own_title(void *ctx, unsigned i, uint8_t title[P2_GL_TITLE])
{
    const p2_game_t *g = &((p2_core_t *)ctx)->lobby.games[own_nth((p2_core_t *)ctx, i)];
    memcpy(title, g->title, g->title_len);
    return g->title_len;
}
static int ls_dgram(p2_core_t *c, const uint8_t *hid, uint8_t type, const uint8_t *body, size_t n);
static void lk_event(void *ctx, int what, int peer, const void *arg)
{
    p2_core_t *c = (p2_core_t *)ctx;
    const uint8_t *hid = peer >= 0 ? c->links->peers[peer].hid : NULL;
    switch (what) {
    case P2_LK_LINKED: case P2_LK_SESSION:
        /* new keys: its datagrams count from 0 again (p2_iface.h; the helper's room_ctr = None, h:2684) */
        if (what == P2_LK_LINKED) {         /* the helper makes a new Peer: nothing is known of its list */
            c->stats.linked++;
            p2_glist_peer_new(&c->gl, (unsigned)peer);
            p2_match_peer_new(&c->match, (unsigned)peer);
            c->disc_len[peer] = 0;
            p2_vers_gone(&c->rooms.vers, hid);
        } else c->stats.sessions++;
        p2_rooms_peer_linked(&c->rooms, hid);
        if (what == P2_LK_LINKED) say(c, *(const int *)arg == P2_HOW_FIRST ? "linked (first contact)" :
                                      *(const int *)arg == P2_HOW_VOUCH ? "linked (introduced)" : "linked (again)");
        if (what == P2_LK_LINKED && *(const int *)arg == P2_HOW_FIRST) p2_mm_linked(&c->mm, c->now);   /* h:2690 */
        break;
    case P2_LK_INFO: {                                      /* Links._note_play, h:2896 */
        const p2_lpeer_t *p = &c->links->peers[peer];
        const p2_info_t  *i = (const p2_info_t *)arg;
        c->links->peers[peer].small_for = p->xflags & P2_X_NO_MEMORY ? p2_rooms_small_for(&c->rooms, c->now, hid) : 0;
        if (p->where == P2_W_PLAYING) p2_rooms_note_play(&c->rooms, hid);
        c->disc_len[peer] = (uint8_t)(i->title_len > P2_TITLE_MAX ? P2_TITLE_MAX : i->title_len);
        p2_shown(c->disc[peer], i->title, c->disc_len[peer]);
        if (p2_glist_info(&c->gl, c->now, (unsigned)peer, (p->flags & P2_PF_MEMBERS) != 0, p->lflags, p->games_gen)) {
            uint8_t gen = p->games_gen;                     /* h:2912: its list is another one than we hold */
            c->stats.lists_asked++;
            if_send(c, hid, P2_D_GAMES_Q, &gen, 1);
        }
        {   /* what its INFO says of our game (h:2898-2908), before "it is no longer ready" */
            const p2_lpeer_t *lp = &c->links->peers[peer];
            p2_relay_info(&c->relay, hid, lp->where == P2_W_PLAYING && !memcmp(lp->partner, c->links->hid, P2_HID));
        }
        p2_match_info(&c->match, c->now, (unsigned)peer);  /* h:2882, h:2909-2919 */
        break; }
    case P2_LK_BACK: p2_relay_back(&c->relay, hid); break;  /* Links._back, h:3212 */
    case P2_LK_FORGOT:
        if (c->match.patch.has && !memcmp(c->match.patch.hid, hid, P2_HID)) rl_end(c, c->relay.held);   /* _end_held, h:3304 */
        p2_glist_peer_new(&c->gl, (unsigned)peer);
        p2_match_peer_new(&c->match, (unsigned)peer);
        c->disc_len[peer] = 0;
        p2_vers_gone(&c->rooms.vers, hid);
        break;
    case P2_LK_INTRO: p2_mm_introduced(&c->mm, c->now, (const p2_addr_t *)arg); break;
    case P2_LK_CAND_DEAD: p2_mm_cand_dead(&c->mm, (const p2_addr_t *)arg); break;
    case P2_LK_DOOR: p2_mm_door(&c->mm, *(const int *)arg, c->links->in_lobby); break;
    case P2_LK_LOST: case P2_LK_GONE:
        if (what == P2_LK_LOST && c->match.patch.has && c->match.patch.active && !memcmp(c->match.patch.hid, hid, P2_HID)) {
            p2_relay_hold(&c->relay, c->now, 1, 1, 1);      /* the partner of a running game is lost: held (h:3296) */
            if (c->pair.has_ready && !memcmp(c->pair.ready, hid, P2_HID)) p2_match_clear_ready(&c->match, c->now, 0);
        } else p2_match_peer_ended(&c->match, c->now, hid); /* Links._peer_ended, h:3223 */
        c->rooms_next = 0;                                  /* chores_t = 0; INFO only as clear_ready and end_patch say */
        break;
    case P2_LK_DGRAM: {
        const p2_lk_dgram_t *g = (const p2_lk_dgram_t *)arg;
        if (g->type == P2_D_DISC || g->type == P2_D_PICK) {
            p2_rooms_dgram(&c->rooms, c->now, hid, g->type, g->body, g->len);
        } else if (g->type == P2_D_ROOM || g->type == P2_D_ROOM_REQ || g->type == P2_D_ROOM_NO) {
            c->stats.room_dgrams++;
            memcpy(c->rx_hid, hid, P2_HID);
            c->rx_ctr = g->ctr;
            p2_rooms_dgram(&c->rooms, c->now, hid, g->type, g->body, g->len);
            c->rooms_next = 0;                              /* chores_t = 0; a room is said by D_ROOM, never by INFO */
        } else if (g->type == P2_RL_D_DATA) {
            p2_relay_data(&c->relay, hid, g->body, g->len);
        } else if (g->type == P2_RL_D_HANGUP) {
            p2_relay_hangup(&c->relay, c->now, hid, g->body, g->len);
        } else if (g->type == P2_MT_D_GO || g->type == P2_MT_D_DECLINE) {
            p2_match_dgram(&c->match, c->now, (unsigned)peer, g->type, g->body, g->len);
        } else if (ls_dgram(c, hid, g->type, g->body, g->len)) {
            ;
        } else if (g->type == P2_D_GAMES_Q) {               /* Links._on_games_q, h:2923 */
            list_sync(c);
            if (p2_glist_asked(&c->gl, c->now, (unsigned)peer, own_plain(c))) {
                p2_gl_src_t src = { c, own_id, own_title };
                unsigned    total = own_total(c), start = 0;
                c->stats.lists_sent++;
                do {
                    size_t n = p2_glist_page(&src, total, c->list_gen, start, c->page);
                    if_send(c, hid, P2_D_GAMES, c->page, n);
                    start += P2_GL_ROWS;
                } while (start < total);
            }
        } else if (g->type == P2_D_GAMES) {                 /* Links._on_games, h:2935 */
            tables_for(c, p2_lobby_games_need(&c->lobby, NULL), p2_glist_need(&c->gl, (unsigned)peer, g->body, g->len));
            if (p2_glist_games(&c->gl, (unsigned)peer, g->body, g->len)) {
                c->stats.lists_got++;
                say(c, "a peer's game list is complete");
            }
        } else {
            c->stats.other_dgrams++;
            c->other_type = g->type;
        }
        break; }
    case P2_LK_STUN: c->stats.stun_asked++; p2_mm_ask_stun(&c->mm, c->now); break;   /* h:3394; taken in this step */
    case P2_LK_SAVE: c->stats.saves++; break;
    default: break;
    }
}

void p2_core_sync_edge(p2_core_t *c, int on) { c->sync_edge = on != 0; c->dirty++; }
void p2_core_say_small(p2_core_t *c, int on) { c->say_small = on != 0; c->dirty++; }

int p2_core_lists_lend(p2_core_t *c, p2_gl_game_t *games, size_t cap) { return p2_glist_lend(&c->gl, games, cap); }
int p2_core_games_lend(p2_core_t *c, p2_game_t *games, size_t cap) { return p2_lobby_games_lend(&c->lobby, games, cap); }
/* The shell is told what the three tables must hold for what is about to be taken (port.tables). */
static void tables_for(p2_core_t *c, size_t card, size_t peers)
{
    if (c->port.tables == NULL) return;
    if (peers > P2_GL_GAMES) peers = P2_GL_GAMES;
    c->port.tables(c->port.ctx, card, peers, p2_lobby_picks_need(&c->lobby, p2_glist_rows(&c->gl) + 1));
}
void p2_core_picks_lend(p2_core_t *c, p2_pick_t *rows, size_t cap) { p2_lobby_picks(&c->lobby, rows, cap); }

/* ---- the pair's frames, which p2_lobby leaves to a later slice (Helper.handle, h:13714-13745). GO stays there:
 * the relayed game it starts is not joined. 1: answered in c->frame. ---- */
#define P2_CORE_SAVE_PIECE     100u     /* SAVE_PIECE, h:557: a disc's sbc_save_get keeps no more */
#define P2_CORE_SAVE_PIECE_MAX 121u     /* SAVE_PIECE_MAX, h:558: a frame's body less SAVE's head */
#define P2_CORE_SAVE_OWN       2        /* SAVE_OWN, h:93: the shared save is the asking Saturn's own */
/* p2_core_ls_shell without a save buffer: a save's buffer from the shell, of `need` bytes. NULL: none (*later 1:
 * the shell said not yet). */
static uint8_t *save_piece(p2_core_t *c, size_t need, int *later)
{
    size_t got = 0;
    void *m = c->ls_take(c->ls_shell_ctx, P2_TAKE_SAVE, need, &got);
    *later = !m && got;
    if (m && got < need) { c->ls_give(c->ls_shell_ctx, m); m = NULL; }
    if (m) c->stats.save_takes++;
    return m;
}
static void my_save_give(p2_core_t *c)
{
    if (c->ls_save == c->my_save) { c->ls_save = NULL; c->ls_save_cap = 0; }
    c->ls_give(c->ls_shell_ctx, c->my_save); c->stats.save_gives++;
    c->my_save = NULL; c->my_save_cap = 0; c->my_save_has = 0; c->save_in_on = 0;
}
static int pair_frame(p2_core_t *c, const ael_frame_t *f, size_t *len)
{
    uint8_t body[2] = { 0, 0 }, type = AEL_T_OK;
    int err;
    switch (f->type) {
    case AEL_T_ASK: case AEL_T_ANSWER:
        if (!f->len || (f->type == AEL_T_ANSWER && f->len < 2)) err = AEL_E_BAD_BODY;
        else err = if_ask(c, f->body[0], f->type == AEL_T_ASK || f->body[1]);
        break;
    case AEL_T_FIND: err = if_find(c, f->body, f->len); if (err == AEL_E_FULL) body[1] = P2_MAX_PEERS; break;
    case AEL_T_CANCEL_FIND: if_cancel_find(c); err = 0; break;
    case AEL_T_UNREADY: err = if_unready(c); break;
    case AEL_T_READY:
        if (f->len < 5) err = AEL_E_BAD_BODY;
        else err = if_ready(c, f->body[0], (uint32_t)f->body[1] << 24 | (uint32_t)f->body[2] << 16 | (uint32_t)f->body[3] << 8 | f->body[4]);
        break;
    case AEL_T_DROP: err = !f->len ? AEL_E_BAD_BODY : if_drop(c, f->body[0]); break;
    case AEL_T_SAVE_PUT: {              /* Helper._save_put, h:13488: total u16, off u16, piece */
        unsigned total, off, n;
        int seat_has;
        if (f->len < 4) { err = AEL_E_BAD_BODY; break; }
        total = (unsigned)f->body[0] << 8 | f->body[1]; off = (unsigned)f->body[2] << 8 | f->body[3]; n = f->len - 4u;
        if (total > P2_LS_SAVE_MAX || off + n > total) { err = AEL_E_BAD_BODY; break; }
        /* one buffer lent for both saves: while we are a seat it is the host's save's, and ours is not kept (the
         * helper reads it only for a game it hosts, h:6702) */
        seat_has = c->ls.on && !c->ls.host && c->ls_save == c->my_save;
        if (c->save_take && off == 0 && total && !(seat_has && c->my_save)) {   /* its buffer: taken now, of its bytes */
            if (c->my_save && c->my_save_cap < total && !c->ls.on) my_save_give(c);
            if (!c->my_save) {
                int later;
                c->my_save = save_piece(c, total, &later);
                c->my_save_cap = c->my_save ? total : 0;
            }
        }
        if (c->save_take && !c->my_save && total && c->ls.on && !c->ls.host) seat_has = 1;  /* none to be had as a seat: not kept */
        else if (c->save_take && c->my_save && c->ls_save != c->my_save) seat_has = 0;
        if (total > c->my_save_cap && !seat_has) { c->stats.save_no_mem++; err = AEL_E_STORE; break; }   /* ours: no room lent */
        if (off == 0) { c->save_in = (uint16_t)total; c->save_in_on = 1; c->save_total = (uint16_t)total; }
        if (!c->save_in_on || c->save_in != total) { err = AEL_E_BAD_BODY; break; }
        if (n && !seat_has) memcpy(c->my_save + off, f->body + 4, n);
        p2_ls_save_moved(&c->ls, secs_of(c->now));
        if (off + n == total) {
            c->my_save_n = (uint16_t)total; c->my_save_has = !seat_has; c->my_save_game = c->lobby.game; c->save_due = 0;
            say(c, total ? "SAVE_PUT: our Saturn's save is here" : "SAVE_PUT: our Saturn has no save");
            c->rooms_next = 0;
        }
        err = 0;
        break; }
    case AEL_T_SAVE_Q: {                /* Helper._save_q, h:13513: off u16 [piece u8] -> SAVE has, total, off, piece */
        uint8_t b[5 + P2_CORE_SAVE_PIECE_MAX];
        const uint8_t *blob = NULL;
        uint16_t total = 0;
        unsigned off, size, n = 0;
        if (f->len < 2) { err = AEL_E_BAD_BODY; break; }
        off = (unsigned)f->body[0] << 8 | f->body[1];
        size = f->len >= 3 && f->body[2] ? (f->body[2] < P2_CORE_SAVE_PIECE_MAX ? f->body[2] : P2_CORE_SAVE_PIECE_MAX) : P2_CORE_SAVE_PIECE;
        p2_ls_save_moved(&c->ls, secs_of(c->now));
        if (c->ls.on && !ls_offered(c)) { err = AEL_E_BUSY; break; }       /* never "no save" */
        memset(b, 0, 5);
        if (c->ls.on && p2_ls_shared(&c->ls, &blob, &total)) {
            b[0] = c->ls.host ? P2_CORE_SAVE_OWN : 1;
            b[1] = (uint8_t)(total >> 8); b[2] = (uint8_t)total; b[3] = (uint8_t)(off >> 8); b[4] = (uint8_t)off;
            if (off < total) { n = total - off < size ? total - off : size; memcpy(b + 5, blob + off, n); }
        }
        *len = ael_enc_frame(AEL_T_SAVE, f->seq, b, 5 + n, c->frame, sizeof c->frame);
        return *len != 0; }
    case AEL_T_GO:                      /* h:13733-13748 */
        if (f->len < 5) { err = AEL_E_BAD_BODY; break; }
        if (c->ls.on && c->ls.pending) {                    /* a lockstep start's GO comes first (h:13737) */
            if (!ls_offered(c) || !p2_ls_go(&c->ls, secs_of(c->now), (uint32_t)f->body[1] << 24 | (uint32_t)f->body[2] << 16 | (uint32_t)f->body[3] << 8 | f->body[4])) {
                err = AEL_E_NO_MATCH;
                break;
            }
            *len = ael_enc_frame(AEL_T_GO_ACK, f->seq, NULL, 0, c->frame, sizeof c->frame);
            if (*len && *len <= sizeof c->ls_go_ack) {      /* lockstep mode (Server._control_in, h:15955) */
                memcpy(c->ls_go_ack, c->frame, *len); c->ls_go_ack_len = (uint8_t)*len;
                c->ls_mode = 2; c->ls_go_seq = f->seq; c->ls_go_until = c->now + P2_CORE_GO_RETRY_US;
                ael_dec_init(&c->ls_dec);
            }
            return *len != 0;
        }
        if (!p2_match_go(&c->match, f->body[0], (uint32_t)f->body[1] << 24 | (uint32_t)f->body[2] << 16 | (uint32_t)f->body[3] << 8 | f->body[4])) {
            err = AEL_E_NO_MATCH;
            break;
        }
        *len = ael_enc_frame(AEL_T_GO_ACK, f->seq, NULL, 0, c->frame, sizeof c->frame);
        if (*len && *len <= sizeof c->go_ack) {             /* relay mode (Server._control_in, h:15947) */
            memcpy(c->go_ack, c->frame, *len); c->go_ack_len = (uint8_t)*len;
            c->relay_mode = 2;                              /* from the next byte on; 2: the ack is not sent yet */
            c->go_seq = f->seq; c->go_until = c->now + P2_CORE_GO_RETRY_US; c->hold_on = 0; c->last_raw = c->now;
        }
        return *len != 0;
    default: return 0;
    }
    if (err) { type = AEL_T_ERROR; body[0] = (uint8_t)err; }
    *len = ael_enc_frame(type, f->seq, body, 2, c->frame, sizeof c->frame);
    return *len != 0;
}

/* ---- the call's relay mode: our console's bytes are the game's (Server._relay_in, h:15967-15987) ---- */
static void relay_release(p2_core_t *c)
{
    uint8_t buf[P2_RL_BODY_MAX];
    c->hold_on = 0;
    p2_relay_out(&c->relay, c->hold, c->hold_len, buf);
}
/* 1: the bytes were the game's (or a GO said again); 0: a HELLO came after a silence: the menu is back, and
 * what was held is in c->hold for the caller to read as frames first. */
static int relay_in(p2_core_t *c, const uint8_t *d, size_t n)
{
    uint8_t buf[P2_RL_BODY_MAX];
    ael_dec_t dec;
    ael_frame_t f;
    const uint8_t *q = d;
    size_t left = n;
    if (c->now < c->go_until) {                             /* our GO_ACK was lost: this is not game data */
        ael_dec_init(&dec);
        while (left) {
            int got = 0;
            size_t took = ael_dec_feed(&dec, q, left, &f, &got);
            q += took; left -= took;
            if (!got) break;
            if (f.type == AEL_T_GO && f.seq == c->go_seq) {
                c->stats.relay_go_again++;
                c->port.con_send(c->port.ctx, c->go_ack, c->go_ack_len, 0);
                return 1;
            }
        }
    }
    if (!c->hold_on && c->now - c->last_raw >= P2_CORE_QUIET_US) {
        c->hold_on = 1; c->hold_len = 0; c->hold_until = c->now + P2_CORE_HOLD_US;
        ael_dec_init(&c->hold_dec);
    }
    c->last_raw = c->now;
    if (!c->hold_on) { p2_relay_out(&c->relay, d, n, buf); return 1; }
    for (q = d, left = n; left;) {
        int got = 0;
        size_t took = ael_dec_feed(&c->hold_dec, q, left, &f, &got);
        q += took; left -= took;
        if (!got) break;
        if (f.type == AEL_T_HELLO) {                        /* re-attach: control mode */
            c->stats.relay_reattach++;
            c->relay_mode = 0; c->hold_on = 0;
            ael_dec_init(&c->dec);
            return 0;
        }
    }
    if ((size_t)c->hold_len + n > P2_CORE_HOLD_MAX) {       /* too much for a HELLO: it is the game's */
        relay_release(c);
        p2_relay_out(&c->relay, d, n, buf);
        return 1;
    }
    memcpy(c->hold + c->hold_len, d, n);
    c->hold_len = (uint8_t)(c->hold_len + n);
    return 1;
}

/* ---- the console's call ---- */
static void call_acts(p2_core_t *c, unsigned bits)
{
    if (bits & P2_CALL_ENDED) {                             /* Helper.call_ended, h:13262-13270 */
        c->relay_mode = 0; c->hold_on = 0;
        if (c->match.patch.has && c->match.patch.active && (c->lobby.hello || c->resumed)) p2_relay_hold(&c->relay, c->now, 1, 0, 0);
        else if (c->lobby.hello) {
            p2_match_end_patch(&c->match);
            p2_match_clear_ready(&c->match, c->now, c->lobby.view.ver < 5);
            c->where = P2_W_AWAY; c->ls_partner = 0;        /* h:13763 */
        }
        c->resumed = 0;
        p2_lobby_call_ended(&c->lobby);
    }
    if (bits & P2_CALL_ENDED) {                             /* Helper.call_ended, h:13261 */
        c->ls_mode = 0;
        p2_call_game(&c->call, 0);
        if (!p2_ls_reattach(&c->ls, secs_of(c->now)) && c->ls.on && c->ls.active)
            p2_ls_end(&c->ls, secs_of(c->now), P2_LS_WHY_CALLER, 1, 1);         /* "local call ended" */
    }
    if ((bits & P2_CALL_NEW) && c->match.patch.has && c->match.patch.active) {     /* a game's redial (h:15678) */
        p2_relay_resume(&c->relay);
        c->resumed = 1;                 /* call["resumed"] */
        c->relay_mode = 1; c->hold_on = 0; c->go_until = 0;
        c->last_raw = c->now >= P2_CORE_QUIET_US ? c->now - P2_CORE_QUIET_US : 0;   /* a HELLO still re-attaches */
    }
    if (bits & P2_CALL_NEW) {
        c->kept_line = !c->line_new;                        /* a new call on the line we kept (h:15731) */
        c->line_new = 0;
        c->ls_offered = 0;
        p2_lobby_call(&c->lobby);
    }
    if (bits & P2_CALL_REATTACH) p2_lobby_reattached(&c->lobby);
}

/* ---- the room's lockstep game (Lockstep as the rooms, POLL and the call use it). The engine is p2_ls; here
 * are the room's configuration (rcfg), the host's start once the consoles are on the disc, the call's lockstep
 * mode and what the engine's events do to the rest. Not joined: the disc versions' check, the shared save of a host. ---- */
static int ls_src_of(const p2_core_t *c, const uint8_t *hid)
{
    if (zero8(hid)) return -1;
    for (int s = 0; s < c->ls_nsrc; s++) if (!memcmp(c->ls_hids[s], hid, P2_HID)) return s;
    return -1;
}
static unsigned rc_fill(const p2_room_start_t *st, uint8_t out[P2_CORE_LS_SRCS][P2_HID])   /* plays, then watchers */
{
    unsigned n = 0;
    for (unsigned k = 0; k < st->n_plays && n < P2_CORE_LS_SRCS; k++) memcpy(out[n++], st->plays[k], P2_HID);
    for (unsigned k = 0; k < st->n_watchers && n < P2_CORE_LS_SRCS; k++) memcpy(out[n++], st->watchers[k], P2_HID);
    return n;
}
static int rc_find(uint8_t t[P2_CORE_LS_SRCS][P2_HID], unsigned n, const uint8_t *hid)
{
    for (unsigned s = 0; s < n; s++) if (!memcmp(t[s], hid, P2_HID)) return (int)s;
    return -1;
}
static int ls_io_unsent(void *ctx) { p2_core_t *c = (p2_core_t *)ctx; return c->port.udp_unsent(c->port.ctx); }
static void ls_io_send(void *ctx, int to_src, uint8_t dtype, const uint8_t *body, size_t n)
{
    p2_core_t *c = (p2_core_t *)ctx;
    if (to_src < 0 || to_src >= c->ls_nsrc || zero8(c->ls_hids[to_src])) return;
    if_send(c, c->ls_hids[to_src], dtype, body, n);
}
static int ls_io_peer(void *ctx, int src)
{
    p2_core_t *c = (p2_core_t *)ctx;
    int r = src < 0 || src >= c->ls_nsrc ? -1 : p2_links_find(c->links, c->ls_hids[src]);
    if (r < 0) return 0;
    return ((c->links->peers[r].flags & P2_PF_SESS) ? 1 : 0) | (c->links->peers[r].state == P2_PS_LINKED ? 2 : 0) |
           (c->links->peers[r].xflags & P2_X_VIA ? 0 : 4);
}
/* Lockstep._edge_linked, h:7708: each names the other in its last INFO; one we do not know says nothing against it */
static int ls_io_linked(void *ctx, int a, int b)
{
    p2_core_t *c = (p2_core_t *)ctx;
    int ra = a < 0 || a >= c->ls_nsrc ? -1 : p2_links_find(c->links, c->ls_hids[a]);
    int rb = b < 0 || b >= c->ls_nsrc ? -1 : p2_links_find(c->links, c->ls_hids[b]);
    const p2_lpeer_t *x, *y;
    if (ra < 0 || rb < 0) return 1;
    x = &c->links->peers[ra]; y = &c->links->peers[rb];
    if (!(x->flags & P2_PF_MEMBERS) || !(y->flags & P2_PF_MEMBERS)) return 1;
    return names(c, x, y->hid) && names(c, y, x->hid);
}
/* Peer.rtt_samples (h:1109, h:2885): the links keep the last 64 of a peer, in ms, and when the last came; those
 * before it are placed a second apart (an INFO a second). */
static int ls_io_rtt(void *ctx, int src, uint16_t *at, uint16_t *ms, double *when)
{
    p2_core_t *c = (p2_core_t *)ctx;
    int r = src < 0 || src >= c->ls_nsrc ? -1 : p2_links_find(c->links, c->ls_hids[src]);
    const p2_lpeer_t *p = r < 0 ? NULL : &c->links->peers[r];
    unsigned left;
    if (!p) return 0;
    left = *at == P2_LS_RTT_ALL ? p->rtt_n : (uint8_t)(p->rtt_at - *at);
    if (left > p->rtt_n) left = p->rtt_n;               /* more came than are held */
    *at = (uint8_t)(p->rtt_at - left);
    if (!left) return 0;
    *ms = p->rtt_ring[*at % P2_RTT_RING];
    *when = secs_of(c->now) - (double)(int32_t)((uint32_t)MS(c->now) - p->echo_at) / 1000.0 - (double)(left - 1);
    *at = (uint8_t)(*at + 1);
    return 1;
}
int p2_core_ls_rtt(p2_core_t *c, int src, uint16_t *at, uint16_t *ms)
{
    double when;
    return ls_io_rtt(c, src, at, ms, &when);
}
static void ls_io_console(void *ctx, const uint8_t *d, size_t n)   /* Server._ls_to_saturn, h:15866 */
{
    p2_core_t *c = (p2_core_t *)ctx;
    uint8_t reset[16];
    size_t  rn = p2_ls_reset(reset);
    if (!c->call.up || !c->ls_mode) return;
    if (n == rn && !memcmp(d, reset, rn)) p2_call_reset_sent(&c->call, c->now);
    c->port.con_send(c->port.ctx, d, n, 0);                 /* paced by the engine already (p2_ls_feed) */
}
static int ls_io_ask(void *ctx, int what, uint32_t arg)
{
    p2_core_t *c = (p2_core_t *)ctx;
    (void)arg;
    switch (what) {
    case P2_LS_ASK_RETRY_BOOT:          /* Helper._retry_boot, h:12932: no launcher here; a menu loads it at its HELLO */
        return (c->lobby.load.c_caps & AEL_CAP_LOADS_DISCS) || c->lobby.load.sat_menu;
    case P2_LS_ASK_HOOK_RESET: return 1;                    /* Helper._hook_resets: this helper loads no disc itself */
    case P2_LS_ASK_LEAVE_TO_ROOM: default: return 0;        /* no launcher; nothing is buffered to drain */
    }
}
static void pt_want_done(void *ctx);
/* The line the room is told about a source of our session (Lockstep._seat_news, h:7095; _empty_check, h:7123).
 * how 0: the others play on; 1: nobody plays now; 2: the game is over for everyone. The helper's short lines (the
 * wire carries AEL_NEWS_MAX); a name the links do not know reads PLAYER (Rooms.name_of, h:9545, without the room's
 * own names, which the rooms keep). Returns the length. */
static size_t ls_src_name(p2_core_t *c, int src, uint8_t name[P2_NAME_MAX])
{
    size_t nl = 6;
    memcpy(name, "PLAYER", 6);
    if (src >= 0 && src < (int)c->ls_nsrc) {
        const uint8_t *h = c->ls_hids[src];
        int r;
        if (!memcmp(h, c->links->hid, P2_HID)) { nl = c->lobby.name_len; memcpy(name, c->lobby.name, nl); }
        else if ((r = p2_links_find(c->links, h)) >= 0 && c->links->peers[r].name_len)
            nl = (size_t)p2_links_shown_name(c->links, r, name);
    }
    return nl;
}
static size_t ls_news_text(p2_core_t *c, int kind, int src, int how, uint8_t out[AEL_NEWS_MAX])
{
    static const char *const tail[2][3] = {
        { " left: an idle pad now", " left: nobody plays", " left - the game is over" },
        { " didn't load: playing on", " didn't load: nobody plays", " didn't load - the game is over" } };
    static const char nobody[] = "Nobody is playing - the game is over";
    uint8_t name[P2_NAME_MAX];
    size_t  nl, tl;
    const char *t;
    if (kind == P2_LS_NEWS_LEFT || kind == P2_LS_NEWS_NO_LOAD) {
        nl = ls_src_name(c, src, name);
        t = tail[kind == P2_LS_NEWS_NO_LOAD][how];
        tl = strlen(t);
        if (nl + tl <= AEL_NEWS_MAX) { memcpy(out, name, nl); memcpy(out + nl, t, tl); return nl + tl; }
    }
    if (how != 2) return 0;
    memcpy(out, nobody, sizeof nobody - 1);
    return sizeof nobody - 1;
}
/* A Per player game's own lines (h:7746, h:7779): a watcher whose link does not keep up, or a seat (src) with no
 * link to another (to) that a too old helper cannot do without. */
static size_t ls_news_link(p2_core_t *c, int kind, int src, int to, uint8_t out[AEL_NEWS_MAX])
{
    static const char far_[] = " stopped watching: bad link", no[] = " is out: no link to ", idle[] = " is an idle pad now";
    uint8_t a[P2_NAME_MAX], b[P2_NAME_MAX];
    size_t  al = ls_src_name(c, src, a), bl = 0;
    const char *t = far_;
    if (kind == P2_LS_NEWS_NO_LINK) {
        t = no;
        bl = ls_src_name(c, to, b);
        if (al + strlen(t) + bl > AEL_NEWS_MAX) { t = idle; bl = 0; }
    }
    if (al + strlen(t) + bl > AEL_NEWS_MAX) return 0;
    memcpy(out, a, al); memcpy(out + al, t, strlen(t)); memcpy(out + al + strlen(t), b, bl);
    return al + strlen(t) + bl;
}
static char *put_s(char *o, const char *end, const char *s) { while (*s && o < end) *o++ = *s++; *o = 0; return o; }
static char *put_n(char *o, const char *end, uint32_t v)
{
    char d[11];
    int  i = 10;
    d[i] = 0;
    do d[--i] = (char)('0' + v % 10); while (v /= 10);
    return put_s(o, end, d + i);
}
/* What the game we host compared of the consoles' checks, as the helper's summary says it (desync_text, h:4718;
 * QUESTIONS-HELPER 87): every 10 s and at its end. A console whose checks never came is not named. */
static void ls_report(p2_core_t *c)
{
    const p2_ls_relay_t *r = &c->ls.relay;
    char t[320], *o = t;
    const char *end = t + sizeof t - 1;
    int first = 1;
    c->ls_said = c->now;
    if (!c->ls.host) return;
    o = put_s(o, end, "lockstep: desyncs ");
    o = r->checked_n ? put_n(o, end, r->desync) : put_s(o, end, "unknown");
    if (r->first_desync != P2_LS_NONE) { o = put_s(o, end, " (first at frame "); o = put_n(o, end, (uint32_t)r->first_desync); o = put_s(o, end, ")"); }
    o = put_s(o, end, "; checks compared: ");
    if (!r->checked_n) { put_s(o, end, "none"); say(c, t); return; }
    o = put_n(o, end, r->checked_n);
    o = put_s(o, end, " runs");
    for (int s = 0; s < r->nsrc; s++) {
        if ((r->dead >> s & 1) || !r->checked_n_of[s]) continue;
        o = put_s(o, end, ", ");
        o = put_s(o, end, s < r->seats ? "seat " : "watcher ");
        o = put_n(o, end, (uint32_t)(s < r->seats ? s + 1 : s - r->seats + 1));
        o = put_s(o, end, " ");
        o = put_n(o, end, r->checked_n_of[s]);
        first = 0;
    }
    if (first) put_s(o, end, ", none now");
    say(c, t);
}
static const char *mode_name(int m)             /* DELAY_MODES, h:476 */
{
    static const char *const T[] = { "adaptive", "fixed", "breaks", "edge" };
    return m >= 0 && m < 4 ? T[m] : "?";
}
/* The delay's changes in the helper's words (h:7732, h:8616), one line a second at the most: a break can bring one a run. */
static void ls_delay_say(p2_core_t *c, int own, int32_t from, int32_t to, int32_t frame)
{
    char t[200], *o = t;
    const char *end = t + sizeof t - 1;
    int any = 0;
    if (c->ls_delay_said && c->now - c->ls_delay_said < 1000000u) { c->ls_delay_more++; return; }
    c->ls_delay_said = c->now ? c->now : 1;
    o = put_s(o, end, own ? "lockstep: our delay " : "lockstep: input delay ");
    if (from >= 0) { o = put_n(o, end, (uint32_t)from); o = put_s(o, end, " -> "); }
    o = put_n(o, end, (uint32_t)to);
    o = put_s(o, end, own ? " frames after frame " : " frames at frame ");
    o = put_n(o, end, frame < 0 ? 0u : (uint32_t)frame);
    for (int s = 0; !own && s < c->ls.c.nsrc; s++) {
        int k = p2_ls_ask_runs(&c->ls, s);
        if (k < 0) continue;
        o = put_s(o, end, any ? ", " : " (asks: ");
        o = put_s(o, end, s < c->ls.c.seats ? "seat " : "watcher ");
        o = put_n(o, end, (uint32_t)(s < c->ls.c.seats ? s + 1 : s - c->ls.c.seats + 1));
        o = put_s(o, end, " ");
        o = put_n(o, end, (uint32_t)k);
        any = 1;
    }
    if (any) o = put_s(o, end, ")");
    if (c->ls_delay_more) { o = put_s(o, end, "; changes before it without a line: "); put_n(o, end, c->ls_delay_more); c->ls_delay_more = 0; }
    say(c, t);
}
static void ls_io_event(void *ctx, int ev, int32_t a, int32_t b, int32_t d)
{
    p2_core_t *c = (p2_core_t *)ctx;
    switch (ev) {
    case P2_LS_EV_GO:                   /* Lockstep.go, h:6757-6763 */
        if (c->rcfg.on && c->pair.want == (uint32_t)a) pt_want_done(c);    /* the room's start is used up */
        c->where = P2_W_PLAYING; c->ls_partner = 1;
        break;
    case P2_LS_EV_END: {                /* Lockstep.end, h:6819-6832: rcfg, then the rooms */
        static const char *const why[] = { "", "a new session", "our console did not take the START",
            "our console did not take the START (the save's transfer)", "our player left the game",
            "the host switches the game", "the host ended the room's game", "nobody plays any more",
            "our console went quiet", "ended here", "a seat's end", "a seat's helper silent", "a seat never showed", "the host's helper is lost",
            "the host gave us up", "this adapter's limit for a Per player game" };
        uint32_t sid = c->ls_sid;
        ls_report(c);
        if (a == P2_LS_WHY_CUT_OFF) p2_rooms_tell(&c->rooms, c->now, "Your link broke: back in the room");      /* _cut_home, h:9025 */
        say(c, "lockstep: the session ended:");
        say(c, a >= 0 && a < (int32_t)(sizeof why / sizeof why[0]) ? why[a] : "?");
        c->stats.ls_ended++;
        c->ls_sid = 0;
        if (c->rcfg.on && c->rcfg.st.sid == sid) c->rcfg.on = 0;
        if (b) {                        /* nobody played it any more (_empty_check, h:7123) */
            char   t[AEL_NEWS_MAX + 1];
            size_t n = ls_news_text(c, b, d, 2, (uint8_t *)t);
            t[n] = 0;
            p2_rooms_session_end(&c->rooms, c->now, sid, t);
        } else p2_rooms_session_end(&c->rooms, c->now, sid, NULL);
        c->rooms_next = 0;
        break; }
    case P2_LS_EV_STOP_DONE: p2_rooms_switch_go(&c->rooms, c->now, c->ls_stop_rid); c->rooms_next = 0; break;
    case P2_LS_EV_START_CANCELLED: p2_lobby_start_cancelled(&c->lobby, c->ls_game); break;   /* Helper._start_cancelled */
    case P2_LS_EV_RETURNING: if_set_returning(c, 1); break; /* Lockstep._leave_for, h:6861 */
    case P2_LS_EV_RESET_NEEDED: c->reset_needed = 1; c->stats.ls_later++; break;
    case P2_LS_EV_AWAY: c->where = P2_W_AWAY; c->ls_partner = 0; break;       /* _quiet_away */
    case P2_LS_EV_NEWS: {               /* Lockstep._seat_news, h:7095 */
        uint8_t t[AEL_NEWS_MAX];
        size_t  n = a == P2_LS_NEWS_FAR || a == P2_LS_NEWS_NO_LINK ? ls_news_link(c, a, b, d, t) : ls_news_text(c, a, b, d ? 1 : 0, t);
        if (n) p2_rooms_game_news(&c->rooms, c->now, t, n);
        break; }
    case P2_LS_EV_DROP_LINE: c->stats.ls_later++; break;
    case P2_LS_EV_DELAY: ls_delay_say(c, 0, a, b, d); break;
    case P2_LS_EV_PP_DELAY: if (!c->ls.host) ls_delay_say(c, 1, a, b, d); break;        /* the host's own has a line as every seat's */
    case P2_LS_EV_MODE: {               /* h:8509 */
        char t[96], *o = t;
        const char *end = t + sizeof t - 1;
        o = put_s(o, end, "lockstep: input delay mode "); o = put_s(o, end, mode_name(a)); o = put_s(o, end, " -> ");
        o = put_s(o, end, mode_name(b)); o = put_s(o, end, " at frame "); put_n(o, end, d < 0 ? 0u : (uint32_t)d);
        say(c, t);
        break; }
    case P2_LS_EV_PP_DROPPED: c->stats.ls_edge_dropped++; say(c, "lockstep: dropped a D_LS_EDGE"); break;
    case P2_LS_EV_PP_SEAT: case P2_LS_EV_PP_VIA: {      /* h:7812, h:7721 */
        char t[96], *o = t;
        const char *end = t + sizeof t - 1;
        o = put_s(o, end, ev == P2_LS_EV_PP_SEAT ? "lockstep: Per player: seat " : "lockstep: Per player: pads do not reach console ");
        o = put_n(o, end, (uint32_t)a + 1);
        o = put_s(o, end, ev == P2_LS_EV_PP_SEAT ? "'s delay " : ", we pass them on: console ");
        o = put_n(o, end, (uint32_t)b + (ev == P2_LS_EV_PP_VIA));
        if (ev == P2_LS_EV_PP_SEAT) { o = put_s(o, end, " from frame "); put_n(o, end, (uint32_t)d); } else put_s(o, end, "'s");
        say(c, t);
        break; }
    case P2_LS_EV_PP_IDLE: case P2_LS_EV_PP_STALL: {        /* h:6884, h:7993 */
        char t[256], *o = t;
        const char *end = t + sizeof t - 1;
        uint8_t nm[P2_NAME_MAX + 1];
        c->stats.ls_edge_stalls += ev == P2_LS_EV_PP_STALL;
        o = put_s(o, end, ev == P2_LS_EV_PP_STALL ? "lockstep: release stalled at frame " : "lockstep: ");
        if (ev == P2_LS_EV_PP_STALL) { o = put_n(o, end, (uint32_t)a); o = put_s(o, end, b < 0 ? " waiting on the host's horizon" : " waiting on"); }
        for (int s = 0; s < c->ls_nsrc; s++) {
            if (ev == P2_LS_EV_PP_STALL ? b < 0 || !((uint32_t)d >> s & 1) : s != a) continue;
            nm[ls_src_name(c, s, nm)] = 0;
            o = put_s(o, end, " seat "); o = put_n(o, end, (uint32_t)s + 1);
            o = put_s(o, end, " ("); o = put_s(o, end, (const char *)nm); o = put_s(o, end, ")");
        }
        if (ev == P2_LS_EV_PP_IDLE) { o = put_s(o, end, " left; an idle pad from frame "); put_n(o, end, (uint32_t)b); }
        say(c, t);
        break; }
    default: break;                     /* the helper's log lines and the game-over of a launcher */
    }
}
static void ls_begin_say(p2_core_t *c, int host)
{
    c->stats.ls_begun++;
    c->ls_sid = c->ls.c.sid; c->ls_game = c->ls.c.game; c->ls_reload_sent = 0;
    c->ls_dmode = c->ls.c.dmode;
    say(c, host ? "lockstep: the room's game begins, we host it" : "lockstep: the room's game begins, START from its host");
    {
        char t[120], *o = t;
        const char *end = t + sizeof t - 1;
        c->ls_delay_said = 0; c->ls_delay_more = 0;
        o = put_s(o, end, c->ls.c.src < c->ls.c.seats ? "lockstep: seat " : "lockstep: source ");
        o = put_n(o, end, c->ls.c.src + 1u); o = put_s(o, end, " of "); o = put_n(o, end, c->ls.c.seats);
        o = put_s(o, end, ", delay "); o = put_n(o, end, c->ls.c.delay);
        o = put_s(o, end, ", input delay mode "); put_s(o, end, mode_name(c->ls.pp ? P2_DM_EDGE : c->ls.c.dmode));
        say(c, t);
    }
    if (c->ls.pp) say(c, "lockstep: every helper decides its own seat's pads; no host bundles");
    if (!host && c->ls_save && c->ls_save == c->my_save && c->my_save_has) {    /* one buffer: now the host's save's */
        c->my_save_has = 0; c->stats.save_given_up++;
    }
    c->ls_said = c->now;
    c->rooms_next = 0;
}
/* The room's facts of a session of rcfg, with our source in t (plays, then watchers). 0: we are not in it. */
static int ls_room_cfg(p2_core_t *c, p2_ls_cfg_t *g, uint8_t t[P2_CORE_LS_SRCS][P2_HID], unsigned *nsrc)
{
    const p2_room_start_t *st = &c->rcfg.st;
    p2_room_game_t rg;
    int me, host;
    *nsrc = rc_fill(st, t);
    me = rc_find(t, *nsrc, c->links->hid);
    host = rc_find(t, *nsrc, st->lshost);
    if (me < 0 || host < 0) return 0;
    memset(g, 0, sizeof *g);
    p2_room_game(c->rooms.has_mine ? c->rooms.room.title : NULL, c->rooms.has_mine ? c->rooms.room.title_len : 0, st->game, &rg);
    g->sid = st->sid; g->game = st->game; g->seats = st->n_plays; g->width = st->pad; g->nsrc = (uint8_t)*nsrc;
    g->delay = st->delay; g->src = (uint8_t)me; g->host_src = (uint8_t)host; g->room = 1;
    g->dmode = c->rcfg.dmode == P2_DM_EDGE ? P2_DM_ADAPTIVE : c->rcfg.dmode;       /* delay_mode, h:6610 */
    g->game_fixed = -1;                 /* ROOM_FIXED_DELAY is empty in this helper (h:606) */
    g->active_player = 1;               /* --active-player's default (h:1174) */
    g->room_active = rg.active;
    g->waits = c->ls_waits;
    g->save_buf = c->ls_save; g->save_cap = (uint16_t)(c->ls_save_cap > 0xFFFF ? 0xFFFF : c->ls_save_cap);
    return 1;
}
/* A seat's session in a Per player room, its sources (plays, then watchers) `nsrc`. kind: cfg.per_player. */
static void ls_pp_cfg(p2_ls_cfg_t *g, unsigned nsrc, int kind, uint16_t up_bps)
{
    g->up_bps = up_bps; g->per_player = (uint8_t)kind; g->pp = &p2_ls_pp_ops; g->pp_rtt = ls_io_rtt; g->pp_linked = ls_io_linked; g->pp_nsrc = (uint8_t)nsrc;
}
/* The sources as a Per player START names them (h:7638-7645): the plays, then the host's own list of the watching
 * consoles' helpers. 0: we are not the source it says. */
static int ls_pp_srcs(p2_core_t *c, p2_ls_cfg_t *g, uint8_t t[P2_CORE_LS_SRCS][P2_HID], unsigned *nsrc, const uint8_t *body, size_t n)
{
    unsigned k = n > 18 ? body[18] : 0, plays = c->rcfg.st.n_plays;
    int me;
    ls_pp_cfg(g, 0, c->rcfg.dmode == P2_DM_EDGE ? 1 : 2, c->dte.bps);
    if (!k || n < 19 + 8 * (size_t)k) return 1;
    if (plays + k > P2_CORE_LS_SRCS) return 0;
    memcpy(t[plays], body + 19, (size_t)k * P2_HID);
    *nsrc = plays + k;
    me = rc_find(t, *nsrc, c->links->hid);
    if (me < 0 || me != body[10]) return 0;
    g->src = (uint8_t)me; g->nsrc = g->pp_nsrc = (uint8_t)*nsrc;
    return 1;
}
/* What the shell lends at the most: the block lent for good, or what it said a take would bring. */
static size_t ls_cap(const p2_core_t *c)
{
    return c->ls_take ? (c->ls_taken && c->ls_mem_cap > c->ls_take_cap ? c->ls_mem_cap : c->ls_take_cap)
                      : (c->ls_mem ? c->ls_mem_cap : 0);
}
/* A room we would host whose block does not fit as it is: the collector by place, which is smaller (cfg.by_place). */
static void ls_place(const p2_core_t *c, p2_ls_cfg_t *g)
{
    if (!g->per_player && p2_ls_size(g, 1) > ls_cap(c)) g->by_place = 1;
}
/* Whether what the shell lends (less spare) holds our part of a game: in the room as it stands, else with one other
 * player. Sized as ls_room_cfg does once a start is made; a game through the relay needs no block. */
static int own_fits(const p2_core_t *c, uint32_t game, const uint8_t *title, size_t tn, size_t spare)
{
    const p2_room_t *r = c->rooms.has_mine ? &c->rooms.room : NULL;
    int              host = r && !memcmp(r->host, c->links->hid, P2_HID);
    unsigned         n = r && r->n_members > 2 ? r->n_members : 2, seats, sat;
    size_t           cap = ls_cap(c);
    p2_room_game_t   rg;
    p2_ls_cfg_t      g;
    p2_room_game(title, tn, game, &rg);
    if ((!c->ls_take && !c->ls_mem) || rg.kind != P2_K_LOCKSTEP) return 1;
    cap = cap > spare ? cap - spare : 0;
    sat = seats = n < rg.seats ? n : rg.seats;
    if (r && r->game == game) {         /* its seats as they are taken: an empty one below the last is a source too */
        unsigned last = 0, taken = 0;
        for (unsigned i = 0; i < rg.seats && i < P2_ROOM_SEATS; i++)
            if (!zero8(r->seats[i].hid)) { last = i + 1; taken++; }
        if (last) { seats = last; sat = taken; }
    }
    memset(&g, 0, sizeof g);
    g.game = game; g.seats = (uint8_t)seats; g.width = rg.pad; g.delay = rg.delay; g.room = 1; g.room_active = rg.active;
    g.nsrc = (uint8_t)(seats + (n > sat ? n - sat : 0));
    if (host) {
        ls_place(c, &g);                /* a Per player game that does not fit its host is bundled (ls_try_start) */
        return p2_ls_size(&g, 1) <= cap;
    }
    if (p2_ls_size(&g, 0) > cap) return 0;
    if (r && r->dmode == P2_DM_EDGE) {
        ls_pp_cfg(&g, g.nsrc, 1, c->dte.bps);
        return p2_ls_size(&g, 0) <= cap;
    }
    return 1;
}
#define FIT_SPARE 512u                  /* a game that did not fit comes back with that much to spare: no to and fro */
/* Looked at again when the list, the room or what the shell lends is another; not while a start stands or a game runs. */
static void fits_look(p2_core_t *c)
{
    const p2_room_t *r = c->rooms.has_mine ? &c->rooms.room : NULL;
    uint32_t h = 2166136261u, v[6];
    int changed = 0, no;
    if (c->ls_taken || c->ls.on || c->rcfg.on) {
        if (c->list_stale) c->fit_key = 0;      /* another list meanwhile: looked at when that is over */
        return;
    }
    v[0] = (uint32_t)ls_cap(c); v[1] = r ? r->game : 0; v[2] = r ? r->n_members : 0; v[3] = r ? r->dmode + 1u : 0;
    v[4] = r && !memcmp(r->host, c->links->hid, P2_HID); v[5] = 0;
    for (unsigned i = 0; r && i < P2_ROOM_SEATS; i++) v[5] |= (uint32_t)!zero8(r->seats[i].hid) << i;
    for (unsigned i = 0; i < 6; i++) h = (h ^ v[i]) * 16777619u ^ v[i] >> 16;
    if (h == c->fit_key && !c->list_stale && !(c->fit_room_no && !v[4] && r && r->news_seq != c->fit_news)) return;
    c->fit_key = h;
    for (unsigned k = 0; k < c->lobby.n_games; k++) {
        const p2_game_t *g = &c->lobby.games[k];
        no = !own_fits(c, g->id, g->title, g->title_len, !c->list_stale && fits_not(c, k) ? FIT_SPARE : 0);
        if (no != fits_not(c, k)) { c->fit_no[k >> 3] ^= (uint8_t)(1u << (k & 7)); changed = 1; }
    }
    if (changed) { c->list_stale = 1; c->dirty++; }
    no = r && r->game && if_own_short(c, r->game);
    if (no && (!c->fit_room_no || (!v[4] && r->news_seq != c->fit_news))) {
        /* the room's host is told by our list; our own player by its reason, again when the host's line says less */
        if (!c->fit_room_no) say(c, "lockstep: no memory for the room's game: its host is told that we have it not");
        p2_rooms_game_news(&c->rooms, c->now, (const uint8_t *)P2_NOMEM_TEXT, sizeof P2_NOMEM_TEXT - 1);
    }
    if ((uint8_t)no != c->fit_room_no) c->dirty++;        /* INFO says so at once (P2_X_NO_MEMORY) */
    c->fit_room_no = (uint8_t)no;
    c->fit_news = r ? r->news_seq : 0;
}
static int ls_mem_ok(p2_core_t *c, const p2_ls_cfg_t *g, int host)
{
    if (p2_ls_size(g, host) <= ls_cap(c)) return 1;
    c->stats.ls_no_mem++;
    say(c, "lockstep: no memory for this game's session");
    return 0;
}
/* The console store's rows for this session (QUESTIONS-HELPER 70): as many as the block lent allows, from the
 * engine's 512 up; p2_ls_size prices any count. The helper's store has no end; ours ends at the block. */
#define P2_CORE_FEED_ROWS_MAX 16384u
/* A Per player game's pads: from the core's own 448 frames up to what lets a watching console be as far behind as
 * beside the helper (EDGE_WATCH_FAR), as many as the block allows beside the smallest console store. */
static void ls_pp_rows(p2_ls_cfg_t *g, int host, size_t cap)
{
    g->feed_rows = 512;
    for (unsigned r = P2_EDGE_WATCH_FAR + P2_EDGE_AHEAD_MOST; r > P2_EDGE_ROWS; r -= 8) {
        g->pp_rows = (uint16_t)r;
        if (p2_ls_size(g, host) <= cap) return;
    }
    g->pp_rows = 0;
}
static void ls_rows(const p2_core_t *c, p2_ls_cfg_t *g, int host)
{
    uint32_t lo = 512, hi = P2_CORE_FEED_ROWS_MAX;
    size_t cap = ls_cap(c);
    g->feed_rows = lo;                  /* a block held since the setup that does is filled, not given back for a larger one */
    if (c->ls_taken && p2_ls_size(g, host) <= c->ls_mem_cap) cap = c->ls_mem_cap;
    if (g->per_player) ls_pp_rows(g, host, cap);
    g->feed_rows = hi;
    if (p2_ls_size(g, host) <= cap) return;
    while (hi - lo > 1) {
        uint32_t mid = (lo + hi) / 2;
        g->feed_rows = mid;
        if (p2_ls_size(g, host) <= cap) lo = mid; else hi = mid;
    }
    g->feed_rows = lo;
}
/* The block for a session set up or about to begin (no session runs here). 1: c->ls_mem holds `need` bytes;
 * 0: none; -1: the shell said not yet. */
static int ls_block(p2_core_t *c, size_t need)
{
    size_t got = 0;
    void *mem;
    if (!c->ls_take) return c->ls_mem && need <= c->ls_mem_cap;
    if (c->ls_taken && need <= c->ls_mem_cap) return 1;
    if (c->ls_taken) {
        c->ls_give(c->ls_shell_ctx, c->ls_mem); c->stats.ls_gives++;
        c->ls_mem = NULL; c->ls_mem_cap = 0; c->ls_taken = 0;
    }
    mem = c->ls_take(c->ls_shell_ctx, P2_TAKE_BLOCK, need, &got);
    if (!mem && got) return -1;
    if (!mem || got < need) {
        if (mem) c->ls_give(c->ls_shell_ctx, mem);
        c->stats.ls_no_mem++;
        say(c, "lockstep: no memory for this game's session (the shell had none at the START)");
        return 0;
    }
    c->ls_mem = mem; c->ls_mem_cap = got; c->ls_taken = 1; c->stats.ls_takes++;
    return 1;
}
/* A block taken goes back once no session runs and no console is watched through it; after it the save buffers
 * taken: the one for a host's save, and our own once it holds nothing (its console said HELLO again).
 * A console whose player pressed the leave (its hook's packet said so, leave_hook) is watched in case its game's packets go on
 * (p2_ls.c, leaver_tick); after P2_CORE_LEAVER_S without one it is watched no more. One that only fell silent, as while it loads,
 * said no leave: it is watched as before. */
static void ls_block_back(p2_core_t *c)
{
    if (c->ls_taken && !c->ls.on && c->ls.leaver && c->ls.feed.leave_hook) {
        double now = secs_of(c->now), last = c->ls.feed.last_rx > c->ls.leaver_t ? c->ls.feed.last_rx : c->ls.leaver_t;
        if (now - last >= P2_CORE_LEAVER_S) c->ls.leaver = 0;
    }
    if (!c->rcfg.on) c->ls_want = 0;
    if (c->ls.on || c->ls.leaver || c->rcfg.on) return;
    if (c->ls_taken) {
        c->ls_give(c->ls_shell_ctx, c->ls_mem); c->stats.ls_gives++;
        c->ls_mem = NULL; c->ls_mem_cap = 0; c->ls_taken = 0;
    }
    /* the game's memory is back: a peer whose list left titles out while it was short is asked again */
    if (c->gl.left_out != c->left_out_seen) { c->left_out_seen = c->gl.left_out; p2_glist_again(&c->gl); }
    if (!c->save_take) return;
    if (c->ls_save && c->ls_save != c->my_save) { c->ls_give(c->ls_shell_ctx, c->ls_save); c->stats.save_gives++; }
    c->ls_save = NULL; c->ls_save_cap = 0;
    if (c->my_save && !c->my_save_has && !c->save_in_on) my_save_give(c);
}
/* A seat's buffer for the host's save, of the bytes the START names (p2_ls_on_start reads the same field).
 * 1: held, or none is needed; 0: none to be had; -1: the shell said not yet. */
static int ls_save_take(p2_core_t *c, const uint8_t *body, size_t n)
{
    uint32_t total = n >= 18 ? (uint32_t)body[12] << 8 | body[13] : P2_LS_NO_SAVE;
    int later;
    uint8_t *m;
    if (total == 0 || total == P2_LS_NO_SAVE || total > P2_LS_SAVE_MAX) return 1;
    if (c->ls_save && c->ls_save != c->my_save && c->ls_save_cap >= total) return 1;
    if (c->ls_save && c->ls_save != c->my_save) { c->ls_give(c->ls_shell_ctx, c->ls_save); c->stats.save_gives++; }
    c->ls_save = NULL; c->ls_save_cap = 0;
    m = save_piece(c, total, &later);
    if (!m && later) return -1;
    if (!m && c->my_save && c->my_save_cap < total) {       /* ours is in the way and too small: it gives way */
        my_save_give(c); c->stats.save_given_up++;
        m = save_piece(c, total, &later);
        if (!m && later) return -1;
    }
    if (m) { c->ls_save = m; c->ls_save_cap = total; return 1; }
    if (!c->my_save) return 0;
    c->ls_save = c->my_save; c->ls_save_cap = c->my_save_cap;          /* one buffer for both (ls_begin_say) */
    return 1;
}
#if P2_CORE_NOMEM_RULE != 1
#error "P2_CORE_NOMEM_RULE: only rule 1 is built (p2_core.h)"
#endif
static const char LS_NO_MEM[] = P2_CORE_NOMEM_TEXT;
/* No block for the session the room just started (the adapter's own limit). Hosting: the start ends for the room,
 * which is told why. A seat or a watcher: the helper's protocol has no "not me" once a start is made (a console
 * that does not load holds the room START_LOAD_S, 60 s, and then the host is asked, h:10129), so we leave the
 * room: the start goes on without us at once; our player is told why, and our console is never sent to load. */
static void ls_refuse(p2_core_t *c)
{
    uint32_t sid = c->rcfg.st.sid;
    int host = c->ls_refuse == 1;
    c->ls_refuse = 0;
    if (!c->rcfg.on) return;
    c->rcfg.on = 0;
    if (host) p2_rooms_session_end(&c->rooms, c->now, sid, NULL);
    else {
        ael_roomdo_t d;
        uint8_t arg = 0;
        memset(&d, 0, sizeof d);
        d.op = AEL_RO_LEAVE;
        p2_rooms_do(&c->rooms, c->now, &d, &arg);
    }
    p2_rooms_game_news(&c->rooms, c->now, (const uint8_t *)LS_NO_MEM, sizeof LS_NO_MEM - 1);
    c->dirty++;
}
static void ls_try_start(p2_core_t *c)     /* Lockstep._try_start_room, h:8474 */
{
    const p2_room_start_t *st = &c->rcfg.st;
    uint8_t     t[P2_CORE_LS_SRCS][P2_HID];
    p2_ls_cfg_t g;
    unsigned    nsrc, waiting = 0;
    uint32_t    ready = 0;
    int         blk = 0;
    if (!c->rcfg.on || c->ls.on || memcmp(st->lshost, c->links->hid, P2_HID)) return;
    if (c->now - c->rcfg.t >= P2_CORE_LS_LAPSE_US) {
        say(c, "lockstep: the room's session lapsed before it started");
        c->rcfg.on = 0;
        return;
    }
    if (!(c->away.present && c->where == P2_W_SWITCHBOARD && c->lobby.game == st->game) || c->save_due) return;   /* h:8522 */
    if (!ls_room_cfg(c, &g, t, &nsrc)) return;
    if (p2_vers_held(&c->rooms.vers, st->game, c->links->hid)) return;      /* its disc has not said that it is ours */
    for (unsigned i = 0; i < nsrc; i++) {
        int r;
        if (zero8(t[i]) || !memcmp(t[i], c->links->hid, P2_HID)) continue;
        r = p2_links_find(c->links, t[i]);
        if (r >= 0 && c->links->peers[r].state == P2_PS_LINKED && (c->links->peers[r].flags & P2_PF_SESS) &&
            c->links->peers[r].where == P2_W_SWITCHBOARD && c->links->peers[r].game == st->game &&
            !p2_vers_held(&c->rooms.vers, st->game, t[i])) ready |= 1u << i;
        else waiting++;
    }
    if (waiting && !st->go) return;
    if (c->rcfg.dmode == P2_DM_EDGE) {  /* only when every seat is there (an empty one never decides a pad): else it bundles */
        p2_ls_cfg_t g2 = g;
        int empty = 0;
        for (unsigned i = 0; i < st->n_plays; i++) empty |= zero8(t[i]);
        ls_pp_cfg(&g2, nsrc, 1, c->dte.bps);
        if (waiting) say(c, "lockstep: Per player off (not every console is on the disc): the host bundles");
        else if (empty) say(c, "lockstep: Per player off (an empty seat): the host bundles");
        else if (p2_ls_size(&g2, 1) > ls_cap(c)) say(c, "lockstep: Per player off (no memory for it here): the host bundles");
        else g = g2;
    }
    ls_place(c, &g);
    if (ls_mem_ok(c, &g, 1)) {
        ls_rows(c, &g, 1);
        blk = ls_block(c, p2_ls_size(&g, 1));
        if (blk < 0) return;            /* the shell: not yet. Asked again next pass, until the start lapses */
    }
    if (blk != 1) {                     /* the adapter's own limit: the start ends for the room, which is told why */
        c->ls_refuse = 1;
        ls_refuse(c);
        return;
    }
    memcpy(c->ls_hids, t, sizeof c->ls_hids); c->ls_nsrc = (uint8_t)nsrc;
    g.ready = ready; g.hids = &c->ls_hids[0][0];
    if (c->my_save_has && c->my_save_game == st->game) {    /* the host's own save is the session's (h:6702) */
        g.has_save = 1; g.save = c->my_save; g.save_n = c->my_save_n;
    }
    p2_ls_begin_host(&c->ls, c->ls_mem, &g, secs_of(c->now));
    ls_begin_say(c, 1);
}
/* A start is set up and the shell lends for a game only: its block is asked for now, before any console is
 * sent to load; a shell that has none ends the start as a block that does not fit does. */
static void ls_block_setup(p2_core_t *c)
{
    uint8_t     t[P2_CORE_LS_SRCS][P2_HID];
    p2_ls_cfg_t g;
    unsigned    nsrc;
    int         host = !memcmp(c->rcfg.st.lshost, c->links->hid, P2_HID), r;
    c->ls_want = 0;
    if (!c->ls_take || !c->rcfg.on || !ls_room_cfg(c, &g, t, &nsrc)) return;
    if (host) ls_place(c, &g);
    if (c->rcfg.dmode == P2_DM_EDGE) {  /* its host may still bundle (h:8475): room for either */
        p2_ls_cfg_t g2 = g;
        g2.by_place = 0;
        ls_pp_cfg(&g2, nsrc, 1, c->dte.bps);
        if (p2_ls_size(&g2, host) > p2_ls_size(&g, host) && !(host && p2_ls_size(&g2, 1) > ls_cap(c))) g = g2;
    }
    if (p2_ls_size(&g, host) > ls_cap(c)) return;
    ls_rows(c, &g, host);
    r = ls_block(c, p2_ls_size(&g, host));
    if (r < 0) c->ls_want = 1;
    else if (!r) c->ls_refuse = (uint8_t)(host ? 1 : 2);
}
/* A datagram of the lockstep side from a linked peer. 1: it was one. */
static int ls_dgram(p2_core_t *c, const uint8_t *hid, uint8_t type, const uint8_t *body, size_t n)
{
    switch (type) {
    case P2_D_LS_START: {               /* Lockstep._on_start, h:7574 */
        uint8_t     t[P2_CORE_LS_SRCS][P2_HID];
        p2_ls_cfg_t g;
        unsigned    nsrc;
        int         from, r, ready;
        if (!c->rcfg.on || !ls_room_cfg(c, &g, t, &nsrc)) return 1;
        from = rc_find(t, nsrc, hid);
        if (from < 0 || n < 11) return 1;
        if (n > 11 && (body[11] & 0x80) && !ls_pp_srcs(c, &g, t, &nsrc, body, n)) return 1;
        ready = c->where == P2_W_SWITCHBOARD && c->lobby.game == ((uint32_t)body[4] << 24 | (uint32_t)body[5] << 16 | (uint32_t)body[6] << 8 | body[7]);
        if (!(c->ls.on && c->ls.c.sid == g.sid)) {          /* it would begin: its block, and the sources it names */
            if (!ready) return 1;
            if (!ls_mem_ok(c, &g, 0)) return 1;
            ls_rows(c, &g, 0);
            if (c->ls.on) p2_ls_end(&c->ls, secs_of(c->now), P2_LS_WHY_NEW_SESSION, 0, 1);
            r = ls_block(c, p2_ls_size(&g, 0));
            if (r > 0 && c->save_take) {
                r = ls_save_take(c, body, n);
                g.save_buf = c->ls_save; g.save_cap = (uint16_t)(c->ls_save_cap > 0xFFFF ? 0xFFFF : c->ls_save_cap);
                if (!r) { c->stats.ls_no_mem++; say(c, "lockstep: no memory for this game's save (the shell had none at the START)"); }
            }
            if (r < 0) { c->ls_want = 1; return 1; }        /* not yet: this START is let go, the host says it again */
            if (!r) { c->ls_refuse = 2; return 1; }         /* the room is told (ls_pass) */
            memcpy(c->ls_hids, t, sizeof c->ls_hids); c->ls_nsrc = (uint8_t)nsrc;
            g.hids = &c->ls_hids[0][0];
        } else g.hids = &c->ls_hids[0][0];
        r = p2_ls_on_start(&c->ls, c->ls_mem, secs_of(c->now), from, body, n, &g, ready);
        if (r < 0) c->stats.ls_edge_starts++;
        else if (r > 0) ls_begin_say(c, 0);
        return 1; }
    case P2_D_LS_IN: case P2_D_LS_BUNDLE: case P2_D_LS_END: case P2_D_LS_HEALTH: case P2_D_LS_MAP: case P2_D_LS_SEAT:
    case P2_D_LS_SAVE: case P2_D_LS_STOP: case P2_D_LS_EDGE: case P2_D_LS_LOCAL: case P2_D_LS_ACT: {
        uint32_t cur[4];
        int from = ls_src_of(c, hid), room_host;
        if (!c->ls.on || from < 0) return 1;
        /* D_LS_SEAT is taken from the host of the room we are in, whose start is this session (h:7978) */
        room_host = c->rooms.has_mine && !memcmp(c->rooms.room.host, hid, P2_HID) && p2_rooms_cur(&c->rooms, cur) &&
                    cur[3] == c->ls.c.sid;
        p2_ls_datagram(&c->ls, secs_of(c->now), from, type, body, n, room_host);
        return 1; }
    default: return 0;
    }
}
/* The call's lockstep mode: our console's bytes are the game's (Server._lockstep_in, h:16001). A HELLO: the menu is
 * back, it and what follows it are read as frames. The helper reads the last read's bytes again; here a HELLO comes in
 * pieces of 16 bytes (the port's exchange), so the frame itself is handed on (QUESTIONS-HELPER 88). */
static int ls_in(p2_core_t *c, const uint8_t *d, size_t n)
{
    const uint8_t *q = d;
    size_t left = n;
    int go_again = 0, hello = 0;
    ael_frame_t f;
    while (left && !hello) {
        int got = 0;
        size_t took = ael_dec_feed(&c->ls_dec, q, left, &f, &got);
        q += took; left -= took;
        if (!got) break;
        if (f.type == AEL_T_GO && f.seq == c->ls_go_seq) go_again = 1;
        if (f.type == AEL_T_HELLO) hello = 1;
    }
    if (c->now < c->ls_go_until && go_again) {              /* our GO_ACK was lost: this is not game data */
        c->stats.ls_go_again++;
        c->port.con_send(c->port.ctx, c->ls_go_ack, c->ls_go_ack_len, 0);
        return 1;
    }
    if (hello) {                                            /* re-attach: control mode */
        c->stats.ls_reattach++;
        c->ls_mode = 0;
        p2_call_game(&c->call, 0);
        ael_dec_init(&c->dec);
        {
            uint8_t b[AEL_FRAME_MAX];
            size_t  k = ael_enc_frame(f.type, f.seq, f.body, f.len, b, sizeof b);
            console_in(c, c->now, b, k);
        }
        if (left) console_in(c, c->now, q, left);
        return 1;
    }
    p2_ls_from_saturn(&c->ls, secs_of(c->now), d, n);
    return 1;
}
/* The end of every pass (p2_ls.h: a host's bundles leave from the tick only, after the pass's inputs). */
static void ls_pass(p2_core_t *c)
{
    if (c->ls_want && c->rcfg.on && !c->ls.on) ls_block_setup(c);
    if (c->ls_refuse) ls_refuse(c);
    ls_try_start(c);
    if (c->ls.on && c->rooms.has_mine && c->rooms.room.start.sid == c->ls.c.sid) {  /* the room's mode, live (h:6604) */
        uint8_t m = c->rooms.room.dmode == P2_DM_EDGE ? P2_DM_ADAPTIVE : c->rooms.room.dmode;
        if (m != c->ls_dmode) { c->ls_dmode = m; p2_ls_set_mode(&c->ls, m); }
    }
    if (c->ls.on) p2_ls_tick(&c->ls, secs_of(c->now));
    if (c->ls.on && c->ls.host && c->ls.active && c->now - c->ls_said >= 10000000u) ls_report(c);     /* LS_REPORT_S */
    ls_block_back(c);
}
void p2_core_save_lend(p2_core_t *c, uint8_t *save, size_t cap)
{
    c->my_save = save; c->my_save_cap = save ? (cap > P2_LS_SAVE_MAX ? P2_LS_SAVE_MAX : cap) : 0;
    c->my_save_has = 0; c->save_in_on = 0;
}

void p2_core_ls_shell(p2_core_t *c, p2_core_ls_take_fn take, p2_core_ls_give_fn give, void *ctx, size_t cap,
                      uint8_t *save, size_t save_cap)
{
    if (!c->ls_taken) { c->ls_mem = NULL; c->ls_mem_cap = 0; }
    c->ls_take = take; c->ls_give = give; c->ls_shell_ctx = ctx; c->ls_take_cap = take && give ? cap : 0;
    if (!take || !give) c->ls_take = NULL;
    c->save_take = (uint8_t)(c->ls_take && !save && save_cap);
    if (c->save_take) return;           /* the save buffers held, if any, stay as they are */
    c->ls_save = save; c->ls_save_cap = save_cap;
}
void p2_core_ls_lend(p2_core_t *c, void *mem, size_t cap, uint8_t *save, size_t save_cap)
{
    c->ls_mem = mem; c->ls_mem_cap = cap; c->ls_save = save; c->ls_save_cap = save_cap;
}

/* ---- our part in a start of the room we are in (p2_part_if_t): what can be done before the lockstep engine,
 * the discs' check and the pair's actions are joined; the rest is counted ---- */
static void pt_later(p2_core_t *c) { c->stats.part_later++; }
static void pt_end_wait(void *ctx, const uint8_t hid[P2_HID])       /* Links.end_wait, h:1885 */
{
    p2_core_t  *c = (p2_core_t *)ctx;
    p2_gl_who_t w;
    int         r = !memcmp(hid, c->links->hid, P2_HID) ? -1 : p2_links_find(c->links, hid);
    if (r < 0 && memcmp(hid, c->links->hid, P2_HID)) return;
    who_of(c, r, &w);
    p2_glist_end_wait(&c->gl, c->now, r < 0 ? P2_GL_SELF : (unsigned)r, &w);
}
static void pt_want(void *ctx, uint32_t game, uint64_t now)
{
    p2_core_t *c = (p2_core_t *)ctx;
    p2_match_t *m = &c->match;                              /* h:10572-10573, then _update_ready (h:10586) */
    m->want_t = (m->want_t > m->want_done_t ? m->want_t : m->want_done_t) + 1;
    c->pair.want = game; m->has_want_until = 1; m->want_until = now + P2_MT_WANT_US; c->pair.want_launch = 0; m->want_pick = 1;
    c->rooms_next = 0;                                      /* maybe_start: ready_changed and info follow */
}
static void pt_want_done(void *ctx)
{
    p2_core_t *c = (p2_core_t *)ctx;
    p2_match_t *m = &c->match;                              /* h:10159-10161 */
    m->want_done_t = m->want_t > m->want_done_t ? m->want_t : m->want_done_t;
    c->pair.want = 0; m->has_want_until = 0; c->pair.want_launch = 0;
    c->rooms_next = 0;
}
static void pt_ready(void *ctx) { p2_core_t *c = (p2_core_t *)ctx; p2_match_ready_changed(&c->match, c->now); }
static void pt_info(void *ctx) { ((p2_core_t *)ctx)->dirty++; }
static void pt_end_patch(void *ctx, uint32_t game) { (void)game; p2_match_end_patch(&((p2_core_t *)ctx)->match); }
static void pt_ls_configure(void *ctx, uint32_t rid, const struct p2_room_start *st, uint8_t dmode, uint64_t now)
{
    p2_core_t *c = (p2_core_t *)ctx;                        /* Lockstep.configure_room, h:6588 */
    if (c->ls.on) p2_ls_end(&c->ls, secs_of(c->now), P2_LS_WHY_CALLER, 1, 1);  /* "the room started again" */
    c->rcfg.on = 1; c->rcfg.rid = rid; c->rcfg.dmode = dmode; c->rcfg.t = now; c->rcfg.st = *st;
    say(c, "lockstep: a room's session is set up");
    {   /* the session's block, asked about now: before any console is sent to load (acted on in ls_pass) */
        uint8_t     t[P2_CORE_LS_SRCS][P2_HID];
        p2_ls_cfg_t g;
        unsigned    nsrc;
        int         host = !memcmp(st->lshost, c->links->hid, P2_HID);
        c->ls_refuse = 0;
        if (ls_room_cfg(c, &g, t, &nsrc)) {
            if (host) ls_place(c, &g);      /* as ls_try_start prices it: the collector by place where the larger one does not fit */
            if (!ls_mem_ok(c, &g, host)) c->ls_refuse = (uint8_t)(host ? 1 : 2);
            else if (!host && dmode == P2_DM_EDGE) {
                ls_pp_cfg(&g, nsrc, 1, c->dte.bps);
                if (!ls_mem_ok(c, &g, 0)) c->ls_refuse = 2;
            }
        }
    }
    if (!c->ls_refuse) ls_block_setup(c);       /* a shell that lends for a game only: asked now */
}
static void pt_ls_sync(void *ctx, const struct p2_room_start *st)   /* Rooms._sync_ls, h:10168 */
{
    p2_core_t *c = (p2_core_t *)ctx;
    if (!st || !c->rcfg.on || c->rcfg.st.sid != st->sid) return;
    c->rcfg.st.n_plays = st->n_plays; c->rcfg.st.n_watchers = st->n_watchers; c->rcfg.st.go = st->go;
    memcpy(c->rcfg.st.plays, st->plays, sizeof st->plays);
    memcpy(c->rcfg.st.watchers, st->watchers, sizeof st->watchers);
}
/* Lockstep.on_release(why) of the helper waits while A+B+C+Start is held (h:6915); p2_ls.h has the end alone */
static void pt_ls_release(void *ctx, uint32_t sid)          /* Rooms._unstart, h:10151-10155 */
{
    p2_core_t *c = (p2_core_t *)ctx;
    if (c->rcfg.on && c->rcfg.st.sid == sid) c->rcfg.on = 0;
    if (c->ls.on && c->ls.c.sid == sid) p2_ls_end(&c->ls, secs_of(c->now), P2_LS_WHY_CALLER, 1, 1);
}
static void pt_end_here(void *ctx, uint32_t sid, uint8_t kind, uint32_t game)  /* Rooms._end_here, h:11120 */
{
    p2_core_t *c = (p2_core_t *)ctx;
    if (c->ls.on && c->ls.c.sid == sid) {
        p2_ls_back_to_room(&c->ls, secs_of(c->now));        /* our console is sent back, never left in the game */
        p2_ls_end(&c->ls, secs_of(c->now), P2_LS_WHY_CALLER, 1, 1);
    } else if (kind != P2_K_LOCKSTEP && c->match.patch.has && c->match.patch.game == game) p2_match_end_patch(&c->match);
}
static void pt_ls_stop_all(void *ctx, uint32_t game)        /* Lockstep.stop_all; then p2_rooms_switch_go */
{
    p2_core_t *c = (p2_core_t *)ctx;
    c->ls_stop_rid = c->rooms.has_mine ? c->rooms.room.rid : 0;
    p2_ls_stop_all(&c->ls, secs_of(c->now), game);
}
static int pt_ls_in_game(void *ctx, const uint8_t *hid)     /* ls.srcs less relay.dead */
{
    p2_core_t *c = (p2_core_t *)ctx;
    int s = c->ls.on && c->ls.host ? ls_src_of(c, hid) : -1;
    return s >= 0 && !(c->ls.relay.dead >> s & 1);
}
static int pt_ls_port_wait(void *ctx, const uint8_t *hid)
{
    p2_core_t *c = (p2_core_t *)ctx;
    return p2_ls_port_wait(&c->ls, secs_of(c->now), ls_src_of(c, hid));
}
static void pt_ls_seat_ports(void *ctx, const uint8_t (*hids)[P2_HID], unsigned n)     /* Lockstep.seat_ports */
{
    p2_core_t *c = (p2_core_t *)ctx;
    int8_t srcs[P2_LS_SEATS_MAX];
    if (!c->ls.on || !c->ls.host) return;
    if (n > P2_LS_SEATS_MAX) n = P2_LS_SEATS_MAX;
    for (unsigned i = 0; i < n; i++) srcs[i] = (int8_t)ls_src_of(c, hids[i]);
    p2_ls_seat_ports(&c->ls, secs_of(c->now), srcs, (int)n);
}
static void pt_on_start(void *ctx, uint32_t game) { p2_lobby_partner_pick(&((p2_core_t *)ctx)->lobby, game); }  /* h:12888 */
static void pt_on_unstart(void *ctx, uint32_t game) { p2_lobby_unstart(&((p2_core_t *)ctx)->lobby, game); }     /* h:12940 */
static void pt_start_cancelled(void *ctx, uint32_t game) { p2_lobby_start_cancelled(&((p2_core_t *)ctx)->lobby, game); }
static void pt_discs_begin(void *ctx, uint32_t rid, const uint8_t *title, size_t title_len, const struct p2_room_start *st)
{
    (void)rid; (void)title; (void)title_len; (void)st;
    pt_later((p2_core_t *)ctx);
}
static void pt_discs_end(void *ctx) { pt_later((p2_core_t *)ctx); }

/* ---- the matchmaker and STUN ---- */
static int mm_cand(void *ctx, const p2_mm_addr_t *a)       /* Links._lobby_cand, h:3726 */
{
    p2_core_t *c = (p2_core_t *)ctx;
    int r = p2_links_candidate(c->links, MS(c->now), a);
    say(c, r == 0 ? "the matchmaker named a helper: calling it" : r < 0 ? "the matchmaker named a helper: no room to call it" :
        "the matchmaker named a helper we have");
    return r == 0;
}
static void mm_ext(void *ctx, const p2_mm_addr_t *a)
{
    p2_core_t *c = (p2_core_t *)ctx;
    p2_links_set_ext(c->links, a);
    c->dirty++;                                           /* _info_all, h:3660 */
}
static void mm_in(p2_core_t *c, p2_mm_in_t *in)
{
    const p2_links_t *l = c->links;
    memset(in, 0, sizeof *in);
    in->in_lobby = l->in_lobby; in->present = c->away.present;
    in->full = (uint8_t)p2_links_full(l); in->door = l->door;
    in->house_ok = (uint8_t)p2_links_house_ok(l); in->house_blocked = (uint8_t)p2_links_house_blocked(l);
    in->stun_host = c->stun_srv.port != 0;
    for (int k = 0; k < P2_MAX_PEERS; k++) in->linked = (uint8_t)(in->linked + (l->peers[k].state == P2_PS_LINKED));
    in->has_ext = l->has_ext; in->ext = l->ext;
}
static void stun_send(p2_core_t *c, uint64_t now)           /* one of Links._stun's three tries, 1.5 s each (h:2171) */
{
    uint8_t req[P2_STUN_REQ_LEN];
    c->port.random(c->port.ctx, c->stun_txid, sizeof c->stun_txid);
    p2_stun_request(c->stun_txid, req, sizeof req);
    c->port.udp_send(c->port.ctx, c->stun_srv.ip, c->stun_srv.port, req, sizeof req);
    c->stun_on = 1; c->stun_tries++; c->stun_due = now + 1500000u;
    c->stats.stun_tx++;
}
static void stun_end(p2_core_t *c, uint64_t now, const p2_stun_answer_t *a)
{
    p2_mm_in_t in;
    p2_mm_res_t r;
    memset(&r, 0, sizeof r);
    r.ok = 1;
    if (a) { r.has_addr = 1; memcpy(r.addr.ip, a->ip, 4); r.addr.port = a->port; }
    c->stun_on = 0; c->stun_tries = 0;
    mm_in(c, &in);
    p2_mm_done(&c->mm, now, &in, P2_MM_STUN, &r);
}
static void mm_round(p2_core_t *c, uint64_t now)            /* _lobby_tick from h:3776, after the door's round */
{
    p2_mm_in_t in;
    p2_mm_req_t q;
    if (c->stun_on && now >= c->stun_due) {
        if (c->stun_tries < 3) stun_send(c, now);
        else { say(c, "STUN: no answer"); stun_end(c, now, NULL); }
    }
    mm_in(c, &in);
    p2_mm_tick(&c->mm, now, &in);
    if (!p2_mm_take(&c->mm, &q)) return;
    if (q.op == P2_MM_WAIT)
        say(c, in.linked ? (in.house_ok && !p2_links_house_blocked(c->links) ? "waiting at the matchmaker (linked; the entry is ours)" : "waiting at the matchmaker (linked)")
                         : "waiting at the matchmaker (no link)");
    if (q.op != P2_MM_STUN) { c->mm_out = q; c->has_mm_out = 1; }
    else if (c->stun_srv.port) stun_send(c, now);
    else stun_end(c, now, NULL);
}

void p2_core_stun_server(p2_core_t *c, const uint8_t ip[4], uint16_t port)
{
    memcpy(c->stun_srv.ip, ip, 4); c->stun_srv.port = port;
}

void p2_core_session_end(p2_core_t *c, uint64_t now_us, uint32_t sid, const char *news)
{
    c->now = c->lobby.now = now_us;
    p2_rooms_session_end(&c->rooms, now_us, sid, news);
}

size_t p2_core_mm_take(p2_core_t *c, int *op, char *query, size_t cap)
{
    size_t n;
    if (!c->has_mm_out) return 0;
    n = p2_mm_query(&c->mm, &c->mm_out, query, cap);
    if (n == 0) return 0;
    *op = c->mm_out.op;
    c->has_mm_out = 0;
    c->mm_with_shell = 1;
    return n;
}

void p2_core_mm_done(p2_core_t *c, uint64_t now_us, int op, int ok, const char *body, size_t n)
{
    p2_mm_in_t in;
    p2_mm_res_t r;
    c->now = c->lobby.now = now_us;
    memset(&r, 0, sizeof r);
    if (ok && !p2_mm_parse(op, body, n, &r)) r.ok = 0;      /* not an answer: as a request that failed (h:3631) */
    if (!r.ok && !c->mm.error) say(c, "the matchmaker did not answer; trying again in 10 s");
    c->mm_with_shell = 0;
    if (c->leaving) {               /* the answer no longer matters; the entry's TIMEOUT is asked once, never again */
        if (c->leave_ask) { c->leave_ask = 0; c->has_mm_out = 1; }
        return;
    }
    mm_in(c, &in);
    p2_mm_done(&c->mm, now_us, &in, op, &r);
    flush(c);
}

int p2_core_init(p2_core_t *c, const p2_core_port_t *port, const uint8_t hid[P2_HID], const uint8_t dh_x[32],
                  const uint8_t *name, size_t name_len, p2_game_t *games, size_t games_cap,
                  const uint8_t own_ip[4], uint16_t own_port, uint64_t now_us)
{
    p2_links_cb_t cb;
    memset(c, 0, sizeof *c);
    c->links = port->take && port->give ? (p2_links_t *)port->take(port->ctx, sizeof(p2_links_t)) : NULL;
    if (!c->links) {
        if (port->log) port->log(port->ctx, "the helper was not made: no memory for its links");
        return -1;
    }
    c->port = *port;
    c->now = now_us;
    c->games = games;
    c->where = P2_W_CONNECTING;
    cb.ctx = c; cb.send = lk_send; cb.rand = lk_rand; cb.event = lk_event;
    p2_links_init(c->links, &cb, hid, dh_x, MS(now_us));
    memcpy(c->links->bound.ip, own_ip, 4); c->links->bound.port = own_port; c->links->has_bound = 1;

    c->lif.ctx = c; c->lif.self = if_self; c->lif.peer_at = if_peer_at; c->lif.peer_by_hid = if_peer_by_hid;
    c->lif.rx_ctr = if_rx_ctr; c->lif.title_for = if_title_for; c->lif.peer_has_game = if_peer_has_game; c->lif.own_short = if_own_short;
    c->lif.names = if_names; c->lif.rand32 = if_rand32; c->lif.send = if_send; c->lif.local_changed = if_local_changed;
    c->lif.touch = if_touch; c->lif.set_present = if_set_present; c->lif.set_returning = if_set_returning;
    c->lif.set_online = if_set_online; c->lif.clear_ready = if_clear_ready; c->lif.ask = if_ask;
    c->lif.ready = if_ready; c->lif.unready = if_unready; c->lif.drop = if_drop; c->lif.find = if_find;
    c->lif.cancel_find = if_cancel_find;

    c->rview.ctx = c; c->rview.room_of = rv_room_of; c->rview.mate = rv_mate; c->rview.handle = NULL;

    c->model.ctx = c; c->model.person = md_person; c->model.trailer = md_trailer; c->model.rooms_row = md_rooms_row;
    c->model.room = md_room; c->model.room_member = md_room_member; c->model.room_read = md_room_read;
    c->model.room_do = md_room_do; c->model.pending = md_pending; c->model.name_store = md_name_store;
    c->model.event = md_event; c->model.random = md_random; c->model.picks = md_picks; c->model.play = md_play;
    c->model.start = md_start; c->model.title_for = md_title_for; c->model.partner_name = md_partner_name;
    c->model.pick_row = md_pick_row; c->model.pick_want = md_pick_want; c->model.acts = md_acts;

    c->list_gen = md_random(c);                 /* Helper.list_gen starts anywhere (h:12827) */
    c->mif.ctx = c; c->mif.peer = mt_peer; c->mif.self = mt_self; c->mif.send = mt_send; c->mif.info_all = mt_info_all;
    c->mif.on_want = mt_on_want; c->mif.playing = mt_playing; c->mif.rand32 = if_rand32;
    p2_match_init(&c->match, &c->pair, &c->mif);
    c->rif.ctx = c; c->rif.peer_state = rl_peer_state; c->rif.send = rl_send; c->rif.deliver = rl_deliver;
    c->rif.hang_up = rl_hang_up; c->rif.played = rl_played; c->rif.game_over = rl_game_over; c->rif.end = rl_end;
    p2_relay_init(&c->relay, &c->match.patch, &c->rif);
    p2_glist_init(&c->gl, NULL, 0);
    p2_people_init(&c->people, c->shown, P2_MAX_PEERS);
    p2_rooms_init(&c->rooms, &c->lif, &c->people);
    p2_rooms_scratch(&c->rooms, &c->rooms_io);      /* PROPOSAL: lend a buffer the core has anyway (not the datagram handed in, not the one send builds in) */
    c->part.ctx = c; c->part.end_wait = pt_end_wait; c->part.want = pt_want; c->part.want_done = pt_want_done;
    c->part.ready_changed = pt_ready; c->part.info = pt_info; c->part.end_patch = pt_end_patch;
    c->part.ls_configure = pt_ls_configure; c->part.ls_sync = pt_ls_sync; c->part.ls_release = pt_ls_release;
    c->part.end_here = pt_end_here; c->part.discs_begin = pt_discs_begin; c->part.discs_end = pt_discs_end;
    c->part.on_start = pt_on_start; c->part.on_unstart = pt_on_unstart; c->part.start_cancelled = pt_start_cancelled;
    c->part.ls_stop_all = pt_ls_stop_all; c->part.ls_in_game = pt_ls_in_game; c->part.ls_seat_ports = pt_ls_seat_ports;
    c->part.ls_port_wait = pt_ls_port_wait;
    {
        p2_ls_io_t io;
        memset(&io, 0, sizeof io);
        io.ctx = c; io.send = ls_io_send; io.peer = ls_io_peer; io.console = ls_io_console; io.ask = ls_io_ask;
        io.event = ls_io_event; io.unsent = c->port.udp_unsent ? ls_io_unsent : NULL; io.tx = c->ls_tx; io.out = c->ls_out;
        p2_ls_init(&c->ls, &io);
    }
    c->sync_edge = 1;                   /* Per player is what a room plays unless its host picks another: we take it */
    p2_rooms_part(&c->rooms, &c->part);
    c->away_since = now_us; c->has_away_since = 1;          /* Helper.away_since starts at the helper's start */
#ifdef P2_CTL
#define P2_ADAPTER_CAPS_NOW (P2_ADAPTER_CAPS | AEL_CAP_DEBUG)
#else
#define P2_ADAPTER_CAPS_NOW P2_ADAPTER_CAPS
#endif
    p2_lobby_init(&c->lobby, &c->model, P2_ADAPTER_CAPS_NOW, name, name_len, games, games_cap);
    p2_call_init(&c->call);
    p2_away_init(&c->away, 1, now_us);
    { p2_mm_cb_t mcb; mcb.ctx = c; mcb.cand = mm_cand; mcb.ext = mm_ext; mcb.rand32 = if_rand32; p2_mm_init(&c->mm, &mcb, "-1"); }
    ael_dec_init(&c->dec);
    local_sync(c);
    return 0;
}
void p2_core_end(p2_core_t *c)
{
    p2_core_port_t port = c->port;
    p2_links_t *l = c->links;
    if (!l) return;
    wipe(l, sizeof *l);
    wipe(c, sizeof *c);
    port.give(port.ctx, l);
}

void p2_core_lan(p2_core_t *c, const uint8_t ip[4], const uint16_t *ports, unsigned n)
{
    memcpy(c->links->lan_addr, ip, 4);
    if (n > P2_LAN_PORTS_MAX) n = P2_LAN_PORTS_MAX;
    for (unsigned k = 0; k < n; k++) c->links->lan_ports[k] = ports[k];
    c->links->n_lan_ports = (uint8_t)n;
    c->links->n_bcast_ports = 0;
}

int p2_core_candidate(p2_core_t *c, uint64_t now_us, const uint8_t ip[4], uint16_t port)
{
    if (c->leaving) return 1;                               /* p2_core_leave: not taken */
    p2_addr_t a;
    memcpy(a.ip, ip, 4); a.port = port;
    c->now = now_us;
    return p2_links_candidate(c->links, MS(now_us), &a);
}

void p2_core_leave(p2_core_t *c, uint64_t now_us)
{
    c->now = c->lobby.now = now_us;
    if (c->leaving) return;
    say(c, "leaving for good: the game, the room and the lobby");
    /* the console is no longer ours (the call's end, h:13262), and no game waits for its redial */
    if (c->call.up) call_acts(c, p2_call_down(&c->call, now_us));
    c->relay_mode = 0; c->hold_on = 0; c->ls_mode = 0;
    if (c->ls.on) p2_ls_end(&c->ls, secs_of(now_us), P2_LS_WHY_CALLER, 1, 1);
    if (c->match.patch.has) {
        p2_match_end_patch(&c->match);
        if (c->where == P2_W_PLAYING) { c->where = P2_W_AWAY; c->ls_partner = 0; }
    }
    p2_away_present(&c->away, 0, now_us);
    c->away.in_lobby = 0; c->away.lobby_on = 0;             /* and never joins again */
    p2_rooms_leave_all(&c->rooms, now_us);                  /* Rooms.leave: the host is asked, or the members told */
    local_sync(c);
    /* BYE to every link, our own house's too: told "stopping" a real helper keeps us in its list to relink
     * (40 s and more, measured in scene leave_room), and nobody is there to answer */
    p2_links_leave_lobby(c->links, MS(now_us), NULL);
    p2_links_drop(c->links, MS(now_us), -1);
    c->has_mm_out = 0;                                      /* a question not yet taken is not asked */
    c->stun_on = 0;
    c->leaving = 1;
    /* our waiting entry, if we hold one: its TIMEOUT (Links.shutdown's _deregister, h:2169), after the question
     * that is out */
    if (c->mm_with_shell && c->mm_out.op == P2_MM_WAIT) c->mm.entry = 1;   /* a wait that is out lands there */
    if (p2_mm_shutdown(&c->mm, &c->mm_out)) { if (c->mm_with_shell) c->leave_ask = 1; else c->has_mm_out = 1; }
    p2_mm_leave(&c->mm);
    flush(c);
}

int p2_core_quiet(const p2_core_t *c)
{
    return c->leaving && !c->has_mm_out && !c->mm_with_shell && !c->leave_ask && c->links->pow_out != 1;
}

#ifdef P2_CTL
#define P2_CTL_WAIT_US 15000000u        /* h: CTL_WAIT_S */
int p2_core_ctl_pad(p2_core_t *c, uint16_t pad, int runs, int32_t *first)
{
    if (c->ls.on || c->ls_mode || c->relay_mode) return p2_ls_ctl_pad(&c->ls, pad, runs, first);
    if (!c->call.up || !c->lobby.hello || !(c->lobby.call_caps & AEL_CAP_DEBUG)) return P2_CTL_NO_GAME;
    if (c->ctl.on && c->now - c->ctl.t < P2_CTL_WAIT_US) return P2_CTL_BUSY;
    c->ctl.on = 1; c->ctl.t = c->now; c->ctl.pad = pad;
    c->ctl.runs = (uint8_t)(runs < 0 ? 0 : runs > 255 ? 255 : runs);
    return 0;
}
int32_t p2_core_ctl_run(const p2_core_t *c) { return p2_ls_run(&c->ls); }
#endif

void p2_core_console_up(p2_core_t *c, uint64_t now_us)
{
    if (c->leaving) return;                                 /* p2_core_leave: nothing is started any more */
    c->now = c->lobby.now = now_us;
    c->line_new = 1;
    p2_dte_init(&c->dte);                                   /* a new call says its line afresh */
    ael_dec_init(&c->dec);
    call_acts(c, p2_call_up(&c->call, now_us));
    flush(c);
}

void p2_core_console_down(p2_core_t *c, uint64_t now_us)
{
    if (c->leaving) return;                                 /* p2_core_leave: nothing is started any more */
    c->now = c->lobby.now = now_us;
    call_acts(c, p2_call_down(&c->call, now_us));
    flush(c);
}

/* What our Saturn says of its serial line, in any mode (h:16497): the bytes go on to their reader as they are. */
static void dte_in(p2_core_t *c, const uint8_t *d, size_t n)
{
    while (n) {
        const char *said;
        size_t      len, took = p2_dte_feed(&c->dte, d, n, &said, &len);
        d += took; n -= took;
        if (said) {
            char l[P2_DTE_KEEP + 1];
            memcpy(l, said, len);
            l[len] = 0;
            say(c, l);
            c->links->local.line_ms = c->dte.rtt;           /* a frame after it is judged by it (h:16506) */
        }
    }
}
void p2_core_console_bytes(p2_core_t *c, uint64_t now_us, const uint8_t *d, size_t n)
{
    if (c->leaving) return;                                 /* p2_core_leave: nothing is started any more */
    c->now = c->lobby.now = now_us;
    p2_call_bytes(&c->call, now_us);
    dte_in(c, d, n);
    console_in(c, now_us, d, n);
}
#ifdef P2_CTL
static void ctl_send(p2_core_t *c)      /* DebugRemote.wrap, h:15880: before the answer */
{
    uint8_t b[4], out[AEL_FRAME_MAX];
    size_t  n;
    if (!c->ctl.on) return;
    if (c->now - c->ctl.t >= P2_CTL_WAIT_US) { c->ctl.on = 0; return; }
    if (!(c->lobby.call_caps & AEL_CAP_DEBUG) || c->now < c->ctl.ready) return;
    c->ctl.seq = (uint8_t)(c->ctl.seq % 255 + 1);
    b[0] = c->ctl.seq; b[1] = (uint8_t)(c->ctl.pad >> 8); b[2] = (uint8_t)c->ctl.pad; b[3] = c->ctl.runs;
    n = ael_enc_frame(AEL_T_PAD, 0, b, 4, out, sizeof out);
    if (n) c->port.con_send(c->port.ctx, out, n, 0);
    c->ctl.on = 0;
    c->ctl.ready = c->now + c->ctl.runs * 20000u + 100000u;
}
#endif

static void console_in(p2_core_t *c, uint64_t now_us, const uint8_t *d, size_t n)
{
    if (c->relay_mode) {
        uint8_t held[P2_CORE_HOLD_MAX];
        size_t  hn;
        if (relay_in(c, d, n)) { flush(c); return; }
        hn = c->hold_len; c->hold_len = 0;                  /* the menu is back: what was held, then these bytes */
        memcpy(held, c->hold, hn);
        if (hn) console_in(c, now_us, held, hn);
    }
    if (c->ls_mode && ls_in(c, d, n)) { flush(c); return; }
    while (n) {
        ael_frame_t f;
        int got = 0, r, is_hello;
        size_t took = ael_dec_feed(&c->dec, d, n, &f, &got), len = 0;
        unsigned bits;
        d += took; n -= took;
        if (!got) break;
        is_hello = f.type == AEL_T_HELLO;
        bits = p2_call_admit(&c->call, now_us, is_hello);
        call_acts(c, bits);
        if (bits & P2_CALL_DROP) { c->stats.dropped++; continue; }
        c->stats.frames++;
        tables_for(c, p2_lobby_games_need(&c->lobby, &f), p2_glist_need(&c->gl, 0, NULL, 0));
        r = p2_lobby_frame(&c->lobby, &f, c->frame, sizeof c->frame, &len);
#ifdef P2_CTL
        if (r == P2_LOBBY_REPLY && !is_hello && f.type != AEL_T_BYE) ctl_send(c);
#endif
        if (r == P2_LOBBY_REPLY) { c->stats.replies++; c->port.con_send(c->port.ctx, c->frame, len, 0); }
        else if (r == P2_LOBBY_LATER && pair_frame(c, &f, &len)) { c->stats.replies++; c->stats.pair_frames++; c->port.con_send(c->port.ctx, c->frame, len, 0); }
        if (c->relay_mode == 2) {                           /* GO was taken: the rest of these bytes are the game's */
            c->relay_mode = 1;      /* not p2_call_game: its silence rule is the lockstep game's; a relayed game may be silent */
            p2_relay_flush_early(&c->relay);
            if (n) relay_in(c, d, n);
            break;
        }
        if (c->ls_mode == 2) {                              /* a lockstep GO: the rest are the game's (h:15955) */
            c->ls_mode = 1;
            p2_call_game(&c->call, 1);
            if (n) ls_in(c, d, n);
            break;
        }
        else if (r == P2_LOBBY_LATER) c->stats.later++;
        call_acts(c, p2_call_frame(&c->call, now_us, is_hello, c->lobby.hello, c->lobby.load.c_loading,
                                   f.type == AEL_T_BYE && c->lobby.load.c_bye, c->lobby.load.c_keep));
    }
    flush(c);
}

void p2_core_dgram(p2_core_t *c, uint64_t now_us, const uint8_t ip[4], uint16_t port, const uint8_t *d, size_t n)
{
    p2_addr_t a;
    if (c->leaving) return;                                 /* p2_core_leave: no datagram is answered */
    memcpy(a.ip, ip, 4); a.port = port;
    c->now = c->lobby.now = now_us;
    c->stats.dgrams++;
    if (c->stun_on) {                                       /* the answer to our STUN request, by its transaction id */
        p2_stun_answer_t ans;
        if (p2_stun_parse(d, n, &ans) && !memcmp(ans.txid, c->stun_txid, sizeof ans.txid)) {
            c->stats.stun_rx++;
            stun_end(c, now_us, &ans);
            flush(c);
            return;
        }
    }
    p2_links_rx(c->links, MS(now_us), &a, d, n);
    flush(c);
}

int p2_core_pow_take(p2_core_t *c, uint8_t base[P2_DH_LEN], uint8_t exp[P2_DH_EXP_LEN])
{
    if (c->leaving) return 0;
    return p2_links_pow_take(c->links, base, exp);
}

void p2_core_pow_done(p2_core_t *c, uint64_t now_us, const uint8_t *out)
{
    c->now = c->lobby.now = now_us;
    if (c->leaving) out = NULL;                             /* given back; nothing is made of it */
    p2_links_pow_done(c->links, MS(now_us), out);
    flush(c);
}

void p2_core_step(p2_core_t *c, uint64_t now_us, int work_bits)
{
    int act;
    if (c->leaving) return;                                 /* p2_core_leave: nothing is started any more */
    c->now = c->lobby.now = now_us;
    /* a game's frames pass through this step: the group power gets one bit of it (P2_CORE_GAME_BITS), whatever
     * the shell offers */
    if (work_bits > P2_CORE_GAME_BITS && ((c->ls.on && c->ls.active) || c->relay_mode)) work_bits = P2_CORE_GAME_BITS;
    if (work_bits > 0) p2_links_work(c->links, MS(now_us), work_bits);
    call_acts(c, p2_call_step(&c->call, now_us, c->ls.on && c->ls.active));
    /* Server.step (h:15384): the console is in the switchboard or not; then the lobby's round (h:3747) */
    /* a console in a relayed game is here, though it sends no frames (Server._line_chores: mode relay) */
    if (p2_away_present(&c->away, p2_call_present(&c->call, now_us) || (c->relay_mode && c->call.up && c->call.hello), now_us)) c->dirty++;
    if (c->away.present) c->has_away_since = 0;             /* Helper.set_presence, h:12853 */
    else if (!c->has_away_since) { c->has_away_since = 1; c->away_since = now_us; }
    if (p2_away_expire(&c->away, now_us)) c->dirty++;
    c->away.playing = c->match.patch.has && c->match.patch.active;
    act = p2_away_lobby(&c->away, now_us, c->ls.on && c->ls.active, in_room(c));
    if (act == P2_AWAY_JOIN) {
        say(c, "joining the lobby");
        local_sync(c);
        p2_links_join_lobby(c->links, MS(now_us));
        p2_mm_join(&c->mm, now_us);
        c->dirty++;
    } else if (act != P2_AWAY_NOTHING) {
        say(c, "leaving the lobby");
        p2_rooms_leave_all(&c->rooms, now_us);
        local_sync(c);
        p2_links_leave_lobby(c->links, MS(now_us), c->match.patch.has ? c->match.patch.hid : NULL);
        p2_mm_leave(&c->mm);                                /* its INFO: p2_links_leave_lobby */
    }
    discs_said(c, 0);
    p2_lobby_tick(&c->lobby);
    p2_relay_tick(&c->relay, now_us);                       /* a held game that did not call back (h:3313) */
    if (c->relay_mode && c->hold_on && now_us >= c->hold_until) relay_release(c);   /* Server.step, h:16106 */
    p2_match_tick(&c->match, now_us);                       /* the pick's end and the GO's resend (h:3316, h:3325) */
    for (int r = -1; r < P2_MAX_PEERS; r++) {              /* Links._note_lists, before the rooms' tick (h:3339) */
        p2_gl_who_t w;
        who_of(c, r, &w);
        p2_glist_note(&c->gl, now_us, r < 0 ? P2_GL_SELF : (unsigned)r, &w);
    }
    rooms_round(c);
    local_sync(c);
    p2_links_set_stun(c->links, c->stun_srv.port != 0, c->mm.busy);
    p2_links_tick(c->links, MS(now_us));
    mm_round(c, now_us);
    flush(c);
}
