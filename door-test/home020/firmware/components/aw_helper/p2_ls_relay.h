/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the lockstep host's collector (the helper's LsRelay, h:4173): every session
 * console's pad for a frame in, one bundle per frame out, the same for every seat; the input delay moved in the
 * bundles (a repeat, or a pad frame left out); a local stretch; the consoles' checks compared.
 * A source is a console in the session (a seat or a watcher), numbered from 0.
 * No allocation: the caller gives the memory p2_ls_relay_size() asks for. Times are seconds as a double, given in. */
#ifndef P2_LS_RELAY_H
#define P2_LS_RELAY_H
#include "p2_ls_wire.h"

#define P2_LS_SRC_MAX 32        /* sources: the seats and the watching consoles */
#define P2_LS_AHEAD 40          /* pad frames ahead of the next one bundled that are held: the delay in force and a
                                   few. A console's pad is for its run plus the delay, and no console's run passes
                                   the host's next frame, so no pad is further ahead than the delay: at most 30
                                   (a queue of 32 less 2: h:459, h:7651). The helper takes up to 256 (h:4312). One
                                   further here is as a lost one: its seat sends it again (h:7105) and the pad the
                                   next bundle needs is always taken, so the game goes on. */
#define P2_LS_LOCAL_AHEAD 64    /* a local stretch's pads ahead of the next frame: a D_LS_ACT's 64 (h:6979) */
#define P2_LS_LEADS 320         /* pad frames whose leads are kept: the 256 bundles' and up to 64 pad frames that
                                   lowerings left out between them (the whole delay is at most 30) */
#define P2_LS_BUNDLES 288       /* bundles held: the 256 kept (h:464) and the repeats of a raise before the next pad
                                   frame is bundled and the oldest are cut (a raise is at most 30, less than 32) */
#define P2_LS_OWN_LEADS (P2_LS_AHEAD + 1)   /* our own console's lead in seconds: read as its bundle is made, never
                                   later. One call bundles at most the pad frame last played (its repeats) and the
                                   P2_LS_AHEAD held after it */
#define P2_LS_CHECK_ROWS 128    /* a check every 4th frame, 256 frames either side (h:4592) */
#define P2_LS_NO_SHOW_S 90.0    /* h:528 */
#define P2_LS_LOST_S 3.0        /* h:364 */
#define P2_LS_RACE_RUNS 32      /* h:336 */
#ifndef P2_LS_NO_T
#define P2_LS_NO_T (-1.0)
#define P2_LS_NONE INT32_MIN
#endif

enum { P2_LS_LOC_WHY_NONE, P2_LS_LOC_WHY_TURN, P2_LS_LOC_WHY_GONE, P2_LS_LOC_WHY_START };

