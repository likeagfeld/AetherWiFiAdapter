/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the lockstep host's collector (see p2_ls_relay.h). The rules are the helper's
 * LsRelay (sbhelper.py at 369c47ca, h:4173-4644), in its order of operations. */
#include <string.h>
#include "p2_ls_relay.h"

#define KEEP P2_LS_KEEP
#define AHEAD P2_LS_AHEAD
#define LAHEAD P2_LS_LOCAL_AHEAD
#define BIT(s) (1u << (s))
#ifdef P2_LS_TEST
uint32_t p2_ls_relay_limits[8];
#define LIMIT(i) (p2_ls_relay_limits[i]++)
#define MOST(i, v) do { if ((uint32_t)(v) > p2_ls_relay_limits[i]) p2_ls_relay_limits[i] = (uint32_t)(v); } while (0)
#define UNHELD(i, n) (p2_ls_relay_unheld[i] += (uint32_t)(n))
#else
#define UNHELD(i, n) ((void)0)
#define LIMIT(i) ((void)0)
#define MOST(i, v) ((void)0)
#endif

/* One walk gives both the size and the pointers, so they cannot disagree. */
static size_t layout(p2_ls_relay_t *r, uint8_t *m, int seats, int width, int nsrc, int flags)
{
    size_t at = 0, n = (size_t)nsrc, w = (size_t)width, row = (size_t)(seats * width);
    int local = flags & P2_LS_RELAY_LOCAL, bundles = !(flags & P2_LS_RELAY_NO_BUNDLES);
    int by_place = bundles && (flags & P2_LS_RELAY_BY_PLACE);
    size_t pl = by_place ? (size_t)P2_LS_RELAY_PLACES(seats, nsrc) : n;    /* the sources whose arrival times and leads are held */
#define TAKE(field, type, count) do { if (r) { r->field = (type *)(void *)(m + at); P2_LS_NOTE("collector." #field, sizeof(type), (size_t)(count)); } \
                                      at += sizeof(type) * (count); } while (0)
    if (r) r->places = (uint8_t)pl;
    if (bundles) TAKE(arrived, double, AHEAD * pl);
    if (bundles) TAKE(first_t, double, AHEAD);
    if (bundles) TAKE(lead_s, double, P2_LS_OWN_LEADS);
    TAKE(heard, double, n);
    TAKE(alive, double, n);
    TAKE(late_sum, double, n);
    if (bundles) TAKE(pad_has, uint32_t, AHEAD);
    if (bundles) TAKE(own_key, int32_t, P2_LS_OWN_LEADS);
    if (bundles) TAKE(pframes, int32_t, P2_LS_BUNDLES);
    if (bundles) TAKE(lead_key, int32_t, P2_LS_LEADS);
    TAKE(chk, struct p2_ls_check_row, P2_LS_CHECK_ROWS);
    TAKE(check_at, int32_t, n);
    TAKE(checked_n_of, uint32_t, n);
    TAKE(checked_last, int32_t, n);
    TAKE(last, uint32_t, n);
    TAKE(late_n, uint32_t, n);
    TAKE(last_mark, uint32_t, n);
    TAKE(passed_fr, int32_t, n);
    TAKE(starts_a, int32_t, n);
    TAKE(starts_b, int32_t, n);
    if (local) TAKE(lpad_run, int32_t, LAHEAD);
    TAKE(ended, int32_t, n);
    TAKE(got, int32_t, n);
    if (bundles) TAKE(lead_zero, uint32_t, P2_LS_LEADS);
    if (by_place) TAKE(pl_port, int32_t, pl);
    if (by_place) TAKE(arr_has, uint32_t, AHEAD);
    if (bundles) TAKE(lead_ms, uint16_t, P2_LS_LEADS * pl);
    if (bundles) TAKE(pads, uint8_t, AHEAD * n * w);
    if (bundles) TAKE(bundles, uint8_t, P2_LS_BUNDLES * row);
    TAKE(chk_v, uint8_t, P2_LS_CHECK_ROWS * n);
    TAKE(passed_has, uint8_t, n);
    TAKE(passed_pad, uint8_t, n * w);
    TAKE(mute_has, uint8_t, n);
    TAKE(mute, uint8_t, n * w);
    TAKE(starts_has, uint8_t, n);
    if (local) TAKE(lpad, uint8_t, LAHEAD * w);
    TAKE(ended_has, uint8_t, n);
    if (by_place) TAKE(pl_of, uint8_t, n);
    if (by_place) TAKE(pl_src, uint8_t, pl);
#undef TAKE
    return (at + 7) & ~(size_t)7;
}

size_t p2_ls_relay_size_as(int seats, int width, int nsrc, int flags)
{
    return layout(NULL, NULL, seats, width, nsrc < seats ? seats : nsrc, flags);
}

size_t p2_ls_relay_size(int seats, int width, int nsrc) { return p2_ls_relay_size_as(seats, width, nsrc, P2_LS_RELAY_LOCAL); }
size_t p2_ls_relay_size_plain(int seats, int width, int nsrc) { return p2_ls_relay_size_as(seats, width, nsrc, 0); }

void p2_ls_relay_init(p2_ls_relay_t *r, void *mem, int seats, int32_t delay, int width, int nsrc, double now)
{
    p2_ls_relay_init_as(r, mem, seats, delay, width, nsrc, now, P2_LS_RELAY_LOCAL);
}

void p2_ls_relay_init_plain(p2_ls_relay_t *r, void *mem, int seats, int32_t delay, int width, int nsrc, double now)
{
    p2_ls_relay_init_as(r, mem, seats, delay, width, nsrc, now, 0);
}

