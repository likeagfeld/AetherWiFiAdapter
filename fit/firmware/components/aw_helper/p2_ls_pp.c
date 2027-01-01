/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: a Per player game's session (see p2_ls_pp.h). h: is sbhelper.py at ebb1038cb. */
#include <math.h>
#include <string.h>
#include "p2_ls_pp.h"

#define F (&ls->feed)
#define A8(n) (((n) + 7) & ~(size_t)7)
#define PP_WINDOW_S 60          /* EDGE_WINDOW_S, h:486: a session outside a Per player room */
#define PP_PAIRS 64             /* pairs a second of the budget; ... such a session, whose window is three times as long */
#define PP_PAIRS_LONG 32
#define PP_VIA_LEAST 32         /* pairs whose pads are or were passed on */
#define PP_PATH_KEEP_S 600.0    /* EDGE_PATH_KEEP_S, h:525 */
#define PP_RUN_FPS_MIN 10.0     /* EDGE_RUN_FPS_MIN, h:5340 */
#define PP_CHECKS_S 0.1         /* h:480 */
#define PP_STALL_S 2.0          /* h:481 */
#define PP_REPORT_S 10.0        /* LS_REPORT_S, h:477 */

static void p32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static uint32_t g32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t ms_of(double t) { return (uint32_t)(uint64_t)(t * 1000.0 + 1e-6); }
static int sess(p2_ls_t *ls, int src) { return ls->io.peer ? ls->io.peer(ls->io.ctx, src) & 1 : 0; }
static void ev(p2_ls_t *ls, int e, int32_t a, int32_t b, int32_t c) { if (ls->io.event) ls->io.event(ls->io.ctx, e, a, b, c); }

/* ---- memory ---- */

static unsigned window_of(const p2_ls_cfg_t *c) { return c->per_player == 1 ? P2_ED_WINDOW_S : PP_WINDOW_S; }
static unsigned pairs_of(const p2_ls_cfg_t *c) { return c->per_player != 1 ? PP_PAIRS_LONG : c->pp_pairs ? c->pp_pairs : PP_PAIRS; }
static int nsrc_of(const p2_ls_cfg_t *c) { return c->pp_nsrc > c->seats ? c->pp_nsrc : c->seats; }
static int nh_of(const p2_ls_cfg_t *c) { return c->nsrc > nsrc_of(c) ? c->nsrc : nsrc_of(c); }

/* what a delay lowered from the most to the least takes, twice in a small game, and what the host keeps free */
static int sched_of(const p2_ls_cfg_t *c) { return c->pp_sched ? c->pp_sched : 80 + 16 * c->seats; }
/* pads that came before the horizon did: 32 frames of every port's */
static int late_of(const p2_ls_cfg_t *c) { return c->pp_late ? c->pp_late : 32 * c->seats; }
/* every link to a console on a port broken at once, and room for some who left their port (the oldest that ended goes) */
static int via_pairs(const p2_ls_cfg_t *c)
{
    int all = p2_ev_pairs_all(nh_of(c), nsrc_of(c)), n = c->seats * nh_of(c);
    if (n < PP_VIA_LEAST) n = PP_VIA_LEAST;
    return n < all ? n : all;
}

static size_t pp_size(const p2_ls_cfg_t *c, int host)
{
    return (host ? A8(sizeof(struct p2_ls_pp_host)) + A8(p2_es_size(nsrc_of(c))) + A8(p2_ev_size(nh_of(c), nsrc_of(c), via_pairs(c))) : 0) +
           A8(sizeof(struct p2_ls_pp)) + A8(p2_ed_size(pairs_of(c), window_of(c))) +
           A8(p2_edge_size(c->seats, nsrc_of(c), c->width, nh_of(c), late_of(c), c->pp_rows, sched_of(c)));
}

/* ---- our console's times, as its store measures them ---- */

static void sink(void *ctx, int kind, double when, double secs)
{
    struct p2_ls_pp *p = ((p2_ls_t *)ctx)->pp;
    if (kind == P2_LS_SAMPLE_WAITED) {
        int at = (p->w_at + p->w_n) % P2_PP_WAITS;
        if (p->w_n == P2_PP_WAITS) { p->w_at = (uint8_t)((p->w_at + 1) % P2_PP_WAITS); p->st.wait_over++; } else p->w_n++;
        p->wt[at] = when;
        p->ws[at] = secs;
    } else {
        int at = (p->sm_at + p->sm_n) % P2_PP_SAMPLES;
        double us = nearbyint(secs * 1e6);
        if (p->sm_n == P2_PP_SAMPLES) { p->sm_at = (uint8_t)((p->sm_at + 1) % P2_PP_SAMPLES); p->st.sample_over++; } else p->sm_n++;
        p->sm[at].ms = ms_of(when);
        p->sm[at].v = (uint32_t)kind << 30 | (us >= 1073741823.0 ? 1073741823u : us > 0 ? (uint32_t)us : 0u);
    }
}

