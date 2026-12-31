/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: Per player, the per-helper core. See p2_ls_edge.h. Every function names the lines of
 * Rudger's sbhelper.py (ebb1038cb) it follows; tests/p2/oracle_edge.py puts the two side by side, call for call. */
#include "p2_ls_edge.h"

#include <string.h>

#define W        (e->width)
#define BIT(s)   ((uint32_t)1 << (s))
#define NONE64   (-((int64_t)1 << 40))          /* _most's "no run yet" (h:5726) */
#define MINE_EMPTY INT32_MIN
#define LATE_FREE INT32_MIN
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MIN(a, b) ((a) < (b) ? (a) : (b))

static size_t up8(size_t n) { return (n + 7) & ~(size_t)7; }

static int rows_of(int rows)
{
    if (rows <= 0) rows = P2_EDGE_ROWS;
    if (rows < P2_EDGE_ROWS_MIN) rows = P2_EDGE_ROWS_MIN;
    if (rows > 0xFFF8) rows = 0xFFF8;
    return (rows + 7) & ~7;
}
static int nlate_of(int n) { return n <= 0 ? P2_EDGE_LATE : n > 0xFFFF ? 0xFFFF : n; }
static int nsched_of_cfg(int n) { return n <= 0 ? P2_EDGE_SCHED : n > 0xFFFF ? 0xFFFF : n < 8 ? 8 : n; }

size_t p2_edge_size(int seats, int nsrc, int width, int nh, int nlate, int rows, int nsched)
{
    size_t n;
    rows = rows_of(rows); nsched = nsched_of_cfg(nsched); nlate = nlate_of(nlate);
    if (nsrc < seats) nsrc = seats;
    if (nsrc > P2_EDGE_PORT - 1) nsrc = P2_EDGE_PORT - 1;
    if (nsrc > P2_EDGE_SRC_MAX) nsrc = P2_EDGE_SRC_MAX;
    if (nh < nsrc) nh = nsrc;
    n = up8(sizeof(p2_edge_ent_t) * (size_t)nsched);
    n += up8((size_t)rows * (size_t)seats * (size_t)width);
    n += up8(2 * (size_t)nsrc * ((size_t)rows / 8));
    n += up8(sizeof(int32_t) * (size_t)nlate);
    n += up8((size_t)nlate * (1 + (size_t)width));
    n += up8((size_t)P2_EDGE_MINE * (size_t)width);
    n += up8(sizeof(int32_t) * P2_EDGE_MINE);
    n += up8(sizeof(p2_edge_base_t) * (size_t)nsrc);
    n += up8(sizeof(int32_t) * (size_t)nh * (size_t)nsrc);
    return n;
}

static void append(p2_edge_t *e, int64_t frame, int seat, int delay);

static void end(p2_edge_t *e, int why) { if (!e->ended) e->ended = (uint8_t)why; }
int p2_edge_ended(const p2_edge_t *e) { return e->ended; }
static int held(const p2_edge_t *e) { return e->nsched - e->nfold; }
int p2_edge_sched_left(const p2_edge_t *e) { return (int)e->sched_max - held(e); }

void p2_edge_begin(p2_edge_t *e, void *mem, int seat, int seats, int delay, int host, int host_seat, int width,
                   double now, int nsrc, int nh, int nlate, int rows, int nsched)       /* h:5676 */
{
    uint8_t *m = (uint8_t *)mem;
    memset(e, 0, sizeof *e);
    e->rows = (uint16_t)rows_of(rows); e->sched_max = (uint16_t)nsched_of_cfg(nsched);
    if (nsrc < seats) nsrc = seats;
    if (nsrc > P2_EDGE_PORT - 1) nsrc = P2_EDGE_PORT - 1;
    if (nsrc > P2_EDGE_SRC_MAX) nsrc = P2_EDGE_SRC_MAX;
    if (nh < nsrc) nh = nsrc;
    if (nh > P2_EDGE_SRC_MAX) nh = P2_EDGE_SRC_MAX;
    e->seat = (uint8_t)seat; e->seats = (uint8_t)seats; e->nsrc = (uint8_t)nsrc; e->width = (uint8_t)width;
    e->is_host = host != 0; e->host_seat = (uint8_t)host_seat; e->base = (uint8_t)delay; e->nh = (uint8_t)nh;
    e->sched = (p2_edge_ent_t *)m;  m += up8(sizeof(p2_edge_ent_t) * e->sched_max);
    e->nlate = (uint16_t)nlate_of(nlate);
    e->pads = m;                    m += up8((size_t)e->rows * (size_t)seats * (size_t)width);
    e->has = m;                     m += up8(2 * (size_t)nsrc * (e->rows / 8));
    e->late_f = (int32_t *)m;       m += up8(sizeof(int32_t) * e->nlate);
    e->late_s = m; e->late_pad = m + e->nlate;
                                    m += up8((size_t)e->nlate * (1 + (size_t)width));
    e->mine = m;                    m += up8((size_t)P2_EDGE_MINE * (size_t)width);
    e->mine_run = (int32_t *)m;     m += up8(sizeof(int32_t) * P2_EDGE_MINE);
    e->past = (p2_edge_base_t *)m;  m += up8(sizeof(p2_edge_base_t) * (size_t)nsrc);
    memset(e->past, 0, sizeof(p2_edge_base_t) * (size_t)nsrc);
    e->peer_have = (int32_t *)m;
    for (int p = 0; p < seats; p++) e->past_port[p] = (int8_t)p;
    memset(e->has, 0, 2 * (size_t)nsrc * (e->rows / 8));
    for (int i = 0; i < e->nlate; i++) e->late_f[i] = LATE_FREE;
    for (int i = 0; i < P2_EDGE_MINE; i++) e->mine_run[i] = MINE_EMPTY;
    for (int s = 0; s < seats; s++) append(e, 0, s, delay);
    for (int s = 0; s < P2_EDGE_SRC_MAX; s++) e->have[s] = -1;
    e->t0 = now;
    e->last_run = -1;
    e->decided = -1;
    e->horizon = e->known = host ? P2_EDGE_AHEAD : 0;
    e->sent_upto = -1;
    e->sent_t = -1e9;
}

/* ---- the schedule's entries and each source's timeline (_timeline, h:5710) ---- */

static int64_t needed(const p2_edge_t *e);
static void let_go(p2_edge_t *e, int64_t low);
static void fold(p2_edge_t *e);
static int nsched_of(const p2_edge_t *e, int s);