void p2_ls_relay_init_as(p2_ls_relay_t *r, void *mem, int seats, int32_t delay, int width, int nsrc, double now, int flags)
{
    size_t size;
    int local = flags & P2_LS_RELAY_LOCAL;
    if (nsrc < seats) nsrc = seats;
    memset(r, 0, sizeof *r);
    size = layout(r, (uint8_t *)mem, seats, width, nsrc, flags);
    memset(mem, 0, size);
    r->seats = (uint8_t)seats;
    r->width = (uint8_t)width;
    r->nsrc = (uint8_t)nsrc;
    r->row = (uint8_t)(seats * width);
    r->delay = delay;
    r->own = -1;
    for (int p = 0; p < P2_LS_SEATS_MAX; p++) r->ports[p] = p < seats ? (int8_t)p : -1;
    for (int i = 0; r->bundles && i < P2_LS_BUNDLES; i++) r->pframes[i] = P2_LS_NONE;
    for (int i = 0; r->bundles && i < P2_LS_LEADS; i++) r->lead_key[i] = P2_LS_NONE;
    for (int i = 0; i < P2_LS_CHECK_ROWS; i++) r->chk[i].frame = P2_LS_NONE;
    for (int i = 0; local && i < LAHEAD; i++) r->lpad_run[i] = P2_LS_NONE;
    for (int i = 0; r->bundles && i < P2_LS_OWN_LEADS; i++) r->own_key[i] = P2_LS_NONE;
    if (r->pl_of) {
        memset(r->pl_of, P2_LS_NO_PLACE, (size_t)nsrc);
        memset(r->pl_src, P2_LS_NO_PLACE, r->places);
        for (int i = 0; i < r->places; i++) r->pl_port[i] = P2_LS_NONE;
    }
    for (int s = 0; s < nsrc; s++) {
        r->heard[s] = r->alive[s] = now;
        r->check_at[s] = r->checked_last[s] = P2_LS_NONE;
    }
    r->no_show = P2_LS_NO_SHOW_S;
    r->at = r->hold = r->first_desync = P2_LS_NONE;
    for (int i = 0; i < 4; i++) r->part_first[i] = r->part_first_ok[i] = r->part_ok[i] = P2_LS_NONE;
    r->t_start = now;
    r->loc_w = 8;               /* LS_LOCAL_RUNS[0], h:332 */
}

/* ---- small stores ---- */

static uint8_t *pad_at(const p2_ls_relay_t *r, int32_t pf, int src)
{
    return r->pads + ((size_t)((uint32_t)pf % AHEAD) * r->nsrc + (size_t)src) * r->width;
}
static uint32_t has_row(const p2_ls_relay_t *r, int32_t pf)    /* the sources whose pad for this pad frame is in */
{
    return r->pad_has && pf >= r->pnext && pf - r->pnext < AHEAD ? r->pad_has[(uint32_t)pf % AHEAD] : 0;
}
/* (arr_has needs no clearing here: it is read only where pad_has is set, and a pad newly taken sets or leaves it
 * by the place its source holds then; a source that loses its place loses its bits) */
static void drop_row(p2_ls_relay_t *r, int32_t pf) { if (r->pad_has) r->pad_has[(uint32_t)pf % AHEAD] = 0; }
static uint8_t *bundle_at(const p2_ls_relay_t *r, int32_t f) { return r->bundles + (size_t)((uint32_t)f % P2_LS_BUNDLES) * r->row; }
static int32_t kept(const p2_ls_relay_t *r) { return r->next - r->first; }

int32_t p2_ls_relay_first(const p2_ls_relay_t *r) { return kept(r) > 0 ? r->first : 0; }

const uint8_t *p2_ls_relay_bundle(const p2_ls_relay_t *r, int32_t frame)
{
    return frame >= r->first && frame < r->next ? bundle_at(r, frame) : NULL;
}

int32_t p2_ls_relay_pframe(const p2_ls_relay_t *r, int32_t frame)
{
    return frame >= r->first && frame < r->next ? r->pframes[(uint32_t)frame % P2_LS_BUNDLES] : P2_LS_NONE;
}

static int lead_slot(const p2_ls_relay_t *r, int32_t frame)    /* -1: no leads for the pad frame this bundle plays */
{
    int32_t pf = p2_ls_relay_pframe(r, frame);
    unsigned i = (uint32_t)pf % P2_LS_LEADS;
    return pf != P2_LS_NONE && r->lead_key[i] == pf ? (int)i : -1;
}

double p2_ls_relay_lead(const p2_ls_relay_t *r, int32_t frame)
{
    int32_t pf = p2_ls_relay_pframe(r, frame);
    unsigned k = (uint32_t)pf % P2_LS_OWN_LEADS;
    if (lead_slot(r, frame) < 0 || r->own < 0) return P2_LS_NO_T;
    if (r->own_key[k] != pf) {
        LIMIT(4);
        return P2_LS_NO_T;
    }
    return r->lead_s[k];
}

uint16_t p2_ls_relay_lead_ms(const p2_ls_relay_t *r, int32_t frame, int src)
{
    int i = lead_slot(r, frame), pl = p2_ls_relay_place(r, src);
    return i < 0 || pl < 0 ? 0xFFFF : r->lead_ms[(size_t)i * r->places + (size_t)pl];
}

int p2_ls_relay_no_lead(const p2_ls_relay_t *r, int32_t frame, int src)
{
    int i = lead_slot(r, frame), pl = p2_ls_relay_place(r, src);
    if (i < 0 || pl < 0 || r->lead_ms[(size_t)i * r->places + (size_t)pl] == 0xFFFF) return 1;
    return (int)(r->lead_zero[i] >> src & 1);
}

int p2_ls_relay_played(const p2_ls_relay_t *r, uint8_t *out)           /* h:4308 */
{
    int n = 0;
    for (int p = 0; p < r->seats; p++) {
        int s = r->ports[p];
        if (s >= 0 && !(r->absent >> p & 1) && !(r->dead >> s & 1)) out[n++] = (uint8_t)s;
    }
    return n;
}

