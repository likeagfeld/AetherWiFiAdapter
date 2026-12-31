/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, 2026. See aw_side.h. */
#include <string.h>
#include "aw_side.h"

void aw_side_init(aw_side_t *s, const aw_side_port_t *port, int keep_helper)
{
    memset(s, 0, sizeof *s);
    s->port = *port;
    s->keep = keep_helper ? 1 : 0;
    s->want = s->keep ? AW_SIDE_HELPER : AW_SIDE_NONE;
}

void aw_side_stay(aw_side_t *s, uint32_t ms) { s->stay_ms = ms; }

int aw_side_route(const char *number)
{
    return number && strcmp(number, AW_SIDE_DOOR) == 0 ? AW_SIDE_HELPER : AW_SIDE_CALL;
}

static uint8_t at_rest(const aw_side_t *s) { return s->keep ? AW_SIDE_HELPER : AW_SIDE_NONE; }

void aw_side_dial(aw_side_t *s, uint32_t now_ms, const char *number)
{
    s->want = (uint8_t)aw_side_route(number);
    s->staying = 0;
    s->dial = 1;
    s->dial_ms = now_ms;
    s->failed = 0;                               /* a dial is tried at once */
}

void aw_side_hangup(aw_side_t *s, uint32_t now_ms)
{
    s->dial = 0;
    if (s->stay_ms && s->have == AW_SIDE_HELPER && s->want == AW_SIDE_HELPER && !s->asked) {
        s->staying = 1;                          /* wanted still: aw_side_step ends it */
        s->stay_from = now_ms;
        return;
    }
    s->want = at_rest(s);
}

void aw_side_rest(aw_side_t *s)
{
    if (s->staying && !s->dial) {
        s->staying = 0;
        s->want = at_rest(s);
    }
}

static int refuse(aw_side_t *s)
{
    s->dial = 0;
    s->want = at_rest(s);
    s->refused++;
    return AW_SIDE_EV_REFUSED;
}

/* The one place the slot changes. Order: free what is there, and only then make. */
int aw_side_step(aw_side_t *s, uint32_t now_ms)
{
    if (s->staying && now_ms - s->stay_from >= s->stay_ms) {
        s->staying = 0;
        s->want = at_rest(s);
    }
    /* 1. what is held and not wanted goes; a helper that was asked to leave goes whatever is wanted */
    if (s->have == AW_SIDE_HELPER && (s->asked || s->want != AW_SIDE_HELPER)) {
        if (!s->asked) {
            s->asked = 1;
            s->port.helper_leave(s->port.ctx);
        }
        if (!s->port.helper_quiet(s->port.ctx)) {
            if (s->dial && now_ms - s->dial_ms >= AW_SIDE_LEAVE_MS) {
                s->overrun++;
                return refuse(s);
            }
            return AW_SIDE_EV_NONE;              /* nothing is made while it lives */
        }
        s->port.helper_free(s->port.ctx);
        s->freed[AW_SIDE_HELPER]++;
        s->have = AW_SIDE_NONE;
        s->asked = 0;
    } else if (s->have == AW_SIDE_CALL && (s->call_asked || s->want != AW_SIDE_CALL)) {
        if (!s->call_asked) {
            s->call_asked = 1;
            s->call_asked_ms = now_ms;
            s->port.call_leave(s->port.ctx);
        }
        if (!s->port.call_quiet(s->port.ctx)) {
            if (now_ms - s->call_asked_ms < AW_SIDE_CALL_LEAVE_MS) {
                return AW_SIDE_EV_NONE;          /* nothing is made while it lives; a dial waits */
            }
            s->call_overrun++;                   /* its last question got no answer: freed all the same */
        }
        s->port.call_free(s->port.ctx);
        s->freed[AW_SIDE_CALL]++;
        s->have = AW_SIDE_NONE;
        s->call_asked = 0;
    }
    /* 2. the slot is empty: make what is wanted */
    if (s->have == AW_SIDE_NONE && s->want != AW_SIDE_NONE) {
        int r;

        if (s->failed && (int32_t)(now_ms - s->again_ms) < 0) {
            return AW_SIDE_EV_NONE;
        }
        r = s->want == AW_SIDE_HELPER ? s->port.helper_make(s->port.ctx) : s->port.call_make(s->port.ctx);
        if (r != 0) {
            uint8_t side = s->want;
            int ev = s->dial ? refuse(s) : AW_SIDE_EV_NONE;

            if (s->want == side) {               /* the same side is wanted again: not every turn */
                s->failed = 1;
                s->again_ms = now_ms + AW_SIDE_AGAIN_MS;
            }
            return ev;
        }
        s->failed = 0;
        s->have = s->want;
        s->made[s->have]++;
    }
    /* 3. the dial's answer */
    if (s->dial && s->have == s->want) {
        s->dial = 0;
        return AW_SIDE_EV_READY;
    }
    return AW_SIDE_EV_NONE;
}
