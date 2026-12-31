/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the pick list (p2_lobby_picks.h). */
#include "p2_lobby_picks.h"

#include <string.h>

static int same_title(const p2_pick_t *a, const p2_pick_t *b)
{
    return a->title_len == b->title_len && !memcmp(a->title, b->title, a->title_len);
}

/* a's place before b's: a room's rows by (not here, not playable, title, id), a pair's by (not playable, title,
 * id) (h:13083, h:11804) */
static int before(int mode, const p2_pick_t *a, const p2_pick_t *b)
{
    unsigned n = a->title_len < b->title_len ? a->title_len : b->title_len;
    int      c;
    if (mode == P2_PICKS_ROOM && ((a->flags ^ b->flags) & P2_PICK_HERE)) return a->flags & P2_PICK_HERE;
    if ((a->flags ^ b->flags) & P2_PICK_PLAYABLE) return a->flags & P2_PICK_PLAYABLE;
    c = memcmp(a->title, b->title, n);
    if (c) return c < 0;
    if (a->title_len != b->title_len) return a->title_len < b->title_len;
    return a->id < b->id;
}

typedef struct {
    int        mode;
    p2_pick_t *rows;
    unsigned   n, cap;
    int        lost;                    /* a row did not fit: the array no longer says which games were seen */
} list_t;

static void put(list_t *l, const p2_pick_t *r)
{
    unsigned k;
    if (l->n == l->cap) {
        l->lost = 1;
        if (!l->cap || !before(l->mode, r, &l->rows[l->n - 1])) return;
        l->n--;
    }
    for (k = l->n; k > 0 && before(l->mode, r, &l->rows[k - 1]); k--) l->rows[k] = l->rows[k - 1];
    l->rows[k] = *r;
    l->n++;
}

/* game id is one of the first `upto` of that side's */
static int listed(int (*side)(void *, unsigned, p2_pick_t *), void *ctx, unsigned upto, uint32_t id)
{
    p2_pick_t g;
    unsigned  i;
    for (i = 0; i < upto && side(ctx, i, &g); i++) {
        if (g.id == id) return 1;
    }
    return 0;
}

static int titled(int (*side)(void *, unsigned, p2_pick_t *), void *ctx, const p2_pick_t *like)
{
    p2_pick_t g;
    unsigned  i;
    for (i = 0; side(ctx, i, &g); i++) {
        if (same_title(&g, like)) return 1;
    }
    return 0;
}

/* a room's row was put already (as the array says while it holds every row; else as the two sides say) */
static int seen(const list_t *l, const p2_picks_src_t *src, unsigned upto, uint32_t id)
{
    unsigned k;
    for (k = 0; k < l->n; k++) {
        if (l->rows[k].id == id) return 1;
    }
    return l->lost && (listed(src->mine, src->ctx, ~0u, id) || listed(src->theirs, src->ctx, upto, id));
}

unsigned p2_picks_build(int mode, const p2_picks_src_t *src, p2_pick_t *rows, unsigned cap)
{
    list_t    l;
    p2_pick_t g;
    unsigned  i;
    l.mode = mode;
    l.rows = rows;
    l.n = 0;
    l.cap = cap;
    l.lost = 0;
    for (i = 0; src->mine(src->ctx, i, &g); i++) {
        if (mode == P2_PICKS_ALONE) {       /* the card's list as it is */
            if (l.n == cap) break;
            g.flags = P2_PICK_HERE | P2_PICK_PLAYABLE;
            rows[l.n++] = g;
            continue;
        }
        if (mode == P2_PICKS_ROOM) g.flags = src->room_flags(src->ctx, g.id);
        else if (listed(src->theirs, src->ctx, ~0u, g.id)) g.flags = P2_PICK_HERE | P2_PICK_THEIRS | P2_PICK_PLAYABLE;
        else g.flags = (uint8_t)(P2_PICK_HERE | (titled(src->theirs, src->ctx, &g) ? P2_PICK_OTHER_VERSION : 0));
        put(&l, &g);
    }
    for (i = 0; mode != P2_PICKS_ALONE && src->theirs(src->ctx, i, &g); i++) {
        if (mode == P2_PICKS_ROOM) {        /* the first title met stands, ours before theirs */
            if (seen(&l, src, i, g.id)) continue;
            g.flags = src->room_flags(src->ctx, g.id);
        } else {                            /* a game of both sides has our title: put above */
            if (listed(src->mine, src->ctx, ~0u, g.id)) continue;
            g.flags = (uint8_t)(P2_PICK_THEIRS | (titled(src->mine, src->ctx, &g) ? P2_PICK_OTHER_VERSION : 0));
        }
        put(&l, &g);
    }
    return l.n;
}

static uint32_t mix(uint32_t h, const uint8_t *p, size_t n)     /* FNV-1a */
{
    while (n--) h = (h ^ *p++) * 16777619u;
    return h;
}

uint8_t p2_picks_gen(p2_picks_gen_t *g, int mode, unsigned who, const p2_pick_t *rows, unsigned n, uint8_t first)
{
    /* what the helper compares: whose list (a room 0x100, a partner's index, 0 alone) and its rows */
    uint8_t  head[2];
    uint32_t h = 2166136261u;
    unsigned key = mode == P2_PICKS_ROOM ? 0x100u : mode == P2_PICKS_PAIR ? who & 0xFFu : 0u, i;   /* an index is under 0x100 */
    head[0] = (uint8_t)(key >> 8);
    head[1] = (uint8_t)key;
    h = mix(h, head, 2);                /* each row says its own length: no count is needed */
    for (i = 0; i < n; i++) {
        uint8_t r[6];
        r[0] = (uint8_t)(rows[i].id >> 24);
        r[1] = (uint8_t)(rows[i].id >> 16);
        r[2] = (uint8_t)(rows[i].id >> 8);
        r[3] = (uint8_t)rows[i].id;
        r[4] = rows[i].flags;
        r[5] = rows[i].title_len;
        h = mix(mix(h, r, 6), rows[i].title, rows[i].title_len);
    }
    if (!g->has) g->gen = first;
    else if (g->sum != h) g->gen = (uint8_t)(g->gen % 255 + 1);
    g->has = 1;
    g->sum = h;
    return g->gen;
}

size_t p2_picks_page(const p2_pick_t *rows, unsigned n, uint8_t gen, int busy, unsigned start, uint8_t *out, size_t cap)
{
    size_t   at = 5;
    unsigned i, k, shown = 0;
    for (i = start; i < n; i++) {
        const p2_pick_t *r = &rows[i];
        if (at + 6u + r->title_len > cap) break;
        out[at] = (uint8_t)(r->id >> 24);
        out[at + 1] = (uint8_t)(r->id >> 16);
        out[at + 2] = (uint8_t)(r->id >> 8);
        out[at + 3] = (uint8_t)r->id;
        out[at + 4] = r->flags;
        out[at + 5] = r->title_len;
        for (k = 0; k < r->title_len; k++) out[at + 6 + k] = r->title[k] < 0x80 ? r->title[k] : '?';
        at += 6u + r->title_len;
        shown++;
    }
    out[0] = gen;
    out[1] = busy ? 0x40 : 0;           /* F_GAMES_BUSY */
    out[2] = (uint8_t)(n > 255 ? 255 : n);
    out[3] = (uint8_t)start;
    out[4] = (uint8_t)shown;
    return at;
}