typedef struct {
    uint8_t seats, width, nsrc, row;
    int32_t delay;
    int8_t ports[P2_LS_SEATS_MAX];      /* the source each port plays, or -1 */
    int32_t map_from;
    /* pads still to bundle: P2_LS_AHEAD pad frames from pnext on */
    uint8_t *pads;              /* [AHEAD][nsrc][width] */
    uint32_t *pad_has;          /* [AHEAD]: a bit per source */
    double *arrived;            /* [AHEAD][nsrc] */
    double *first_t;            /* [AHEAD] */
    int32_t next, pnext, shift, repeat, lower, changed, breaks, quiet;
    int32_t head;               /* the pad frame waited for once what a pass completed is bundled (h:4248) */
    /* the last P2_LS_KEEP bundles: frames first .. next - 1 */
    uint8_t *bundles;           /* [BUNDLES][row] */
    int32_t *pframes;           /* [BUNDLES]; P2_LS_NONE: none */
    int32_t first;
    /* leads by pad frame */
    int32_t *lead_key;          /* [LEADS]; P2_LS_NONE: empty */
    uint16_t *lead_ms;          /* [LEADS][nsrc]: as a bundle's trailer says it (FFFF: not known) */
    int32_t *own_key;           /* [OWN_LEADS]; P2_LS_NONE: empty */
    double *lead_s;             /* [OWN_LEADS]: the source `own`'s, in seconds (< 0: not known) */
    int8_t own;                 /* -1: none (set after init) */
    uint32_t dead, consoles, spared;    /* a bit per source */
    uint16_t absent;                    /* a bit per port */
    double no_show;
    double *heard, *alive;      /* [nsrc] */
    /* checks */
    struct p2_ls_check_row { int32_t frame; uint32_t has; uint8_t bad; } *chk;     /* [CHECK_ROWS] */
    uint8_t *chk_v;             /* [CHECK_ROWS][nsrc] */
    int32_t at;                 /* P2_LS_NONE: the host bundles */
    int32_t *check_at;          /* [nsrc]; P2_LS_NONE: none sent */
    uint32_t *checked_n_of;     /* [nsrc] */
    int32_t *checked_last;      /* [nsrc]; P2_LS_NONE: never compared */
    uint32_t checked_n, desync, hints, late;
    int32_t first_desync;       /* P2_LS_NONE: none */
    uint8_t parts;
    int32_t part_first[4], part_first_ok[4], part_ok[4];    /* P2_LS_NONE: none */
    uint32_t *last;             /* [nsrc] */
    int32_t hold;               /* P2_LS_NONE: none */
    double *late_sum;           /* [nsrc] */
    uint32_t *late_n, *last_mark;
    uint8_t lined_up;
    double t_start;
    /* the local stretch */
    uint8_t has_loc, loc_src, loc_port, loc_has_y, loc_why;
    int32_t loc_x, loc_lim, loc_y;
    uint8_t has_want, want_src, want_port;
    int32_t loc_w, loc_cool_n, loc_cool;
    uint8_t has_last, last_src;
    int32_t last_y, last_x;
    uint8_t loc_pad[P2_LS_W_MAX];
    uint8_t *passed_has;        /* [nsrc] */
    int32_t *passed_fr;
    uint8_t *passed_pad;        /* [nsrc][width] */
    uint8_t *mute_has;          /* [nsrc] */
    uint8_t *mute;              /* [nsrc][width] */
    uint8_t mute_due;
    int32_t loc_p0;
    uint8_t *starts_has;        /* [nsrc] */
    int32_t *starts_a, *starts_b;
    int32_t loc_from;
    int32_t *lpad_run;          /* [LOCAL_AHEAD]; P2_LS_NONE: empty. A D_LS_ACT carries at most 64 pads from the
                                   frame the host lacks (h:6979): one further is as a lost one, and comes again */
    uint8_t *lpad;              /* [LOCAL_AHEAD][width] */
    uint8_t latch_has[P2_LS_SEATS_MAX];
    int32_t latch[P2_LS_SEATS_MAX];
    /* what the stretches did since loc_events_take(): a count of each, and the newest of each */
    struct { uint8_t begins, ends, src, port, why; int32_t x, frame; } ev_begin, ev_end;
    uint8_t *ended_has;         /* [nsrc] */
    uint32_t *lead_zero;        /* [P2_LS_LEADS] a bit per source: its lead there is exactly none (its pad the last in) */
    int32_t *got;               /* [nsrc] its pads are in for every pad frame from pnext up to this one (h:4249) */
    int32_t *ended;
    /* P2_LS_RELAY_BY_PLACE (NULL without it: every source is its own place) */
    uint8_t places;             /* the columns of `arrived` and `lead_ms`: nsrc, or P2_LS_RELAY_PLACES */
    uint8_t *pl_of;             /* [nsrc] its place, or P2_LS_NO_PLACE */
    uint8_t *pl_src;            /* [places] its source, or P2_LS_NO_PLACE */
    int32_t *pl_port;           /* [places] the frame its source was last seen on a port; P2_LS_NONE: never */
    uint32_t *arr_has;          /* [AHEAD]: a bit per source: when its pad there came is held */
} p2_ls_relay_t;

