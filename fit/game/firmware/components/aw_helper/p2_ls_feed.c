/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: our console's side of a lockstep game (see p2_ls_feed.h). The rules are the helper's
 * LsFeed (sbhelper.py at 369c47ca, h:4647-5223), in its order of operations: the same doubles give the same
 * answers. Build without contraction of a*b+c (-ffp-contract=off). */
#include <math.h>
#include <string.h>
#include "p2_ls_feed.h"

#define LS_BURST 12             /* h:356 */
#define LS_BURST_MAX 24         /* h:357 */
#define LS_FIFO 16              /* h:358 */
#define LS_FIFO_WIN_S (1.5 / 60)        /* h:359 */
#define LS_FIFO_WIN2_S (1.35 / 60)      /* h:360 */
#define LS_FIELD_S (1 / 60.0)   /* h:355 */
#define LS_LOAD_S 0.1           /* h:361 */
#define LS_LOAD_FPS 20.0        /* h:362 */
#define LS_PROBE_S 2.0          /* h:354 */
#define LS_RATE_S 0.5           /* h:346 */
#define LS_RATE_TRIES 8         /* h:347 */
#define LS_RATE_SLOW_S 5.0      /* h:348 */
#define LS_FAST_RTT 0.3         /* h:351 */
#define LS_SLOW_RTT 0.6         /* h:352 */
#define LS_NAK_S 0.4            /* h:379 */
#define LS_NAK_RTTS 2.5         /* h:380 */
#define LS_LOOP_S 10.0          /* h:418 */
#define LS_LOWER_S 5.0          /* h:419 */
#define LS_RTT_STALE_S 10.0     /* h:436 */
#define LS_SPIKE_X 1.5          /* h:437 */
#define LS_SPIKE_S 1.0          /* h:438 */
#define LS_LOOP_Q 0.95          /* h:441 */
#define LS_SLOW_SAMPLES 3       /* h:455 */
#define LS_FAST_SAMPLES 5       /* h:456 */
#define LS_SAID_OVER 3          /* h:337 */
#define LS_RATE_SNAP 0.08       /* h:394 */
#define LS_RESEND_S 0.05        /* h:378 */
#define LS_PLACE_S 2.0          /* h:336 */
#define LS_LEAVE_HOLD_S 8.0     /* h:341 */
#define LS_LEAVE_GONE_S 2.0     /* h:342 */
#define LS_DIGEST_EVERY 600     /* h:477 */

static size_t up8(size_t n) { return (n + 7) & ~(size_t)7; }

size_t p2_ls_feed_size_as(int seats, int width, uint32_t rows, int flags)
{
    size_t cap = rows ? rows : P2_LS_FEED_ROWS;
    int local = flags & P2_LS_FEED_LOCAL;
    return (flags & P2_LS_FEED_NO_LOOPS ? 0 : 8 * (P2_LS_PAD_TIMES + P2_LS_LOOP_RUNS)) + 4 * (P2_LS_HELD_MAX + (local ? P2_LS_KEEP : 0)) +
           up8(cap * (size_t)(seats * width)) + 2 * up8((cap + 7) / 8) + up8(P2_LS_HELD_MAX) +
           (local ? up8((size_t)P2_LS_KEEP * (size_t)width) : 0);
}

size_t p2_ls_feed_size(int seats, int width, uint32_t rows) { return p2_ls_feed_size_as(seats, width, rows, P2_LS_FEED_LOCAL); }
size_t p2_ls_feed_size_plain(int seats, int width, uint32_t rows) { return p2_ls_feed_size_as(seats, width, rows, 0); }

void p2_ls_feed_init_as(p2_ls_feed_t *f, void *mem, int seat, int seats, int32_t delay, int width, uint32_t rows,
                        double now, int flags)
{
    uint8_t *m = (uint8_t *)mem;
    size_t bits;
    int local = flags & P2_LS_FEED_LOCAL, loops = !(flags & P2_LS_FEED_NO_LOOPS);
    memset(f, 0, sizeof *f);
    f->seat = (uint8_t)seat;
    f->place = (uint8_t)(seat < seats ? seat : P2_LS_PLACE_NONE);
    f->place_sent = -1;
    f->seats = (uint8_t)seats;
    f->width = (uint8_t)width;
    f->row = (uint8_t)(seats * width);
    f->delay = delay;
    f->cap = f->cap0 = rows ? rows : P2_LS_FEED_ROWS;
    bits = up8((f->cap + 7) / 8);
    f->pad_t = loops ? (double *)(void *)m : NULL;
    if (loops) m += 8 * P2_LS_PAD_TIMES;
    f->loops = loops ? (double *)(void *)m : NULL;
    if (loops) m += 8 * P2_LS_LOOP_RUNS;
    f->held_run = (int32_t *)(void *)m; m += 4 * P2_LS_HELD_MAX;
    f->exact_run = local ? (int32_t *)(void *)m : NULL;
    if (local) m += 4 * P2_LS_KEEP;
    f->rows = m; m += up8(f->cap * f->row);
    f->has = m; m += bits;
    f->lead_seen = m; m += bits;
    f->held_n = m; m += up8(P2_LS_HELD_MAX);
    f->exact_pad = local ? m : NULL;
    if (loops) P2_LS_NOTE("feed.pad_t", 8, P2_LS_PAD_TIMES);
    if (loops) P2_LS_NOTE("feed.loops", 8, P2_LS_LOOP_RUNS);
    P2_LS_NOTE("feed.held_run", 4, P2_LS_HELD_MAX);
    if (local) P2_LS_NOTE("feed.exact_run", 4, P2_LS_KEEP);
    P2_LS_NOTE("feed.rows", f->row, f->cap);
    P2_LS_NOTE("feed.has", 1, bits);
    P2_LS_NOTE("feed.lead_seen", 1, bits);
    P2_LS_NOTE("feed.held_n", 1, up8(P2_LS_HELD_MAX));
    if (local) P2_LS_NOTE("feed.exact_pad", (size_t)width, P2_LS_KEEP);
    memset(f->has, 0, bits);
    memset(f->lead_seen, 0, bits);
    for (int i = 0; local && i < P2_LS_KEEP; i++) f->exact_run[i] = P2_LS_NONE;
    for (int i = 0; i < P2_LS_SENT_RING; i++) f->sent_fr[i] = f->ready_fr[i] = P2_LS_NONE;
    p2_ls_upp_init(&f->parser, width);
    /* every packet must earn room for the largest bundle, or a bundle where every pad changed is never sent */
    f->burst = 4 + (seats > 8) + seats * width;
    if (f->burst < LS_BURST) f->burst = LS_BURST;
    f->burst_max = f->burst > LS_BURST_MAX ? f->burst : LS_BURST_MAX;
    f->step_t = f->probe_t = f->gap_t = f->leave_t = f->lead_t = f->load_t = f->rate_t = f->run_t = P2_LS_NO_T;
    f->rtt = f->loop = f->rate_seen = f->ask = P2_LS_NO_T;
    f->run = -1;
    f->pad_lo = 0;
    f->pad_hi = -1;
    f->last_rx = now;
    f->p1_start = f->waiting = f->held_from = f->ended = P2_LS_NONE;
    f->queue = P2_LS_QUEUE;
    f->lead_f = -1;
    f->fps_mark_t = now;
    f->measured = 60.0;
    p2_ls_sha1_init(&f->digest);
}

