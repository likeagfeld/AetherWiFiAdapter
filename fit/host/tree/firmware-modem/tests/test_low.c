/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdio.h>
#include <string.h>
#include "../aw_low.h"
static int bad, n;
#define OK(c) do { n++; if (!(c)) { bad++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
int main(void)
{
    static aw_low_t l; static char t[2600];
    aw_low_init(&l);
    OK(aw_low_phase(&l, 0, 0, 0, 0) == AW_LOW_START && aw_low_phase(&l, 1, 0, 0, 0) == AW_LOW_ALONE && aw_low_phase(&l, 1, 1, 0, 0) == AW_LOW_LOBBY);
    OK(aw_low_phase(&l, 1, 1, 1, 0) == AW_LOW_READY && aw_low_phase(&l, 1, 1, 1, 1) == AW_LOW_GAME && aw_low_phase(&l, 1, 1, 1, 0) == AW_LOW_AFTER);
    OK(aw_low_phase(&l, 1, 1, 0, 0) == AW_LOW_LOBBY && aw_low_phase(&l, 1, 1, 1, 0) == AW_LOW_READY);
    aw_low_took(&l, AW_LOW_ALONE, 90000, 100, 5, "main");
    aw_low_took(&l, AW_LOW_ALONE, 95000, 7, 6, "main");
    OK(l.at[AW_LOW_ALONE].low == 90000 && l.at[AW_LOW_ALONE].ms == 5 && l.at[AW_LOW_ALONE].size == 100 && !strcmp(l.at[AW_LOW_ALONE].who, "main"));
    OK(l.last_n == 0);
    /* a burst of a millisecond in a game: samples a second apart would not see it */
    aw_low_took(&l, AW_LOW_GAME, 20000, 40, 1000, "aw_mdm");
    for (uint32_t k = 1; k <= 20; k++) aw_low_took(&l, AW_LOW_GAME, 20000 - 900 * k, 900, 1001, "a_long_name");
    aw_low_took(&l, AW_LOW_GAME, 19000, 50, 1002, "httpd");
    OK(l.at[AW_LOW_GAME].low == 2000 && l.at[AW_LOW_GAME].ms == 1001 && l.at[AW_LOW_GAME].size == 900 && !strcmp(l.at[AW_LOW_GAME].who, "a_long_"));
    OK(l.last_n == AW_LOW_LAST && l.last[0].size == 900 && l.last[AW_LOW_LAST - 1].size == 900 && l.game_low == 2000);
    aw_low_took(&l, AW_LOW_AFTER, 1500, 600, 1100, "httpd");
    OK(l.game_low == 1500 && l.last[AW_LOW_LAST - 1].size == 600 && !strcmp(l.last[AW_LOW_LAST - 1].who, "httpd") && l.last[AW_LOW_LAST - 2].size == 50 && l.last[AW_LOW_LAST - 3].size == 900);
    aw_low_refused(&l, AW_LOW_GAME, 3000, 800, 1600, 1200, "wifi");
    aw_low_refused(&l, AW_LOW_AFTER, 9000, 4000, 1000, 1300, "tiT");
    OK(l.fails == 2 && l.fail_size == 1600 && l.fail_ms == 1200 && l.fail_free == 3000 && l.fail_piece == 800 && l.fail_phase == AW_LOW_GAME && !strcmp(l.fail_who, "wifi"));
    OK(aw_low_text(&l, t, sizeof t) == strlen(t) && t[0] == '{' && t[strlen(t) - 1] == '}');
    OK(strstr(t, "\"game\":[2000,1001,900,\"a_long_\"]") && strstr(t, "\"start\":null") && strstr(t, "\"refused\":[2,1600,1200,3000,800,\"wifi\",4]"));
    OK(aw_low_text(&l, t, 40) == 0);
    for (int k = 0; k < 16; k++) aw_low_took(&l, AW_LOW_GAME, 0, 4294967295u, 4294967295u, "\"\\bad\n");      /* the longest there can be, and no name breaks the text */
    for (int p = 0; p < AW_LOW_PHASES; p++) aw_low_took(&l, p, 0, 4294967295u, 4294967295u, "WWWWWWWWW");
    l.fails = l.fail_size = l.fail_ms = l.fail_free = l.fail_piece = 4294967295u;
    OK(aw_low_text(&l, t, 1400) > 0 && !strchr(t, '\\') && !strchr(t, '\n'));
    printf("test_low: %d checks, %d failed; longest text %u, sizeof %u\n%s\n", n, bad, (unsigned)strlen(t), (unsigned)sizeof l, bad ? t : "");
    return bad != 0;
}
