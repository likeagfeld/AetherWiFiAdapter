/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: Per player, the host's per-seat delay decisions (p2_ls_edge_seats.h says what).
 * Each function names the helper's lines it follows (sbhelper.py at ebb1038cb); the arithmetic keeps the helper's
 * order of operations, so a double here is the double there. */
#include "p2_ls_edge_seats.h"

#include <math.h>
#include <string.h>

typedef struct {
    double below;           /* since when this seat's ask has sat 2 or more under its delay (has_below) */
    double held_s;          /* the time its held delay stands for (has_held) */
    uint8_t has_below, has_held, held_d, has_lent, lent_d, pad_[3];
} seat_t;

struct p2_es {
    double next_t, rate, last_rate, top_s, lend_t, lend_rest;
    int n;
    uint8_t has_rate, has_last_rate, has_top, nlent;
    seat_t s[];
};

size_t p2_es_size(int seats)
{
    if (seats < 1 || seats > P2_ES_SEATS_MAX) return 0;
    return sizeof(struct p2_es) + (size_t)seats * sizeof(seat_t);
}

p2_es_t *p2_es_init(void *mem, int seats, double now)                   /* h:5496-5505 */
{
    p2_es_t *e = mem;
    if (!mem || !p2_es_size(seats)) return NULL;
    memset(e, 0, p2_es_size(seats));
    e->n = seats;
    e->next_t = now + P2_ES_FIRST_S;
    e->lend_rest = P2_ES_LEND_REST_S0;
    return e;
}

static int whole(double x)          /* int(math.ceil(x)) for the sizes met here; out of an int's reach: its edge */
{
    double c = ceil(x);
    if (!(c > -1.0e9)) return -1000000000;
    if (c > 1.0e9) return 1000000000;
    return (int)c;
}

int p2_es_fields(double budget, double field_s)                         /* h:5478-5480 */
{
    int w = whole((budget + 0.5 * field_s) / field_s - 1e-9);
    if (w < P2_ES_DELAY_MIN) w = P2_ES_DELAY_MIN;
    return w > P2_ES_DELAY_MAX ? P2_ES_DELAY_MAX : w;
}

int p2_es_hold_runs(double secs, double rate, double rate0, int ask, int cap)      /* h:434-439 */
{
    int want = whole(secs * rate - 1e-9);
    if (rate > rate0 && ask >= 0 && ask < want) want = ask;
    if (want < P2_ES_DELAY_MIN) want = P2_ES_DELAY_MIN;
    if (cap < P2_ES_DELAY_MIN) cap = P2_ES_DELAY_MIN;
    return want < cap ? want : cap;
}

static int playing(int d) { return d != P2_ES_NONE && d != P2_ES_DROP; }

static int ask_of(double budget, int delay, double run_s)               /* one seat of capped, h:5510-5511 */
{
    int w;
    if (budget < 0 || !playing(delay)) return P2_ES_NONE;
    w = p2_es_fields(budget, run_s);
    return w < P2_ES_CAP ? w : P2_ES_CAP;
}

void p2_es_capped(const p2_es_t *e, const double *budgets, const int16_t *delays, double run_s, int16_t *out)
{
    if (!(run_s > 0) && !(run_s < 0)) run_s = P2_ES_FIELD_S;            /* run_s or self.field_s */
    for (int s = 0; s < e->n; s++) out[s] = (int16_t)ask_of(budgets[s], delays[s], run_s);
}