static void pp_begin(p2_ls_t *ls, void *mem)                    /* h:6709-6726 */
{
    const p2_ls_cfg_t *c = &ls->c;
    uint8_t *m = (uint8_t *)mem;
    struct p2_ls_pp *p = (struct p2_ls_pp *)mem;
    ls->pp = p;
    m += A8(sizeof *p);
    p->v2 = c->per_player == 1;
    p->own_delay = -1;
    p->check_run = -1;
    p->wait_f = -1;
    p->ed = p2_ed_init(m, pairs_of(c), window_of(c), 1, c->width, c->up_bps);
    m += A8(p2_ed_size(pairs_of(c), window_of(c)));
    p2_edge_begin(&p->e, m, c->src, c->seats, c->delay, ls->host, c->host_src, c->width, ls->now, nsrc_of(c), nh_of(c),
                  late_of(c), c->pp_rows, sched_of(c));
    if (ls->host) {
        m += A8(p2_edge_size(c->seats, nsrc_of(c), c->width, nh_of(c), late_of(c), c->pp_rows, sched_of(c)));
        p->h = (struct p2_ls_pp_host *)(void *)m;
        m += A8(sizeof *p->h);
        p->h->es = p2_es_init(m, nsrc_of(c), ls->now);
        m += A8(p2_es_size(nsrc_of(c)));
        p->h->ev = p2_ev_init(m, nh_of(c), nsrc_of(c), via_pairs(c));
        for (int s = 0; s < P2_EDGE_SRC_MAX; s++) p->h->far_t[s] = -1e9;
        ls->far_t = p->h->far_t;
        ls->relay.at = 0;
    }
    if (p->v2) p2_eo_init(&p->own, ls->pp_path > 0 && ls->now - ls->pp_path_t <= PP_PATH_KEEP_S ? ls->pp_path : 0.0);
    for (int s = 0; s < P2_EDGE_SRC_MAX; s++) p->rtt_at[s] = P2_LS_RTT_ALL;
    F->sample = sink;
    F->sample_ctx = ls;
}

/* ---- our seat's delay ---- */

static double run_s_of(double fps)                              /* edge_run_s, h:5343 */
{
    if (!(fps > 0)) return P2_ED_FIELD_S;
    if (fps < PP_RUN_FPS_MIN) fps = PP_RUN_FPS_MIN;
    return 1.0 / (fps < 1.0 / P2_ED_FIELD_S ? fps : 1.0 / P2_ED_FIELD_S);
}

static void floor_look(p2_ls_t *ls)                             /* _edge_floor, h:7833 */
{
    struct p2_ls_pp *p = ls->pp;
    p2_edge_t *e = &p->e;
    int sched;
    p->own_t = ls->now;
    for (; p->w_n; p->w_n--) {
        p2_eo_waited(&p->own, p->wt[p->w_at], p->ws[p->w_at]);
        p->w_at = (uint8_t)((p->w_at + 1) % P2_PP_WAITS);
    }
    if (e->seat >= e->nsrc || e->own_next <= 0) return;         /* not before its first run: the host sees by its pads that it ran */
    sched = p2_edge_delay_at(e, e->decided + 1, e->seat);
    if (sched == P2_EDGE_DROP) return;
    e->floor_ = p2_eo_delay(&p->own, ls->now, e->budget_set ? e->budget : -1.0, p2_ed_full(p->ed), p2_ls_feed_rate(F),
                            p2_ls_feed_cap(F), sched);
}

/* ---- the host ---- */

static int via_linked(void *ctx, int p, int s)
{
    p2_ls_t *ls = (p2_ls_t *)ctx;
    return !ls->c.pp_linked || ls->c.pp_linked(ls->io.ctx, p, s);
}
static int via_takes(void *ctx, int p)
{
    p2_ls_t *ls = (p2_ls_t *)ctx;
    return !(ls->io.peer && (ls->io.peer(ls->io.ctx, p) & 4));
}
/* EdgeVia.way and _out, h:6391-6405, with _kept, h:5386: from the times the links still hold. */
static int via_far(void *ctx, int s, double now, double *x)
{
    p2_ls_t *ls = (p2_ls_t *)ctx;
    struct p2_ls_pp *p = ls->pp;
    double top = 0, second = 0;
    int n = 0;
    if (!(p->h->way_in >> s & 1)) return -1;
    for (unsigned k = 0; k < 64; k++) {
        uint16_t want = (uint8_t)(p->rtt_at[s] - 1u - k), at = want, ms;
        double when, v;
        if (!(p->h->way[s] >> k & 1) || !ls->c.pp_rtt(ls->io.ctx, s, &at, &ms, &when) || (uint8_t)(at - 1u) != want) continue;
        if (!(now - (double)PP_WINDOW_S <= when && when <= now)) continue;
        v = ms / 1000.0;
        if (!n || v > top) { second = top; top = v; } else if (n == 1 || v > second) second = v;
        n++;
    }
    if (!n) return 0;
    *x = (n > 2 && top > 1.5 * second + P2_ED_ODD_S ? second : top) / 2;
    return 1;
}
static p2_ev_ask_t via_ask(p2_ls_t *ls)
{
    p2_ev_ask_t a = { ls, via_linked, via_takes, via_far };
    return a;
}