static int watching(const p2_ls_relay_t *r, uint8_t *out)              /* h:4348 */
{
    uint32_t played = 0;
    int n = 0;
    for (int p = 0; p < r->seats; p++) if (r->ports[p] >= 0) played |= BIT(r->ports[p]);
    for (int s = 0; s < r->nsrc; s++)
        if ((r->consoles >> s & 1) && !(played >> s & 1) && !(r->dead >> s & 1)) out[n++] = (uint8_t)s;
    return n;
}

static int syncing(const p2_ls_relay_t *r, int32_t pf, uint32_t has)   /* h:4372 */
{
    uint8_t pl[P2_LS_SEATS_MAX];
    int n = p2_ls_relay_played(r, pl);
    for (int i = 0; i < n; i++)
        if ((r->consoles >> pl[i] & 1) && (has >> pl[i] & 1) && p2_ls_pad_is_sync(pad_at(r, pf, pl[i]), r->width)) return 1;
    return 0;
}

static int has_lpad(const p2_ls_relay_t *r, int32_t run) { return r->lpad_run && r->lpad_run[(uint32_t)run % LAHEAD] == run; }

#ifdef P2_LS_TEST
uint32_t p2_ls_relay_unheld[2];
#endif

/* ---- places (P2_LS_RELAY_BY_PLACE; the rule is the header's) ---- */

int p2_ls_relay_place(const p2_ls_relay_t *r, int src)
{
    if (src < 0 || src >= r->nsrc) return -1;
    if (!r->pl_of) return src;
    return r->pl_of[src] == P2_LS_NO_PLACE ? -1 : r->pl_of[src];
}

static uint32_t played_mask(const p2_ls_relay_t *r)    /* the sources that are played (h:4358) */
{
    uint32_t m = 0;
    for (int p = 0; p < r->seats; p++) if (r->ports[p] >= 0 && !(r->absent >> p & 1)) m |= BIT(r->ports[p]);
    return m & ~r->dead;
}

/* The sources that always hold one: those played, and our own. */
static uint32_t place_needed(const p2_ls_relay_t *r) { return played_mask(r) | (r->own >= 0 ? BIT(r->own) : 0); }

static int place_take(p2_ls_relay_t *r, int s)
{
    uint32_t need = place_needed(r);
    int pl = -1;
    for (int i = 0; i < r->places && pl < 0; i++) if (r->pl_src[i] == P2_LS_NO_PLACE) pl = i;
    if (pl < 0) {       /* none free: the holder longest off a port goes (never on one: first) */
        int v;
        for (int i = 0; i < r->places; i++)
            if (!(need >> r->pl_src[i] & 1) && (pl < 0 || r->pl_port[i] < r->pl_port[pl])) pl = i;
        if (pl < 0) return -1;  /* cannot be: there are more places than ports and our own */
        v = r->pl_src[pl];
        r->pl_of[v] = P2_LS_NO_PLACE;
        for (int i = 0; i < AHEAD; i++) r->arr_has[i] &= ~BIT(v);
    }
    for (int i = 0; i < P2_LS_LEADS; i++) r->lead_ms[(size_t)i * r->places + (size_t)pl] = 0xFFFF;
    r->pl_src[pl] = (uint8_t)s;
    r->pl_of[s] = (uint8_t)pl;
    r->pl_port[pl] = P2_LS_NONE;        /* noted when it leaves a port, or stays on one at a change of ports */
    return pl;
}

/* The place a source's pad, just taken, has for its arrival time: its own, or one it may take now; -1: none. */
static int place_for_pad(p2_ls_relay_t *r, int s)
{
    uint32_t need;
    int lack = 0, spare = 0;
    if (!r->pl_of) return s;
    if (r->pl_of[s] != P2_LS_NO_PLACE) return r->pl_of[s];
    need = place_needed(r);
    if (need >> s & 1) return place_take(r, s);
    for (int i = 0; i < r->nsrc; i++) lack += (need >> i & 1) && r->pl_of[i] == P2_LS_NO_PLACE;
    for (int i = 0; i < r->places; i++) spare += r->pl_src[i] == P2_LS_NO_PLACE;
    return spare > lack ? place_take(r, s) : -1;       /* it watches: a free one, while those who need one keep theirs */
}

/* ---- ports and the local stretch ---- */

int32_t p2_ls_relay_loc_close(p2_ls_relay_t *r)        /* h:4254 */
{
    if (!r->has_loc) return r->next;
    if (!r->loc_has_y) {
        r->loc_has_y = 1;
        r->loc_y = r->loc_lim;
    }
    return r->loc_y > r->next ? r->loc_y : r->next;
}

int32_t p2_ls_relay_remap(p2_ls_relay_t *r, const int8_t *ports, int n)        /* h:4244 */
{
    int8_t to[P2_LS_SEATS_MAX];
    for (int p = 0; p < r->seats; p++) to[p] = p < n && !(r->absent >> p & 1) ? ports[p] : -1;
    if (!memcmp(to, r->ports, r->seats)) return P2_LS_NONE;
    for (int k = 0; r->pl_of && k < 2; k++) {   /* those who leave a port and those who stay were on one until now */
        for (int p = 0; p < r->seats; p++)
            if (r->ports[p] >= 0 && r->pl_of[r->ports[p]] != P2_LS_NO_PLACE) r->pl_port[r->pl_of[r->ports[p]]] = r->next;
        if (!k) memcpy(r->ports, to, r->seats);
    }
    for (int p = 0; r->pl_of && p < r->seats; p++)
        if (r->ports[p] >= 0 && (played_mask(r) >> r->ports[p] & 1) && r->pl_of[r->ports[p]] == P2_LS_NO_PLACE) place_take(r, r->ports[p]);
    if (!r->pl_of) memcpy(r->ports, to, r->seats);
    r->map_from = p2_ls_relay_loc_close(r);
    return r->map_from;
}

