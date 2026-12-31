/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: our console's side of a lockstep game (the helper's LsFeed, h:4647): its up packets
 * in, the bundles out at its own pace (its queue, the FIFO window, the budget an A5 hook earns), and what its
 * packets measure of the line (round trip, loop, the delay it asks for, its step rate).
 * No allocation: the caller gives the memory p2_ls_feed_size() asks for. Times are seconds as a double, given in. */
#ifndef P2_LS_FEED_H
#define P2_LS_FEED_H
#include "p2_ls_wire.h"

#define P2_LS_FEED_ROWS 512     /* bundles a feed holds unless the caller gives another count: frames from
                                   sent - 256 on (h:4967). The helper holds every frame past that without limit; here
                                   a frame that many past the lowest one kept is not taken (it comes again: the host
                                   re-sends from `have`), and `full` counts it. */
#define P2_LS_LOOP_RUNS 600     /* h:439 */
#define P2_LS_CHECKS_KEEP 64    /* h:472 */
#define P2_LS_HELD_MAX 304      /* the runs of the last 5 s at 60 a second, and a few */
#define P2_LS_PAD_TIMES 64      /* our console's newest pads whose arrival is kept. A bundle's loop is timed on the pad it
                                   plays, and that pad is never more than the delay (at most 30) behind the newest
                                   one in; the helper keeps 256 (LS_KEEP, h:4942) */
#define P2_LS_SENT_RING 64      /* send times kept per frame: the queue's 32 and the frames before a go-back */
#define P2_LS_WIN_MAX 32        /* sends inside one FIFO window */
#define P2_LS_NO_T (-1.0)       /* "no time" */
#define P2_LS_NONE INT32_MIN    /* "no run / frame" */

typedef struct {
    int32_t run;
    uint8_t v;
} p2_ls_check_t;

/* What the host adapts the delay to (h:5034). */
typedef struct {
    int queue, need, waits;     /* waits < 0: not known (an older seat's report) */
    double ask;                 /* < 0: none */
    int32_t wait_run;
    int held;                   /* < 0: unknown */
    int32_t held_from;
} p2_ls_link_t;

/* A game's waits as its console says them: from its first packet with the wait bit to its first without. The caller's
 * (f->wlog, cfg.waits; NULL: nothing is counted), so they stay to be read after the game. A packet costs a compare, a
 * wait that ended a few stores. Those of the first runs (loading, the first bundle) are told apart.
 * How many is exact. How long is as the bytes came: the packets cross the adapter's plug at its visits, so a wait of
 * nearly nothing can look up to a field long. `lost` is what the player sees: the console is
 * whole fields behind 8 runs after it. */
#define P2_LS_WAITS_KEEP 32
#define P2_LS_WAITS_EARLY 60
#define P2_LS_WAITS_CLEAN 8
#define P2_LS_WAITS_HELD 16
#define P2_LS_FIELDS 59.94       /* a second */
typedef struct { int32_t run; double t; } p2_ls_run_t;
typedef struct {
    uint32_t game;              /* how many games were counted here, this one with it */
    uint32_t waits, over[3];    /* all; longer than 2, 8 and 16.7 ms */
    uint32_t most_us, sum_us;
    uint32_t lost;              /* pictures */
    uint32_t early, early_us;   /* before run P2_LS_WAITS_EARLY: how many, the longest */
    struct { int32_t run; uint32_t us; } last[P2_LS_WAITS_KEEP];        /* the run its packet named */
    uint8_t last_at, last_n;    /* the oldest one's place, how many are held */
    uint8_t on;                 /* it waits now */
    uint8_t since;              /* it waited since its last new run */
    uint8_t open;               /* lost pictures are not yet judged since run `base` */
    int32_t run;
    int32_t clean;              /* the first run after the waits, and when it came */
    double clean_t;
    p2_ls_run_t last4[4], base[4];      /* the last four runs but the newest; those before the waits */
    double t;                   /* since when */
    /* our own pads (a Per player game): the pauses of 40 and of 90 ms or more between two from the console, the longest; how often pads were held
     * back because two datagrams waited in the radio, the longest, together; pads that left with a newer one */
    uint32_t own_over[2], own_most_us, shut_n, shut_most_us, shut_sum_us, joined;
    double own_t, shut_t;
    uint32_t held[P2_LS_WAITS_HELD];    /* the reserve: at how many runs so many bundles lay there, the run's own with them */
} p2_ls_waits_t;
/* The reserve that `pct` of 100 runs did not have more than: 0 the lowest, 50 the usual one. For the log and the page. */
int p2_ls_waits_held(const p2_ls_waits_t *w, int pct);
void p2_ls_waits_new(p2_ls_waits_t *w);         /* another game begins */

