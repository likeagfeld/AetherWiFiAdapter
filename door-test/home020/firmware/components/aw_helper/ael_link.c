/* SPDX-License-Identifier: GPL-3.0-only */
/* See ael_link.h. The decoder follows sbhelper.py's Decoder.feed line for line (Rudger's helper is the reference;
 * its counters are compared with this one's in saturnet/tests/part2_link). */
#include "ael_link.h"

static int stuffed(uint8_t b) { return b == AEL_SYNC || b == AEL_ESC || b == AEL_PLUS; }

uint16_t ael_crc16(const uint8_t *p, size_t n, uint16_t crc)
{
    while (n--) {
        int i;
        crc = (uint16_t)(crc ^ (uint16_t)((uint16_t)*p++ << 8));
        for (i = 0; i < 8; i++)
            crc = (uint16_t)((crc & 0x8000u) ? ((uint16_t)(crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1));
    }
    return crc;
}

void ael_dec_init(ael_dec_t *d)
{
    d->stats.frames = d->stats.bad_crc = d->stats.bad_len = 0;
    d->stats.aborted = d->stats.garbage = d->stats.escapes = 0;
    d->n = d->in = d->esc = d->plus_run = 0;
}

static void end_frame(ael_dec_t *d)
{
    d->in = 0;
    d->esc = 0;
    d->n = 0;
}

size_t ael_dec_feed(ael_dec_t *d, const uint8_t *data, size_t n, ael_frame_t *f, int *got)
{
    size_t i;
    *got = 0;
    for (i = 0; i < n; i++) {
        uint8_t b = data[i];
        if (b == AEL_SYNC) {                    /* starts a frame anywhere; one with bytes in it is cut */
            if (d->in && d->n) d->stats.aborted++;
            end_frame(d);
            d->in = 1;
            d->plus_run = 0;
            continue;
        }
        if (!d->in) {
            d->stats.garbage++;
            if (b != AEL_PLUS) {
                d->plus_run = 0;
            } else {
                if (d->plus_run < 4) d->plus_run++;
                if (d->plus_run == 3) d->stats.escapes++;
            }
            continue;
        }
        if (b == AEL_PLUS) {                    /* never raw inside a frame, an empty one too */
            d->stats.aborted++;
            end_frame(d);
            d->plus_run = 1;
            continue;
        }
        if (d->esc) {
            d->esc = 0;
            b ^= 0x20;
            if (!stuffed(b)) {
                d->stats.aborted++;
                end_frame(d);
                continue;
            }
        } else if (b == AEL_ESC) {
            d->esc = 1;
            continue;
        }
        d->buf[d->n++] = b;
        if (d->n == 1 && (b < AEL_MIN_LEN || b > AEL_MAX_LEN)) {
            d->stats.bad_len++;
            end_frame(d);
            continue;
        }
        if (d->n == d->buf[0] + 3) {
            size_t   len = (size_t)d->buf[0] + 1;          /* LEN..BODY */
            uint16_t c = (uint16_t)(d->buf[len] << 8 | d->buf[len + 1]);
            end_frame(d);
            if (ael_crc16(d->buf, len, 0xFFFF) != c) {
                d->stats.bad_crc++;
                continue;
            }
            d->stats.frames++;
            f->type = d->buf[1];
            f->seq = d->buf[2];
            f->len = (uint8_t)(len - 3);
            f->body = d->buf + 3;
            *got = 1;
            return i + 1;
        }
    }
    return n;
}

static size_t put(uint8_t b, uint8_t *out, size_t cap, size_t o)
{
    if (stuffed(b)) {
        if (o < cap) out[o] = AEL_ESC;
        o++;
        b ^= 0x20;
    }
    if (o < cap) out[o] = b;
    return o + 1;
}

size_t ael_enc_frame(uint8_t type, uint8_t seq, const uint8_t *body, size_t n, uint8_t *out, size_t cap)
{
    uint8_t  head[3];
    uint16_t c;
    size_t   i, o = 1;
    if (n > AEL_MAX_BODY) return 0;
    head[0] = (uint8_t)(n + 2);
    head[1] = type;
    head[2] = seq;
    c = ael_crc16(body, n, ael_crc16(head, 3, 0xFFFF));
    if (cap) out[0] = AEL_SYNC;
    for (i = 0; i < 3; i++) o = put(head[i], out, cap, o);
    for (i = 0; i < n; i++) o = put(body[i], out, cap, o);
    o = put((uint8_t)(c >> 8), out, cap, o);
    o = put((uint8_t)c, out, cap, o);
    return o <= cap ? o : 0;
}