void p2_ls_relay_lend(p2_ls_relay_t *r, int src, int32_t run)  /* h:4263 */
{
    if (r->has_loc && src == r->loc_src && run >= r->loc_x && (!r->loc_has_y || run < r->loc_y)) {
        r->loc_has_y = 1;
        r->loc_y = run > r->next ? run : r->next;
        if (r->loc_why == P2_LS_LOC_WHY_NONE) r->loc_why = P2_LS_LOC_WHY_TURN;
        r->ended_has[src] = 1;
        r->ended[src] = run;
        if (run <= r->loc_x && r->loc_from < run + P2_LS_RACE_RUNS) r->loc_from = run + P2_LS_RACE_RUNS;
        if (r->has_want && r->want_src == src && r->want_port == r->loc_port) r->has_want = 0;
    }
}

void p2_ls_relay_lput(p2_ls_relay_t *r, int src, int32_t run, const uint8_t *pad)      /* h:4276 */
{
    int32_t lo = r->loc_x > r->next ? r->loc_x : r->next;
    if (r->has_loc && src == r->loc_src && lo <= run && run - r->next >= LAHEAD && run - r->next < KEEP &&
        (!r->loc_has_y || run < r->loc_y)) LIMIT(1);
    if (r->has_loc && src == r->loc_src && lo <= run && run - r->next < LAHEAD && (!r->loc_has_y || run < r->loc_y) &&
        !has_lpad(r, run)) {
        unsigned i = (uint32_t)run % LAHEAD;
        r->lpad_run[i] = run;
        memcpy(r->lpad + i * r->width, pad, r->width);
        p2_ls_pad(r->lpad + i * r->width, r->width);
    }
}

/* The stretch the next frame is in (1) or none (0): it ends, and one begins, only here, between two frames. */
static int loc_step(p2_ls_relay_t *r)          /* h:4283 */
{
    if (r->has_loc) {
        int why = P2_LS_LOC_WHY_NONE;
        if ((r->dead >> r->loc_src & 1) && (!r->loc_has_y || r->loc_y > r->next)) {
            r->loc_has_y = 1;
            r->loc_y = r->next;
            why = P2_LS_LOC_WHY_GONE;
        } else if (!r->loc_has_y && !(r->has_want && r->want_src == r->loc_src && r->want_port == r->loc_port)) {
            r->loc_has_y = 1;
            r->loc_y = r->loc_lim;
        }
        if (r->loc_has_y && r->next >= r->loc_y) {
            if (r->ev_end.ends < 255) r->ev_end.ends++;
            r->ev_end.src = r->loc_src;
            r->ev_end.port = r->loc_port;
            r->ev_end.x = r->loc_x;
            r->ev_end.frame = r->next;
            r->ev_end.why = (uint8_t)(why ? why : r->loc_why);
            r->has_last = 1;
            r->last_src = r->loc_src;
            r->last_y = r->loc_y;
            r->last_x = r->loc_x;
            r->has_loc = 0;
            for (int i = 0; i < LAHEAD; i++) r->lpad_run[i] = P2_LS_NONE;
        }
    }
    if (!r->has_loc && r->has_want && !r->lpad_run) LIMIT(1);   /* the plain form: its session asks for none */
    if (!r->has_loc && r->has_want && r->lpad_run && r->lined_up && r->pnext >= r->delay &&
        r->next >= (r->loc_cool > r->loc_from ? r->loc_cool : r->loc_from) && !r->repeat) {
        int src = r->want_src, port = r->want_port;
        /* another player's START that is in for a frame still to come is played first */
        if (src < r->nsrc && !(r->dead >> src & 1) && port < r->seats && !(r->absent >> port & 1) && r->ports[port] == src) {
            uint8_t pl[P2_LS_SEATS_MAX];
            int n = p2_ls_relay_played(r, pl), other = 0;
            for (int i = 0; i < n; i++)
                if (pl[i] != src && r->starts_has[pl[i]] && r->starts_a[pl[i]] >= r->pnext) other = 1;
            if (!other) {
                r->has_loc = 1;
                r->loc_src = (uint8_t)src;
                r->loc_port = (uint8_t)port;
                r->loc_x = r->next;
                r->loc_lim = r->next + r->loc_w;
                r->loc_has_y = 0;
                r->loc_why = P2_LS_LOC_WHY_NONE;
                if (!r->mute_due) r->loc_p0 = r->pnext;
                if (r->ev_begin.begins < 255) r->ev_begin.begins++;
                r->ev_begin.src = (uint8_t)src;
                r->ev_begin.port = (uint8_t)port;
                r->ev_begin.x = r->next;
            }
        }
    }
    return r->has_loc;
}

/* ---- pads in ---- */

static int lacking(const p2_ls_relay_t *r, int32_t pf, uint8_t *out);

int p2_ls_relay_missing(p2_ls_relay_t *r, uint8_t *out)        /* h:4353 */
{
    uint8_t pl[P2_LS_SEATS_MAX];
    int n, k = 0;
    uint32_t has;
    if (r->has_loc && (!r->loc_has_y || r->next < r->loc_y)) {
        if (has_lpad(r, r->next)) return 0;
        out[0] = r->loc_src;
        return 1;
    }
    if (r->pnext < r->delay && r->lined_up) return 0;
    if (r->pnext >= r->delay) return lacking(r, r->pnext, out);
    /* before bundle 0: a console that boots faster must not run into the intro movie alone */
    has = has_row(r, r->delay);
    n = p2_ls_relay_played(r, pl);
    for (int i = 0; i < n; i++) if (!(has >> pl[i] & 1)) out[k++] = pl[i];
    r->lined_up = !k;
    return k;
}