/* An entry goes on the list; a drop cuts every entry of its seat at or past its frame, from the newest back. */
static void append(p2_edge_t *e, int64_t frame, int seat, int delay)
{
    p2_edge_ent_t *n;
    if (held(e) >= e->sched_max) { let_go(e, needed(e)); fold(e); }
    if (held(e) >= e->sched_max) { e->limits[P2_EDGE_LIM_SCHED]++; end(e, P2_EDGE_END_SCHED); return; }
    if (delay == P2_EDGE_DROP && seat < e->nsrc) {
        int i;
        for (i = held(e) - 1; i >= 0; i--) {
            p2_edge_ent_t *x = &e->sched[i];
            if (x->seat != seat || x->cut) continue;
            if ((int64_t)x->frame < frame) break;
            x->cut = 1;
        }
        if (i < 0 && !e->past[seat].n && seat >= e->seats && !(e->imp_cut >> seat & 1) && frame <= 0) e->imp_cut |= BIT(seat);
    }
    n = &e->sched[held(e)];
    e->nsched++;
    n->frame = (uint32_t)frame; n->seat = (uint8_t)seat; n->delay = (uint8_t)delay; n->cut = 0; n->pad_ = 0;
}

typedef struct {
    int     n;              /* entries in the timeline */
    int64_t frame;          /* the entry in force at f: its frame, delay and "most" */
    int     delay;
    int64_t most;
    int64_t last_frame;     /* the last entry */
    int     last_delay;
    int64_t max_drop;       /* the highest frame of a drop entry, or 0 */
    int     lone_drop0;     /* the timeline is exactly [(0, DROP)] */
} tl_t;

static void tl_take(tl_t *t, int64_t g, int d, int has_f, int64_t f, int64_t *pm, int *pd)
{
    int64_t most = NONE64;
    if (t->n && *pd != P2_EDGE_DROP) most = MAX(*pm, g - 1 - *pd);
    if (!t->n || !has_f || g <= f) { t->frame = g; t->delay = d; t->most = most; }
    t->last_frame = g; t->last_delay = d;
    if (d == P2_EDGE_DROP && g > t->max_drop) t->max_drop = g;
    t->n++;
    *pm = most; *pd = d;
}

/* Source s's timeline, read once: the entry at frame f (has_f 0: the last one). _at, h:5758. */
static void tl_scan(const p2_edge_t *e, int s, int has_f, int64_t f, tl_t *t)
{
    int64_t pm = NONE64;
    int pd = 0;
    memset(t, 0, sizeof *t);
    if (s < e->nsrc && e->past[s].n) {
        const p2_edge_base_t *b = &e->past[s];
        t->n = b->n; t->frame = t->last_frame = b->frame; t->delay = t->last_delay = pd = b->delay;
        t->most = pm = b->most == INT32_MIN ? NONE64 : b->most; t->max_drop = b->max_drop;
    } else if (s >= e->seats && !(e->imp_cut >> s & 1)) tl_take(t, 0, P2_EDGE_DROP, has_f, f, &pm, &pd);
    for (int i = 0; i < held(e); i++) {
        const p2_edge_ent_t *x = &e->sched[i];
        if (x->seat != s || x->cut) continue;
        tl_take(t, x->frame, x->delay, has_f, f, &pm, &pd);
    }
    t->lone_drop0 = t->n == 1 && t->last_frame == 0 && t->last_delay == P2_EDGE_DROP;
}

int p2_edge_delay_at(const p2_edge_t *e, int32_t f, int s)        /* h:5765 */
{
    tl_t t;
    tl_scan(e, s, 1, f, &t);
    return t.delay;
}

int p2_edge_dropped(const p2_edge_t *e, int32_t f, int s) { return p2_edge_delay_at(e, f, s) == P2_EDGE_DROP; }

int p2_edge_sample(const p2_edge_t *e, int32_t f, int s, int64_t *run)    /* h:5773 */
{
    tl_t t;
    tl_scan(e, s, 1, f, &t);
    if (t.delay == P2_EDGE_DROP) return 0;
    *run = MAX((int64_t)f - t.delay, t.most);
    return 1;
}

/* ports_at, h:5734; *last (if asked): the highest "last entry's frame" of any port's list */
static void ports_scan(const p2_edge_t *e, int has_f, int64_t f, int8_t *out, int64_t *last)
{
    int64_t lf[P2_EDGE_SEATS_MAX];
    for (int p = 0; p < e->seats; p++) { out[p] = e->past_port[p]; lf[p] = 0; }     /* (a folded one landed long ago) */
    for (int i = 0; i < held(e); i++) {
        const p2_edge_ent_t *x = &e->sched[i];
        int p = x->seat & ~P2_EDGE_PORT;
        if (!(x->seat & P2_EDGE_PORT) || p >= e->seats) continue;
        lf[p] = x->frame;
        if (!has_f || (int64_t)x->frame <= f) out[p] = x->delay < e->nsrc ? (int8_t)x->delay : (int8_t)-1;
    }
    if (last) {
        *last = 0;
        for (int p = 0; p < e->seats; p++) if (lf[p] > *last) *last = lf[p];
    }
}

void p2_edge_ports_at(const p2_edge_t *e, int has_f, int32_t f, int8_t *out) { ports_scan(e, has_f, f, out, NULL); }

int p2_edge_watching(const p2_edge_t *e, int s)           /* h:5846 */
{
    tl_t t;
    if (!(s >= e->seats && s < e->nsrc)) return 0;
    tl_scan(e, s, 0, 0, &t);
    return t.lone_drop0;
}

static int clampd(int d) { return MIN(P2_EDGE_DELAY_MAX, MAX(P2_EDGE_DELAY_MIN, d)); }

int p2_edge_gone(const p2_edge_t *e, int s)               /* h:5860 */
{
    return s < e->nsrc && p2_edge_dropped(e, MAX(e->horizon, e->next_rel), s) && !p2_edge_watching(e, s);
}

