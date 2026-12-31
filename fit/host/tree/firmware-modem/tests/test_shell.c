/* SPDX-License-Identifier: GPL-3.0-only
 * aw_shell.c with the real aw_side, aw_door, aw_call, aw_modem and Rudger's ael_con, a made-up internet, and
 * a stand-in for the helper's core that has exactly the two calls of p2_core.h: p2_core_leave and
 * p2_core_quiet. PC only. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../aw_shell.h"

static int fails, checks;
#define OK(c) do { checks++; if (!(c)) { fails++; if (fails < 40) printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* ---- the stand-in core: the same two signatures as saturnet/helper/p2/p2_core.h */
typedef struct p2_core { int made, leaving, out; uint64_t left_us; } p2_core_t;
void p2_core_leave(p2_core_t *c, uint64_t now_us);
int  p2_core_quiet(const p2_core_t *c);
static int leaves;
void p2_core_leave(p2_core_t *c, uint64_t now_us) { c->leaving = 1; c->left_us = now_us; leaves++; }
int  p2_core_quiet(const p2_core_t *c) { return c->leaving && c->out == 0; }

static uint32_t now;                /* ms */
static aw_modem_t M;
static aw_shell_t SH;
static p2_core_t CORE;
static int helper_live, call_live, tls, con_up, con_ups, con_downs, game_on, games, both;
static char con_got[256];
static aw_call_t CALL;
static int net_ok, stun_due, opponent, timeout_asks, timeout_saw_helper;
static uint8_t stun_q[20];
static char asked[512];

static struct p2_core *h_make(void *x) { (void)x; if (call_live) both++; memset(&CORE, 0, sizeof CORE); CORE.made = 1; helper_live = 1; return &CORE; }
static int h_tls(void *x) { (void)x; return tls; }
static void h_free(void *x) { (void)x; OK(helper_live && CORE.leaving && p2_core_quiet(&CORE) && !tls); helper_live = 0; }
static void h_console(void *x, int up, uint64_t us) { (void)x; (void)us; OK(helper_live); con_up = up; if (up) con_ups++; else con_downs++; }
static void h_bytes(void *x, uint64_t us, const uint8_t *d, size_t n) { (void)x; (void)us; if (strlen(con_got) + n < sizeof con_got) strncat(con_got, (const char *)d, n); }
static aw_call_t *c_make(void *x) { (void)x; if (helper_live) both++; call_live = 1; memset(&CALL, 0xA5, sizeof CALL); return &CALL; }
static void c_free(void *x, aw_call_t *c) { (void)x; OK(c == &CALL && call_live && aw_call_quiet(c)); call_live = 0; }
static void h_game(void *x, int on) { (void)x; game_on = on; if (on) games++; }

static uint32_t p_now(void *x) { (void)x; return now; }
static int p_online(void *x) { (void)x; return 1; }
static int p_stun(void *x, uint8_t ip[4]) { (void)x; ip[0] = 192; ip[1] = 0; ip[2] = 2; ip[3] = 1; return net_ok; }
static uint32_t p_rnd(void *x) { (void)x; return (uint32_t)rand(); }
static void p_open(void *x, uint16_t p) { (void)x; (void)p; }
static void p_close(void *x) { (void)x; }
static void p_send(void *x, const uint8_t ip[4], uint16_t p, const uint8_t *d, int n)
{
    (void)x; (void)ip;
    if (p == AW_CALL_STUN_PORT && n == 20) { memcpy(stun_q, d, 20); stun_due = 1; }
}
static int p_recv(void *x, uint8_t *b, int cap)
{
    static const uint8_t addr[12] = { 0, 0x20, 0, 8, 0, 1, 0x4E ^ 0x21, 0x21 ^ 0x12, 203 ^ 0x21, 0 ^ 0x12, 113 ^ 0xA4, 9 ^ 0x42 };

    (void)x;
    if (!stun_due || cap < 32) return 0;
    stun_due = 0;
    memcpy(b, stun_q, 20); b[0] = 1; b[1] = 1; b[2] = 0; b[3] = 12;
    memcpy(b + 20, addr, 12);
    return 32;
}
static int p_ask(void *x, const char *q, char *b, int cap)
{
    const char *a = strstr(q, "action=");

    (void)x;
    if (!net_ok || !a || cap < 64) return 0;
    a += 7;
    if (strlen(asked) + 12 < sizeof asked) { strncat(asked, a, strcspn(a, "&")); strcat(asked, ";"); }
    if (!strncmp(a, "timeout", 7)) { timeout_asks++; timeout_saw_helper = helper_live; }
    if (opponent && !strncmp(a, "match", 5)) strcpy(b, "{\"opponent ip_address\": [\"198051100007\", \"20002\"]}");
    else strcpy(b, "{}");
    return 200;
}
static int p_tcp(void *x, const uint8_t ip[4]) { (void)x; (void)ip; return 1; }
static const aw_call_port_t CPORT = { NULL, p_now, p_now, p_online, p_stun, p_rnd, p_open, p_close, p_send, p_recv, p_ask, p_tcp };
static const aw_shell_port_t PORT = { NULL, h_make, p2_core_leave, p2_core_quiet, h_tls, h_free, h_console, h_bytes, c_make, c_free, h_game, &CPORT };