static int lacking(const p2_ls_relay_t *r, int32_t pf, uint8_t *out)   /* h:4418 */
{
    uint8_t pl[P2_LS_SEATS_MAX];
    int n, k = 0;
    uint32_t has = has_row(r, pf);
    n = p2_ls_relay_played(r, pl);
    for (int i = 0; i < n; i++) if (!(has >> pl[i] & 1)) out[k++] = pl[i];
    if (!has) return k;         /* none of them is in */
    if (!k && syncing(r, pf, has)) {
        /* consoles that play no port must reach a sync point too, or their game splits off */
        uint8_t wl[P2_LS_SRC_MAX];
        n = watching(r, wl);
        for (int i = 0; i < n; i++) if (!(has >> wl[i] & 1)) out[k++] = wl[i];
    }
    return k;
}

void p2_ls_relay_put(p2_ls_relay_t *r, double now, int src, int32_t frame, const uint8_t *pad)        /* h:4311 */
{
    int w = r->width, fresh = 0;
    uint32_t i;
    if (!r->bundles) {          /* a Per player game's collector: its pads go to the Per player core (h:7184) */
        LIMIT(1);
        return;
    }
    if (src < 0 || src >= r->nsrc || (r->dead >> src & 1) || (frame >= r->pnext && frame - r->pnext >= AHEAD)) {
        if (src >= 0 && src < r->nsrc && !(r->dead >> src & 1) && frame - r->pnext < KEEP) LIMIT(0);
        return;
    }
    if (frame >= r->pnext) MOST(5, frame - r->pnext);
    if (w != P2_LS_TRANSPORT && (pad[0] & P2_LS_START_BIT) && !p2_ls_pad_is_sync(pad, w) && !p2_ls_pad_is_absent(pad, w)) {
        int32_t a = frame, b = frame;
        if (r->starts_has[src] && r->starts_a[src] <= frame && frame <= r->starts_b[src] + 1) {
            a = r->starts_a[src];
            b = r->starts_b[src] > frame ? r->starts_b[src] : frame;
        }
        r->starts_has[src] = 1;
        r->starts_a[src] = a;
        r->starts_b[src] = b;
        /* a START pressed at this pad frame or after the stretch began, not held into it */
        fresh = (r->has_loc || r->mute_due) && a >= r->loc_p0;
    }
    if (fresh && src != (r->has_loc ? r->loc_src : r->last_src)) {
        /* a waiting player's START (a pause, a join) is not lost: the stretch ends and the frame after it plays it */
        for (int p = 0; p < r->seats; p++) {
            if (r->ports[p] != src) continue;
            if (!r->latch_has[p]) {
                r->latch_has[p] = 1;
                r->latch[p] = frame;
            }
            if (r->has_loc && !r->loc_has_y) {
                r->loc_has_y = 1;
                r->loc_y = r->loc_lim;
                r->loc_why = P2_LS_LOC_WHY_START;
                r->loc_cool = r->loc_y + r->loc_cool_n;
            }
            break;
        }
    }
    if (frame < r->pnext) {
        r->late++;
        if (frame >= (r->passed_has[src] ? r->passed_fr[src] : 0)) {
            r->passed_has[src] = 1;
            r->passed_fr[src] = frame;
            memcpy(r->passed_pad + src * w, pad, (size_t)w);
            p2_ls_pad(r->passed_pad + src * w, w);
        }
        return;
    }
    i = (uint32_t)frame % AHEAD;
    if (!r->pad_has[i]) r->first_t[i] = now;
    if (!(r->pad_has[i] >> src & 1)) {
        uint8_t gone[P2_LS_SEATS_MAX + P2_LS_SRC_MAX];
        r->pad_has[i] |= BIT(src);
        memcpy(pad_at(r, frame, src), pad, (size_t)w);
        p2_ls_pad(pad_at(r, frame, src), w);
        {
            int pl = place_for_pad(r, src);
            if (pl >= 0) r->arrived[(size_t)i * r->places + (size_t)pl] = now;
            if (pl >= 0 && r->arr_has) r->arr_has[i] |= BIT(src);
        }
        r->late_sum[src] += now - r->first_t[i];
        r->late_n[src]++;
        if (frame == (r->head > r->pnext ? r->head : r->pnext) &&
            !(frame == r->pnext ? p2_ls_relay_missing(r, gone) : lacking(r, frame, gone))) r->last[src]++;
    }
}

void p2_ls_relay_put_in(p2_ls_relay_t *r, double now, int src, uint32_t first, int n, const uint8_t *data)
{
    int w = r->width, i = 0, start = 0;
    int64_t f0 = first, got, top;
    if (!r->bundles) {          /* as p2_ls_relay_put */
        LIMIT(1);
        return;
    }
    if (src < 0 || src >= r->nsrc || (r->dead >> src & 1)) return;
    got = r->got[src] > r->pnext ? r->got[src] : r->pnext;
    for (int k = 0; k < n; k++) if (data[k * w] & P2_LS_START_BIT) start = 1;
    if (w == P2_LS_TRANSPORT || !start) {       /* a START's press is worked out in put(): then all of them go there */
        int64_t k = r->pnext - f0 < n ? r->pnext - f0 : n;
        if (k > 0) {
            r->late += (uint32_t)k;
            if (f0 + k - 1 >= (r->passed_has[src] ? r->passed_fr[src] : 0)) {
                r->passed_has[src] = 1;
                r->passed_fr[src] = (int32_t)(f0 + k - 1);
                memcpy(r->passed_pad + src * w, data + (k - 1) * w, (size_t)w);
                p2_ls_pad(r->passed_pad + src * w, w);
            }
        }
        i = got - f0 < 0 ? 0 : got - f0 < n ? (int)(got - f0) : n;
    }
    if (f0 <= 0x7FFFFF00)
        for (int k = i; k < n; k++) p2_ls_relay_put(r, now, src, (int32_t)f0 + k, data + k * w);
    /* (the helper keeps any pad frame under pnext + 256; here those past the pads kept are asked for again) */
    top = (int64_t)r->pnext + AHEAD;
    if (f0 <= got) {
        int64_t v = f0 + n < top ? f0 + n : top;
        r->got[src] = (int32_t)(v > got ? v : got);
    }
}