int32_t p2_edge_remap(p2_edge_t *e, const int8_t *ports, int n, const uint8_t *delays, uint32_t delays_in)   /* h:5739 */
{
    int8_t want[P2_EDGE_SEATS_MAX], now[P2_EDGE_SEATS_MAX];
    uint8_t fresh[P2_EDGE_SEATS_MAX];
    int nf = 0, same = 1;
    int64_t last, frame;
    for (int p = 0; p < e->seats; p++) want[p] = (int8_t)(p < n && ports[p] >= 0 && ports[p] < e->nsrc ? ports[p] : -1);
    ports_scan(e, 0, 0, now, &last);
    for (int p = 0; p < e->seats; p++) if (want[p] != now[p]) same = 0;
    if (same || e->cap_set) return -1;
    for (int p = 0; p < e->seats; p++) if (want[p] >= 0 && p2_edge_watching(e, want[p])) fresh[nf++] = (uint8_t)want[p];
    frame = MAX((int64_t)e->horizon, last + 1);
    for (int i = 0; i < nf; i++) {
        int s = fresh[i];
        append(e, frame, s, clampd(delays && (delays_in >> s & 1) ? delays[s] : e->base));
    }
    for (int p = 0; p < e->seats; p++)
        if (want[p] != now[p]) append(e, frame, P2_EDGE_PORT | p, want[p] < 0 ? P2_EDGE_NO_SRC : want[p]);
    return (int32_t)frame;
}

int32_t p2_edge_schedule(p2_edge_t *e, int32_t frame, int seat, int delay)        /* h:5780 */
{
    tl_t t;
    int64_t f = frame;
    if (seat < 0 || seat >= e->nsrc) return -1;
    tl_scan(e, seat, 0, 0, &t);
    delay = clampd(delay);
    if (e->horizon > f) f = e->horizon;
    if (t.last_frame + 1 > f) f = t.last_frame + 1;
    append(e, f, seat, delay);
    return (int32_t)f;
}

int p2_edge_last_delay(const p2_edge_t *e, int seat)      /* h:5795 */
{
    tl_t t;
    tl_scan(e, seat, 0, 0, &t);
    return t.last_delay;
}

int32_t p2_edge_lower(p2_edge_t *e, int seat, int delay)  /* h:5787 */
{
    int32_t first = p2_edge_schedule(e, e->horizon, seat, p2_edge_last_delay(e, seat) - 1);
    int i = 0;
    for (int d = p2_edge_last_delay(e, seat) - 1; d > delay - 1; d--, i++) p2_edge_schedule(e, first + 2 * (i + 1), seat, d);
    return first;
}

int p2_edge_start(p2_edge_t *e, int seat, int delay)      /* h:5799 */
{
    tl_t t;
    tl_scan(e, seat, 1, 0, &t);
    if (e->decided >= 0 || e->sent_upto >= 0 || e->sent_t > -1e9 || t.n != 1) return 0;
    delay = clampd(delay);
    if (delay != t.delay) append(e, 0, seat, delay);
    return 1;
}

static int32_t *ph(const p2_edge_t *e, int helper) { return e->peer_have + (size_t)helper * e->nsrc; }

/* ---- the pads held ---- */

static size_t slot(const p2_edge_t *e, int32_t f) { return (uint32_t)f % e->rows; }
static uint8_t *bits_at(const p2_edge_t *e, int s, int sync, size_t k)
{
    return &e->has[((size_t)s * 2 + (size_t)sync) * (e->rows / 8) + k / 8];
}
static int pad_in(const p2_edge_t *e, int s, int64_t f)
{
    size_t k;
    if (f < e->low || f >= (int64_t)e->low + e->rows) return 0;
    k = slot(e, (int32_t)f);
    return *bits_at(e, s, 0, k) >> (k % 8) & 1;
}
static int pad_sync(const p2_edge_t *e, int s, int64_t f)         /* a pad held is the sync word */
{
    size_t k = slot(e, (int32_t)f);
    return *bits_at(e, s, 1, k) >> (k % 8) & 1;
}
/* Who holds the ports at frame f, a frame under `known`. What was read stays true: a change lands at or past `known`. */
static const int8_t *ports_of(p2_edge_t *e, int64_t f)
{
    if (f < e->map_a || f >= e->map_b) {
        int64_t a = 0, b = e->known;
        ports_scan(e, 1, f, e->map, NULL);
        for (int i = 0; i < held(e); i++) {
            const p2_edge_ent_t *x = &e->sched[i];
            if (!(x->seat & P2_EDGE_PORT)) continue;
            if ((int64_t)x->frame <= f) { if (x->frame > a) a = x->frame; } else if (x->frame < b) b = x->frame;
        }
        e->map_a = (int32_t)a; e->map_b = (int32_t)b;
    }
    return e->map;
}
static uint8_t *cell(const p2_edge_t *e, int64_t f, int port)
{
    return e->pads + (slot(e, (int32_t)f) * e->seats + (size_t)port) * W;
}
/* A pad that is held: of a source that plays no port at f idle or the sync word. */
static const uint8_t *pad_at(p2_edge_t *e, int s, int64_t f)
{
    static const uint8_t idle[P2_EDGE_W_MAX], sync[P2_EDGE_W_MAX] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    if (f < e->known) {
        const int8_t *at = ports_of(e, f);
        for (int p = 0; p < e->seats; p++) if (at[p] == s) return cell(e, f, p);
    } else
        for (int i = 0; i < e->nlate; i++) if (e->late_f[i] == f && e->late_s[i] == s) return e->late_pad + (size_t)i * W;
    return pad_sync(e, s, f) ? sync : idle;
}
static void to_ports(p2_edge_t *e, int s, int64_t f, const uint8_t *pad)
{
    const int8_t *at = ports_of(e, f);
    for (int p = 0; p < e->seats; p++) if (at[p] == s) memcpy(cell(e, f, p), pad, W);
}
/* The horizon rose, every entry under it in: the pads that waited for it go where they play. */
static void settle(p2_edge_t *e)
{
    if (e->horizon <= e->known) return;
    e->known = e->horizon;
    for (int i = 0; e->late_n && i < e->nlate; i++) {
        if (e->late_f[i] == LATE_FREE || e->late_f[i] >= e->known) continue;
        if (pad_in(e, e->late_s[i], e->late_f[i])) to_ports(e, e->late_s[i], e->late_f[i], e->late_pad + (size_t)i * W);
        e->late_f[i] = LATE_FREE;
        e->late_n--;
    }
}

int p2_edge_has(const p2_edge_t *e, int s, int32_t f) { return pad_in(e, s, f); }