static void budgets_of(p2_ls_t *ls, double *b)                  /* _edge_budgets, h:7688 */
{
    struct p2_ls_pp *p = ls->pp;
    const p2_edge_t *e = &p->e;
    p2_ev_ask_t ask = via_ask(ls);
    for (int s = 0; s < e->nsrc; s++) {
        b[s] = s == e->seat ? (e->budget_set ? e->budget : P2_ES_UNKNOWN) : e->budget_in >> s & 1 ? e->budgets[s] : P2_ES_UNKNOWN;
        if (p2_ev_raised(p->h->ev)) {
            double more = p2_ev_extra(p->h->ev, e, s, ls->now, &ask);
            if (b[s] >= 0) b[s] += more;
        }
    }
}

static void pp_start(p2_ls_t *ls)                               /* _edge_start, h:7670 */
{
    struct p2_ls_pp *p = ls->pp;
    double b[P2_EDGE_SRC_MAX];
    int16_t d[P2_EDGE_SRC_MAX], w[P2_EDGE_SRC_MAX];
    if (!p->v2 || ls->game_fixed >= 0) return;
    for (int s = 0; s < p->e.nsrc; s++) {
        const struct p2_ls_path *x = s < ls->c.seats && ls->c.hids ? p2_ls_path(ls, ls->c.hids + 8 * s, 0) : NULL;
        b[s] = x && ls->now - x->t <= PP_PATH_KEEP_S ? x->b : P2_ES_UNKNOWN;
        d[s] = s < ls->c.seats ? ls->c.delay : P2_ES_NONE;
    }
    p2_es_capped(p->h->es, b, d, run_s_of(p2_ls_feed_rate(F)), w);
    for (int s = 0; s < ls->c.seats; s++)
        if (w[s] != P2_ES_NONE && w[s] > ls->c.delay && p2_edge_start(&p->e, s, w[s])) ev(ls, P2_LS_EV_PP_SEAT, s, w[s], 0);
}

/* A seat is dropped here: its pads end, the others play on. */
static void host_measure(p2_ls_t *ls, int idle, double run_s)   /* the end of _edge_measure, h:7799 */
{
    struct p2_ls_pp *p = ls->pp;
    struct p2_ls_pp_host *h = p->h;
    p2_edge_t *e = &p->e;
    double now = ls->now;
    if (ls->game_fixed < 0 && p2_ls_delay_mode(ls) == P2_DM_ADAPTIVE) {
        double b[P2_EDGE_SRC_MAX], rate = p2_ls_feed_rate(F), up = p2_ls_up_rate(ls, rate);
        int16_t d[P2_EDGE_SRC_MAX];
        uint8_t so[P2_EDGE_SRC_MAX], dn[P2_EDGE_SRC_MAX];
        int n;
        budgets_of(ls, b);
        if (p->v2 && !e->cap_set && F->fps >= 30 && ls->c.hids)         /* a path only while the game runs */
            for (int s = 0; s < e->nsrc; s++) {
                struct p2_ls_path *x = b[s] >= 0 ? p2_ls_path(ls, ls->c.hids + 8 * s, 1) : NULL;
                if (x) { x->t = now; x->b = b[s]; }
            }
        for (int s = 0; s < e->nsrc; s++) d[s] = (int16_t)p2_edge_last_delay(e, s);
        n = p2_es_evaluate(h->es, now, b, d, run_s, idle, up > rate ? run_s_of(up) : 0.0, so, dn);
        for (int i = 0; i < n; i++) {
            int s = so[i], last = p2_edge_last_delay(e, s), need = dn[i] < last ? last - dn[i] + 1 : 1;
            int32_t f;
            if (p2_edge_sched_left(e) < need + 2 * e->nsrc + 2 * e->seats) { p->st.sched_held++; continue; }
            f = dn[i] < last ? p2_edge_lower(e, s, dn[i]) : p2_edge_schedule(e, e->horizon, s, dn[i]);
            p->st.changes++;
            ev(ls, P2_LS_EV_PP_SEAT, s, dn[i], f);
        }
    }
    for (int s = 0; s < e->nsrc; s++) {
        double heard = e->heard_in >> s & 1 ? e->heard[s] : e->t0 + P2_LS_NO_SHOW_S;
        if (s == e->seat || now - heard < P2_EDGE_LOST_S || p2_edge_gone(e, s) || p2_edge_watching(e, s)) continue;
        p2_edge_drop(e, s);
        ev(ls, P2_LS_EV_SEAT_LEFT, s, P2_LS_WHY_SEAT_SILENT, -1);
        p2_ls_seat_news(ls, s, P2_LS_NEWS_LEFT);
    }
    if (!h->ran) {                                              /* _edge_no_show, h:7082 */
        uint8_t first[P2_EDGE_SEATS_MAX], seats[P2_EDGE_SEATS_MAX];
        int nf, n = p2_edge_not_run(e, first, &nf, seats);
        uint32_t out;
        h->ran = !nf;
        out = p2_ls_relay_no_show_of(&ls->relay, now, ls->c.src, first, nf, n);
        for (int s = 0; s < e->nsrc; s++) {
            if (!(out >> s & 1)) continue;
            p2_edge_drop(e, s);
            p2_ls_seat_left(ls, s, P2_LS_WHY_SEAT_NO_SHOW, P2_LS_NEWS_NO_LOAD);
        }
    }
}

