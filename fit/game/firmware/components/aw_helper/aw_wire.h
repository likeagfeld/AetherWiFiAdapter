/* SPDX-License-Identifier: GPL-3.0-only
 * Based on SATURNET by shurBAYO (Los SaturninoS): controller port 2 link, modem firmware and game patches.
 * SATURNET - Copyright (C) 2026 shurBAYO. This file: Aether WiFi Adapter, 2026.
 *
 * The bits on the cable for SATURNET's link, a port of SATURNET 0.7.1's enlace2.h (e:N below is its line N),
 * with no hardware access: the caller samples TH and TR, calls aw_wire_look with every sample (changed or
 * not, as upstream's loop does, saturnet_071.ino:486-487) and writes the two answer lines as the return
 * value says. Bytes go to and come from the frame layer (aw_frame.h).
 *   console -> adapter: TH is the clock, TR the data (e:3-4). No frame line: a frame opens when TR falls 3
 *     times in a row with TH high and still (e:5, e:39); its end is told by the header's lengths (e:26).
 *   adapter -> console: D carries the data, U the acknowledge (e:4; on the adapter board P_RET = GPIO 5 = D
 *     and P_ACK = GPIO 3 = U, saturnet_071.ino:27-28). At every clock edge: the console's bit is taken,
 *     the next bit of ours goes on D, 4 us later U takes the clock's level (e:16-19).
 *   A frame that stands still for more than 300 ms is closed (e:49). After any close the two lines keep
 *     their last levels for more than 5 ms and are then put high (e:13, e:50): the console may not have read yet.
 * At rest both lines are high, as an empty port's. No allocation, the caller's clock (milliseconds). */
#ifndef AW_WIRE_H
#define AW_WIRE_H

#include <stddef.h>
#include <stdint.h>
#include "aw_frame.h"

#define AW_WIRE_FALLS 3u        /* e:39 */
#define AW_WIRE_STILL_MS 300u   /* e:49 */
#define AW_WIRE_LOOSE_MS 5u     /* e:50 */
#define AW_WIRE_SETTLE_US 4u    /* e:18: D steady before U confirms */

enum {
    AW_WIRE_NONE = 0,           /* nothing to write */
    AW_WIRE_REST = 1,           /* write D = 1 and U = 1 (e:44, e:50) */
    AW_WIRE_BIT = 2             /* write D = ret, wait aw_wire_settle() us, write U = ack (e:17-19) */
};

typedef struct {
    uint8_t clk, dat;           /* the levels of the last look (e2Reloj, e2Dato) */
    uint8_t falls, bits;        /* e2Bajadas, e2Bits */
    uint8_t open, loose;        /* e2Abierto, e2Suelta */
    uint8_t in, out;            /* e2Dentro, e2Fuera */
    uint8_t ret, ack;           /* the levels to have on D and U */
    uint32_t t_ms;              /* e2T */
    uint32_t starts, th_edges, tr_edges;   /* e2Inicios, e2CambiosTH, e2CambiosTR */
    uint32_t empty;             /* ours: frames that opened and were closed by the 300 ms without one clock edge */
    uint32_t marks;             /* ours: frames whose first byte was not the mark (with `empty`: opens that were
                                   no console's library, or a library that gave up at once) */
} aw_wire_t;

void aw_wire_init(aw_wire_t *w);
/* One look at the cable: the levels of TH (c) and TR (d). Returns AW_WIRE_*. */
int aw_wire_look(aw_wire_t *w, aw_frame_t *f, aw_modem_t *m, uint32_t now_ms, int c, int d);
/* For a driver that shares the pins with another link: the levels moved while this one was not looking. */
void aw_wire_track(aw_wire_t *w, int c, int d);
/* The wait of the bit just taken. A console reads D only after it saw U change, and Aether's discs wait once more before they do: for them
 * this one may go. A bit read too early is the one before it: a wrong bit like any other (tests/test_ahead.c). */
static inline __attribute__((always_inline)) unsigned aw_wire_settle(const aw_frame_t *f, const aw_modem_t *m) { return f->kind ? m->settle : AW_WIRE_SETTLE_US; }
/* From the look that saw a clock edge to its acknowledge written, in the caller's ticks. Counted after the answer. The edge itself lies up to
 * one look earlier. */
