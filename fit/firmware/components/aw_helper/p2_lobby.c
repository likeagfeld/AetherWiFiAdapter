/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the console's lobby session. See p2_lobby.h. Each rule here is Rudger's helper's
 * (sbhelper.py: Helper.handle, _my_games, _room_do, Links.state_body, Rooms.rooms_body and room_body). */
#include "p2_lobby.h"

#include <string.h>

#define STATE_PAGE     5        /* rows of a STATE page to a version 5+ console */
#define OLD_STATE_ROWS 6        /* rows of the one STATE an older console gets */
#define STATE_ROW      20
#define GAME_HERE      0x01     /* a GAMES row's flags (h:255) */
#define GAME_PLAYABLE  0x04
#define DEAD           0xFF     /* title_len of a page's entry that does not reach the list */

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t mix(uint32_t h, const uint8_t *p, size_t n)     /* FNV-1a, the length first */
{
    size_t i;
    h = (h ^ (uint8_t)n) * 16777619u;
    for (i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

static uint8_t gen_of(p2_lobby_t *s, p2_gen_t *g, uint32_t hash)
{
    if (!g->seen) {
        g->gen = s->m->random(s->m->ctx);
        if (!g->gen) g->gen = 1;
        g->seen = 1;
    } else if (g->hash != hash) {
        g->gen = (uint8_t)(g->gen % 255 + 1);
    }
    g->hash = hash;
    return g->gen;
}

static void event(p2_lobby_t *s, int what, const void *arg)
{
    s->m->event(s->m->ctx, what, arg);
}

static int send(uint8_t type, uint8_t seq, const uint8_t *body, size_t n, uint8_t *out, size_t cap, size_t *out_len)
{
    size_t len = ael_enc_frame(type, seq, body, n, out, cap);
    if (!len) return P2_LOBBY_NONE;
    *out_len = len;
    return P2_LOBBY_REPLY;
}

static int send2(uint8_t type, uint8_t seq, uint8_t a, uint8_t b, uint8_t *out, size_t cap, size_t *out_len)
{
    uint8_t body[2];
    body[0] = a;
    body[1] = b;
    return send(type, seq, body, 2, out, cap, out_len);
}

#define OK(arg)     send2(AEL_T_OK, f->seq, 0, (arg), out, cap, out_len)
#define ERROR(code) send2(AEL_T_ERROR, f->seq, (code), 0, out, cap, out_len)

void p2_lobby_init(p2_lobby_t *s, const p2_model_t *m, uint32_t caps, const uint8_t *name, size_t name_len,
                   p2_game_t *games, size_t games_cap)
{
    memset(s, 0, sizeof(*s));
    s->m = m;
    s->caps = caps;
    if (name_len > AEL_NAME_MAX) name_len = AEL_NAME_MAX;
    if (name_len) memcpy(s->name, name, name_len);
    s->name_len = (uint8_t)name_len;
    s->games = games;
    s->games_cap = (uint16_t)(games_cap > 0xFFFF ? 0xFFFF : games_cap);
}

void p2_lobby_picks(p2_lobby_t *s, p2_pick_t *rows, size_t cap)
{
    s->picks = rows;
    s->picks_cap = (uint16_t)(cap > 0xFFFF ? 0xFFFF : cap);
    s->n_picks = 0;
}

size_t p2_lobby_games_need(const p2_lobby_t *s, const ael_frame_t *f)
{
    size_t        held = (size_t)s->n_games + s->n_part;
    ael_mygames_t mg;
    uint16_t      i, had = 0;
    if (f == NULL || f->type != AEL_T_MY_GAMES || ael_mygames_parse(f->body, f->len, &mg)) return held;
    if (mg.flags & (AEL_MYG_UNREAD | AEL_MYG_CLEAR)) return held;
    if (!s->part_seen || s->part_gen != mg.gen)         /* the pages so far go, but are held until the frame is in */
        return held > (size_t)s->n_games + mg.n ? held : (size_t)s->n_games + mg.n;
    for (i = 0; i < s->n_part; i++)
        if (s->games[s->n_games + i].page == mg.start) had++;                       /* this page again */
    return held - had + mg.n;
}

size_t p2_lobby_picks_need(const p2_lobby_t *s, size_t theirs)
{
    size_t n = (s->has_list ? s->n_games : 1u) + theirs;
    return n > P2_PICKS_ROWS ? P2_PICKS_ROWS : n;
}

int p2_lobby_games_lend(p2_lobby_t *s, p2_game_t *games, size_t games_cap)
{
    size_t held = (size_t)s->n_games + s->n_part;
    if (games_cap > 0xFFFF) games_cap = 0xFFFF;
    if (held > games_cap) return -1;
    if (games != s->games && held) memmove(games, s->games, held * sizeof(*games));
    s->games = games;
    s->games_cap = (uint16_t)games_cap;
    return 0;
}

void p2_lobby_call(p2_lobby_t *s)
{
    s->hello = 0;
    s->call_caps = 0;
    s->hello_game = 0;
    s->do_seen = 0;
    p2_load_call(&s->load);
}

static void acts(p2_lobby_t *s, unsigned bits)
{
    if (bits) s->m->acts(s->m->ctx, bits);
}

void p2_lobby_call_ended(p2_lobby_t *s)
{
    event(s, P2_EV_CALL_ENDED, &s->hello);
    p2_load_call_ended(&s->load);
}

void p2_lobby_reattached(p2_lobby_t *s) { s->load.c_loading = 0; }     /* Server._keep_line_frame, h:14963 */

void p2_lobby_tick(p2_lobby_t *s) { acts(s, p2_load_tick(&s->load, s->now)); }

static int in_list(const p2_lobby_t *s, uint32_t game);

void p2_lobby_partner_pick(p2_lobby_t *s, uint32_t game)
{
    p2_play_t f;
    s->m->play(s->m->ctx, &f);
    acts(s, p2_load_partner_pick(&s->load, &f, game, s->has_list, s->has_list && in_list(s, game)));
}

void p2_lobby_unstart(p2_lobby_t *s, uint32_t game) { acts(s, p2_load_unstart(&s->load, game)); }

void p2_lobby_start_cancelled(p2_lobby_t *s, uint32_t game)
{
    p2_play_t f;
    s->m->play(s->m->ctx, &f);
    acts(s, p2_load_start_cancelled(&s->load, &f, game));
}

/* ---- the game and its title: HELLO and MY_GAME ---- */
static int set_game(p2_lobby_t *s, uint32_t game, const uint8_t *title, uint8_t len)
{
    unsigned i;
    s->game = s->load.con_game = game;      /* the Helper's one "game": HELLO's, then MY_GAME's */
    s->title_len = len;
    s->title_unread = 0;                /* the helper keeps such a byte apart from a ? (its replacement character) */
    for (i = 0; i < len; i++) s->title_unread |= title[i] >= 0x80 ? (uint32_t)1 << i : 0;
    if (len) memcpy(s->title, title, len);
    ael_text_ascii(s->title, len, 0);
    return 1;
}

/* ---- the card's list ---- */
static void drop_list(p2_lobby_t *s)
{
    s->has_list = 0;
    s->n_games = 0;
}

static void drop_pages(p2_lobby_t *s)
{
    s->n_part = 0;
    s->part_seen = 0;
    s->part_ord = 0;
    memset(s->page_came, 0, sizeof(s->page_came));
}

static int in_list(const p2_lobby_t *s, uint32_t game)
{
    uint16_t i;
    for (i = 0; i < s->n_games; i++)
        if (s->games[i].id == game) return 1;
    return 0;
}

static int title_after(const p2_game_t *a, const p2_game_t *b)     /* a sorts after b: by title, then id */
{
    uint8_t n = a->title_len < b->title_len ? a->title_len : b->title_len;
    int     c = n ? memcmp(a->title, b->title, n) : 0;
    if (c) return c > 0;
    if (a->title_len != b->title_len) return a->title_len > b->title_len;
    return a->id > b->id;
}

/* The pages are the list: of one id sent twice the later page's stays (pages in the order their starts first
 * came, as the helper's dict keeps them), id 0 is no game, and the list is kept by title. */
static void pages_to_list(p2_lobby_t *s)
{
    p2_game_t *part = s->games + s->n_games;
    uint16_t   i, j, n = 0;
    for (i = 0; i < s->n_part; i++) {
        const p2_game_t *a = &part[i];
        int              dead = a->id == 0;
        for (j = 0; j < s->n_part && !dead; j++) {
            const p2_game_t *b = &part[j];
            uint8_t          oa = s->page_ord[a->page], ob = s->page_ord[b->page];
            dead = j != i && b->id == a->id && (ob > oa || (ob == oa && j > i));
        }
        part[i].title_len = (uint8_t)(dead ? DEAD : part[i].title_len);
    }
    for (i = 0; i < s->n_part; i++) {       /* down over the old list, then into place by title */
        p2_game_t g = part[i];
        if (g.title_len == DEAD) continue;
        for (j = n; j > 0 && title_after(&s->games[j - 1], &g); j--) s->games[j] = s->games[j - 1];
        s->games[j] = g;
        n++;
    }
    s->n_games = n;
    s->has_list = 1;
    drop_pages(s);
}

static int my_games(p2_lobby_t *s, const ael_frame_t *f, uint8_t *out, size_t cap, size_t *out_len)
{
    ael_mygames_t mg;
    ael_game_t    g;
    p2_game_t    *part;
    uint16_t      i, keep = 0, had = 0;
    uint8_t       unread;
    if (ael_mygames_parse(f->body, f->len, &mg)) return ERROR(AEL_E_BAD_BODY);
    if (mg.flags & (AEL_MYG_UNREAD | AEL_MYG_CLEAR)) {
        unread = (mg.flags & AEL_MYG_UNREAD) != 0;
        event(s, P2_EV_CARD, &unread);
        drop_list(s);
        drop_pages(s);
        event(s, P2_EV_GAMES, NULL);
        return OK(0);
    }
    if (!s->part_seen || s->part_gen != mg.gen) {       /* a page of another list: the pages so far are dropped */
        drop_pages(s);
        s->part_seen = 1;
        s->part_gen = mg.gen;
    }
    part = s->games + s->n_games;
    for (i = 0; i < s->n_part; i++)
        if (part[i].page == mg.start) had++;
    if ((size_t)s->n_games + s->n_part - had + mg.n > s->games_cap) {
        s->games_short = 1;
        return ERROR(AEL_E_BAD_BODY);
    }
    if (!(s->page_came[mg.start >> 3] & (1u << (mg.start & 7)))) {     /* a page keeps the place it first came in */
        s->page_came[mg.start >> 3] |= (uint8_t)(1u << (mg.start & 7));
        s->page_ord[mg.start] = (uint8_t)s->part_ord++;
    }
    for (i = 0; i < s->n_part; i++)                     /* this page again: its entries are replaced */
        if (part[i].page != mg.start) part[keep++] = part[i];
    s->n_part = keep;
    while (ael_mygames_next(&mg, &g)) {
        p2_game_t *e = &part[s->n_part++];
        uint8_t    k;
        e->id = g.id;
        e->page = mg.start;
        e->title_len = g.title_len;
        for (k = 0; k < g.title_len; k++) {
            uint8_t c = g.title[k];
            e->title[k] = (uint8_t)(c >= 0x80 ? 0xFF : c >= 'a' && c <= 'z' ? c - 32 : c);
        }
    }
    keep = s->n_part;                                   /* what is held of this list: OK's arg, 255 at most */
    if (keep >= mg.total) {
        uint8_t no = 0;
        pages_to_list(s);
        event(s, P2_EV_CARD, &no);
        event(s, P2_EV_GAMES, NULL);
    }
    return OK((uint8_t)(keep > 255 ? 255 : keep));
}

/* ---- HELLO ---- */
static int hello(p2_lobby_t *s, const ael_frame_t *f, uint8_t *out, size_t cap, size_t *out_len)
{
    static const uint8_t AETHER[6] = { 'A', 'E', 'T', 'H', 'E', 'R' };
    ael_hello_t   h;
    ael_welcome_t w;
    p2_hello_ev_t ev;
    uint8_t       body[AEL_MAX_BODY];
    int           err = ael_hello_parse(f->body, f->len, &h), again;
    if (err == AEL_E_VERSION) return send2(AEL_T_ERROR, f->seq, AEL_E_VERSION, AEL_HELPER_VERSION, out, cap, out_len);
    if (err) return ERROR((uint8_t)err);
    /* the disc's second HELLO only adds LOADS_DISCS (it found a Satiator); any other repeat is a reset */
    again = s->hello && s->hello_game == h.game && !(s->call_caps & AEL_CAP_LOADS_DISCS) &&
            h.caps == (s->call_caps | AEL_CAP_LOADS_DISCS);
    set_game(s, h.game, h.title, h.title_len);
    s->hello = 1;
    s->call_caps = h.caps;
    s->hello_game = h.game;
    if (s->has_list && !(h.caps & AEL_CAP_LOADS_DISCS) && h.game && !in_list(s, h.game)) {
        drop_list(s);                       /* a disc that is not on the card's list: the list is not this card's */
        event(s, P2_EV_GAMES, NULL);
    }
    drop_pages(s);                          /* a page from before is no part of this call's list */
    s->view.ver = h.ver;
    s->view.switching = h.ver >= 4;
    s->view.lobby = h.ver >= AEL_LOBBY_SATURN_VERSION;
    s->view.status = h.ver >= AEL_STATUS_SATURN_VERSION;
    s->view.rooms = (h.caps & AEL_CAP_ROOMS) != 0;
    s->view.pings = (h.caps & AEL_CAP_PINGS) != 0 || (s->title_len == 6 && !memcmp(s->title, AETHER, 6));
    s->view.roster = (h.caps & AEL_CAP_ROSTER) != 0 && s->view.lobby;
    ev.hello = &h;
    ev.again = again;
    event(s, P2_EV_HELLO, &ev);
    {
        p2_play_t pf;
        s->m->play(s->m->ctx, &pf);
        acts(s, p2_load_hello(&s->load, &pf, h.ver, h.caps, h.game));
    }
    memset(&w, 0, sizeof(w));
    w.ver = AEL_HELPER_VERSION;
    w.caps = s->view.status ? s->caps : s->caps & ~(AEL_CAP_ROOM_STATUS | AEL_CAP_DISC_REPORT);
    w.name_len = s->name_len;
    memcpy(w.name, s->name, s->name_len);
    if (s->view.lobby && s->m->pending(s->m->ctx, &w.pend_game, w.pend_name, &w.pend_len)) {
        w.has_pending = 1;
        if (w.pend_len > AEL_NAME_MAX) w.pend_len = AEL_NAME_MAX;
    }
    return send(AEL_T_WELCOME, f->seq, body, ael_welcome_build(&w, body, sizeof(body)), out, cap, out_len);
}

/* ---- ROOMS and ROOM: one page into body; the list's generation moves when any of it differs ---- */
static size_t rooms_page(p2_lobby_t *s, uint8_t start, uint8_t *body)
{
    ael_rooms_row_t row;
    uint8_t         one[12 + AEL_ROOM_MEMBERS + AEL_NAME_MAX];
    uint32_t        hash = 2166136261u;
    size_t          at = 4;
    unsigned        i, n = 0;
    int             full = 0;
    for (i = 0; s->m->rooms_row(s->m->ctx, &s->view, i, &row); i++) {
        size_t len;
        if (row.n_idx > AEL_ROOM_MEMBERS) row.n_idx = AEL_ROOM_MEMBERS;
        if (row.name_len > AEL_NAME_MAX) row.name_len = AEL_NAME_MAX;
        len = ael_rooms_row_build(&row, one, sizeof(one));
        hash = mix(hash, one, len);
        if (i < start || full) continue;
        if (at + len > AEL_MAX_BODY) {
            full = 1;
            continue;
        }
        memcpy(body + at, one, len);
        at += len;
        n++;
    }
    body[0] = gen_of(s, &s->rooms, hash);
    body[1] = (uint8_t)(i < 255 ? i : 255);
    body[2] = start;
    body[3] = (uint8_t)n;
    return at;
}

static size_t room_page(p2_lobby_t *s, uint8_t start, uint8_t *body)
{
    ael_room_t   r;
    ael_member_t mb;
    uint8_t      tail[AEL_ROOM_TAIL_MAX], one[6 + AEL_NAME_MAX];
    uint32_t     hash = 2166136261u;
    size_t       at = 14, tail_n, tail_sent;
    unsigned     i, n = 0;
    int          have, level, room, full = 0;
    memset(&r, 0, sizeof(r));
    have = s->m->room(s->m->ctx, &s->view, &r);
    if (r.news_len > AEL_NEWS_MAX) r.news_len = AEL_NEWS_MAX;
    if (r.n_line > AEL_ROOM_MEMBERS) r.n_line = AEL_ROOM_MEMBERS;
    if (r.n_ping > AEL_ROOM_PINGS) r.n_ping = AEL_ROOM_PINGS;
    /* how far the tail goes: in a room, the wait line when there is one or a Ready, and all of it for a console
     * that reads pings; in no room, never past the delay mode */
    level = !have ? AEL_TAIL_NEWS : s->view.pings ? AEL_TAIL_PINGS : have == 2 ? AEL_TAIL_LINE : AEL_TAIL_NEWS;
    tail_n = ael_room_tail_build(&r, level, tail, sizeof(tail));
    tail_sent = start ? 2 : tail_n;         /* a later page ends after phase and seats used */
    ael_room_head_build(&r, body + 1, 10);
    hash = mix(hash, body + 1, 10);
    room = AEL_MAX_BODY - 14 - (int)tail_sent;
    for (i = 0; s->m->room_member(s->m->ctx, &s->view, i, &mb); i++) {
        size_t len;
        if (mb.name_len > AEL_NAME_MAX) mb.name_len = AEL_NAME_MAX;
        len = ael_member_build(&mb, s->view.status, one, sizeof(one));
        hash = mix(hash, one, len);
        if (i < start || full) continue;
        if (n >= AEL_ROOM_PAGE || ((int)len > room && n)) {     /* the first row goes in whatever the room */
            full = 1;
            continue;
        }
        memcpy(body + at, one, len);
        at += len;
        room -= (int)len;
        n++;
    }
    hash = mix(hash, tail, tail_n);
    body[0] = gen_of(s, &s->room, hash);
    body[11] = (uint8_t)(i < 255 ? i : 255);
    body[12] = start;
    body[13] = (uint8_t)n;
    memcpy(body + at, tail, tail_sent);
    return at + tail_sent;
}

/* ---- STATE ---- */
static void state_row(const p2_person_t *p, uint8_t *row)
{
    uint8_t n = p->name_len > AEL_NAME_MAX ? AEL_NAME_MAX : p->name_len;
    row[0] = p->idx;
    row[1] = p->where;
    put32(row + 2, p->game);
    row[6] = p->mine;
    row[7] = p->theirs;
    memset(row + 8, 0, AEL_NAME_MAX);
    memcpy(row + 8, p->name, n);
}

/* The pick list (Helper.pick_list, h:13086): our side is the card's list; with none (never sent, cleared, or the
 * card did not answer, which drops it) the disc in the drive, in a room or with a partner, and nothing alone,
 * as the adapter has no folder of discs of its own. The others' side is the model's. */
typedef struct {
    const p2_lobby_t *s;
    int               mode;
    p2_picks_src_t    theirs;
} picks_t;

static int picks_mine(void *ctx, unsigned i, p2_pick_t *out)
{
    const picks_t    *w = (const picks_t *)ctx;
    const p2_lobby_t *s = w->s;
    unsigned          k;
    memset(out, 0, sizeof(*out));
    if (s->has_list) {
        if (i >= s->n_games) return 0;
        out->id = s->games[i].id;
        out->title_len = s->games[i].title_len;
        memcpy(out->title, s->games[i].title, out->title_len);
        return 1;
    }
    if (w->mode == P2_PICKS_ALONE || i || !s->game) return 0;
    out->id = s->game;
    out->title_len = s->title_len;
    for (k = 0; k < s->title_len; k++) out->title[k] = s->title_unread >> k & 1 ? 0xFF : s->title[k];
    return 1;
}

static int picks_theirs(void *ctx, unsigned i, p2_pick_t *out)
{
    const picks_t *w = (const picks_t *)ctx;
    return w->theirs.theirs(w->theirs.ctx, i, out);
}

static uint8_t picks_flags(void *ctx, uint32_t game)
{
    const picks_t *w = (const picks_t *)ctx;
    return w->theirs.room_flags(w->theirs.ctx, game);
}

/* The list is made again, as the helper makes it at every STATE, GAMES? and PICK; its generation. */
static uint8_t pick_list(p2_lobby_t *s)
{
    picks_t        w;
    p2_picks_src_t src;
    unsigned       who = 0;
    memset(&w, 0, sizeof(w));
    w.s = s;
    w.mode = s->m->picks(s->m->ctx, &who, &w.theirs);
    src.ctx = &w;
    src.mine = picks_mine;
    src.theirs = picks_theirs;
    src.room_flags = picks_flags;
    s->n_picks = (uint16_t)p2_picks_build(w.mode, &src, s->picks, s->picks_cap);
    return p2_picks_gen(&s->picks_gen, w.mode, who, s->picks, s->n_picks,
                        s->picks_gen.has ? 0 : s->m->random(s->m->ctx));
}

/* LOAD: the game, why, its title (the card's own when it has one, else as the peers' side knows it) and the
 * partner's name (Helper._load_body, h:12733). */
static int load(p2_lobby_t *s, const ael_frame_t *f, const p2_play_t *pf, const p2_load_out_t *lo, uint8_t *out, size_t cap,
                size_t *out_len)
{
    uint8_t body[5 + 1 + AEL_TITLE_MAX + 1 + AEL_NAME_MAX], tl = 0, nl = 0;
    put32(body, lo->game);
    body[4] = lo->why;
    if (lo->named) {
        unsigned i;
        for (i = 0; s->has_list && i < s->n_games; i++) {
            if (s->games[i].id != lo->game) continue;
            tl = s->games[i].title_len;
            memcpy(body + 6, s->games[i].title, tl);
            ael_text_ascii(body + 6, tl, 0);
            break;
        }
        if (!tl) {
            s->m->title_for(s->m->ctx, lo->game, body + 6, &tl);
            if (tl > AEL_TITLE_MAX) tl = AEL_TITLE_MAX;
        }
    }
    body[5] = tl;
    if (lo->named && pf->has_partner) {
        s->m->partner_name(s->m->ctx, body + 7 + tl, &nl);
        if (nl > AEL_NAME_MAX) nl = AEL_NAME_MAX;
    }
    body[6 + tl] = nl;
    return send(AEL_T_LOAD, f->seq, body, 7u + tl + nl, out, cap, out_len);
}

static int poll(p2_lobby_t *s, const ael_frame_t *f, uint8_t *out, size_t cap, size_t *out_len)
{
    uint8_t      body[AEL_MAX_BODY], row[STATE_ROW], pings[2 * OLD_STATE_ROWS], scratch[AEL_MAX_BODY];
    p2_person_t  p;
    p2_trailer_t t;
    unsigned     start = f->len ? f->body[0] : 0, total, i, shown = 0, page = s->view.lobby ? STATE_PAGE : OLD_STATE_ROWS;
    int          roster = s->view.lobby && s->view.roster;
    uint8_t      gen = 0, pgen = 0;
    size_t       at;
    {   /* before STATE: a start that waits for this disc, then a disc to load (h:13044-13058) */
        p2_play_t     pf;
        p2_load_out_t lo;
        unsigned      bits;
        uint32_t      sgame = 0;
        uint8_t       slen = 0;
        int           has, kind;
        s->m->play(s->m->ctx, &pf);
        has = s->m->start(s->m->ctx, &sgame, scratch, &slen);
        kind = p2_load_poll(&s->load, &pf, has, sgame, &lo, &bits);
        acts(s, bits);
        if (kind == P2_POLL_START) return send(AEL_T_START, f->seq, scratch, slen, out, cap, out_len);
        if (kind == P2_POLL_LOAD) return load(s, f, &pf, &lo, out, cap, out_len);
    }
    if (!s->view.lobby) start = 0;
    if (s->view.lobby) pgen = pick_list(s);     /* made before the rows, as the helper does (h:13653) */
    if (roster) {       /* its gen is of every row and ping; a console that holds this gen is sent no rows */
        uint32_t hash = 2166136261u;
        for (total = 0; s->m->person(s->m->ctx, &s->view, total, &p); total++) {
            state_row(&p, row);
            hash = mix(hash, row, STATE_ROW);
            if (s->view.pings) {
                uint8_t v[2];
                v[0] = (uint8_t)(p.ping_step >> 8);
                v[1] = (uint8_t)p.ping_step;
                hash = mix(hash, v, 2);
            }
        }
        gen = gen_of(s, &s->roster, hash);
        if (start == 0 && f->len >= 3 && f->body[2] == gen) start = total;
    }
    at = 2;
    for (i = 0; s->m->person(s->m->ctx, &s->view, i, &p); i++) {
        uint16_t v = roster ? p.ping_step : p.ping;
        if (i < start || shown >= page) continue;
        state_row(&p, body + at);
        at += STATE_ROW;
        pings[2 * shown] = (uint8_t)(v >> 8);
        pings[2 * shown + 1] = (uint8_t)v;
        shown++;
    }
    total = i;
    s->m->trailer(s->m->ctx, &s->view, &t);
    body[0] = t.flags;
    body[1] = (uint8_t)shown;
    if (s->view.lobby) {
        body[at++] = (uint8_t)(total < 255 ? total : 255);
        body[at++] = (uint8_t)(roster && !shown ? 0 : start);
        body[at++] = t.lobby_state;
        body[at++] = t.partner;
        put32(body + at, t.want);
        at += 4;
        body[at++] = t.want_launch;
        body[at++] = pgen;
        rooms_page(s, 0, scratch);          /* the lists' gens: the console reads ROOMS? or ROOM? when one moved */
        body[at++] = s->rooms.gen;
        room_page(s, 0, scratch);
        body[at++] = s->room.gen;
        body[at++] = t.secs;
        if (roster) {
            body[at++] = gen;
            if (s->view.pings) {
                memcpy(body + at, pings, 2 * shown);
                at += 2 * shown;
            }
        } else if (s->view.pings) {
            body[at++] = (uint8_t)shown;
            memcpy(body + at, pings, 2 * shown);
            at += 2 * shown;
        }
    }
    return send(AEL_T_STATE, f->seq, body, at, out, cap, out_len);
}

/* ---- ROOM_DO ---- */
static int room_do(p2_lobby_t *s, const ael_frame_t *f, uint8_t *out, size_t cap, size_t *out_len)
{
    ael_roomdo_t d;
    uint8_t      arg = 0;
    int          err, no_report;
    /* our answer was lost and the console asks again: CREATE or INVITE must not run twice */
    if (s->do_seen && s->do_seq == f->seq && s->do_len == f->len && (!f->len || !memcmp(s->do_body, f->body, f->len)))
        return send2(s->do_type, f->seq, s->do_a, s->do_b, out, cap, out_len);
    err = ael_roomdo_parse(f->body, f->len, &d);
    if (!err) {
        /* a menu's action that should carry the card's disc report and does not (a declined invite and a restart
         * carry none) */
        no_report = !d.report && !s->game && (d.op == AEL_RO_JOIN || d.op == AEL_RO_GAME ||
                    ((d.op == AEL_RO_ANSWER || d.op == AEL_RO_SWITCH) && d.b));
        err = s->m->room_do(s->m->ctx, &d, no_report, &arg);
    }
    s->do_seen = 1;
    s->do_seq = f->seq;
    s->do_len = f->len;
    if (f->len) memcpy(s->do_body, f->body, f->len);
    s->do_type = err ? AEL_T_ERROR : AEL_T_OK;
    s->do_a = (uint8_t)err;
    s->do_b = err ? 0 : arg;
    return send2(s->do_type, f->seq, s->do_a, s->do_b, out, cap, out_len);
}

/* GAMES? of a lobby console: a page of its pick list (Shelf.page, h:11761). */
static int games(p2_lobby_t *s, const ael_frame_t *f, uint8_t *out, size_t cap, size_t *out_len)
{
    uint8_t body[AEL_MAX_BODY], gen;
    size_t  n;
    if (!s->view.lobby) return P2_LOBBY_LATER;
    gen = pick_list(s);
    /* never busy (F_GAMES_BUSY): that is a folder being read, which the adapter has not */
    n = p2_picks_page(s->picks, s->n_picks, gen, 0, f->len ? f->body[0] : 0, body, sizeof(body));
    return send(AEL_T_GAMES, f->seq, body, n, out, cap, out_len);
}

static int known(uint8_t t)
{
    switch (t) {
    case AEL_T_SET_NAME: case AEL_T_MY_GAME: case AEL_T_POLL: case AEL_T_BYE: case AEL_T_TITLE_Q: case AEL_T_FIND:
    case AEL_T_CANCEL_FIND: case AEL_T_DROP: case AEL_T_READY: case AEL_T_UNREADY: case AEL_T_GO: case AEL_T_GAMES_Q:
    case AEL_T_PICK: case AEL_T_ASK: case AEL_T_ANSWER: case AEL_T_ONLINE: case AEL_T_MY_GAMES: case AEL_T_LOADING:
    case AEL_T_ROOMS_Q: case AEL_T_ROOM_Q: case AEL_T_ROOM_DO: case AEL_T_SAVE_PUT: case AEL_T_SAVE_Q:
    case AEL_T_LT_GO:
        return 1;
    default:
        return 0;
    }
}

int p2_lobby_frame(p2_lobby_t *s, const ael_frame_t *f, uint8_t *out, size_t cap, size_t *out_len)
{
    uint8_t body[AEL_MAX_BODY];
    *out_len = 0;
    if (cap < AEL_FRAME_MAX) return P2_LOBBY_NONE;
    if (f->type == AEL_T_HELLO) return hello(s, f, out, cap, out_len);
    if (!known(f->type)) return P2_LOBBY_NONE;
    if (!s->hello) return ERROR(AEL_E_NEED_HELLO);
    /* the player did something: not the menu's own polls (a version 5+ console says in POLL when it was touched),
     * nor its disc report */
    if ((f->type != AEL_T_POLL || !s->view.lobby || (f->len >= 2 && (f->body[1] & 1))) &&
        !(f->type == AEL_T_ROOM_DO && f->len && f->body[0] == AEL_RO_DISC))
        event(s, P2_EV_TOUCH, NULL);
    switch (f->type) {
    case AEL_T_SET_NAME: {
        uint8_t name[AEL_NAME_MAX], len;
        if (ael_name_parse(f->body, f->len, name, &len)) return ERROR(AEL_E_BAD_NAME);
        if (s->m->name_store(s->m->ctx, name, len)) return ERROR(AEL_E_STORE);
        memcpy(s->name, name, len);
        s->name_len = len;
        event(s, P2_EV_NAME, NULL);
        return OK(0);
    }
    case AEL_T_MY_GAME: {
        /* the disc repeats HELLO's game: a start agreed since then stands */
        if (!(f->len >= 4 && get32(f->body) == s->game)) event(s, P2_EV_CLEAR_READY, NULL);
        if (f->len < 5 || f->body[4] > AEL_TITLE_MAX || 5u + f->body[4] > f->len) return ERROR(AEL_E_BAD_BODY);
        set_game(s, get32(f->body), f->body + 5, f->body[4]);
        event(s, P2_EV_GAME, NULL);
        return OK(0);
    }
    case AEL_T_MY_GAMES:
        /* a disc that was RESET sends its one game: the card's list stays for the menu */
        if (s->load.c_was_reset && f->len >= 5) return OK((uint8_t)(f->body[3] + f->body[4] > 255 ? 255 : f->body[3] + f->body[4]));
        return my_games(s, f, out, cap, out_len);
    case AEL_T_POLL:
        return poll(s, f, out, cap, out_len);
    case AEL_T_GAMES_Q:
        return games(s, f, out, cap, out_len);
    case AEL_T_TITLE_Q: {
        uint8_t tl = 0;
        if (f->len < 4) return ERROR(AEL_E_BAD_BODY);
        memcpy(body, f->body, 4);
        s->m->title_for(s->m->ctx, get32(f->body), body + 5, &tl);
        if (tl > AEL_TITLE_MAX) tl = AEL_TITLE_MAX;
        body[4] = tl;
        return send(AEL_T_TITLE, f->seq, body, 5u + tl, out, cap, out_len);
    }
    case AEL_T_BYE: {
        p2_play_t pf;
        s->m->play(s->m->ctx, &pf);
        acts(s, p2_load_bye(&s->load, &pf, (s->caps & AEL_CAP_KEEP_LINE) != 0, f->len ? f->body[0] : 0));
        return OK(0);
    }
    case AEL_T_PICK: {
        p2_play_t pf;
        uint32_t  game;
        uint8_t   arg = 0;
        int       err, row = -1;
        if (f->len < 4) return ERROR(AEL_E_BAD_BODY);
        game = get32(f->body);
        s->m->play(s->m->ctx, &pf);
        if (pf.has_partner && s->view.lobby && game != P2_LOBBY_PICK) {
            unsigned i;
            pick_list(s);                   /* the game's row in the list as it is now (h:13206), a room's too */
            for (i = 0; i < s->n_picks && row < 0; i++) {
                if (s->picks[i].id == game) row = s->picks[i].flags;
            }
        }
        err = p2_load_pick(&s->load, &pf, game, row, s->m->pick_want, s->m->ctx, s->now, &arg);
        return send2(err ? AEL_T_ERROR : AEL_T_OK, f->seq, (uint8_t)err, arg, out, cap, out_len);
    }
    case AEL_T_LOADING: {
        p2_play_t pf;
        if (f->len < 5) return ERROR(AEL_E_BAD_BODY);
        s->m->play(s->m->ctx, &pf);
        acts(s, p2_load_loading(&s->load, &pf, get32(f->body), f->body[4], s->now));
        return OK(0);
    }
    case AEL_T_ROOMS_Q:
    case AEL_T_ROOM_Q:
    case AEL_T_ROOM_DO:
        if (!s->view.rooms) {               /* a program that reads rooms shows them (an invite reaches it) */
            s->view.rooms = 1;
            event(s, P2_EV_ROOMS_CLIENT, NULL);
        }
        if (f->type == AEL_T_ROOM_DO) return room_do(s, f, out, cap, out_len);
        if (f->type == AEL_T_ROOMS_Q)
            return send(AEL_T_ROOMS, f->seq, body, rooms_page(s, ael_ask_parse(f->body, f->len), body), out, cap, out_len);
        {
            size_t n = room_page(s, ael_ask_parse(f->body, f->len), body);
            s->m->room_read(s->m->ctx);
            return send(AEL_T_ROOM, f->seq, body, n, out, cap, out_len);
        }
    default:
        return P2_LOBBY_LATER;
    }
}