static void tell_go(p2_ls_t *ls, int s, int times)              /* the game is over for that console alone */
{
    p32(ls->tx, ls->c.sid);
    ls->tx[4] = 0;
    for (int i = 0; i < times; i++) if (ls->io.send) ls->io.send(ls->io.ctx, s, P2_D_LS_END, ls->tx, 5);
}

static void watch_far(p2_ls_t *ls, int s)                       /* _edge_watch_far, h:7734 */
{
    ls->pp->e.words &= ~((uint32_t)1 << s);
    p2_ls_watch_far(ls, s);
}

static void no_link(p2_ls_t *ls, int p, int s)                  /* _edge_no_link, h:7752 */
{
    p2_edge_t *e = &ls->pp->e;
    int8_t ports[P2_EDGE_SEATS_MAX];
    int at_p = ls->c.seats, at_s = ls->c.seats, out, stay;
    if (p2_edge_last_delay(e, p) == P2_EDGE_DROP || p2_edge_last_delay(e, s) == P2_EDGE_DROP) return;
    p2_edge_ports_at(e, 0, 0, ports);
    for (int i = ls->c.seats; i-- > 0;) { if (ports[i] == p) at_p = i; if (ports[i] == s) at_s = i; }
    out = at_s > at_p ? s : p;                                  /* the later seat of the two goes back to the room */
    stay = out == p ? s : p;
    p2_edge_drop(e, out);
    ls->relay.dead |= (uint32_t)1 << out;
    ev(ls, P2_LS_EV_NEWS, P2_LS_NEWS_NO_LINK, out, stay);
    if (sess(ls, out)) tell_go(ls, out, 3);
}

static void via_look(p2_ls_t *ls)                               /* h:7852-7857 with _edge_look, h:7715 */
{
    struct p2_ls_pp *p = ls->pp;
    p2_edge_t *e = &p->e;
    p2_ev_ask_t ask = via_ask(ls);
    uint32_t fresh[P2_EDGE_SRC_MAX], stuck[P2_EDGE_SRC_MAX], words = e->words;
    for (int s = 0; words >> s; s++) {
        if ((words >> s & 1) && p2_edge_too_far(e, s)) watch_far(ls, s);
        if (s == 31) break;
    }
    if (!e->words || !p2_ev_due(p->h->ev, ls->now)) return;
    p2_ev_look(p->h->ev, e, ls->now, &ask, fresh, stuck);
    for (int q = 0; q < P2_EDGE_SRC_MAX; q++)
        for (int s = 0; fresh[q] && s < e->nsrc; s++)
            if (fresh[q] >> s & 1) {
                p2_ev_extra(p->h->ev, e, s, ls->now, &ask);     /* the helper's log line asks it, and keeps it for a second */
                ev(ls, P2_LS_EV_PP_VIA, q, s, 0);
            }
    for (int q = 0; q < P2_EDGE_SRC_MAX; q++)
        for (int s = 0; stuck[q] && s < e->nsrc; s++) if (stuck[q] >> s & 1) no_link(ls, q, s);
}

static uint32_t pp_gone(p2_ls_t *ls)
{
    uint32_t m = 0;
    for (int s = 0; s < ls->pp->e.nsrc; s++) if (p2_edge_gone(&ls->pp->e, s)) m |= (uint32_t)1 << s;
    return m;
}

static void pp_leave(p2_ls_t *ls, int src, const uint8_t *body, size_t n)       /* _seat_leaves, h:6875 */
{
    size_t w = ls->c.width;
    int32_t x;
    if (n < 14 || body[4] != 0 || n - 5 != 9 + body[13] * w) return;
    x = p2_edge_leave(&ls->pp->e, src, (int32_t)g32(body + 5), (int32_t)g32(body + 9), body + 14, body[13]);
    if (x >= 0) ev(ls, P2_LS_EV_PP_IDLE, src, x, 0);
}

