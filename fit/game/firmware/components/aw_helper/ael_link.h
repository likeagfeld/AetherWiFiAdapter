/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the console <-> helper byte stream of an Aether Online call, lobby phase.
 * The frame layer of Rudger's helper (sbhelper.py: crc16, encode, class Decoder), in C99 for the adapter:
 *   A5 | LEN | TYPE | SEQ | BODY | CRC16 hi lo      LEN = TYPE..BODY (2..128); CRC-16/CCITT-FALSE over LEN..BODY;
 *   after the A5, the bytes A5, 7D and 2B are sent as 7D, byte ^ 0x20.
 * No allocation, no globals, no OS: the caller owns every buffer. Byte order is handled a byte at a time. */
#ifndef AEL_LINK_H
#define AEL_LINK_H

#include <stddef.h>
#include <stdint.h>

#define AEL_SYNC      0xA5
#define AEL_ESC       0x7D
#define AEL_PLUS      0x2B
#define AEL_MIN_LEN   2
#define AEL_MAX_LEN   128
#define AEL_MAX_BODY  (AEL_MAX_LEN - 2)
#define AEL_FRAME_MAX (1 + 2 * (1 + AEL_MAX_LEN + 2))     /* every byte after the A5 stuffed: 263 */

/* The helper's Decoder.stats, same names, same counting. */
typedef struct {
    uint32_t frames;    /* frames given out */
    uint32_t bad_crc;   /* complete, CRC wrong */
    uint32_t bad_len;   /* LEN outside 2..128 */
    uint32_t aborted;   /* a begun frame cut by an A5, a raw 2B or a bad escape */
    uint32_t garbage;   /* bytes outside any frame */
    uint32_t escapes;   /* "+++" outside a frame (the modem's escape: a hang-up follows) */
} ael_stats_t;

typedef struct {
    ael_stats_t stats;
    uint8_t     buf[AEL_MAX_LEN + 3];   /* LEN .. CRC, unstuffed */
    uint8_t     n;                      /* bytes in buf */
    uint8_t     in;                     /* inside a frame (an A5 was seen) */
    uint8_t     esc;                    /* the last byte was 7D */
    uint8_t     plus_run;               /* 2Bs in a row outside a frame; stops counting at 4 */
} ael_dec_t;

typedef struct {
    uint8_t        type, seq;
    uint8_t        len;                 /* of body, 0..126 */
    const uint8_t *body;                /* inside the decoder: good until the next ael_dec_feed() on it */
} ael_frame_t;

uint16_t ael_crc16(const uint8_t *p, size_t n, uint16_t crc);      /* start with 0xFFFF */

void ael_dec_init(ael_dec_t *d);

/* Takes bytes of the stream up to the end of the first frame they complete. Returns how many it took. *got is 1
 * and *f that frame when one was completed (then call again with the rest: what follows a GO may be another
 * layer's), else 0 and all n bytes were taken. */
size_t ael_dec_feed(ael_dec_t *d, const uint8_t *data, size_t n, ael_frame_t *f, int *got);

/* One frame, stuffed, into out. Returns its length (at most AEL_FRAME_MAX); 0 when the body is longer than
 * AEL_MAX_BODY (the helper's "body too long") or out is too small. */
size_t ael_enc_frame(uint8_t type, uint8_t seq, const uint8_t *body, size_t n, uint8_t *out, size_t cap);

#endif
