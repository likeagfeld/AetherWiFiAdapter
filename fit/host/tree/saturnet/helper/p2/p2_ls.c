/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: one lockstep game, as its host or as a seat (see p2_ls.h). The rules are the
 * helper's Lockstep (sbhelper.py at 369c47ca, h:6051-8290), in its order of operations. */
#include <math.h>
#include <stddef.h>
#include <string.h>
#include "p2_ls.h"
#include "p2_crypto.h"

#define LS_MASTER 2             /* h:317 */
#define LS_HELD_UP_S 1.0        /* h:368 */
#define LS_QUIET_S 1.5          /* h:365 */
#define LS_QUIET_WAIT_S 6.0     /* h:370 */
#define LS_STOP_S 8.0           /* h:345 */
#define LS_START_S 0.5          /* h:463 */
#define LS_RESEND_S 0.05        /* h:378 */
#define LS_REDUNDANT 8          /* h:377 */
#define LS_BUNDLE_FPS 120.0     /* h:465 */
#define LS_BUNDLE_BURST 128     /* h:466 */
#define LS_IN_S 300.0           /* h:467 */
#define LS_EMPTY_S 5.0          /* h:468 */
#define LS_HANDOVER_S 30.0      /* h:469 */
#define LS_HEALTH_S 2.0         /* h:529 */
#define LS_PENDING_S 20.0       /* h:523 */
#define LS_SAVE_START_S 150.0   /* h:524 */
#define LS_BOOT_RETRY_S 30.0    /* h:527 */
#define LS_LOCAL_COOL_S 2.0     /* h:333 */
#define LS_LOCAL_SETTLE_S 1.0   /* h:334 */
#define LS_MARGIN_S (3 / 60.0)  /* h:381-382 */
#define LS_LOWER_S 5.0          /* h:419 */
#define LS_FLOOR_S 30.0         /* h:420 */
#define LS_LOWER_SPARE 1        /* h:445 */
#define LS_FAR (P2_LS_KEEP + 64) /* h:481: a watcher that lacks a bundle this old can never get it */
#define LS_BEHIND_S 2.0         /* h:482: a console further behind the game than this is given no port */
#define LS_BACKOFF_0 10.0       /* h:446 */
#define LS_BACKOFF_1 80.0
#define LS_PACE_STALLS 0.02     /* h:447 */
#define LS_PACE_LAST 0.5        /* h:449 */
#define LS_PACE_LAST_KEEP 1.0   /* h:451 */
#define LS_BREAK_RUNS 60        /* h:461 */
#define LS_FIX_MIN_S 10.0       /* h:460 */
#define LS_FIX_MAX_S 60.0
#define LS_RATE_SNAP 0.08       /* h:394 */
#define LS_UNKNOWN 0xFFFF       /* h:530 */
#define LS_END_SWITCH 2         /* h:344 */
#define LS_SEGS 64

#define BIT(s) (1u << (s))
#define R (&ls->relay)
#define F (&ls->feed)

static void p32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void p16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static uint32_t g32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t g16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
static int32_t clip(uint32_t v) { return v > 0x7FFFFFFFu ? 0x7FFFFFFF : (int32_t)v; }

static void ev(p2_ls_t *ls, int e, int32_t a, int32_t b, int32_t c) { if (ls->io.event) ls->io.event(ls->io.ctx, e, a, b, c); }
static int ask(p2_ls_t *ls, int what, uint32_t arg) { return ls->io.ask ? ls->io.ask(ls->io.ctx, what, arg) : 0; }
static int sess(p2_ls_t *ls, int src) { return ls->io.peer ? ls->io.peer(ls->io.ctx, src) & 1 : 0; }
int p2_ls_unsent(const p2_ls_t *ls) { return ls->io.unsent ? ls->io.unsent(ls->io.ctx) : 0; }
static int radio_full(const p2_ls_t *ls) { return p2_ls_unsent(ls) >= P2_LS_UNSENT_MOST; }
static void tx(p2_ls_t *ls, int to, uint8_t dtype, size_t n) { if (ls->io.send) ls->io.send(ls->io.ctx, to, dtype, ls->tx, n); }

static void emit(p2_ls_t *ls);
static void flush(p2_ls_t *ls);
static void pump(p2_ls_t *ls);
static void end(p2_ls_t *ls, int why, int tell, int over);
static void on_release(p2_ls_t *ls, int why, int tell);
static void send_in(p2_ls_t *ls);
static void send_act(p2_ls_t *ls);
static void stop_tick(p2_ls_t *ls);
static void leaver_tick(p2_ls_t *ls);
static void pp_seat_tick(p2_ls_t *ls);
static void pp_host_tick(p2_ls_t *ls);
static void send_starts(p2_ls_t *ls);

/* ---- memory ---- */

/* a history's rises: kind k of the source whose place is sl */
#define HDS(k, sl) (ls->hist_d + ((size_t)(sl) * 2 + (size_t)(k)) * P2_LS_HIST)
#define HB(k, sl) (&ls->hbig[(size_t)(sl) * 2 + (size_t)(k)])
#ifdef P2_LS_TEST
uint32_t p2_ls_hist_limit;      /* the tests' count: a large rise that found no room (P2_LS_HIST_BIG) */
#endif

static size_t layout(p2_ls_t *ls, uint8_t *m, const p2_ls_cfg_t *c, int host)
{
    size_t at = 0, n = c->nsrc < c->seats ? c->seats : c->nsrc, part;
    int local, ff, rf;
#define TAKE(field, type, count) do { if (ls) { ls->field = (type *)(void *)(m + at); P2_LS_NOTE("session." #field, sizeof(type), (size_t)(count)); } \
                                      at += (sizeof(type) * (count) + 7) & ~(size_t)7; } while (0)
    TAKE(in_rate, p2_ls_bucket_t, n);
    TAKE(links, p2_ls_link_t, n);
    TAKE(have, int32_t, n);
    TAKE(runs, int32_t, n);
    TAKE(stats, struct p2_ls_stat, n);
    TAKE(turns, struct p2_ls_turn, n);
    TAKE(asked, int32_t, n);
    TAKE(segs, p2_ls_seg_t, LS_SEGS);
    if (host && !c->per_player) {        /* what judges the consoles for the delay: a bundling host's alone */
        TAKE(ax_f, int32_t, P2_LS_HIST);
        TAKE(lend, struct p2_ls_lend, 1);
        TAKE(lent_waits, int16_t, n);
        TAKE(far_t, double, n);
        TAKE(hist[0], p2_ls_hist_t, 2 * n);
        if (ls) ls->hist[1] = ls->hist[0] + n;
        {
            size_t pool = n < (size_t)c->seats + P2_LS_HPOOL_SPARE ? n : (size_t)c->seats + P2_LS_HPOOL_SPARE;
            if (ls) ls->hpool = (uint8_t)pool;
            TAKE(hslot, uint8_t, n);
            TAKE(hslot_src, uint8_t, pool);
            TAKE(hslot_f, int32_t, pool);
            TAKE(needs, p2_ls_needs_t, pool);
            TAKE(hist_d, uint8_t, 2 * pool * P2_LS_HIST);
            TAKE(hbig, p2_ls_big_t, 2 * pool);
        }
    } else if (!host && !(c->per_player && c->pp)) {    /* a Per player seat sends no pads to the host */
        TAKE(in_pad, uint8_t, (size_t)P2_LS_INPUTS * c->width);
        TAKE(in_flag, uint8_t, P2_LS_INPUTS);
    }
#undef TAKE
    /* A host asks for a local stretch only in a ROOM_ACTIVE game (local_want, h:7310), and its own console is told
     * one only then: in every other game a stretch's stores are not held. The "active player" setting does not
     * count here: the helper's player may switch it while a game runs (h:15222). A seat's host decides for it, so
     * a seat always holds them. */
    /* A Per player game (cfg.per_player, a fact of its start, h:8404): its host bundles nothing (h:4255) and no
     * console's store times a loop (its frames come from the Per player core, h:7872), so neither is held; nor does it
     * ever open a stretch: a host opens one from its own bundles. */
    local = !c->per_player && (!host || c->room_active);
    ff = (local ? P2_LS_FEED_LOCAL : 0) | (c->per_player ? P2_LS_FEED_NO_LOOPS : 0);
    rf = (local ? P2_LS_RELAY_LOCAL : 0) | (c->per_player ? P2_LS_RELAY_NO_BUNDLES : 0) | (c->by_place ? P2_LS_RELAY_BY_PLACE : 0);
    part = p2_ls_feed_size_as(c->seats, c->width, c->feed_rows, ff);
    if (ls) p2_ls_feed_init_as(&ls->feed, m + at, c->src, c->seats, c->delay, c->width, c->feed_rows, ls->now, ff);
    at += (part + 7) & ~(size_t)7;
    if (host) {
        part = p2_ls_relay_size_as(c->seats, c->width, (int)n, rf);
        if (ls) p2_ls_relay_init_as(&ls->relay, m + at, c->seats, c->delay, c->width, (int)n, ls->now, rf);
        at += (part + 7) & ~(size_t)7;
    }
    if (c->per_player && c->pp) {
        if (ls) c->pp->begin(ls, m + at);
        at += (c->pp->size(c, host) + 7) & ~(size_t)7;
    }
    return at;
}

size_t p2_ls_size(const p2_ls_cfg_t *c, int host)
{
    return layout(NULL, NULL, c, host);
}

void p2_ls_init(p2_ls_t *ls, const p2_ls_io_t *io)
{
    memset(ls, 0, sizeof *ls);
    ls->io = *io;
    ls->tx = io->tx;
    ls->out = io->out;
    ls->last_tick = P2_LS_NO_T;
}

/* h:6328 (_begin over _reset) */
static void begin(p2_ls_t *ls, void *mem, const p2_ls_cfg_t *c, int host, double now)
{
    p2_ls_io_t io = ls->io;
    double last_tick = ls->last_tick, save_t = ls->save_t, path = ls->pp_path, path_t = ls->pp_path_t;
    size_t n;
    char nm[16];
    int k = 0;
    memset(ls, 0, offsetof(p2_ls_t, paths));
    ls->io = io;
    ls->last_tick = last_tick;
    ls->save_t = save_t;
    ls->pp_path = path;
    ls->pp_path_t = path_t;
    ls->now = now;
    ls->c = *c;
    if (ls->c.nsrc < c->seats) ls->c.nsrc = c->seats;
    ls->host = (uint8_t)host;
    n = layout(NULL, NULL, &ls->c, host);
    memset(mem, 0, n);
    layout(ls, (uint8_t *)mem, &ls->c, host);
    if (c->waits) p2_ls_waits_new(ls->feed.wlog = c->waits);
    if (ls->hist[0]) {
        p2_pace_init(&ls->lend->pace);
        for (int s = 0; s < ls->c.nsrc; s++) ls->far_t[s] = -1e9;
        memset(ls->hist_d, P2_LS_HIST_NONE, (size_t)2 * ls->hpool * P2_LS_HIST);
        memset(ls->hslot, P2_LS_HSLOT_NONE, ls->c.nsrc);
        memset(ls->hslot_src, P2_LS_HSLOT_NONE, ls->hpool);
    }
    ls->tx = io.tx;
    ls->out = io.out;
    ls->on = 1;
    for (int s = 0; s < ls->c.nsrc; s++) ls->asked[s] = -2;
    for (int p = 0; p < P2_LS_SEATS_MAX; p++) ls->ports[p] = p < c->seats ? (int8_t)p : -1;
    ls->go_t = ls->boot_retry = ls->t_first = ls->empty_t = ls->unfed_t = P2_LS_NO_T;
    ls->backoff = LS_BACKOFF_0;
    ls->dmode = P2_DM_ADAPTIVE;
    ls->room_dmode = c->dmode;
    ls->game_fixed = -1;
    ls->raced = -P2_LS_RACE_RUNS;
    if (host) ls->relay.own = (int8_t)c->src;
    if (host && c->has_save) {
        ls->shared = 1;
        ls->save = c->save;
        ls->save_n = c->save_n;
    }
    ls->feed.use_said = host && c->active_player && !ls->pp;
    /* the START our console takes: the game, the master's word, the seats and pad width, "N PLAYERS", the seed */
    memset(ls->start_body, 0, sizeof ls->start_body);
    p32(ls->start_body + 1, c->game);
    ls->start_body[5] = LS_MASTER;
    p32(ls->start_body + 6, p2_ls_start_seed(c->seats, c->width));
    if (c->seats >= 10) nm[k++] = (char)('0' + c->seats / 10);
    nm[k++] = (char)('0' + c->seats % 10);
    memcpy(nm + k, " PLAYERS", 8);
    memcpy(ls->start_body + 10, nm, (size_t)k + 8);
    p32(ls->start_body + 22, p2_ls_session_seed(c->sid));
    ls->pending = 1;
    ls->t0 = ls->alive_t = now;
}

void p2_ls_begin_host(p2_ls_t *ls, void *mem, const p2_ls_cfg_t *c, double now)
{
    ls->now = now;
    if (ls->on) end(ls, P2_LS_WHY_NEW_SESSION, 1, 1);
    begin(ls, mem, c, 1, now);
    ls->recv = c->ready & ~BIT(c->src) & (ls->c.nsrc >= 32 ? ~0u : BIT(ls->c.nsrc) - 1);
    if (c->game_fixed >= 0) ls->game_fixed = c->game_fixed;
    for (int i = 0; i < ls->c.nsrc; i++)
        if (i != c->src && !(ls->recv >> i & 1)) {
            R->dead |= BIT(i);
            if (i < c->seats) R->absent |= (uint16_t)BIT(i);
        }
    if (ls->pp) c->pp->start(ls);
    else emit(ls);
}

int p2_ls_pending(const p2_ls_t *ls, uint8_t *out)
{
    if (!ls->on || !ls->pending) return 0;
    memcpy(out, ls->start_body, P2_LS_START_LEN);
    return 1;
}

int p2_ls_shared(const p2_ls_t *ls, const uint8_t **p, uint16_t *n)
{
    if (!ls->on || !ls->shared) return 0;
    *p = ls->save;
    *n = ls->save_n;
    return 1;
}

static int port_of(const p2_ls_t *ls, int src)
{
    const int8_t *ports = ls->host ? ls->relay.ports : ls->ports;
    for (int p = 0; p < ls->c.seats; p++) if (ports[p] == src) return p;
    return -1;
}

int p2_ls_seat(const p2_ls_t *ls) { return ls->on ? port_of(ls, ls->c.src) : -1; }

static double step_rate(p2_ls_t *ls) { return p2_ls_feed_rate(F); }

static double alive_at(const p2_ls_t *ls)
{
    return ls->alive_t > ls->feed.last_rx ? ls->alive_t : ls->feed.last_rx;
}

/* ---- our console ---- */

static void pump(p2_ls_t *ls)          /* h:6885 */
{
    size_t n;
    if (!ls->on) return;
    if (F->digest_due) {
        F->digest_due = 0;
        ev(ls, P2_LS_EV_DIGEST, F->digest_frames, 0, 0);
    }
    if (ls->active) {
        int seat = p2_ls_seat(ls);
        F->place = (uint8_t)(seat < 0 ? P2_LS_PLACE_NONE : seat);     /* the ports may have moved (h:7299) */
        F->left = 0;
        for (int i = 0; i < ls->c.seats && i < 8; i++) F->left |= (uint8_t)(p2_ls_seat_gone(ls, i) << i);
        n = p2_ls_feed_out(F, ls->now, ls->out, P2_LS_FEED_OUT);
        if (n && ls->io.console) ls->io.console(ls->io.ctx, ls->out, n);
    }
}