void p2_ls_feed_init(p2_ls_feed_t *f, void *mem, int seat, int seats, int32_t delay, int width, uint32_t rows,
                     double now)
{
    p2_ls_feed_init_as(f, mem, seat, seats, delay, width, rows, now, P2_LS_FEED_LOCAL);
}

void p2_ls_feed_init_plain(p2_ls_feed_t *f, void *mem, int seat, int seats, int32_t delay, int width, uint32_t rows,
                           double now)
{
    p2_ls_feed_init_as(f, mem, seat, seats, delay, width, rows, now, 0);
}

/* ---- small stores ---- */

static int bit_get(const uint8_t *b, uint32_t i) { return b[i >> 3] >> (i & 7) & 1; }
static void bit_set(uint8_t *b, uint32_t i, int v) { if (v) b[i >> 3] |= (uint8_t)(1u << (i & 7)); else b[i >> 3] &= (uint8_t)~(1u << (i & 7)); }

/* Where a frame's row is: the store's own rows hold frames low .. low + cap0 - 1 by frame % cap0, the piece lent the
 * cap1 after them by frame % cap1 (a row moves over as low passes, one a frame). 0: outside both. */
typedef struct { uint8_t *row, *has, *seen; uint32_t i; } slot_t;

static int slot_of(const p2_ls_feed_t *f, int32_t frame, slot_t *s)
{
    uint32_t d = (uint32_t)(frame - f->low);
    if (frame < f->low || d >= f->cap) return 0;
    if (d < f->cap0) {
        s->i = (uint32_t)frame % f->cap0;
        s->row = f->rows + (size_t)s->i * f->row;
        s->has = f->has;
        s->seen = f->lead_seen;
    } else {
        s->i = (uint32_t)frame % f->cap1;
        s->row = f->rows1 + (size_t)s->i * f->row;
        s->has = f->has1;
        s->seen = f->seen1;
    }
    return 1;
}

const uint8_t *p2_ls_feed_row(const p2_ls_feed_t *f, int32_t frame)
{
    slot_t s;
    return slot_of(f, frame, &s) && bit_get(s.has, s.i) ? s.row : NULL;
}


size_t p2_ls_feed_more_size(const p2_ls_feed_t *f, uint32_t rows)
{
    return up8((size_t)rows * f->row) + 2 * up8(((size_t)rows + 7) / 8);
}

uint32_t p2_ls_feed_more_rows(const p2_ls_feed_t *f, size_t bytes)
{
    uint32_t rows = (uint32_t)(bytes * 8 / ((size_t)f->row * 8 + 2));
    while (rows && p2_ls_feed_more_size(f, rows) > bytes) rows--;
    return rows;
}

void *p2_ls_feed_piece(const p2_ls_feed_t *f) { return f->rows1; }

void *p2_ls_feed_more(p2_ls_feed_t *f, void *mem, uint32_t rows)
{
    uint8_t *m = (uint8_t *)mem, *nrows = m, *nhas, *nseen;
    void *old = f->rows1;
    size_t bits = up8(((size_t)rows + 7) / 8);
    if (!mem || rows <= f->cap1) return mem;
    nhas = nrows + up8((size_t)rows * f->row);
    nseen = nhas + bits;
    memset(nhas, 0, 2 * bits);
    for (uint32_t k = 0; k < f->cap1; k++) {            /* the rows of the piece before, each at its place here */
        int32_t frame = f->low + (int32_t)f->cap0 + (int32_t)k;
        uint32_t i = (uint32_t)frame % f->cap1, j = (uint32_t)frame % rows;
        if (!bit_get(f->has1, i)) continue;
        memcpy(nrows + (size_t)j * f->row, f->rows1 + (size_t)i * f->row, f->row);
        bit_set(nhas, j, 1);
        bit_set(nseen, j, bit_get(f->seen1, i));
    }
    f->rows1 = nrows;
    f->has1 = nhas;
    f->seen1 = nseen;
    f->cap1 = rows;
    f->cap = f->cap0 + rows;
    return old;
}

int p2_ls_feed_piece_empty(const p2_ls_feed_t *f)
{
    for (size_t k = 0; k < (f->cap1 + 7) / 8; k++) if (f->has1[k]) return 0;
    return 1;
}

void *p2_ls_feed_less(p2_ls_feed_t *f)
{
    void *old = f->rows1;
    if (!old || !p2_ls_feed_piece_empty(f)) return NULL;
    f->rows1 = f->has1 = f->seen1 = NULL;
    f->cap1 = 0;
    f->cap = f->cap0;
    return old;
}

static double sent_get(const p2_ls_feed_t *f, int32_t fr)       /* P2_LS_NO_T: not kept */
{
    unsigned i = (uint32_t)fr % P2_LS_SENT_RING;
    return f->sent_fr[i] == fr && f->sent_has_t[i] ? f->sent_t[i] : P2_LS_NO_T;
}

static int resent_get(const p2_ls_feed_t *f, int32_t fr)
{
    unsigned i = (uint32_t)fr % P2_LS_SENT_RING;
    return f->sent_fr[i] == fr && f->sent_again[i];
}

#ifdef P2_LS_TEST
uint32_t p2_ls_feed_limit;      /* the tests' count: a pad's time asked for that the helper would still have */
uint32_t p2_ls_feed_ready_lost; /* ... a frame ready to go that another, P2_LS_SENT_RING off, took the place of */
#endif

static double pad_get(const p2_ls_feed_t *f, int32_t pf)
{
    if (!f->pad_t) {            /* a Per player game's store times no loop: its bundles come with no pad frame */
#ifdef P2_LS_TEST
        p2_ls_feed_limit++;
#endif
        return P2_LS_NO_T;
    }
#ifdef P2_LS_TEST
    if (pf < f->pad_lo && pf > f->pad_hi - P2_LS_KEEP && f->pad_hi - f->pad_lo + 1 == P2_LS_PAD_TIMES) p2_ls_feed_limit++;
#endif
    return pf >= f->pad_lo && pf <= f->pad_hi ? f->pad_t[(uint32_t)pf % P2_LS_PAD_TIMES] : P2_LS_NO_T;
}

