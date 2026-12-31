/* SPDX-License-Identifier: GPL-3.0-only
 * The two kinds of frame on one plug: a console that begins with C3 (a game patched for SATURNET) and one that begins with 3C (Aether's
 * discs), whose header check sees every one- and two-bit error. Each frame says for itself what it is; the adapter answers in kind.
 * gcc -std=c11 -Wall -Wextra -Werror tests/test_head.c aw_frame.c aw_modem.c aw_wire.c -o t && ./t       PC only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../aw_wire.h"

static int fails, checks;
#define OK(c) do { checks++; if (!(c)) { if (++fails < 20) printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* the console's side of it, written apart from aw_frame.c (part2-disc's p2link.h, p2_chk) */
static uint8_t chk(int kind, unsigned a, unsigned n)
{
    return kind ? (uint8_t)(a ^ (a << 1 | a >> 7) ^ n ^ n << 2 ^ 0xAF) : (uint8_t)~(a ^ n);
}
static const uint8_t mark[2] = {0xC3, 0x3C};
static aw_frame_t f;
static aw_modem_t m;
static uint8_t down[24];

/* sends up[0..] until the adapter closes the frame; the verdict; *at: the byte it fell at */
static int send(const uint8_t *up, int n, int *at)
{
    int v = AW_FRAME_MORE, i;

    down[0] = aw_frame_open(&f, &m, 1000);
    for (i = 0; i < n && v == AW_FRAME_MORE; i++) {
        v = aw_frame_byte(&f, &m, 1000, up[i], &down[i + 1]);
    }
    if (v == AW_FRAME_MORE) f.n = 0;
    *at = i;
    return v;
}
static int make(uint8_t *up, int kind, unsigned ctl, const uint8_t *d, int k, int other)
{
    int L = k > other ? k : other;
    uint16_t c;

    memset(up, 0, 24);
    up[0] = mark[kind];
    up[1] = (uint8_t)ctl;
    up[2] = (uint8_t)k;
    up[3] = chk(kind, ctl, (unsigned)k);
    if (k) memcpy(up + 4, d, (size_t)k);
    c = aw_frame_check(up, 4 + k);
    up[L + 4] = (uint8_t)(c >> 8);
    up[L + 5] = (uint8_t)c;
    return L + 6;
}
static int down_good(int kind)                  /* the console's own look at what came down */
{
    int k = down[2];
    return down[0] == 0x5A && k <= 16 && down[3] == chk(kind, down[1], (unsigned)k);
}
static int down_crc(int L) { return aw_frame_check(down, 4 + down[2]) == (uint16_t)(down[L + 4] << 8 | down[L + 5]); }

