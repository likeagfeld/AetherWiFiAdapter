/* SPDX-License-Identifier: GPL-3.0-only
 * Based on SATURNET by shurBAYO (Los SaturninoS): controller port 2 link, modem firmware and game patches.
 * SATURNET - Copyright (C) 2026 shurBAYO. This file: Aether WiFi Adapter, 2026.
 *
 * See aw_frame.h. "m:NN" is a line of SATURNET 0.7.1's modem.h, "e:NN" of its enlace2.h, "i:NN" of its .ino.
 * tests/test_frame.cpp runs those beside this file and compares every byte. */
#include "aw_frame.h"
#include <string.h>

static uint16_t check_on(uint16_t c, const uint8_t *p, int n)   /* i:61-65 */
{
    while (n--) {
        c ^= (uint16_t)(*p++ << 8);
        for (int k = 0; k < 8; k++) {
            c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
        }
    }
    return c;
}

uint16_t aw_frame_check(const uint8_t *p, int n) { return check_on(0xFFFF, p, n); }

uint8_t aw_frame_head(uint8_t kind, uint8_t ctl, uint8_t n)
{
    return kind ? (uint8_t)(ctl ^ (ctl << 1 | ctl >> 7) ^ n ^ n << 2 ^ 0xAF) : (uint8_t)~(ctl ^ n);
}

void aw_frame_init(aw_frame_t *f)
{
    memset(f, 0, sizeof(*f));
    f->seq = 0x80;                                  /* m:10-11 */
    f->seen = 0x80;
    f->fresh = 1;
}

/* the next chunk: what was given back first */
static uint8_t take(aw_frame_t *f, aw_modem_t *m, uint8_t *d)
{
    uint8_t most = f->small ? 8 : AW_FRAME_MAX, k = f->rest_n < most ? f->rest_n : most;

    if (!k) {
        return (uint8_t)aw_modem_take(m, d, most);
    }
    memcpy(d, f->rest, k);
    f->rest_n = (uint8_t)(f->rest_n - k);
    memmove(f->rest, f->rest + k, f->rest_n);
    return k;
}

/* A program that takes 8 at a time begins and has taken nothing yet: the chunks that stand are cut anew, before what is still given
 * back. Never more than two chunks' bytes in all: new ones are only taken from the modem once nothing is left here. */
static void give_back(aw_frame_t *f)
{
    unsigned a = f->pend_n, b = f->pend2_n;

    f->recut = 0;
    if (!a || a + b + f->rest_n > sizeof(f->rest)) {
        return;
    }
    memmove(f->rest + a + b, f->rest, f->rest_n);
    memcpy(f->rest, f->pend, a);
    memcpy(f->rest + a, f->pend2, b);
    f->rest_n = (uint8_t)(f->rest_n + a + b);
    f->pend_n = f->pend2_n = 0;
    f->seq ^= 0x80;                                 /* the next chunk made has the turn of the one taken back */
}

uint8_t aw_frame_open(aw_frame_t *f, aw_modem_t *m, uint32_t now_ms)
{
    uint16_t c, c2;

    if (f->n) {                                     /* e:40: the one before stopped half-way */
        f->bad++;
    }
    f->n = 0;
    f->was_told = f->told;                          /* a frame that ends half-way says nothing, and the next nothing of the one before it */
    f->told = 0;
    aw_modem_tick(m, now_ms);                       /* m:86-91 */
    f->over = 0;
    if (f->recut) {
        give_back(f);
    }
    if (!f->pend_n) {                               /* m:92-98: a new chunk only when the last was confirmed */
        f->pend_n = take(f, m, f->pend);
        if (f->pend_n) {
            f->seq ^= 0x80;
        }
        f->again = 1;
    } else if (f->ahead && f->kind_was && !f->again) {
        if (!f->pend2_n) {
            f->pend2_n = take(f, m, f->pend2);
        }
        f->over = f->pend2_n != 0;
        f->again = !f->over;
    }
    f->down[0] = 0x5A;                              /* m:99-103 */
    f->down[1] = (uint8_t)((f->over ? f->seq ^ 0x80 : f->seq) | (f->seen >> 1) | (f->fresh ? 2 : 0) | (aw_modem_carrier(m) ? 1 : 0));
    f->down[2] = f->over ? f->pend2_n : f->pend_n;
    f->down[3] = aw_frame_head(0, f->down[1], f->down[2]);
    f->down2[0] = aw_frame_head(1, f->down[1], f->down[2]);
    f->kind = 0;
    memcpy(f->down + 4, f->over ? f->pend2 : f->pend, f->down[2]);
    c = aw_frame_check(f->down, 3);                 /* both kinds are made here: no edge waits for its answer yet */
    c2 = check_on(check_on(c, f->down2, 1), f->down + 4, f->down[2]);
    c = check_on(c, f->down + 3, 1 + f->down[2]);
    f->down2[1] = (uint8_t)(c2 >> 8);
    f->down2[2] = (uint8_t)c2;
    f->down[AW_FRAME_MAX + 4] = (uint8_t)(c >> 8);
    f->down[AW_FRAME_MAX + 5] = (uint8_t)c;
    return f->down[0];
}

void aw_frame_ahead(aw_frame_t *f, int on) { f->ahead = (uint8_t)(on != 0); }