static void pad_in(p2_ls_feed_t *f, int32_t pf, double now)     /* h:4940; pad frames come in order */
{
    if (!f->pad_t) return;
    if (f->pad_hi < f->pad_lo) f->pad_lo = pf;
    else if (pf <= f->pad_hi) return;
    f->pad_t[(uint32_t)pf % P2_LS_PAD_TIMES] = now;
    f->pad_hi = pf;
    if (f->pad_lo < pf - P2_LS_PAD_TIMES + 1) f->pad_lo = pf - P2_LS_PAD_TIMES + 1;
}

static void exact_set(p2_ls_feed_t *f, int32_t run, const uint8_t *pad)        /* setdefault */
{
    unsigned i = (uint32_t)run % P2_LS_KEEP;
    if (!f->exact_run) return;  /* no stretch is ever told here (p2_ls_feed_local) */
    if (f->exact_run[i] == run) return;
    f->exact_run[i] = run;
    memcpy(f->exact_pad + i * f->width, pad, f->width);
}

const uint8_t *p2_ls_feed_exact(const p2_ls_feed_t *f, int32_t run)
{
    unsigned i = (uint32_t)run % P2_LS_KEEP;
    return f->exact_run && f->exact_run[i] == run ? f->exact_pad + i * f->width : NULL;
}

static int mod(int32_t a, int m) { int x = (int)(a % m); return x < 0 ? x + m : x; }

/* ---- the step rate ---- */

double p2_ls_feed_cap(const p2_ls_feed_t *f)
{
    return f->use_said && f->over < LS_SAID_OVER ? f->said : 0.0;
}

double p2_ls_feed_rate(const p2_ls_feed_t *f)
{
    if (f->rated || f->ask >= 0) {
        double cap = p2_ls_feed_cap(f);
        if (cap == 0.0) cap = 60.0;
        return f->measured < cap ? f->measured : cap;
    }
    return f->measured;
}

static void rate_in(p2_ls_feed_t *f)            /* h:4900 */
{
    double c, seen = f->rate_seen;
    int ok, agree;
    if (f->over < LS_SAID_OVER) f->over = f->said != 0.0 && f->fps > f->said * (1 + LS_RATE_SNAP) ? f->over + 1 : 0;
    c = p2_ls_step_rate(f->fps);
    if (f->rate_slow && c > f->measured) c = p2_ls_rate_up(f->fps);
    ok = c > f->measured || !f->rate_slow;
    f->rate_slow = 0;
    agree = seen >= 0 && (p2_ls_rate_near(c, seen) ||
                          ((c < seen ? c : seen) > f->measured && !p2_ls_rate_near(seen, f->measured)));
    if (ok && agree) f->rated = 1;
    if (ok && agree && !p2_ls_rate_near(c, f->measured)) f->measured = c;
    f->rate_seen = ok ? c : P2_LS_NO_T;
}

/* ---- what its packets measure ---- */

static void sample(const p2_ls_feed_t *f, int kind, double when, double secs)
{
    if (f->sample) f->sample(f->sample_ctx, kind, when, secs);
}

static void lead_sample(p2_ls_feed_t *f, int32_t r, int lead, double now)       /* h:4919 */
{
    int lo = lead & P2_LS_LEAD_NONE;
    int32_t fr = r + lo - 1;
    double sent = sent_get(f, fr);
    if (!(1 <= lo && lo < P2_LS_LEAD_NONE) || sent < 0 || f->loading || resent_get(f, fr) ||
        (f->load_t >= 0 && sent <= f->load_t) || (f->gap_t >= 0 && sent <= f->gap_t))
        return;
    if (fr <= f->lead_f) return;
    f->lead_f = fr;
    if (now > sent) sample(f, P2_LS_SAMPLE_LEAD, now, now - sent);
}

static void lead_in(p2_ls_feed_t *f, int32_t run, int lead, double now, int current)   /* h:4974 */
{
    int leave = (lead & P2_LS_LEAD_LEAVE) != 0, h = lead & P2_LS_LEAD_NONE, win;
    f->v3 = 1;
    f->every = (lead & P2_LS_LEAD_EVERY) != 0;
    f->can_reset = (lead & P2_LS_LEAD_RESET) != 0;
    if (leave) f->hook_left = 1;
    if (leave && !f->leaving) {
        f->leaving = 1;
        f->leave_t = now;
    }
    if (current) f->leave_down = (uint8_t)leave;
    if (leave) f->leave_hook = 1;
    f->lead_t = now;
    if (f->leave_back) {
        f->leave_back = 0;
        if (!f->leave_again) {
            f->leave_again = 1;
            f->leave_t = now;
        }
    }
    if (h == P2_LS_LEAD_NONE) return;
    if (f->held_from == P2_LS_NONE) f->held_from = run;
    /* one entry a run, its fewest: the runs only grow, and only the fewest over a span of runs is ever asked */
    if (f->held_count && f->held_run[(f->held_head + f->held_count - 1) % P2_LS_HELD_MAX] == run) {
        unsigned i = (unsigned)(f->held_head + f->held_count - 1) % P2_LS_HELD_MAX;
        if (h < f->held_n[i]) f->held_n[i] = (uint8_t)h;
    } else {
        if (f->held_count == P2_LS_HELD_MAX) {
            f->held_head = (uint16_t)((f->held_head + 1) % P2_LS_HELD_MAX);
            f->held_count--;
        }
        f->held_run[(f->held_head + f->held_count) % P2_LS_HELD_MAX] = run;
        f->held_n[(f->held_head + f->held_count) % P2_LS_HELD_MAX] = (uint8_t)h;
        f->held_count++;
    }
    win = p2_ls_runs(LS_LOWER_S, p2_ls_feed_rate(f));
    while (f->held_count && f->held_run[f->held_head] < run - win) {
        f->held_head = (uint16_t)((f->held_head + 1) % P2_LS_HELD_MAX);
        f->held_count--;
    }
}

static double nak_after(const p2_ls_feed_t *f)
{
    double x = LS_NAK_RTTS * f->rtt;
    return f->rtt > 0 ? (LS_NAK_S > x ? LS_NAK_S : x) : LS_NAK_S;
}