/* The place a source holds, or -1. */
int p2_ls_relay_place(const p2_ls_relay_t *r, int src);
#ifdef P2_LS_TEST
/* [0] leads given as not known for a source that held no place as its pad frame was bundled, [1] pads of a played
 * source bundled with no arrival time (taken before it held a place). */
extern uint32_t p2_ls_relay_unheld[2];
#endif

size_t p2_ls_relay_size(int seats, int width, int nsrc);
/* The forms by what is held. P2_LS_RELAY_LOCAL: a local stretch's stores (p2_ls_relay_size is this alone; _plain is
 * 0). P2_LS_RELAY_NO_BUNDLES: a Per player game's collector, which bundles nothing (h:4255): no pads not yet
 * bundled, arrival times, bundles kept or leads; p2_ls_relay_put and _put_in do nothing, _emit gives 0, no bundle,
 * pad frame or lead is ever held. Ports, the dead, heard and alive, the checks, the frame count and the stop are
 * as ever. */
#define P2_LS_RELAY_LOCAL 1
#define P2_LS_RELAY_NO_BUNDLES 2
/* P2_LS_RELAY_BY_PLACE: a room with more sources than the game's ports and two. When each pad came and each
 * source's leads are held for P2_LS_RELAY_PLACES(seats, nsrc) sources at a time, not for every source; every
 * other store is as ever (the pads of every source too: a port handed over plays what its new source sent).
 * - A source that is played (on a port somebody sits at, and not given up on) and the source `own` always hold
 *   a place. Any other source (it watches) takes a place
 *   that is free when its pad is taken, and only while enough stay free for those two kinds.
 * - A source that needs one and finds none free takes the place of the holder that is not played and is not
 *   `own`, the one longest off a port (never on one: first; then the lowest place).
 * - A source without a place: its lead on every row reads FFFF, "not known" (the helper gives a number). A pad
 *   taken while its source held none has no arrival time, even once the source holds one: in that pad frame's
 *   bundle it is not the "last pad in" and its own lead is FFFF. A place newly taken holds no lead of rows
 *   bundled before.
 * With no more sources than places this form gives what the plain one gives, row for row. */
