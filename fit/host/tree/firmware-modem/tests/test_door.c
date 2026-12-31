/* SPDX-License-Identifier: GPL-3.0-only
 * aw_door.c: Rudger's pace for the adapter between a built-in helper and the modem. PC only. The ael_con.c it
 * is built with is the integrator's, read where it lies, unchanged. */
#include <stdio.h>
#include <string.h>
#include "../aw_door.h"

static int fails, checks;
#define OK(c) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static aw_modem_t M;
static aw_door_t D;
static uint64_t now = 1000000;
static unsigned char got[8192];
static unsigned got_n;
static uint8_t door_mode = AW_MODEM_AS_SATURNET;

static void console_takes(void)             /* the console's library: 16 bytes a visit */
{
    uint8_t o[16];
    unsigned n;

    aw_modem_tick(&M, (uint32_t)(now / 1000));
    n = aw_modem_take(&M, o, 16);
    memcpy(got + got_n, o, n);
    got_n += n;
}
static void dial(void)
{
    const char *l = "ATE0\rATS91=15S92=15DT7926\r";

    aw_modem_init(&M);
    M.mode = door_mode;
    aw_door_init(&D);
    got_n = 0;
    for (const char *p = l; *p; p++) aw_modem_rx(&M, (uint32_t)(now / 1000), (uint8_t)*p);
    for (int i = 0; i < 8; i++) console_takes();
    got_n = 0;
}

int main(void)
{
    uint8_t buf[600], o[64];

    for (unsigned i = 0; i < sizeof buf; i++) buf[i] = (uint8_t)(i * 7 + 1);

    /* 1. the call: the modem says CONNECT, nothing was on before */
    dial();
    OK(M.dialled && !strcmp(M.number, "7926"));
    OK(aw_door_send(&D, buf, 10, 0) == 0 && D.refused == 1);      /* nobody is on yet: not held */
    OK(aw_door_open(&D, &M, now) == 0 && D.up && D.conn == 1);
    for (int i = 0; i < 4; i++) console_takes();
    OK(got_n == 17 && !memcmp(got, "\r\nCONNECT 14400\r\n", 17) && aw_modem_carrier(&M));
    got_n = 0;

    /* 2. a menu reply of 260 bytes goes to the modem at once and reaches the console whole, in order */
    OK(aw_door_send(&D, buf, AEL_CON_MENU_BURST, 0) == 1);
    OK(aw_door_pump(&D, &M, now) == AEL_CON_MENU_BURST);
    for (int i = 0; i < 20; i++) console_takes();
    OK(got_n == AEL_CON_MENU_BURST && !memcmp(got, buf, AEL_CON_MENU_BURST));
    got_n = 0;

    /* 3. game bytes: never more than 16 in any 25 ms, all of them in order in the end */
    OK(aw_door_send(&D, buf, 200, 1) == 1);
    {
        unsigned win[400] = {0}, total = 0, worst = 0;

        for (int ms = 0; ms < 400; ms++) {
            unsigned k = (unsigned)aw_door_pump(&D, &M, now);

            win[ms] = k;
            total += k;
            now += 1000;
            console_takes();
        }
        for (int a = 0; a + 25 <= 400; a++) {
            unsigned s = 0;

            for (int i = a; i < a + 25; i++) s += win[i];
            if (s > worst) worst = s;
        }
        OK(total == 200 && worst <= AEL_CON_GAME_BYTES && worst > 0);
        OK(got_n == 200 && !memcmp(got, buf, 200));
    }
    got_n = 0;

    /* 4. more than the 512 held: the block is refused whole and counted; what was held is not lost */
    OK(aw_door_send(&D, buf, 500, 0) == 1);
    OK(aw_door_send(&D, buf, 100, 0) == 0 && D.refused == 2 && D.refused_bytes == 110);
    OK(aw_door_pump(&D, &M, now) == 500);

    /* 5. a full modem queue: nothing is pushed past its room and nothing is dropped; it goes on when there is room */
    for (int i = 0; i < 30; i++) { OK(aw_door_send(&D, buf, 500, 0) == 1); aw_door_pump(&D, &M, now); if (aw_modem_net_room(&M) < 500) break; }
    {
        unsigned held = AW_MODEM_QUEUE - aw_modem_net_room(&M);

        OK(aw_door_send(&D, buf, 500, 0) == 1);
        aw_door_pump(&D, &M, now);
        OK(aw_modem_net_room(&M) == 0 && D.con.len == 500 - (AW_MODEM_QUEUE - held));
        for (int i = 0; i < 400; i++) { console_takes(); aw_door_pump(&D, &M, now); }
        OK(D.con.len == 0 && aw_modem_net_room(&M) == AW_MODEM_QUEUE && D.to_console == got_n + AEL_CON_MENU_BURST + 200u); /* got_n was cleared after scenes 2 and 3 */
    }

    /* 6. the console's bytes go up; hanging up ends it and says who did */
    for (const char *p = "to the helper"; *p; p++) aw_modem_rx(&M, (uint32_t)(now / 1000), (uint8_t)*p);
    OK(aw_door_recv(&D, &M, now, o, sizeof o) == 13 && !memcmp(o, "to the helper", 13) && D.con.last_rx == now);
    for (const char *p = "+++"; *p; p++) aw_modem_rx(&M, (uint32_t)(now / 1000), (uint8_t)*p);
    now += 900000; console_takes();
    for (const char *p = "ATH\r"; *p; p++) aw_modem_rx(&M, (uint32_t)(now / 1000), (uint8_t)*p);
    OK(M.hang);
    OK((aw_door_close(&D, &M) & 0x80) && !D.up && M.link == AW_MODEM_CUT);
    OK(aw_door_send(&D, buf, 10, 0) == 0);

    /* 7. a second call replaces nothing that is on (the first was closed); a call opened over one that is on
     * says so */
    dial();
    OK(aw_door_open(&D, &M, now) == 0);
    OK(aw_door_open(&D, &M, now) == AEL_CON_REPLACED && D.conn == 2);

    /* 8. the other mode: CONNECT came at the dial already; opening adds no word, a menu reply follows */
    door_mode = AW_MODEM_AS_TUNNEL;
    dial();
    OK(aw_modem_carrier(&M) && M.dialled);
    OK(aw_door_open(&D, &M, now) == 0);
    OK(aw_door_send(&D, buf, 20, 0) == 1 && aw_door_pump(&D, &M, now) == 20);
    for (int i = 0; i < 4; i++) console_takes();
    OK(got_n == 20 && !memcmp(got, buf, 20) && !M.dialled);

    printf("test_door: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
