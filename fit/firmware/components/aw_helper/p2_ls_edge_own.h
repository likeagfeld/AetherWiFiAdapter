/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: Per player, what a seat's own helper asks of its delay on top of the host's schedule:
 * Rudger's EdgeOwn (sbhelper.py h:6230-6312 at ebb1038cb). No socket, no clock, no malloc; times are the helper's
 * seconds. The arithmetic is the helper's own, operation for operation (tests/p2/oracle_eo.py puts the two side by
 * side call by call).
 *
 * The helper keeps every wait of the last EDGE_BACK_S (20 s) with its time: as many as the console waited, with no
 * bound. This keeps the last P2_EO_WAITS waits' times and the last P2_EO_LONG long waits (EDGE_PICTURE_S or more),
 * which give the same answers while the waits come in the order of their times (they do: the feed queues them as
 * they end): "3 waits since the lowering" needs the last 3; "0.05 s waited in long waits of the last 10 s" is
 * settled by the last 5 (each is 0.012 s or more); "the last long wait" is one time. */
#ifndef P2_LS_EDGE_OWN_H
#define P2_LS_EDGE_OWN_H

#include "p2_ls_pace.h"

#include <stdint.h>

#define P2_EO_PICTURE_S    0.012            /* EDGE_PICTURE_S, h:514 */
#define P2_EO_BACK_WAITS   3                /* EDGE_BACK_WAITS, h:515 */
#define P2_EO_BACK_S       20.0             /* EDGE_BACK_S, h:516 */
#define P2_EO_BACK_HOLD_S0 120.0            /* EDGE_BACK_HOLD_S, h:517 */
#define P2_EO_BACK_HOLD_S1 960.0
#define P2_EO_MORE         4                /* EDGE_MORE, h:518 */
#define P2_EO_MORE_WAITED_S 0.05            /* EDGE_MORE_WAITED_S, h:519 */
#define P2_EO_MORE_HOLD_S0 60.0             /* EDGE_MORE_HOLD_S, h:520 */
#define P2_EO_MORE_HOLD_S1 960.0
#define P2_EO_START_S      0.19             /* EDGE_START_S, h:511 */
#define P2_EO_MARGIN_S     (1 / 59.825)     /* EDGE_MARGIN_S, h:510 */
#define P2_EO_CAP          20               /* EDGE_V2's edge_cap, h:526 */
#define P2_EO_RATE_SNAP    0.08             /* LS_RATE_SNAP, h:400 */

#define P2_EO_WAITS        3                /* waits' times kept (EDGE_BACK_WAITS) */
#define P2_EO_LONG         8                /* long waits kept (5 settle the sum) */

typedef struct {
    double last;                            /* its path in its last game (s); has_last */
    p2_pace_t pace;
    double rate, up_t, low_t, back_until, back_s, more_s, more_t;
    double wait_t[P2_EO_WAITS];             /* the last waits' times, oldest first */
    double long_t[P2_EO_LONG], long_s[P2_EO_LONG];  /* the last long waits, oldest first */
    double last_long_t;                     /* the latest long wait the helper would still hold (has_long) */
    int32_t now_d, back_d, more;
    uint8_t nwaits, nlong, has_last, has_now, has_rate, has_low, has_back, has_long;
} p2_eo_t;

/* last: its path in its last game (s); 0 or less: none (h:6718 gives it within EDGE_PATH_KEEP_S). */
void p2_eo_init(p2_eo_t *o, double last);
/* h:6247: the game ran a step. */
void p2_eo_ran(p2_eo_t *o, double now);
/* h:6254: our console waited secs, ending at now (the feed's own time of it). */
void p2_eo_waited(p2_eo_t *o, double now, double secs);
/* h:6271: a raise's frames go out at once. */
int p2_eo_filling(const p2_eo_t *o, double now);
/* h:6284: the runs our seat's delay is at least. path: its budget (s; under 0: unknown); known: from a full window;
 * rate: the feed's runs a second; cap: its cap (0: none); sched: the schedule's delay for the next frame. */
int p2_eo_delay(p2_eo_t *o, double now, double path, int known, double rate, double cap, int sched);

#endif