static void pp_stopping(p2_ls_t *ls)                            /* h:7031 */
{
    p2_edge_t *e = &ls->pp->e;
    uint8_t first[P2_EDGE_SEATS_MAX + 1], seats[P2_EDGE_SEATS_MAX];
    int nf;
    p2_edge_not_run(e, first, &nf, seats);
    if (p2_ls_feed_leave_gone(F, ls->now)) first[nf++] = ls->c.src;
    for (int i = 0; i < nf; i++)
        if (first[i] < e->nsrc && !p2_edge_gone(e, first[i]) && !p2_edge_watching(e, first[i])) p2_edge_drop(e, first[i]);
}

static int32_t pp_ports(p2_ls_t *ls)                            /* h:8453 with _edge_join_delays, h:7776 */
{
    struct p2_ls_pp *p = ls->pp;
    p2_edge_t *e = &p->e;
    double b[P2_EDGE_SRC_MAX];
    int16_t d[P2_EDGE_SRC_MAX], w[P2_EDGE_SRC_MAX];
    uint8_t delays[P2_EDGE_SRC_MAX];
    uint32_t fresh = 0;
    int top = -1;
    int32_t f;
    for (int i = 0; i < ls->c.seats; i++) {
        int s = ls->relay.ports[i];
        if (s >= 0 && p2_edge_watching(e, s)) fresh |= (uint32_t)1 << s;
    }
    for (int s = 0; s < e->nsrc; s++) {
        d[s] = (int16_t)p2_edge_last_delay(e, s);
        if (d[s] != P2_EDGE_DROP && d[s] > top) top = d[s];
        w[s] = P2_ES_NONE;
    }
    if (top < 0) top = ls->c.delay;
    if (fresh && p->v2 && ls->game_fixed < 0 && p2_ls_delay_mode(ls) == P2_DM_ADAPTIVE) {
        budgets_of(ls, b);
        for (int s = 0; s < e->nsrc; s++) if (fresh >> s & 1) d[s] = (int16_t)top;
        p2_es_capped(p->h->es, b, d, run_s_of(p2_ls_feed_rate(F)), w);
    }
    for (int s = 0; s < e->nsrc; s++) delays[s] = (uint8_t)(w[s] == P2_ES_NONE ? top : w[s]);
    f = p2_edge_remap(e, ls->relay.ports, ls->c.seats, delays, fresh);
    return f < 0 ? P2_LS_NONE : f;
}

static void measure(p2_ls_t *ls)                                /* _edge_measure, h:7766 */
{
    static const uint8_t leg[3] = { P2_ED_MODEM, P2_ED_LEAD, P2_ED_FIFO };      /* by P2_LS_SAMPLE_ */
    struct p2_ls_pp *p = ls->pp;
    p2_edge_t *e = &p->e;
    double now = ls->now, b = 0, run_s = run_s_of(p2_ls_feed_rate(F));
    uint32_t ms = ms_of(now);
    int idle = F->loading || (F->step_t >= 0 && now - F->step_t > 1.0);         /* no runs moving: a sample is no path */
    int no_fifo = p->v2 && p2_eo_filling(&p->own, now);         /* bundles far ahead of their run waited in no one's way */
    p2_ed_reads(p->ed, F->read2 ? 2 : 1);
    if (!p->has_ask || (int32_t)(ms - p->ask_ms) >= 0) {
        int thin = p->v2 && !p2_ed_full(p->ed);                 /* EdgeOwn has a time for a line not known yet */
        if (!p->has_ask) { p->has_ask = 1; p->ask_ms = ms; }
        do p->ask_ms += 1000; while ((int32_t)(ms - p->ask_ms) >= 0);
        p->st.asks++;
        e->budget_set = e->seat < e->nsrc &&
            p2_ed_budget(p->ed, ms, thin ? -1 : p2_edge_delay_at(e, e->horizon, e->seat), run_s, &b);
        if (e->budget_set) e->budget = b + (p->v2 ? P2_EO_MARGIN_S : 0.0);      /* here alone: the host's schedule and EdgeOwn go by it */
        if (p->v2 && p2_ed_full(p->ed) && e->budget_set && !idle) {             /* what our next game starts at */
            ls->pp_path = e->budget;
            ls->pp_path_t = now;
        }
    }
    for (; p->sm_n; p->sm_n--) {
        uint32_t v = p->sm[p->sm_at].v, k = v >> 30;
        if (!idle && !(no_fifo && k == P2_LS_SAMPLE_FIFO)) p2_ed_add(p->ed, leg[k], p->sm[p->sm_at].ms, v & 0x3FFFFFFFu);
        p->sm_at = (uint8_t)((p->sm_at + 1) % P2_PP_SAMPLES);
    }
    for (int s = 0; ls->c.pp_rtt && s < ls->c.nsrc; s++) {
        int in = s < e->nsrc, gone;
        uint16_t x;
        double when;
        if (s == ls->c.src || !sess(ls, s)) continue;
        if (in && !idle && p2_edge_watching(e, s)) continue;    /* a watcher waits for our pads alone: kept until it has a seat */
        gone = in && p2_edge_gone(e, s);                        /* nobody waits for our pads there */
        while (ls->c.pp_rtt(ls->io.ctx, s, &p->rtt_at[s], &x, &when)) {
            if (p->h) {
                int had = !gone && !idle;
                p->h->way[s] = p->h->way[s] << 1 | (uint64_t)had;
                if (had) p->h->way_in |= (uint32_t)1 << s;
            }
            if (gone || idle || now - when > (double)window_of(&ls->c)) continue;
            p->st.rtt++;
            p2_ed_add(p->ed, P2_ED_INTERNET, ms_of(when), (uint32_t)x * 1000u);
        }
    }
    if (p->v2 && now - p->own_t >= 0.05) floor_look(ls);
    if (p->h) host_measure(ls, idle, run_s);
}