/* The loop: LS_LOOP_Q of the last LS_LOOP_S of bundles' times, as the helper's sorted list gives it (h:5094). */
static double loop_quantile(const p2_ls_feed_t *f)
{
    double top[P2_LS_LOOP_RUNS / 20 + 2];
    int n = p2_ls_runs(LS_LOOP_S, p2_ls_feed_rate(f)), k, t, have = 0;
    if (n > f->loops_n) n = f->loops_n;
    top[0] = 0.0;
    k = (int)(LS_LOOP_Q * n);
    if (k > n - 1) k = n - 1;
    t = n - k;                  /* the answer is the t-th largest: keep the t largest, smallest first */
    for (int i = f->loops_n - n; i < f->loops_n; i++) {
        double x = f->loops[(f->loops_head + i) % P2_LS_LOOP_RUNS];
        int j;
        if (have == t && x <= top[0]) continue;
        if (have < t) j = have++;
        else {
            for (j = 0; j + 1 < t; j++) top[j] = top[j + 1];
            j = t - 1;
        }
        while (j > 0 && top[j - 1] > x) {
            top[j] = top[j - 1];
            j--;
        }
        top[j] = x;
    }
    return top[0];
}

void p2_ls_waits_new(p2_ls_waits_t *w)
{
    uint32_t game = w->game + 1;
    memset(w, 0, sizeof *w);
    w->game = game;
}

static void wait_turn(p2_ls_waits_t *w, int32_t run, double now)        /* its wait bit has changed */
{
    uint32_t us;
    unsigned at;
    w->on ^= 1;
    w->since = 1;
    if (w->on) {
        w->run = run;
        w->t = now;
        return;
    }
    us = now > w->t ? (uint32_t)((now - w->t) * 1e6 + 0.5) : 0;
    if (w->run < P2_LS_WAITS_EARLY) {
        w->early++;
        if (us > w->early_us) w->early_us = us;
        return;
    }
    w->waits++;
    w->over[0] += us > 2000;
    w->over[1] += us > 8000;
    w->over[2] += us > 16700;
    w->sum_us += us;
    if (us > w->most_us) w->most_us = us;
    at = (w->last_at + w->last_n) % P2_LS_WAITS_KEEP;
    if (w->last_n == P2_LS_WAITS_KEEP) w->last_at = (uint8_t)((w->last_at + 1) % P2_LS_WAITS_KEEP); else w->last_n++;
    w->last[at].run = w->run;
    w->last[at].us = us;
}

/* How late the run lies that lies latest of the four, against runs that take `step` each. */
static double latest(const p2_ls_run_t *q, int32_t from, double t0, double step)
{
    double most = -1e9;
    for (int i = 0; i < 4; i++) {
        double x = q[i].t - t0 - step * (q[i].run - from);
        if (q[i].t > 0 && x > most) most = x;
    }
    return most;
}

/* A new run came. A wait of a few ms makes one packet late and the next ones catch up; a picture is lost when the console
 * stays behind. So the four runs before the waits are held against the last four of the 8 after them. The latest of each
 * four: any packet may leave the plug up to 11 ms early (the one of the run that waits does, with the wait's word), none
 * leaves late. */
static void wait_step(p2_ls_waits_t *w, int32_t was, double then, int32_t run, double now)
{
    if (w->since) {
        if (!w->open) {
            w->open = 1;
            memcpy(w->base, w->last4, sizeof w->base);
        }
        w->since = w->on;
        w->clean = run;
        w->clean_t = now;
    }
    w->last4[was & 3].run = was;                                /* the runs before this one: the one that waited is not in `base` */
    w->last4[was & 3].t = then;
    if (w->open && run - w->clean >= P2_LS_WAITS_CLEAN) {
        int per = (int)((now - w->clean_t) * 60.0 / (run - w->clean) + 0.5), more;      /* the game's own fields a run */
        double step = (per < 1 ? 1 : per) / P2_LS_FIELDS;
        w->open = 0;
        more = (int)((latest(w->last4, run, now, step) - latest(w->base, run, now, step)) * P2_LS_FIELDS + 0.5);
        if (w->clean > P2_LS_WAITS_EARLY && more > 0) w->lost += (uint32_t)more;
    }
}

int p2_ls_waits_held(const p2_ls_waits_t *w, int pct)
{
    uint64_t all = 0, n = 0;
    int i;
    for (i = 0; i < P2_LS_WAITS_HELD; i++) all += w->held[i];
    for (i = 0; i < P2_LS_WAITS_HELD - 1; i++) {
        n += w->held[i];
        if (n && n * 100 >= all * (unsigned)pct) return i;
    }
    return all ? i : 0;
}

static void waited(p2_ls_feed_t *f, double now)         /* h:5055 */
{
    double sent = sent_get(f, f->waiting);
    if (f->has_loc && f->loc_x <= f->waiting && f->waiting < f->loc_lim) {
        f->waiting = P2_LS_NONE;
        return;
    }
    if (sent >= 0 && f->load_t >= 0 && sent <= f->load_t) {
        f->waiting = P2_LS_NONE;
        return;
    }
    sample(f, P2_LS_SAMPLE_WAITED, now, now - f->wait_t);
    if (sent >= 0) {
        double x = now - sent, ask;
        int spike = 0, rare;
        sample(f, P2_LS_SAMPLE_MODEM, now, x);
        if (f->rtt >= 0 && x > LS_SPIKE_X * f->rtt) {
            double first = !f->spike_on || now - f->spike1 > LS_SPIKE_S ? now : f->spike0;
            f->spike_on = 1;
            f->spike0 = first;
            f->spike1 = now;
            spike = now - first < LS_SPIKE_S;
        } else {
            f->spike_on = 0;
        }
        if (spike) {
            /* not the line: the round trip stays */
        } else if (f->rtt >= 0 && now - f->rtt_t >= LS_RTT_STALE_S) {
            f->rtt = 0.8 * (f->rtt < x ? f->rtt : x) + 0.2 * x;
        } else {
            f->rtt = f->rtt < 0 ? x : 0.8 * f->rtt + 0.2 * x;
        }
        f->rtt_t = now;
        if (f->rtt <= LS_FAST_RTT) f->fast = 1;
        if (f->loops_n) f->loop = loop_quantile(f) + f->rtt;
        rare = f->v2 && !f->every;
        ask = f->loop > 0 ? f->loop : 0.0;
        if (!(ask >= f->rtt)) ask = f->rtt;
        f->need = (int)ceil(ask * (f->fps > 1.0 ? f->fps : 1.0)) + p2_ls_margin(f->fps) + (P2_LS_UPK - 1) * rare;
        /* the first seconds' runs/s has the wait in it, and a hook about to send every run is late once (h:5182-5184) */
        f->ask = f->fps > 0 ? ask + (double)((P2_LS_UPK - 1) * (rare && !(f->fast && !f->slow_line))) /
                 (f->fps > 15.0 ? f->fps : 15.0) : P2_LS_NO_T;
        f->waits++;
        f->wait_run = f->waiting;
        f->slow_n = x > LS_SLOW_RTT ? f->slow_n + 1 : 0;
        f->fast_n = x <= LS_FAST_RTT ? f->fast_n + 1 : 0;
        if (f->every && !f->slow_line && f->slow_n >= LS_SLOW_SAMPLES) f->slow_line = 1;
        else if (f->slow_line && f->fast_n >= LS_FAST_SAMPLES) f->slow_line = 0;
    }
    f->waiting = P2_LS_NONE;
}

