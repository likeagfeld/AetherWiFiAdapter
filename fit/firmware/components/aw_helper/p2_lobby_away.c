/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: our console's presence and what is held for it. See p2_lobby_away.h. Written from
 * the Links object of Rudger's helper (sbhelper.py at 369c47ca); the line of each rule is given. */
#include <string.h>

#include "p2_lobby_away.h"

void p2_away_init(p2_away_t *a, int lobby_on, uint64_t now)
{
    memset(a, 0, sizeof(*a));               /* h:1227-1247 */
    a->lobby_on = (uint8_t)(lobby_on != 0);
    a->online = a->touch_counts = 1;
    a->last_touch = now;                    /* absent_since: read only once it has been here and gone */
}

int p2_away_present(p2_away_t *a, int on, uint64_t now)
{
    if ((on != 0) == a->present) return 0;
    a->present = (uint8_t)(on != 0);
    if (on) {
        a->ever_present = 1;
        a->gone_left = a->reconnecting = a->bye = 0;
    } else {
        a->absent_since = now;
        /* away with no BYE, LOADING or return said: its call dropped, and it is held to call back */
        a->reconnecting = (uint8_t)!(a->bye || a->loading || a->returning);
    }
    return 1;
}

int p2_away_returning(p2_away_t *a, int on, uint64_t now)
{
    if (on) a->returning_until = now + P2_LOAD_HOLD_US;
    if ((on != 0) == a->returning) return 0;
    a->returning = (uint8_t)(on != 0);
    return 1;
}

void p2_away_touch(p2_away_t *a, uint64_t now)
{
    a->last_touch = now;
    a->idle_left = 0;
}

void p2_away_online(p2_away_t *a, int on)
{
    if ((on != 0) == a->online) return;
    a->online = (uint8_t)(on != 0);
    if (on) a->idle_left = a->gone_left = 0;
}

int p2_away_expire(p2_away_t *a, uint64_t now)
{
    return a->returning && now >= a->returning_until ? p2_away_returning(a, 0, now) : 0;
}

/* its call dropped, or it left a game: held for it to call back */
int p2_away_held(const p2_away_t *a, int in_room) { return (a->reconnecting || a->returning) && !a->present && in_room; }

uint64_t p2_away_hold_us(const p2_away_t *a, int in_room)
{
    return a->loading || a->returning || (p2_away_held(a, in_room) && a->slow_back) ? P2_LOAD_HOLD_US : P2_GONE_LEAVE_US;
}

int p2_away_said(const p2_away_t *a, uint64_t now, int in_room)
{
    return p2_away_held(a, in_room) && a->ever_present && now - a->absent_since >= (a->returning ? P2_RETURN_SAY_US : P2_RECONNECT_SAY_US);
}

int p2_away_lobby(p2_away_t *a, uint64_t now, int ls_active, int in_room)
{
    int why = P2_AWAY_NOTHING;
    if (ls_active) a->last_touch = now;     /* a lockstep game sends no POLLs: playing it is not being idle */
    if (!a->lobby_on) return P2_AWAY_NOTHING;
    if (!a->in_lobby) {
        /* (the helper also asks "not left away": a present console never is, h:3403) */
        if (!(a->online && a->present && !a->idle_left)) return P2_AWAY_NOTHING;
        a->in_lobby = 1;
        return P2_AWAY_JOIN;
    }
    if (!a->online) {
        why = P2_AWAY_LEAVE_OFFLINE;
    } else if (a->touch_counts && now - a->last_touch >= P2_IDLE_LEAVE_US && !in_room) {
        /* a room member waiting for friends stays: idleness shows, it never drops a seat from a start */
        a->idle_left = 1;
        why = P2_AWAY_LEAVE_IDLE;
    } else if (!a->present && !a->playing && now - a->absent_since >= p2_away_hold_us(a, in_room)) {
        a->gone_left = 1;
        why = P2_AWAY_LEAVE_GONE;
    }
    if (why) a->in_lobby = 0;
    return why;
}

uint16_t p2_away_absent(const p2_away_t *a, uint64_t now)
{
    uint64_t s;
    if (!a->ever_present) return P2_ABSENT_NEVER;
    if (a->present) return 0;
    s = (now - a->absent_since) / 1000000u;
    return (uint16_t)(s < P2_ABSENT_NEVER - 1u ? s : P2_ABSENT_NEVER - 1u);
}

uint8_t p2_away_lflags(const p2_away_t *a, uint64_t now)
{
    unsigned f = (a->in_lobby ? P2_AWAY_L_LOBBY : 0) | (a->present ? P2_AWAY_L_PRESENT : 0);
    if (a->loading || a->returning) f |= P2_AWAY_L_LOADING;
    if (a->lobby_on && !a->in_lobby) f |= P2_AWAY_L_LEFT;
    if (a->present && a->touch_counts && now - a->last_touch >= P2_IDLE_US) f |= P2_AWAY_L_IDLE;
    return (uint8_t)f;
}

uint8_t p2_away_xflags(const p2_away_t *a, uint64_t now, int in_room)
{
    return (uint8_t)((a->returning ? P2_AWAY_X_RETURNING : 0) | (p2_away_said(a, now, in_room) ? P2_AWAY_X_RECONNECTING : 0));
}
