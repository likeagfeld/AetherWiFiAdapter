/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the D_ROOM datagram's body. See p2_room_wire.h. Written from room_pack (h:8834)
 * and room_unpack (h:8860) of Rudger's helper (sbhelper.py at 369c47ca). */
#include <string.h>

#include "p2_room_wire.h"

static const uint8_t NO_HID[P2_RW_HID];

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t get32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

/* Whole seconds from now to t as the helper sends them: the nearest, a half to the even one (Python's round),
 * 0 when past, FFFE at most; FFFF: no time (_secs, h:8818). */
static unsigned secs(int has, uint64_t t, uint64_t now)
{
    uint64_t d, q;
    if (!has) return 0xFFFF;
    if (t <= now) return 0;
    d = t - now;
    q = d / 1000000u;
    d %= 1000000u;
    if (d > 500000u || (d == 500000u && (q & 1))) q++;
    return q > 0xFFFE ? 0xFFFE : (unsigned)q;
}

/* ms until the Start countdown ends: 0 none, else 1..65535, 1 once it is due (count_ms, h:8823). */
unsigned p2_room_count_ms(const p2_room_t *r, uint64_t now)
{
    uint64_t ms;
    if (!r->has_count) return 0;
    if (r->count_end <= now) return 1;
    ms = (r->count_end - now + 999u) / 1000u;
    return ms > 0xFFFF ? 0xFFFF : (unsigned)ms;
}

size_t p2_room_pack(const p2_room_t *r, uint64_t now, uint8_t *out, size_t cap)
{
    uint8_t *b = out;
    size_t   at;
    unsigned i, cnt = p2_room_count_ms(r, now), v;
    const p2_room_start_t *st = &r->start;
    /* its length first: nothing is written into less room */
    at = 22u + r->title_len + 1u + 9u * r->n_seats + 1u + 1u + 8u * r->n_invites + 1u + 9u * r->n_requests + 4u + 13u +
         r->news_len;
    for (i = 0; i < r->n_members; i++) at += 11u + r->members[i].name_len;
    if (st->stamp) at += 21u + 8u * st->n_plays + 8u * st->n_watchers;
    if (r->n_line || r->n_ready || cnt || r->ping10) at += 1u + 8u * r->n_line;
    if (r->n_ready || cnt || r->ping10) at += 1u + 8u * r->n_ready;
    if (cnt || r->ping10) at += r->ping10 ? 3 : 2;
    if (at > cap) return 0;
    put32(b, r->rid);
    put32(b + 4, r->ver);
    memcpy(b + 8, r->host, P2_RW_HID);
    b[16] = (uint8_t)((r->is_private ? P2_RF_PRIVATE : 0) | (r->playing ? P2_RF_PLAYING : 0) | (r->closed ? P2_RF_CLOSED : 0));
    put32(b + 17, r->game);
    b[21] = r->title_len;
    memcpy(b + 22, r->title, r->title_len);
    at = 22u + r->title_len;
    b[at++] = r->n_seats;
    for (i = 0; i < r->n_seats; i++) {
        memcpy(b + at, r->seats[i].hid, P2_RW_HID);
        b[at + 8] = r->seats[i].v;
        at += 9;
    }
    b[at++] = r->n_members;
    for (i = 0; i < r->n_members; i++) {
        const p2_member_t *m = &r->members[i];
        memcpy(b + at, m->hid, P2_RW_HID);
        b[at + 8] = m->flags;
        b[at + 9] = m->pads;
        b[at + 10] = m->name_len;
        memcpy(b + at + 11, m->name, m->name_len);
        at += 11u + m->name_len;
    }
    b[at++] = r->n_invites;
    memcpy(b + at, r->invites, (size_t)r->n_invites * P2_RW_HID);
    at += (size_t)r->n_invites * P2_RW_HID;
    b[at++] = r->n_requests;
    for (i = 0; i < r->n_requests; i++) {
        memcpy(b + at, r->requests[i].hid, P2_RW_HID);
        b[at + 8] = r->requests[i].v;
        at += 9;
    }
    put32(b + at, st->stamp);
    at += 4;
    if (st->stamp) {
        put32(b + at, st->sid);
        put32(b + at + 4, st->game);
        b[at + 8] = st->kind;
        b[at + 9] = st->delay;
        b[at + 10] = st->pad;
        memcpy(b + at + 11, st->lshost, P2_RW_HID);
        at += 19;
        b[at++] = st->n_plays;
        memcpy(b + at, st->plays, (size_t)st->n_plays * P2_RW_HID);
        at += (size_t)st->n_plays * P2_RW_HID;
        b[at++] = st->n_watchers;
        memcpy(b + at, st->watchers, (size_t)st->n_watchers * P2_RW_HID);
        at += (size_t)st->n_watchers * P2_RW_HID;
    }
    /* the trailer: an older helper stops reading before it */
    b[at++] = r->phase;
    v = secs(r->has_deadline, r->deadline, now);
    b[at++] = (uint8_t)(v >> 8);
    b[at++] = (uint8_t)v;
    v = secs(r->has_expires, r->expires, now);
    b[at++] = (uint8_t)(v >> 8);
    b[at++] = (uint8_t)v;
    b[at++] = (uint8_t)(st->stamp && st->go);
    b[at++] = r->news_seq;
    put32(b + at, r->ended);
    at += 4;
    b[at++] = r->news_len;
    memcpy(b + at, r->news, r->news_len);
    at += r->news_len;
    b[at++] = r->dmode;
    if (r->n_line || r->n_ready || cnt || r->ping10) {       /* the wait line, when it or anything after it is there */
        b[at++] = r->n_line;
        memcpy(b + at, r->line, (size_t)r->n_line * P2_RW_HID);
        at += (size_t)r->n_line * P2_RW_HID;
    }
    if (r->n_ready || cnt || r->ping10) {
        b[at++] = r->n_ready;
        memcpy(b + at, r->ready, (size_t)r->n_ready * P2_RW_HID);
        at += (size_t)r->n_ready * P2_RW_HID;
    }
    if (cnt || r->ping10) {
        b[at++] = (uint8_t)(cnt >> 8);
        b[at++] = (uint8_t)cnt;
    }
    if (r->ping10) b[at++] = r->ping10;
    return at;
}

