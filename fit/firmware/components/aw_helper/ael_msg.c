/* SPDX-License-Identifier: GPL-3.0-only */
/* See ael_msg.h. Each reader of a console's message follows the checks of sbhelper.py's Helper.handle in its
 * order; each writer of an answer follows the helper's pack lines (Rudger's helper is the reference). */
#include "ael_msg.h"

#define MAX_BODY 126

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3];
}

/* The helper's _lenstr: the length of the len+bytes field at off, -1 when it is not all there or over limit. */
static int lenstr(const uint8_t *b, size_t n, size_t off, size_t limit)
{
    if (off >= n || b[off] > limit || off + 1 + b[off] > n) return -1;
    return b[off];
}

static void copy(uint8_t *to, const uint8_t *from, size_t n)
{
    while (n--) *to++ = *from++;
}

/* A writer's place: bytes past cap are counted, not stored, and the body is then refused. */
typedef struct {
    uint8_t *out;
    size_t   cap, n;
    int      bad;
} wr_t;

static void w8(wr_t *w, unsigned v)
{
    if (w->n < w->cap) w->out[w->n] = (uint8_t)v;
    else w->bad = 1;
    w->n++;
}

static void w16(wr_t *w, unsigned v)
{
    w8(w, v >> 8);
    w8(w, v);
}

static void w32(wr_t *w, uint32_t v)
{
    w16(w, (unsigned)(v >> 16));
    w16(w, (unsigned)(v & 0xFFFFu));
}

static void wn(wr_t *w, const uint8_t *p, size_t n)
{
    while (n--) w8(w, *p++);
}

static void wstr(wr_t *w, const uint8_t *p, size_t n, size_t limit)
{
    if (n > limit) { w->bad = 1; return; }
    w8(w, (unsigned)n);
    wn(w, p, n);
}

static size_t done(const wr_t *w) { return w->bad ? 0 : w->n; }

void ael_text_ascii(uint8_t *s, size_t n, int upper)
{
    for (; n--; s++) {
        if (*s >= 0x80) *s = '?';
        else if (upper && *s >= 'a' && *s <= 'z') *s = (uint8_t)(*s - 32);
    }
}

/* ---- HELLO */

int ael_hello_parse(const uint8_t *body, size_t n, ael_hello_t *h)
{
    int t;
    h->title_len = h->has_disc = 0;
    h->game = h->disc = h->build = 0;
    if (n < 5) return AEL_E_BAD_BODY;
    h->ver = body[0];
    h->caps = get32(body + 1);
    if (h->ver < AEL_MIN_SATURN_VERSION) return AEL_E_VERSION;
    if (n < 9) return AEL_E_BAD_BODY;
    t = lenstr(body, n, 9, AEL_TITLE_MAX);
    if (t < 0) return AEL_E_BAD_BODY;
    h->game = get32(body + 5);
    h->title_len = (uint8_t)t;
    copy(h->title, body + 10, (size_t)t);
    if (10u + (size_t)t + 8 <= n) {
        h->has_disc = 1;
        h->disc = get32(body + 10 + t);
        h->build = get32(body + 14 + t);
    }
    return 0;
}

size_t ael_hello_build(const ael_hello_t *h, uint8_t *out, size_t cap)
{
    wr_t w = { 0, 0, 0, 0 };
    w.out = out; w.cap = cap;
    w8(&w, h->ver);
    w32(&w, h->caps);
    w32(&w, h->game);
    wstr(&w, h->title, h->title_len, AEL_TITLE_MAX);
    if (h->has_disc) {
        w32(&w, h->disc);
        w32(&w, h->build);
    }
    return done(&w);
}

/* ---- WELCOME */

size_t ael_welcome_build(const ael_welcome_t *x, uint8_t *out, size_t cap)
{
    wr_t w = { 0, 0, 0, 0 };
    w.out = out; w.cap = cap;
    w8(&w, x->ver);
    w32(&w, x->caps);
    wstr(&w, x->name, x->name_len, AEL_NAME_MAX);
    w32(&w, x->was);
    if (x->has_pending) {
        w32(&w, x->pend_game);
        wstr(&w, x->pend_name, x->pend_len, AEL_NAME_MAX);
    }
    return done(&w);
}