int p2_ls_go(p2_ls_t *ls, double now, uint32_t game)   /* h:6413 */
{
    if (!ls->on || !ls->pending || game != ls->c.game) return 0;
    ls->now = now;
    ls->pending = 0;
    ls->active = 1;
    ls->go_t = ls->alive_t = now;
    ev(ls, P2_LS_EV_GO, (int32_t)game, 0, 0);
    return 1;
}

static void boot_check(p2_ls_t *ls)    /* h:6431 */
{
    int how;
    if (!ls->active || F->run >= 0 || ls->boot_retry >= 0 || ls->now - alive_at(ls) < LS_BOOT_RETRY_S) return;
    ls->boot_retry = ls->now;
    how = ask(ls, P2_LS_ASK_RETRY_BOOT, ls->c.game);
    if (how == 2) ls->alive_t = ls->now;        /* a load that calls back, which is life when it comes */
    ev(ls, P2_LS_EV_BOOT_RETRY, how, 0, 0);
}

void p2_ls_saturn_spoke(p2_ls_t *ls, double now)
{
    if (ls->on && now > ls->alive_t) ls->alive_t = now;
}

int p2_ls_reattach(p2_ls_t *ls, double now)    /* h:6449 */
{
    if (!ls->on || ls->host || ls->boot_retry < 0 || F->run >= 0 || ls->solo || ls->stop.on) return 0;
    ls->pending = 1;
    ls->active = 0;
    ls->t0 = now;
    return 1;
}

uint32_t p2_ls_reloading(const p2_ls_t *ls)
{
    return ls->on && ls->boot_retry >= 0 && ls->pending ? ls->c.game : 0;
}

void p2_ls_save_moved(p2_ls_t *ls, double now) { ls->save_t = now; }

/* ---- the end ---- */

static int send_away(p2_ls_t *ls, const struct p2_ls_stop *st, int reset)     /* h:6529 */
{
    int back = st->game == P2_LS_LOBBY_PICK;
    if (back ? ask(ls, P2_LS_ASK_LEAVE_TO_ROOM, 0) : !ask(ls, P2_LS_ASK_HOOK_RESET, st->game)) {
        /* the launcher loads the disc */
    } else if (!reset) {
        return 0;
    } else if (F->can_reset) {
        uint8_t pkt[P2_LS_PKT_MAX + 1];
        size_t n = p2_ls_reset(pkt);
        for (int i = 0; i < 3; i++) if (ls->io.console) ls->io.console(ls->io.ctx, pkt, n);
    } else {
        ev(ls, P2_LS_EV_RESET_NEEDED, 0, 0, 0);
    }
    return 1;
}

static void leave_for(p2_ls_t *ls, const struct p2_ls_stop *st)       /* h:6514 */
{
    if (!ls->active) return;
    if (st->game == P2_LS_LOBBY_PICK) ev(ls, P2_LS_EV_RETURNING, 0, 0, 0);
    if (p2_ls_feed_leave_gone(F, ls->now) || st->gone) {
        ls->leaver = 1;
        ls->leaver_stop = *st;
        ls->leaver_t = ls->now;
        ls->leaver_load = 1;
        return;
    }
    send_away(ls, st, 1);
}

int p2_ls_leaver_may_hold(const p2_ls_t *ls, double now)
{
    return ls->leaver && p2_ls_feed_leave_may_hold(&ls->feed, now);
}

static void leaver_tick(p2_ls_t *ls)   /* h:6558 */
{
    int alive, load;
    if (!ls->leaver || p2_ls_leaver_may_hold(ls, ls->now)) return;
    alive = F->lead_t > ls->leaver_t && ls->now - F->last_rx < 2.0;    /* LS_LEAVE_GONE_S, h:342 */
    load = ls->leaver_load;
    ls->leaver_load = 0;
    if ((alive || load) && send_away(ls, &ls->leaver_stop, alive)) ls->leaver = 0;
}

static void end(p2_ls_t *ls, int why, int tell, int over)      /* h:6464 */
{
    struct p2_ls_stop st;
    if (ls->on && ls->host) flush(ls);
    if (!ls->on) return;                /* over already, or by a send that found the line dead (h:6802) */
    st = ls->stop;
    if (ls->c.room && ls->pending && !ls->active && over) ev(ls, P2_LS_EV_START_CANCELLED, why, 0, 0);
    else if (st.on) leave_for(ls, &st);
    else if (ls->active && over) ev(ls, P2_LS_EV_GAME_OVER, why, 0, 0);
    if (tell) {
        size_t n = 5;
        p32(ls->tx, ls->c.sid);
        if (!st.on || st.own) ls->tx[4] = 0;
        else {
            ls->tx[4] = LS_END_SWITCH;
            p32(ls->tx + 5, st.game);
            n = 9;
        }
        if (n == 5 && ls->pp) n += ls->c.pp->last_words(ls, ls->tx + 5, P2_LS_TX_MAX - 5);
        for (int s = 0; s < ls->c.nsrc; s++) {
            if (ls->host ? !(ls->recv >> s & 1) : s != ls->c.host_src) continue;
            if (sess(ls, s)) for (int i = 0; i < 3; i++) tx(ls, s, P2_D_LS_END, n);
        }
    }
    ls->on = 0;                 /* the feed stays as it is: a console counted as gone is watched through it */
    ls->active = ls->pending = 0;
    F->sample = NULL;
    ev(ls, P2_LS_EV_END, why, st.on ? st.news : 0, st.on ? st.news_src : 0);
    if (st.on && st.done) ev(ls, P2_LS_EV_STOP_DONE, 0, 0, 0);  /* what waited for the stop, however the game ended (h:6833) */
}

void p2_ls_end(p2_ls_t *ls, double now, int why, int tell, int over)
{
    ls->now = now;
    end(ls, why ? why : P2_LS_WHY_CALLER, tell, over);
}

void p2_ls_set_active_player(p2_ls_t *ls, int on) { ls->c.active_player = (uint8_t)(on != 0); }       /* h:15222 */

void p2_ls_back_to_room(p2_ls_t *ls, double now)       /* h:6570 */
{
    if (ls->on && !ls->stop.on) {
        memset(&ls->stop, 0, sizeof ls->stop);
        ls->stop.on = ls->stop.own = 1;
        ls->stop.game = P2_LS_LOBBY_PICK;
        ls->stop.t = now;
    }
}

static int32_t stop_all(p2_ls_t *ls, uint32_t game, int done, int why, int news, int news_src)        /* h:6604 */
{
    int32_t f;
    if (!(ls->on && ls->host)) return P2_LS_NONE;
    flush(ls);
    if (!ls->on) {              /* our console's line was dead: the game is over for every console (h:6951) */
        if (done) ev(ls, P2_LS_EV_STOP_DONE, 0, 0, 0);
        return P2_LS_NONE;
    }
    if (ls->stop.on) {
        ls->stop.game = game;
        ls->stop.done = (uint8_t)done;
        ls->stop.why = ls->stop.news = ls->stop.news_src = 0;
        return ls->stop.has_frame ? ls->stop.frame : P2_LS_NONE;
    }
    if (ls->pp) f = ls->c.pp->hold(ls, P2_LS_NONE);     /* every console stops at the host's horizon (h:6966) */
    else {
        f = p2_ls_relay_loc_close(R);   /* past what a console playing alone may already have played */
        if (R->hold == P2_LS_NONE || f < R->hold) R->hold = f;
        f = R->hold;
    }
    memset(&ls->stop, 0, sizeof ls->stop);
    ls->stop.on = ls->stop.has_frame = 1;
    ls->stop.frame = f;
    ls->stop.game = game;
    ls->stop.t = ls->now;
    ls->stop.done = (uint8_t)done;
    ls->stop.why = (uint8_t)why;
    ls->stop.news = (uint8_t)news;
    ls->stop.news_src = (uint8_t)news_src;
    f = ls->stop.frame;
    ev(ls, P2_LS_EV_STOP, f, (int32_t)game, 0);
    stop_tick(ls);
    return f;
}

int32_t p2_ls_stop_all(p2_ls_t *ls, double now, uint32_t game)
{
    ls->now = now;
    return stop_all(ls, game, 1, 0, 0, 0);
}

/* Sources in the session that have not reached the stop frame; those never heard from are not waited on (h:6629). */
static int stopped(p2_ls_t *ls)
{
    int late = 0;
    uint32_t out = R->dead | (ls->pp ? ls->c.pp->gone(ls) : 0);
    for (int s = 0; s < ls->c.nsrc; s++) {
        int32_t run;
        if ((out >> s & 1) || (s != ls->c.src && !(ls->acked & ls->recv & BIT(s))) ||
            (s == ls->c.src && (!ls->active || p2_ls_feed_leave_gone(F, ls->now))))
            continue;
        run = s == ls->c.src ? F->run : ls->runs_has >> s & 1 ? ls->runs[s] : -1;
        if ((0 <= run && run < ls->stop.frame) || (run < 0 && s != ls->c.src && !(ls->runs_has >> s & 1))) late++;
    }
    return late;
}

static void stop_tick(p2_ls_t *ls)     /* h:6643 */
{
    struct p2_ls_stop *st = &ls->stop;
    int late;
    if (!st->has_frame) return;         /* a stop with no frame is a seat's own: nothing to wait for */
    if (ls->pp) ls->c.pp->stopping(ls); /* who sends no pad any more would keep the others from the stop frame */
    if (ls->now - st->sent >= LS_START_S) {
        st->sent = ls->now;
        p32(ls->tx, ls->c.sid);
        p32(ls->tx + 4, (uint32_t)st->frame);
        p32(ls->tx + 8, st->game);
        for (int s = 0; s < ls->c.nsrc; s++)
            if ((ls->recv >> s & 1) && sess(ls, s)) tx(ls, s, P2_D_LS_STOP, 12);
    }
    late = stopped(ls);
    if ((late && ls->now - st->t < LS_STOP_S) || p2_ls_feed_leave_held(F, ls->now)) return;
    end(ls, st->why ? st->why : P2_LS_WHY_HOST_SWITCH, 1, 1);
}

static void our_player_left(p2_ls_t *ls)       /* h:6588 */
{
    int gone = !ls->host && p2_ls_feed_leave_gone(F, ls->now);  /* the host's stop waits for our run: say so */
    if (ls->left || !ls->active || (ls->stop.on && !gone)) return;
    ls->left = 1;
    if (ls->host) {
        stop_all(ls, P2_LS_LOBBY_PICK, 0, 0, 0, 0);
        return;
    }
    if (!ls->stop.on) p2_ls_back_to_room(ls, ls->now);
    end(ls, P2_LS_WHY_PLAYER_LEFT, 1, 1);
}

/* Our player's leave, and an end of the game, act once A+B+C+Start is up (h:6575). */
static void on_release(p2_ls_t *ls, int why, int tell)
{
    if (why) {
        ls->has_end_after = 1;
        ls->end_why = (uint8_t)why;
        ls->end_tell = (uint8_t)tell;
    }
    if (!ls->on || p2_ls_feed_leave_held(F, ls->now)) return;
    if (ls->has_end_after) end(ls, ls->end_why, ls->end_tell, 1);
    else if (F->leaving && !ls->left) our_player_left(ls);
}

/* ---- host: who is there ---- */

static int players(p2_ls_t *ls)
{
    uint8_t pl[P2_LS_SEATS_MAX];
    int n = p2_ls_relay_played(R, pl);
    if (ls->pp) {                       /* h:7105 */
        uint32_t out = ls->c.pp->gone(ls);
        for (int i = n; i-- > 0;) n -= out >> pl[i] & 1;
    }
    return n;
}

static void seat_left(p2_ls_t *ls, int src, int why, int news)        /* h:6685 */
{
    int port = port_of(ls, src);
    ev(ls, P2_LS_EV_SEAT_LEFT, src, why, port);
    if (port >= 0) p2_ls_seat_news(ls, src, news);
}
void p2_ls_seat_left(p2_ls_t *ls, int src, int why, int news) { seat_left(ls, src, why, news); }

struct p2_ls_path *p2_ls_path(p2_ls_t *ls, const uint8_t *hid, int make)
{
    static const uint8_t none[8];
    struct p2_ls_path *old = &ls->paths[0];
    if (!hid || !memcmp(hid, none, 8)) return NULL;
    for (int i = 0; i < P2_LS_PATHS; i++) {
        struct p2_ls_path *x = &ls->paths[i];
        if (!memcmp(x->hid, hid, 8)) return x;
        if (memcmp(old->hid, none, 8) && (!memcmp(x->hid, none, 8) || x->t < old->t)) old = x;
    }
    if (!make) return NULL;
    memcpy(old->hid, hid, 8);
    old->t = old->b = 0;
    return old;
}

void p2_ls_seat_news(p2_ls_t *ls, int src, int news)    /* h:7095 */
{
    if (players(ls)) {
        ev(ls, P2_LS_EV_NEWS, news, src, 0);
        return;
    }
    ls->over_news = (uint8_t)news;
    ls->over_news_src = (uint8_t)src;
    ev(ls, P2_LS_EV_NEWS, news, src, 1);
}

static void empty_check(p2_ls_t *ls)   /* h:6710 */
{
    double wait;
    int absent = 0, any = 0;
    if (ls->stop.on || players(ls)) {
        ls->empty_t = P2_LS_NO_T;
        ls->over_news = 0;
        return;
    }
    if (ls->empty_t < 0) ls->empty_t = ls->now;
    for (int p = 0; p < ls->c.seats; p++) {
        absent += R->absent >> p & 1;
        if (R->ports[p] >= 0) any = 1;
    }
    /* a port unplugged at the start can be given to nobody */
    wait = absent >= ls->c.seats ? 0.0 : any ? LS_EMPTY_S : LS_HANDOVER_S;
    if (ls->now - ls->empty_t < wait) return;
    stop_all(ls, P2_LS_LOBBY_PICK, 0, P2_LS_WHY_NOBODY, ls->over_news ? ls->over_news : P2_LS_NEWS_NOBODY,
             ls->over_news_src);
}

int p2_ls_seat_gone(const p2_ls_t *ls, int seat)       /* h:6728 */
{
    int s;
    if (!ls->on || seat < 0 || seat >= ls->c.seats) return 0;
    if (!ls->host) return ls->has_health && seat < ls->health_n && (ls->health_rows[seat][10] & 1);
    s = ls->relay.ports[seat];
    return s >= 0 && (ls->relay.dead >> s & 1) && !(ls->relay.absent >> seat & 1);
}

/* ---- host: the local stretch ---- */