/* A peer's text as it is kept: printable ASCII, a ? for anything else (_shown, h:856). */
static void shown(uint8_t *dst, const uint8_t *src, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) dst[i] = src[i] >= 0x20 && src[i] <= 0x7E ? src[i] : '?';
}

/* n helper ids at off: 0, or P2_ROOM_BIG past max; *off moves past them even beyond the body (the helper's
 * slices do: the next read then fails). */
static int hids(const uint8_t *body, size_t len, size_t *off, unsigned n, uint8_t (*dst)[P2_RW_HID], unsigned max, int *big)
{
    unsigned i;
    for (i = 0; i < n; i++) {
        if (*off + P2_RW_HID * (size_t)(i + 1) <= len && i < max) memcpy(dst[i], body + *off + P2_RW_HID * (size_t)i, P2_RW_HID);
    }
    if (n > max) *big = 1;
    *off += P2_RW_HID * (size_t)n;
    return 0;
}

static int is_member(const p2_room_t *r, const uint8_t *hid)
{
    unsigned i;
    for (i = 0; i < r->n_members; i++) {
        if (!memcmp(r->members[i].hid, hid, P2_RW_HID)) return 1;
    }
    return 0;
}

#define NEED(k) do { if (off + (size_t)(k) > n) return P2_ROOM_CUT; } while (0)