int ael_welcome_parse(const uint8_t *body, size_t n, ael_welcome_t *x)
{
    int    k = n >= 6 ? lenstr(body, n, 5, AEL_NAME_MAX) : -1;
    size_t off;
    if (k < 0) return -1;
    x->ver = body[0];
    x->caps = get32(body + 1);
    x->name_len = (uint8_t)k;
    copy(x->name, body + 6, (size_t)k);
    off = 6 + (size_t)k;
    if (off + 4 > n) return -1;
    x->was = get32(body + off);
    off += 4;
    x->has_pending = 0;
    x->pend_game = 0;
    x->pend_len = 0;
    if (off == n) return 0;
    if (off + 5 > n) return -1;
    k = lenstr(body, n, off + 4, AEL_NAME_MAX);
    if (k < 0 || off + 5 + (size_t)k != n) return -1;
    x->has_pending = 1;
    x->pend_game = get32(body + off);
    x->pend_len = (uint8_t)k;
    copy(x->pend_name, body + off + 5, (size_t)k);
    return 0;
}

/* ---- SET_NAME */

static int white(uint8_t c) { return (c >= 0x09 && c <= 0x0D) || (c >= 0x1C && c <= 0x20); }

static int name_char(uint8_t c)
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '.' || c == '!' || c == '?' ||
           c == '_' || c == '-';
}

int ael_name_parse(const uint8_t *body, size_t n, uint8_t name[AEL_NAME_MAX], uint8_t *len)
{
    int            k = lenstr(body, n, 0, AEL_NAME_MAX), i;
    const uint8_t *p = body + 1;
    *len = 0;
    if (k < 0) return AEL_E_BAD_NAME;
    while (k && white(p[0])) { p++; k--; }
    while (k && white(p[k - 1])) k--;
    if (k < 1) return AEL_E_BAD_NAME;
    for (i = 0; i < k; i++)
        if (!name_char(p[i])) return AEL_E_BAD_NAME;
    copy(name, p, (size_t)k);
    *len = (uint8_t)k;
    return 0;
}

size_t ael_name_build(const uint8_t *name, size_t len, uint8_t *out, size_t cap)
{
    wr_t w = { 0, 0, 0, 0 };
    w.out = out; w.cap = cap;
    wstr(&w, name, len, AEL_NAME_MAX);
    return done(&w);
}

/* ---- MY_GAMES */

int ael_mygames_parse(const uint8_t *body, size_t n, ael_mygames_t *m)
{
    size_t off = 5;
    int    i;
    m->has_list = 0;
    m->left = 0;
    m->at = m->end = body;
    if (n < 5) return AEL_E_BAD_BODY;
    m->gen = body[0];
    m->flags = body[1];
    m->total = body[2];
    m->start = body[3];
    m->n = body[4];
    if (m->flags & (AEL_MYG_UNREAD | AEL_MYG_CLEAR)) return 0;
    for (i = 0; i < m->n; i++) {
        int t;
        if (off + 5 > n) return AEL_E_BAD_BODY;
        t = lenstr(body, n, off + 4, AEL_TITLE_MAX);
        if (t < 0) return AEL_E_BAD_BODY;
        off += 5 + (size_t)t;
    }
    if ((unsigned)m->start + m->n > m->total) return AEL_E_BAD_BODY;
    m->has_list = 1;
    m->left = m->n;
    m->at = body + 5;
    m->end = body + off;
    return 0;
}

int ael_mygames_next(ael_mygames_t *m, ael_game_t *g)
{
    if (!m->left) return 0;
    m->left--;
    g->id = get32(m->at);
    g->title_len = m->at[4];
    copy(g->title, m->at + 5, g->title_len);
    m->at += 5 + g->title_len;
    return 1;
}

size_t ael_mygames_build(const ael_mygames_t *hdr, const ael_game_t *g, uint8_t *out, size_t cap)
{
    wr_t w = { 0, 0, 0, 0 };
    int  i;
    w.out = out; w.cap = cap;
    w8(&w, hdr->gen);
    w8(&w, hdr->flags);
    w8(&w, hdr->total);
    w8(&w, hdr->start);
    w8(&w, hdr->n);
    for (i = 0; i < hdr->n; i++) {
        w32(&w, g[i].id);
        wstr(&w, g[i].title, g[i].title_len, AEL_TITLE_MAX);
    }
    return done(&w);
}