#define P2_LS_RELAY_BY_PLACE 4
#define P2_LS_RELAY_SPARE 2
#define P2_LS_RELAY_PLACES(seats, nsrc) ((nsrc) < (seats) + P2_LS_RELAY_SPARE ? (nsrc) : (seats) + P2_LS_RELAY_SPARE)
#define P2_LS_NO_PLACE 0xFF
size_t p2_ls_relay_size_as(int seats, int width, int nsrc, int flags);
void p2_ls_relay_init_as(p2_ls_relay_t *r, void *mem, int seats, int32_t delay, int width, int nsrc, double now, int flags);
/* The same for a game without local stretches: a stretch's pads ahead are not held and none ever begins. */
size_t p2_ls_relay_size_plain(int seats, int width, int nsrc);
void p2_ls_relay_init_plain(p2_ls_relay_t *r, void *mem, int seats, int32_t delay, int width, int nsrc, double now);
/* mem: p2_ls_relay_size() bytes, aligned for a double. nsrc: the sources (at least the seats). */
void p2_ls_relay_init(p2_ls_relay_t *r, void *mem, int seats, int32_t delay, int width, int nsrc, double now);
/* Ports play these sources (-1: none) from the next frame bundled on. Returns that frame, or P2_LS_NONE. */
int32_t p2_ls_relay_remap(p2_ls_relay_t *r, const int8_t *ports, int n);
int32_t p2_ls_relay_loc_close(p2_ls_relay_t *r);
void p2_ls_relay_lend(p2_ls_relay_t *r, int src, int32_t run);
void p2_ls_relay_lput(p2_ls_relay_t *r, int src, int32_t run, const uint8_t *pad);
void p2_ls_relay_put(p2_ls_relay_t *r, double now, int src, int32_t frame, const uint8_t *pad);
/* A D_LS_IN's n pads from pad frame `first` on: only those not yet in are taken (h:4379). */
void p2_ls_relay_put_in(p2_ls_relay_t *r, double now, int src, uint32_t first, int n, const uint8_t *data);
/* A packet is in and is bundled later in this pass: the frames it completed are waited for no more (h:4427). */
void p2_ls_relay_complete(p2_ls_relay_t *r);
/* The sources the next frame waits for, into out (P2_LS_SEATS_MAX + P2_LS_SRC_MAX). Returns their count. */
int p2_ls_relay_missing(p2_ls_relay_t *r, uint8_t *out);
int p2_ls_relay_played(const p2_ls_relay_t *r, uint8_t *out);
void p2_ls_relay_add_delay(p2_ls_relay_t *r, int n);
int p2_ls_relay_delay_now(const p2_ls_relay_t *r);
/* Frames newly bundled, at most `most` (< 0: no limit). Returns how many: frames next - count .. next - 1. */
int p2_ls_relay_emit(p2_ls_relay_t *r, int most);
const uint8_t *p2_ls_relay_bundle(const p2_ls_relay_t *r, int32_t frame);  /* NULL: not held */
int32_t p2_ls_relay_first(const p2_ls_relay_t *r);          /* the oldest bundle held (0: none yet) */
int32_t p2_ls_relay_pframe(const p2_ls_relay_t *r, int32_t frame);
/* The lead on bundle `frame`: the source `own`'s in seconds (< 0: not known; kept for the P2_LS_OWN_LEADS pad frames
 * last bundled), any source's as the trailer's 16 bits. */
#ifdef P2_LS_TEST
/* The tests' count of every time one of this file's sizes was the limit (each must be 0 in a whole game), and how
 * near the games came: [0] a pad P2_LS_AHEAD..255 frames ahead refused, [1] a local pad so, [2] a bundle cut early at
 * P2_LS_BUNDLES, [3] a kept lead's slot taken by another pad frame, [4] our own lead asked for and gone;
 * [5] the furthest pad ahead taken, [6] the most bundles held, [7] the widest span of pad frames with leads kept. */
extern uint32_t p2_ls_relay_limits[8];
#endif
double p2_ls_relay_lead(const p2_ls_relay_t *r, int32_t frame);
uint16_t p2_ls_relay_lead_ms(const p2_ls_relay_t *r, int32_t frame, int src);
void p2_ls_relay_heard(p2_ls_relay_t *r, double now, int src);
void p2_ls_relay_seen_alive(p2_ls_relay_t *r, int src, double t);
/* Per port since the last call: late_ms (< 0: none) and frames held for it. */
void p2_ls_relay_window(p2_ls_relay_t *r, double *late_ms, uint32_t *held);
/* Sources newly given up on, as bits. own < 0: none is ours. */
uint32_t p2_ls_relay_check_lost(p2_ls_relay_t *r, double now, int own);
uint32_t p2_ls_relay_check_no_show(p2_ls_relay_t *r, double now, int own);
/* ... Per player says which of its `played` sources have no first run (h:4650 with gone and played given). */
uint32_t p2_ls_relay_no_show_of(p2_ls_relay_t *r, double now, int own, const uint8_t *gone, int n, int played);
/* Whether this source's lead on the bundle is not known or exactly none (h:8241's "not lead_of"). */
int p2_ls_relay_no_lead(const p2_ls_relay_t *r, int32_t frame, int src);
void p2_ls_relay_put_hash(p2_ls_relay_t *r, int src, int32_t frame, uint8_t h);
int32_t p2_ls_relay_frame_now(const p2_ls_relay_t *r);

#endif