static int local_want(p2_ls_t *ls, int *src, int *port)        /* h:6899 */
{
    uint32_t trun = 0;
    int mask = -1, racing, p, s;
    if (!ls->c.active_player || !ls->turns_has || ls->stop.on || !ls->c.room_active) return 0;
    for (int i = 0; i < ls->c.nsrc; i++)        /* the report at the latest run counts */
        if ((ls->turns_has >> i & 1) &&
            (mask < 0 || ls->turns[i].run > trun || (ls->turns[i].run == trun && ls->turns[i].mask > mask))) {
            trun = ls->turns[i].run;
            mask = ls->turns[i].mask;
        }
    mask &= ~P2_LS_TURN_HALF;
    racing = mask & (P2_LS_TURN_MENU - 1);
    if (racing & (racing - 1)) {
        /* two or more compete: their pads are played as ever, and the hook plays none alone for a while after */
        int64_t from;
        if ((int64_t)trun + 3 > ls->raced) ls->raced = (int64_t)trun + 3;
        from = ls->raced + P2_LS_RACE_RUNS;
        if (from > 0x7FFFFFFF) from = 0x7FFFFFFF;
        if (R->loc_from < from) R->loc_from = (int32_t)from;
        return 0;
    }
    p = -1;
    for (int b = 0; b < 8; b++) if (mask >> b & 1) p = b;
    if (p < 0 || mask != racing || p >= R->seats) return 0;
    s = R->ports[p];
    /* a console whose own game has ended its turn since that report plays nothing alone on the report's word */
    if (!(s >= 0 && (ls->turns_has >> s & 1) && (int64_t)(R->ended_has[s] ? R->ended[s] : -1) < (int64_t)trun)) return 0;
    *src = s;
    *port = p;
    return 1;
}

static void local_own(p2_ls_t *ls)     /* h:6922 */
{
    if (R->has_loc && R->loc_src == ls->c.src) {
        int32_t run = R->next;
        const uint8_t *pad;
        while ((pad = p2_ls_feed_exact(F, run)) != NULL) {
            p2_ls_relay_lput(R, ls->c.src, run, pad);
            run++;
        }
        if (F->ended != P2_LS_NONE) p2_ls_relay_lend(R, ls->c.src, F->ended);
    }
}

static void hist_clear(p2_ls_t *ls);

static void local_say(p2_ls_t *ls, int src, int port, int32_t x, int32_t lim)
{
    if (src == ls->c.src) {
        p2_ls_feed_local(F, port, x, lim);
        local_own(ls);
        return;
    }
    if ((ls->recv >> src & 1) && sess(ls, src)) {
        p32(ls->tx, ls->c.sid);
        ls->tx[4] = (uint8_t)src;
        ls->tx[5] = (uint8_t)port;
        p32(ls->tx + 6, (uint32_t)x);
        p32(ls->tx + 10, (uint32_t)lim);
        p32(ls->tx + 14, (uint32_t)R->next);
        tx(ls, src, P2_D_LS_LOCAL, 18);
    }
}

static void local_tell(p2_ls_t *ls, int resend)        /* h:6933 */
{
    int had = ls->has_loc_told, old_src = ls->loc_told_src, same;
    if (R->ev_begin.begins) ev(ls, P2_LS_EV_STRETCH, 1, R->ev_begin.src, R->ev_begin.x);
    if (R->ev_end.ends) {
        ev(ls, P2_LS_EV_STRETCH, 0, R->ev_end.src, R->ev_end.frame);
        hist_clear(ls);         /* the others trailed it: their stalls there are no measure of their lines */
    }
    R->ev_begin.begins = R->ev_end.ends = 0;
    same = had == R->has_loc && (!had || (ls->loc_told_src == R->loc_src && ls->loc_told_port == R->loc_port &&
                                          ls->loc_told_x == R->loc_x && ls->loc_told_lim == R->loc_lim));
    if (same && !resend) return;
    ls->has_loc_told = R->has_loc;
    ls->loc_told_src = R->loc_src;
    ls->loc_told_port = R->loc_port;
    ls->loc_told_x = R->loc_x;
    ls->loc_told_lim = R->loc_lim;
    if (had && (!R->has_loc || old_src != R->loc_src)) local_say(ls, old_src, 0, 0, 0);       /* it has none now */
    if (R->has_loc) local_say(ls, R->loc_src, R->loc_port, R->loc_x, R->loc_lim);
}

/* ---- host: bundles out ---- */

/* The rows a D_LS_BUNDLE holds: 32, or what fits P2_LS_BODY_MAX with each one's lead (h:7461). */
static int bundles_most(const p2_ls_t *ls)
{
    int most = (P2_LS_BODY_MAX - 14) / (ls->relay.row + 2);
    return most < 32 ? most : 32;
}

static void send_bundles(p2_ls_t *ls, int src, int32_t first)  /* h:7465 */
{
    int32_t lo = p2_ls_relay_first(R), pnext;
    int n, row = R->row, most = bundles_most(ls);
    uint8_t *b = ls->tx;
    if (first < lo) first = lo;
    if (first > R->next - 1) first = R->next - 1;
    if (!sess(ls, src) || first < 0 || (R->dead >> src & 1)) return;
    n = R->next - first < most ? R->next - first : most;
    p32(b, ls->c.sid);
    p32(b + 4, (uint32_t)first);
    b[8] = (uint8_t)n;
    b[9] = R->seats;
    for (int i = 0; i < n; i++) memcpy(b + 10 + i * row, p2_ls_relay_bundle(R, first + i), (size_t)row);
    /* after the rows: the next pad frame, then the seat's lead on each row, ms (FFFF: not known). A reader takes
     * the last of fewer than 32 rows for our newest: when more follow, the pad frame is that row's own (h:7477) */
    pnext = R->pnext;
    if (n != 32) {
        pnext -= R->next - (first + n);
        if (pnext < 0) pnext = 0;
    }
    p32(b + 10 + n * row, (uint32_t)pnext);
    for (int i = 0; i < n; i++) p16(b + 14 + n * row + 2 * i, p2_ls_relay_lead_ms(R, first + i, src));
    tx(ls, src, P2_D_LS_BUNDLE, (size_t)(14 + n * row + 2 * n));
}

/* What a packet completed goes out once all that waited has been read: p2_ls_tick(), later in the caller's pass, or
 * before anything that changes what the next frame is (h:7387). */
static void emit_later(p2_ls_t *ls)
{
    p2_ls_relay_complete(R);
    ls->emit_due = 1;
}

static void flush(p2_ls_t *ls)         /* h:7393 */
{
    if (!ls->emit_due) return;
    ls->emit_due = 0;
    emit(ls);
    pump(ls);
}

/* Before a bundle goes into our console's store: is there room for many more? */
/* Caught up: the store's own rows have room again as before more were asked for, and none is in the piece lent. */
static void store_spare(p2_ls_t *ls)
{
    if (F->cap1 && !ls->store_spare && F->have - F->low <= (int32_t)F->cap0 - 2 * P2_LS_STORE_LOW && p2_ls_feed_piece_empty(F)) {
        ls->store_spare = 1;
        ev(ls, P2_LS_EV_STORE_SPARE, 0, 0, (int32_t)F->cap1);
    }
}

static void store_room(p2_ls_t *ls)
{
    int32_t room = F->low + (int32_t)F->cap - F->have;
    if (room < P2_LS_STORE_LOW && !ls->store_low && ls->io.ask) {       /* more rows first, if the caller has them */
        ls->io.ask(ls->io.ctx, P2_LS_ASK_STORE_MORE, (uint32_t)p2_ls_feed_more_size(F, F->cap1 + P2_LS_STORE_STEP));
        room = F->low + (int32_t)F->cap - F->have;
    }
    if (room >= 2 * P2_LS_STORE_LOW) {
        ls->store_low = 0;
    } else if (room < P2_LS_STORE_LOW && !ls->store_low) {
        ls->store_low = 1;
        ev(ls, P2_LS_EV_STORE_LOW, room < 0 ? 0 : room, F->have - F->sent, (int32_t)F->cap);
    }
    store_spare(ls);
}

void p2_ls_store_add(p2_ls_t *ls, int32_t frame, const uint8_t *row)    /* h:7872 */
{
    uint32_t was = F->full;
    if (frame >= F->have) store_room(ls);
    p2_ls_feed_add(F, ls->now, frame, row, frame, P2_LS_NO_T);
    if (F->full != was && !ls->store_full) {
        ls->store_full = 1;
        ev(ls, P2_LS_EV_STORE_FULL, frame, 0, (int32_t)F->cap);
    }
}

void *p2_ls_store_more(p2_ls_t *ls, void *mem, size_t bytes)
{
    uint32_t rows = p2_ls_feed_more_rows(F, bytes);
    if (!F->rows || !mem || rows < F->cap1 + P2_LS_STORE_LEAST) return mem;
    ls->store_spare = 0;
    return p2_ls_feed_more(F, mem, rows);
}

void *p2_ls_store_less(p2_ls_t *ls)
{
    void *old = F->rows ? p2_ls_feed_less(F) : NULL;
    if (old) ls->store_spare = 0;
    return old;
}

void *p2_ls_store_piece(const p2_ls_t *ls) { return ls->feed.rows ? p2_ls_feed_piece(&ls->feed) : NULL; }

size_t p2_ls_store_bytes(const p2_ls_t *ls, uint32_t rows) { return p2_ls_feed_more_size(&ls->feed, rows); }

static void emit(p2_ls_t *ls)          /* h:7399 */
{
    double rate = step_rate(ls);
    int32_t shift = R->shift;
    int src, port, count;
    F->use_said = ls->c.active_player;
    R->loc_cool_n = (int32_t)(LS_LOCAL_COOL_S * rate);
    R->has_want = 0;
    if (ls->turns_has && local_want(ls, &src, &port)) {
        R->has_want = 1;
        R->want_src = (uint8_t)src;
        R->want_port = (uint8_t)port;
    }
    R->loc_w = p2_ls_local_window(rate);
    if (R->has_loc) {
        int32_t v = R->loc_lim + (int32_t)(LS_LOCAL_SETTLE_S * rate);
        if (v > ls->loc_void) ls->loc_void = v;
    }
    if (!ls->has_pace) {
        ls->has_pace = 1;
        p2_ls_bucket_init(&ls->pace, LS_BUNDLE_FPS, LS_BUNDLE_BURST, ls->now);
    }
    count = p2_ls_relay_emit(R, p2_ls_bucket_fill(&ls->pace, ls->now));
    ls->pace.left -= count;
    local_tell(ls, 0);
    if (R->breaks && R->shift != shift) ev(ls, P2_LS_EV_DELAY, R->delay + shift, R->delay + R->shift, R->changed);
    if (!count) return;
    if (ls->t_first < 0) ls->t_first = ls->now;
    for (int32_t fr = R->next - count; fr < R->next; fr++) {
        uint32_t was = F->full;
        store_room(ls);
        p2_ls_feed_add(F, ls->now, fr, p2_ls_relay_bundle(R, fr), p2_ls_relay_pframe(R, fr), p2_ls_relay_lead(R, fr));
        if (F->full != was && !ls->store_full) {
            ls->store_full = 1;
            ev(ls, P2_LS_EV_STORE_FULL, fr, 0, (int32_t)F->cap);
        }
    }
    if (radio_full(ls)) {
        ls->next_send = ls->now;            /* they go with the tick's, from what each one has */
        pump(ls);
        return;
    }
    for (int s = 0; s < ls->c.nsrc; s++)
        if (ls->recv >> s & 1) {
            /* all of this pass's, after what its first alone would repeat (h:7423) */
            int32_t from = R->next - count - LS_REDUNDANT + 1, f = ls->have[s] > from ? ls->have[s] : from;
            if (f >= R->next) send_bundles(ls, s, R->next);
            for (; f < R->next; f += bundles_most(ls)) send_bundles(ls, s, f);
        }
    pump(ls);
}

static void own_checks(p2_ls_t *ls)    /* h:6808 */
{
    R->parts = R->parts || F->parts;    /* every console runs the host's disc */
    for (int i = 0; i < F->checks_n; i++) p2_ls_relay_put_hash(R, ls->c.src, F->checks[i].run, F->checks[i].v);
    F->checks_n = 0;
}

/* ---- host: the delay ---- */

static void hist_clear(p2_ls_t *ls)
{
    if (!ls->hist[0]) return;   /* a Per player game's host judges no console for a delay */
    for (int k = 0; k < 2; k++)
        for (int s = 0; s < ls->c.nsrc; s++) {
            p2_ls_hist_t *h = &ls->hist[k][s];
            h->any = 0;
        }
    for (int i = 0; i < 2 * ls->hpool; i++) ls->hbig[i].n = 0;
    memset(ls->hist_d, P2_LS_HIST_NONE, (size_t)2 * ls->hpool * P2_LS_HIST);
    ls->ax_head = ls->ax_count = 0;
    ls->ax_seq = 0;
}

uint32_t p2_ls_pool_limit;      /* the tests' count: a place taken whose rows were still inside the window */
uint32_t p2_ls_pool_taken;

/* The place of a judged console's histories and asks: its own, a free one, or that of the console judged longest
 * ago, whose histories keep their newest entry alone (the helper holds every entry: counted when one inside the
 * window went, which a question could show). */
static int hslot_of(p2_ls_t *ls, int s, int32_t frame)
{
    int sl = ls->hslot[s], old = 0;
    if (sl == P2_LS_HSLOT_NONE) {
        for (sl = 0; sl < ls->hpool && ls->hslot_src[sl] != P2_LS_HSLOT_NONE; sl++) {}
        if (sl == ls->hpool) {
            int v;
            for (int i = 1; i < ls->hpool; i++) if (ls->hslot_f[i] < ls->hslot_f[old]) old = i;
            sl = old;
            v = ls->hslot_src[sl];
#ifdef P2_LS_TEST
            p2_ls_pool_taken++;
            if (frame - ls->hslot_f[sl] < P2_LS_HIST && (ls->hist[0][v].any || ls->hist[1][v].any || ls->needs[sl].n))
                p2_ls_pool_limit++;
#endif
            /* its newest entry is its oldest from here on: what the helper finds at its next question, a window
             * and more after it (h:8114) */
            for (int k = 0; k < 2; k++) {
                p2_ls_hist_t *o = &ls->hist[k][v];
                o->f0 = o->last_f;
                o->n0 = o->last_n;
                o->next = ls->ax_seq + ls->ax_count;
                HB(k, sl)->n = 0;
            }
            ls->hslot[v] = P2_LS_HSLOT_NONE;
            /* a console judged again reads from where its own place went: nothing of this one's is left */
            memset(HDS(0, sl), P2_LS_HIST_NONE, (size_t)2 * P2_LS_HIST);
        }
        ls->needs[sl].n = ls->needs[sl].head = 0;
        ls->hslot_src[sl] = (uint8_t)s;
        ls->hslot[s] = (uint8_t)sl;
    }
    ls->hslot_f[sl] = frame;
    return sl;
}

/* How much a history's count rose at the entry at count-of-frames `seq`, whose byte is d. */
static uint16_t hist_rise(const p2_ls_big_t *h, uint32_t seq, uint8_t d)
{
    if (d != P2_LS_HIST_MORE) return d;
    for (int i = 0; i < h->n; i++) if (h->at[i] == (uint16_t)seq) return h->v[i];
    return P2_LS_HIST_MORE;     /* it found no room when it came (counted there): the least it can have been */
}

