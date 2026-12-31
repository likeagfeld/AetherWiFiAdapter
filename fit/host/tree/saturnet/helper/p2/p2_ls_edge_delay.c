/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: Per player, a seat's path budget (p2_ls_edge_delay.h): Rudger's EdgeDelay
 * (sbhelper.py h:5352-5475 at ebb1038cb) on (bin, count) pairs kept by grid second.
 *
 * The pairs of every second and leg lie in ONE array sorted by (leg, bin, second's slot), so a window's histogram
 * of a leg is a walk over its stretch of the array and needs no second copy. The quantile is the helper's
 * bisection; its sums are whole numbers here (counts times counts over a common denominator), compared with
 * q - 1e-12 exactly, where the helper adds floating shares: the two can only part within 1e-15 of that line. */
#include <math.h>
#include <string.h>
#include "p2_ls_edge_delay.h"

#define NOSEC INT32_MIN

typedef struct {
    int32_t  sec;                   /* the grid second this slot holds; NOSEC: none */
    uint32_t top[P2_ED_LEGS][2];    /* each leg's two largest samples of the second (us), the larger first */
    uint8_t  ntop[P2_ED_LEGS];
    uint8_t  cnt[P2_ED_LEGS];       /* pairs of each leg */
} slot_t;

typedef struct {
    uint16_t key;                   /* leg << 14 | bin */
    uint8_t  slot;
    uint8_t  count;
} ent_t;

struct p2_ed {
    p2_ed_stats_t st;
    double   floor_s, field_s, up_s;
    uint32_t anchor;
    uint16_t n, cap;
    uint8_t  pairs, window, slots, reads;
    uint8_t  has_floor, full, has_anchor, pad;
};

static size_t al8(size_t n) { return (n + 7u) & ~(size_t)7u; }
static slot_t *slots_of(const p2_ed_t *e) { return (slot_t *)((uint8_t *)e + al8(sizeof *e)); }
static ent_t *ents_of(const p2_ed_t *e) { return (ent_t *)((uint8_t *)slots_of(e) + al8((size_t)e->slots * sizeof(slot_t))); }

size_t p2_ed_size(unsigned pairs, unsigned window_s)
{
    unsigned slots = window_s + 2u;
    if (pairs < P2_ED_PAIRS_MIN || pairs > P2_ED_PAIRS_MAX || !window_s || slots > 250u) return 0;
    return al8(sizeof(struct p2_ed)) + al8(slots * sizeof(slot_t)) + al8(((size_t)slots * pairs + 1u) * sizeof(ent_t));
}

unsigned p2_ed_pairs_for(size_t room, unsigned window_s)
{
    static const unsigned char want[] = { 64, 32 };         /* never under 32: fewer can ask for too little delay */
    for (unsigned i = 0; i < sizeof want; i++)
        if (p2_ed_size(want[i], window_s) && p2_ed_size(want[i], window_s) <= room) return want[i];
    return 0;
}

p2_ed_t *p2_ed_init(void *mem, unsigned pairs, unsigned window_s, int reads, int width, int bps)
{
    p2_ed_t *e = (p2_ed_t *)mem;
    slot_t *s;
    if (!mem || !p2_ed_size(pairs, window_s)) return NULL;
    memset(e, 0, sizeof *e);
    e->pairs = (uint8_t)pairs; e->window = (uint8_t)window_s; e->slots = (uint8_t)(window_s + 2u);
    e->cap = (uint16_t)((unsigned)e->slots * pairs);
    e->reads = (uint8_t)(reads < 1 ? 1 : reads);
    e->field_s = P2_ED_FIELD_S;
    e->up_s = (width == 1 ? 6 : width == 4 ? 9 : 7) * 10.0 / (bps > 0 ? bps : 14400);       /* an A4 packet on our console's line, h:5544 */
    s = slots_of(e);
    for (unsigned i = 0; i < e->slots; i++) { memset(&s[i], 0, sizeof s[i]); s[i].sec = NOSEC; }
    return e;
}

unsigned p2_ed_pairs(const p2_ed_t *e) { return e->pairs; }
const p2_ed_stats_t *p2_ed_stats(const p2_ed_t *e) { return &e->st; }
int p2_ed_full(const p2_ed_t *e) { return e->full; }
int p2_ed_floor(const p2_ed_t *e, double *floor_s)
{
    if (e->has_floor && floor_s) *floor_s = e->floor_s;
    return e->has_floor;
}
/* for the comparison driver: the caller's floor and full, as the helper's object held them before its call */
void p2_ed_test_set(p2_ed_t *e, int has_floor, double floor_s, int full)
{
    e->has_floor = (uint8_t)(has_floor != 0); e->floor_s = floor_s; e->full = (uint8_t)(full != 0);
}

static uint32_t ord(const ent_t *x) { return (uint32_t)x->key << 8 | x->slot; }
/* the first entry not before (key, slot) */
static unsigned lower(const p2_ed_t *e, uint32_t o)
{
    const ent_t *a = ents_of(e);
    unsigned lo = 0, hi = e->n;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (ord(&a[mid]) < o) lo = mid + 1; else hi = mid;
    }
    return lo;
}
static void del_at(p2_ed_t *e, unsigned at)
{
    ent_t *a = ents_of(e);
    memmove(&a[at], &a[at + 1], (size_t)(e->n - at - 1u) * sizeof *a);
    e->n--;
}
static void ins(p2_ed_t *e, unsigned key, unsigned slot, unsigned count)
{
    ent_t *a = ents_of(e), x;
    unsigned at;
    x.key = (uint16_t)key; x.slot = (uint8_t)slot; x.count = (uint8_t)count;
    at = lower(e, ord(&x));
    memmove(&a[at + 1], &a[at], (size_t)(e->n - at) * sizeof *a);
    a[at] = x;
    e->n++;
}
/* every pair of the slots marked in `dead` goes */
static void purge(p2_ed_t *e, const uint8_t *dead)
{
    ent_t *a = ents_of(e);
    unsigned w = 0;
    for (unsigned r = 0; r < e->n; r++)
        if (!dead[a[r].slot]) a[w++] = a[r];
    e->n = (uint16_t)w;
}
static void slot_clear(slot_t *s, int32_t sec)
{
    memset(s, 0, sizeof *s);
    s->sec = sec;
}
static unsigned slot_index(const p2_ed_t *e, int32_t sec)
{
    int32_t m = sec % (int32_t)e->slots;
    return (unsigned)(m < 0 ? m + (int32_t)e->slots : m);
}