int p2_ls_feed_leave_gone(const p2_ls_feed_t *f, double now)
{
    return f->leave_hook && f->width != P2_LS_TRANSPORT && now - f->last_rx >= LS_LEAVE_GONE_S;
}

int p2_ls_feed_leave_may_hold(const p2_ls_feed_t *f, double now)
{
    return f->leave_down && f->leave_t >= 0 && now - f->leave_t < LS_LEAVE_HOLD_S;
}

int p2_ls_feed_leave_held(const p2_ls_feed_t *f, double now)
{
    return p2_ls_feed_leave_may_hold(f, now) && !p2_ls_feed_leave_gone(f, now);
}

/* ---- its packets in ---- */

typedef struct {
    p2_ls_feed_t *f;
    double now;
    int v2;                     /* the parser's v2 once the whole of this data is read (h:4797 sees it so) */
    p2_ls_pad_fn fn;
    void *ctx;
} in_t;

static void one_up(void *vctx, const p2_ls_up_t *up)   /* h:4783-4897 */
{
    in_t *c = (in_t *)vctx;
    p2_ls_feed_t *f = c->f;
    double now = c->now;
    int info = up->info, lead = up->lead, w = f->width, stall = (info & P2_LS_STALL) != 0, valid = (info & P2_LS_VALID) != 0;
    uint8_t pad[P2_LS_W_MAX];
    int32_t r;
    memcpy(pad, up->pad, (size_t)w);
    f->packets++;
    f->stalled = (uint8_t)stall;
    if ((info & P2_LS_CAP_TURN) && !valid) f->turns = 1;
    if ((info & P2_LS_CAP_PLACE) && !valid) f->places = 1;
    if ((info & P2_LS_CAP_PARTS) && !valid) f->parts = 1;
    if ((info & P2_LS_CAP_READ2) && !valid) f->read2 = 1;
    if ((info & P2_LS_CAP_PROBE) && !valid) f->probe = 1;
    if (c->v2 && !f->v2) {
        f->v2 = 1;
        f->queue = P2_LS_QUEUE2;
    }
    if (!f->v2) {
        f->credit += f->burst;
        if (f->credit > f->burst_max) f->credit = f->burst_max;
    }
    if (f->run < 0) r = up->run8;
    else {
        int32_t base = f->run + 1;
        r = (base & ~0xFF) | up->run8;
        if (r < base - 128) r += 256;
        else if (r > base + 127) r -= 256;
    }
    if (f->wlog && f->wlog->on != stall) wait_turn(f->wlog, r, now);
    if ((info & P2_LS_CAP_ENDED) && !valid && !up->has_hist && f->has_loc && r >= f->loc_x) {
        f->ended = r;
        if (f->has_maybe && f->maybe_run >= r) f->has_maybe = 0;
    }
    if (up->has_hist) {
        /* a run it played alone, or its last runs again from a wait: bundles up to r are no use to it */
        for (int k = 0; k < 3; k++)
            if (f->has_loc && r - k >= f->loc_x) exact_set(f, r - k, k ? up->hist[k - 1] : up->pad);
        if (f->sent < r + 1) f->sent = r + 1;
        if (r < f->run) return;
    }
    if (r > f->run && f->run >= 0 && !stall) {
        double gap = f->step_t >= 0 ? now - f->step_t : 0.0;
        int k = f->v2 && !f->every ? P2_LS_UPK : 1;
        if (gap > (f->fps != 0.0 ? 2.0 * k / (f->fps > LS_LOAD_FPS ? f->fps : LS_LOAD_FPS) : k / 60.0 + LS_LOAD_S))
            f->gap_t = now;
        if (f->v3 && lead >= 0) lead_sample(f, r, lead, now);
    }
    if (r >= f->run) {
        if (f->loading) f->load_end = now;
        f->step_t = now;
        f->since_step = 0;
        f->loading = 0;
    }
    if (lead >= 0) lead_in(f, r > f->run ? r : f->run, lead, now, r >= f->run);
    /* a run's first packet may be the run its game ends the turn at, said only by the wait after it: its pad counts
     * as played once the console is past the run, or says its wait there is over */
    if (f->has_maybe && (r > f->maybe_run || (r == f->maybe_run && !up->has_hist &&
                                              !(info & (P2_LS_VALID | P2_LS_STALL | P2_LS_CAP_ENDED))))) {
        exact_set(f, f->maybe_run, f->maybe_pad);
        f->has_maybe = 0;
    }
    if (r > f->run) {
        f->has_maybe = 1;
        f->maybe_run = r;
        if (f->hook_left) memset(f->maybe_pad, 0, (size_t)w); else memcpy(f->maybe_pad, pad, (size_t)w);
    }
    if (f->leaving) memset(pad, 0, (size_t)w);
    if (r < f->run) {
        f->keepalive = 1;
        f->load_t = now;        /* an old run: the hook keeps the line alive through a load */
    }
    if (stall) f->rate_slow = 1;
    if (stall && r >= f->run && f->waiting == P2_LS_NONE) {
        f->waiting = r;
        f->wait_t = now;
    }
    if (r <= f->run) {
        if (r == f->waiting && !stall) waited(f, now);         /* an A6 hook says its wait ended */
        /* a modem line holds bundles longer than LS_NAK_S: go back on a lost one, not a late one */
        if (stall && r == f->run && f->sent > r) {
            double sent = sent_get(f, r);
            if (now - (sent >= 0 ? sent : 0.0) >= nak_after(f) || f->aux[2] > f->nak_bad) {
                f->naks++;
                f->resent += (uint32_t)(f->sent - r);
                f->sent = r;
                f->load_t = now;        /* a go-back: the bundles in flight measure nothing */
                f->nak_bad = f->aux[2];
            }
        }
        return;
    }
    if (f->waiting != P2_LS_NONE && r > f->waiting) waited(f, now);
    if (f->run >= 0 && r > f->run + 1) {
        f->gaps += (uint32_t)(r - f->run - 1);
        for (int32_t q = f->run + 1; q < r; q++) {
            if (c->fn) c->fn(c->ctx, q + f->delay, f->pad);
            pad_in(f, q + f->delay, now);
        }
    }
    if (f->wlog && f->run_t >= 0) wait_step(f->wlog, f->run, f->run_t, r, now);
    if (f->wlog && r >= P2_LS_WAITS_EARLY) {
        int32_t h = f->sent - r;
        f->wlog->held[h < 0 ? 0 : h < P2_LS_WAITS_HELD ? h : P2_LS_WAITS_HELD - 1]++;
    }
    f->run = r;
    memcpy(f->pad, pad, (size_t)w);
    if (f->run_t >= 0 && now - f->run_t > 1.0 / LS_LOAD_FPS + LS_LOAD_S) f->rate_slow = 1;
    f->run_t = now;
    if (now - f->fps_mark_t >= 1.0) {
        f->fps = (r - f->fps_mark_r) / (now - f->fps_mark_t);
        f->fps_mark_t = now;
        f->fps_mark_r = r;
        rate_in(f);
    }
    if (c->fn) c->fn(c->ctx, r + f->delay, pad);
    pad_in(f, r + f->delay, now);
    if (f->sent > r) f->lead_sum += (uint32_t)(f->sent - r);
    f->lead_n++;
    if (f->sent <= r) f->unsent++;
    if (valid) {
        int kind = mod(r, 4), v = info & 0x3F;
        if (kind == 0) {
            if (f->checks_n == P2_LS_CHECKS_KEEP) {
                memmove(f->checks, f->checks + 1, (P2_LS_CHECKS_KEEP - 1) * sizeof f->checks[0]);
                f->checks_n--;
            }
            f->checks[f->checks_n].run = r;
            f->checks[f->checks_n].v = (uint8_t)v;
            f->checks_n++;
        } else if (f->probe && mod(r, 8) == 6) {
            /* a lag-probe build's own word: not a count */
        } else if (f->turns && kind == 2) {
            f->has_turn = 1;
            f->turn_run = r;
            f->turn_v = (uint8_t)v;
            f->said = v & P2_LS_TURN_HALF ? 30.0 : 60.0;
        } else {
            int k = (f->turns && mod(r, 8) == 7 ? 2 : kind) - 1;       /* stalls, drops, rx_bad */
            if (f->aux_has[k]) f->aux[k] += (uint32_t)((v - f->aux_raw[k]) & 0x3F);
            f->aux_has[k] = 1;
            f->aux_raw[k] = (uint8_t)v;
        }
    }
}