typedef struct {
    /* as given */
    uint8_t seat, seats, width, row;
    int32_t delay;
    uint32_t cap;               /* rows in all: cap0 of `rows` and cap1 of the piece lent */
    uint32_t cap0, cap1;
    uint8_t *rows1, *has1, *seen1;      /* the piece lent (p2_ls_feed_more): frames low + cap0 and on, by frame % cap1 */
    p2_ls_upp_t parser;
    p2_ls_stuck_t stuck;
    int burst, burst_max;
    /* to the console */
    uint8_t tail[P2_LS_PKT_MAX + 1];
    uint16_t tail_n;
    int16_t cut_n;                      /* ... the bundles in it: cut_n from cut on */
    int32_t cut;
    double win_t[P2_LS_WIN_MAX];        /* the sends inside the FIFO window: when, and how many bytes */
    uint16_t win_len[P2_LS_WIN_MAX];
    uint8_t win_head, win_n;
    int win_bytes;
    uint8_t stalled, loading;
    double step_t;
    int since_step;
    int32_t run;
    uint8_t pad[P2_LS_W_MAX];
    uint8_t *rows, *has, *lead_seen;    /* cap rows, and a bit per row twice */
    int32_t low, have, sent;
    int credit;
    /* by frame % P2_LS_SENT_RING: when a frame was sent (kept apart, each type together: no padding) and ready */
    double sent_t[P2_LS_SENT_RING], ready_t[P2_LS_SENT_RING];
    int32_t sent_fr[P2_LS_SENT_RING], ready_fr[P2_LS_SENT_RING];
    uint8_t sent_has_t[P2_LS_SENT_RING], sent_again[P2_LS_SENT_RING];
    double *pad_t;              /* P2_LS_PAD_TIMES */
    int32_t pad_lo, pad_hi;     /* the pad frames pad_t holds (lo > hi: none) */
    uint32_t lead_sum, lead_n, unsent, up_bytes, down_bytes, packets, naks, gaps, resent, full;
    uint8_t aux_has[3], aux_raw[3];
    uint32_t aux[3];            /* stalls, drops, rx_bad (h:504) */
    p2_ls_check_t checks[P2_LS_CHECKS_KEEP];
    uint8_t checks_n;
    uint8_t parts, read2, probe;
    p2_ls_sha1_t digest;
    uint8_t digest_due;         /* a digest is ready to take */
    int32_t digest_frames;
    uint8_t digest_hex[8];
    double last_rx;
    uint32_t down_rx;
    uint8_t keepalive;
    double max_quiet;
    int32_t p1_start;           /* P2_LS_NONE: P1 has not pressed START */
    uint8_t v2, queue;
    double probe_t;
    int32_t waiting;
    double rtt, rtt_t;          /* rtt < 0: none */
    uint8_t spike_on;
    double spike0, spike1;
    double *loops;              /* P2_LS_LOOP_RUNS */
    uint16_t loops_head, loops_n;
    double loop;                /* < 0: none */
    int32_t lead_f;
    double gap_t;
    int need, waits;
    int32_t wait_run;
    uint8_t v3, every, can_reset, leaving, leave_down, leave_hook, leave_back, leave_again;
    double leave_t, lead_t;
    uint8_t fast, slow_line;
    int slow_n, fast_n;
    double load_end, load_t, rate_t;
    int rate_tries;
    int32_t *held_run;          /* P2_LS_HELD_MAX: a run, and the fewest bundles held at a step up to it */
    uint8_t *held_n;
    uint16_t held_head, held_count;
    int32_t held_from;
    double fps_mark_t;
    int32_t fps_mark_r;
    double fps, measured;
    double rate_seen;           /* < 0: none */
    uint8_t rate_slow, use_said, rated;
    double said;                /* 0: not said */
    int over;
    double run_t, ask;
    uint32_t nak_bad;
    uint8_t turns, has_turn, turn_v;
    int32_t turn_run;
    int32_t ended;
    int32_t *exact_run;         /* P2_LS_KEEP: the pads its hook played alone, by run */
    uint8_t *exact_pad;
    uint8_t has_maybe;
    int32_t maybe_run;
    uint8_t maybe_pad[P2_LS_W_MAX];
    uint8_t hook_left, has_loc, loc_seat, has_loc_sent;
    int32_t loc_x, loc_lim, loc_sent;
    double loc_t;
    /* the seat our console plays now, told to a hook that takes it (P2_LS_CAP_PLACE, h:4836): the session keeps
     * place (P2_LS_PLACE_NONE: it watches) */
    uint8_t places, place;
    int16_t place_sent;         /* < 0: none yet */
    uint8_t left, left_sent;    /* a bit per seat whose player left: a watcher's L and R pass them (LS_VIEW) */
    double place_t;
    double wait_t;              /* since when it waits for `waiting` (h:4780) */
    /* A Per player game: each time measured as it is measured (P2_LS_SAMPLE_*; when: this call's time; secs), for the
     * seat's path budget and its own word on its delay. NULL (as _init leaves it): nobody asks. */
    void (*sample)(void *ctx, int kind, double when, double secs);
    void *sample_ctx;
    p2_ls_waits_t *wlog;
} p2_ls_feed_t;
/* a wait's modem round trip (h:5178); a step's LEAD bound on it (h:5026); a bundle's wait for the FIFO window
 * (h:5329); a wait that ended, as long as our console waited (h:5172) */
