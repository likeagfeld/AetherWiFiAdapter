/* SPDX-License-Identifier: GPL-3.0-only
 * A disc that says "8 bytes a frame at most" (ctl 08 in a frame of AW_FRAME_MARK2): what goes down is never longer from the next new chunk
 * on, one offered before is not cut, and when a game's program carries the call on, what its forerunner did not confirm comes once, in
 * order, cut anew. gcc -I. tests/test_small.c aw_frame.c */
#include <stdio.h>
#include <string.h>
#include "aw_frame.h"

static unsigned put, avail;
void aw_modem_tick(aw_modem_t *m, uint32_t t) { (void)m; (void)t; }
int aw_modem_carrier(const aw_modem_t *m) { (void)m; return 1; }
void aw_modem_fresh(aw_modem_t *m) { (void)m; }
void aw_modem_console_dropped(aw_modem_t *m) { (void)m; }
void aw_modem_rx(aw_modem_t *m, uint32_t t, uint8_t c) { (void)m; (void)t; (void)c; }
unsigned aw_modem_take(aw_modem_t *m, uint8_t *d, unsigned n)
{
    unsigned k = avail < n ? avail : n;

    (void)m;
    for (unsigned i = 0; i < k; i++) d[i] = (uint8_t)put++;
    avail -= k;
    return k;
}
static aw_frame_t f;
static aw_modem_t *m;
static uint8_t his;                             /* the console's: the turn of the last chunk it took */
static unsigned got, wrong;
static int bad;
#define OK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); bad++; } } while (0)

/* a frame of the console's, nothing to say itself; it stops the clock after `most` bytes. The length that was offered down. */
static int frame(uint8_t mark, uint8_t ctl, int most)
{
    uint8_t up[22] = { mark, (uint8_t)(ctl | 1 | his >> 1), 0 }, in[23], next;
    int L = 0, r = AW_FRAME_MORE, i;
    uint16_t c;

    up[3] = aw_frame_head(mark == AW_FRAME_MARK2, up[1], 0);
    c = aw_frame_check(up, 4);
    in[0] = aw_frame_open(&f, m, 0);
    for (i = 0; i < L + 6 && i < most; i++) {
        if (i >= 4) up[i] = (uint8_t)(i == L + 4 ? c >> 8 : i == L + 5 ? c : 0);
        r = aw_frame_byte(&f, m, 0, up[i], &next);
        in[i + 1] = next;
        if (i == 2) L = in[2];
    }
    if (r != AW_FRAME_GOOD) { OK(most < 22); return in[2]; }
    if (ctl & 4) { if (in[1] & 2) his = 0; return in[2]; }     /* its library takes no bytes before "just started" */
    if (in[2] && (in[1] & 0x80) != his) {
        for (i = 0; i < in[2]; i++) wrong += in[4 + i] != (uint8_t)(got + (unsigned)i);
        got += in[2];
        his ^= 0x80;
    }
    return in[2];
}
static void begin(int ahead)
{
    aw_frame_init(&f);
    aw_frame_ahead(&f, ahead);
    put = avail = got = wrong = 0;
    his = 0;
    frame(AW_FRAME_MARK2, 2, 22);
}

int main(void)
{
    for (int ahead = 0; ahead < 2; ahead++) {
        int n, k;

        begin(ahead);                           /* without the bit: 16 as ever */
        avail = 64;
        OK(frame(AW_FRAME_MARK2, 0, 22) == 16);
        for (k = 0; k < 6; k++) frame(AW_FRAME_MARK2, 0, 22);
        OK(got == 64 && !wrong);

        begin(ahead);                           /* with it: the frame that says it was fixed before; from then on 8 */
        frame(AW_FRAME_MARK2, 8, 22);
        avail = 100;
        for (k = 0; k < 30; k++) OK(frame(AW_FRAME_MARK2, 8, 22) <= 8);
        OK(got == 100 && !wrong);

        begin(ahead);                           /* one offered with 16 and lost comes again whole, the same bytes */
        avail = 40;
        OK(frame(AW_FRAME_MARK2, 8, 10) == 16);
        OK(frame(AW_FRAME_MARK2, 8, 22) == 16);
        frame(AW_FRAME_MARK2, 8, 22);           /* it took it and says so in this one */
        for (k = 0; k < 9; k++) OK(frame(AW_FRAME_MARK2, 8, 22) <= 8);
        OK(got == 40 && !wrong);

        begin(ahead);                           /* the old mark: the bit is nothing to it */
        frame(AW_FRAME_MARK2, 8, 22);
        for (k = 0; k < 2; k++) frame(AW_FRAME_MARK, 8, 22);
        avail = 16;
        OK(frame(AW_FRAME_MARK, 8, 22) == 16);

        for (int cut = 0; cut < 4; cut++) {     /* the room's program ends with bytes unconfirmed; the game's begins, its first frames are cut at line 24 */
            begin(ahead);
            avail = 45;
            frame(AW_FRAME_MARK2, 0, 10);       /* the room's: never whole */
            if (ahead) frame(AW_FRAME_MARK2, 0, 3);
            his = 0;
            for (k = 0; k < cut; k++) { n = frame(AW_FRAME_MARK2, 12, 14); OK(k == 0 || n <= 8); }
            for (k = 0; k < 3; k++) { n = frame(AW_FRAME_MARK2, 12, 22); OK((!k && !cut) || n <= 8); }
            for (k = 0; k < 15; k++) OK(frame(AW_FRAME_MARK2, 8, 22) <= 8);
            OK(got == 45 && !wrong);
        }
    }
    printf("test_small: %d failed\n", bad);
    return bad != 0;
}