void p2_ls_relay_complete(p2_ls_relay_t *r)
{
    uint8_t gone[P2_LS_SEATS_MAX + P2_LS_SRC_MAX];
    if (r->head < r->pnext) r->head = r->pnext;
    while (!r->has_loc && r->pnext >= r->delay && has_row(r, r->head) && !lacking(r, r->head, gone)) r->head++;
}

/* ---- bundles out ---- */

void p2_ls_relay_add_delay(p2_ls_relay_t *r, int n)    /* h:4375 */
{
    if (n >= 0) {
        int k = n < r->lower ? n : r->lower;
        r->lower -= k;
        r->repeat += n - k;
    } else {
        int k = -n < r->repeat ? -n : r->repeat;
        r->repeat -= k;
        r->lower += -n - k;
    }
}

int p2_ls_relay_delay_now(const p2_ls_relay_t *r)
{
    return r->delay + r->shift + r->repeat - r->lower;
}

/* Bundles past the 256 kept go, and with each the leads of the pad frame it played (h:4519). */
static void trim(p2_ls_relay_t *r, int32_t most)
{
    while (kept(r) > most) {
        int32_t pf = r->pframes[(uint32_t)r->first % P2_LS_BUNDLES];
        if (pf != P2_LS_NONE && r->lead_key[(uint32_t)pf % P2_LS_LEADS] == pf) r->lead_key[(uint32_t)pf % P2_LS_LEADS] = P2_LS_NONE;
        r->first++;
    }
}

/* Bundle b as the next frame, playing pad frame pf; slot >= 0: the pads' row whose arrival times count (h:4510). */
static void bundle(p2_ls_relay_t *r, const uint8_t *b, int32_t pf, int slot, uint32_t has)
{
    if (kept(r) == P2_LS_BUNDLES) {     /* past 32 repeats in a row: the oldest goes early */
        LIMIT(2);
        trim(r, P2_LS_BUNDLES - 1);
    }
    MOST(6, kept(r) + 1);
    memcpy(bundle_at(r, r->next), b, r->row);
    r->pframes[(uint32_t)r->next % P2_LS_BUNDLES] = pf;
    if (slot >= 0 && has) {
        uint8_t pl[P2_LS_SEATS_MAX];
        int n = p2_ls_relay_played(r, pl), any = 0;
        const double *arr = r->arrived + (size_t)slot * r->places;
        uint32_t kn = r->arr_has ? has & r->arr_has[slot] : has;       /* the pads whose arrival time is held */
        double last = 0.0;
        for (int i = 0; i < n; i++) {
            if ((kn >> pl[i] & 1) && (!any || arr[p2_ls_relay_place(r, pl[i])] > last)) {
                last = arr[p2_ls_relay_place(r, pl[i])];
                any = 1;
            }
            UNHELD(1, (has & ~kn) >> pl[i] & 1);
        }
        if (any) {
            unsigned k = (uint32_t)pf % P2_LS_LEADS, o = (uint32_t)pf % P2_LS_OWN_LEADS;
            if (r->lead_key[k] != P2_LS_NONE && r->lead_key[k] != pf) LIMIT(3);
            if (kept(r) > 0 && r->pframes[(uint32_t)r->first % P2_LS_BUNDLES] != P2_LS_NONE)
                MOST(7, pf - r->pframes[(uint32_t)r->first % P2_LS_BUNDLES] + 1);
            r->lead_key[k] = pf;
            r->own_key[o] = pf;
            r->lead_s[o] = P2_LS_NO_T;
            r->lead_zero[k] = 0;
            for (int i = 0; i < r->places; i++) r->lead_ms[(size_t)k * r->places + (size_t)i] = 0xFFFF;
            for (int s = 0; s < r->nsrc; s++) {
                double x, m;
                UNHELD(0, (has & ~kn) >> s & 1);
                if (!(kn >> s & 1)) continue;
                x = last - arr[p2_ls_relay_place(r, s)];
                if (!(x > 0.0)) x = 0.0;
                m = x * 1000;
                r->lead_ms[(size_t)k * r->places + (size_t)p2_ls_relay_place(r, s)] = m >= 0xFFFE ? 0xFFFE : (uint16_t)(int)m;
                if (s == r->own) r->lead_s[o] = x;
                if (x == 0.0) r->lead_zero[k] |= BIT(s);
            }
        }
    }
    r->next++;
    trim(r, KEEP);
}

/* The first frame bundled as ever after a stretch: a button a waiting player held into it is idle until let go. */
static void mute_held(p2_ls_relay_t *r, int32_t f, uint32_t has)       /* h:4495 */
{
    int w = r->width;
    r->mute_due = 0;
    for (int p = 0; p < r->seats; p++) {
        int s = r->ports[p];
        const uint8_t *pad, *row;
        if (s < 0 || (r->absent >> p & 1) || s == r->last_src || !r->passed_has[s] || r->passed_fr[s] != f - 1 ||
            !(has >> s & 1) || w == P2_LS_TRANSPORT)
            continue;
        pad = r->passed_pad + s * w;
        row = pad_at(r, f, s);
        if (p2_ls_pad_is_sync(pad, w) || p2_ls_pad_is_sync(row, w)) continue;
        r->mute_has[s] = 1;
        for (int i = 0; i < w; i++) r->mute[s * w + i] = pad[i] & row[i];
        if (r->latch_has[p]) r->mute[s * w] &= (uint8_t)~P2_LS_START_BIT;
    }
}