/* ---- ROOMS?, ROOM? */

uint8_t ael_ask_parse(const uint8_t *body, size_t n) { return n ? body[0] : 0; }

size_t ael_ask_build(uint8_t start, uint8_t *out, size_t cap)
{
    if (cap < 1) return 0;
    out[0] = start;
    return 1;
}

/* ---- ROOM_DO */

int ael_roomdo_parse(const uint8_t *body, size_t n, ael_roomdo_t *d)
{
    d->report = NULL;
    if (n < 6) return AEL_E_BAD_BODY;
    d->op = body[0];
    d->a = body[1];
    d->b = get32(body + 2);
    if (d->op == AEL_RO_JOIN || d->op == AEL_RO_GAME || d->op == AEL_RO_ANSWER || d->op == AEL_RO_SWITCH ||
        d->op == AEL_RO_DISC) {
        if (n >= 6 + AEL_DISC_REPORT) d->report = body + 6;
        else if (d->op == AEL_RO_DISC) return AEL_E_BAD_BODY;
    }
    if (d->op < AEL_RO_CREATE || d->op > AEL_RO_PINGS || d->op == 21) return AEL_E_BAD_BODY;
    return 0;
}

size_t ael_roomdo_build(const ael_roomdo_t *d, uint8_t *out, size_t cap)
{
    wr_t w = { 0, 0, 0, 0 };
    w.out = out; w.cap = cap;
    w8(&w, d->op);
    w8(&w, d->a);
    w32(&w, d->b);
    if (d->report) wn(&w, d->report, AEL_DISC_REPORT);
    return done(&w);
}

/* ---- OK, ERROR */

size_t ael_reply_build(uint8_t a, uint8_t b, uint8_t *out, size_t cap)
{
    if (cap < 2) return 0;
    out[0] = a;
    out[1] = b;
    return 2;
}

int ael_reply_parse(const uint8_t *body, size_t n, uint8_t *a, uint8_t *b)
{
    if (n < 2) return -1;
    *a = body[0];
    *b = body[1];
    return 0;
}

/* ---- ROOMS */

static void rooms_row(wr_t *w, const ael_rooms_row_t *r)
{
    if (r->n_idx > AEL_ROOM_MEMBERS) w->bad = 1;
    w8(w, r->handle);
    w8(w, r->flags);
    w32(w, r->game);
    w8(w, r->seats);
    w8(w, r->taken);
    w8(w, r->members);
    w8(w, r->host);
    wstr(w, r->idx, r->n_idx, AEL_ROOM_MEMBERS);
    wstr(w, r->name, r->name_len, AEL_NAME_MAX);
}

size_t ael_rooms_row_build(const ael_rooms_row_t *row, uint8_t *out, size_t cap)
{
    wr_t w = { 0, 0, 0, 0 };
    w.out = out; w.cap = cap;
    rooms_row(&w, row);
    return done(&w);
}

size_t ael_rooms_build(uint8_t gen, const ael_rooms_row_t *rows, size_t n_rows, uint8_t start, uint8_t *out, size_t cap)
{
    wr_t   w = { 0, 0, 0, 0 };
    size_t i, count = 0;
    w.out = out; w.cap = cap;
    w8(&w, gen);
    w8(&w, n_rows < 255 ? (unsigned)n_rows : 255);
    w8(&w, start);
    w8(&w, 0);
    for (i = start; i < n_rows; i++) {
        const ael_rooms_row_t *r = &rows[i];
        if (r->n_idx > AEL_ROOM_MEMBERS || r->name_len > AEL_NAME_MAX) return 0;
        if (w.n + 12u + r->n_idx + r->name_len > MAX_BODY) break;
        rooms_row(&w, r);
        count++;
    }
    if (w.bad) return 0;
    out[3] = (uint8_t)count;
    return w.n;
}