#define AW_WIRE_ANS_N 48u
#define AW_WIRE_ANS_STEP 128u   /* 0.53 us at 240 MHz: up to 25.6 us by steps, above in the last */
typedef struct { uint32_t n, worst, b[AW_WIRE_ANS_N]; } aw_wire_ans_t;
static inline __attribute__((always_inline)) void aw_wire_answered(aw_wire_ans_t *a, uint32_t ticks)
{
    uint32_t k = ticks / AW_WIRE_ANS_STEP;

    a->n++;
    a->b[k < AW_WIRE_ANS_N ? k : AW_WIRE_ANS_N - 1u]++;
    if (ticks > a->worst) a->worst = ticks;
}
/* How long a console's frame took, first acknowledge to last, in ticks: the longest whole one, the longest it gave up half-way, how many of
 * those. After every acknowledge, as aw_wire_answered. slow, edges: the whole one that was slowest for its length, its time and the clock
 * edges in it: a frame of 8 bytes says as much as one of 16. Where it gave up: bits, the clock edges so far; at, by whole bytes; at4, right
 * after the 4th (the header is through); the last ones as they were. bn, be, bt: whole ones in this block, their edges and time; step: that
 * of the last full block, of the quickest and of the slowest one: a disc's menus wait longer at an edge than its game may, and one average
 * over both would say neither. */
#define AW_WIRE_CUT_N 24u
#define AW_WIRE_LAST_N 8u
#define AW_WIRE_BLOCK 256u         /* whole frames: about 4 s of a game */
typedef struct {
    uint32_t t0, last, on, whole, cut, cuts, slow, edges;
    uint32_t bits, at4, bn, be, bt;
    struct { uint32_t t, e; } step[3];
    uint32_t at[AW_WIRE_CUT_N];
    struct { uint32_t bits, ticks; } was[AW_WIRE_LAST_N];
} aw_wire_len_t;
static inline __attribute__((always_inline)) void aw_wire_length(aw_wire_len_t *l, const aw_wire_t *w, const aw_frame_t *f, uint32_t now)
{
    if (w->open && w->bits == 1 && !f->n) {
        if (l->on) {
            uint32_t b = l->bits / 8u, k = l->cuts++ % AW_WIRE_LAST_N;

            if (l->last - l->t0 > l->cut) l->cut = l->last - l->t0;
            l->at[b < AW_WIRE_CUT_N ? b : AW_WIRE_CUT_N - 1u]++;
            l->at4 += l->bits == 32u;
            l->was[k].bits = l->bits;
            l->was[k].ticks = l->last - l->t0;
        }
        l->t0 = now;
        l->on = 1;
        l->bits = 0;
    }
    l->last = now;
    l->bits++;                                  /* all that an edge in the middle of a frame costs more */
    if (!w->open && l->on) {
        l->on = 0;
        uint32_t t = now - l->t0, e = (uint32_t)(f->down[2] > f->up[2] ? f->down[2] : f->up[2]) * 8u + 47u;    /* both stand until the next open */

        if (t > l->whole) l->whole = t;
        l->be += l->bits;
        l->bt += t < 0xFFFFFFu ? t : 0xFFFFFFu;     /* 70 ms: the sum of a block fits */
        if (++l->bn == AW_WIRE_BLOCK) {
            for (uint32_t k = 0; k < 3; k++) {
                uint64_t a = (uint64_t)l->bt * l->step[k].e, b = (uint64_t)l->step[k].t * l->be;

                if (!k || !l->step[k].e || (k == 1 ? a < b : a > b)) {
                    l->step[k].t = l->bt;
                    l->step[k].e = l->be;
                }
            }
            l->bn = l->be = l->bt = 0;
        }
        if ((uint64_t)t * l->edges >= (uint64_t)l->slow * e) {
            l->slow = t;
            l->edges = e;
        }
    }
}
/* ,"edge_ns":[the last block's, the quickest's, the slowest's],"cut_after4":n,"cut_bytes":[by whole bytes],"cut_last":[[bits,us],...] the newest first. Its length; 0, nothing written: no room. */
#define AW_WIRE_CUTS_TEXT 480u
int aw_wire_cuts(char *out, size_t cap, const aw_wire_len_t *l, uint32_t ticks_per_us);
uint32_t aw_wire_ans_mid(const aw_wire_ans_t *a);       /* the middle one, to one step */
/* 1 while the two lines are this link's: a frame is open, or closed and not yet put to rest. */
static inline int aw_wire_busy(const aw_wire_t *w) { return w->open || w->loose; }

#endif