int p2_ls_relay_emit(p2_ls_relay_t *r, int most)       /* h:4392 */
{
    int out = 0, w = r->width;
    uint8_t pl[P2_LS_SEATS_MAX], gone[P2_LS_SEATS_MAX + P2_LS_SRC_MAX], b[P2_LS_ROW_MAX];
    if (!r->bundles) return 0;  /* a Per player game's: nothing is bundled, `next` stays 0 (h:4255) */
    while ((r->hold == P2_LS_NONE || r->next < r->hold) && (most < 0 || out < most) && p2_ls_relay_played(r, pl)) {
        int at_break = r->quiet >= r->breaks, was, sync, same;
        int32_t f;
        uint32_t has;
        if (loc_step(r)) {
            unsigned i = (uint32_t)r->next % LAHEAD;
            if (r->lpad_run[i] != r->next) break;
            memcpy(r->loc_pad, r->lpad + i * w, (size_t)w);
            r->lpad_run[i] = P2_LS_NONE;
            has = has_row(r, r->pnext);
            for (int s = 0; s < r->nsrc; s++)
                if (has >> s & 1) {
                    r->passed_has[s] = 1;
                    r->passed_fr[s] = r->pnext;
                    memcpy(r->passed_pad + s * w, pad_at(r, r->pnext, s), (size_t)w);
                }
            r->mute_due = 1;
            r->mute_has[r->loc_src] = 0;        /* its console plays its own pad as it is */
            drop_row(r, r->pnext);              /* this pad frame is played by nobody */
            r->pnext++;
            r->quiet = 0;
            for (int p = 0; p < r->seats; p++) {
                if (r->absent >> p & 1) p2_ls_pad_absent(b + p * w, w);
                else if (p == r->loc_port) memcpy(b + p * w, r->loc_pad, (size_t)w);
                else memset(b + p * w, 0, (size_t)w);
            }
            bundle(r, b, r->next + r->delay, -1, 0);
            if (!r->loc_has_y && r->loc_lim < r->next + r->loc_w) r->loc_lim = r->next + r->loc_w;
            out++;
            continue;
        }
        if (r->repeat && r->next && r->pnext >= r->delay && at_break) {
            if (kept(r) == P2_LS_BUNDLES) {
                LIMIT(2);
                trim(r, P2_LS_BUNDLES - 1);
            }
            MOST(6, kept(r) + 1);
            memcpy(bundle_at(r, r->next), bundle_at(r, r->next - 1), r->row);
            r->pframes[(uint32_t)r->next % P2_LS_BUNDLES] = p2_ls_relay_pframe(r, r->next - 1);
            r->repeat--;
            r->shift++;
            r->changed = r->next;
            r->quiet++;
            r->next++;
            out++;
            continue;
        }
        if (p2_ls_relay_missing(r, gone)) break;
        f = r->pnext;
        has = has_row(r, f);
        /* sampled in the last stretch (one before it began was played by nobody yet) */
        was = r->has_last && r->last_x <= f - r->delay && f - r->delay < r->last_y;
        if (r->mute_due) mute_held(r, f, has);
        for (int p = 0; p < r->seats; p++) {
            int s = r->ports[p];
            uint8_t *x = b + p * w;
            if (r->absent >> p & 1) p2_ls_pad_absent(x, w);
            else if (f < r->delay || s < 0 || (r->dead >> s & 1) || !(has >> s & 1)) memset(x, 0, (size_t)w);
            else if (was && s == r->last_src) memcpy(x, r->loc_pad, (size_t)w);    /* not idle: a button it holds would be pressed twice */
            else {
                memcpy(x, pad_at(r, f, s), (size_t)w);
                if (r->latch_has[p] && r->latch[p] < f && !p2_ls_pad_is_sync(x, w)) x[0] |= P2_LS_START_BIT;
            }
            if (s >= 0 && r->mute_has[s] && !p2_ls_pad_is_sync(x, w) && !p2_ls_pad_is_absent(x, w))
                for (int i = 0; i < w; i++) {
                    r->mute[s * w + i] &= x[i];
                    x[i] &= (uint8_t)~r->mute[s * w + i];
                }
        }
        memset(r->latch_has, 0, sizeof r->latch_has);
        sync = f >= r->delay && syncing(r, f, has);
        if (sync) {
            /* a console waits at a sync point: every port with no console (empty, or a bench player) is there too */
            int all = 1, wait = 0;
            uint8_t wl[P2_LS_SRC_MAX];
            int nw = watching(r, wl);
            for (int p = 0; p < r->seats; p++) {
                int s = r->ports[p];
                if (!(s >= 0 && (r->consoles >> s & 1) && !(r->dead >> s & 1) && !(r->absent >> p & 1))) p2_ls_pad_sync(b + p * w, w);
                if (!p2_ls_pad_is_sync(b + p * w, w)) all = 0;
            }
            for (int i = 0; i < nw; i++)
                if (!((has >> wl[i] & 1) && p2_ls_pad_is_sync(pad_at(r, f, wl[i]), w))) wait = 1;
            if (wait && all) memset(b, 0, (size_t)w);   /* a watching console is not there yet: the wait goes on */
        }
        same = r->next > r->first && !memcmp(b, bundle_at(r, r->next - 1), r->row);
        if (r->lower && r->next && f >= r->delay && same && at_break) {
            drop_row(r, f);
            r->lower--;
            r->shift--;
            r->changed = r->next;
            r->pnext++;
            continue;
        }
        r->quiet = sync ? (r->quiet + 1 > r->breaks ? r->quiet + 1 : r->breaks) : same ? r->quiet + 1 : 0;
        bundle(r, b, f, was ? -1 : (int)((uint32_t)f % AHEAD), has);    /* no loop is timed on a pad from before the stretch ended */
        drop_row(r, f);
        r->pnext++;
        out++;
    }
    return out;
}

/* ---- who is there ---- */