/* The second's leg with the most pairs merges its two nearest bins into one at their weighted mean, rounded up. */
static void merge(p2_ed_t *e, unsigned si)
{
    slot_t *s = &slots_of(e)[si];
    ent_t *a = ents_of(e);
    unsigned leg = 0, lo, hi, prev = 0, best_a = 0, best_b = 0, have = 0;
    uint32_t gap = 0xFFFFFFFFu, ka, kb, na, nb, k2, sum;
    for (unsigned l = 1; l < P2_ED_LEGS; l++)
        if (s->cnt[l] > s->cnt[leg]) leg = l;
    lo = lower(e, (uint32_t)(leg << 14) << 8);
    hi = lower(e, (uint32_t)((leg + 1u) << 14) << 8);
    for (unsigned i = lo; i < hi; i++) {
        if (a[i].slot != si) continue;
        if (have && (uint32_t)(a[i].key - a[prev].key) < gap) { gap = (uint32_t)(a[i].key - a[prev].key); best_a = prev; best_b = i; }
        prev = i; have = 1;
    }
    if (gap == 0xFFFFFFFFu) return;         /* (a leg with one pair: cannot be the fullest of a second over its pairs) */
    ka = a[best_a].key & P2_ED_BIN_MAX; kb = a[best_b].key & P2_ED_BIN_MAX; na = a[best_a].count; nb = a[best_b].count;
    k2 = (ka * na + kb * nb + (na + nb) - 1u) / (na + nb);
    sum = na + nb;
    if (sum > 255u) { sum = 255u; e->st.sat++; }
    del_at(e, best_b);
    del_at(e, best_a);
    ins(e, leg << 14 | k2, si, sum);
    s->cnt[leg]--;
    e->st.merged++;
}