static char seen[4096];
static int net_up = 1;               /* the WiFi is joined */
#ifndef HOLD
#define HOLD aw_shell_waits(&SH, net_up)      /* 0: as it was: the run must fail then */
#endif
static void turn(void)
{
    uint8_t o[64];
    unsigned n;

    now++;
    if (!(HOLD)) aw_shell_step(&SH, now, (uint64_t)now * 1000u);
    OK(!(helper_live && call_live));
    aw_modem_tick(&M, now);                         /* the console side's, as the frame layer does at every visit */
    n = aw_modem_take(&M, o, sizeof o);
    if (strlen(seen) + n < sizeof seen) strncat(seen, (const char *)o, n);
}
static int count(const char *w) { int k = 0; for (const char *p = seen; (p = strstr(p, w)) != NULL; p += strlen(w)) k++; return k; }
static void wait_ms(int ms) { while (ms-- > 0) turn(); }
static void type(const char *l) { for (; *l; l++) aw_modem_rx(&M, now, (uint8_t)*l); wait_ms(4); }
static void begin(int keep)
{
    now += 100000;
    aw_modem_init(&M);
    aw_shell_init(&SH, &M, &PORT, keep);
    helper_live = call_live = tls = con_up = con_ups = con_downs = game_on = games = 0;
    net_ok = stun_due = opponent = timeout_asks = 0; timeout_saw_helper = -1;
    asked[0] = seen[0] = con_got[0] = 0; leaves = 0;
}