int ael_rooms_parse(const uint8_t *body, size_t n, ael_rooms_page_t *p)
{
    size_t off = 4;
    int    i;
    if (n < 4) return -1;
    p->gen = body[0];
    p->total = body[1];
    p->start = body[2];
    p->n = body[3];
    for (i = 0; i < p->n; i++) {
        int k;
        if (off + 11 > n || body[off + 10] > AEL_ROOM_MEMBERS) return -1;
        off += 11 + (size_t)body[off + 10];
        k = lenstr(body, n, off, AEL_NAME_MAX);
        if (k < 0) return -1;
        off += 1 + (size_t)k;
    }
    if (off != n) return -1;
    p->at = body + 4;
    p->end = body + n;
    p->left = p->n;
    return 0;
}

int ael_rooms_next(ael_rooms_page_t *p, ael_rooms_row_t *r)
{
    const uint8_t *b = p->at;
    if (!p->left) return 0;
    p->left--;
    r->handle = b[0];
    r->flags = b[1];
    r->game = get32(b + 2);
    r->seats = b[6];
    r->taken = b[7];
    r->members = b[8];
    r->host = b[9];
    r->n_idx = b[10];
    copy(r->idx, b + 11, r->n_idx);
    b += 11 + r->n_idx;
    r->name_len = b[0];
    copy(r->name, b + 1, r->name_len);
    p->at = b + 1 + r->name_len;
    return 1;
}

/* ---- ROOM */

static void room_head(wr_t *w, const ael_room_t *r)
{
    w8(w, r->handle);
    w8(w, r->flags);
    w32(w, r->game);
    w8(w, r->seats);
    w8(w, r->my_seat);
    w8(w, r->host);
    w8(w, r->note);
}

static void member(wr_t *w, const ael_member_t *m, int has_status)
{
    w8(w, m->idx);
    w8(w, m->seat);
    w8(w, m->flags);
    w8(w, m->req);
    if (has_status) w8(w, m->status);
    wstr(w, m->name, m->name_len, AEL_NAME_MAX);
}

size_t ael_room_head_build(const ael_room_t *r, uint8_t *out, size_t cap)
{
    wr_t w = { 0, 0, 0, 0 };
    w.out = out; w.cap = cap;
    room_head(&w, r);
    return done(&w);
}

size_t ael_member_build(const ael_member_t *m, int has_status, uint8_t *out, size_t cap)
{
    wr_t w = { 0, 0, 0, 0 };
    w.out = out; w.cap = cap;
    member(&w, m, has_status);
    return done(&w);
}

size_t ael_room_tail_build(const ael_room_t *r, int level, uint8_t *out, size_t cap)
{
    wr_t   t = { 0, 0, 0, 0 };
    size_t i;
    t.out = out; t.cap = cap;
    w8(&t, r->phase);
    w8(&t, r->used);
    if (level >= AEL_TAIL_NEWS) {
        w8(&t, r->news_seq);
        wstr(&t, r->news, r->news_len, AEL_NEWS_MAX);
        w8(&t, r->next);
        w8(&t, r->dmode);
    }
    if (level >= AEL_TAIL_LINE) wstr(&t, r->line, r->n_line, AEL_ROOM_MEMBERS);
    if (level >= AEL_TAIL_PINGS) {
        if (r->n_ping > AEL_ROOM_PINGS) return 0;
        w8(&t, r->n_ping);
        for (i = 0; i < r->n_ping; i++) w16(&t, r->ping[i]);
        w8(&t, r->n_ready);
        w16(&t, r->ready_mask);
        w16(&t, r->start_ms);
    }
    return done(&t);
}