static unsigned held(const slot_t *s) { return (unsigned)s->cnt[0] + s->cnt[1] + s->cnt[2] + s->cnt[3]; }

void p2_ed_reads(p2_ed_t *e, int reads) { e->reads = (uint8_t)(reads == 2 ? 2 : 1); }

void p2_ed_add(p2_ed_t *e, int leg, uint32_t now_ms, uint32_t x_us)
{
    volatile double x = (double)x_us / 1e6, scaled;
    slot_t *s;
    ent_t *a = ents_of(e);
    int32_t since = (int32_t)(now_ms - e->anchor);
    int32_t sec = !e->has_anchor ? -1 : since >= 0 ? since / 1000 : -((999 - since) / 1000);
    unsigned si = slot_index(e, sec), at;
    uint32_t bin, o;
    double r;
    if (leg < 0 || leg >= P2_ED_LEGS) return;
    scaled = x * (leg == P2_ED_INTERNET ? 0.5 : 1.0);
    r = nearbyint(scaled / P2_ED_BIN_S);
    bin = r > (double)P2_ED_BIN_MAX ? P2_ED_BIN_MAX : (uint32_t)r;
    if (r > (double)P2_ED_BIN_MAX) e->st.clamped++;
    s = &slots_of(e)[si];
    if (s->sec != sec) {                    /* the slot's older second is over (an ask clears them: no ask came) */
        if (s->sec != NOSEC) {
            uint8_t dead[256];
            memset(dead, 0, sizeof dead);
            dead[si] = 1;
            purge(e, dead);
        }
        slot_clear(s, sec);
    }
    e->st.samples++;
    if (s->ntop[leg] < 2) {
        s->top[leg][s->ntop[leg]++] = x_us;
        if (s->ntop[leg] == 2 && s->top[leg][1] > s->top[leg][0]) { uint32_t t = s->top[leg][0]; s->top[leg][0] = s->top[leg][1]; s->top[leg][1] = t; }
    } else if (x_us > s->top[leg][0]) { s->top[leg][1] = s->top[leg][0]; s->top[leg][0] = x_us; }
    else if (x_us > s->top[leg][1]) s->top[leg][1] = x_us;
    o = (uint32_t)((unsigned)leg << 14 | bin) << 8 | si;
    at = lower(e, o);
    if (at < e->n && ord(&a[at]) == o) {
        if (a[at].count == 255) e->st.sat++; else a[at].count++;
        return;
    }
    ins(e, (unsigned)leg << 14 | bin, si, 1);
    s->cnt[leg]++;
    while (held(s) > 2u * e->pairs) merge(e, si);
    while (e->n > e->cap) {                 /* the window's store is full: the second that holds the most, the oldest of equals */
        unsigned at_most = 0;
        s = slots_of(e);
        for (unsigned k = 1; k < e->slots; k++)
            if (held(&s[k]) > held(&s[at_most]) || (held(&s[k]) == held(&s[at_most]) && s[k].sec < s[at_most].sec)) at_most = k;
        merge(e, at_most);
    }
}

/* 64 x 64 -> 128 */
static void mul128(uint64_t a, uint64_t b, uint64_t *hi, uint64_t *lo)
{
    uint64_t a0 = (uint32_t)a, a1 = a >> 32, b0 = (uint32_t)b, b1 = b >> 32;
    uint64_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    uint64_t mid = (p00 >> 32) + (uint32_t)p01 + (uint32_t)p10;
    *lo = (mid << 32) | (uint32_t)p00;
    *hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
}
static int mul_fits(uint64_t a, uint64_t b, uint64_t *out)
{
    if (a && b > UINT64_MAX / a) return 0;
    *out = a * b;
    return 1;
}

typedef struct {
    const ent_t *a;
    unsigned w0, w1, l0, l1, i0, i1, f0, f1;    /* the legs' stretches of the array */
    uint64_t nwk, nlk;              /* samples kept of the modem leg and of the lead leg (1 where there are none) */
    uint64_t cw, cl;                /* a wait's and a lead's weight in the line's whole-number form */
    uint64_t dl;                    /* the line's denominator */
    int64_t  first, top;
    uint32_t n;                     /* bins the read's phase is spread over */
    int      wide;
    double   dw, dlead;             /* the same weights as shares (wide sums only) */
} quant_t;