int p2_edge_held(p2_edge_t *e, int s, uint32_t *sum)
{
    int n = 0;
    *sum = 0;
    for (int64_t g = e->low; g < (int64_t)e->low + e->rows; g++)
        if (pad_in(e, s, g)) {
            const uint8_t *p = pad_at(e, s, g);
            uint32_t v = 0;
            for (int i = 0; i < W; i++) v += (uint32_t)(i + 1) * p[i];
            *sum += (uint32_t)(g + 1) * (v + 1);
            n++;
        }
    return n;
}

static int all_ff(const uint8_t *p, int w) { for (int i = 0; i < w; i++) if (p[i] != 0xFF) return 0; return 1; }

/* No pad is held for a frame below `low` from here on. */
static void let_go(p2_edge_t *e, int64_t low)
{
    while (e->low < low) {
        size_t k = slot(e, e->low);
        for (int s = 0; s < e->nsrc; s++) *bits_at(e, s, 0, k) &= (uint8_t)~(1u << (k % 8));
        e->low++;
    }
}
static void put(p2_edge_t *e, int s, int64_t f, const uint8_t *pad)      /* _put, h:5922 */
{
    size_t k;
    int sync;
    if (!(e->have[s] < f && f < (int64_t)MAX(e->horizon, e->next_rel) + P2_EDGE_FAR)) return;
    if (f < e->low) return;
    /* past the rows: what is kept only for a helper not heard of late makes room. A pad the game needs by now then ends
     * this console's game; one further ahead is only not kept (the helper keeps it; here its sender repeats it) */
    if (f >= (int64_t)e->low + e->rows && f - e->rows < needed(e)) let_go(e, f - e->rows + 1);
    if (f >= (int64_t)e->low + e->rows) {
        e->limits[P2_EDGE_LIM_ROWS]++;
        if (f <= (int64_t)MAX(e->horizon, e->next_rel)) end(e, P2_EDGE_END_FRAMES);
        return;
    }
    if (pad_in(e, s, f)) return;                /* setdefault */
    if (f < e->known) to_ports(e, s, f, pad);
    else {
        int i = 0;
        if (e->late_n == e->nlate) { e->limits[P2_EDGE_LIM_LATE]++; return; }
        while (e->late_f[i] != LATE_FREE) i++;
        e->late_f[i] = (int32_t)f; e->late_s[i] = (uint8_t)s;
        memcpy(e->late_pad + (size_t)i * W, pad, W);
        e->late_n++;
    }
    k = slot(e, (int32_t)f);
    sync = all_ff(pad, W);
    *bits_at(e, s, 0, k) |= (uint8_t)(1u << (k % 8));
    *bits_at(e, s, 1, k) = (uint8_t)((*bits_at(e, s, 1, k) & ~(1u << (k % 8))) | (unsigned)sync << (k % 8));
}

static void fill(p2_edge_t *e)            /* _fill, h:5926 */
{
    int64_t lim = MAX(e->horizon, e->next_rel);
    for (int s = 0; s < e->nsrc; s++)
        for (;;) {
            int64_t f = (int64_t)e->have[s] + 1;
            if (pad_in(e, s, f) || (f < lim && p2_edge_dropped(e, (int32_t)f, s))) e->have[s] = (int32_t)f;
            else break;
        }
}

int32_t p2_edge_drop(p2_edge_t *e, int seat)              /* h:5808 */
{
    int64_t x = e->have[seat];
    for (int i = 0; i < e->peer_n; i++) if (ph(e, e->peer_order[i])[seat] > x) x = ph(e, e->peer_order[i])[seat];
    x++;
    append(e, x, seat, P2_EDGE_DROP);
    fill(e);
    return (int32_t)x;
}

int32_t p2_edge_last_words(p2_edge_t *e, int32_t *first, uint8_t *pads, uint8_t *has, int *n)       /* h:5815 */
{
    int64_t f = -1, most = MIN(255, P2_EDGE_BODY / W);
    int k = 0;
    for (int i = 0; i < e->peer_n; i++) {
        int32_t v = ph(e, e->peer_order[i])[e->seat];
        if (!i || v < f) f = v;
    }
    f++;
    if ((int64_t)e->decided - most + 1 > f) f = (int64_t)e->decided - most + 1;
    while (f <= e->decided && !pad_in(e, e->seat, f)) f++;
    *first = (int32_t)f;
    for (int64_t g = f; g <= e->decided; g++, k++) {
        has[k] = (uint8_t)pad_in(e, e->seat, g);
        if (has[k]) memcpy(pads + (size_t)k * W, pad_at(e, e->seat, g), W);
        else memset(pads + (size_t)k * W, 0, W);
    }
    *n = k;
    return e->decided;
}

int32_t p2_edge_leave(p2_edge_t *e, int seat, int32_t last, int32_t first, const uint8_t *pads, int n)    /* h:5825 */
{
    int64_t held;
    if (!(seat >= 0 && seat < e->nsrc) || p2_edge_gone(e, seat) || p2_edge_watching(e, seat)) return -1;
    held = e->have[seat];
    for (int i = 0; i < e->peer_n; i++) if (ph(e, e->peer_order[i])[seat] > held) held = ph(e, e->peer_order[i])[seat];
    if (!(MAX(held, -1) <= last && last < e->horizon) || first > e->have[seat] + 1 ||
        (n ? (int64_t)first + n - 1 != last : e->have[seat] != last)) return -1;
    for (int i = 0; i < n; i++) put(e, seat, (int64_t)first + i, pads + (size_t)i * W);
    fill(e);
    append(e, (int64_t)last + 1, seat, P2_EDGE_DROP);
    fill(e);
    return last + 1;
}

int32_t p2_edge_join(p2_edge_t *e, int seat, int delay, double now)       /* h:5841 */
{
    if (seat >= 0 && seat < P2_EDGE_SRC_MAX) { e->heard[seat] = now; e->heard_in |= BIT(seat); }
    return p2_edge_schedule(e, e->horizon, seat, delay);
}

int p2_edge_dropped_at(const p2_edge_t *e, int s, int32_t *frame)         /* h:5850 */
{
    tl_t t;
    if (!p2_edge_gone(e, s)) return 0;
    tl_scan(e, s, 0, 0, &t);
    *frame = (int32_t)t.last_frame;
    return 1;
}

int p2_edge_cut_off(const p2_edge_t *e, double now)       /* h:5854 */
{
    int s = e->seat;
    return e->cut_set && now - e->cut_t >= P2_EDGE_LOST_S && s < e->nsrc && (e->peer_in >> e->host_seat & 1) &&
           ph(e, e->host_seat)[s] >= 0 && !p2_edge_watching(e, s);
}