/* The header is good: is the oldest chunk there? Ahead, it is asked before the rest of the frame can fail. */
static void receipt(aw_frame_t *f)
{
    int there = f->pend_n && ((f->up[1] << 1) & 0x80) == f->seq;

    if ((f->up[1] & 6) || !f->pend_n) {             /* a program that begins: close_frame's */
        return;
    }
    if (there) {
        memcpy(f->pend, f->pend2, sizeof(f->pend));
        f->pend_n = f->pend2_n;
        f->pend2_n = 0;
        if (f->pend_n) {
            f->seq ^= 0x80;
        }
        f->again = !f->over;                        /* pend is now the one that was after it: on its way in this frame, or still to go */
    } else {
        f->again = f->over;                         /* lost: what this frame carries is left by the console; else pend is on its way */
    }
}

static int longer(const aw_frame_t *f) { return f->down[2] > f->up[2] ? f->down[2] : f->up[2]; }

/* m:106-111: what goes down at place i, the first i bytes having come up */
static uint8_t out_at(const aw_frame_t *f, int i)
{
    int L;

    if (i < 4) {
        return f->down[i];
    }
    L = longer(f);
    if (i < 4 + L) {
        return i - 4 < f->down[2] ? f->down[i] : 0;
    }
    return i < L + 6 ? f->down[AW_FRAME_MAX + i - L] : 0;
}

/* m:113-142: a whole frame of n bytes came up */
static int close_frame(aw_frame_t *f, aw_modem_t *m, uint32_t now_ms, int n)
{
    int k = f->up[2], L = longer(f);

    if (n != L + 6 || k > AW_FRAME_MAX || aw_frame_head(f->kind, f->up[1], f->up[2]) != f->up[3] ||
        aw_frame_check(f->up, 4 + k) != (uint16_t)(f->up[L + 4] << 8 | f->up[L + 5])) {
        f->bad++;
        return AW_FRAME_BAD;
    }
    f->frames++;
    f->last_good_ms = now_ms;
    if (f->up[1] & 2) {                             /* m:121-126: the console has just loaded its program */
        f->pend_n = f->pend2_n = f->rest_n = f->recut = 0;
        f->seq = 0;
        f->seen = 0x80;
        f->fresh = 1;
        aw_modem_fresh(m);
        return AW_FRAME_GOOD;
    }
    if (f->up[1] & 4) {                             /* m:127-131: another program of the disc carries the call on */
        f->seq = f->pend_n ? 0x80 : 0;
        f->seen = 0x80;
        f->carried = f->fresh = f->again = 1;       /* the oldest first: its program may have had it, this one says nothing of that */
        return AW_FRAME_GOOD;
    }
    if (f->kind && f->was_told) {
        f->asked++;
        f->not_got += ((f->up[1] << 1 ^ f->was_told) & 0x80) != 0;
    }
    f->told = f->kind && f->down[2] && ((f->up[1] << 1 ^ f->down[1]) & 0x80) ? (uint8_t)((f->down[1] & 0x80) | 1) : 0;  /* not when it says that it has them */
    f->fresh = f->carried = 0;
    if (!(f->up[1] & 1) && aw_modem_carrier(m) && !(k == 16 && f->up[4] == 'P')) { /* m:134 */
        aw_modem_console_dropped(m);
    }
    f->kind_was = f->kind;
    if (!(f->ahead && f->kind)) {                   /* m:135: it arrived; the old mark's header check is too weak to believe it sooner */
        receipt(f);
    }
    if (k && (f->up[1] & 0x80) != f->seen) {        /* m:136-141: a new turn of the console's */
        f->seen ^= 0x80;
        if (!(f->up[1] & 1) && k == 16 && (f->up[4] == 'B' || f->up[4] == 'X' || f->up[4] == 'P')) {
            memcpy(f->report, f->up + 4, AW_FRAME_MAX);     /* the disc's own report: who hung up, where it stopped */
            f->reports++;
        } else {
            for (int i = 0; i < k; i++) {
                aw_modem_rx(m, now_ms, f->up[4 + i]);
            }
        }
    }
    return AW_FRAME_GOOD;
}

int aw_frame_byte(aw_frame_t *f, aw_modem_t *m, uint32_t now_ms, uint8_t up, uint8_t *next)
{
    *next = 0;
    if (f->n >= AW_FRAME_MAX + 6) {                 /* cannot happen: a frame closes at max(n, n') + 6 <= 22 */
        f->n = 0;
        f->bad++;
        return AW_FRAME_BAD;
    }
    f->up[f->n++] = up;                             /* e:23 */
    if (f->n == 1 && up == AW_FRAME_MARK2) {        /* before anything but our own mark went down */
        f->kind = 1;
        f->down[3] = f->down2[0];
        f->down[AW_FRAME_MAX + 4] = f->down2[1];
        f->down[AW_FRAME_MAX + 5] = f->down2[2];
    } else if (f->n == 1 && up != AW_FRAME_MARK) {  /* e:24 */
        f->bad++;
        f->n = 0;
        return AW_FRAME_BAD;
    }
    if (f->n == 4 && (f->up[2] > AW_FRAME_MAX || aw_frame_head(f->kind, f->up[1], f->up[2]) != f->up[3])) { /* e:25 */
        f->bad++;
        f->n = 0;
        return AW_FRAME_BAD;
    }
    if (f->n == 4) {
        f->small = f->kind && (f->up[1] & AW_FRAME_SMALL);
        f->recut = f->small && (f->up[1] & 4);      /* also when this frame stops half-way, or it would be too long for ever */
    }
    if (f->n == 4 && f->ahead && f->kind) {
        receipt(f);
    }
    if (f->n >= 4 && f->n == longer(f) + 6) {       /* e:26 */
        int n = f->n;

        f->n = 0;
        return close_frame(f, m, now_ms, n);
    }
    *next = out_at(f, f->n);                        /* e:27 */
    return AW_FRAME_MORE;
}

void aw_frame_abandon(aw_frame_t *f) { (void)f; }   /* counted at the next open, as e:40 does */