/* The line's cumulated share at every bin from x down, as the pointers walk: see p2_ed_budget. */
typedef struct { unsigned a, b, pl; uint64_t full, pc, pk, lsum; } walk_t;

static void walk_start(const quant_t *q, walk_t *w, uint64_t nwk_real, uint64_t nlk_real)
{
    w->a = w->b = q->w1; w->pl = q->l1; w->full = nwk_real; w->pc = w->pk = 0; w->lsum = nlk_real;
}
static void walk_to(const quant_t *q, walk_t *w, int64_t x, uint64_t *r_out, uint64_t *l_out)
{
    const ent_t *a = q->a;
    while (w->b > q->w0 && (int64_t)(a[w->b - 1].key & P2_ED_BIN_MAX) > x) {
        uint64_t c = a[w->b - 1].count, k = a[w->b - 1].key & P2_ED_BIN_MAX;
        if (w->b == w->a) { w->full -= c; w->a--; } else { w->pc -= c; w->pk -= c * k; }
        w->b--;
    }
    while (w->a > q->w0 && (int64_t)(a[w->a - 1].key & P2_ED_BIN_MAX) > x - (int64_t)q->n) {
        uint64_t c = a[w->a - 1].count, k = a[w->a - 1].key & P2_ED_BIN_MAX;
        w->full -= c; w->pc += c; w->pk += c * k; w->a--;
    }
    while (w->pl > q->l0 && (int64_t)(a[w->pl - 1].key & P2_ED_BIN_MAX) > x) { w->lsum -= a[w->pl - 1].count; w->pl--; }
    *r_out = (uint64_t)q->n * w->full + (uint64_t)(x + 1) * w->pc - w->pk;
    *l_out = w->lsum;
}

/* Is the whole path's share at or under bin first + mid at least q - 1e-12 (the helper's test, h:5469)? */
static int reaches(const quant_t *q, int64_t mid, uint64_t nwk_real, uint64_t nlk_real, uint64_t ni, uint64_t nf, int no_i, int no_f)
{
    const ent_t *a = q->a;
    uint64_t num = 0, den, h1, l1, h2, l2;
    double fnum = 0;
    unsigned fj = q->f0;
    for (;;) {
        int64_t kj; uint64_t cj = 0;
        walk_t w;
        unsigned ii = q->i0;
        if (no_f) { kj = 0; cj = 1; }
        else {
            if (fj >= q->f1) break;
            kj = a[fj].key & P2_ED_BIN_MAX;
            while (fj < q->f1 && (int64_t)(a[fj].key & P2_ED_BIN_MAX) == kj) cj += a[fj++].count;
        }
        if (cj) {
            walk_start(q, &w, nwk_real, nlk_real);
            for (;;) {
                int64_t ki, m; uint64_t ci = 0, r, l, u;
                if (no_i) { ki = 0; ci = 1; }
                else {
                    if (ii >= q->i1) break;
                    ki = a[ii].key & P2_ED_BIN_MAX;
                    while (ii < q->i1 && (int64_t)(a[ii].key & P2_ED_BIN_MAX) == ki) ci += a[ii++].count;
                }
                if (ki + kj > mid) break;       /* the bins rise: no later one is under mid either */
                if (ci) {
                    m = mid - ki - kj;
                    if (m > q->top) m = q->top;
                    walk_to(q, &w, q->first + m, &r, &l);
                    if (!q->wide) {
                        u = q->cw * r + q->cl * l;
                        num += ci * cj * u;
                    } else fnum += (double)ci * (double)cj * (q->dw * (double)r + q->dlead * (double)l);
                }
                if (no_i) break;
            }
        }
        if (no_f) break;
    }
    if (q->wide) return fnum / ((double)ni * (double)nf) >= P2_ED_Q - 1e-12;
    den = ni * nf * q->dl;
    /* num / den >= 0.995 - 1e-12  <=>  num * 10^12 >= den * 994,999,999,999 */
    mul128(num, UINT64_C(1000000000000), &h1, &l1);
    mul128(den, UINT64_C(994999999999), &h2, &l2);
    return h1 > h2 || (h1 == h2 && l1 >= l2);
}