int p2_edge_not_run(const p2_edge_t *e, uint8_t *first, int *nfirst, uint8_t *seats)      /* h:5863 */
{
    int n = 0;
    *nfirst = 0;
    for (int s = 0; s < e->seats; s++) {
        int64_t r;
        if (p2_edge_gone(e, s)) continue;
        seats[n++] = (uint8_t)s;
        if (p2_edge_sample(e, MAX(e->have[s], 0), s, &r) && r < 0) first[(*nfirst)++] = (uint8_t)s;
    }
    return n;
}

/* ---- our console ---- */

static size_t mine_at(int64_t run) { return (size_t)((uint32_t)run % P2_EDGE_MINE); }
static void mine_set(p2_edge_t *e, int32_t run, const uint8_t *pad)       /* self.mine[run] = pad */
{
    e->mine_run[mine_at(run)] = run;
    memcpy(e->mine + mine_at(run) * W, pad, W);
}
static const uint8_t *mine_get(const p2_edge_t *e, int64_t run)
{
    return run >= 0 && run <= INT32_MAX && e->mine_run[mine_at(run)] == (int32_t)run ? e->mine + mine_at(run) * W : NULL;
}
static void mine_below(p2_edge_t *e, int64_t run)         /* del every run under it */
{
    for (int k = 0; k < P2_EDGE_MINE; k++) if (e->mine_run[k] < run) e->mine_run[k] = MINE_EMPTY;
}
int p2_edge_mine(const p2_edge_t *e, int32_t *lo, int32_t *hi)
{
    int n = 0;
    *lo = *hi = 0;
    for (int k = 0; k < P2_EDGE_MINE; k++) if (e->mine_run[k] != MINE_EMPTY && (!n++ || e->mine_run[k] > *hi)) *hi = e->mine_run[k];
    *lo = *hi;
    n = 0;
    for (int k = 0; k < P2_EDGE_MINE; k++) {
        int32_t r = e->mine_run[k];
        if (r == MINE_EMPTY || r < *hi - 2 * P2_EDGE_DELAY_MAX) continue;
        if (r < *lo) *lo = r;
        n++;
    }
    return n;
}

static int64_t catch_up(p2_edge_t *e, int64_t f, int64_t r)      /* _catch_up, h:5910 */
{
    int64_t q = (int64_t)e->last_run + 1;
    const uint8_t *p;
    if (r <= q || e->last_run < 0) { e->behind_set = 0; return r; }
    if (!e->behind_set) { e->behind_set = 1; e->behind = (int32_t)f; }
    if (f - e->behind >= P2_EDGE_CATCH_RUNS && W != P2_EDGE_TRANSPORT) return r;
    p = mine_get(e, q);
    return !p || !memcmp(p, e->last_own, W) ? q + 1 : q;
}

static void decide(p2_edge_t *e)          /* _decide, h:5889 */
{
    static const uint8_t zero[P2_EDGE_W_MAX];
    while (e->seat < e->nsrc && e->decided + 1 < e->horizon) {
        int64_t f = (int64_t)e->decided + 1, r;
        if (!p2_edge_sample(e, (int32_t)f, e->seat, &r)) {      /* dropped: every helper plays it idle */
            e->decided = (int32_t)f; e->last_run = -1;
            continue;
        }
        if (f - e->floor_ < r) r = f - e->floor_;             /* a run already played: its pad again */
        if (r >= e->own_next) break;
        r = catch_up(e, f, r);
        if (r >= 0) {
            const uint8_t *p = mine_get(e, r);
            e->last_run = (int32_t)r;
            if (p) memcpy(e->last_own, p, W);                   /* a run its console skipped: the pad before */
            mine_below(e, r);
        }
        put(e, e->seat, f, r >= 0 ? e->last_own : zero);
        e->decided = (int32_t)f;
    }
    fill(e);
}

void p2_edge_own(p2_edge_t *e, int32_t run, const uint8_t *pad)   /* h:5869 */
{
    if (e->ended) return;
    if (run + 1 > e->own_next) e->own_next = run + 1;
    if (e->is_host) {                   /* whether or not a port plays the host's console */
        if (e->own_next + P2_EDGE_AHEAD > e->horizon) e->horizon = e->own_next + P2_EDGE_AHEAD;
        if (e->cap_set && e->cap < e->horizon) e->horizon = e->cap;
        settle(e);
        fill(e);
    }
    if (e->seat >= e->nsrc) return;     /* a watcher that is no source: its pad is never played */
    mine_set(e, run, pad);
    decide(e);
}

void p2_edge_hold(p2_edge_t *e, int32_t frame)            /* h:5884 */
{
    e->cap = e->cap_set ? MIN(e->cap, frame) : frame;
    e->cap_set = 1;
    if (e->cap < e->horizon) e->horizon = e->cap;
}

/* ---- who is there ---- */

static int live(const p2_edge_t *e, double now, uint8_t *out)             /* _live, h:5937 */
{
    int n = 0;
    for (int i = 0; i < e->peer_n; i++) {
        int s = e->peer_order[i];
        if (s != e->seat && !p2_edge_gone(e, s) && now - ((e->heard_in >> s & 1) ? e->heard[s] : -1e9) < P2_EDGE_LOST_S)
            out[n++] = (uint8_t)s;
    }
    return n;
}

static int waits_for_none(const p2_edge_t *e, int s) { return s >= e->nsrc || p2_edge_watching(e, s); }   /* h:5941 */

static int32_t ph_min(const p2_edge_t *e, int helper)
{
    int32_t m = ph(e, helper)[0];
    for (int s = 1; s < e->nsrc; s++) if (ph(e, helper)[s] < m) m = ph(e, helper)[s];
    return m;
}

/* EDGE_WATCH_FAR, or less where fewer rows are held: a watching console goes back to the room before the pads it
 * lacks are let go */
static int64_t watch_far(const p2_edge_t *e)
{
    int64_t room = (int64_t)e->rows - P2_EDGE_AHEAD_MOST;
    return room < P2_EDGE_WATCH_FAR ? room : P2_EDGE_WATCH_FAR;
}

