/* SPDX-License-Identifier: GPL-3.0-only. See aw_stand.h. */
#include "aw_stand.h"
#include <string.h>
#include "aw_side.h"

void aw_stand_init(aw_stand_t *s) { memset(s, 0, sizeof(*s)); }

static void say(aw_stand_t *s, const char *t)
{
    s->n = (uint8_t)strlen(t);
    memcpy(s->chunk, t, s->n);
    s->text_n = 0;
}

void aw_stand_call(aw_stand_t *s)
{
    s->mine = s->his = 0;           /* what the console library's variables hold at a program's start */
    s->dtr = 1;
    s->n = s->text_n = 0;
    s->st = AW_STAND_FRESH;
    s->calls++;
}

void aw_stand_hang(aw_stand_t *s)
{
    if (s->st != AW_STAND_NONE) {
        s->st = AW_STAND_HANG;
        s->dtr = 0;
        s->n = 0;
    }
}

int aw_stand_ready(const aw_stand_t *s) { return s->st == AW_STAND_UP && s->n == 0; }

void aw_stand_put(aw_stand_t *s, const uint8_t *d, unsigned n)
{
    if (aw_stand_ready(s) && n > 0 && n <= AW_FRAME_MAX) {
        memcpy(s->chunk, d, n);
        s->n = (uint8_t)n;
        s->up += n;
    }
}

/* A whole frame, both ways at once. Returns the adapter's head byte, or -1. in: its frame */
static int frame(aw_stand_t *s, aw_frame_t *f, aw_modem_t *m, uint32_t now_ms, uint8_t *in)
{
    uint8_t up[AW_FRAME_MAX + 6] = {0}, next = 0;
    int n = s->st == AW_STAND_FRESH ? 0 : s->n, len = n, r = AW_FRAME_MORE;
    uint16_t c;

    s->visits++;
    up[0] = 0xC3;
    up[1] = (uint8_t)(s->mine | s->his >> 1 | s->dtr | (s->st == AW_STAND_FRESH ? 2 : 0));
    up[2] = (uint8_t)n;
    up[3] = (uint8_t)~(up[1] ^ up[2]);
    memcpy(up + 4, s->chunk, (size_t)n);
    c = aw_frame_check(up, 4 + n);
    in[0] = aw_frame_open(f, m, now_ms);
    for (int i = 0; i < len + 6 && r == AW_FRAME_MORE; i++) {
        uint8_t b = up[i];

        if (i == len + 4) {
            b = (uint8_t)(c >> 8);
        } else if (i == len + 5) {
            b = (uint8_t)c;
        }
        r = aw_frame_byte(f, m, now_ms, b, &next);
        if (r == AW_FRAME_MORE) {
            in[i + 1] = next;
        }
        if (i == 1 && next > n && next <= AW_FRAME_MAX) {
            len = next;             /* both ways are as long as the longer one */
        }
    }
    if (r != AW_FRAME_GOOD) {
        s->bad++;
        return -1;
    }
    return in[1];
}

unsigned aw_stand_visit(aw_stand_t *s, aw_frame_t *f, aw_modem_t *m, uint32_t now_ms, uint8_t *down)
{
    uint8_t in[AW_FRAME_MAX + 6] = {0};
    unsigned n = 0;
    int ctl;

    if (s->st == AW_STAND_NONE || (ctl = frame(s, f, m, now_ms, in)) < 0) {
        return 0;
    }
    if (s->st == AW_STAND_FRESH) {
        if (ctl & 2) {
            say(s, "ATZ\r");
            s->st = AW_STAND_RESET;
        }
        return 0;
    }
    if (s->st == AW_STAND_HANG) {
        s->st = AW_STAND_NONE;
        return 0;
    }
    if (s->n && ((ctl << 1) & 0x80) == s->mine) {
        s->n = 0;                   /* it arrived */
        s->mine ^= 0x80;
    }
    if (in[2] && (ctl & 0x80) != s->his) {
        n = in[2];
        s->his ^= 0x80;
    }
    if (s->st == AW_STAND_UP) {
        memcpy(down, in + 4, n);
        s->down += n;
        if (!(ctl & 1)) {
            s->no_carriers++;       /* the adapter ended the call */
            aw_stand_hang(s);
        }
        return n;
    }
    for (unsigned i = 0; i < n && s->text_n < sizeof(s->text) - 1; i++) {
        s->text[s->text_n++] = (char)in[4 + i];
    }
    s->text[s->text_n] = 0;
    if (s->st == AW_STAND_RESET && strstr(s->text, "OK\r\n") != NULL) {
        say(s, "ATDT" AW_SIDE_DOOR "\r");
        s->st = AW_STAND_DIAL;
    } else if (s->st == AW_STAND_DIAL && strstr(s->text, "NO CARRIER") != NULL) {
        s->no_carriers++;
        aw_stand_hang(s);
    } else if (s->st == AW_STAND_DIAL) {
        const char *p = strstr(s->text, "CONNECT");

        if (p != NULL && strchr(p, '\n') != NULL) {
            s->st = AW_STAND_UP;
            s->connects++;
        }
    }
    return 0;
}
