/* SPDX-License-Identifier: GPL-3.0-only
 * See aw_live.h. */
#include "aw_live.h"
#include <stdio.h>
#include <string.h>
#include "p2_room_games.h"

static int name_ok(const uint8_t *s, size_t n)      /* the lobby's rule, and none that begins or ends with a space */
{
    if (n == 0 || n > 12 || s[0] == ' ' || s[n - 1] == ' ') {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        if (!((s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= '0' && s[i] <= '9') || (s[i] != 0 && strchr(" .!?_-", s[i]) != NULL))) {
            return 0;
        }
    }
    return 1;
}

size_t aw_live_text(const p2_core_t *c, const char *key, char *out, size_t cap)
{
    const p2_room_t *r = &c->rooms.room;
    char name[32] = "";
    int n;

    if (!c->links->in_lobby) {
        return 0;
    }
    if (name_ok(c->lobby.name, c->lobby.name_len)) {
        snprintf(name, sizeof(name), ",\"name\":\"%.*s\"", (int)c->lobby.name_len, (const char *)c->lobby.name);
    }
    if (!c->rooms.has_mine) {
        n = snprintf(out, cap, "{\"v\":1,\"state\":\"lobby\"%s,\"key\":\"%s\"}", name, key);
    } else {
        static const uint8_t nobody[P2_RW_HID] = { 0 };
        p2_room_game_t g;
        unsigned seats = r->n_seats, taken = 0;
        int mine = 0;
        char title[48] = "";

        memset(&g, 0, sizeof(g));
        if (r->game || r->title_len) {
            p2_room_game(r->title, r->title_len, r->game, &g);
            snprintf(title, sizeof(title), ",\"title\":\"%.24s\"", g.found && g.key ? g.key : "Unlisted game");
        }
        if (r->game) {
            seats = g.seats;
        }
        seats = seats < 1 ? 1 : seats > 16 ? 16 : seats;
        for (unsigned i = 0; i < seats && i < r->n_seats; i++) {
            taken += memcmp(r->seats[i].hid, nobody, sizeof(nobody)) != 0;
            mine |= memcmp(r->seats[i].hid, c->links->hid, sizeof(nobody)) == 0;
        }
        n = snprintf(out, cap, "{\"v\":1,\"state\":\"%s\"%s,\"room\":\"%08lx\",\"seats\":%u,\"taken\":%u,\"host\":%s,\"private\":%s%s,\"key\":\"%s\"}",
                     r->phase != P2_PH_PLAYING ? "room" : mine ? "playing" : "watching", name,
                     (unsigned long)r->rid, seats, taken, memcmp(r->host, c->links->hid, sizeof(nobody)) == 0 ? "true" : "false",
                     r->is_private ? "true" : "false", title, key);
    }
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

/* The head before the report of n bytes that stands behind it: the datagram's length. */
static size_t frame(const aw_live_t *l, char *out, size_t n)
{
    memcpy(out, "AB1 0000000000000000 ", AW_LIVE_HEAD);
    if (l->token[0]) {
        memcpy(out + 4, l->token, 16);
    }
    return AW_LIVE_HEAD + n;
}

static size_t gone(aw_live_t *l, char *out, size_t cap)
{
    int n = snprintf(out + AW_LIVE_HEAD, cap - AW_LIVE_HEAD, "{\"v\":1,\"state\":\"gone\",\"key\":\"%s\"}", l->key);

    l->told = 0;
    l->gone = 1;
    return n > 0 && (size_t)n < cap - AW_LIVE_HEAD ? (size_t)n : 0;
}

size_t aw_live_due(aw_live_t *l, const p2_core_t *c, uint32_t now_ms, char *out, size_t cap)
{
    uint32_t sum = 2166136261u;
    size_t n;
    int again = l->wait == AW_LIVE_AGAIN;

    if (cap <= AW_LIVE_HEAD || (!again && (now_ms - l->look < AW_LIVE_LOOK_MS || (l->said && now_ms - l->ms < AW_LIVE_MIN_MS)))) {
        return 0;
    }
    l->look = now_ms;
    n = aw_live_text(c, l->key, out + AW_LIVE_HEAD, cap - AW_LIVE_HEAD);
    for (size_t i = 0; i < n; i++) {
        sum = (sum ^ (uint8_t)out[AW_LIVE_HEAD + i]) * 16777619u;
    }
    if (n != 0) {
        if (!again && l->said && !l->gone && sum == l->sum && now_ms - l->ms < AW_LIVE_KEEP_MS) {
            return 0;
        }
        l->told = 1;
        l->gone = 0;
    } else if (l->told || (again && l->gone)) {
        n = gone(l, out, cap);
    }
    l->wait = n == 0 ? AW_LIVE_NONE : again ? AW_LIVE_LAST : AW_LIVE_ASKED;
    if (n == 0) {
        return 0;
    }
    l->said = 1;
    l->ms = now_ms;
    l->sum = sum;
    l->sent++;
    return frame(l, out, n);
}

size_t aw_live_end(aw_live_t *l, char *out, size_t cap)
{
    size_t n = l->told && cap > AW_LIVE_HEAD ? gone(l, out, cap) : 0;

    l->wait = AW_LIVE_NONE;
    return n ? frame(l, out, n) : 0;
}

void aw_live_answer(aw_live_t *l, const uint8_t *d, size_t n)
{
    if (n == 5 && memcmp(d, "AB1 K", 5) == 0) {
        l->taken++;
        l->wait = AW_LIVE_NONE;
    } else if (n == 22 && memcmp(d, "AB1 T ", 6) == 0) {
        for (size_t i = 6; i < 22; i++) {
            if (!((d[i] >= '0' && d[i] <= '9') || (d[i] >= 'a' && d[i] <= 'f'))) {
                return;
            }
        }
        memcpy(l->token, d + 6, 16);
        l->token[16] = 0;
        if (l->wait == AW_LIVE_ASKED) {
            l->wait = AW_LIVE_AGAIN;
        }
    }
}