int p2_edge_too_far(const p2_edge_t *e, int s)            /* h:5945 */
{
    return s >= 0 && s < P2_EDGE_SRC_MAX && (e->peer_in >> s & 1) && waits_for_none(e, s) &&
           (int64_t)e->next_rel - ph_min(e, s) > watch_far(e);
}

static int64_t needed(const p2_edge_t *e)
{
    uint8_t lv[P2_EDGE_SRC_MAX];
    int n = live(e, e->sent_t, lv);
    int64_t low = e->next_rel;
    for (int i = 0; i < n; i++)
        if (!p2_edge_too_far(e, lv[i]) && (int64_t)ph_min(e, lv[i]) + 1 < low) low = (int64_t)ph_min(e, lv[i]) + 1;
    return low;
}

/* The oldest entries that landed under `low` go into their source's or port's state. The host keeps what a helper in
 * the game has not said it holds; with half the room taken it waits only for those heard of late. */
static void fold(p2_edge_t *e)
{
    int most = held(e), k = 0;
    if (!most || (int64_t)e->sched[0].frame > e->low) return;
    if (e->is_host) {
        uint8_t lv[P2_EDGE_SRC_MAX];
        int n = 0;
        if (2 * most > e->sched_max) n = live(e, e->sent_t, lv);
        else for (int s = 0; s < e->nh; s++) if (s != e->seat && !p2_edge_gone(e, s)) lv[n++] = (uint8_t)s;
        for (int i = 0; i < n; i++)
            if (!p2_edge_too_far(e, lv[i]) && nsched_of(e, lv[i]) - e->nfold < most) most = nsched_of(e, lv[i]) - e->nfold;
    }
    for (; k < most && (int64_t)e->sched[k].frame <= e->low; k++) {
        const p2_edge_ent_t *x = &e->sched[k];
        int s = x->seat, p = s & ~P2_EDGE_PORT;
        if (s & P2_EDGE_PORT) { if (p < e->seats) e->past_port[p] = x->delay < e->nsrc ? (int8_t)x->delay : (int8_t)-1; }
        else if (s < e->nsrc && !x->cut) {
            p2_edge_base_t *b = &e->past[s];
            tl_t t;
            int64_t pm;
            int pd;
            memset(&t, 0, sizeof t);
            if (!b->n && s >= e->seats && !(e->imp_cut >> s & 1)) { b->n = 1; b->delay = P2_EDGE_DROP; b->most = INT32_MIN; }
            t.n = b->n; t.max_drop = b->max_drop;
            pm = b->most == INT32_MIN ? NONE64 : b->most; pd = b->delay;
            tl_take(&t, x->frame, x->delay, 0, 0, &pm, &pd);
            b->n = (uint8_t)MIN(t.n, 2); b->frame = (int32_t)x->frame; b->delay = x->delay;
            b->most = pm < INT32_MIN + 1 ? INT32_MIN : (int32_t)pm; b->max_drop = (int32_t)t.max_drop;
        }
    }
    if (k <= 0) return;
    e->nfold = (uint16_t)(e->nfold + k);
    memmove(e->sched, e->sched + k, (size_t)held(e) * sizeof *e->sched);
}

static int nsched_of(const p2_edge_t *e, int s) { return (e->peer_nsched_in >> s & 1) ? e->peer_nsched[s] : 0; }

static int together(const p2_edge_t *e, const uint8_t *lv, int n, uint8_t *out)    /* _together, h:5950 */
{
    uint32_t of = 0;
    int nof = 0, k = 0, first = 1;
    int64_t low = 0, sched = 0;
    if (e->seat >= e->nsrc || n < 2) { memcpy(out, lv, (size_t)n); return n; }
    for (int i = 0; i < n; i++) if (!waits_for_none(e, lv[i])) { of |= BIT(lv[i]); nof++; }
    for (int i = 0; i < n; i++) {
        int64_t v;
        if (nof && !(of >> lv[i] & 1)) continue;
        v = ph(e, lv[i])[e->seat];
        if (first || (nof ? v < low : v > low)) low = v;
        first = 0;
    }
    first = 1;
    for (int i = 0; i < n; i++)
        if (of >> lv[i] & 1) {
            int v = nsched_of(e, lv[i]);
            if (first || v < sched) sched = v;
            first = 0;
        }
    for (int i = 0; i < n; i++) {
        int s = lv[i];
        if ((of >> s & 1) || (ph(e, s)[e->seat] >= low - P2_EDGE_NEAR && (!e->is_host || nsched_of(e, s) >= sched - P2_EDGE_NEAR)))
            out[k++] = (uint8_t)s;
    }
    return k;
}

/* ---- D_LS_EDGE ---- */

static uint8_t *w32(uint8_t *o, uint32_t v) { o[0] = (uint8_t)(v >> 24); o[1] = (uint8_t)(v >> 16); o[2] = (uint8_t)(v >> 8); o[3] = (uint8_t)v; return o + 4; }
static uint8_t *w16(uint8_t *o, uint32_t v) { o[0] = (uint8_t)(v >> 8); o[1] = (uint8_t)v; return o + 2; }
static uint32_t r32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t r16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }

