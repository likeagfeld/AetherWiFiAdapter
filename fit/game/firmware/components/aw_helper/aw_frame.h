/* SPDX-License-Identifier: GPL-3.0-only
 * Based on SATURNET by shurBAYO (Los SaturninoS): controller port 2 link, modem firmware and game patches.
 * SATURNET - Copyright (C) 2026 shurBAYO. This file: Aether WiFi Adapter, 2026.
 *
 * The frame between the console's library and the modem (aw_modem.h), byte by byte: the frame half of SATURNET
 * 0.7.1's modem.h (mPrepara's lines 92-103, mSale, mCierra) and the byte loop of its enlace2.h (lines 23-27).
 * With the console's mark 3C both header checks are aw_frame_head(1, ..) (below); all else is the same.
 *   up:   C3 ctl n ~(ctl^n) | max(n, n') bytes | check word of mark..data (16 bits, 1021H, start FFFFH)
 *   down: 5A ctl' n' ~(ctl'^n') | the same count | its own check word      both at the same time, n <= 16
 * NOT here: the bits on the cable (clock on TH, data on TR, answer and acknowledge lines, the 3 falls of TR that
 * open a frame, the 300 ms close): the port driver's. It calls aw_frame_open when a frame opens and
 * aw_frame_byte for every byte that came up, and sends what they return. No allocation, the caller's clock. */
#ifndef AW_FRAME_H
#define AW_FRAME_H

#include <stdint.h>
#include "aw_modem.h"

#define AW_FRAME_MAX 16
#define AW_FRAME_MARK 0xC3      /* a console's frame begins so: a game patched for SATURNET; the header check is ~(ctl ^ n), both ways */
#define AW_FRAME_MARK2 0x3C     /* or so: Aether's discs; the check is aw_frame_head()'s, both ways. SATURNET's misses the same bit wrong in ctl
                                 * and in itself; this one sees every one- and two-bit error (tests/test_head.c). Nothing is remembered from one
                                 * frame to the next: the two marks differ in all eight bits, and no header that occurs fits both checks. */

#define AW_FRAME_SMALL 8         /* ctl of a frame with AW_FRAME_MARK2: no chunk made from now on is longer than 8 bytes (the disc has no time for more
                                 * between V-BLANK-IN and its game's draw end). One already offered stays as it is, or the console could take a
                                 * part of it twice; but not when its program begins (ctl 04): that one has taken nothing yet. */

enum { AW_FRAME_MORE = 0, AW_FRAME_GOOD = 1, AW_FRAME_BAD = 2 };

typedef struct {
    uint8_t down[AW_FRAME_MAX + 6], up[AW_FRAME_MAX + 6];
    uint8_t pend[AW_FRAME_MAX], pend_n;  /* the chunk the console has not confirmed yet */
    uint8_t pend2[AW_FRAME_MAX], pend2_n;   /* the one after it, sent a turn ahead (aw_frame_ahead) */
    uint8_t ahead, kind_was, again, over;   /* on; the last good frame's kind; pend goes (again) before anything after it; this frame carries pend2 */
    uint8_t rest[2 * AW_FRAME_MAX], rest_n; /* given back when a program that takes 8 at a time carries the call on: goes before new bytes */
    uint8_t small, recut;                /* the console's last good header asks for 8 bytes a frame at most (AW_FRAME_SMALL); give back at the next open */
    uint8_t seq, seen;                   /* our turn bit; the console's last turn taken */
    uint8_t fresh, carried;              /* "just started" answered; another program carries the call on */
    uint8_t n;                           /* bytes of this frame so far */
    uint8_t kind;                        /* 1: this frame came with AW_FRAME_MARK2 */
    uint8_t down2[3];                    /* what then goes down instead: the header check and the check word */
    uint32_t frames, bad, last_good_ms;
    uint32_t asked, not_got;             /* of a console with AW_FRAME_MARK2: whole frames that took bytes down and whose receipt stood in the whole frame
                                          * right after; those that had not arrived: a wrong bit on the way down, which only the console sees (or no room there) */
    uint8_t told, was_told;              /* this frame took bytes down: 1 and its turn bit; the one before */
    uint32_t reports;                    /* the disc's own 16-byte reports taken (not command bytes) */
    uint8_t report[AW_FRAME_MAX];        /* the last one */
} aw_frame_t;

void aw_frame_init(aw_frame_t *f);
/* A frame opens: results that are due, the next chunk if the last was confirmed, the down header. Returns the
 * first byte to send. A frame left half-way before this one is counted bad. */
uint8_t aw_frame_open(aw_frame_t *f, aw_modem_t *m, uint32_t now_ms);
/* One byte came up. AW_FRAME_MORE: *next is the byte to send now. AW_FRAME_GOOD: the frame is complete and was
 * taken. AW_FRAME_BAD: broken (mark, header, length or check word); nothing of it was taken. After GOOD or BAD
 * the frame is closed: the driver puts its lines to rest. */
int aw_frame_byte(aw_frame_t *f, aw_modem_t *m, uint32_t now_ms, uint8_t up, uint8_t *next);
/* A new chunk down in every frame of a console with AW_FRAME_MARK2, one turn ahead of the last one's receipt, as that console does it up.
 * Its library needs no change: it takes a chunk whose turn is not that of the last one it took, so one whose forerunner was lost looks
 * like a repeat to it and is left. The receipt is read from the header (up[3] good), whatever becomes of the rest of the frame: a frame
 * that ends before that is one the console could not finish either. Then the lost one goes again, the same bytes, and the next after it. */
void aw_frame_ahead(aw_frame_t *f, int on);
/* The driver closed a frame that stood still (300 ms without an edge). */
void aw_frame_abandon(aw_frame_t *f);

uint16_t aw_frame_check(const uint8_t *p, int n);
uint8_t aw_frame_head(uint8_t kind, uint8_t ctl, uint8_t n);

#endif