int main(void)
{
    uint8_t up[24], d[16];
    unsigned long missed[2] = {0, 0}, tried[2] = {0, 0};
    int at;

    for (int i = 0; i < 16; i++) d[i] = (uint8_t)(0x31 + i);

    /* 1. a whole good frame of each kind, every count both ways: taken, answered with its own check and a right check word */
    for (int kind = 0; kind < 2; kind++)
        for (int k = 0; k <= 16; k++)
            for (int o = 0; o <= 16; o++) {
                aw_modem_init(&m); aw_frame_init(&f);
                f.pend_n = (uint8_t)o; memcpy(f.pend, d, 16);
                OK(send(up, make(up, kind, 0x01, d, k, o), &at) == AW_FRAME_GOOD);
                OK(at == (k > o ? k : o) + 6 && down_good(kind) && !down_good(!kind) && down[2] == o && down_crc(at - 6));
                OK(!memcmp(down + 4, d, (size_t)o));
            }

    /* 2. the other kind's check, any other mark: refused, whatever the flags that can occur (console: 80 40 04 02 01) */
    for (int kind = 0; kind < 2; kind++)
        for (unsigned a = 0; a < 256; a++)
            for (int k = 0; k <= 16 && !(a & 0x38); k++) {
                aw_modem_init(&m); aw_frame_init(&f);
                make(up, kind, a, d, k, 0);
                up[3] = chk(!kind, a, (unsigned)k);
                OK(send(up, 22, &at) == AW_FRAME_BAD && at == 4);
            }
    aw_modem_init(&m); aw_frame_init(&f);
    for (unsigned a = 0; a < 256; a++) {
        make(up, 0, 0x01, d, 0, 0);
        up[0] = (uint8_t)a;
        if (a != 0xC3 && a != 0x3C) OK(send(up, 22, &at) == AW_FRAME_BAD && at == 1);
    }

    /* 3. one or two wrong bits in a header going up: the new kind refuses every one at the header. The old kind is counted only. */
    for (int kind = 0; kind < 2; kind++)
        for (unsigned a = 0; a < 256; a++)
            for (int k = 0; k <= 16; k++)
                for (int x = 0; x < 32; x++)
                    for (int y = x; y < 32; y++) {
                        make(up, kind, a, d, k, 0);
                        up[x >> 3] ^= (uint8_t)(1 << (x & 7));
                        if (y != x) up[y >> 3] ^= (uint8_t)(1 << (y & 7));
                        aw_frame_init(&f);
                        (void)aw_frame_open(&f, &m, 1000);
                        int v = AW_FRAME_MORE;
                        uint8_t nx;
                        for (int i = 0; i < 4 && v == AW_FRAME_MORE; i++) v = aw_frame_byte(&f, &m, 1000, up[i], &nx);
                        tried[kind]++;
                        missed[kind] += v != AW_FRAME_BAD;
                    }
    OK(missed[1] == 0);
    OK(missed[0] > 0);                          /* why there is a second kind */

    /* 4. the same for the header coming down, as the console looks at it */
    for (unsigned a = 0; a < 256; a++)
        for (unsigned k = 0; k <= 16; k++)
            for (int x = 0; x < 24; x++)
                for (int y = x; y < 24; y++) {
                    uint8_t h[3] = {(uint8_t)a, (uint8_t)k, chk(1, a, k)};
                    h[x >> 3] ^= (uint8_t)(1 << (x & 7));
                    if (y != x) h[y >> 3] ^= (uint8_t)(1 << (y & 7));
                    checks++;
                    if (h[1] <= 16 && h[2] == chk(1, h[0], h[1])) fails++;
                }

    /* 5. kinds change from one frame to the next, broken ones in between: nothing is lost, nothing comes twice, no kind sticks */
    srand(20261227);
    for (int s = 0; s < 300; s++) {
        uint8_t turn = 0x80, last = 0;
        unsigned sent = 0, had = 0, given = 0, came = 0;
        int k = 0, have = 0;

        aw_modem_init(&m); aw_frame_init(&f);
        for (const char *p = "ATE0D#101#\r"; *p; p++) aw_modem_rx(&m, 1000, (uint8_t)*p);
        aw_modem_net_up(&m);
        aw_modem_tick(&m, 1000);
        for (uint8_t c; aw_modem_take(&m, &c, 1) > 0;) {}       /* the CONNECT */
        OK(aw_modem_carrier(&m));
        f.fresh = 0;
        f.seq = 0;
        for (int i = 0; i < 400; i++) {
            int kind = rand() & 1, v, o, L, spoilt = rand() % 3 == 0;
            uint8_t b[16], g[16];

            if (!have) {
                k = rand() % 17;
                have = k > 0;
                if (have) turn ^= 0x80;
            }
            for (int j = 0; j < k; j++) b[j] = (uint8_t)(sent + (unsigned)j);
            while (given - came < 40 && aw_modem_net_room(&m)) { uint8_t c = (uint8_t)given++; aw_modem_net_put(&m, &c, 1); }
            o = aw_frame_open(&f, &m, 1000) == 0x5A ? f.down[2] : 0;
            L = make(up, kind, (unsigned)(turn | last >> 1 | 1), b, have ? k : 0, o);
            if (spoilt) up[rand() % L] ^= (uint8_t)(1 << rand() % 8);
            v = AW_FRAME_MORE;
            down[0] = f.down[0];
            for (int j = 0; j < 22 && v == AW_FRAME_MORE; j++) v = aw_frame_byte(&f, &m, 1000, up[j], &down[j + 1]);
            OK(spoilt || v == AW_FRAME_GOOD);           /* whatever the frame before it was; a wrong bit in the filler harms nothing */
            if (v != AW_FRAME_GOOD) { f.n = 0; continue; }
            OK(down_good(kind));
            if (down[2] && (down[1] & 0x80) != last) {
                last = down[1] & 0x80;
                for (int j = 0; j < down[2]; j++) OK(down[4 + j] == (uint8_t)came++);
            }
            if (have) { sent += (unsigned)k; have = 0; }
            for (unsigned n; (n = aw_modem_net_get(&m, g, 16)) > 0;) for (unsigned j = 0; j < n; j++) OK(g[j] == (uint8_t)had++);
            OK(had == sent);
        }
        OK(came > 200 && had > 200);
        if (fails > 20) break;
    }
    /* 6. the wait between data and acknowledge: SATURNET's games keep theirs; Aether's discs may have less, by a command of the console's */
    {
        static const char *const no[] = {"AT%W5\r", "AT%W\r", "AT%WX\r", "AT%W31\r", "ATE0\r", "ATZ\r"};
        char got[64];
        int n;

        aw_modem_init(&m); aw_frame_init(&f);
#define LINE(s) do { for (const char *p = (s); *p; p++) aw_modem_rx(&m, 1000, (uint8_t)*p); n = 0; for (uint8_t c; aw_modem_take(&m, &c, 1) > 0;) if (n < 63) got[n++] = (char)c; got[n] = 0; } while (0)
        OK(aw_wire_settle(&f, &m) == AW_WIRE_SETTLE_US);
        f.kind = 1;
        OK(aw_wire_settle(&f, &m) == AW_WIRE_SETTLE_US);
        LINE("ATE0\r");
        for (unsigned v = 0; v <= 4; v++) {
            char l[8] = "at%w0\r";
            l[4] = (char)('0' + v);
            LINE(l);
            OK(!strcmp(got, (char[]){'\r', '\n', 'W', (char)('0' + v), '\r', '\n', 0}));      /* a firmware without it says OK */
            f.kind = 1; OK(aw_wire_settle(&f, &m) == v);
            f.kind = 0; OK(aw_wire_settle(&f, &m) == AW_WIRE_SETTLE_US);
            for (unsigned k = 0; k < sizeof no / sizeof no[0]; k++) { LINE(no[k]); f.kind = 1; OK(aw_wire_settle(&f, &m) == v && strstr(got, "OK")); }
            aw_modem_fresh(&m); OK(aw_wire_settle(&f, &m) == v);
            LINE("ATE0\r");                     /* a fresh console's echo is on */
        }
    }

    /* 6b. a text the console's program leaves here (what the ladder found): told again, and given to the store once */
    {
        static const char *const no[] = {"AT%K=\r", "AT%K=12345678901234567\r", "AT%K\r"};
        char got[64];
        int n;

        aw_modem_init(&m);
        LINE("ATE0\r");
        LINE("AT%K?\r");
        OK(!strcmp(got, "\r\nK\r\n") && !m.kept_new);
        LINE("at%k=1192864\r");
        OK(!strcmp(got, "\r\nK1192864\r\n") && m.kept_new);
        m.kept_new = 0;
        LINE("AT%K?\r");
        OK(!strcmp(got, "\r\nK1192864\r\n") && !m.kept_new);
        for (unsigned k = 0; k < 3; k++) { LINE(no[k]); OK(!m.kept_new && !strcmp(m.kept, "1192864")); }
        LINE("AT%K=1D4\r");                  /* a D and a digit: no dial */
        OK(!strcmp(got, "\r\nK1D4\r\n") && !m.dialled && !m.calls);
        LINE("AT%K=1234567890ABCDEF\r");
        OK(!strcmp(got, "\r\nK1234567890ABCDEF\r\n") && m.kept_new);
        aw_modem_fresh(&m);
        OK(!strcmp(m.kept, "1234567890ABCDEF") && m.kept_new);
    }

    /* 7. the answer times: how many, the middle one, the worst; the middle within one step of the truth */
    {
        static aw_wire_ans_t a;
        unsigned mid;

        OK(aw_wire_ans_mid(&a) == 0);
        for (unsigned i = 0; i < 1001; i++) aw_wire_answered(&a, 1000 + i);
        mid = aw_wire_ans_mid(&a);
        OK(a.n == 1001 && a.worst == 2000 && mid + AW_WIRE_ANS_STEP >= 1500 && mid <= 1500 + AW_WIRE_ANS_STEP);
        aw_wire_answered(&a, 5000000);
        OK(a.n == 1002 && a.worst == 5000000);
        for (unsigned i = 0; i < 3000; i++) aw_wire_answered(&a, 5000000);
        OK(aw_wire_ans_mid(&a) >= (AW_WIRE_ANS_N - 1) * AW_WIRE_ANS_STEP);
    }
    printf("test_head: %d checks, %d failed; one or two wrong bits in a header up: old kind %lu of %lu missed, new kind %lu of %lu\n", checks, fails,
           missed[0], tried[0], missed[1], tried[1]);
    return fails ? 1 : 0;
}