/* _message and edge_pack in one (h:5988, h:5622): what goes to `lv`, as much as the body holds, the oldest first */
static int message(p2_edge_t *e, const uint8_t *lv, int n, const p2_edge_pass_t *passed, int npassed, uint8_t *out)
{
    int64_t first = 0, f;
    int s0 = 0, nsch, room, most, npads = 0, nrel = 0, taken = 0;
    uint8_t *o = out, *cnt;
    if (n && e->seat < e->nsrc) {
        first = ph(e, lv[0])[e->seat];
        for (int i = 1; i < n; i++) if (ph(e, lv[i])[e->seat] < first) first = ph(e, lv[i])[e->seat];
        first++;
    } else if (e->seat < e->nsrc) {     /* nobody heard */
        int any_gone = 0, all = 1;
        for (int i = 0; i < e->peer_n; i++) {
            int s = e->peer_order[i], g = p2_edge_gone(e, s);
            any_gone |= g;
            if (!(g || s == e->seat || p2_edge_watching(e, s))) all = 0;
        }
        if (any_gone && all) first = (int64_t)e->decided + 1;
        else {
            first = (int64_t)e->decided + 1;
            for (int64_t g = e->low; g < (int64_t)e->low + e->rows; g++)
                if (pad_in(e, e->seat, g)) { first = g; break; }
        }
    }
    if (first > (int64_t)e->decided + 1) first = (int64_t)e->decided + 1;
    if (first < 0) first = 0;
    if (e->is_host) {
        s0 = e->nsched;
        for (int i = 0; i < n; i++) if (!i || nsched_of(e, lv[i]) < s0) s0 = nsched_of(e, lv[i]);
    }
    if (e->is_host && s0 < e->nfold) s0 = e->nfold;       /* a helper long silent: it finds itself cut off */
    nsch = e->is_host ? MIN(64, MAX(0, e->nsched - s0)) : 0;
    room = P2_EDGE_BODY - 18 - 4 * e->nsrc - 6 * nsch;
    most = room < 0 ? -1 : MIN(255, room / W);
    e->sent_new = 0;
    f = first;
    if (e->seat < e->nsrc) {
        while (first <= e->decided && !pad_in(e, e->seat, first)) first++;      /* our dropped frames */
        f = first;
        while (f <= e->decided && pad_in(e, e->seat, f) && npads < most) {
            e->sent_new += f > e->sent_upto;
            f++; npads++;
        }
    }
    *o++ = e->seat; o = w32(o, (uint32_t)first); *o++ = (uint8_t)npads;
    for (int i = 0; i < npads; i++) { memcpy(o, pad_at(e, e->seat, first + i), W); o += W; }
    for (int s = 0; s < e->nsrc; s++) o = w32(o, (uint32_t)e->have[s]);
    o = w32(o, (uint32_t)e->horizon);
    {
        uint32_t b = P2_EDGE_NO_BUDGET;
        if (e->budget_set) {
            double ms = e->budget * 1000;
            b = ms >= P2_EDGE_NO_BUDGET - 1 ? P2_EDGE_NO_BUDGET - 1 : (uint32_t)(int32_t)ms;
        }
        o = w16(o, b);
    }
    o = w16(o, e->nsched); o = w16(o, (uint32_t)s0); *o++ = (uint8_t)nsch;
    for (int i = 0; i < nsch; i++) {
        const p2_edge_ent_t *x = &e->sched[s0 - e->nfold + i];
        o = w32(o, x->frame); *o++ = x->seat; *o++ = x->delay;
    }
    cnt = o++;
    room -= npads * W;
    /* a dropped seat's last pads, to whoever lacks them; then what the host passes on */
    for (int s = 0; s < e->nsrc && taken < 255; s++) {
        tl_t t;
        int64_t rf = 0;
        int need = 0, rn = 0, k;
        if (s == e->seat || !p2_edge_gone(e, s)) continue;
        tl_scan(e, s, 0, 0, &t);
        for (int i = 0; i < n; i++) {
            int64_t v = ph(e, lv[i])[s];
            if (v < t.last_frame - 1 && (!need || v < rf)) { rf = v; need = 1; }
        }
        if (!need) continue;
        rf++;
        while (rf + rn < t.last_frame && pad_in(e, s, rf + rn) && rn < 255) rn++;
        if (!rn) continue;
        taken++;
        k = room - 6 < 0 ? -1 : MIN(rn, (room - 6) / W);
        if (k > 0) {
            *o++ = (uint8_t)s; o = w32(o, (uint32_t)rf); *o++ = (uint8_t)k;
            for (int i = 0; i < k; i++) { memcpy(o, pad_at(e, s, rf + i), W); o += W; }
            room -= 6 + k * W;
            nrel++;
        }
    }
    for (int j = 0; j < npassed && taken < 255; j++, taken++) {
        int k = room - 6 < 0 ? -1 : MIN((int)passed[j].n, (room - 6) / W);
        if (k > 0) {
            *o++ = passed[j].s; o = w32(o, passed[j].first); *o++ = (uint8_t)k;
            if (passed[j].pads) memcpy(o, passed[j].pads, (size_t)k * W);
            else for (int i = 0; i < k; i++) memcpy(o + (size_t)i * W, pad_at(e, passed[j].s, (int64_t)passed[j].first + i), W);
            o += (size_t)k * W;
            room -= 6 + k * W;
            nrel++;
        }
    }
    *cnt = (uint8_t)nrel;
    return (int)(o - out);
}

int p2_edge_laggard(p2_edge_t *e, double now, int *to, uint8_t *out)      /* laggards, h:5961 */
{
    if (e->ended) return 0;
    uint8_t lv[P2_EDGE_SRC_MAX], near[P2_EDGE_SRC_MAX];
    int n = live(e, now, lv), k = together(e, lv, n, near);
    if (k >= n) return 0;
    for (int i = 0; i < n; i++) {
        int s = lv[i], in = 0, len;
        int32_t keep;
        for (int j = 0; j < k; j++) if (near[j] == s) in = 1;
        if (in || p2_edge_too_far(e, s) || !(now - ((e->apart_in >> s & 1) ? e->apart[s] : -1e9) >= P2_EDGE_RESEND_S)) continue;
        e->apart[s] = now; e->apart_in |= BIT(s);
        keep = e->sent_new;
        len = message(e, &lv[i], 1, NULL, 0, out);
        e->sent_new = keep;
        *to = s;
        return len;
    }
    return 0;
}

int p2_edge_send(p2_edge_t *e, double now, uint8_t *out)  /* h:5973 */
{
    if (e->ended) return 0;
    uint8_t lv[P2_EDGE_SRC_MAX], tg[P2_EDGE_SRC_MAX];
    int n = live(e, now, lv), k = together(e, lv, n, tg), len;
    int fresh = e->decided > e->sent_upto || e->nsched != e->sent_sched;
    if (!fresh && now - e->sent_t < P2_EDGE_RESEND_S) return 0;
    len = message(e, tg, k, NULL, 0, out);
    e->sent_upto = e->decided; e->sent_t = now; e->sent_sched = e->nsched;
    return len;
}

int p2_edge_send_via(p2_edge_t *e, double now, const p2_edge_pass_t *passed, int npassed, uint8_t *out)   /* h:5984 */
{
    if (e->ended) return 0;
    uint8_t lv[P2_EDGE_SRC_MAX], tg[P2_EDGE_SRC_MAX];
    int n = live(e, now, lv), k = together(e, lv, n, tg);
    return message(e, tg, k, passed, npassed, out);
}