/* The entry at `seq` becomes the oldest one. */
static void hist_step(p2_ls_hist_t *h, p2_ls_big_t *b, uint32_t seq, uint8_t d, int32_t f)
{
    h->n0 = (uint16_t)(h->n0 + hist_rise(b, seq, d));
    h->f0 = f;
    h->next = seq + 1;
    for (int i = 0; i < b->n; i++)
        if (b->at[i] == (uint16_t)seq) {
            b->at[i] = b->at[b->n - 1];
            b->v[i] = b->v[b->n - 1];
            b->n--;
            break;
        }
}

/* Share of the last LS_LOWER_S of frames a count (16-bit) rose on, or < 0: not yet known (h:7562). Every history
 * is sampled at the host's next frame, so the frames are kept once (the last P2_LS_HIST of them: more than a
 * window's) and each history has a byte at each. */
static double share(p2_ls_t *ls, int kind, int s, int32_t frame, uint32_t n)
{
    p2_ls_hist_t *h = &ls->hist[kind][s];
    int win = p2_ls_runs(LS_LOWER_S, step_rate(ls));
    int place = hslot_of(ls, s, frame);
    uint8_t *d = HDS(kind, place);
    p2_ls_big_t *big = HB(kind, place);
    uint32_t end;
    if (!ls->ax_count || ls->ax_f[(ls->ax_head + ls->ax_count - 1) % P2_LS_HIST] != frame) {
        if (ls->ax_count == P2_LS_HIST) {
            /* the oldest frame goes. An entry there is a window old and more (P2_LS_HIST frames passed since), so
             * it is its history's oldest entry from here on, as the helper would make it at its next question */
            for (int k = 0; k < 2; k++)
                for (int sl = 0; sl < ls->hpool; sl++) {
                    p2_ls_hist_t *o;
                    uint8_t *od = HDS(k, sl) + ls->ax_head;
                    if (ls->hslot_src[sl] == P2_LS_HSLOT_NONE) continue;
                    o = &ls->hist[k][ls->hslot_src[sl]];
                    if (o->any && *od != P2_LS_HIST_NONE && ls->ax_seq >= o->next)
                        hist_step(o, HB(k, sl), ls->ax_seq, *od, ls->ax_f[ls->ax_head]);
                    *od = P2_LS_HIST_NONE;
                }
            ls->ax_head = (uint16_t)((ls->ax_head + 1) % P2_LS_HIST);
            ls->ax_count--;
            ls->ax_seq++;
        }
        ls->ax_f[(ls->ax_head + ls->ax_count) % P2_LS_HIST] = frame;
        ls->ax_count++;
    }
    end = ls->ax_seq + ls->ax_count;
    if (!h->any) {              /* its first entry is its oldest */
        h->any = 1;
        big->n = 0;
        h->f0 = h->last_f = frame;
        h->n0 = h->last_n = (uint16_t)n;
        h->next = end;
    } else if (h->last_f != frame) {
        uint16_t rise = (uint16_t)((uint16_t)n - h->last_n);
        uint8_t *at = d + (ls->ax_head + ls->ax_count - 1) % P2_LS_HIST;
        if (rise < P2_LS_HIST_MORE) {
            *at = (uint8_t)rise;
        } else {
            *at = P2_LS_HIST_MORE;
            if (big->n < P2_LS_HIST_BIG) {
                big->at[big->n] = (uint16_t)(end - 1);
                big->v[big->n++] = rise;
            } else {
#ifdef P2_LS_TEST
                p2_ls_hist_limit++;
#endif
            }
        }
        h->last_f = frame;
        h->last_n = (uint16_t)n;
    }
    /* the oldest entry kept is the newest one a whole window old, or the oldest there is */
    for (uint32_t i = h->next > ls->ax_seq ? h->next : ls->ax_seq; i < end; i++) {
        unsigned sl = (unsigned)(ls->ax_head + (i - ls->ax_seq)) % P2_LS_HIST;
        if (d[sl] == P2_LS_HIST_NONE) continue;
        if (ls->ax_f[sl] > frame - win) break;
        hist_step(h, big, i, d[sl], ls->ax_f[sl]);
        d[sl] = P2_LS_HIST_NONE;
    }
    if (frame - h->f0 < win * 0.9) return -1.0;
    return (double)(((uint16_t)n - h->n0) & 0xFFFF) / (double)(frame - h->f0);
}

static void needs_add(p2_ls_needs_t *q, int32_t f, int32_t v)
{
    while (q->n && q->v[(q->head + q->n - 1) % P2_LS_NEEDS] <= v) q->n--;
    if (q->n == P2_LS_NEEDS) {  /* no room: the newest one kept stands for this frame too (never under the truth) */
        q->f[(q->head + q->n - 1) % P2_LS_NEEDS] = f;
        return;
    }
    q->f[(q->head + q->n) % P2_LS_NEEDS] = f;
    q->v[(q->head + q->n) % P2_LS_NEEDS] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    q->n++;
}

static void needs_trim(p2_ls_needs_t *q, int32_t from)
{
    while (q->n && q->f[q->head] < from) {
        q->head = (uint8_t)((q->head + 1) % P2_LS_NEEDS);
        q->n--;
    }
}

static void needs_clear(p2_ls_t *ls)
{
    for (int sl = 0; sl < ls->hpool; sl++) ls->needs[sl].n = ls->needs[sl].head = 0;
}

/* A console's ask in runs at the host's step rate (or `rate`), with the margin or bare (h:7587). */
static int need_of(p2_ls_t *ls, const p2_ls_link_t *l, int margin, double rate)
{
    if (l->ask < 0) return l->need - (margin ? 0 : p2_ls_margin(F->fps));
    return (int)ceil((l->ask + LS_MARGIN_S * (margin ? 1 : 0)) * (rate != 0.0 ? rate : step_rate(ls)) - 1e-9);
}

/* The consoles a port plays into out, their links in ls->links; -1 while one of them has not reported (h:7799). */
static int console_links(p2_ls_t *ls, uint8_t *out)
{
    uint8_t pl[P2_LS_SEATS_MAX];
    uint32_t played = 0;
    int n = p2_ls_relay_played(R, pl), k = 0;
    p2_ls_feed_link(F, &ls->links[ls->c.src]);
    for (int i = 0; i < n; i++) played |= BIT(pl[i]);
    for (int s = 0; s < ls->c.nsrc; s++) {
        if (!((R->consoles & ~R->dead & played) >> s & 1)) continue;
        if (s != ls->c.src && !(ls->links_has >> s & 1)) return -1;
        out[k++] = (uint8_t)s;
    }
    return k ? k : -1;
}

static int cap_of(p2_ls_t *ls, const uint8_t *cs, int nc)
{
    int cap = ls->links[cs[0]].queue;
    for (int i = 1; i < nc; i++) if (ls->links[cs[i]].queue < cap) cap = ls->links[cs[i]].queue;
    return cap - 2;
}

static void delay_to(p2_ls_t *ls, int have, int want)
{
    p2_ls_relay_add_delay(R, want - have);
    ev(ls, P2_LS_EV_DELAY, have, want, R->next);
}

/* The delay is held as a time: when the step rate changes it becomes that time in runs at the new rate (h:7594). */
static void hold_time(p2_ls_t *ls, int cap, const uint8_t *cs, int nc)
{
    double rate = step_rate(ls), rate0, secs;
    int have = p2_ls_relay_delay_now(R), runs0, lent = ls->lend->on;
    if (ls->has_delay_time) {
        rate0 = ls->dt_rate;
        runs0 = ls->dt_runs;
        secs = ls->dt_secs;
    } else {
        rate0 = rate;
        runs0 = have;
        secs = have / rate;
    }
    if (lent && rate == rate0) return;  /* the runs lent are no part of the time held */
    if (have != runs0 && !lent) secs = have / rate0;
    if (rate != rate0) {
        int a = -1, all = 1, want;
        for (int i = 0; i < nc; i++) if (ls->links[cs[i]].ask < 0) all = 0;
        if (all)
            for (int i = 0; i < nc; i++) {
                int x = need_of(ls, &ls->links[cs[i]], 1, 0.0);
                if (i == 0 || x > a) a = x;
            }
        want = p2_ls_hold_runs(secs, rate, rate0, all ? a : -1, cap);
        if (lent) {
            if (rate >= ls->lend->fast && have > want) want = have;
            ls->lend->on = ls->lend->pace.wrong = 0;
        }
        if (want != have) {
            delay_to(ls, have, want);
            if (want < have) R->changed = R->next;
        }
        needs_clear(ls);
        ls->has_lowered = 0;
        ls->trial = ls->now + LS_LOWER_S;
        if (ls->has_fixed) ls->fixed = want;
        if (want != (int)ceil(secs * rate - 1e-9)) secs = want / rate;
        have = want;
    }
    ls->has_delay_time = 1;
    ls->dt_rate = rate;
    ls->dt_runs = have;
    ls->dt_secs = secs;
}

/* A faster screen may be up: the delay is what its time will be there before the rate has followed, two seconds on;
 * back if it does not follow. In the bundles, as every change (_lend, h:8389). */
static void lend(p2_ls_t *ls, int cap, const uint8_t *cs, int nc)
{
    struct p2_ls_lend *q = ls->lend;
    double rate = ls->dt_rate, fast = p2_pace_fast(&q->pace, ls->now, rate, p2_ls_feed_cap(F), p2_ls_rate_up);
    int have = p2_ls_relay_delay_now(R), known = 1, want, a = 0;
    for (int i = 0; i < nc; i++) if (ls->links[cs[i]].ask < 0) known = 0;
    if (!q->on && q->pace.wrong && p2_pace_paused(&q->pace, ls->now)) return;   /* its loads bring no faster screen */
    if (fast > rate && !q->on && !R->lower) {
        for (int i = 0; known && i < nc; i++) {
            int x = need_of(ls, &ls->links[cs[i]], 1, fast);
            if (i == 0 || x > a) a = x;
        }
        want = p2_ls_hold_runs(ls->dt_secs, fast, rate, known ? a : -1, cap);
        if (want <= have) return;
        q->on = 1;
        q->fast = fast;
        for (int i = 0; i < nc; i++) ls->lent_waits[cs[i]] = (int16_t)ls->links[cs[i]].waits;
        ls->has_lowered = 0;
        delay_to(ls, have, want);
    } else if (fast <= rate && q->on) {
        int waited = 0;
        want = ls->dt_runs;     /* a console that waited meanwhile gets its ask, counted at this rate */
        for (int i = 0; i < nc; i++) {
            int x = need_of(ls, &ls->links[cs[i]], 1, 0.0);
            if (ls->links[cs[i]].waits != ls->lent_waits[cs[i]]) waited = 1;
            if (i == 0 || x > a) a = x;
        }
        if (known && waited) {
            if (a > cap) a = cap;
            if (a > want) want = a;
        }
        q->on = 0;
        q->pace.wrong = 1;
        R->changed = R->next;
        if (want < have) delay_to(ls, have, want);
    }
}

static void fix(p2_ls_t *ls)
{
    ls->has_fixed = 1;
    ls->fixed = p2_ls_relay_delay_now(R);
    ev(ls, P2_LS_EV_FIXED, ls->fixed, R->next, 0);
}

static void hold_live(p2_ls_t *ls, int n)      /* h:7749 */
{
    uint8_t cs[P2_LS_SRC_MAX];
    int nc = console_links(ls, cs), have;
    if (nc > 0 && cap_of(ls, cs, nc) < n) n = cap_of(ls, cs, nc);
    have = p2_ls_relay_delay_now(R);
    if (have != n) delay_to(ls, have, n);
}

static void hold_game_delay(p2_ls_t *ls)       /* h:7813 */
{
    uint8_t cs[P2_LS_SRC_MAX];
    int nc = console_links(ls, cs), have;
    if (!ls->game_capped && nc > 0) {
        int all = 1;
        for (int i = 0; i < nc; i++) if (ls->links[cs[i]].queue < P2_LS_QUEUE2) all = 0;
        if (all || (ls->t_first >= 0 && ls->now - ls->t_first >= LS_FIX_MIN_S)) {
            ls->game_capped = 1;
            if (ls->game_fixed > cap_of(ls, cs, nc)) ls->game_fixed = cap_of(ls, cs, nc);
        }
    }
    have = p2_ls_relay_delay_now(R);
    if (have != ls->game_fixed) delay_to(ls, have, ls->game_fixed);
}

double p2_ls_up_rate(p2_ls_t *ls, double rate)          /* _up_rate, h:8125 */
{
    double fps = F->fps, cap = p2_ls_feed_cap(F);
    double up = fps > rate * (1 + LS_RATE_SNAP) ? (rate > p2_ls_rate_up(fps) ? rate : p2_ls_rate_up(fps)) : rate;
    return cap != 0.0 && cap < up ? cap : up;
}

static int delay_mode(const p2_ls_t *ls)       /* h:6265 */
{
    int m = ls->has_live ? ls->live_mode : ls->room_dmode;
    return m == P2_DM_EDGE ? P2_DM_ADAPTIVE : m;
}

int p2_ls_delay_mode(const p2_ls_t *ls) { return delay_mode(ls); }

int p2_ls_ask_runs(p2_ls_t *ls, int src)
{
    int in = ls->host && src >= 0 && src < ls->c.nsrc && (src == ls->c.src || (ls->links_has >> src & 1));
    if (!in || (!ls->links[src].need && ls->links[src].ask < 0)) return -1;
    return need_of(ls, &ls->links[src], 1, 0.0);
}

static int16_t ms_ask(double s) { return (int16_t)(s < 0 ? -1 : s > 30 ? 30000 : (int)(s * 1000 + 0.5)); }

int p2_ls_fig(const p2_ls_t *ls, p2_ls_fig_t *o)
{
    if (!ls->on || !ls->active) return 0;
    o->run = F->run; o->seats = ls->c.seats; o->src = ls->c.src; o->host = ls->host; o->naks = F->naks;
    o->n[0] = o->n[1] = o->ask_ms[0] = o->ask_ms[1] = -1;
    if (ls->pp) {
        o->mode = P2_DM_EDGE;
        for (int s = 0; s < ls->c.nsrc; s++) {
            int n = -1, a = -1, k = s != ls->c.src;
            ls->c.pp->fig(ls, s, &n, &a);
            if (n > o->n[k]) o->n[k] = (int16_t)n;
            if (a > o->ask_ms[k]) o->ask_ms[k] = (int16_t)a;
        }
        return 1;
    }
    o->mode = ls->host ? (uint8_t)delay_mode(ls) : ls->room_dmode;
    o->n[0] = o->n[1] = (int16_t)(ls->host ? p2_ls_relay_delay_now(R) : ls->has_health ? ls->health_delay : ls->c.delay);
    o->ask_ms[0] = ms_ask(F->ask < 0 ? -1.0 : F->ask + LS_MARGIN_S);
    if (ls->host)
        for (int s = 0; s < ls->c.nsrc; s++) {
            int16_t a = s != ls->c.src && (ls->links_has >> s & 1) && ls->links[s].ask >= 0 ? ms_ask(ls->links[s].ask + LS_MARGIN_S) : -1;
            if (a > o->ask_ms[1]) o->ask_ms[1] = a;
        }
    return 1;
}

