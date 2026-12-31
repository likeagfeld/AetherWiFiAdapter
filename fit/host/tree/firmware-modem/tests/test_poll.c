/* SPDX-License-Identifier: GPL-3.0-only
 * The Saturn's own menu before any disc of ours: it reads the port every picture. None of that may count as the Saturn having
 * spoken (aw_shell_console_ms: the update's quiet time), whatever the levels do. Two million level changes, no whole frame. */
#include "../../saturnet/tests/at.h"
#include "aw_share.h"
#include "aw_shell.h"

static aw_link_t LK;
static aw_wire_t W;
static aw_frame_t F;
static aw_modem_t M;
static aw_share_t S;
static uint32_t us;
static int th = 1, tr = 1;

static void pins(int h, int r, uint32_t after)
{
    for (uint32_t i = 0; i < after; i += 100) { us += 100; (void)aw_share_idle(&S, us / 1000, us, th, tr); }
    if (h != th || r != tr) { th = h; tr = r; (void)aw_share_edge(&S, us / 1000, th, tr); }
}

int main(void)
{
    uint32_t rnd = 5;

    aw_modem_init(&M); aw_frame_init(&F); aw_frame_ahead(&F, 1); aw_wire_init(&W); aw_link_init(&LK, 1, 1, 1);
    aw_share_init(&S, &LK, &W, &F, &M);
    for (int k = 0; k < 20000; k++) {                       /* the pad's four halves, by TH and TR, then the picture's rest */
        pins(1, 1, 0); pins(0, 1, 4); pins(1, 0, 4); pins(0, 0, 4); pins(1, 1, 16000);
    }
    CHECK_EQ(F.frames, 0); CHECK_EQ(aw_shell_console_ms(&F, us / 1000), -1);
    for (int k = 0; k < 20000; k++) {                       /* the three-wire reading: TH down, TR up and down for each half byte */
        pins(0, 1, 4);
        for (int i = 0; i < 16; i++) pins(0, i & 1, 4);
        pins(1, 1, 16000);
    }
    CHECK_EQ(F.frames, 0); CHECK_EQ(aw_shell_console_ms(&F, us / 1000), -1);
    for (int k = 0; k < 1500000; k++) { rnd = rnd * 1103515245u + 12345u; pins((int)(rnd >> 16 & 1), (int)(rnd >> 17 & 1), (rnd >> 18 & 63) ? 4 : 3000); }
    CHECK_EQ(F.frames, 0); CHECK_EQ(aw_shell_console_ms(&F, us / 1000), -1); CHECK_EQ(M.lines, 0); CHECK_EQ(M.dials, 0);
    printf("test_poll: openings begun %lu, spoiled frames %lu, whole ones %lu\n", (unsigned long)W.starts, (unsigned long)F.bad, (unsigned long)F.frames);
    T_DONE("test_poll");
}