int p2_ed_budget(p2_ed_t *e, uint32_t now_ms, int delay, double run_s, double *out)
{
    slot_t *s = slots_of(e);
    ent_t *a = ents_of(e);
    uint8_t dead[256];
    uint64_t raw[P2_ED_LEGS], kept[P2_ED_LEGS], t;
    unsigned lo_[P2_ED_LEGS + 1], odd_at[P2_ED_LEGS], any_dead = 0;
    int odd[P2_ED_LEGS], got = 0;
    int32_t i;
    quant_t q;
    int64_t first = 0, hi_line = 0, imin = 0, imax = 0, fmin = 0, fmax = 0, lo, hi;
    int have_first = 0, no_i, no_f;
    volatile double b = 0;

    e->st.asks++;
    if (!e->has_anchor) { e->anchor = now_ms; e->has_anchor = 1; }
    i = (int32_t)((now_ms - e->anchor) / 1000u);
    {   /* an ask that comes late counts the first of the oldest second, which the helper has dropped */
        const slot_t *old = &s[slot_index(e, i - (int32_t)e->window)];
        if ((now_ms - e->anchor) % 1000u && old->sec == i - (int32_t)e->window && (old->cnt[0] | old->cnt[1] | old->cnt[2] | old->cnt[3])) e->st.late++;
    }
    memset(dead, 0, sizeof dead);
    for (unsigned k = 0; k < e->slots; k++)
        if (s[k].sec != NOSEC && s[k].sec < i - (int32_t)e->window) { dead[k] = 1; any_dead = 1; slot_clear(&s[k], NOSEC); }
    if (any_dead) purge(e, dead);

    for (unsigned l = 0; l <= P2_ED_LEGS; l++) lo_[l] = lower(e, (uint32_t)(l << 14) << 8);
    for (unsigned l = 0; l < P2_ED_LEGS; l++) {
        raw[l] = 0; odd[l] = 0;
        for (unsigned k = lo_[l]; k < lo_[l + 1]; k++) raw[l] += a[k].count;
        kept[l] = raw[l];
    }
    if (raw[P2_ED_MODEM] + raw[P2_ED_LEAD] < P2_ED_MIN_SAMPLES) return 0;

    /* the odd one of each leg: its largest sample, if more than 1.5 times the next and EDGE_ODD_S over (h:5386) */
    for (unsigned l = 0; l < P2_ED_LEGS; l++) {
        uint32_t t1 = 0, t2 = 0; int s1 = -1, n = 0;
        if (raw[l] <= 2) continue;
        for (unsigned k = 0; k < e->slots; k++) {
            if (s[k].sec == NOSEC) continue;
            for (unsigned j = 0; j < s[k].ntop[l]; j++) {
                uint32_t v = s[k].top[l][j];
                if (!n || v > t1) { t2 = t1; t1 = v; s1 = (int)k; }
                else if (n == 1 || v > t2) t2 = v;
                n++;
            }
        }
        if (n >= 2) {
            volatile double top = (double)t1 / 1e6, second = (double)t2 / 1e6, line;
            line = 1.5 * second;
            line = line + P2_ED_ODD_S;
            if (top > line) {               /* out of its bin: the highest of its own second */
                unsigned at = lo_[l + 1];
                for (unsigned k = lo_[l]; k < lo_[l + 1]; k++)
                    if (a[k].slot == (unsigned)s1 && a[k].count) at = k;
                if (at < lo_[l + 1]) { a[at].count--; odd[l] = 1; odd_at[l] = at; kept[l]--; }
            }
        }
    }

    memset(&q, 0, sizeof q);
    q.a = a;
    q.w0 = lo_[0]; q.w1 = lo_[1]; q.l0 = lo_[1]; q.l1 = lo_[2]; q.i0 = lo_[2]; q.i1 = lo_[3]; q.f0 = lo_[3]; q.f1 = lo_[4];
    {
        volatile double per = e->field_s / e->reads, nb;
        nb = nearbyint(per / P2_ED_BIN_S);
        q.n = nb < 1 ? 1u : (uint32_t)nb;
    }
    for (unsigned k = q.w0; k < q.w1; k++) {
        int64_t kb = a[k].key & P2_ED_BIN_MAX;
        if (!a[k].count) continue;
        if (!have_first || kb < first) first = kb;
        if (!have_first || kb + (int64_t)q.n > hi_line) hi_line = kb + (int64_t)q.n;
        have_first = 1;
    }
    for (unsigned k = q.l0; k < q.l1; k++) {
        int64_t kb = a[k].key & P2_ED_BIN_MAX;
        if (!a[k].count) continue;
        if (!have_first || kb < first) first = kb;
        if (!have_first || kb + 1 > hi_line) hi_line = kb + 1;
        have_first = 1;
    }
    if (!have_first) goto done;             /* (30 samples and none kept: cannot be) */
    q.first = first; q.top = hi_line - first - 1;
    q.nwk = kept[P2_ED_MODEM] ? kept[P2_ED_MODEM] : 1; q.nlk = kept[P2_ED_LEAD] ? kept[P2_ED_LEAD] : 1;
    /* a wait's share: count / kept * raw / (raw waits + raw leads) / n; a lead's: count / kept * raw / (both) */
    q.cw = q.nlk * raw[P2_ED_MODEM];
    q.cl = q.nwk * raw[P2_ED_LEAD] * q.n;
    q.wide = !(mul_fits(q.nwk, q.nlk, &t) && mul_fits(t, raw[P2_ED_MODEM] + raw[P2_ED_LEAD], &t) && mul_fits(t, q.n, &q.dl));
    no_i = kept[P2_ED_INTERNET] == 0; no_f = kept[P2_ED_FIFO] == 0;
    if (!q.wide) {
        uint64_t ni = no_i ? 1 : kept[P2_ED_INTERNET], nf = no_f ? 1 : kept[P2_ED_FIFO];
        q.wide = !(mul_fits(ni, nf, &t) && mul_fits(t, q.dl, &t));
    }
    if (q.wide) {
        double both = (double)(raw[P2_ED_MODEM] + raw[P2_ED_LEAD]);
        q.dw = (double)raw[P2_ED_MODEM] / both / (double)q.n / (double)q.nwk;
        q.dlead = (double)raw[P2_ED_LEAD] / both / (double)q.nlk;
        e->st.wide++;
    }
    {
        int hi_have = 0, hf_have = 0;
        for (unsigned k = q.i0; k < q.i1; k++) if (a[k].count) { int64_t kb = a[k].key & P2_ED_BIN_MAX; if (!hi_have) imin = kb; imax = kb; hi_have = 1; }
        for (unsigned k = q.f0; k < q.f1; k++) if (a[k].count) { int64_t kb = a[k].key & P2_ED_BIN_MAX; if (!hf_have) fmin = kb; fmax = kb; hf_have = 1; }
    }
    lo = imin + fmin; hi = q.top + imax + fmax;
    while (lo < hi) {
        int64_t mid = (lo + hi) / 2;
        if (reaches(&q, mid, kept[P2_ED_MODEM], kept[P2_ED_LEAD], no_i ? 1 : kept[P2_ED_INTERNET], no_f ? 1 : kept[P2_ED_FIFO], no_i, no_f)) hi = mid;
        else lo = mid + 1;
    }
    b = (double)(first + lo) * P2_ED_BIN_S;
    b = b + e->up_s;
    if (raw[P2_ED_MODEM] + raw[P2_ED_LEAD] >= P2_ED_LOWER_SAMPLES) { e->floor_s = b; e->has_floor = 1; e->full = 1; }
    else if (delay >= 0 && delay != P2_ED_DROP) {
        if (!e->has_floor) {
            volatile double f = ((double)delay - 0.5) * (run_s != 0 ? run_s : e->field_s);
            f = f - P2_ED_BIN_S;
            e->floor_s = f; e->has_floor = 1;
        }
        if (e->floor_s > b) b = e->floor_s;
        if (!e->full) e->floor_s = b;
    }
    if (out) *out = b;
    got = 1;
done:
    for (unsigned l = 0; l < P2_ED_LEGS; l++)
        if (odd[l]) a[odd_at[l]].count++;
    return got;
}