static int waits_differ(int waits, int asked) { return waits < 0 || asked != waits; }

static void adapt_delay(p2_ls_t *ls, int rate_only)    /* h:7622 */
{
    uint8_t cs[P2_LS_SRC_MAX];
    double sh[P2_LS_SRC_MAX], la[P2_LS_SRC_MAX], rate, up;
    uint32_t pace = 0, judged = 0, fresh = 0, quick = 0;
    int nc, cap, mode, have, lower_runs, floor_ = P2_LS_DELAY_MIN, want = 0, any = 0, since = 0, k, least = 0;
    int32_t voidr = ls->loc_void;
    double now = ls->now;
    if (!ls->hist[0]) return;   /* a Per player game: each console's delay is the Per player core's (h:8650) */
    if (ls->game_fixed >= 0) {
        hold_game_delay(ls);
        return;
    }
    mode = delay_mode(ls);
    if (mode != ls->dmode) {
        ev(ls, P2_LS_EV_MODE, ls->dmode, mode, R->next);
        ls->dmode = (uint8_t)mode;
        ls->lend->on = 0;
        if (mode != P2_DM_FIXED) ls->has_fixed = 0;
    }
    R->breaks = mode == P2_DM_BREAKS ? LS_BREAK_RUNS : 0;
    if (ls->has_live && mode == P2_DM_FIXED && ls->live_has_n) {
        ls->has_delay_time = 0;         /* the frames the host typed, at any step rate */
        hold_live(ls, ls->live_n);
        return;
    }
    if (mode == P2_DM_FIXED && !ls->has_fixed && ls->t_first >= 0 && now - ls->t_first >= LS_FIX_MAX_S && !rate_only)
        fix(ls);
    nc = console_links(ls, cs);
    if (nc < 0) return;
    cap = cap_of(ls, cs, nc);
    hold_time(ls, cap, cs, nc);
    if (rate_only) return;
    if (ls->has_fixed) {
        for (int i = 0; i < nc; i++) ls->asked[cs[i]] = ls->links[cs[i]].waits;       /* a wait while frozen asks for nothing */
        return;
    }
    if (mode == P2_DM_ADAPTIVE) lend(ls, cap, cs, nc);
    for (int i = 0; i < nc; i++) {
        const p2_ls_link_t *l = &ls->links[cs[i]];
        if (l->waits >= 0 && l->wait_run < voidr) ls->asked[cs[i]] = l->waits;
    }
    for (int i = 0; i < nc; i++) {
        const p2_ls_link_t *l = &ls->links[cs[i]];
        if (waits_differ(l->waits, ls->asked[cs[i]])) fresh |= BIT(cs[i]);
        ls->asked[cs[i]] = l->waits;
    }
    have = p2_ls_relay_delay_now(R);
    /* a console faster than the session (it stalls beside one that does not, which sets the pace) does not move
     * the delay, unless the host waits on its pad on enough of the runs it stalls on: then its stalls are its line's */
    rate = step_rate(ls);
    lower_runs = p2_ls_runs(LS_LOWER_S, rate);
    for (int i = 0; i < nc; i++) {
        int s = cs[i];
        if (s == ls->c.src) sh[s] = share(ls, 0, s, R->next, F->aux[0]);
        else sh[s] = ls->stats_has >> s & 1 ? share(ls, 0, s, R->next, ls->stats[s].stalls) : -1.0;
    }
    for (int i = 0; i < nc; i++) la[cs[i]] = share(ls, 1, cs[i], R->next, R->last[cs[i]]);
    for (int i = 0; i < nc; i++) if (sh[cs[i]] >= 0 && sh[cs[i]] <= LS_PACE_STALLS) pace |= BIT(cs[i]);
    for (int i = 0; i < nc; i++) {
        int s = cs[i], was = ls->has_paced && !(ls->paced >> s & 1);
        /* faster than the session: its waits and LEAD do not move the delay; every other console is judged */
        if (!(pace && sh[s] >= 0 && sh[s] > LS_PACE_STALLS &&
              (la[s] < 0 || la[s] < (was ? LS_PACE_LAST_KEEP : LS_PACE_LAST) * sh[s])))
            judged |= BIT(s);
    }
    if (!ls->has_paced || judged != ls->paced) {
        ls->has_paced = 1;
        ls->paced = judged;
    }
    quick = fresh & ~judged;
    fresh &= judged;
    /* each console's highest ask over the last window is its floor under any lowering, until LS_FLOOR_S after the
     * wait that measured it; a faster console's too (h:8200-8217) */
    for (int i = 0; i < nc; i++) {
        int s = cs[i];
        const p2_ls_link_t *l = &ls->links[s];
        if (l->need && R->next - l->wait_run < p2_ls_runs(LS_FLOOR_S, rate) && l->wait_run >= voidr) {
            needs_add(&ls->needs[hslot_of(ls, s, R->next)], R->next, need_of(ls, l, 1, rate));
        }
        if (ls->hslot[s] != P2_LS_HSLOT_NONE) {
            p2_ls_needs_t *q = &ls->needs[ls->hslot[s]];
            needs_trim(q, R->next - lower_runs);
            if (q->n && q->v[q->head] > floor_) floor_ = q->v[q->head];
        }
    }
    /* a wait in a second that read faster than the rate held: a faster screen has likely begun */
    up = p2_ls_up_rate(ls, rate);
    for (int i = 0; i < nc; i++) {
        int s = cs[i], x;
        if (!((fresh | quick) >> s & 1)) continue;
        x = need_of(ls, &ls->links[s], fresh >> s & 1, up);
        if (!any || x > want) want = x;
        any = 1;
    }
    if (!any) want = 0;
    if (want > cap) want = cap;
    for (int i = 0; i < nc; i++) {
        const p2_ls_link_t *l = &ls->links[cs[i]];
        if (ls->has_lowered && (fresh >> cs[i] & 1) && l->waits >= 0 && l->wait_run >= ls->lowered_f) since = 1;
    }
    if (ls->has_lowered && R->next - ls->lowered_f >= lower_runs && !since) {
        ls->has_lowered = 0;    /* a whole window with no wait after it: the lowering held */
        ls->backoff = LS_BACKOFF_0;
    }
    if (ls->has_lowered && since) {
        int back = have + ls->lowered_k < cap ? have + ls->lowered_k : cap;
        if (back > want) want = back;
        ls->lower_after = now + ls->backoff;
        ls->backoff = ls->backoff * 2 < LS_BACKOFF_1 ? ls->backoff * 2 : LS_BACKOFF_1;
        ls->has_lowered = 0;
    }
    /* a line that loses frames waits past its round trip and margin: a console that waits on its own line (its pad was
     * the last in) while the delay is on trial gets a margin more (h:8238) */
    if (want <= have && now < ls->trial) {
        int own = 0;
        for (int i = 0; i < nc; i++) {
            const p2_ls_link_t *l = &ls->links[cs[i]];
            if ((fresh >> cs[i] & 1) && l->ask >= 0 && l->wait_run >= R->changed && p2_ls_relay_no_lead(R, l->wait_run, cs[i]))
                own = 1;
        }
        if (own) want = have + p2_ls_margin(rate) < cap ? have + p2_ls_margin(rate) : cap;
    }
    if (want > have) {
        ls->trial = now + LS_LOWER_S;
        delay_to(ls, have, want);
        return;
    }
    if (R->repeat || R->lower || now < ls->lower_after || ls->lend->on) return;
    any = 0;
    for (int i = 0; i < nc; i++) {
        const p2_ls_link_t *l = &ls->links[cs[i]];
        if (!(judged >> cs[i] & 1)) continue;
        if (l->held < 0) return;
        if (!any || l->held < least) least = l->held;
        any = 1;
    }
    for (int i = 0; i < nc; i++)
        if ((judged >> cs[i] & 1) && ls->links[cs[i]].held_from < R->changed + P2_LS_QUEUE2) return;
    k = least - 1 - LS_LOWER_SPARE < have - floor_ ? least - 1 - LS_LOWER_SPARE : have - floor_;
    if (k <= 0 && mode == P2_DM_FIXED && ls->t_first >= 0 && now - ls->t_first >= LS_FIX_MIN_S) {
        fix(ls);                /* a whole window since the last change left nothing to take */
    } else if (k > 0) {
        if (ls->has_lowered) ls->backoff = LS_BACKOFF_0;        /* the last lowering was never put back */
        p2_ls_relay_add_delay(R, -k);
        ls->has_lowered = 1;
        ls->lowered_f = R->next;
        ls->lowered_k = k;
        R->changed = R->next;
        ev(ls, P2_LS_EV_DELAY, have, have - k, R->next);
    }
}

void p2_ls_set_mode(p2_ls_t *ls, int dmode) { ls->room_dmode = (uint8_t)dmode; }

int p2_ls_method(p2_ls_t *ls, double now, int mode, int n)     /* h:7761-7787 */
{
    (void)now;
    if (!ls->on || !ls->host) return 1;
    if (ls->game_fixed >= 0) return 3;
    if ((mode != P2_DM_ADAPTIVE && mode != P2_DM_FIXED) || (mode == P2_DM_FIXED) != (n >= 0)) return 4;
    ls->has_live = 1;
    ls->live_mode = mode;
    ls->live_has_n = n >= 0;
    ls->live_n = n;
    ls->has_fixed = 0;
    return 0;
}

/* ---- host: the report, the ports ---- */

static uint32_t u16v(double v) { double r = nearbyint(v); return r >= LS_UNKNOWN - 1 ? LS_UNKNOWN - 1 : (uint32_t)r; }

static void send_map(p2_ls_t *ls)      /* h:7912 */
{
    p32(ls->tx, ls->c.sid);
    p32(ls->tx + 4, (uint32_t)R->map_from);
    ls->tx[8] = R->seats;
    for (int p = 0; p < R->seats; p++) ls->tx[9 + p] = R->ports[p] < 0 ? 0xFF : (uint8_t)R->ports[p];
    for (int s = 0; s < ls->c.nsrc; s++)
        if ((ls->recv >> s & 1) && sess(ls, s)) tx(ls, s, P2_D_LS_MAP, (size_t)(9 + R->seats));
}

static void report_health(p2_ls_t *ls) /* h:7839 */
{
    double late[P2_LS_SEATS_MAX], t0 = ls->has_mark ? ls->mark_t : ls->t0, dt, fps;
    uint32_t held[P2_LS_SEATS_MAX];
    int32_t f0 = ls->has_mark ? ls->mark_f : 0;
    int delay = R->delay + R->shift;    /* in play now: a change waiting for a break is not yet */
    uint8_t *b = ls->tx;
    ls->next_health = ls->now + LS_HEALTH_S;
    dt = ls->now - t0 > 1e-6 ? ls->now - t0 : 1e-6;
    fps = (R->next - f0) / dt;
    ls->has_mark = 1;
    ls->mark_t = ls->now;
    ls->mark_f = R->next;
    p2_ls_relay_window(R, late, held);
    p32(b, ls->c.sid);
    p32(b + 4, (uint32_t)R->next);
    p16(b + 8, u16v(fps * 10));
    b[10] = (uint8_t)(delay < 255 ? delay : 255);
    b[11] = R->seats;
    for (int p = 0; p < R->seats; p++) {
        uint8_t *x = b + 12 + 11 * p;
        int s = R->ports[p], st = s >= 0 && (ls->stats_has >> s & 1);
        p16(x, late[p] < 0 ? LS_UNKNOWN : u16v(late[p]));
        p16(x + 2, held[p] < LS_UNKNOWN - 1 ? held[p] : LS_UNKNOWN - 1);
        p16(x + 4, !st ? LS_UNKNOWN : ls->stats[s].stalls < LS_UNKNOWN - 1 ? ls->stats[s].stalls : LS_UNKNOWN - 1);
        p16(x + 6, !st ? LS_UNKNOWN : ls->stats[s].drops < LS_UNKNOWN - 1 ? ls->stats[s].drops : LS_UNKNOWN - 1);
        p16(x + 8, !st ? LS_UNKNOWN : ls->stats[s].rx_bad < LS_UNKNOWN - 1 ? ls->stats[s].rx_bad : LS_UNKNOWN - 1);
        x[10] = (uint8_t)p2_ls_seat_gone(ls, p);
        memcpy(ls->health_rows[p], x, 11);
    }
    ls->has_health = 1;
    ls->health_t = ls->now;
    ls->health_frame = R->next;
    ls->health_fps10 = (uint16_t)g16(b + 8);
    ls->health_delay = b[10];
    ls->health_n = R->seats;
    for (int s = 0; s < ls->c.nsrc; s++)
        if ((ls->recv >> s & 1) && sess(ls, s)) tx(ls, s, P2_D_LS_HEALTH, (size_t)(12 + 11 * R->seats));
    send_map(ls);
}

int32_t p2_ls_seat_ports(p2_ls_t *ls, double now, const int8_t *srcs, int n)   /* h:7881 */
{
    int32_t f;
    if (!ls->on || !ls->host) return P2_LS_NONE;
    ls->now = now;
    if (ls->pp && ls->stop.on && ls->stop.has_frame) return P2_LS_NONE;         /* the game is stopping (h:8443) */
    flush(ls);
    if (!ls->on) return P2_LS_NONE;
    f = p2_ls_relay_remap(R, srcs, n);
    if (f == P2_LS_NONE) return f;
    if (ls->pp) {               /* the schedule carries the ports, and names the frame every console takes (h:8453) */
        f = ls->c.pp->ports(ls);
        if (f == P2_LS_NONE) return f;
        R->map_from = f;
    }
    ev(ls, P2_LS_EV_PORTS, f, 0, 0);
    if (ls->pp) {
        ls->c.pp->tick(ls);
        pump(ls);
        if (ls->on) ls->c.pp->watch(ls);
        return f;
    }
    for (int i = 0; i < 3; i++) send_map(ls);
    emit(ls);
    return f;
}

int p2_ls_port_wait(p2_ls_t *ls, double now, int s)
{
    int32_t run;
    if (ls->on) ls->now = now;
    if (!ls->on || !ls->host || s < 0 || s >= R->nsrc || (R->dead >> s & 1)) return P2_LS_PORT_OK;
    for (int p = 0; p < ls->c.seats; p++) if (R->ports[p] == s) return P2_LS_PORT_OK;
    if (s == ls->c.src) run = F->run;
    else if (!ls->pp) run = ls->runs_has >> s & 1 ? ls->runs[s] : -1;
    else if (!ls->c.pp->behind(ls, s, &run)) {
        /* Per player: a run comes only with its checks, or its helper stops saying that it has none yet */
        if ((ls->in_has >> s & 1) && now - R->heard[s] >= 1.0) return P2_LS_PORT_OK;
        run = -1;
    }
    if (run < 0) return P2_LS_PORT_STARTING;
    return p2_ls_relay_frame_now(R) - run > LS_BEHIND_S * step_rate(ls) ? P2_LS_PORT_BEHIND : P2_LS_PORT_OK;
}