size_t ael_room_build(const ael_room_t *r, const ael_member_t *rows, size_t n_rows, int has_status, uint8_t start,
                      uint8_t *out, size_t cap)
{
    uint8_t tail_buf[AEL_ROOM_TAIL_MAX];
    wr_t    w = { 0, 0, 0, 0 };
    int     room;
    size_t  i, count = 0, tail_n = ael_room_tail_build(r, start ? AEL_TAIL_SHORT : r->tail, tail_buf, sizeof(tail_buf));
    if (!tail_n) return 0;
    w.out = out; w.cap = cap;
    w8(&w, r->gen);
    room_head(&w, r);
    w8(&w, n_rows < 255 ? (unsigned)n_rows : 255);
    w8(&w, start);
    w8(&w, 0);
    room = MAX_BODY - 14 - (int)tail_n;             /* what the rows may take; the first one goes in regardless */
    for (i = start; i < n_rows && count < AEL_ROOM_PAGE; i++) {
        const ael_member_t *m = &rows[i];
        int                 len = 5 + (has_status ? 1 : 0) + m->name_len;
        if (m->name_len > AEL_NAME_MAX) return 0;
        if (len > room && count) break;
        member(&w, m, has_status);
        room -= len;
        count++;
    }
    wn(&w, tail_buf, tail_n);
    if (w.bad) return 0;
    out[13] = (uint8_t)count;
    return w.n;
}

int ael_room_parse(const uint8_t *body, size_t n, int has_status, ael_room_t *r, ael_room_page_t *p)
{
    size_t off = 14, i;
    int    k;
    if (n < 14) return -1;
    r->gen = body[0];
    r->handle = body[1];
    r->flags = body[2];
    r->game = get32(body + 3);
    r->seats = body[7];
    r->my_seat = body[8];
    r->host = body[9];
    r->note = body[10];
    p->total = body[11];
    p->start = body[12];
    p->n = body[13];
    p->has_status = has_status ? 1 : 0;
    for (i = 0; i < p->n; i++) {
        off += 4u + p->has_status;
        k = lenstr(body, n, off, AEL_NAME_MAX);
        if (k < 0) return -1;
        off += 1 + (size_t)k;
    }
    p->at = body + 14;
    p->end = body + off;
    p->left = p->n;
    r->tail = AEL_TAIL_SHORT;
    r->news_seq = r->news_len = 0;
    r->next = 0xFF;
    r->dmode = 0;
    r->n_line = r->n_ping = r->n_ready = 0;
    r->ready_mask = r->start_ms = 0;
    for (i = 0; i < AEL_ROOM_PINGS; i++) r->ping[i] = 0;
    if (off + 2 > n) return -1;
    r->phase = body[off];
    r->used = body[off + 1];
    off += 2;
    if (off == n) return 0;
    if (off + 1 > n) return -1;
    k = lenstr(body, n, off + 1, AEL_NEWS_MAX);
    if (k < 0 || off + 2 + (size_t)k + 2 > n) return -1;
    r->tail = AEL_TAIL_NEWS;
    r->news_seq = body[off];
    r->news_len = (uint8_t)k;
    copy(r->news, body + off + 2, (size_t)k);
    off += 2 + (size_t)k;
    r->next = body[off];
    r->dmode = body[off + 1];
    off += 2;
    if (off == n) return 0;
    k = lenstr(body, n, off, AEL_ROOM_MEMBERS);
    if (k < 0) return -1;
    r->tail = AEL_TAIL_LINE;
    r->n_line = (uint8_t)k;
    copy(r->line, body + off + 1, (size_t)k);
    off += 1 + (size_t)k;
    if (off == n) return 0;
    k = body[off];
    if (k > AEL_ROOM_PINGS || off + 1 + 2 * (size_t)k + 5 != n) return -1;
    r->tail = AEL_TAIL_PINGS;
    r->n_ping = (uint8_t)k;
    for (i = 0; i < (size_t)k; i++) r->ping[i] = (uint16_t)(body[off + 1 + 2 * i] << 8 | body[off + 2 + 2 * i]);
    off += 1 + 2 * (size_t)k;
    r->n_ready = body[off];
    r->ready_mask = (uint16_t)(body[off + 1] << 8 | body[off + 2]);
    r->start_ms = (uint16_t)(body[off + 3] << 8 | body[off + 4]);
    return 0;
}

int ael_room_next(ael_room_page_t *p, ael_member_t *m)
{
    const uint8_t *b = p->at;
    if (!p->left) return 0;
    p->left--;
    m->idx = b[0];
    m->seat = b[1];
    m->flags = b[2];
    m->req = b[3];
    m->status = p->has_status ? b[4] : 0;
    b += 4 + p->has_status;
    m->name_len = b[0];
    copy(m->name, b + 1, m->name_len);
    p->at = b + 1 + m->name_len;
    return 1;
}
