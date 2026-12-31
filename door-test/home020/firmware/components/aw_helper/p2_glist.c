/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the peers' game lists (p2_glist.h says what and where in the helper). */
#include <string.h>
#include "p2_glist.h"

#define L_PLAIN 0x10            /* INFO's L_PLAIN */

static uint32_t bit(unsigned slot) { return (uint32_t)1 << slot; }
static int used(const p2_gl_game_t *e) { return (e->has | e->part) != 0; }

void p2_glist_init(p2_glist_t *g, p2_gl_game_t *games, size_t cap)
{
    memset(g, 0, sizeof *g);
    g->games = games; g->cap = (uint16_t)(cap > 0xFFFF ? 0xFFFF : cap);
    if (games) memset(games, 0, g->cap * sizeof *games);
}

static void forget(p2_glist_t *g, unsigned slot, int list, int part)
{
    uint32_t keep = ~bit(slot);
    for (unsigned k = 0; k < g->cap; k++) {
        if (list) g->games[k].has &= keep;
        if (part) g->games[k].part &= keep;
    }
}

static size_t top(const p2_glist_t *g)
{
    size_t k = g->cap;
    while (k > 0 && !used(&g->games[k - 1])) k--;
    return k;
}

int p2_glist_lend(p2_glist_t *g, p2_gl_game_t *games, size_t cap)
{
    size_t keep = top(g);
    if (cap > 0xFFFF) cap = 0xFFFF;
    if (cap < keep || (games == NULL && cap)) return -1;
    if (keep && games != g->games) memmove(games, g->games, keep * sizeof *games);
    if (cap > keep) memset(games + keep, 0, (cap - keep) * sizeof *games);
    g->games = games; g->cap = (uint16_t)cap;
    return 0;
}

size_t p2_glist_rows(const p2_glist_t *g)
{
    size_t n = 0;
    for (unsigned k = 0; k < g->cap; k++) n += (size_t)used(&g->games[k]);
    return n;
}

unsigned p2_glist_again(p2_glist_t *g)
{
    unsigned n = 0;
    for (unsigned k = 0; k < P2_MAX_PEERS; k++)
        if (g->peer[k].lacks && !g->peer[k].again) { g->peer[k].again = 1; n++; }
    return n;
}

void p2_glist_peer_new(p2_glist_t *g, unsigned slot)
{
    if (slot >= P2_MAX_PEERS) return;
    forget(g, slot, 1, 1);
    memset(&g->peer[slot], 0, sizeof g->peer[slot]);
}

int p2_glist_info(p2_glist_t *g, uint64_t now, unsigned slot, int members, uint8_t lflags, uint8_t games_gen)
{
    p2_gl_peer_t *p;
    int ask = 0;
    if (slot >= P2_MAX_PEERS) return 0;
    p = &g->peer[slot];
    if (members && !(lflags & L_PLAIN) && !(p->has_have && p->have == games_gen) &&
        (!p->has_asked || now - p->asked > P2_GL_ASK_US)) {
        p->has_asked = 1; p->asked = now;
        ask = 1;
    }
    if (members && !(lflags & L_PLAIN) && p->again && !ask && (!p->has_asked || now - p->asked > P2_GL_ASK_US)) {
        p->has_asked = 1; p->asked = now;                   /* its list left rows out: asked again (p2_glist_again) */
        ask = 1;
    }
    if (lflags & L_PLAIN) {                                 /* h:2916: a plain console has no list */
        p->lacks = p->again = 0;
        forget(g, slot, 1, 0);
        p->listed = 0; p->n = 0;
        p->has_have = 1; p->have = games_gen;
    }
    return ask;
}

int p2_glist_asked(p2_glist_t *g, uint64_t now, unsigned slot, int plain)
{
    p2_gl_peer_t *p;
    if (slot >= P2_MAX_PEERS) return 0;
    p = &g->peer[slot];
    if (p->has_answered && now - p->answered < P2_GL_ANSWER_US) return 0;
    if (plain) return 0;                                    /* no list now: not an empty one */
    p->has_answered = 1; p->answered = now;
    return 1;
}