/* The ports the room's host asked for, once each console it seats is ready: its own page shows the seats already. */
static void seat_asked(p2_ls_t *ls, const int8_t *srcs, int n)                 /* h:8780 */
{
    int8_t want[P2_LS_SEATS_MAX];
    int wait = 0;
    for (int p = 0; p < n; p++) {
        want[p] = srcs[p];
        wait |= p2_ls_port_wait(ls, ls->now, srcs[p]) != P2_LS_PORT_OK;
    }
    ls->has_seat_due = (uint8_t)wait;
    ls->seat_due_n = (uint8_t)n;
    for (int p = 0; p < n; p++) ls->seat_due[p] = want[p];
    if (!wait) p2_ls_seat_ports(ls, ls->now, want, n);
}

void p2_ls_send_home(p2_ls_t *ls, int s)       /* h:7941 */
{
    if (!sess(ls, s) || !ls->far_t || ls->now - ls->far_t[s] < 1.0) return;     /* none: a Per player block without its engine */
    ls->far_t[s] = ls->now;
    p32(ls->tx, ls->c.sid);
    ls->tx[4] = 0;
    tx(ls, s, P2_D_LS_END, 5);
}

void p2_ls_watch_far(p2_ls_t *ls, int s)       /* h:7930 */
{
    if (!(R->dead >> s & 1)) {
        R->dead |= BIT(s);
        ev(ls, P2_LS_EV_NEWS, P2_LS_NEWS_FAR, s, 0);
    }
    p2_ls_send_home(ls, s);
}

/* A seat or a watcher the host has given up on, while we still hear it: its game is no longer the others'. Our console
 * leaves for the room, never left waiting (_cut_home, h:9025; edge: the host's helper lost, h:8999). */
static void go_home(p2_ls_t *ls, int why)
{
    ls->stop.on = 0;
    p2_ls_back_to_room(ls, ls->now);
    end(ls, why, 1, 1);
}

/* ---- datagrams in ---- */

static void on_in(p2_ls_t *ls, int from, const uint8_t *body, size_t n)        /* h:7056 */
{
    int seat, cnt, w = ls->c.width, nh;
    size_t off;
    uint32_t have, first;
    if (!ls->host || n < 18) return;
    seat = body[4];
    have = g32(body + 5);
    first = g32(body + 9);
    cnt = body[13];
    if (g32(body) != ls->c.sid || seat != from || !(ls->recv >> from & 1)) return;
    ls->acked |= BIT(from);
    ls->in_has |= BIT(from);
    if (ls->pp) R->heard[from] = ls->now;
    if (clip(have) > ls->have[seat]) ls->have[seat] = clip(have);
    if (!ls->pp) p2_ls_relay_heard(R, ls->now, seat);   /* every console's pads come in: a watcher's are played once a port takes it */
    if (n < 14 + (size_t)cnt * w + 7) return;
    if (!ls->pp) p2_ls_relay_put_in(R, ls->now, seat, first, cnt, body + 14);     /* Per player: its run and counts alone */
    off = 14 + (size_t)cnt * w;
    ls->stats[seat].stalls = g16(body + off);
    ls->stats[seat].drops = g16(body + off + 2);
    ls->stats[seat].rx_bad = g16(body + off + 4);
    ls->stats_has |= BIT(seat);
    nh = body[off + 6];
    off += 7;
    for (int i = 0; i < nh; i++) {
        if (off + 5 > n) break;
        if (!ls->pp) p2_ls_relay_put_hash(R, seat, clip(g32(body + off)), body[off + 4]);
        off += 5;
    }
    if (off + 2 <= n) {         /* after the hashes: its hook's queue and the delay it asks for */
        int fl = body[off];
        p2_ls_link_t *l = &ls->links[seat];
        l->queue = fl & 1 ? P2_LS_QUEUE2 : P2_LS_QUEUE;
        l->need = body[off + 1];
        l->waits = -1;
        l->wait_run = 0;
        l->held = -1;
        l->held_from = 0;
        l->ask = P2_LS_NO_T;
        if ((fl & 2) && off + 12 <= n) {        /* then its waits, the last one's run and its hook's LEAD */
            l->waits = body[off + 2];
            l->wait_run = clip(g32(body + off + 3));
            l->held = body[off + 7] == 0xFF ? -1 : body[off + 7];
            l->held_from = clip(g32(body + off + 8));
        }
        if ((fl & 4) && off + 16 <= n) {        /* then its Saturn's latest run */
            uint32_t run = g32(body + off + 12);
            ls->runs[seat] = run == 0xFFFFFFFFu ? -1 : clip(run);
            ls->runs_has |= BIT(seat);
            /* given up on, and back: it would wait for good. Its hook runs */
            if (!ls->pp && run != 0xFFFFFFFFu && (R->dead >> seat & 1)) p2_ls_send_home(ls, seat);
        }
        if ((fl & 8) && off + 18 <= n)          /* then how long ago its Saturn last showed life, 0.1 s */
            p2_ls_relay_seen_alive(R, seat, ls->now - g16(body + off + 16) / 10.0);
        if ((fl & 16) && off + 20 <= n) {       /* then its ask as a time, ms (FFFF: it has not waited) */
            uint32_t a = g16(body + off + 18);
            l->ask = a == 0xFFFF ? P2_LS_NO_T : a / 1000.0;
        }
        ls->links_has |= BIT(seat);
    }
    if (!ls->pp) emit_later(ls);
}

static void on_act(p2_ls_t *ls, int from, const uint8_t *body, size_t n)       /* h:6993 */
{
    int src, cnt, w = ls->c.width;
    uint32_t trun, first, ended;
    if (!ls->host || n < 19) return;
    src = body[4];
    trun = g32(body + 5);
    first = g32(body + 10);
    cnt = body[14];
    ended = g32(body + 15);
    if (g32(body) != ls->c.sid || src != from || !(ls->recv >> from & 1) || n < 19 + (size_t)cnt * w) return;
    if (trun != 0xFFFFFFFFu && (!(ls->turns_has >> src & 1) || trun >= ls->turns[src].run)) {
        ls->turns[src].run = trun;
        ls->turns[src].mask = body[9];
        ls->turns_has |= BIT(src);
    }
    if (first <= 0x7FFFFF00u)
        for (int i = 0; i < cnt; i++) p2_ls_relay_lput(R, src, (int32_t)first + i, body + 19 + i * w);
    if (ended != 0xFFFFFFFFu) p2_ls_relay_lend(R, src, clip(ended));
    if (cnt && (!R->has_loc || R->loc_src != src) && sess(ls, src)) {   /* it missed the word that its stretch is over */
        p32(ls->tx, ls->c.sid);
        ls->tx[4] = (uint8_t)src;
        memset(ls->tx + 5, 0, 9);
        p32(ls->tx + 14, (uint32_t)R->next);
        tx(ls, src, P2_D_LS_LOCAL, 18);
    }
    emit_later(ls);
}

static void on_local(p2_ls_t *ls, int from, const uint8_t *body, size_t n)     /* h:6965 */
{
    uint32_t x, lim, need;
    if (ls->host || from != ls->c.host_src || n < 18) return;
    x = g32(body + 6);
    lim = g32(body + 10);
    need = g32(body + 14);
    if (g32(body) != ls->c.sid || body[4] != ls->c.src || need < ls->loc_seen) return;
    ls->loc_seen = need;
    p2_ls_feed_local(F, body[5], clip(x), clip(lim));
    ls->has_loc_need = lim > x;
    ls->loc_need = clip(need);
    if (ls->has_loc_need) send_act(ls);
    pump(ls);
}

static void go_solo(p2_ls_t *ls);

static void on_bundle(p2_ls_t *ls, int from, const uint8_t *body, size_t n)    /* h:7142 */
{
    uint32_t first, pnext = 0;
    int cnt, row = ls->c.seats * ls->c.width, has_pnext, has_shift, has_leads;
    int64_t shift = 0;
    size_t off;
    if (ls->host || from != ls->c.host_src || n < 10) return;
    if (ls->solo) {             /* our console plays its own rows now: a host back must not mix its rows in */
        ls->solo_heard = 1;
        return;
    }
    first = g32(body + 4);
    cnt = body[8];
    if (g32(body) != ls->c.sid || body[9] != ls->c.seats || n < 10 + (size_t)cnt * row || first > 0x7FFFFF00u) return;
    /* the trailer is the pad frame after the host's newest bundle; with fewer than 32 rows that is our last row,
     * so each row plays that less the rows after it */
    off = 10 + (size_t)cnt * row;
    has_pnext = n >= off + 4;
    if (has_pnext) pnext = g32(body + off);
    has_shift = has_pnext && cnt < 32;
    if (has_shift) shift = (int64_t)first + cnt - (int64_t)pnext;
    off += 4;                   /* then our lead on each row (an older host: none) */
    has_leads = n >= off + 2 * (size_t)cnt;
    for (int i = 0; i < cnt; i++) {
        uint32_t ld = has_leads ? g16(body + off + 2 * i) : 0xFFFF;
        /* the pad frame a row plays: any number from a damaged trailer; one no console sent finds no pad */
        int64_t pf = (int64_t)first + i - shift;
        if ((int32_t)first + i >= F->have) store_room(ls);
        p2_ls_feed_add(F, ls->now, (int32_t)first + i, body + 10 + i * row,
                       !has_shift ? P2_LS_NONE : pf < 0 ? -1 : pf > 0x7FFFFFFF ? 0x7FFFFFFF : (int32_t)pf,
                       ld == 0xFFFF ? P2_LS_NO_T : ld / 1000.0);
    }
    if ((int32_t)first + cnt > ls->host_next) ls->host_next = (int32_t)first + cnt;
    ls->unfed_t = P2_LS_NO_T;
    /* our console's next bundle found no room, and the host keeps a bundle for P2_LS_KEEP frames (h:470): it is past
     * that one, which will not come again */
    if (!ls->store_full && F->have == F->low + (int32_t)F->cap && ls->host_next - F->have > P2_LS_KEEP) {
        ls->store_full = 1;
        ev(ls, P2_LS_EV_STORE_FULL, F->have, 0, (int32_t)F->cap);
    }
    if (has_pnext) {
        if (!ls->has_host_pnext || clip(pnext) > ls->host_pnext) ls->host_pnext = clip(pnext);
        if (ls->host_pnext < 0) ls->host_pnext = 0;
        ls->has_host_pnext = 1;
    }
    pump(ls);
}

static void on_health(p2_ls_t *ls, int from, const uint8_t *body, size_t n)    /* h:7864 */
{
    int cnt;
    if (ls->host || from != ls->c.host_src || n < 12) return;
    cnt = body[11];
    if (g32(body) != ls->c.sid || n < 12 + 11 * (size_t)cnt) return;
    ls->has_health = 1;
    ls->health_t = ls->now;
    ls->health_frame = clip(g32(body + 4));
    ls->health_fps10 = (uint16_t)g16(body + 8);
    ls->health_delay = body[10];
    ls->health_n = (uint8_t)(cnt < P2_LS_SEATS_MAX ? cnt : P2_LS_SEATS_MAX);
    memcpy(ls->health_rows, body + 12, 11 * (size_t)ls->health_n);
    /* every console in the game gets bundles 20 times a second: reports without them come to one given up on */
    if (ls->unfed_t < 0) ls->unfed_t = ls->now;
    if (g32(body + 4) && ls->active && !ls->solo && !ls->stop.on && F->run >= 0 && ls->now - ls->unfed_t >= P2_LS_LOST_S)
        go_home(ls, P2_LS_WHY_CUT_OFF);
}

static void on_map(p2_ls_t *ls, int from, const uint8_t *body, size_t n)       /* h:7920 */
{
    int cnt, differ = 0;
    if (ls->host || from != ls->c.host_src || n < 9) return;
    cnt = body[8];
    if (g32(body) != ls->c.sid || cnt != ls->c.seats || n < 9 + (size_t)cnt) return;
    for (int p = 0; p < cnt; p++) {
        int8_t s = body[9 + p] == 0xFF ? -1 : (int8_t)body[9 + p];
        if (s != ls->ports[p]) differ = 1;
        ls->ports[p] = s;
    }
    if (differ) ev(ls, P2_LS_EV_PORTS, clip(g32(body + 4)), 0, 0);
}

static void on_seat(p2_ls_t *ls, const uint8_t *body, size_t n, int room_host) /* h:7932 */
{
    int8_t srcs[P2_LS_SEATS_MAX];
    int cnt;
    if (!ls->host || n < 5 || !ls->c.hids) return;
    cnt = body[4];
    if (g32(body) != ls->c.sid || n < 5 + 8 * (size_t)cnt || !room_host) return;
    if (cnt > P2_LS_SEATS_MAX) cnt = P2_LS_SEATS_MAX;
    for (int p = 0; p < cnt; p++) {
        srcs[p] = -1;           /* no helper (eight zero bytes), or one not in the session: an idle pad */
        for (int s = 0; s < ls->c.nsrc; s++)
            if (!memcmp(body + 5 + 8 * p, ls->c.hids + 8 * s, 8) && memcmp(body + 5 + 8 * p, "\0\0\0\0\0\0\0\0", 8)) {
                srcs[p] = (int8_t)s;
                break;
            }
    }
    seat_asked(ls, srcs, cnt);
}

static void on_save(p2_ls_t *ls, int from, const uint8_t *body, size_t n)      /* h:6184 */
{
    uint32_t total, off, sum = 0;
    size_t piece;
    if (!ls->save_wait || n < 8 || from != ls->c.host_src) return;
    total = g16(body + 4);
    off = g16(body + 6);
    piece = n - 8;
    /* the host cuts its save at every 512 bytes: a piece from anywhere else is not one of its */
    if (g32(body) != ls->c.sid || total != ls->save_total || off + piece > total || off % P2_LS_SAVE_PIECE ||
        (ls->save_got >> off / P2_LS_SAVE_PIECE & 1))
        return;
    memcpy(ls->c.save_buf + off, body + 8, piece);
    ls->save_got |= BIT(off / P2_LS_SAVE_PIECE);
    for (uint32_t o = 0; o < total; o += P2_LS_SAVE_PIECE)
        if (ls->save_got >> o / P2_LS_SAVE_PIECE & 1) sum += total - o < P2_LS_SAVE_PIECE ? total - o : P2_LS_SAVE_PIECE;
    if (sum < total) return;
    if (p2_crc32(ls->c.save_buf, total, 0) != ls->save_crc) {
        ls->save_got = 0;       /* it failed its check: asked for again */
        return;
    }
    ls->shared = 1;
    ls->save = ls->c.save_buf;
    ls->save_n = (uint16_t)total;
    ls->save_wait = 0;
    ev(ls, P2_LS_EV_SAVE, (int32_t)total, 0, 0);
    send_in(ls);
}

