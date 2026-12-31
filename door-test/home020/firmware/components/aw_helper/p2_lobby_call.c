/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the console's call. See p2_lobby_call.h. Written from the server of Rudger's
 * helper (sbhelper.py at 369c47ca, class Server); the line of each rule is given. */
#include <string.h>

#include "p2_lobby_call.h"

void p2_call_init(p2_call_t *c) { memset(c, 0, sizeof(*c)); }

unsigned p2_call_up(p2_call_t *c, uint64_t now)
{
    unsigned ev = c->up ? P2_CALL_ENDED : 0;
    memset(c, 0, sizeof(*c));
    c->up = 1;
    c->last_rx = c->last_frame = now;
    return ev | P2_CALL_NEW;
}

unsigned p2_call_down(p2_call_t *c, uint64_t now)
{
    (void)now;
    if (!c->up) return 0;
    c->up = 0;                              /* Server._close, h:14905 */
    return P2_CALL_ENDED;
}

/* The call ends for the helper and a new one waits on the line for the menu's HELLO (_keep_return, h:14985). */
static unsigned keep_return(p2_call_t *c, uint64_t now)
{
    c->hello = c->game = 0;
    c->kept = c->returning = 1;
    c->kept_t = c->last_rx = now;
    return P2_CALL_ENDED | P2_CALL_NEW;
}

unsigned p2_call_admit(p2_call_t *c, uint64_t now, int is_hello)
{
    if (c->up) return 0;
    return is_hello ? p2_call_up(c, now) : P2_CALL_DROP;
}

int p2_call_bytes(p2_call_t *c, uint64_t now)
{
    if (!c->up) return 0;
    c->last_rx = now;
    return c->kept && c->returning;
}

unsigned p2_call_frame(p2_call_t *c, uint64_t now, int is_hello, int call_hello, int loading, int bye, int keep)
{
    unsigned ev = 0;
    if (!c->up) return 0;
    c->last_frame = now;
    c->hello = (uint8_t)(call_hello != 0);
    if (is_hello && c->kept) {              /* _keep_line_frame, h:14955: reattached */
        c->kept = c->returning = 0;
        ev |= P2_CALL_REATTACH;
    } else {
        c->loading = (uint8_t)(loading != 0);
        if (c->loading && !c->kept) {       /* LOADING: kept for the disc's HELLO, from the first one said */
            c->kept = 1;
            c->returning = 0;
            c->kept_t = now;
        }
    }
    if (bye && keep) return ev | keep_return(c, now);       /* h:15203 */
    if (bye) {                              /* h:15207: the helper hangs up; here the call is just not held */
        c->up = 0;
        return ev | P2_CALL_ENDED | P2_CALL_CLOSED;
    }
    return ev;
}

void p2_call_game(p2_call_t *c, int on)
{
    c->game = (uint8_t)(on != 0);
}

void p2_call_reset_sent(p2_call_t *c, uint64_t now)
{
    if (!c->up) return;
    if (c->game) {                          /* _ls_to_saturn, h:15128 */
        c->has_reset = 1;
        c->reset_t = now;
    }
    if (c->kept && c->returning) c->kept_t = now;   /* counted as gone, it goes back to its menu only now */
}

/* The wait that can run out: a return's always, LOADING's while the bytes are the menu's (h:15373-15377). */
static int waits(const p2_call_t *c)
{
    return c->kept && (c->returning || (!c->game && c->loading));
}

static uint64_t quiet_from(const p2_call_t *c)      /* Server.quiet_from, h:15118 */
{
    return c->has_reset && c->reset_t > c->last_rx ? c->reset_t : c->last_rx;
}

unsigned p2_call_step(p2_call_t *c, uint64_t now, int ls_active)
{
    if (!c->up) return 0;
    /* a wait that ran out (_keep_return_check h:14996, _keep_line h:14969) */
    if (waits(c) && now - c->kept_t >= P2_KEEP_LINE_US) {
        c->up = 0;
        return P2_CALL_ENDED | P2_CALL_CLOSED;
    }
    /* a game that is over, and the console silent: it was reset (_after_game h:15060, _drop_line h:15068) */
    if (c->game && !ls_active && now - quiet_from(c) >= P2_CALL_QUIET_US) return keep_return(c, now);
    return 0;
}

int p2_call_present(const p2_call_t *c, uint64_t now)
{
    return c->up && c->hello && (c->game || now - c->last_frame < P2_PRESENT_US);
}

uint64_t p2_call_due(const p2_call_t *c, uint64_t now, int ls_active)
{
    uint64_t at = UINT64_MAX;
    if (!c->up) return at;
    if (waits(c)) at = c->kept_t + P2_KEEP_LINE_US;
    if (c->game && !ls_active && quiet_from(c) + P2_CALL_QUIET_US < at) at = quiet_from(c) + P2_CALL_QUIET_US;
    if (p2_call_present(c, now) && !c->game && c->last_frame + P2_PRESENT_US < at) at = c->last_frame + P2_PRESENT_US;
    if (at == UINT64_MAX) return at;
    return at > now ? at - now : 0;
}