int p2_room_unpack(p2_room_t *r, const uint8_t *body, size_t n, uint64_t now)
{
    size_t   off;
    unsigned i, j, cnt;
    int      big = 0;
    memset(r, 0, sizeof(*r));
    if (n < 22) return P2_ROOM_CUT;         /* through the title's length byte */
    r->rid = get32(body);
    r->ver = get32(body + 4);
    memcpy(r->host, body + 8, P2_RW_HID);
    r->is_private = (body[16] & P2_RF_PRIVATE) != 0;
    r->playing = (body[16] & P2_RF_PLAYING) != 0;
    r->closed = (body[16] & P2_RF_CLOSED) != 0;
    r->game = get32(body + 17);
    if (body[21] > P2_ROOM_TITLE || 22u + body[21] > n) return P2_ROOM_CUT;
    r->title_len = body[21];
    shown(r->title, body + 22, r->title_len);
    off = 22u + r->title_len;
    NEED(1);
    if (body[off] > P2_ROOM_SEATS) return P2_ROOM_CUT;
    r->n_seats = body[off++];
    for (i = 0; i < r->n_seats; i++) {
        NEED(9);
        if (memcmp(body + off, NO_HID, P2_RW_HID)) {        /* else nobody: its pad byte is not kept */
            memcpy(r->seats[i].hid, body + off, P2_RW_HID);
            r->seats[i].v = body[off + 8];
        }
        off += 9;
    }
    NEED(1);
    cnt = body[off++];
    for (i = 0; i < cnt; i++) {
        p2_member_t m;
        NEED(11);
        memset(&m, 0, sizeof(m));
        memcpy(m.hid, body + off, P2_RW_HID);
        m.flags = body[off + 8];
        m.pads = body[off + 9];
        m.name_len = body[off + 10];
        if (m.name_len > P2_ROOM_NAME || off + 11u + m.name_len > n) return P2_ROOM_CUT;
        shown(m.name, body + off + 11, m.name_len);
        off += 11u + m.name_len;
        if (i >= P2_ROOM_MEMBERS) {
            big = 1;
            continue;
        }
        r->members[i] = m;
        /* one listed twice: the helper keeps a member's flags, pads and name once, the last said */
        for (j = 0; j < i; j++) {
            if (!memcmp(r->members[j].hid, m.hid, P2_RW_HID)) {
                p2_member_t *o = &r->members[j];
                o->flags = m.flags;
                o->pads = m.pads;
                o->name_len = m.name_len;
                memcpy(o->name, m.name, m.name_len);
            }
        }
    }
    r->n_members = (uint8_t)(cnt > P2_ROOM_MEMBERS ? P2_ROOM_MEMBERS : cnt);
    NEED(1);
    cnt = body[off++];
    hids(body, n, &off, cnt, r->invites, P2_ROOM_MEMBERS, &big);
    r->n_invites = (uint8_t)(cnt > P2_ROOM_MEMBERS ? P2_ROOM_MEMBERS : cnt);
    NEED(1);
    cnt = body[off++];
    for (i = 0; i < cnt; i++) {
        NEED(9);
        /* asked twice: one request, where it first stood, the seat last asked for */
        for (j = 0; j < r->n_requests; j++) {
            if (!memcmp(r->requests[j].hid, body + off, P2_RW_HID)) break;
        }
        if (j < r->n_requests) {
            r->requests[j].v = body[off + 8];
        } else if (j < P2_ROOM_MEMBERS) {
            memcpy(r->requests[j].hid, body + off, P2_RW_HID);
            r->requests[j].v = body[off + 8];
            r->n_requests++;
        } else {
            big = 1;
        }
        off += 9;
    }
    NEED(4);
    r->start.stamp = get32(body + off);
    off += 4;
    if (r->start.stamp) {
        p2_room_start_t *st = &r->start;
        NEED(20);                           /* through the count of players */
        st->sid = get32(body + off);
        st->game = get32(body + off + 4);
        st->kind = body[off + 8];
        st->delay = body[off + 9];
        st->pad = body[off + 10];
        memcpy(st->lshost, body + off + 11, P2_RW_HID);
        cnt = body[off + 19];
        off += 20;
        if (cnt <= P2_ROOM_SEATS) hids(body, n, &off, cnt, st->plays, P2_ROOM_SEATS, &big);
        else off += P2_RW_HID * (size_t)cnt;
        st->n_plays = (uint8_t)cnt;
        NEED(1);
        i = body[off++];
        hids(body, n, &off, i, st->watchers, P2_ROOM_MEMBERS, &big);
        st->n_watchers = (uint8_t)(i > P2_ROOM_MEMBERS ? P2_ROOM_MEMBERS : i);
        if (off > n || cnt > P2_ROOM_SEATS) return P2_ROOM_CUT;
    }
    if (off + 6 > n) {                      /* an older helper's: no trailer */
        r->phase = r->playing ? P2_PH_PLAYING : P2_PH_IDLE;
        return big ? P2_ROOM_BIG : P2_ROOM_OK;
    }
    if (body[off] > P2_PH_PLAYING) return P2_ROOM_CUT;
    r->phase = body[off];
    i = ((unsigned)body[off + 1] << 8) | body[off + 2];
    r->has_deadline = i != 0xFFFF;
    r->deadline = now + (uint64_t)i * 1000000u;
    i = ((unsigned)body[off + 3] << 8) | body[off + 4];
    r->has_expires = i != 0xFFFF;
    r->expires = now + (uint64_t)i * 1000000u;
    if (r->start.stamp) r->start.go = body[off + 5] & 1;
    if (off + 11 <= n) {
        size_t end = off + 11;
        r->news_seq = body[off + 6];
        r->ended = get32(body + off + 7);
        if (end < n && body[end] <= P2_ROOM_NEWS && end + 1u + body[end] <= n) {
            r->news_len = body[end];
            shown(r->news, body + end + 1, r->news_len);
            end += 1u + r->news_len;
            if (end < n && body[end] < P2_DM_MODES) r->dmode = body[end];
            if (end + 1 < n) {
                cnt = body[end + 1];
                off = end + 2;
                hids(body, n, &off, cnt, r->line, P2_ROOM_MEMBERS, &big);
                if (off > n) return P2_ROOM_CUT;
                r->n_line = (uint8_t)(cnt > P2_ROOM_MEMBERS ? P2_ROOM_MEMBERS : cnt);
                if (off < n) {              /* then who is ready; an older helper's body ends before it */
                    cnt = body[off++];
                    if (off + P2_RW_HID * (size_t)cnt > n) return P2_ROOM_CUT;
                    /* More than 16: a host that took the room over still lists the old host's Ready (h:10133).
                     * The members' are kept, which is all that is shown (room_tail, h:10880). */
                    for (i = 0; i < cnt; i++) {
                        const uint8_t *h = body + off + P2_RW_HID * (size_t)i;
                        if (cnt > P2_ROOM_MEMBERS && !is_member(r, h)) continue;
                        if (r->n_ready == P2_ROOM_MEMBERS) {
                            big = 1;
                            break;
                        }
                        memcpy(r->ready[r->n_ready++], h, P2_RW_HID);
                    }
                    off += P2_RW_HID * (size_t)cnt;
                    if (off + 2 <= n) {     /* then the Start countdown's ms */
                        i = ((unsigned)body[off] << 8) | body[off + 1];
                        r->has_count = i != 0;
                        r->count_end = now + (uint64_t)i * 1000u;
                        if (off + 3 <= n) r->ping10 = body[off + 2];
                    }
                }
            }
        }
    }
    return big ? P2_ROOM_BIG : P2_ROOM_OK;
}