int p2_ls_on_start(p2_ls_t *ls, void *mem, double now, int from, const uint8_t *body, size_t n,
                   const p2_ls_cfg_t *room, int ready)           /* h:7184 */
{
    uint32_t sid, game;
    int seats, delay, seat, width, began = 0, ok;
    if (n < 11 || !room) return 0;
    ls->now = now;
    sid = g32(body);
    game = g32(body + 4);
    seats = body[8];
    delay = body[9];
    seat = body[10];
    width = n > 11 ? body[11] & 0x7F : 1;
    /* a watcher takes the source the host gave it: the watchers' order may still be settling here */
    ok = room->src < room->seats ? seat == room->src : room->seats <= seat && seat < room->nsrc;
    if (from != room->host_src || sid != room->sid || seats != room->seats || width != room->width || !ok) return 0;
    if ((n > 11 && (body[11] & 0x80)) != (room->per_player && room->pp)) return -1;
    if (!ls->on || sid != ls->c.sid) {
        p2_ls_cfg_t c = *room;
        if (!ready) return 0;   /* not ready for it: the host repeats it */
        if (ls->on) end(ls, P2_LS_WHY_NEW_SESSION, 0, 1);
        c.sid = sid;
        c.game = game;
        c.delay = (uint8_t)delay;
        c.src = (uint8_t)seat;
        begin(ls, mem, &c, 0, now);
        began = 1;
        if (n >= 18) {
            uint32_t total = g16(body + 12);
            if (total == 0) {
                ls->shared = 1;
                ls->save = NULL;
                ls->save_n = 0;
            } else if (total != P2_LS_NO_SAVE && total <= P2_LS_SAVE_MAX && c.save_buf && total <= c.save_cap) {
                ls->save_wait = 1;
                ls->save_total = (uint16_t)total;
                ls->save_crc = g32(body + 14);
                ls->save_got = 0;
                memset(c.save_buf, 0, total);
            }
        }
    }
    if (!ls->pp) send_in(ls);
    return began;
}

void p2_ls_datagram(p2_ls_t *ls, double now, int from, uint8_t dtype, const uint8_t *body, size_t n, int room_host)
{                               /* h:7492 */
    if (!ls->on || from < 0 || from >= ls->c.nsrc) return;
    ls->now = now;
    if (dtype == P2_D_LS_IN || dtype == P2_D_LS_ACT || dtype == P2_D_LS_EDGE) {
        if (!(ls->in_rate_has >> from & 1)) {
            ls->in_rate_has |= BIT(from);
            p2_ls_bucket_init(&ls->in_rate[from], LS_IN_S, LS_IN_S, now);
        }
        if (!p2_ls_bucket_take(&ls->in_rate[from], now)) return;
    }
    switch (dtype) {
    case P2_D_LS_IN: on_in(ls, from, body, n); break;
    case P2_D_LS_BUNDLE: on_bundle(ls, from, body, n); break;
    case P2_D_LS_HEALTH: on_health(ls, from, body, n); break;
    case P2_D_LS_MAP: on_map(ls, from, body, n); break;
    case P2_D_LS_SEAT: on_seat(ls, body, n, room_host); break;
    case P2_D_LS_SAVE: on_save(ls, from, body, n); break;
    case P2_D_LS_LOCAL: on_local(ls, from, body, n); break;
    case P2_D_LS_ACT: on_act(ls, from, body, n); break;
    case P2_D_LS_EDGE:
        if (!ls->pp || (ls->host && !(ls->recv >> from & 1))) break;
        /* it took our START; with a save only its D_LS_IN says so, which waits for the save (6e2acb84, h:8263) */
        if (ls->host && !(ls->shared && ls->save_n) && n > 4 && g32(body) == ls->c.sid && body[4] == from) ls->acked |= BIT(from);
        ls->c.pp->edge(ls, from, body, n);
        break;
    case P2_D_LS_STOP:
        if (n >= 12 && !ls->host && from == ls->c.host_src && g32(body) == ls->c.sid && !ls->stop.on) {
            memset(&ls->stop, 0, sizeof ls->stop);
            ls->stop.on = ls->stop.has_frame = 1;
            ls->stop.frame = clip(g32(body + 4));
            ls->stop.game = g32(body + 8);
            ls->stop.t = now;
            if (ls->pp) ls->c.pp->hold(ls, ls->stop.frame);     /* no frame at or past it is released here either */
            ev(ls, P2_LS_EV_STOP, ls->stop.frame, (int32_t)ls->stop.game, 0);
            send_in(ls);
        }
        break;
    case P2_D_LS_END:
        if (n < 4 || g32(body) != ls->c.sid) break;
        if (!ls->host && from == ls->c.host_src && n >= 9 && body[4] == LS_END_SWITCH && !ls->stop.on) {
            memset(&ls->stop, 0, sizeof ls->stop);
            ls->stop.on = 1;
            ls->stop.game = g32(body + 5);
            ls->stop.t = now;
        }
        if (ls->host) {
            if ((ls->recv >> from & 1) && !(R->dead >> from & 1)) {
                flush(ls);
                if (!ls->on) return;
                R->dead |= BIT(from);
                seat_left(ls, from, P2_LS_WHY_SEAT_LEFT, P2_LS_NEWS_LEFT);
                if (ls->pp) ls->c.pp->leave(ls, from, body, n);
                else emit(ls);
            }
        } else if (from == ls->c.host_src && !ls->solo) {
            if (ls->stop.on) on_release(ls, P2_LS_WHY_HOST_SWITCH, 0);
            else if (ls->c.room) {
                p2_ls_back_to_room(ls, now);
                on_release(ls, P2_LS_WHY_HOST_ENDED, 0);        /* back to the room */
            } else go_solo(ls);
        }
        break;
    default: break;
    }
}

/* ---- a seat ---- */

static int in_start(const p2_ls_t *ls, const uint8_t *pad)
{
    int w = ls->c.width;
    return w != P2_LS_TRANSPORT && (pad[0] & P2_LS_START_BIT) && !p2_ls_pad_is_sync(pad, w);
}

static uint8_t *in_at(const p2_ls_t *ls, int32_t fr) { return ls->in_pad + (size_t)((uint32_t)fr % P2_LS_INPUTS) * ls->c.width; }
#define IN_FLAG(fr) ls->in_flag[(uint32_t)(fr) % P2_LS_INPUTS]

static void in_put(p2_ls_t *ls, int32_t fr, const uint8_t *pad)
{
    if (ls->in_hi == ls->in_lo) ls->in_lo = ls->in_hi = fr;
    if (fr < ls->in_hi) return;
    while (ls->in_hi < fr) {    /* never: a console's runs come in order, each one's pad */
        if (ls->in_hi - ls->in_lo == P2_LS_INPUTS) ls->in_lo++;
        IN_FLAG(ls->in_hi) = 0;
        ls->in_hi++;
    }
    if (ls->in_hi - ls->in_lo == P2_LS_INPUTS) {
        ls->in_lo++;            /* the host is this far behind: the oldest goes */
        ls->in_full++;
    }
    memcpy(in_at(ls, fr), pad, ls->c.width);
    IN_FLAG(fr) = 0x80;
    ls->in_hi = fr + 1;
}

static void send_in(p2_ls_t *ls)       /* h:7105 */
{
    int32_t done, keep, fr, first;
    int cnt = 0, w = ls->c.width, nh;
    uint8_t *b = ls->tx;
    size_t off;
    p2_ls_link_t lk;
    double quiet;
    long v;
    if (!ls->on || ls->host || !sess(ls, ls->c.host_src) || ls->save_wait) return;
    if (radio_full(ls)) {
        ls->next_send = ls->now;        /* the next tick asks again */
        return;
    }
    done = ls->has_host_pnext ? ls->host_pnext : ls->host_next;
    /* a console that trails another's local stretch has its pad frames passed by: a START in one that never went
     * up in time still goes up (twice: no bundle acknowledges it), for the host to keep */
    keep = done;
    for (fr = ls->in_lo; fr < ls->in_hi && fr < done; fr++)
        if ((IN_FLAG(fr) & 0x80) && in_start(ls, in_at(ls, fr)) && (IN_FLAG(fr) & 3) < 2) {
            keep = fr;
            break;
        }
    if (F->turns && keep > done - 1) keep = done - 1;   /* a stretch may have passed that one by: is a button in the next one held? */
    if (keep > ls->in_lo) ls->in_lo = keep < ls->in_hi ? keep : ls->in_hi;
    first = ls->host_next;
    p32(b, ls->c.sid);
    b[4] = ls->c.src;
    p32(b + 5, (uint32_t)F->have);
    for (fr = ls->in_lo; fr < ls->in_hi && cnt < 64; fr++) {
        if (!(IN_FLAG(fr) & 0x80)) continue;
        if (!cnt) first = fr;
        if (in_start(ls, in_at(ls, fr))) {
            int late = IN_FLAG(fr) & 3;
            late = fr < done ? (late < 3 ? late + 1 : 3) : 2;
            IN_FLAG(fr) = (uint8_t)(0x80 | late);
        }
        memcpy(b + 14 + cnt * w, in_at(ls, fr), (size_t)w);
        cnt++;
    }
    p32(b + 9, (uint32_t)first);
    b[13] = (uint8_t)cnt;
    off = 14 + (size_t)cnt * w;
    if (F->checks_n > 4 && !ls->pp) {   /* the last four checks go up, each time */
        memmove(F->checks, F->checks + F->checks_n - 4, 4 * sizeof F->checks[0]);
        F->checks_n = 4;
    }
    nh = ls->pp ? 0 : F->checks_n;      /* Per player: they go with D_LS_EDGE */
    p16(b + off, F->aux[0] & 0xFFFF);
    p16(b + off + 2, F->aux[1] & 0xFFFF);
    p16(b + off + 4, F->aux[2] & 0xFFFF);
    b[off + 6] = (uint8_t)nh;
    off += 7;
    for (int i = 0; i < nh; i++) {
        p32(b + off, (uint32_t)F->checks[i].run);
        b[off + 4] = F->checks[i].v;
        off += 5;
    }
    p2_ls_feed_link(F, &lk);
    b[off] = (uint8_t)((F->v2 ? 1 : 0) | (!ls->pp || ls->stop.on ? 30 : 26));   /* else a stop would take its last word for "never ran" */
    b[off + 1] = (uint8_t)(F->need < 255 ? F->need : 255);
    b[off + 2] = (uint8_t)(lk.waits & 0xFF);
    p32(b + off + 3, (uint32_t)lk.wait_run);
    b[off + 7] = lk.held < 0 ? 0xFF : (uint8_t)lk.held;
    p32(b + off + 8, (uint32_t)lk.held_from);
    p32(b + off + 12, (uint32_t)F->run);
    quiet = (ls->now - alive_at(ls)) * 10;
    v = quiet >= 0xFFFE ? 0xFFFE : (long)quiet;
    p16(b + off + 16, (uint32_t)(v < 0 ? 0 : v));
    if (F->ask < 0) p16(b + off + 18, 0xFFFF);
    else {
        double ms = nearbyint(F->ask * 1000);
        p16(b + off + 18, ms >= 0xFFFE ? 0xFFFE : (uint32_t)ms);
    }
    tx(ls, ls->c.host_src, P2_D_LS_IN, off + 20);
    ls->next_send = ls->now + LS_RESEND_S;
}

/* Who our game says competes and, in a stretch, the pads our console played from the run the host lacks (h:6979). */
static void send_act(p2_ls_t *ls)
{
    uint8_t *b = ls->tx;
    int cnt = 0, w = ls->c.width;
    const uint8_t *pad;
    if (!ls->on || !sess(ls, ls->c.host_src) || ls->save_wait) return;
    if (ls->has_loc_need)
        while (cnt < 64 && (pad = p2_ls_feed_exact(F, ls->loc_need + cnt)) != NULL) {
            memcpy(b + 19 + cnt * w, pad, (size_t)w);
            cnt++;
        }
    ls->has_turn_sent = F->has_turn;
    ls->turn_sent_run = F->turn_run;
    ls->turn_sent_v = F->turn_v;
    ls->has_ended_sent = F->ended != P2_LS_NONE;
    ls->ended_sent = F->ended;
    p32(b, ls->c.sid);
    b[4] = ls->c.src;
    p32(b + 5, F->has_turn ? (uint32_t)F->turn_run : 0xFFFFFFFFu);
    b[9] = F->has_turn ? F->turn_v : 0;
    p32(b + 10, ls->has_loc_need ? (uint32_t)ls->loc_need : 0);
    b[14] = (uint8_t)cnt;
    p32(b + 15, F->ended == P2_LS_NONE ? 0xFFFFFFFFu : (uint32_t)F->ended);
    tx(ls, ls->c.host_src, P2_D_LS_ACT, (size_t)(19 + cnt * w));
}

static void solo(p2_ls_t *ls)          /* h:7169 */
{
    uint8_t row[P2_LS_ROW_MAX];
    int seat = p2_ls_seat(ls), w = ls->c.width;
    memset(row, 0, sizeof row);
    if (seat < 0) {
        while (F->have <= F->run + ls->c.delay) {
            int32_t fr = F->have;
            p2_ls_feed_add(F, ls->now, fr, row, P2_LS_NONE, P2_LS_NO_T);
            if (F->have == fr) break;   /* the feed is full: it goes on as our console plays */
        }
        return;
    }
    for (;;) {
        int32_t fr = F->have;
        int held = fr >= ls->in_lo && fr < ls->in_hi && (IN_FLAG(fr) & 0x80);
        if (fr >= ls->c.delay && !held) break;
        memset(row + seat * w, 0, (size_t)w);
        if (fr >= ls->c.delay && held) memcpy(row + seat * w, in_at(ls, fr), (size_t)w);
        p2_ls_feed_add(F, ls->now, fr, row, P2_LS_NONE, P2_LS_NO_T);
        if (F->have == fr) break;
        if (held) IN_FLAG(fr) = 0;
    }
}

static void go_solo(p2_ls_t *ls)       /* h:7944 */
{
    ev(ls, P2_LS_EV_SOLO, 0, 0, 0);
    ls->solo = 1;
    solo(ls);
    pump(ls);
}

/* ---- our console's bytes ---- */

#ifdef P2_CTL
static int ctl_leave(const p2_ls_t *ls) { return (ls->ctl.bits[0] & 0x0F) == 0x0F; }     /* h: LS_LEAVE_PAD */

int32_t p2_ls_run(const p2_ls_t *ls) { return ls->on && ls->active ? ls->feed.run : -1; }

int p2_ls_ctl_pad(p2_ls_t *ls, uint16_t pad, int runs, int32_t *first)       /* h:7429 */
{
    int w = ls->c.width;
    if (!ls->on || !ls->active || ls->stop.on || ls->left) return P2_CTL_NO_GAME;
    if (w == P2_LS_TRANSPORT) return P2_CTL_NO_PAD;
    if (ls->c.src >= ls->c.seats) return P2_CTL_NO_SEAT;
    memset(&ls->ctl, 0, sizeof ls->ctl);
    *first = F->run + 1;
    if (runs <= 0) return 0;
    ls->ctl.bits[0] = (uint8_t)pad;                             /* R L D U St A C B first */
    if (w > 1) ls->ctl.bits[1] = (uint8_t)(pad >> 8);
    ls->ctl.first = *first;
    ls->ctl.last = *first + runs - 1;
    ls->ctl.on = 1;
    return 0;
}

static const uint8_t *ctl_in(p2_ls_t *ls, int32_t run, const uint8_t *pad, uint8_t *b)     /* h:7454 */
{
    int w = ls->c.width;
    if (!ls->ctl.on || run < ls->ctl.first || run > ls->ctl.last || p2_ls_pad_is_sync(pad, w)) return pad;
    for (int i = 0; i < w; i++) b[i] = ctl_leave(ls) ? 0 : (uint8_t)(pad[i] | ls->ctl.bits[i]);
    return b;
}