void p2_ls_relay_heard(p2_ls_relay_t *r, double now, int src)
{
    if (src >= 0 && src < r->nsrc) r->heard[src] = now;
}

void p2_ls_relay_seen_alive(p2_ls_relay_t *r, int src, double t)
{
    if (src >= 0 && src < r->nsrc && t > r->alive[src]) r->alive[src] = t;
}

void p2_ls_relay_window(p2_ls_relay_t *r, double *late_ms, uint32_t *held)     /* h:4549 */
{
    for (int p = 0; p < r->seats; p++) {
        int s = r->ports[p];
        late_ms[p] = P2_LS_NO_T;
        held[p] = 0;
        if (s < 0) continue;
        if (r->late_n[s]) late_ms[p] = r->late_sum[s] * 1000.0 / r->late_n[s];
        held[p] = r->last[s] - r->last_mark[s];
    }
    for (int s = 0; s < r->nsrc; s++) {
        r->late_sum[s] = 0.0;
        r->late_n[s] = 0;
        r->last_mark[s] = r->last[s];
    }
}

uint32_t p2_ls_relay_check_lost(p2_ls_relay_t *r, double now, int own)         /* h:4562 */
{
    uint32_t gone = 0;
    for (int s = 0; s < r->nsrc; s++)
        if (s != own && !(r->dead >> s & 1) && now - r->heard[s] >= P2_LS_LOST_S) gone |= BIT(s);
    r->dead |= gone;
    return gone;
}

uint32_t p2_ls_relay_check_no_show(p2_ls_relay_t *r, double now, int own)      /* h:4569 */
{
    uint8_t gone[P2_LS_SEATS_MAX + P2_LS_SRC_MAX], pl[P2_LS_SEATS_MAX];
    int n;
    if (r->lined_up) return 0;
    n = p2_ls_relay_missing(r, gone);
    return p2_ls_relay_no_show_of(r, now, own, gone, n, p2_ls_relay_played(r, pl));
}

uint32_t p2_ls_relay_no_show_of(p2_ls_relay_t *r, double now, int own, const uint8_t *gone, int n, int played)
{
    uint32_t late = 0, out = 0;
    int any = 0;
    for (int i = 0; i < n; i++) if (gone[i] == own || now - r->alive[gone[i]] < r->no_show) any = 1;
    if (n == played && any) return 0;
    for (int i = 0; i < n; i++) {
        if (gone[i] == own) continue;
        late |= BIT(gone[i]);
        if (now - r->alive[gone[i]] >= r->no_show) out |= BIT(gone[i]);
    }
    r->spared = now - r->t_start >= r->no_show ? late & ~out : 0;
    r->dead |= out;
    return out;
}

/* ---- the consoles' checks ---- */

int32_t p2_ls_relay_frame_now(const p2_ls_relay_t *r)
{
    return r->at == P2_LS_NONE ? r->next : r->at;
}

void p2_ls_relay_put_hash(p2_ls_relay_t *r, int src, int32_t frame, uint8_t h)         /* h:4585 */
{
    int32_t now;
    struct p2_ls_check_row *row;
    uint8_t *v;
    int part, n = 0, differ = 0, consoles = 0;
    uint8_t first = 0;
    if (src < 0 || src >= r->nsrc || (r->dead >> src & 1)) return;
    r->consoles |= BIT(src);
    if (r->check_at[src] == P2_LS_NONE) r->check_at[src] = 0;
    if (frame > r->check_at[src]) r->check_at[src] = frame;
    now = p2_ls_relay_frame_now(r);
    if (!(frame >= now - KEEP && frame - now < KEEP)) return;
    row = &r->chk[(uint32_t)(frame >> 2) % P2_LS_CHECK_ROWS];
    v = r->chk_v + (size_t)((uint32_t)(frame >> 2) % P2_LS_CHECK_ROWS) * r->nsrc;
    if (row->frame != frame) {
        row->frame = frame;
        row->has = 0;
        row->bad = 0;
    }
    if ((row->has >> src & 1) && v[src] == h) return;   /* sent again: compared when it came first (h:4657) */
    if (!(row->has >> src & 1)) {
        int others = 0, one = -1;
        for (int s = 0; s < r->nsrc; s++) if (row->has >> s & 1) { others++; one = s; }
        if (others == 1) r->checked_n++;        /* the frame's first compare: its first check counts with this one */
        for (int k = 0; k < 2; k++) {
            int s = k ? src : one;
            if (k ? !others : others != 1) continue;
            r->checked_n_of[s]++;
            if (r->checked_last[s] == P2_LS_NONE) r->checked_last[s] = 0;
            if (frame > r->checked_last[s]) r->checked_last[s] = frame;
        }
    }
    row->has |= BIT(src);
    v[src] = h;
    part = r->parts ? frame >> 2 & 3 : -1;
    for (int s = 0; s < r->nsrc; s++)
        if (row->has >> s & 1) {
            if (n && v[s] != first) differ = 1;
            if (!n) first = v[s];
            n++;
        }
    for (int s = 0; s < r->nsrc; s++) consoles += r->consoles >> s & 1;
    if (differ && !row->bad) {
        row->bad = 1;
        if (part >= 0 && r->part_first[part] == P2_LS_NONE) {
            r->part_first[part] = frame;
            r->part_first_ok[part] = r->part_ok[part];
        }
        if (part == 3) r->hints++;      /* LS_HINTS, h:511: the CD part may differ in a game that has not split */
        else {
            r->desync++;
            if (r->first_desync == P2_LS_NONE) r->first_desync = frame;
        }
    } else if (part >= 0 && r->part_first[part] == P2_LS_NONE && n >= (consoles > 2 ? consoles : 2)) {
        if (r->part_ok[part] == P2_LS_NONE) r->part_ok[part] = -1;
        if (frame > r->part_ok[part]) r->part_ok[part] = frame;
    }
}