void p2_ls_feed_in(p2_ls_feed_t *f, double now, const uint8_t *data, size_t n, p2_ls_pad_fn fn, void *ctx)
{
    in_t c;
    p2_ls_upp_t ahead;
    f->up_bytes += (uint32_t)n;
    if (!f->parser.n && p2_ls_stuck_take(&f->stuck, data, n)) return;  /* a freeze report: not a sign of life */
    if (f->keepalive && now - f->last_rx > f->max_quiet) f->max_quiet = now - f->last_rx;
    if (p2_ls_feed_leave_gone(f, now)) f->leave_back = 1;
    f->last_rx = now;
    f->down_rx = f->down_bytes;
    ahead = f->parser;
    p2_ls_upp_feed(&ahead, data, n, NULL, NULL);
    c.f = f;
    c.now = now;
    c.v2 = ahead.v2;
    c.fn = fn;
    c.ctx = ctx;
    p2_ls_upp_feed(&f->parser, data, n, one_up, &c);
}

/* ---- the bundles in ---- */

void p2_ls_feed_add(p2_ls_feed_t *f, double now, int32_t frame, const uint8_t *row, int32_t pframe, double lead)
{
    int take = frame >= f->have && frame - f->have < P2_LS_KEEP;        /* h:4947 */
    int passing = 0;            /* taken, but under what is kept: it lasts for this call only */
    if (take && frame >= (f->low < frame ? f->low : frame) + (int32_t)f->cap) {
        f->full++;              /* past what this feed holds: as if it never came; the host sends it again */
        take = 0;
    }
    if (take) {
        int seen;
        slot_t sl;
        passing = frame < f->sent - P2_LS_KEEP;
        if (frame < f->low) f->low = frame;             /* our console's run may be past what is still to come */
        if (!passing) {
            slot_of(f, frame, &sl);     /* in the store: not past it (above), not under low (just lowered) */
            memcpy(sl.row, row, f->row);
            bit_set(sl.has, sl.i, 1);
            if (f->sent <= frame && frame < f->run + f->queue && f->run >= 0 && !f->loading) {
                unsigned k = (uint32_t)frame % P2_LS_SENT_RING;
                if (f->ready_fr[k] != frame) {
#ifdef P2_LS_TEST
                    if (f->ready_fr[k] != P2_LS_NONE) p2_ls_feed_ready_lost++;
#endif
                    f->ready_fr[k] = frame;
                    f->ready_t[k] = now;
                }
            }
            seen = bit_get(sl.seen, sl.i);
        } else {
            seen = slot_of(f, frame, &sl) && bit_get(sl.seen, sl.i);
        }
        if (pframe != P2_LS_NONE && lead >= 0 && !seen) {
            double pad = pad_get(f, pframe);
            /* once: a raise's repeats play a pad already back (h:5023) */
            if (pad != P2_LS_NO_T) f->pad_t[(uint32_t)pframe % P2_LS_PAD_TIMES] = P2_LS_NO_T;
            if (!passing) bit_set(sl.seen, sl.i, 1);
            if (pad >= 0 && (f->load_t < 0 || pad > f->load_t)) {
                double x = now - pad - lead;
                unsigned k;
                if (f->loops_n == P2_LS_LOOP_RUNS) {
                    f->loops_head = (uint16_t)((f->loops_head + 1) % P2_LS_LOOP_RUNS);
                    f->loops_n--;
                }
                k = (unsigned)(f->loops_head + f->loops_n) % P2_LS_LOOP_RUNS;
                f->loops[k] = x > 0.0 ? x : 0.0;
                f->loops_n++;
            }
        }
    }
    for (;;) {
        const uint8_t *b = passing && f->have == frame ? row : p2_ls_feed_row(f, f->have);
        if (!b) break;
        if (f->p1_start == P2_LS_NONE && f->have >= f->delay && f->width != P2_LS_TRANSPORT &&
            !p2_ls_pad_is_sync(b, f->width) && !p2_ls_pad_is_absent(b, f->width) && (b[0] & P2_LS_START_BIT))
            f->p1_start = f->have;
        p2_ls_sha1_update(&f->digest, b, f->row);
        f->have++;
        if (f->have % LS_DIGEST_EVERY == 0) {
            uint8_t d[20];
            p2_ls_sha1_peek(&f->digest, d);
            memcpy(f->digest_hex, d, 8);
            f->digest_frames = f->have;
            f->digest_due = 1;
        }
    }
    while (f->low < f->sent - P2_LS_KEEP) {
        uint32_t i = (uint32_t)f->low % f->cap0;
        if (bit_get(f->has, i)) {
            unsigned k = (uint32_t)f->low % P2_LS_SENT_RING;
            if (f->ready_fr[k] == f->low) f->ready_fr[k] = P2_LS_NONE;
            bit_set(f->has, i, 0);
            bit_set(f->lead_seen, i, 0);
        }
        if (f->cap1) {          /* the first frame of the piece lent takes the place that came free */
            uint32_t j = (uint32_t)(f->low + (int32_t)f->cap0) % f->cap1;
            if (bit_get(f->has1, j)) {
                memcpy(f->rows + (size_t)i * f->row, f->rows1 + (size_t)j * f->row, f->row);
                bit_set(f->has, i, 1);
                bit_set(f->lead_seen, i, bit_get(f->seen1, j));
                bit_set(f->has1, j, 0);
                bit_set(f->seen1, j, 0);
            }
        }
        f->low++;
    }
}