size_t p2_glist_page(const p2_gl_src_t *src, unsigned total, uint8_t gen, unsigned start, uint8_t out[P2_GL_PAGE_MAX])
{
    unsigned n = start < total ? total - start : 0;
    size_t at = 6;
    if (n > P2_GL_ROWS) n = P2_GL_ROWS;
    out[0] = gen; out[1] = (uint8_t)(total >> 8); out[2] = (uint8_t)total;
    out[3] = (uint8_t)(start >> 8); out[4] = (uint8_t)start; out[5] = (uint8_t)n;
    for (unsigned k = 0; k < n; k++) {
        uint32_t id = src->id(src->ctx, start + k);
        uint8_t t[P2_GL_TITLE];
        size_t tl = src->title(src->ctx, start + k, t);
        if (tl > P2_GL_TITLE) tl = P2_GL_TITLE;
        out[at] = (uint8_t)(id >> 24); out[at + 1] = (uint8_t)(id >> 16); out[at + 2] = (uint8_t)(id >> 8); out[at + 3] = (uint8_t)id;
        out[at + 4] = (uint8_t)tl;
        for (size_t j = 0; j < tl; j++) out[at + 5 + j] = t[j] < 0x80 ? t[j] : (uint8_t)'?';   /* _pack_str: ASCII, else ? */
        at += 5 + tl;
    }
    return at;
}

static p2_gl_game_t *find(const p2_glist_t *g, uint32_t id)
{
    for (unsigned k = 0; k < g->cap; k++) if (used(&g->games[k]) && g->games[k].id == id) return &g->games[k];
    return NULL;
}

static uint32_t row_id(const uint8_t *b) { return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]; }

size_t p2_glist_need(const p2_glist_t *g, unsigned slot, const uint8_t *body, size_t n)
{
    size_t need = top(g), off = 6, at = 6;
    unsigned rows, k, j, fresh = 0;
    if (slot >= P2_MAX_PEERS || n < 6) return need;
    rows = body[5];
    for (k = 0; k < rows; k++) {                            /* as p2_glist_games reads it: all rows or none */
        size_t tl;
        if (off + 5 > n) return need;
        tl = body[off + 4];
        if (tl > P2_GL_TITLE || off + 5 + tl > n) return need;
        off += 5u + tl;
    }
    for (k = 0, off = 6; k < rows; k++) {                   /* games the table has not, each once */
        int seen = find(g, row_id(body + off)) != NULL;
        for (j = 0, at = 6; j < k && !seen; j++) { seen = row_id(body + at) == row_id(body + off); at += 5u + body[at + 4]; }
        fresh += (unsigned)!seen;
        off += 5u + body[off + 4];
    }
    for (k = 0; fresh && k < g->cap; k++)                   /* they take the first free rows */
        if (!used(&g->games[k])) { fresh--; if (k + 1 > need) need = k + 1; }
    return fresh ? g->cap + fresh : need;
}

int p2_glist_games(p2_glist_t *g, unsigned slot, const uint8_t *body, size_t n)
{
    p2_gl_peer_t *p;
    unsigned gen, total, start, rows, k, got = 0;
    size_t off = 6;
    if (slot >= P2_MAX_PEERS || n < 6) return 0;
    p = &g->peer[slot];
    gen = body[0]; total = (unsigned)body[1] << 8 | body[2]; start = (unsigned)body[3] << 8 | body[4]; rows = body[5];
    for (k = 0; k < rows; k++) {                            /* every row is read before anything changes */
        if (off + 5 > n) return 0;
        if (body[off + 4] > P2_GL_TITLE || off + 5 + body[off + 4] > n) return 0;
        off += 5u + body[off + 4];
    }
    if (!p->has_part || p->part_gen != gen) {               /* h:2948: another generation starts over */
        forget(g, slot, 0, 1);
        p->has_part = 1; p->part_gen = (uint8_t)gen; p->n_parts = 0;
        p->part_short = 0;
    }
    for (k = 0; k < p->n_parts && p->parts[k].start != start; k++) {}
    if (k == p->n_parts) {
        if (p->n_parts == P2_GL_PARTS) { g->parts_over++; return 0; }
        p->n_parts++;
        p->parts[k].start = (uint16_t)start;
    }
    p->parts[k].n = (uint8_t)rows;
    for (k = 0, off = 6; k < rows; k++) {
        uint32_t id = (uint32_t)body[off] << 24 | (uint32_t)body[off + 1] << 16 | (uint32_t)body[off + 2] << 8 | body[off + 3];
        unsigned tl = body[off + 4];
        p2_gl_game_t *e = find(g, id);
        if (e == NULL) {
            for (unsigned j = 0; e == NULL && j < g->cap; j++) if (!used(&g->games[j])) e = &g->games[j];
            if (e != NULL) {
                e->id = id; e->title_len = (uint8_t)tl;
                for (unsigned j = 0; j < tl; j++) {         /* _shown: printable ASCII, a ? for anything else */
                    uint8_t ch = body[off + 5 + j];
                    e->title[j] = ch >= 0x20 && ch <= 0x7E ? ch : (uint8_t)'?';
                }
            }
        }
        if (e != NULL) e->part |= bit(slot); else { g->left_out++; p->part_short = 1; }
        off += 5u + tl;
    }
    for (k = 0; k < p->n_parts; k++) got += p->parts[k].n;
    if (got < total) return 0;
    p->n = 0;                                               /* h:2953: the arrived list is its list now */
    for (k = 0; k < g->cap; k++) {
        p2_gl_game_t *e = &g->games[k];
        if (e->part & bit(slot)) { e->has |= bit(slot); e->part &= ~bit(slot); p->n++; }
        else e->has &= ~bit(slot);
    }
    p->lacks = p->part_short; p->again = 0; p->part_short = 0;
    p->listed = 1; p->has_have = 1; p->have = (uint8_t)gen;
    p->has_part = 0; p->n_parts = 0;
    return 1;
}