/* New pads of our console, in ls->segs (their frames are the engine's: run + delay). */
static void pp_own(p2_ls_t *ls)                                 /* h:7185-7192 */
{
    struct p2_ls_pp *p = ls->pp;
    p2_ls_waits_t *w = F->wlog;
    if (w && ls->nsegs) {
        double gap = w->own_t > 0 ? ls->now - w->own_t : 0;
        w->own_over[0] += gap >= 0.04; w->own_over[1] += gap >= 0.09;
        if (gap * 1e6 > w->own_most_us) w->own_most_us = (uint32_t)(gap * 1e6);
        w->own_t = ls->now;
    }
    if (ls->nsegs && p->v2) {
        for (int i = 0; i < ls->nsegs; i++) for (int k = 0; k < ls->segs[i].count; k++) p2_eo_ran(&p->own, ls->now);
        floor_look(ls);
    }
    for (int i = 0; i < ls->nsegs; i++)
        for (int k = 0; k < ls->segs[i].count; k++) p2_edge_own(&p->e, ls->segs[i].frame + k - ls->c.delay, ls->segs[i].pad);
}

/* ---- the checks ---- */

/* A seat's to the host after the body: its console's checks the host has not acknowledged (h:7897). */
static size_t checks_tail(p2_ls_t *ls, int to, uint8_t *b)
{
    struct p2_ls_pp *p = ls->pp;
    const p2_ls_check_t *h = F->checks;
    int n = F->checks_n, cnt = 0;
    uint32_t k;
    if (p->h) {                                                 /* the host's to a seat: the next it lacks of its checks */
        if (!(p->h->check_due >> to & 1)) return 0;
        p->h->check_due &= ~((uint32_t)1 << to);
        b[0] = P2_PP_CHECKS;
        p32(b + 1, p->h->check_next[to]);
        return 5;
    }
    if (to != ls->c.host_src || !n) return 0;
    if (h[n - 1].run == p->check_run && ls->now - p->check_t < PP_CHECKS_S) return 0;
    if (!p->has_ack && n >= P2_LS_CHECKS_KEEP) {                /* the host's helper takes none */
        p->check_off = 1;
        return 0;
    }
    p->check_run = h[n - 1].run;
    p->check_t = ls->now;
    k = (uint32_t)h[0].run >> 2;
    for (int i = 0; i < n; i++) {
        uint32_t at = ((uint32_t)h[i].run >> 2) - k;
        if (at >= 255) break;
        while ((uint32_t)cnt < at) b[6 + cnt++] = 0xFF;
        b[6 + cnt++] = h[i].v;
    }
    b[0] = P2_PP_CHECKS;
    p32(b + 1, k);
    b[5] = (uint8_t)cnt;
    return 6 + (size_t)cnt;
}

static void on_checks(p2_ls_t *ls, int from, const uint8_t *tail, size_t n)     /* h:7924 */
{
    struct p2_ls_pp *p = ls->pp;
    int w = 0;
    if (n < 5 || tail[0] != P2_PP_CHECKS) return;
    if (p->h) {
        uint32_t first = g32(tail + 1), have = p->h->check_next[from];
        uint64_t cnt = n > 5 ? tail[5] : 0, end = (uint64_t)first + cnt;
        int32_t x;
        int out = p2_edge_dropped_at(&p->e, from, &x);
        if (!cnt || n < 6 + cnt) return;
        for (uint64_t i = first > have ? first : have; i < end; i++) {
            /* a dropped seat's console may have played pads from its drop frame on that nobody else did */
            uint8_t v = tail[6 + (i - first)];
            if (v != 0xFF && 4 * (int64_t)i < (int64_t)p2_ls_relay_frame_now(&ls->relay) + P2_EDGE_KEEP && (!out || 4 * (int64_t)i < x))
                p2_ls_relay_put_hash(&ls->relay, from, (int32_t)(4 * i), v);
        }
        if (end > have) p->h->check_next[from] = end > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)end;
        p->h->check_due |= (uint32_t)1 << from;
        return;
    }
    if (from != ls->c.host_src) return;
    p->has_ack = 1;
    p->ack = g32(tail + 1);
    for (int i = 0; i < F->checks_n; i++) if ((uint32_t)F->checks[i].run >> 2 >= p->ack) F->checks[w++] = F->checks[i];
    F->checks_n = (uint8_t)w;
}