void p2_ls_feed_local(p2_ls_feed_t *f, int seat, int32_t x, int32_t lim)       /* h:4999 */
{
    if (lim <= x) {
        f->has_loc = 0;
        return;
    }
    if (!f->exact_run) {        /* the plain form: its session has no stretch to tell */
#ifdef P2_LS_TEST
        p2_ls_feed_limit++;
#endif
        return;
    }
    if (!f->has_loc || f->loc_x != x) {
        f->has_loc_sent = 0;
        for (int i = 0; i < P2_LS_KEEP; i++)
            if (f->exact_run[i] != P2_LS_NONE && f->exact_run[i] < x) f->exact_run[i] = P2_LS_NONE;
    } else if (lim < f->loc_lim) {
        return;
    }
    f->has_loc = 1;
    f->loc_seat = (uint8_t)seat;
    f->loc_x = x;
    f->loc_lim = lim;
}

void p2_ls_feed_link(const p2_ls_feed_t *f, p2_ls_link_t *out)         /* h:5025-5039 */
{
    int win = p2_ls_runs(LS_LOWER_S, p2_ls_feed_rate(f));
    out->queue = f->queue;
    out->need = f->need;
    out->ask = f->ask;
    out->waits = f->waits;
    out->wait_run = f->wait_run;
    out->held = -1;
    out->held_from = 0;
    if (f->held_count) {
        int32_t newest = f->held_run[(f->held_head + f->held_count - 1) % P2_LS_HELD_MAX];
        if (newest - f->held_from >= win) {
            int32_t lo = newest - win;
            int least = 255;
            for (int i = 0; i < f->held_count; i++) {
                unsigned k = (unsigned)(f->held_head + i) % P2_LS_HELD_MAX;
                if (f->held_run[k] >= lo && f->held_n[k] < least) least = f->held_n[k];
            }
            out->held = least < 254 ? least : 254;
            out->held_from = f->held_from > lo ? f->held_from : lo;
        }
    }
}

/* ---- the bytes down ---- */

static double win_s(const p2_ls_feed_t *f) { return f->read2 ? LS_FIFO_WIN2_S : LS_FIFO_WIN_S; }

static int room(p2_ls_feed_t *f, double now)            /* h:5119 */
{
    int a, b;
    if (!f->v2) return f->credit;
    while (f->win_n && f->win_t[f->win_head] <= now - win_s(f)) {
        f->win_bytes -= f->win_len[f->win_head];
        f->win_head = (uint8_t)((f->win_head + 1) % P2_LS_WIN_MAX);
        f->win_n--;
    }
    if (f->v3 && !f->loading && !f->stalled && f->step_t >= 0 &&
        now - f->step_t >= (f->every ? 1 : P2_LS_UPK) / (f->fps > LS_LOAD_FPS ? f->fps : LS_LOAD_FPS) + LS_LOAD_S) {
        f->loading = 1;         /* from its last packet on: a wait that spans it is no round trip */
        f->load_t = f->load_t > f->step_t ? f->load_t : f->step_t;     /* "none" and 0 are under any time */
    }
    a = LS_FIFO - f->win_bytes;
    b = LS_FIFO - f->since_step;
    return f->loading && b < a ? b : a;
}

static void spend(p2_ls_feed_t *f, double now, int n)
{
    if (!f->v2) {
        f->credit -= n;
        return;
    }
    if (f->win_n) {             /* sends at one time are one entry: the window drops them together */
        unsigned last = (unsigned)(f->win_head + f->win_n - 1) % P2_LS_WIN_MAX;
        if (f->win_t[last] == now || f->win_n == P2_LS_WIN_MAX) {
            f->win_t[last] = now;
            f->win_len[last] = (uint16_t)(f->win_len[last] + n);
            f->win_bytes += n;
            f->since_step += n;
            return;
        }
    }
    {
        unsigned k = (unsigned)(f->win_head + f->win_n) % P2_LS_WIN_MAX;
        f->win_t[k] = now;
        f->win_len[k] = (uint16_t)n;
        f->win_n++;
    }
    f->win_bytes += n;
    f->since_step += n;
}

double p2_ls_feed_wake_in(const p2_ls_feed_t *f, double now)
{
    double x;
    if (!f->win_n) return LS_FIELD_S;
    x = f->win_t[f->win_head] + win_s(f) - now;
    return x > 0.001 ? x : 0.001;
}

/* A row as our console is sent it: a transport game's seat never gets its own slot back (h:5157). */
static const uint8_t *shown(const p2_ls_feed_t *f, const uint8_t *row, uint8_t *tmp)
{
    if (f->width != P2_LS_TRANSPORT || f->seat >= f->seats) return row;
    memcpy(tmp, row, f->row);
    memset(tmp + f->seat * f->width, 0, f->width);
    return tmp;
}

