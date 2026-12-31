/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: one plug, two links. The Aether discs speak our own link (aw_link.h, wire version 0:
 * a 32-step knock, then frames answered on TL and the four data lines); the classic and adapter discs speak
 * SATURNET's (aw_wire.h: three falls of TR with TH high, then frames answered on D and U). Both use TH and TR
 * toward the adapter. No setting: while nothing is open both listen to the same edges, and the first to hear
 * its own opening has the lines until it lets go:
 *   - the knock was heard: SATURNET's side does not look until our link is silent again (500 ms without a step);
 *   - three falls were heard: our link's knock memory is cleared and it does not look until SATURNET's frame is
 *     closed and its two lines are back at rest (5 ms after the close).
 * Neither can keep the lines for ever. SATURNET's frame ends by its lengths (22 bytes at most) or 300 ms of
 * standstill. Our link sleeps after 500 ms without a step, but a console that only reads the port (TH moving
 * every picture, as its own menu does) is a step each time and would keep it awake: so our link is also put to
 * sleep when it has been awake for AW_SHARE_DEAF_MS without one frame whose check byte was good. A disc whose
 * steps stop for 500 ms loses the link anyway and knocks again; this only adds: steps that carry no good
 * frame for that long are not a disc.
 * At rest all five outputs are high under both: an empty port. No allocation, no hardware access. */
#ifndef AW_SHARE_H
#define AW_SHARE_H

#include "aw_link.h"
#include "aw_wire.h"

#define AW_SHARE_DEAF_MS 2000u

enum {
    AW_SHARE_LINK = 0x10        /* in the return value: write our link's nibble, then its TL (aw_link.h) */
};                              /* the low bits: AW_WIRE_REST or AW_WIRE_BIT for D and U (aw_wire.h) */

typedef struct {
    aw_link_t *link;
    aw_wire_t *wire;
    aw_frame_t *frame;
    aw_modem_t *modem;
    uint32_t edges_wire, edges_link;    /* edges that belonged to SATURNET's frames, to our link awake */
    uint32_t good_ms;                   /* our link awake: when it woke or last took a frame with a good check byte */
    uint32_t full_n;                    /* the link's pipe_full count at the last look */
    uint32_t let_go;                    /* times our link was put to sleep by AW_SHARE_DEAF_MS */
} aw_share_t;

void aw_share_init(aw_share_t *s, aw_link_t *link, aw_wire_t *wire, aw_frame_t *frame, aw_modem_t *modem);
/* TH or TR differs from the sample before. */
int aw_share_edge(aw_share_t *s, uint32_t now_ms, int th, int tr);
/* Nothing moved; often (every 100 us or so). now_ticks is aw_link_poll's counter. */
int aw_share_idle(aw_share_t *s, uint32_t now_ms, uint32_t now_ticks, int th, int tr);

#endif