enum { P2_LS_SAMPLE_MODEM, P2_LS_SAMPLE_LEAD, P2_LS_SAMPLE_FIFO, P2_LS_SAMPLE_WAITED };
#define P2_LS_HAS_PLACE 1
#define P2_LS_PLACE_NONE 0xFF

/* A pad this data made known, for the frame it is played in. */
typedef void (*p2_ls_pad_fn)(void *ctx, int32_t frame, const uint8_t *pad);

size_t p2_ls_feed_size(int seats, int width, uint32_t rows);
/* mem: p2_ls_feed_size() bytes, aligned for a double. rows 0: P2_LS_FEED_ROWS. */
void p2_ls_feed_init(p2_ls_feed_t *f, void *mem, int seat, int seats, int32_t delay, int width, uint32_t rows,
                     double now);
/* The same for a console that is never told a local stretch (a host whose game has none): the pads it played
 * alone are not held (exact_run and exact_pad are NULL; p2_ls_feed_local with a stretch then does nothing). */
size_t p2_ls_feed_size_plain(int seats, int width, uint32_t rows);
void p2_ls_feed_init_plain(p2_ls_feed_t *f, void *mem, int seat, int seats, int32_t delay, int width, uint32_t rows,
                           double now);
/* The forms by what is held. P2_LS_FEED_LOCAL: the pads its console played alone (p2_ls_feed_size is this alone;
 * _plain is 0). P2_LS_FEED_NO_LOOPS: a Per player game's store, whose frames come from the Per player core with no
 * pad frame and no lead (h:7872): the loop times and the pads' arrival times are not held (loops and pad_t are
 * NULL), so no loop is ever timed; all else is as ever. */
#define P2_LS_FEED_LOCAL 1
#define P2_LS_FEED_NO_LOOPS 2
size_t p2_ls_feed_size_as(int seats, int width, uint32_t rows, int flags);
void p2_ls_feed_init_as(p2_ls_feed_t *f, void *mem, int seat, int seats, int32_t delay, int width, uint32_t rows,
                        double now, int flags);
void p2_ls_feed_in(p2_ls_feed_t *f, double now, const uint8_t *data, size_t n, p2_ls_pad_fn fn, void *ctx);
/* Bundle `frame`, which plays pad frame `pframe` (P2_LS_NONE: not known); our pad for it waited `lead` s at the
 * host (< 0: not known). */
void p2_ls_feed_add(p2_ls_feed_t *f, double now, int32_t frame, const uint8_t *row, int32_t pframe, double lead);
/* Bytes for the console now, into out (cap at least P2_LS_FEED_OUT; less: nothing is done). Returns their count. */
#define P2_LS_FEED_OUT 1024
size_t p2_ls_feed_out(p2_ls_feed_t *f, double now, uint8_t *out, size_t cap);
void p2_ls_feed_local(p2_ls_feed_t *f, int seat, int32_t x, int32_t lim);
double p2_ls_feed_rate(const p2_ls_feed_t *f);
double p2_ls_feed_cap(const p2_ls_feed_t *f);       /* 0: none */
void p2_ls_feed_link(const p2_ls_feed_t *f, p2_ls_link_t *out);
int p2_ls_feed_leave_held(const p2_ls_feed_t *f, double now);
int p2_ls_feed_leave_may_hold(const p2_ls_feed_t *f, double now);
int p2_ls_feed_leave_gone(const p2_ls_feed_t *f, double now);
double p2_ls_feed_wake_in(const p2_ls_feed_t *f, double now);
/* The pad its hook played alone at a run, or NULL. */
const uint8_t *p2_ls_feed_exact(const p2_ls_feed_t *f, int32_t run);
const uint8_t *p2_ls_feed_row(const p2_ls_feed_t *f, int32_t frame);    /* NULL: not held */
/* More rows for the bundles' store while the console trails: one piece of caller memory beside the store's own,
 * which stays in use. p2_ls_feed_more_size: the bytes a piece of `rows` rows takes; _more_rows: the rows `bytes`
 * hold. p2_ls_feed_more lends a piece (it must hold more rows than the one held, if any, whose rows it takes
 * over) and returns the piece held before, or NULL; a piece that is no gain is returned itself, unused.
 * p2_ls_feed_less returns the piece when no row is in it, and the store is as it was made; else NULL. */
size_t p2_ls_feed_more_size(const p2_ls_feed_t *f, uint32_t rows);
uint32_t p2_ls_feed_more_rows(const p2_ls_feed_t *f, size_t bytes);
void *p2_ls_feed_more(p2_ls_feed_t *f, void *mem, uint32_t rows);
void *p2_ls_feed_less(p2_ls_feed_t *f);
void *p2_ls_feed_piece(const p2_ls_feed_t *f);
int p2_ls_feed_piece_empty(const p2_ls_feed_t *f);

#ifdef P2_LS_TEST
extern uint32_t p2_ls_feed_limit, p2_ls_feed_ready_lost;
#endif

#endif