static void ctl_ran(p2_ls_t *ls)                                /* the bytes are read: the leave, and the end of the hold */
{
    if (!ls->ctl.on || F->run < ls->ctl.first) return;
    if (ctl_leave(ls)) {
        if (!F->leaving) { F->leaving = 1; F->leave_t = ls->now; }
        F->leave_down = F->run < ls->ctl.last;
    }
    if (F->run >= ls->ctl.last) ls->ctl.on = 0;
}
#endif

static void seg_in(void *ctx, int32_t frame, const uint8_t *pad)
{
    p2_ls_t *ls = (p2_ls_t *)ctx;
#ifdef P2_CTL
    uint8_t held[P2_LS_W_MAX];
    pad = ctl_in(ls, frame - F->delay, pad, held);
#endif
    p2_ls_seg_t *g = ls->nsegs ? &ls->segs[ls->nsegs - 1] : NULL;
    if (g && g->frame + g->count == frame && g->count < 0xFFFF && !memcmp(g->pad, pad, ls->c.width)) {
        g->count++;
        return;
    }
    if (ls->nsegs == LS_SEGS) return;   /* never: P2_LS_UP_MAX bytes hold fewer packets than that */
    g = &ls->segs[ls->nsegs++];
    g->frame = frame;
    g->count = 1;
    memcpy(g->pad, pad, ls->c.width);
}

static void quiet_away(p2_ls_t *ls)    /* h:8199 */
{
    ev(ls, P2_LS_EV_AWAY, 0, 0, 0);
    if (!ls->leaver) ev(ls, P2_LS_EV_DROP_LINE, 0, 0, 0);
}

static void from_saturn(p2_ls_t *ls, const uint8_t *data, size_t n)    /* h:6768 */
{
    if (!ls->on) {              /* after a session that counted it as gone: its game's packets say it is still there */
        if (ls->leaver) {
            p2_ls_feed_in(F, ls->now, data, n, NULL, NULL);
            leaver_tick(ls);
        }
        return;
    }
    ls->nsegs = 0;
    p2_ls_feed_in(F, ls->now, data, n, seg_in, ls);
#ifdef P2_CTL
    ctl_ran(ls);
#endif
    if (F->stuck.seen) {
        F->stuck.seen = 0;
        ev(ls, P2_LS_EV_STUCK, (int32_t)F->stuck.last[0], 0, 0);
    }
    ls->stats[ls->c.src].stalls = F->aux[0];
    ls->stats[ls->c.src].drops = F->aux[1];
    ls->stats[ls->c.src].rx_bad = F->aux[2];
    ls->stats_has |= BIT(ls->c.src);
    on_release(ls, 0, 0);
    if (!ls->on) return;
    if (ls->pp) {
        ls->c.pp->own(ls);
        if (ls->host) own_checks(ls);
        return;                 /* the tick, later in this pass, sends, releases and pumps */
    }
    if (ls->host) {
        for (int i = 0; i < ls->nsegs; i++)
            for (int k = 0; k < ls->segs[i].count; k++) {
                if (ls->lend) p2_pace_ran(&ls->lend->pace, ls->now);     /* a Per player block has none */
                p2_ls_relay_put(R, ls->now, ls->c.src, ls->segs[i].frame + k, ls->segs[i].pad);
            }
        if (F->has_turn) {
            ls->turns[ls->c.src].run = (uint32_t)F->turn_run;
            ls->turns[ls->c.src].mask = F->turn_v;
            ls->turns_has |= BIT(ls->c.src);
        }
        local_own(ls);
        own_checks(ls);
        emit_later(ls);
        return;                 /* flush() pumps */
    } else {
        int turn_new, ended_new;
        for (int i = 0; i < ls->nsegs; i++)
            for (int k = 0; k < ls->segs[i].count; k++) in_put(ls, ls->segs[i].frame + k, ls->segs[i].pad);
        if (ls->solo) solo(ls);
        else if (ls->nsegs) send_in(ls);
        turn_new = F->has_turn != ls->has_turn_sent ||
            (F->has_turn && (F->turn_run != ls->turn_sent_run || F->turn_v != ls->turn_sent_v));
        ended_new = (F->ended != P2_LS_NONE) != ls->has_ended_sent || (ls->has_ended_sent && F->ended != ls->ended_sent);
        if (!ls->solo && (ls->has_loc_need || turn_new || ended_new)) send_act(ls);
    }
    pump(ls);
}

void p2_ls_from_saturn(p2_ls_t *ls, double now, const uint8_t *data, size_t n)
{
    ls->now = now;
    while (n) {
        size_t k = n < P2_LS_UP_MAX ? n : P2_LS_UP_MAX;
        from_saturn(ls, data, k);
        data += k;
        n -= k;
    }
}

/* ---- timers ---- */

/* Our console (its hook keeps alive) silent LS_QUIET_S, or LS_QUIET_WAIT_S while it waits for a bundle; what came
 * while this helper was held up is read first, since it is no silence (h:8268). */
static int quiet_now(const p2_ls_t *ls)
{
    return ls->on && ls->active && ls->feed.keepalive &&
           ls->now - ls->feed.last_rx >= (ls->feed.stalled ? LS_QUIET_WAIT_S : LS_QUIET_S);
}

static int saturn_quiet(p2_ls_t *ls)
{
    double now = ls->now;
    if (quiet_now(ls)) {
        ask(ls, P2_LS_ASK_DRAIN, 0);
        ls->now = now;
        if (ls->on && ls->host) flush(ls);
    }
    return quiet_now(ls);
}

static void quiet_end(p2_ls_t *ls)     /* h:8182, h:8190 */
{
    if (ls->host) {             /* the host's console is gone: the seats go back to the room */
        memset(&ls->stop, 0, sizeof ls->stop);
        ls->stop.on = 1;
        ls->stop.game = P2_LS_LOBBY_PICK;
        ls->stop.t = ls->now;
        ls->stop.gone = F->leave_hook;  /* it pressed A+B+C+Start: no RESET */
    } else if (F->leave_hook) {
        if (!ls->stop.on) p2_ls_back_to_room(ls, ls->now);
        ls->stop.gone = 1;
    }
    end(ls, P2_LS_WHY_QUIET, 1, 0);
    quiet_away(ls);
}

void p2_ls_tick(p2_ls_t *ls, double now)       /* h:8047 */
{
    double since, limit;
    ls->now = now;
    if (ls->on && ls->host) flush(ls);
    if (ls->last_tick >= 0 && now - ls->last_tick >= LS_HELD_UP_S && ls->on) {
        /* this helper was held up: no silence is counted over it */
        if (F->last_rx < now) F->last_rx = now;
        if (ls->host && !ls->pp) for (int s = 0; s < R->nsrc; s++) if (R->heard[s] < now) R->heard[s] = now;
    }
    ls->last_tick = now;
    leaver_tick(ls);
    if (!ls->on) return;
    /* After the boot retry the console reloads or is reset and calls back: wait as long as the host's no-show rule.
     * Its save's transfer is not counted: the wait is from its last save frame, within a bound. */
    if (ls->boot_retry < 0) {
        since = ls->t0 > ls->save_t ? ls->t0 : ls->save_t;
        limit = LS_PENDING_S;
    } else {
        since = ls->boot_retry;
        limit = P2_LS_NO_SHOW_S;
    }
    if (ls->pending && now - since >= limit) {
        end(ls, P2_LS_WHY_NO_START, 1, 1);
        return;
    }
    if (ls->pending && ls->boot_retry < 0 && now - ls->t0 >= LS_SAVE_START_S) {
        end(ls, P2_LS_WHY_NO_START_SAVE, 1, 1);
        return;
    }
    on_release(ls, 0, 0);
    if (!ls->on) return;
    boot_check(ls);
    if (ls->host) {
        send_starts(ls);
        if (ls->has_seat_due) seat_asked(ls, ls->seat_due, ls->seat_due_n);
        if (!ls->on) return;
    }
    if (ls->host && ls->pp) {
        pp_host_tick(ls);
        return;
    }
    if (ls->host) {
        uint32_t gone;
        if (now >= ls->next_send && !radio_full(ls)) {
            ls->next_send = now + LS_RESEND_S;
            for (int s = 0; s < ls->c.nsrc; s++) if (ls->recv >> s & 1) send_bundles(ls, s, ls->have[s]);
            local_tell(ls, 1);
        }
        gone = p2_ls_relay_check_lost(R, now, ls->c.src);
        for (int s = 0; s < ls->c.nsrc; s++) if (gone >> s & 1) seat_left(ls, s, P2_LS_WHY_SEAT_SILENT, P2_LS_NEWS_LEFT);
        for (int s = 0; s < ls->c.nsrc; s++) {      /* a watcher that lacks a bundle no longer held */
            int port = port_of(ls, s) >= 0;
            if ((ls->recv & ls->in_has & ~R->dead) >> s & 1 && !port && R->next - ls->have[s] > LS_FAR) p2_ls_watch_far(ls, s);
        }
        gone = p2_ls_relay_check_no_show(R, now, ls->c.src);
        for (int s = 0; s < ls->c.nsrc; s++) if (gone >> s & 1) seat_left(ls, s, P2_LS_WHY_SEAT_NO_SHOW, P2_LS_NEWS_NO_LOAD);
        /* in a stretch no console's waits or LEAD measure its line; a change of step rate is still made at once */
        adapt_delay(ls, R->has_loc);
        emit(ls);
        if (!ls->on) return;
        if (now >= ls->next_health) report_health(ls);
        empty_check(ls);
        if (!ls->on) return;
        if (ls->stop.on) {
            stop_tick(ls);
            if (!ls->on) return;
        }
        if (saturn_quiet(ls)) {
            quiet_end(ls);
            return;
        }
    } else if (ls->pp) {
        pp_seat_tick(ls);
        return;
    } else {
        if (!ls->solo && saturn_quiet(ls)) {
            quiet_end(ls);
            return;
        }
        if (!ls->on) return;
        if (!ls->solo && now >= ls->next_send) {
            send_in(ls);
            if (ls->has_loc_need) send_act(ls);
        }
        if (ls->active && !ls->solo && !(ls->io.peer && (ls->io.peer(ls->io.ctx, ls->c.host_src) & 2))) go_solo(ls);
    }
    if (ls->on && ls->active && F->v2) pump(ls);       /* an A6 hook's budget refills by time */
}

/* The host's START, twice a second to who has not answered, and the save after it (h:8624). A Per player game's
 * says so, and ends with the watching consoles' helpers in source order (_start_srcs, h:6538). */
static void send_starts(p2_ls_t *ls)
{
    int w = ls->pp && ls->c.hids && ls->c.pp_nsrc > ls->c.seats ? ls->c.pp_nsrc - ls->c.seats : 0;
    if (ls->now < ls->next_start) return;
    ls->next_start = ls->now + LS_START_S;
    for (int s = 0; s < ls->c.nsrc; s++) {
        uint8_t *b = ls->tx;
        size_t n = 18;
        if (!(ls->recv >> s & 1) || (ls->acked >> s & 1) || !sess(ls, s)) continue;
        p32(b, ls->c.sid);
        p32(b + 4, ls->c.game);
        b[8] = ls->c.seats;
        b[9] = ls->c.delay;
        b[10] = (uint8_t)s;
        b[11] = (uint8_t)(ls->c.width | (ls->pp ? 0x80 : 0));
        p16(b + 12, ls->shared ? ls->save_n : P2_LS_NO_SAVE);
        p32(b + 14, ls->shared ? p2_crc32(ls->save, ls->save_n, 0) : 0);
        if (w) {
            b[n++] = (uint8_t)w;
            memcpy(b + n, ls->c.hids + 8 * ls->c.seats, 8 * (size_t)w);
            n += 8 * (size_t)w;
        }
        tx(ls, s, P2_D_LS_START, n);
        for (uint32_t off = 0; ls->shared && off < ls->save_n; off += P2_LS_SAVE_PIECE) {
            uint32_t k = ls->save_n - off < P2_LS_SAVE_PIECE ? ls->save_n - off : P2_LS_SAVE_PIECE;
            p32(b, ls->c.sid);
            p16(b + 4, ls->save_n);
            p16(b + 6, off);
            memcpy(b + 8, ls->save + off, k);
            tx(ls, s, P2_D_LS_SAVE, 8 + k);
        }
    }
}

/* A Per player game's host (h:8636): it bundles nothing. */
static void pp_host_tick(p2_ls_t *ls)
{
    ls->c.pp->tick(ls);
    pump(ls);
    if (!ls->on) return;                /* its send found our console's line dead */
    ls->c.pp->watch(ls);
    empty_check(ls);
    if (!ls->on) return;
    if (ls->stop.on) {
        stop_tick(ls);
        if (!ls->on) return;
    }
    if (saturn_quiet(ls)) quiet_end(ls);
}

/* A Per player game's seat, or a watcher (h:8695-8716). */
static void pp_seat_tick(p2_ls_t *ls)
{
    int why;
    ls->c.pp->tick(ls);
    pump(ls);
    if (!ls->on) return;                /* its send found our console's line dead */
    ls->c.pp->watch(ls);
    if (saturn_quiet(ls)) {
        quiet_end(ls);
        return;
    }
    if (!ls->on) return;
    if ((ls->stop.on || F->run < 0) && ls->now >= ls->next_send)
        send_in(ls);                    /* our console's run, which the host's stop waits on, or its life before its first */
    if (!ls->active) return;
    why = !(ls->io.peer && (ls->io.peer(ls->io.ctx, ls->c.host_src) & 2)) ? P2_LS_WHY_HOST_LOST : ls->c.pp->over(ls);
    if (why) go_home(ls, why);          /* no play alone here */
}

double p2_ls_next_due(const p2_ls_t *ls, double now)   /* h:8284 */
{
    if (!ls->on) return -1.0;
    if (ls->active && ls->feed.v2 && ls->feed.sent < ls->feed.have) return p2_ls_feed_wake_in(&ls->feed, now);
    return LS_RESEND_S;
}

#ifdef P2_LS_TEST
void p2_ls_t_send_in(p2_ls_t *ls, double now) { ls->now = now; if (now >= ls->next_send) send_in(ls); }
void p2_ls_t_resend(p2_ls_t *ls, double now)
{
    ls->now = now;
    if (now >= ls->next_send) {
        ls->next_send = now + LS_RESEND_S;
        for (int s = 0; s < ls->c.nsrc; s++) if (ls->recv >> s & 1) send_bundles(ls, s, ls->have[s]);
    }
}
void p2_ls_t_adapt(p2_ls_t *ls, double now) { ls->now = now; adapt_delay(ls, 0); }
void p2_ls_t_emit(p2_ls_t *ls, double now) { ls->now = now; emit(ls); }
void p2_ls_t_flush(p2_ls_t *ls, double now) { ls->now = now; if (ls->on && ls->host) flush(ls); }
void p2_ls_t_pump(p2_ls_t *ls, double now) { ls->now = now; pump(ls); }
double p2_ls_t_share(p2_ls_t *ls, int kind, int src, int32_t frame, uint32_t n) { return ls->hist[0] ? share(ls, kind, src, frame, n) : -1.0; }
void p2_ls_t_hist_clear(p2_ls_t *ls) { hist_clear(ls); }
#endif