size_t p2_ls_feed_out(p2_ls_feed_t *f, double now, uint8_t *out, size_t cap)   /* h:5150 */
{
    static const uint8_t idle[P2_LS_ROW_MAX];
    uint8_t pkt[P2_LS_PKT_MAX + 1], ta[P2_LS_ROW_MAX], tb[P2_LS_ROW_MAX];
    size_t len = 0, n;
    int want, rm;
    double every;
    int32_t end;
    if (f->run < 0 || cap < P2_LS_FEED_OUT) return 0;
    if (f->tail_n) {
        rm = room(f, now);
        n = rm < 0 ? 0 : (size_t)rm < f->tail_n ? (size_t)rm : f->tail_n;
        memcpy(out, f->tail, n);
        len = n;
        f->tail_n = (uint16_t)(f->tail_n - n);
        memmove(f->tail, f->tail + n, f->tail_n);
        spend(f, now, (int)n);
        if (f->tail_n) {
            f->down_bytes += (uint32_t)n;
            return len;
        }
        {                       /* a load kept it: it is on its way only now (h:5458) */
            double was = f->cut_n ? sent_get(f, f->cut) : P2_LS_NO_T;
            if (was >= 0 && now - was > LS_LOAD_S) {
                for (int32_t fr = f->cut; fr < f->cut + f->cut_n; fr++) {
                    unsigned i = (uint32_t)fr % P2_LS_SENT_RING;
                    if (f->sent_fr[i] != fr) f->sent_again[i] = 0;
                    f->sent_fr[i] = fr;
                    f->sent_t[i] = now;
                    f->sent_has_t[i] = 1;
                }
            }
        }
    }
    if (!f->v2 && (f->probe_t < 0 || now - f->probe_t >= LS_PROBE_S)) {
        f->probe_t = now;
        len += p2_ls_pad_reset(out + len, p2_ls_span(out + len, (uint32_t)f->sent, 0));
    }
    want = f->fast && !f->slow_line;
    every = f->v3 || f->rate_tries < LS_RATE_TRIES ? LS_RATE_S : LS_RATE_SLOW_S;
    if (f->v2 && ((f->v3 && f->every != want) || !f->v3) && (f->rate_t < 0 || now - f->rate_t >= every) &&
        room(f, now) >= 5) {
        f->rate_t = now;
        if (!f->v3) f->rate_tries++;
        n = p2_ls_pad_reset(out + len, p2_ls_rate(out + len, (uint32_t)f->sent, want ? 1 : P2_LS_UPK));
        spend(f, now, (int)n);
        len += n;
    }
    /* a limit its run is past is never sent: the hook takes `to` as the frame nearest its run with that low byte */
    if (f->has_loc && f->v2 && f->loc_lim > f->run && room(f, now) >= 6 &&
        (!f->has_loc_sent || f->loc_lim != f->loc_sent || now - f->loc_t >= 2 * LS_RESEND_S)) {
        int64_t runs = (int64_t)f->loc_lim - f->loc_x;        /* lim > x; any two of them may be given */
        n = p2_ls_pad_reset(out + len, p2_ls_local(out + len, (uint32_t)f->loc_lim, runs < 255 ? (uint32_t)runs : 255u, f->loc_seat));
        spend(f, now, (int)n);
        len += n;
        f->has_loc_sent = 1;
        f->loc_sent = f->loc_lim;
        f->loc_t = now;
    }
    if (f->places && f->v2 && room(f, now) >= 6 && (f->place != f->place_sent || f->left != f->left_sent || now - f->place_t >= LS_PLACE_S)) {
        n = p2_ls_pad_reset(out + len, p2_ls_local(out + len, f->left, 0, f->place));    /* h:5296 */
        spend(f, now, (int)n);
        len += n;
        f->place_sent = f->place;
        f->left_sent = f->left;
        f->place_t = now;
    }
    end = f->run + f->queue;    /* first frame past the window */
    while (f->sent < f->have && f->sent < end) {
        const uint8_t *prev = f->sent ? p2_ls_feed_row(f, f->sent - 1) : NULL;
        const uint8_t *cur = p2_ls_feed_row(f, f->sent);
        int32_t k = 1;
        if (!cur) break;        /* never: every frame under `have` from `sent` on is held */
        cur = shown(f, cur, tb);
        prev = prev ? shown(f, prev, ta) : idle;
        if (f->v2 && !memcmp(cur, prev, f->row)) {
            int32_t most = f->have < end ? f->have : end;
            /* sent before, each goes alone: a hook takes no packet that begins before the bundle it needs, and it may have
             * moved on since it asked (h:5551) */
            while (sent_get(f, f->sent) < 0 && k < 255 && f->sent + k < most && !memcmp(shown(f, p2_ls_feed_row(f, f->sent + k), tb), prev, f->row)) k++;
            n = p2_ls_span(pkt, (uint32_t)f->sent, k);
        } else {
            n = p2_ls_down(pkt, (uint32_t)f->sent, prev, cur, f->seats, f->width);
        }
        n = p2_ls_pad_reset(pkt, n);
        rm = room(f, now);
        /* a packet is cut at the window, its rest first in the next, so the window stays full; a transport game's
         * bundle, one window by design, is cut only if it is larger */
        if ((int)n > rm && !(f->v2 && rm > 0 && ((int)n > LS_FIFO || f->width != P2_LS_TRANSPORT))) break;
        if (cap - len < n) break;       /* never: a call's bytes are under P2_LS_FEED_OUT */
        if ((int)n > rm) {
            f->tail_n = (uint16_t)(n - (size_t)rm);
            memcpy(f->tail, pkt + rm, f->tail_n);
            f->cut = f->sent;
            f->cut_n = (int16_t)k;
            n = (size_t)rm;
        }
        memcpy(out + len, pkt, n);
        len += n;
        spend(f, now, (int)n);
        for (int32_t fr = f->sent; fr < f->sent + k; fr++) {
            unsigned i = (uint32_t)fr % P2_LS_SENT_RING, j;
            int again = f->sent_fr[i] == fr && f->sent_has_t[i];
            int resent = again || (f->sent_fr[i] == fr && f->sent_again[i]);
            if (f->ready_fr[i] == fr) {
                double ready = f->ready_t[i];
                f->ready_fr[i] = P2_LS_NONE;
                if (!resent && !f->loading &&
                    (f->load_t < 0 || ready > (f->load_t > f->load_end ? f->load_t : f->load_end)))
                    sample(f, P2_LS_SAMPLE_FIFO, now, now - ready);
            }
            f->sent_fr[i] = fr;
            f->sent_t[i] = now;
            f->sent_has_t[i] = 1;
            f->sent_again[i] = (uint8_t)resent;
            j = (uint32_t)(fr - f->queue) % P2_LS_SENT_RING;
            if (f->sent_fr[j] == fr - f->queue) f->sent_fr[j] = P2_LS_NONE;
        }
        f->sent += k;
        if (f->tail_n) break;
    }
    f->down_bytes += (uint32_t)len;
    return len;
}