int main(void)
{
    char js[600];
    int n;

    /* 1. the helper's number, the helper not kept: made at the dial, the door opens, bytes both ways */
    begin(0);
    wait_ms(50);
    OK(!helper_live && both == 0);
    type("ATE0\r"); seen[0] = 0;
    type("ATS91=15S92=15DT7926\r");
    wait_ms(50);
    OK(helper_live && SH.door_up && con_up == 1 && con_ups == 1 && strstr(seen, "CONNECT") != NULL);
    seen[0] = 0;
    OK(aw_shell_con_send(&SH, (const uint8_t *)"menu bytes", 10, 0) == 1);
    wait_ms(5);
    OK(strstr(seen, "menu bytes") != NULL);                       /* a menu's reply goes at once */
    for (const char *l = "from the disc"; *l; l++) aw_modem_rx(&M, now, (uint8_t)*l);
    wait_ms(5);
    OK(!strcmp(con_got, "from the disc"));
    /* the disc hangs up: the door closes, the core is asked to leave once with the time, and is freed only
     * when it is quiet AND no secure request is open */
    CORE.out = 1; tls = 1;
    type("+++"); wait_ms(1200); type("ATH\r");
    wait_ms(20);
    OK(!SH.door_up && con_up == 0 && con_downs == 1 && leaves == 1);
    OK(CORE.left_us >= (uint64_t)(now - 24) * 1000u && CORE.left_us <= (uint64_t)now * 1000u);    /* told the time, in microseconds */
    OK(helper_live && CORE.leaving);
    wait_ms(500); OK(helper_live);
    tls = 0; wait_ms(500); OK(helper_live);                       /* no secure request, but the core is not quiet */
    tls = 1; CORE.out = 0; wait_ms(500); OK(helper_live);         /* quiet, but a secure request is open */
    tls = 0; wait_ms(3);
    OK(!helper_live && leaves == 1);

    /* a dial before the WiFi is there (the restart into an update, a quick console after power-on): it stands, no helper is made
     * without an address; the WiFi comes: made, CONNECT */
    begin(0); net_up = 0;
    type("ATDT7926\r"); wait_ms(5000);
    OK(!helper_live && !SH.door_up && M.dialled && strstr(seen, "CONNECT") == NULL && strstr(seen, "NO CARRIER") == NULL);
    net_up = 1; wait_ms(50);
    OK(helper_live && SH.door_up && strstr(seen, "CONNECT") != NULL);
    /* it is back at 20 s: CONNECT, and nothing else */
    begin(0); net_up = 0;
    type("ATDT7926\r"); wait_ms(20000); OK(M.dialled && count("NO CARRIER") == 0);
    net_up = 1; wait_ms(50); OK(helper_live && SH.door_up && count("CONNECT") == 1);
    wait_ms(30000); OK(SH.door_up && count("CONNECT") == 1 && count("NO CARRIER") == 0);
    /* it never comes: NO CARRIER once, before the console gives up (30 s after its dial's first byte); nothing is made when it comes later */
    begin(0); net_up = 0;
    type("ATDT7926\r"); wait_ms(24500); OK(count("NO CARRIER") == 0);
    wait_ms(1500); OK(count("NO CARRIER") == 1);
    wait_ms(34000); OK(count("NO CARRIER") == 1); seen[0] = 0;
    net_up = 1; wait_ms(500); OK(!helper_live && !SH.door_up && seen[0] == 0);
    type("ATDT7926\r"); wait_ms(50); OK(helper_live && SH.door_up && strstr(seen, "CONNECT") != NULL);        /* the next dial is as ever */
    /* taken back by a typed byte while it stands; a new dial right after it, WiFi still away: that one stands */
    begin(0); net_up = 0;
    type("ATDT7926\r"); wait_ms(1000); type("\r"); OK(!M.dialled); wait_ms(50);
    type("ATDT7926\r"); wait_ms(1000); OK(M.dialled && !helper_live);
    net_up = 1; wait_ms(50); OK(helper_live && SH.door_up);
    /* the console gives the first dial up and dials again as its library does (at, ath0, the settings, the number): the old dial's word
     * is out before the new dial, which has its own 25 s and gets one answer: CONNECT when the WiFi comes, else NO CARRIER */
    for (int back = 0; back < 2; back++) {
        begin(0); net_up = 0;
        type("ATDT7926\r"); wait_ms(15000);
        type("at\r"); wait_ms(100); OK(count("NO CARRIER") == 1);
        type("ath0\r"); wait_ms(100); type("AT &D0&Q6&S1E0V1&C1W2s7=30\\N3X1\r"); wait_ms(100);
        seen[0] = 0; type("ATDT7926\r"); wait_ms(20000);
        OK(M.dialled && !helper_live && count("NO CARRIER") == 0 && count("CONNECT") == 0);
        if (back) net_up = 1;
        wait_ms(9000);
        OK(count("CONNECT") == back && count("NO CARRIER") == !back && helper_live == back);
    }
    /* it hangs up by its reset ("just started"): no word for the old dial, one for the new */
    begin(0); net_up = 0;
    type("ATDT7926\r"); wait_ms(10000); aw_modem_fresh(&M); seen[0] = 0; wait_ms(20000);
    OK(count("NO CARRIER") == 0 && count("CONNECT") == 0 && !helper_live);
    type("ATDT7926\r"); wait_ms(5000); net_up = 1; wait_ms(50);
    OK(count("CONNECT") == 1 && count("NO CARRIER") == 0 && helper_live);
    /* a classic game's number keeps the modem's own 40 s */
    begin(0); net_up = 0;
    type("ATDT#114#\r"); wait_ms(39900); OK(M.dialled && count("NO CARRIER") == 0);
    wait_ms(300); OK(count("NO CARRIER") == 1);
    net_up = 1;

    /* 2. a classic call to its game: the cable flag goes up with the game and down at its end */
    begin(0);
    net_ok = 1; opponent = 1;
    type("AT  &D0&Q6&S1E0&C1W2s7=90\\N3X3DT#114#\r");
    wait_ms(6000);
    OK(call_live && !helper_live && SH.call != NULL && SH.call->state == AW_CALL_GAME && game_on == 1 && games == 1);
    OK(strstr(seen, "CONNECT") != NULL && strstr(asked, "match;") != NULL);
    type("+++"); wait_ms(1200); type("ATH\r");
    wait_ms(50);
    OK(game_on == 0 && !call_live && SH.side.have == AW_SIDE_NONE);

    /* the page ends a classic game: the disc is told NO CARRIER once and the cable is free; without a game it does nothing, also later */
    begin(0);
    net_ok = 1; opponent = 1;
    OK(!aw_shell_end_game(&SH));
    type("AT  &D0&Q6&S1E0&C1W2s7=90\\N3X3DT#114#\r");
    wait_ms(6000);
    OK(game_on == 1 && call_live && strstr(seen, "NO CARRIER") == NULL && M.carrier);
    OK(aw_shell_end_game(&SH));
    wait_ms(1500);
    OK(game_on == 0 && !call_live && SH.side.have == AW_SIDE_NONE && !M.carrier && !aw_shell_end_game(&SH));
    { char *e = strstr(seen, "NO CARRIER"); OK(e != NULL && strstr(e + 1, "NO CARRIER") == NULL); }

    /* the helper's number dialled out of a classic game: the call ends at once, the flag is down before the
     * helper is made */
    begin(0);
    net_ok = 1; opponent = 1;
    type("AT  &D0&Q6&S1E0&C1W2s7=90\\N3X3DT#114#\r");
    wait_ms(6000);
    OK(game_on == 1 && call_live);
    type("+++"); wait_ms(1200); type("ATDT7926\r"); wait_ms(100);
    OK(game_on == 0 && !call_live && helper_live && SH.door_up);
    /* a waiting classic call whose dial the console ends with a typed byte: SATURNET's rule is kept, the search
     * goes on (red.h:157: the game dials again once; only the other kind of number ends it), and the same
     * number dialled again is the same call: no second "wait" */
    begin(0);
    net_ok = 1;
    type("AT  &D0&Q6&S1E0&C1W2s7=90\\N3X3DT#014#\r");
    wait_ms(4500);
    OK(call_live && timeout_asks == 0);
    type("at\r");
    wait_ms(5000);
    OK(call_live && timeout_asks == 0 && SH.taken_back == 0);
    type("AT  &D0&Q6&S1E0&C1W2s7=90\\N3X3DT#014#\r");
    wait_ms(5000);
    OK(call_live && timeout_asks == 0 && strstr(strstr(asked, "wait;") + 1, "wait;") == NULL && SH.side.made[AW_SIDE_CALL] == 1);
    /* a classic dial that waits for the leaving helper and is taken back meanwhile: no call is made for it */
    begin(0);
    type("ATE0\r"); type("ATDT7926\r"); wait_ms(20);
    OK(SH.door_up);
    CORE.out = 1;
    type("+++"); wait_ms(1200); type("ATDT#014#\r"); wait_ms(50);
    OK(helper_live && CORE.leaving && !call_live && SH.side.dial);
    type("at\r"); wait_ms(20);
    OK(SH.taken_back == 1 && !SH.side.dial);
    CORE.out = 0; wait_ms(50);
    OK(!helper_live && !call_live && SH.side.made[AW_SIDE_CALL] == 0);

    /* 3. the gap, through the shell: a waiting classic call, then the helper's number. The matchmaker is told
     * first, the helper is made after it, the door's dial connects, and the call's end is not taken for the
     * console's hang-up. */
    begin(0);
    net_ok = 1;
    type("AT  &D0&Q6&S1E0&C1W2s7=90\\N3X3DT#014#\r");
    wait_ms(4500);
    OK(call_live && strstr(asked, "wait;") != NULL && timeout_asks == 0 && game_on == 0);
    type("at\r"); seen[0] = 0;
    type("ATS91=15S92=15DT7926\r");
    OK(call_live && !helper_live);
    wait_ms(5000);
    OK(timeout_asks == 1 && timeout_saw_helper == 0);
    OK(!call_live && helper_live && SH.door_up && con_up == 1 && SH.side.call_overrun == 0);
    OK(strstr(seen, "CONNECT") != NULL && strstr(seen, "NO CARRIER") == NULL);
    /* a classic dial while the door is up: the door closes, the helper leaves, then the call is made */
    type("+++"); wait_ms(1200); seen[0] = 0;
    type("ATDT#014#\r");
    wait_ms(3000);
    OK(!SH.door_up && con_up == 0 && !helper_live && call_live && both == 0);

    /* 4. the helper kept (an Aether menu's adapter): alive before any dial, the door opens at once, and after
     * the hang-up it is still there */
    begin(1);
    wait_ms(10);
    OK(helper_live);
    type("ATDT7926\r"); wait_ms(10);
    OK(SH.door_up && con_ups == 1 && leaves == 0);
    type("+++"); wait_ms(1200); type("ATH\r"); wait_ms(50);
    OK(!SH.door_up && helper_live && leaves == 0 && con_downs == 1);

    /* 5. the status page's part: sizes, marks, lost; the reset */
    begin(1);
    wait_ms(10);
    type("ATDT7926\r"); wait_ms(10);
    for (int i = 0; i < 40; i++) aw_shell_con_send(&SH, (const uint8_t *)"0123456789abcdef", 16, 0);
    for (const char *l = "0123456789"; *l; l++) aw_modem_rx(&M, now, (uint8_t)*l);
    n = aw_shell_status(&SH, NULL, NULL, js, sizeof js);
    OK(n > 0 && n == (int)strlen(js) && js[0] == '"' && js[n - 1] == '}');
    {
        char want[64];
        snprintf(want, sizeof want, "\"q_down\":%d,\"q_up\":%d", AW_MODEM_QUEUE_DOWN, AW_MODEM_QUEUE_UP);
        OK(strstr(js, want) != NULL);
        snprintf(want, sizeof want, "\"up_high\":%u", (unsigned)M.to_net.high);
        OK(strstr(js, want) != NULL && M.to_net.high == 10);
        OK(strstr(js, "\"down_lost\":0") != NULL && strstr(js, "\"up_lost\":0") != NULL && strstr(js, "\"slot\":1") != NULL);
    }
    wait_ms(50);
    aw_shell_marks_reset(&SH);
    n = aw_shell_status(&SH, NULL, NULL, js, sizeof js);
    OK(n > 0 && strstr(js, "\"down_high\":0") != NULL && strstr(js, "\"up_high\":0") != NULL);
    OK(aw_shell_status(&SH, NULL, NULL, js, 40) == 0);
    {
        aw_wire_t w; aw_frame_t f;
        aw_wire_init(&w); aw_frame_init(&f); w.starts = 7; w.empty = 2; w.marks = 1; f.frames = 4; f.bad = 3; f.not_got = 5; f.asked = 9;
        n = aw_shell_status(&SH, &w, &f, js, sizeof js);
        OK(n > 0 && strstr(js, "\"opens\":7,\"empty\":2,\"wrong_mark\":1,\"frames\":4,\"bad\":3,\"not_got\":[5,9]}") != NULL);
    }
    {   /* the settings page's "Saturn": how long ago the last good frame was */
        aw_frame_t f;
        aw_frame_init(&f);
        OK(aw_shell_console_ms(&f, 5000) == -1);
        f.frames = 1; f.last_good_ms = 4000;
        OK(aw_shell_console_ms(&f, 5000) == 1000 && aw_shell_console_ms(&f, 4000) == 0);
        f.last_good_ms = 0xFFFFFF00u;
        OK(aw_shell_console_ms(&f, 0x100u) == 0x200);           /* the clock turned over */
        OK(aw_shell_console_ms(&f, 0x90000000u) == 0x7FFFFFFF); /* never below 0 by its length */
    }
    OK(both == 0);
    printf("test_shell: %d checks, %d failed; sizeof(aw_shell_t) %u\n", checks, fails, (unsigned)sizeof(aw_shell_t));
    return fails ? 1 : 0;
}