/* ---- the internet ---- */

static void pp_edge(p2_ls_t *ls, int from, const uint8_t *body, size_t n)       /* _on_edge, h:8018 */
{
    struct p2_ls_pp *p = ls->pp;
    const uint8_t *tail = NULL;
    size_t tail_n = 0;
    if (n < 4 || g32(body) != ls->c.sid) return;
    if ((n > 4 && body[4] != from) || p2_edge_receive(&p->e, body + 4, n - 4, ls->now, &tail, &tail_n)) {
        p->st.dropped++;
        ev(ls, P2_LS_EV_PP_DROPPED, from, n > 4 ? body[4] : -1, (int32_t)n);
        return;
    }
    p->st.rx++;
    on_checks(ls, from, tail, tail_n);
}

static void send_to(p2_ls_t *ls, int to, size_t n, int times)
{
    p32(ls->tx, ls->c.sid);
    n += 4;
    n += checks_tail(ls, to, ls->tx + n);
    for (int i = 0; i < times; i++) if (ls->io.send) ls->io.send(ls->io.ctx, to, P2_D_LS_EDGE, ls->tx, n);
    ls->pp->st.tx++;
    ls->pp->st.tx_twice += times > 1;
}

static void pp_tick(p2_ls_t *ls)                                /* _edge_tick to its pump, h:7845 */
{
    struct p2_ls_pp *p = ls->pp;
    p2_edge_t *e = &p->e;
    int to, n, out, via, unsent = p2_ls_unsent(ls), shut = ls->save_wait || unsent >= P2_LS_UNSENT_MOST;
    int32_t f;
    int8_t ports[P2_EDGE_SEATS_MAX];
    measure(ls);
    if (p->h) via_look(ls);
    via = p->h && p2_ev_any(p->h->ev);
    /* Waiting for the host's save we send none: an older host takes our first for "it has the save" and sends no more
     * of it (6e2acb84, h:8093) */
    while (!shut && (n = p2_edge_laggard(e, ls->now, &to, ls->tx + 4)) > 0) if (sess(ls, to)) send_to(ls, to, (size_t)n, 1);
    n = shut ? 0 : p2_edge_send(e, ls->now, ls->tx + 4);
    if (F->wlog) {                                              /* figures only */
        p2_ls_waits_t *w = F->wlog;
        if (n <= 0) { if (unsent >= P2_LS_UNSENT_MOST && e->decided > e->sent_upto && w->shut_t <= 0) w->shut_t = ls->now; }
        else {
            if (e->sent_new > 1) w->joined += (uint32_t)e->sent_new - 1;
            if (w->shut_t > 0) {
                uint32_t us = (uint32_t)((ls->now - w->shut_t) * 1e6 + 0.5);
                w->shut_n++; w->shut_sum_us += us; w->shut_t = 0;
                if (us > w->shut_most_us) w->shut_most_us = us;
            }
        }
    }
    if (n > 0 || (via && unsent < P2_LS_UNSENT_MOST)) {
        int times = n > 0 && e->sent_new > 1 && !unsent ? 2 : 1, other = 0;    /* new pads that share a datagram share its loss */
        for (int s = 0; s < ls->c.nsrc; s++) {
            p2_edge_pass_t pass[P2_EDGE_SRC_MAX];
            int np;
            if (s == ls->c.src || !(p->h ? ls->recv >> s & 1 : 1) || !sess(ls, s)) continue;
            np = via ? p2_ev_passed(p->h->ev, e, s, ls->now, n <= 0, pass) : 0;
            if (np) {
                send_to(ls, s, (size_t)p2_edge_send_via(e, ls->now, pass, np, ls->tx + 4), times);
                p->st.via_tx++;
                other = 1;
            } else if (n > 0) {
                if (other) n = p2_edge_send_via(e, ls->now, NULL, 0, ls->tx + 4);      /* the common one again */
                other = 0;
                send_to(ls, s, (size_t)n, times);
            }
        }
    }
    out = F->run < 0 && p2_edge_gone(e, e->seat);               /* given up on: its game never joins in the middle */
    while ((f = p2_edge_release(e, p->row)) >= 0) {
        p->st.released++;
        if (!out) p2_ls_store_add(ls, f, p->row);
    }
    if (p->h) ls->relay.at = e->next_rel;
    if (e->seat < e->nsrc) {
        int d = p2_edge_last_delay(e, e->seat);
        if (d != P2_EDGE_DROP) {
            if (e->floor_ > d) d = e->floor_;
            if (d != p->own_delay) {
                ev(ls, P2_LS_EV_PP_DELAY, p->own_delay, d, e->decided);
                p->own_delay = (int16_t)d;
            }
        }
    }
    if (p->h) return;                                           /* it gave the ports (relay.ports) */
    p2_edge_ports_at(e, 0, 0, ports);
    if (memcmp(ports, ls->ports, ls->c.seats)) {
        memcpy(ls->ports, ports, ls->c.seats);
        ev(ls, P2_LS_EV_PORTS, e->next_rel, 0, 0);
    }
}

