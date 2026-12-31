/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, MEASURING IMAGES ONLY: a stand-in for the console, so that the adapter can be tried with no game
 * running. It sits where the console's library sits: it opens a frame, calls the helper's number as a disc does
 * ("just started", ATZ, ATDT7926, CONNECT) and carries bytes both ways, 16 at most a visit, a chunk again until the
 * adapter's next head confirms it. The bytes come from a program on the network (chip/aw_mchip.c, the stand).
 * NOT here: the cable, and the port core's work. No allocation, the caller's clock. */
#ifndef AW_STAND_H
#define AW_STAND_H

#include <stdint.h>
#include "aw_frame.h"

enum { AW_STAND_NONE = 0, AW_STAND_FRESH, AW_STAND_RESET, AW_STAND_DIAL, AW_STAND_UP, AW_STAND_HANG };

typedef struct {
    uint8_t st, mine, his, dtr, n, text_n;
    uint8_t chunk[AW_FRAME_MAX];
    char text[80];
    uint32_t visits, bad, up, down, calls, connects, no_carriers;
} aw_stand_t;

void aw_stand_init(aw_stand_t *s);
void aw_stand_call(aw_stand_t *s);                              /* a console starts a program that calls the helper */
void aw_stand_hang(aw_stand_t *s);                              /* it hangs up: the next visit says so */
int aw_stand_ready(const aw_stand_t *s);                        /* 1: a call is up and the next chunk can be put */
void aw_stand_put(aw_stand_t *s, const uint8_t *d, unsigned n); /* n: 1 to 16, only when ready */
/* One visit. down: room for 16 bytes. Returns how many of them the call gave; s->st says how the call stands
 * (AW_STAND_NONE: over). */
unsigned aw_stand_visit(aw_stand_t *s, aw_frame_t *f, aw_modem_t *m, uint32_t now_ms, uint8_t *down);

#endif
