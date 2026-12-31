/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: Per player (the helper's --sync edge), the per-helper core: Rudger's EdgeSession
 * (sbhelper.py h:5667-6113 at ebb1038cb) and D_LS_EDGE's body (edge_pack / edge_unpack, h:5622-5664). No socket, no
 * clock, no malloc: the caller lends one block (p2_edge_size) and gives the time.
 *
 * Each helper decides its own seat's pad for frame f from its console's run sample(f) and sends it to every other
 * helper; a frame is released once every source's pad for it is in and it is under the lockstep host's horizon.
 * The host alone adds schedule entries (frame, seat, delay).
 *
 * Where this differs from the helper, by a fixed depth (each counted in limits[], never silent):
 *   P2_EDGE_SCHED   schedule entries held (the helper: all of a game's). An entry that landed before the oldest pad
 *                   kept, and that every helper in the game has, is folded into its source's state (or its port's):
 *                   no question is asked of an earlier frame. The count goes on.
 *   P2_EDGE_ROWS    frames of pads held, from `low` on (the helper: a dict without limit, in practice LS_KEEP 256
 *                   behind the slowest live helper to EDGE_FAR 600 past the horizon). A watching console may be
 *                   that many less P2_EDGE_AHEAD_MOST behind, not EDGE_WATCH_FAR.
 *   P2_EDGE_MINE    our console's last pads, by run (the helper: up to 240). A sample is at most the longest delay (60)
 *                   back, and a lowering not yet caught up with 58 more.
 *   by port         a frame's pads are held for its ports, not for every source. Of a source that plays no port at
 *                   that frame two bits are kept: its pad is in, and it is the sync word. No more is read of it
 *                   (release, h:6080), so where the helper sends such a pad on, idle or the sync word goes out here:
 *                   no helper plays it. Who holds a port at a frame is known once the frame is under the horizon
 *                   (a change lands at or past it): a pad further ahead waits in a pool of `nlate`, and one that
 *                   finds the pool full is not taken (counted; its sender repeats it).
 * A pad is `width` bytes, big-endian as on the wire. */
#ifndef P2_LS_EDGE_H
#define P2_LS_EDGE_H

#include <stddef.h>
#include <stdint.h>

#define P2_EDGE_AHEAD      60       /* EDGE_AHEAD, h:487 */
#define P2_EDGE_DELAY_MAX  60       /* EDGE_DELAY_MAX, h:498 */
#define P2_EDGE_DELAY_MIN  2        /* LS_DELAY_MIN, h:448 */
#define P2_EDGE_DROP       0xFF     /* h:499 */
#define P2_EDGE_PORT       0x80     /* h:500 */
#define P2_EDGE_NO_SRC     0xFF     /* h:501 */
#define P2_EDGE_NO_BUDGET  0xFFFF   /* h:502 */
#define P2_EDGE_BODY       1100     /* h:503 */
#define P2_EDGE_NEAR       30       /* h:504 */
#define P2_EDGE_WATCH_FAR  1200     /* h:505 */
#define P2_EDGE_FAR        600      /* h:506 */
#define P2_EDGE_CATCH_RUNS 60       /* h:492 */
#define P2_EDGE_KEEP       256      /* LS_KEEP, h:470 */
#define P2_EDGE_LOST_S     3.0      /* LS_LOST_S, h:370 */
#define P2_EDGE_RESEND_S   0.05     /* LS_RESEND_S, h:384 */
#define P2_EDGE_TRANSPORT  12       /* LS_TRANSPORT, h:323 */

#define P2_EDGE_SRC_MAX    32       /* helpers of one session (P2_LS_SRC_MAX) */
#define P2_EDGE_SEATS_MAX  12
#define P2_EDGE_W_MAX      12

#ifndef P2_EDGE_SCHED
#define P2_EDGE_SCHED      512
#endif
#ifndef P2_EDGE_ROWS
#define P2_EDGE_ROWS       448
#endif
#ifndef P2_EDGE_ROWS_MIN
#define P2_EDGE_ROWS_MIN   448      /* LS_KEEP 256 behind, EDGE_AHEAD 60 twice ahead */
#endif
#define P2_EDGE_AHEAD_MOST 128      /* no pad the game needs is further past the next frame to release: the horizon is 60
                                     * past the host's run, which is at most a delay (60) past ours */
#ifndef P2_EDGE_LATE
#define P2_EDGE_LATE       64
#endif
#ifndef P2_EDGE_MINE
#define P2_EDGE_MINE       128
#endif

enum { P2_EDGE_LIM_SCHED, P2_EDGE_LIM_ROWS, P2_EDGE_LIM_LATE, P2_EDGE_LIMS };

typedef struct { uint32_t frame; uint8_t seat, delay, cut, pad_; } p2_edge_ent_t;
typedef struct { int32_t frame, most, max_drop; uint8_t n, delay; } p2_edge_base_t;     /* tl_t of the folded entries; n: 0, 1, 2 or more */

typedef struct {
    uint8_t        s, n;            /* a seat's pads passed on by the host (EdgeVia): seat, count */
    uint32_t       first;
    const uint8_t *pads;            /* n x width; NULL: the seat's own held here, from `first` on */
} p2_edge_pass_t;

typedef struct {
    /* fixed at begin */
    uint8_t  seat, seats, nsrc, width, is_host, host_seat, base, nh;
    /* the block's parts */
    p2_edge_ent_t *sched;           /* P2_EDGE_SCHED: entry nfold and on */
    p2_edge_base_t *past;           /* nsrc: a source's timeline up to there */
    int8_t past_port[P2_EDGE_SEATS_MAX];    /* what a port plays by those */
    uint8_t  *pads;                 /* rows x seats x width: what each port plays */
    uint8_t  *has;                  /* 2 x nsrc x rows / 8: a source's pad is in; it is the sync word */
    int32_t  *late_f;               /* nlate: a pad at or past `known`: its frame, or none; its source; its pad */
    uint8_t  *late_s, *late_pad;
    uint8_t  *mine;                 /* P2_EDGE_MINE x width */
    int32_t  *mine_run;             /* P2_EDGE_MINE: the run each place holds, or none */
    uint16_t nlate, late_n;
    int32_t  known;                         /* the highest horizon there was: who holds a port under it is settled */
    int32_t  map_a, map_b;                  /* map: who holds the ports at every frame from a to b - 1 */
    int8_t   map[P2_EDGE_SEATS_MAX];
    int32_t  *peer_have;            /* nh x nsrc */
    /* state */
    uint16_t nsched, nfold;         /* the entries there were; of them folded */
    uint32_t imp_cut;               /* a watching source's first entry (0, DROP) was cut by a drop at frame 0 */
    int32_t  have[P2_EDGE_SRC_MAX];
    uint32_t peer_in;               /* helper seats heard (peer_have's keys) */
    uint8_t  peer_order[P2_EDGE_SRC_MAX], peer_n;   /* ... in the order first heard */
    uint32_t peer_nsched_in;
    uint16_t peer_nsched[P2_EDGE_SRC_MAX];
    uint32_t heard_in;
    double   heard[P2_EDGE_SRC_MAX];
    uint32_t budget_in;             /* budgets[s] is a number (else None) */
    double   budgets[P2_EDGE_SRC_MAX];
    int      budget_set;
    double   budget;                /* ours, s */
    double   t0;
    int32_t  own_next, last_run, floor_, decided;
    uint8_t  last_own[P2_EDGE_W_MAX];
    int      behind_set;
    int32_t  behind;
    int32_t  horizon;
    int      cap_set;
    int32_t  cap;
    int32_t  next_rel, low;
    int32_t  sent_upto;
    double   sent_t;
    uint16_t sent_sched;
    int32_t  sent_new;
    uint16_t rx_size[P2_EDGE_SRC_MAX];
    uint32_t apart_in;
    double   apart[P2_EDGE_SRC_MAX];
    uint32_t words;
    int      cut_set;
    double   cut_t;
    uint32_t limits[P2_EDGE_LIMS];
    uint16_t rows;                  /* frames of pads held (a multiple of 8) */
    uint16_t sched_max;             /* schedule entries held at most */
    uint8_t  ended;                 /* P2_EDGE_END_*: a depth was reached where going on would differ from the others */
} p2_edge_t;

/* A depth reached (p2_edge_ended). From then on this helper releases, sends and takes nothing: its console's game
 * ends with a line that says so, the others play on once the host hears no more of it. Never a desync, never a
 * console that waits for good. */
#define P2_EDGE_END_SCHED  1        /* a schedule entry more than sched_max */
#define P2_EDGE_END_FRAMES 2        /* a pad the game needs by now, `rows` or more past the oldest frame kept */
int p2_edge_ended(const p2_edge_t *e);
/* Schedule entries still free: a host leaves a delay as it is rather than use the last ones. */
int p2_edge_sched_left(const p2_edge_t *e);

/* The block a session needs. nh: the session's helpers (every source's), at least nsrc. */
/* rows: frames of pads held (0: P2_EDGE_ROWS; rounded up to 8, at least P2_EDGE_ROWS_MIN); nsched: schedule entries
 * (0: P2_EDGE_SCHED); nlate: pads past the horizon (0: P2_EDGE_LATE). */
size_t p2_edge_size(int seats, int nsrc, int width, int nh, int nlate, int rows, int nsched);
/* EdgeSession.__init__. nsrc 0: the seats only. */
void p2_edge_begin(p2_edge_t *e, void *mem, int seat, int seats, int delay, int host, int host_seat, int width,
                   double now, int nsrc, int nh, int nlate, int rows, int nsched);
int p2_edge_has(const p2_edge_t *e, int s, int32_t f);          /* source s's pad for frame f is held */
/* The own pads held: how many, the lowest and the highest run (a test's look). */
/* how many of the last 120 runs are held, the first and the last */
int p2_edge_mine(const p2_edge_t *e, int32_t *lo, int32_t *hi);
/* The pads held of source s: how many, and a sum over (frame, bytes) (a test's look). */
int p2_edge_held(p2_edge_t *e, int s, uint32_t *sum);

/* -- the schedule (h:5710-5866) */
int     p2_edge_delay_at(const p2_edge_t *e, int32_t f, int s);         /* P2_EDGE_DROP: an idle pad */
int     p2_edge_dropped(const p2_edge_t *e, int32_t f, int s);
int     p2_edge_sample(const p2_edge_t *e, int32_t f, int s, int64_t *run);     /* 0: dropped (None) */
void    p2_edge_ports_at(const p2_edge_t *e, int has_f, int32_t f, int8_t *out);        /* -1: an idle pad */
int32_t p2_edge_remap(p2_edge_t *e, const int8_t *ports, int n, const uint8_t *delays, uint32_t delays_in);  /* -1: None */
int32_t p2_edge_schedule(p2_edge_t *e, int32_t frame, int seat, int delay);
int32_t p2_edge_lower(p2_edge_t *e, int seat, int delay);
int     p2_edge_last_delay(const p2_edge_t *e, int seat);
int     p2_edge_start(p2_edge_t *e, int seat, int delay);
int32_t p2_edge_drop(p2_edge_t *e, int seat);
/* last_words: the last decided frame; *first and up to 255 pads from it (has[i] 0: no pad held for that frame) */
int32_t p2_edge_last_words(p2_edge_t *e, int32_t *first, uint8_t *pads, uint8_t *has, int *n);
int32_t p2_edge_leave(p2_edge_t *e, int seat, int32_t last, int32_t first, const uint8_t *pads, int n);  /* -1: None */
int32_t p2_edge_join(p2_edge_t *e, int seat, int delay, double now);
int     p2_edge_watching(const p2_edge_t *e, int s);
int     p2_edge_dropped_at(const p2_edge_t *e, int s, int32_t *frame);  /* 0: None */
int     p2_edge_cut_off(const p2_edge_t *e, double now);
int     p2_edge_gone(const p2_edge_t *e, int s);
int     p2_edge_not_run(const p2_edge_t *e, uint8_t *first, int *nfirst, uint8_t *seats);       /* returns the seats' count */
int     p2_edge_too_far(const p2_edge_t *e, int s);

/* -- our console (h:5869-5935) */
void p2_edge_own(p2_edge_t *e, int32_t run, const uint8_t *pad);
void p2_edge_hold(p2_edge_t *e, int32_t frame);

/* -- the internet leg (h:5961-6069). A body is at most P2_EDGE_BODY bytes; 0: nothing to send (None). */
int p2_edge_laggard(p2_edge_t *e, double now, int *to, uint8_t *out);   /* laggards(): one a call, until 0 */
int p2_edge_send(p2_edge_t *e, double now, uint8_t *out);
int p2_edge_send_via(p2_edge_t *e, double now, const p2_edge_pass_t *passed, int npassed, uint8_t *out);
/* receive(): 0 taken, -1 not a D_LS_EDGE of this session's shape (nothing changed). *tail: the bytes after it. */
int p2_edge_receive(p2_edge_t *e, const uint8_t *data, size_t n, double now, const uint8_t **tail, size_t *tail_n);
/* waiting(): the next frame to release; *n -1 at the horizon or stop frame, else the sources whose pad is not in */
int32_t p2_edge_waiting(const p2_edge_t *e, uint8_t *srcs, int *n);

/* -- our Saturn (h:6080): one frame a call, row = seats x width; -1: none is complete (and old pads are let go) */
int32_t p2_edge_release(p2_edge_t *e, uint8_t *row);

#endif