int p2_glist_use(const p2_glist_t *g, unsigned slot, int members, uint8_t lflags, uint8_t games_gen, int game)
{
    const p2_gl_peer_t *p;
    if (slot >= P2_MAX_PEERS) return 0;
    p = &g->peer[slot];
    return members && !(lflags & L_PLAIN) && p->listed && p->n && ((p->has_have && p->have == games_gen) || !game);
}

int p2_glist_has(const p2_glist_t *g, unsigned slot, uint32_t game)
{
    const p2_gl_game_t *e = slot < P2_MAX_PEERS ? find(g, game) : NULL;
    return e != NULL && (e->has & bit(slot)) != 0;
}

const p2_gl_game_t *p2_glist_next(const p2_glist_t *g, unsigned slot, unsigned *it)
{
    if (slot >= P2_MAX_PEERS) return NULL;
    while (*it < g->cap) {
        const p2_gl_game_t *e = &g->games[(*it)++];
        if (e->has & bit(slot)) return e;
    }
    return NULL;
}

size_t p2_glist_title(const p2_glist_t *g, uint32_t mask, uint32_t game, uint8_t title[P2_GL_TITLE])
{
    const p2_gl_game_t *e = find(g, game);
    if (e == NULL || !(e->has & mask)) return 0;
    memcpy(title, e->title, e->title_len);
    return e->title_len;
}

int p2_glist_no_list(const p2_glist_t *g, unsigned who, const p2_gl_who_t *w)
{
    if (who == P2_GL_SELF) return !w->game && w->plain;
    return who < P2_MAX_PEERS && w->known && !w->game && !g->peer[who].listed;
}

void p2_glist_note(p2_glist_t *g, uint64_t now, unsigned who, const p2_gl_who_t *w)
{
    if (who > P2_GL_SELF) return;
    if (w->known && (w->here || g->has_since[who]) && p2_glist_no_list(g, who, w)) {
        if (!g->has_since[who]) { g->has_since[who] = 1; g->since[who] = now; }
    } else g->has_since[who] = 0;
}

int p2_glist_sends_list(const p2_gl_who_t *w, unsigned who)
{
    return w->known && ((w->xflags & P2_GL_X_SENDS_LIST) || (who != P2_GL_SELF && !w->plain));
}

int p2_glist_list_due(const p2_glist_t *g, uint64_t now, unsigned who, const p2_gl_who_t *w)
{
    if (who > P2_GL_SELF || !p2_glist_no_list(g, who, w) || (w->xflags & P2_GL_X_NO_CARD)) return 0;
    return !g->has_since[who] || now - g->since[who] < P2_GL_WAIT_US;
}

void p2_glist_end_wait(p2_glist_t *g, uint64_t now, unsigned who, const p2_gl_who_t *w)
{
    if (p2_glist_list_due(g, now, who, w) && !p2_glist_sends_list(w, who)) {
        g->has_since[who] = 1; g->since[who] = now - P2_GL_WAIT_US;
    }
}

int p2_glist_no_games(const p2_glist_t *g, uint64_t now, unsigned who, const p2_gl_who_t *w)
{
    if (who > P2_GL_SELF) return 0;
    if (p2_glist_no_list(g, who, w)) {
        if (w->xflags & P2_GL_X_NO_CARD) return P2_GL_OUT_CARD;
        return p2_glist_list_due(g, now, who, w) ? 0 : p2_glist_sends_list(w, who) ? P2_GL_OUT_UNREAD : P2_GL_OUT_NONE;
    }
    if (who == P2_GL_SELF) return w->game || w->own ? 0 : P2_GL_OUT_NONE;
    return w->known && !w->game && !g->peer[who].n ? P2_GL_OUT_NONE : 0;
}

int p2_glist_out_why(const p2_glist_t *g, uint64_t now, unsigned who, const p2_gl_who_t *w)
{
    int r = p2_glist_no_games(g, now, who, w);
    return r ? r : p2_glist_list_due(g, now, who, w) ? P2_GL_OUT_UNREAD : 0;
}
