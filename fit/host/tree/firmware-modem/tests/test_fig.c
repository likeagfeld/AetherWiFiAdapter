/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdio.h>
#include <string.h>
#include "../aw_fig.h"
static int bad, n;
#define OK(c) do { n++; if (!(c)) { bad++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
int main(void)
{
    static aw_fig_t f; static char t[900], l[700];
    aw_fig_now_t x = { 0, 0, 2, 0, 1, { 6, 6 }, { -1, -1 }, 0 };
    uint32_t ms = 4294960000u;                                  /* the clock turns over inside the game */
    uint8_t e[AW_FIG_ECHO], ip[64];
    OK(f.game == 0 && aw_fig_usual(&f, 0) == -1 && aw_fig_quant(&f.peer, 500) == -1 && aw_fig_rate10(&f) == 0);
    aw_fig_new(&f);
    OK(f.game == 1 && f.start[0] == -1 && f.most[1] == -1);
    /* loading: a long pause there is no late turn, and its seconds are no play */
    for (; x.run < 59; x.run++, ms += 100) { aw_fig_step(&f, ms, &x); aw_fig_late(&f, 900000); }
    OK(!f.on && f.late[0] == 0 && aw_fig_usual(&f, 0) == -1 && f.start[0] == 6);
    /* 100 s at 43.5 runs a second: 40 s at 9, 50 s at 13 and 17, 10 s at 30 (the reserve's "15 or more" said nothing of these) */
    for (int i = 0; i <= 4350; i++) {
        double at = i / 43.5;
        x.run = 60 + i; x.n[0] = at < 40 ? 9 : at < 90 ? 13 : 30; x.n[1] = at < 90 ? 17 : 15; x.ask_ms[0] = i == 2000 ? 260 : 123; x.ask_ms[1] = 177;
        x.naks = i > 3000 ? 2 : 0; x.mode = i > 4000 ? 2 : 0;
        aw_fig_step(&f, ms + (uint32_t)(at * 1000), &x);
        aw_fig_late(&f, i == 1000 ? 50000 : i == 1100 ? 50001 : i == 1200 ? 189344 : i == 1300 ? 100001 : 1000);
    }
    OK(aw_fig_rate10(&f) == 435 && f.run == 4410);
    OK(f.start[0] == 6 && f.now[0] == 30 && f.most[0] == 30 && aw_fig_usual(&f, 0) == 13 && f.most[1] == 17 && aw_fig_usual(&f, 1) == 17);
    OK(f.ask[0] == 123 && f.ask_most[0] == 260 && f.ask_most[1] == 177 && f.naks == 2 && f.mode == 2 && f.modes == 5);
    OK(f.late[0] == 3 && f.late[1] == 2 && f.late_us == 189344 && f.late_run == 1260);
    { unsigned s = 0; for (int i = 0; i < AW_FIG_N; i++) s += f.n[0][i]; OK(s >= 98 && s <= 100); }
    x.n[0] = 200; for (int i = 0; i < 3; i++) aw_fig_step(&f, ms + 200000u + 1000u * (unsigned)i, &x);
    OK(f.n[0][AW_FIG_N - 1] >= 2 && f.most[0] == 200);
    x.n[0] = x.n[1] = -1; aw_fig_step(&f, ms + 210000u, &x);
    OK(f.now[1] == -1 && f.most[1] == 17);
    /* round trips: 990 of 9 ms, 10 of 240 */
    for (int i = 0; i < 1000; i++) aw_fig_ms(&f.router, i % 100 == 50 ? 240 : 9);
    OK(aw_fig_quant(&f.router, 500) == 10 && aw_fig_quant(&f.router, 950) == 10 && aw_fig_quant(&f.router, 995) == 240 && f.router.most == 240);
    aw_fig_ms(&f.peer, 0); OK(aw_fig_quant(&f.peer, 500) == 0);
    aw_fig_ms(&f.peer, 4000000000u); OK(f.peer.most == 65535 && f.peer.n[AW_FIG_BINS - 1] == 1);
    f.router.lost = 7;
    OK(aw_fig_text(&f, t, sizeof t) == strlen(t) && strstr(t, "\"router\":[1000,7,10,10,240,240]") && strstr(t, "\"late\":[3,2,189344,1260]") && strstr(t, "\"own\":[6,13,-1,200,123,260]"));
    OK(aw_fig_line(&f, l, sizeof l) == strlen(l) && strstr(l, "breaks, seat 1 of 2, host"));
    OK(aw_fig_text(&f, t, 100) == 0 && aw_fig_line(&f, l, 100) == 0);
    /* the next game: from nothing */
    aw_fig_new(&f);
    OK(f.game == 2 && !f.on && f.late[0] == 0 && f.router.most == 0 && f.router.lost == 0 && f.modes == 0 && aw_fig_usual(&f, 0) == -1);
    /* the echo: a right checksum, its own answer known, nobody else's */
    aw_fig_echo(e, 0xFFFE);
    { uint32_t s = 0; for (int i = 0; i < AW_FIG_ECHO; i += 2) s += (uint32_t)e[i] << 8 | e[i + 1]; while (s >> 16) s = (s & 65535u) + (s >> 16); OK(s == 65535u && e[0] == 8); }
    memset(ip, 0, sizeof ip); ip[0] = 0x45; ip[9] = 1; memcpy(ip + 20, e, sizeof e);
    OK(!aw_fig_echo_is(ip, 52, 0xFFFE));                        /* a request, as it left */
    ip[20] = 0;
    OK(aw_fig_echo_is(ip, 52, 0xFFFE) && !aw_fig_echo_is(ip, 52, 0xFFFD) && !aw_fig_echo_is(ip, 27, 0xFFFE) && !aw_fig_echo_is(ip, 0, 0xFFFE));
    ip[24] ^= 1; OK(!aw_fig_echo_is(ip, 52, 0xFFFE)); ip[24] ^= 1;
    ip[9] = 17; OK(!aw_fig_echo_is(ip, 52, 0xFFFE)); ip[9] = 1;
    ip[0] = 0x46; OK(!aw_fig_echo_is(ip, 52, 0xFFFE)); ip[0] = 0x65; OK(!aw_fig_echo_is(ip, 52, 0xFFFE)); ip[0] = 0x4F; OK(!aw_fig_echo_is(ip, 52, 0xFFFE));
    /* the longest texts there can be */
    memset(&f, 0xFF, sizeof f); f.late_run = f.run = -2147483647; for (int k = 0; k < 2; k++) f.start[k] = f.now[k] = f.most[k] = f.ask[k] = f.ask_most[k] = -32768;
    OK(aw_fig_text(&f, t, 558) > 0 && aw_fig_line(&f, l, 600) > 0);
    printf("test_fig: %d checks, %d failed; longest text %u, line %u, sizeof %u\n", n, bad, (unsigned)strlen(t), (unsigned)strlen(l), (unsigned)sizeof f);
    return bad != 0;
}