static void pp_watch(p2_ls_t *ls)                               /* _edge_watch, h:7975 */
{
    struct p2_ls_pp *p = ls->pp;
    uint8_t srcs[P2_EDGE_SRC_MAX];
    int n;
    int32_t f = p2_edge_waiting(&p->e, srcs, &n);
    if (p->wait_f != f) {
        p->wait_f = f;
        p->wait_t = ls->now;
        p->wait_said = P2_LS_NO_T;
        return;
    }
    if (p->e.cap_set && f >= p->e.cap) return;                  /* the stop frame: no frame past it is meant to come */
    if (ls->now - p->wait_t >= PP_STALL_S && (p->wait_said < 0 || ls->now - p->wait_said >= PP_REPORT_S)) {
        uint32_t mask = 0;
        for (int i = 0; i < n; i++) mask |= 1u << srcs[i];
        p->wait_said = ls->now;
        p->st.stalled++;
        ev(ls, P2_LS_EV_PP_STALL, f, n < 0 ? -1 : 0, (int32_t)mask);
    }
}

/* ---- the end ---- */

static int pp_behind(p2_ls_t *ls, int s, int32_t *run)          /* h:8704: a run comes only with its checks */
{
    uint32_t n = ls->pp->h->check_next[s];
    if (!n) return 0;
    *run = (int32_t)(4 * n - 4);
    return 1;
}

static int pp_over(p2_ls_t *ls)                                 /* h:8708; a depth of ours: p2_ls_edge.h */
{
    if (p2_edge_ended(&ls->pp->e)) return P2_LS_WHY_PP_DEPTH;
    if (ls->store_full && !ls->host) return P2_LS_WHY_PP_DEPTH;     /* a frame our console needs found no room: it would wait for good */
    if (!ls->stop.on && F->run >= 0 && p2_edge_gone(&ls->pp->e, ls->pp->e.seat)) return P2_LS_WHY_CUT_OFF;     /* the host dropped us (h:9005) */
    return p2_edge_cut_off(&ls->pp->e, ls->now) ? P2_LS_WHY_CUT_OFF : 0;
}

static size_t pp_last_words(p2_ls_t *ls, uint8_t *out, size_t cap)              /* _last_words, h:6865 */
{
    p2_edge_t *e = &ls->pp->e;
    uint8_t has[255], *pads = out + 9;
    int32_t first, last;
    int n = 0;
    if (ls->host || e->seat >= e->nsrc || p2_edge_watching(e, e->seat) || p2_edge_gone(e, e->seat)) return 0;
    if (cap < 9 + (size_t)P2_EDGE_BODY) return 0;
    last = p2_edge_last_words(e, &first, pads, has, &n);
    for (int i = 0; i < n; i++) if (!has[i]) return 0;
    p32(out, (uint32_t)last);
    p32(out + 4, (uint32_t)first);
    out[8] = (uint8_t)n;
    return 9 + (size_t)n * ls->c.width;
}

static int32_t pp_hold(p2_ls_t *ls, int32_t frame)
{
    p2_edge_hold(&ls->pp->e, frame == P2_LS_NONE ? ls->pp->e.horizon : frame);
    return ls->pp->e.horizon;
}

static void pp_fig(const p2_ls_t *ls, int s, int *n, int *ask_ms)
{
    const p2_edge_t *e = &ls->pp->e;
    double b;
    int d;
    if (s >= e->nsrc) return;
    d = p2_edge_last_delay(e, s);
    if (d != P2_EDGE_DROP) *n = d;
    b = s == e->seat ? (e->budget_set ? e->budget : -1.0) : e->budget_in >> s & 1 ? e->budgets[s] : -1.0;
    if (b >= 0) *ask_ms = b > 30 ? 30000 : (int)(b * 1000 + 0.5);
}

const p2_ls_pp_ops_t p2_ls_pp_ops = { pp_size, pp_begin, pp_own, pp_edge, pp_tick, pp_watch, pp_behind, pp_over, pp_last_words, pp_hold,
                                      pp_start, pp_gone, pp_leave, pp_stopping, pp_ports, pp_fig };