/* h:5513-5541: the step rate changed by EDGE_RATE_STEP: each seat's delay stays the time it was. */
static int convert(p2_es_t *e, const double *budgets, const int16_t *delays, double run_s, uint8_t *so, uint8_t *dn)
{
    double rate = run_s <= P2_ES_FIELD_S ? 60.0 : 1.0 / run_s;
    double was = e->has_rate ? e->rate : rate, before = e->has_last_rate ? e->last_rate : rate;
    double hi = rate > was ? rate : was, lo = rate < was ? rate : was;
    int n = 0;
    e->last_rate = rate; e->has_last_rate = 1;
    for (int s = 0; s < e->n; s++) {
        int d = delays[s];
        if (!playing(d)) e->s[s].has_held = 0;
        else if (!e->s[s].has_held || e->s[s].held_d != d) {
            e->s[s].has_held = 1; e->s[s].held_d = (uint8_t)d; e->s[s].held_s = d / before;
        }
    }
    if (hi < P2_ES_RATE_STEP * lo) {
        e->rate = was; e->has_rate = 1;
        e->top_s = e->has_top && e->top_s < run_s ? e->top_s : run_s; e->has_top = 1;
        return 0;
    }
    e->rate = rate; e->has_rate = 1; e->top_s = run_s; e->has_top = 1; e->lend_rest = P2_ES_LEND_REST_S0;
    for (int s = 0; s < e->n; s++) {
        seat_t *t = &e->s[s];
        int ask = ask_of(budgets[s], delays[s], run_s), d, to;
        double secs;
        if (!t->has_held) continue;
        d = t->held_d; secs = t->held_s;
        if (ask == P2_ES_NONE && rate > was) {      /* a start delay counted at a load's slow second is no path */
            t->held_s = d / rate;
            continue;
        }
        to = p2_es_hold_runs(secs, rate, was, ask, P2_ES_CAP);
        t->held_d = (uint8_t)to;
        t->held_s = to == whole(secs * rate - 1e-9) ? secs : to / rate;
        t->has_below = 0;
        if (to != d) { so[n] = (uint8_t)s; dn[n] = (uint8_t)to; n++; }
    }
    return n;
}

static int v2_next(p2_es_t *e, double now, int s, int d, int w)         /* h:5543-5557 */
{
    seat_t *t = &e->s[s];
    if (w > d) { t->has_below = 0; return w; }
    if (w > d - 2) { t->has_below = 0; return d; }
    if (!t->has_below) { t->has_below = 1; t->below = now; return d; }
    if (now - t->below >= P2_ES_HOLD_S) { t->below = now; return d - 1; }
    return d;
}

/* h:5559-5577: a second that read faster than the step rate raises at once; the first that did not puts back. */
static int lend(p2_es_t *e, double now, const double *budgets, const int16_t *delays, double run_s, double up_s,
                uint8_t *so, uint8_t *dn)
{
    int up = up_s > 0 || up_s < 0, n = 0;
    double rest = e->lend_rest, at = up ? up_s : run_s;
    if (!e->nlent && (!up || now < e->lend_t)) return 0;
    for (int s = 0; s < e->n; s++) {
        seat_t *t = &e->s[s];
        int d = delays[s], w = ask_of(budgets[s], d, at);
        if (w != P2_ES_NONE && up && w > d) {
            if (!t->has_lent) { t->has_lent = 1; t->lent_d = (uint8_t)d; e->nlent++; }
            so[n] = (uint8_t)s; dn[n] = (uint8_t)w; n++;
        } else if (!up && t->has_lent) {
            int was = t->lent_d, back = w == P2_ES_NONE ? 0 : w;
            if (back < was) back = was;
            t->has_lent = 0; e->nlent--; t->has_below = 0;
            if (playing(d) && d != back) {
                e->lend_t = now + rest;
                e->lend_rest = 2 * rest < P2_ES_LEND_REST_S1 ? 2 * rest : P2_ES_LEND_REST_S1;
                so[n] = (uint8_t)s; dn[n] = (uint8_t)back; n++;
            }
        }
    }
    return n;
}

int p2_es_evaluate(p2_es_t *e, double now, const double *budgets, const int16_t *delays, double run_s, int loading,
                   double up_s, uint8_t *so, uint8_t *dn)               /* h:5579-5600 */
{
    int n;
    if (!(run_s > 0) && !(run_s < 0)) run_s = P2_ES_FIELD_S;
    n = convert(e, budgets, delays, run_s, so, dn);
    if (n || loading) return n;
    if ((up_s > 0 || up_s < 0) && e->top_s < P2_ES_RATE_STEP * up_s) up_s = 0;     /* no faster screen than it has run at */
    n = lend(e, now, budgets, delays, run_s, up_s, so, dn);
    if (n) return n;
    if (now < e->next_t) return 0;
    e->next_t = now + P2_ES_STEP_S;
    for (int s = 0; s < e->n; s++) {
        int d = delays[s], to = d;
        int w = ask_of(budgets[s], d, e->top_s > 0 || e->top_s < 0 ? e->top_s : P2_ES_FIELD_S);  /* a wobbling speed moves nothing */
        if (w != P2_ES_NONE && !e->s[s].has_lent) to = v2_next(e, now, s, d, w);
        if (to != d) { so[n] = (uint8_t)s; dn[n] = (uint8_t)to; n++; }
    }
    return n;
}