int p2_edge_receive(p2_edge_t *e, const uint8_t *data, size_t n, double now, const uint8_t **tail, size_t *tail_n)   /* h:6037 */
{
    if (e->ended) return -1;
    size_t o, o_pads, o_have, o_sched, o_relay;
    int s, npads, k, nrelay;
    uint32_t first, horizon, budget, nsched, s0;
    /* edge_unpack, h:5639: anything short is no D_LS_EDGE */
    if (n < 6) return -1;
    s = data[0]; first = r32(data + 1); npads = data[5];
    o_pads = 6;
    o = o_pads + (size_t)npads * W;
    o_have = o;
    if (o + 4 * (size_t)e->nsrc + 11 > n) return -1;
    o += 4 * (size_t)e->nsrc;
    horizon = r32(data + o); budget = r16(data + o + 4); nsched = r16(data + o + 6); s0 = r16(data + o + 8); k = data[o + 10];
    o += 11;
    o_sched = o;
    o += 6 * (size_t)k;
    if (o >= n) return -1;
    nrelay = data[o++];
    o_relay = o;
    for (int i = 0; i < nrelay; i++) {
        if (o + 6 > n) return -1;
        o += 6 + (size_t)data[o + 5] * W;
    }
    if (o > n) return -1;
    if (s >= P2_EDGE_SRC_MAX || s >= e->nh) return -1;         /* not a helper of this session (the caller's check) */

    e->heard[s] = now; e->heard_in |= BIT(s);
    e->words |= BIT(s);
    e->rx_size[s] = (uint16_t)n;
    if (!(e->peer_in >> s & 1)) {
        e->peer_in |= BIT(s);
        e->peer_order[e->peer_n++] = (uint8_t)s;
        for (int x = 0; x < e->nsrc; x++) ph(e, s)[x] = -1;
    }
    for (int x = 0; x < e->nsrc; x++) {
        int32_t v = (int32_t)r32(data + o_have + 4 * (size_t)x);
        if (v > ph(e, s)[x]) ph(e, s)[x] = v;
    }
    if (!(e->peer_nsched_in >> s & 1) || nsched > e->peer_nsched[s]) e->peer_nsched[s] = (uint16_t)nsched;
    e->peer_nsched_in |= BIT(s);
    if (s < e->nsrc) {
        if (budget == P2_EDGE_NO_BUDGET) e->budget_in &= ~BIT(s);
        else { e->budget_in |= BIT(s); e->budgets[s] = budget / 1000.0; }
    }
    if (s == e->host_seat) {
        if (s0 <= e->nsched) e->cut_set = 0;
        else if (!e->cut_set) { e->cut_set = 1; e->cut_t = now; }
    }
    if (s == e->host_seat && !e->is_host && s0 <= e->nsched) {
        for (int i = 0; i < k; i++)
            if (s0 + (uint32_t)i >= e->nsched) {
                const uint8_t *q = data + o_sched + 6 * (size_t)i;
                append(e, r32(q), q[4], q[5]);
            }
        /* the horizon only with every entry the host had: none of them can land under it */
        if (e->nsched >= nsched && (int64_t)horizon > e->horizon) { e->horizon = (int32_t)horizon; settle(e); }
    }
    if (s < e->nsrc && s != e->seat)
        for (int i = 0; i < npads; i++) put(e, s, (int64_t)first + i, data + o_pads + (size_t)i * W);
    o = o_relay;
    for (int i = 0; i < nrelay; i++) {
        int rs = data[o], rn = data[o + 5];
        int64_t rf = r32(data + o + 1);
        if (rs < e->nsrc && rs != e->seat) {
            tl_t t;
            int m = rn;
            tl_scan(e, rs, 0, 0, &t);
            if (!(s == e->host_seat && t.last_delay != P2_EDGE_DROP)) {
                int64_t lim = t.max_drop - rf;
                m = lim < 0 ? 0 : lim < rn ? (int)lim : rn;
            }
            for (int j = 0; j < m; j++) put(e, rs, rf + j, data + o + 6 + (size_t)j * W);
        }
        o += 6 + (size_t)rn * W;
    }
    decide(e);
    if (tail) { *tail = data + o; *tail_n = n - o; }
    return 0;
}

int32_t p2_edge_waiting(const p2_edge_t *e, uint8_t *srcs, int *n)        /* h:6071 */
{
    int32_t f = e->next_rel, lim = e->cap_set ? MIN(e->horizon, e->cap) : e->horizon;
    if (f >= lim) { *n = -1; return f; }
    *n = 0;
    for (int s = 0; s < e->nsrc; s++) if (!p2_edge_dropped(e, f, s) && !pad_in(e, s, f)) srcs[(*n)++] = (uint8_t)s;
    return f;
}

int32_t p2_edge_release(p2_edge_t *e, uint8_t *row)       /* h:6080 */
{
    if (e->ended) return -1;
    if (e->next_rel < e->horizon && (!e->cap_set || e->next_rel < e->cap)) {
        int32_t f = e->next_rel;
        uint32_t there = 0, on_port = 0;
        int8_t ports[P2_EDGE_SEATS_MAX];
        int s, any_sync = 0, all_sync = 1, other = 0;
        for (s = 0; s < e->nsrc; s++) {
            if (p2_edge_dropped(e, f, s)) continue;
            if (!pad_in(e, s, f)) break;
            there |= BIT(s);
        }
        if (s == e->nsrc) {
            ports_scan(e, 1, f, ports, NULL);
            for (int p = 0; p < e->seats; p++) {
                int src = ports[p];
                if (src >= 0) on_port |= BIT(src);
                if (src >= 0 && (there >> src & 1) && pad_sync(e, src, f)) any_sync = 1;
            }
            for (int p = 0; p < e->seats; p++) {
                int src = ports[p];
                if (src >= 0 && (there >> src & 1)) memcpy(row + (size_t)p * W, cell(e, f, p), W);
                else memset(row + (size_t)p * W, any_sync ? 0xFF : 0, W);
                if (!all_ff(row + (size_t)p * W, W)) all_sync = 0;
            }
            /* a console that plays no port is not there yet: the wait goes on (as the host's collector) */
            for (s = 0; s < e->nsrc; s++)
                if ((there >> s & 1) && !(on_port >> s & 1) && !pad_sync(e, s, f)) other = 1;
            if (any_sync && all_sync && other) memset(row, 0, W);
            e->next_rel++;
            return f;
        }
    }
    fold(e);
    let_go(e, needed(e) - P2_EDGE_KEEP);        /* what a live peer may still ask for (it says what it holds), LS_KEEP frames for the rest */
    return -1;
}
