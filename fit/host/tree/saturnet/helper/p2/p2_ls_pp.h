/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: a Per player game's session: where the lockstep engine (p2_ls.c) meets the Per player
 * core (p2_ls_edge*), as the helper's Lockstep does with its `edge` (sbhelper.py at ebb1038cb: _begin h:6709,
 * from_saturn h:7185, _edge_measure h:7766, _edge_floor h:7833, _edge_tick h:7845, the checks h:7897-7939,
 * _edge_watch h:7975, _on_edge h:8018): a seat, a watcher, and the lockstep host.
 *
 * The engine reaches it through cfg.pp (an engine built without it has no Per player); all its state is in the
 * session's lent block. Differences from the helper, each by a fixed depth and counted in p2_ls_pp_stats_t:
 *   - what our console's store measures waits here until the tick's look: P2_PP_SAMPLES times (the helper: 256 a
 *     leg) and P2_PP_WAITS ended waits (64); past it the oldest goes;
 *   - the path's budget is asked on a grid of whole seconds, before that look's samples go in (p2_ls_edge_delay.h);
 *   - the host reads the way to a helper it passes pads to from the last 64 times the links hold, up to 60 s old
 *     (the helper: every one of 60 s; they come once a second);
 *   - the host leaves a delay as it is rather than use the schedule's last entries (sched_held);
 *   - a helper to helper time from before the game is placed by the second (the links keep no time with each). */
#ifndef P2_LS_PP_H
#define P2_LS_PP_H

#include "p2_ls.h"
#include "p2_ls_edge.h"
#include "p2_ls_edge_delay.h"
#include "p2_ls_edge_own.h"
#include "p2_ls_edge_seats.h"
#include "p2_ls_edge_via.h"

#define P2_PP_SAMPLES 64
#define P2_PP_WAITS 16
#define P2_PP_CHECKS 1          /* EDGE_CHECKS, h:479 */
#define P2_PP_TAIL_MAX (6 + 255)

typedef struct {
    uint32_t tx, tx_twice, rx, dropped, stalled, released, sample_over, wait_over, rtt, asks;
    uint32_t via_tx, changes, sched_held;       /* the host's: datagrams with passed pads, delays moved, or not for room */
} p2_ls_pp_stats_t;

/* The lockstep host's part of a Per player game, after the seat's in the block. */
struct p2_ls_pp_host {
    p2_es_t *es;
    p2_ev_t *ev;
    uint64_t way[P2_EDGE_SRC_MAX];              /* of the last 64 round trips to a helper, those had while runs moved */
    uint32_t way_in;                            /* ... ever one */
    uint32_t check_due;                         /* who is owed the next check we lack of its */
    uint32_t check_next[P2_EDGE_SRC_MAX];
    double far_t[P2_EDGE_SRC_MAX];              /* a watcher too far behind: when it was last told to go */
    uint8_t ran;                                /* every console's game has sent a run */
};

struct p2_ls_pp {
    p2_edge_t e;
    p2_eo_t own;                /* v2 */
    p2_ed_t *ed;
    double own_t;               /* when it was last asked */
    uint32_t ask_ms;            /* the next whole second of the budget's grid */
    uint8_t v2, has_ask;        /* v2: a Per player room's (EDGE_V2) */
    int16_t own_delay;          /* our seat's delay as last told, or -1 */
    struct { uint32_t ms, v; } sm[P2_PP_SAMPLES];       /* v: the kind in the top two bits, then microseconds */
    double wt[P2_PP_WAITS], ws[P2_PP_WAITS];            /* a wait that ended: when, how long */
    uint8_t sm_at, sm_n, w_at, w_n;
    uint8_t has_ack, check_off;                         /* a seat's checks to the host */
    uint32_t ack;
    int32_t check_run;
    double check_t;
    int32_t wait_f;             /* the frame release waits at, since when, when last told */
    double wait_t, wait_said;
    uint16_t rtt_at[P2_EDGE_SRC_MAX];                   /* what was taken of each source's round trips (cfg.pp_rtt) */
    uint8_t row[P2_EDGE_SEATS_MAX * P2_EDGE_W_MAX];
    p2_ls_pp_stats_t st;
    struct p2_ls_pp_host *h;    /* the host's, or NULL */
};

extern const p2_ls_pp_ops_t p2_ls_pp_ops;

#endif
