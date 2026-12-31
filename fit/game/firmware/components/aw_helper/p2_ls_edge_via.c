/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: Per player, the host passes a seat's pads on (see p2_ls_edge_via.h). h: is
 * sbhelper.py at ebb1038cb. */
#include <string.h>
#include "p2_ls_edge_via.h"
#include "p2_ls_wire.h"

#define A8(n) (((n) + 7) & ~(size_t)7)
#define BIT(s) ((uint32_t)1 << (s))
#define NEVER INT32_MIN
#define FOR_EVER 1e18
#define VIA 1               /* passed on: t is until when */
#define OVER 2              /* t is when it ended. Neither: the seat stopped playing meanwhile (the helper: 1e18) */
#define RAISED 4            /* the seat's delay ever covered the way */

typedef struct {
    double t, raised, sent_t;
    int32_t sent;
    uint32_t seq;           /* the order they began in, as the helper's dictionary keeps them */
    uint8_t p, s, fl, secs;
} ent_t;

struct p2_ev {
    p2_ev_stats_t st;
    double next_t;
    uint32_t seq, bucket_in;
    uint16_t nvia, pairs, n;
    uint8_t nh, nsrc, raised;
    double *held_t;         /* nh x nsrc: since when p says the same of s */
    int32_t *held;          /* ... and what: the last frame it holds */
    double *out_t, *out;    /* nh: the longest way to p, when it was had */
    p2_ls_bucket_t *rate;   /* nh: the datagrams of passed pads alone it may cause */
    ent_t *e;               /* pairs */
};

int p2_ev_pairs_all(int nh, int nsrc) { return nh * nsrc; }

size_t p2_ev_size(int nh, int nsrc, int pairs)
{
    size_t c = (size_t)nh * (size_t)nsrc;
    return A8(sizeof(struct p2_ev)) + c * sizeof(double) + A8(c * sizeof(int32_t)) + 2 * (size_t)nh * sizeof(double) +
           A8((size_t)nh * sizeof(p2_ls_bucket_t)) + (size_t)pairs * sizeof(ent_t);
}

p2_ev_t *p2_ev_init(void *mem, int nh, int nsrc, int pairs)
{
    p2_ev_t *v = (p2_ev_t *)mem;
    uint8_t *m = (uint8_t *)mem;
    size_t c = (size_t)nh * (size_t)nsrc;
    memset(mem, 0, p2_ev_size(nh, nsrc, pairs));
    m += A8(sizeof *v);
    v->held_t = (double *)(void *)m;            m += c * sizeof(double);
    v->held = (int32_t *)(void *)m;             m += A8(c * sizeof(int32_t));
    v->out_t = (double *)(void *)m;             m += (size_t)nh * sizeof(double);
    v->out = (double *)(void *)m;               m += (size_t)nh * sizeof(double);
    v->rate = (p2_ls_bucket_t *)(void *)m;      m += A8((size_t)nh * sizeof(p2_ls_bucket_t));
    v->e = (ent_t *)(void *)m;
    v->nh = (uint8_t)nh; v->nsrc = (uint8_t)nsrc; v->pairs = (uint16_t)pairs;
    for (size_t i = 0; i < c; i++) v->held[i] = NEVER;
    for (int p = 0; p < nh; p++) v->out_t[p] = -1e9;
    return v;
}

int p2_ev_due(const p2_ev_t *v, double now) { return now >= v->next_t; }
int p2_ev_any(const p2_ev_t *v) { return v->nvia != 0; }
int p2_ev_raised(const p2_ev_t *v) { return v->raised; }
const p2_ev_stats_t *p2_ev_stats(const p2_ev_t *v) { return &v->st; }

static ent_t *find(const p2_ev_t *v, int p, int s)
{
    for (int i = 0; i < v->n; i++) if (v->e[i].p == p && v->e[i].s == s) return &v->e[i];
    return NULL;
}

static ent_t *take(p2_ev_t *v, int p, int s)
{
    ent_t *x = NULL;
    if (v->n < v->pairs) x = &v->e[v->n++];
    else {
        for (int i = 0; i < v->n; i++)
            if (!(v->e[i].fl & VIA) && (!x || v->e[i].t < x->t)) x = &v->e[i];
        if (!x) { v->st.none++; return NULL; }
        v->st.forgotten++;
    }
    memset(x, 0, sizeof *x);
    x->p = (uint8_t)p; x->s = (uint8_t)s; x->sent = -1; x->sent_t = -1e9;
    return x;
}

