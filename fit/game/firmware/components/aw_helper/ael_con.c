/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the console's connection. See ael_con.h. The pace is the helper's
 * Server._relay_flush (a send leaves the window once it is a whole window old), the silence its
 * Lockstep._saturn_quiet. */
#include "ael_con.h"

#include <string.h>

static void clear(ael_con_t *c)
{
    c->head = c->len = c->plain = 0;
    c->game = c->keepalive = c->waiting = 0;
    c->win_n = 0;
}

void ael_con_init(ael_con_t *c)
{
    memset(c, 0, sizeof(*c));
}

int ael_con_attach(ael_con_t *c, uint32_t conn, uint64_t now_us)
{
    int what = (c->on ? AEL_CON_REPLACED : 0) | (c->on && c->game ? AEL_CON_GAME_ENDED : 0);
    clear(c);
    c->on = 1;
    c->conn = conn;
    c->last_rx = now_us;
    return what;
}

int ael_con_detach(ael_con_t *c, uint32_t conn)
{
    int what;
    if (!c->on || c->conn != conn) return 0;
    what = c->game ? AEL_CON_GAME_ENDED : 0;
    clear(c);
    c->on = 0;
    return what;
}

void ael_con_heard(ael_con_t *c, uint64_t now_us)
{
    c->last_rx = now_us;
}

void ael_con_game(ael_con_t *c, int on, uint64_t now_us)
{
    c->game = on != 0;
    c->keepalive = c->waiting = 0;      /* each game's hook shows it anew */
    if (on) c->last_rx = now_us;
}

void ael_con_keepalive(ael_con_t *c)
{
    c->keepalive = 1;
}

void ael_con_waiting(ael_con_t *c, int on)
{
    c->waiting = on != 0;
}

int ael_con_quiet(const ael_con_t *c, uint64_t now_us)
{
    if (!c->on || !c->game || !c->keepalive || now_us < c->last_rx) return 0;
    return now_us - c->last_rx >= (c->waiting ? AEL_CON_QUIET_WAIT_US : AEL_CON_QUIET_US);
}

size_t ael_con_put(ael_con_t *c, const uint8_t *data, size_t n, int paced)
{
    size_t at, first;
    if (!c->on || !n || n > (size_t)(AEL_CON_BUF - c->len)) return 0;
    at = (size_t)(c->head + c->len) % AEL_CON_BUF;
    first = AEL_CON_BUF - at < n ? AEL_CON_BUF - at : n;
    memcpy(c->buf + at, data, first);
    memcpy(c->buf, data + first, n - first);
    if (!paced && c->plain == c->len) c->plain = (uint16_t)(c->plain + n);
    c->len = (uint16_t)(c->len + n);
    return n;
}

/* Game bytes that may still go in the window that ends now; sends a whole window old are forgotten. */
static size_t game_room(ael_con_t *c, uint64_t now_us)
{
    size_t  sent = 0;
    uint8_t i, keep = 0;
    for (i = 0; i < c->win_n; i++) {
        if (now_us >= c->win_t[i] && now_us - c->win_t[i] >= AEL_CON_GAME_WIN_US) continue;
        c->win_t[keep] = c->win_t[i];
        c->win_bytes[keep] = c->win_bytes[i];
        sent += c->win_bytes[keep++];
    }
    c->win_n = keep;
    return sent >= AEL_CON_GAME_BYTES ? 0 : AEL_CON_GAME_BYTES - sent;
}

static void pull(ael_con_t *c, uint8_t *out, size_t n)
{
    size_t first = (size_t)(AEL_CON_BUF - c->head) < n ? (size_t)(AEL_CON_BUF - c->head) : n;
    memcpy(out, c->buf + c->head, first);
    memcpy(out + first, c->buf, n - first);
    c->head = (uint16_t)((c->head + n) % AEL_CON_BUF);
    c->len = (uint16_t)(c->len - n);
}

size_t ael_con_take(ael_con_t *c, uint64_t now_us, uint8_t *out, size_t cap)
{
    size_t n = 0, more;
    if (!c->on) return 0;
    if (c->plain) {                     /* a menu reply: as much as the exchange carries */
        n = c->plain < cap ? c->plain : cap;
        pull(c, out, n);
        c->plain = (uint16_t)(c->plain - n);
    }
    more = c->plain ? 0 : c->len;
    if (more > cap - n) more = cap - n;
    if (more) {
        size_t room = game_room(c, now_us);
        if (more > room) more = room;
    }
    if (more) {
        pull(c, out + n, more);
        c->win_t[c->win_n] = now_us;
        c->win_bytes[c->win_n++] = (uint8_t)more;
        n += more;
    }
    return n;
}

uint64_t ael_con_due(const ael_con_t *c, uint64_t now_us)
{
    size_t   sent = 0;
    uint64_t first = 0;
    uint8_t  i;
    int      any = 0;
    if (!c->on || !c->len) return UINT64_MAX;
    if (c->plain) return 0;
    for (i = 0; i < c->win_n; i++) {
        if (now_us >= c->win_t[i] && now_us - c->win_t[i] >= AEL_CON_GAME_WIN_US) continue;
        sent += c->win_bytes[i];
        if (!any || c->win_t[i] < first) first = c->win_t[i];
        any = 1;
    }
    if (sent < AEL_CON_GAME_BYTES) return 0;
    return first + AEL_CON_GAME_WIN_US > now_us ? first + AEL_CON_GAME_WIN_US - now_us : 0;
}
