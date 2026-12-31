/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: see aw_share.h. */
#include "aw_share.h"

void aw_share_init(aw_share_t *s, aw_link_t *link, aw_wire_t *wire, aw_frame_t *frame, aw_modem_t *modem)
{
    s->link = link;
    s->wire = wire;
    s->frame = frame;
    s->modem = modem;
    s->edges_wire = s->edges_link = 0;
    s->good_ms = s->full_n = s->let_go = 0;
}

/* after the link saw an edge or a poll: note when it woke and when it last took a good frame */
static void note(aw_share_t *s, int was_awake, uint32_t now_ms)
{
    /* up_okf: the frame in hand had a good check byte (also an empty one, which no counter of the link shows);
     * the link clears it at the next frame's first step */
    if (s->link->awake && (!was_awake || s->link->up_okf)) {
        s->good_ms = now_ms;
    }
#ifdef AW_PIPE /* a link with pipe mode (newer than the installed 0.1.0-b's, which never refuses a good frame) */
    if (s->link->stats.pipe_full != s->full_n) {    /* a good check byte too, refused because the network side is behind */
        s->full_n = s->link->stats.pipe_full;
        if (s->link->awake) {
            s->good_ms = now_ms;
        }
    }
#endif
}

int aw_share_edge(aw_share_t *s, uint32_t now_ms, int th, int tr)
{
    int r = 0;

    if (s->link->awake) {                           /* ours has the lines */
        s->edges_link++;
        aw_wire_track(s->wire, th, tr);
        return aw_link_on_inputs(s->link, th, tr) ? AW_SHARE_LINK : 0;   /* aw_share_idle() notes a good frame */
    }
    if (aw_wire_busy(s->wire)) {                    /* SATURNET's has them */
        s->edges_wire++;
        s->link->th = (uint8_t)(th != 0);
        s->link->tr = (uint8_t)(tr != 0);
        s->link->knock_sr = 0;
        return aw_wire_look(s->wire, s->frame, s->modem, now_ms, th, tr);
    }
    r = aw_wire_look(s->wire, s->frame, s->modem, now_ms, th, tr);
    if (aw_wire_busy(s->wire)) {                    /* it opened with this edge */
        s->link->th = (uint8_t)(th != 0);
        s->link->tr = (uint8_t)(tr != 0);
        s->link->knock_sr = 0;
        return r;
    }
    (void)aw_link_on_inputs(s->link, th, tr);       /* silent: it answers nothing; this edge may end its knock */
    note(s, 0, now_ms);
    return r;
}

int aw_share_idle(aw_share_t *s, uint32_t now_ms, uint32_t now_ticks, int th, int tr)
{
    int r = 0;

    if (!s->link->awake) {
        r = aw_wire_look(s->wire, s->frame, s->modem, now_ms, th, tr);
    }
    if (!aw_wire_busy(s->wire)) {
        int was = s->link->awake;

        if (aw_link_poll(s->link, now_ticks)) {
            r |= AW_SHARE_LINK;
        }
        note(s, was, now_ms);
        if (s->link->awake && (uint32_t)(now_ms - s->good_ms) >= AW_SHARE_DEAF_MS) {
            /* awake this long without one good frame: not a disc of ours. As aw_link.c's go_silent(). */
            s->link->awake = 0;
            s->link->in_frame = 0;
            s->link->linked = 0;
            s->link->knock_sr = 0;
            s->link->out.tl = 1;
            s->link->out.d = AW_IDLE_NIBBLE;
            s->let_go++;
            r |= AW_SHARE_LINK;
        }
    }
    return r;
}