void p2_ev_look(p2_ev_t *v, p2_edge_t *e, double now, const p2_ev_ask_t *ask, uint32_t *fresh, uint32_t *stuck)
{
    uint32_t live = 0;
    memset(fresh, 0, P2_EDGE_SRC_MAX * sizeof *fresh);
    memset(stuck, 0, P2_EDGE_SRC_MAX * sizeof *stuck);
    v->next_t = now + P2_EV_CUT_S / 5;
    for (int s = 0; s < e->nsrc; s++) if (s != e->seat && p2_edge_last_delay(e, s) != P2_EDGE_DROP) live |= BIT(s);
    for (int i = 0; i < v->n; i++)
        if ((v->e[i].fl & VIA) && !(live >> v->e[i].s & 1)) { v->e[i].fl &= (uint8_t)~VIA; v->nvia--; }
    for (int p = 0; p < v->nh; p++) {
        const int32_t *has = e->peer_have + (size_t)p * e->nsrc;
        int takes = -1;
        if (!(e->words >> p & 1)) continue;
        for (int s = 0; s < e->nsrc; s++) {
            size_t k = (size_t)p * v->nsrc + (size_t)s;
            ent_t *x;
            int secs;
            if (s == p || !(live >> s & 1)) continue;
            if (v->held[k] == NEVER || v->held[k] != has[s] || has[s] >= e->have[s]) {
                v->held[k] = has[s];
                v->held_t[k] = now;
                continue;
            }
            if (!(now - v->held_t[k] >= P2_EV_CUT_S)) continue;
            if (takes < 0) takes = ask->takes(ask->ctx, p);
            if (!takes) {
                if (now - v->held_t[k] >= P2_EDGE_LOST_S) stuck[p] |= BIT(s);
                continue;
            }
            x = find(v, p, s);
            if (x && (x->fl & VIA)) continue;
            if (!x) {
                if (!(x = take(v, p, s))) continue;
                secs = P2_EV_FIRST_S;
            } else if ((x->fl & OVER) && now - x->t > 10.0 + x->secs) secs = P2_EV_FIRST_S;
            else {
                secs = 2 * x->secs > P2_EV_LEAST_S ? 2 * x->secs : P2_EV_LEAST_S;
                if (secs > P2_EV_MOST_S) secs = P2_EV_MOST_S;
            }
            x->secs = (uint8_t)secs;
            x->fl = (uint8_t)((x->fl & ~OVER) | VIA);
            x->t = now + secs;
            x->seq = v->seq++;
            v->nvia++;
            v->st.begun++;
            if (secs > P2_EV_FIRST_S) {
                if (x->raised <= now) fresh[p] |= BIT(s);
                x->raised = FOR_EVER;
                x->fl |= RAISED;
                v->raised = 1;
            }
        }
    }
    e->words = 0;
    for (int i = 0; i < v->n; i++) {
        ent_t *x = &v->e[i];
        if (!(x->fl & VIA) || now < x->t || !ask->linked(ask->ctx, x->p, x->s)) continue;
        x->fl = (uint8_t)((x->fl & ~VIA) | OVER);
        x->t = now;
        v->nvia--;
        v->held_t[(size_t)x->p * v->nsrc + x->s] = now;
        if (x->fl & RAISED) x->raised = now + P2_EV_RAISE_S;
    }
}

int p2_ev_passed(p2_ev_t *v, const p2_edge_t *e, int p, double now, int alone, p2_edge_pass_t *out)
{
    ent_t *of[P2_EDGE_SRC_MAX];
    int n = 0;
    uint32_t seq = 0;
    if (!v->nvia || !(e->peer_in >> p & 1)) return 0;
    for (;;) {                                  /* in the order they began */
        ent_t *x = NULL;
        int64_t a, b, f;
        for (int i = 0; i < v->n; i++)
            if ((v->e[i].fl & VIA) && v->e[i].p == p && v->e[i].seq >= seq && (!x || v->e[i].seq < x->seq)) x = &v->e[i];
        if (!x) break;
        seq = x->seq + 1;
        a = (int64_t)e->peer_have[(size_t)p * e->nsrc + x->s] + 1;
        b = (int64_t)e->have[x->s] + 1;
        if (b > a + P2_EV_PADS) b = a + P2_EV_PADS;
        if (!(a < b && (b - 1 > x->sent || now - x->sent_t >= P2_EDGE_RESEND_S))) continue;
        for (f = a; f < b && p2_edge_has(e, x->s, (int32_t)f); f++) {}
        if (f < b) continue;                    /* a pad among them we no longer hold */
        out[n].s = x->s; out[n].n = (uint8_t)(b - a); out[n].first = (uint32_t)a; out[n].pads = NULL;
        of[n++] = x;
    }
    if (n && alone) {
        if (!(v->bucket_in >> p & 1)) {
            v->bucket_in |= BIT(p);
            p2_ls_bucket_init(&v->rate[p], 120.0, 128, now);            /* LS_BUNDLE_FPS, LS_BUNDLE_BURST, h:471 */
        }
        if (!p2_ls_bucket_take(&v->rate[p], now)) return 0;
    }
    for (int i = 0; i < n; i++) { of[i]->sent = (int32_t)(out[i].first + out[i].n - 1u); of[i]->sent_t = now; }
    return n;
}

static double way_out(p2_ev_t *v, int p, double now, const p2_ev_ask_t *ask)    /* _out, h:6399 */
{
    if (now - v->out_t[p] >= 1.0) {
        double x = v->out[p];
        int r = ask->way(ask->ctx, p, now, &x);
        if (r >= 0) { v->out[p] = x; v->out_t[p] = now; }
    }
    return v->out[p];
}

double p2_ev_extra(p2_ev_t *v, const p2_edge_t *e, int s, double now, const p2_ev_ask_t *ask)
{
    double most = 0;
    int any = 0;
    for (int i = 0; i < v->n; i++) {
        const ent_t *x = &v->e[i];
        double w;
        if (!(x->fl & RAISED) || x->s != s || !(now < x->raised) || p2_edge_last_delay(e, x->p) == P2_EDGE_DROP) continue;
        w = way_out(v, x->p, now, ask);
        if (!any || w > most) most = w;
        any = 1;
    }
    return most;
}
