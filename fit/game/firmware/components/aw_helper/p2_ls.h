/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: one lockstep game, as its host or as a seat (the helper's Lockstep, sbhelper.py at
 * 369c47ca, h:6051-8290): the console's bytes and the other helpers' datagram bodies in, bytes for the console and
 * datagram bodies out. Adaptive, Fixed (measured, or a count set while playing), Breaks and a game's own delay,
 * 2 to 12 seats and watching consoles; the delay held as a time across step rates; a local stretch; a seat that
 * leaves or goes silent; the stop at one frame; the host's save to the seats.
 * Pure C99: no allocation (the caller gives the memory p2_ls_size() asks for), no clock (every call is given the
 * time, seconds as a double that never goes back), no sockets (the callbacks below).
 * A helper is named by its source: the seats 0 .. seats - 1 in port order at the start, then the watching consoles.
 * Not here (PC bench tools of the helper): the session file, record / replay, the hold file, the lag probe, the
 * remote pad, the log's silence and window lines. Per player (--sync edge) is p2_ls_edge.*. */
#ifndef P2_LS_H
#define P2_LS_H
#include "p2_ls_feed.h"
#include "p2_ls_relay.h"
#include "p2_ls_pace.h"

/* datagram types (h:128-147) */
#define P2_D_LS_START 11
#define P2_D_LS_IN 12
#define P2_D_LS_BUNDLE 13
#define P2_D_LS_END 14
#define P2_D_LS_HEALTH 18
#define P2_D_LS_MAP 19
#define P2_D_LS_SEAT 20
#define P2_D_LS_SAVE 21
#define P2_D_LS_STOP 23
#define P2_D_LS_EDGE 25
#define P2_D_LS_LOCAL 27
#define P2_D_LS_ACT 28

#define P2_LS_TX_MAX (4 + 1100 + 261)   /* io.tx of a caller with Per player: a D_LS_EDGE body and its tail (h:503) */
#define P2_LS_BODY_MAX 1100     /* the most a datagram's body is: the helper's EDGE_BODY (h:503), which also sets how
                                 * many rows a bundle datagram holds (h:7461) */
#define P2_LS_UP_MAX 128        /* console bytes taken at once (more is taken in pieces) */
#define P2_LS_NO_SAVE 0xFFFF    /* h:535 */
#define P2_LS_SAVE_MAX (36 + 0x3000)    /* h:531 */
#define P2_LS_SAVE_PIECE 512    /* h:534 */
#define P2_LS_LOBBY_PICK 0xFFFFFFFFu    /* the "game" of a stop that goes back to the room */
#define P2_LS_START_LEN 26      /* the START our console takes at its next POLL */
#define P2_LS_INPUTS 256        /* a seat's pads kept until the host's bundles cover them */
#define P2_LS_HIST 304          /* frames of the stall and last-pad histories: 5 s at 60 a second, and a few */
#define P2_LS_NEEDS 16
#define P2_LS_HPOOL_SPARE 2
#define P2_LS_HSLOT_NONE 0xFF
#define P2_LS_STORE_LOW 64     /* rows free in our console's store under which more are asked for, or it is told */
#define P2_LS_STORE_STEP 256   /* rows the engine asks for at a time */
#define P2_LS_STORE_LEAST 32   /* the fewest more rows a block must bring to be taken */
enum { P2_DM_ADAPTIVE, P2_DM_FIXED, P2_DM_BREAKS, P2_DM_EDGE };        /* h:457 */

/* why a session ended, a seat left, a stretch... (the helper's log words) */
enum {
    P2_LS_WHY_NONE,
    P2_LS_WHY_NEW_SESSION,      /* "a new session" */
    P2_LS_WHY_NO_START,         /* "our Saturn did not take the START" */
    P2_LS_WHY_NO_START_SAVE,    /* "... of save transfers" */
    P2_LS_WHY_PLAYER_LEFT,      /* "our player left the game" */
    P2_LS_WHY_HOST_SWITCH,      /* "the host switches the game" */
    P2_LS_WHY_HOST_ENDED,       /* "the host ended the room's game" */
    P2_LS_WHY_NOBODY,           /* "nobody plays any more" */
    P2_LS_WHY_QUIET,            /* "our Saturn went quiet" */
    P2_LS_WHY_CALLER,           /* p2_ls_end() */
    P2_LS_WHY_SEAT_LEFT,        /* a seat's END */
    P2_LS_WHY_SEAT_SILENT,      /* its helper silent 3 s */
    P2_LS_WHY_SEAT_NO_SHOW,     /* no first run and no sign of its console */
    /* a Per player game's seat (it has no play alone: its console goes back to the room) */
    P2_LS_WHY_HOST_LOST,        /* "the host's helper is lost" (h:8704) */
    P2_LS_WHY_CUT_OFF,          /* "the host gave us up" (h:9025): our console goes home, its player is told why */
    P2_LS_WHY_PP_DEPTH          /* this adapter's own limit was reached (p2_edge_ended) */
};

/* what the engine tells its caller (io.event): a, b, c as said */
enum {
    P2_LS_EV_GO = 1,            /* our console said GO: we are playing (a: the game) */
    P2_LS_EV_END,               /* the session is over (a: why, b: news kind or 0, c: the news' source) */
    P2_LS_EV_START_CANCELLED,   /* it ended before our console said GO (a: why) */
    P2_LS_EV_GAME_OVER,         /* it ended while our console played (a: why) */
    P2_LS_EV_RETURNING,         /* our console goes back to the room */
    P2_LS_EV_RESET_NEEDED,      /* nothing here can reset our console: its player must */
    P2_LS_EV_AWAY,              /* our console was reset: it is away */
    P2_LS_EV_DROP_LINE,         /* ... and its line is free for its next call */
    P2_LS_EV_NEWS,              /* the room is told (a: news kind, b: the source, c: 1 when nobody plays now) */
    P2_LS_EV_SAVE,              /* the host's save is here, checked (a: its length) */
    P2_LS_EV_STOP_DONE,         /* a stop this host asked for is done */
    P2_LS_EV_SEAT_LEFT,         /* host: a source is given up on (a: source, b: why, c: its port or -1) */
    P2_LS_EV_DELAY,             /* host: the input delay changes (a: from, b: to, c: at frame) */
    P2_LS_EV_STRETCH,           /* host: a local stretch began / ended (a: 1 / 0, b: source, c: frame) */
    P2_LS_EV_PORTS,             /* the ports changed (a: from frame) */
    P2_LS_EV_STOP,              /* every console stops (a: frame or P2_LS_NONE, b: next game) */
    P2_LS_EV_SOLO,              /* the host is gone: our console plays on alone */
    P2_LS_EV_STUCK,             /* our console reports its main loop stuck (a: run) */
    P2_LS_EV_DIGEST,            /* bundles 0 .. a - 1: the digest is p2_ls_t.feed.digest_hex */
    P2_LS_EV_BOOT_RETRY,        /* our console's game sent no run: its disc loads again (a: how) */
    P2_LS_EV_FIXED,             /* host: the delay froze (a: frames) */
    /* Our console trails the game (it watches, or another console's stretch runs) and its store of bundles,
     * cfg.feed_rows, is nearly used up: a host's own console can be rows - 256 frames behind, a seat's rows. The
     * helper holds without end; here the limit is told. */
    P2_LS_EV_STORE_LOW,         /* fewer than P2_LS_STORE_LOW rows are free (a: rows free, b: rows not yet sent to
                                   the console, c: the store's rows); again only after twice as many were free */
    P2_LS_EV_STORE_FULL,        /* a bundle found no room and will not come again (a: its frame, c: the store's
                                   rows; a seat: once its host no longer keeps it): our console will never be given
                                   it. Once; the caller tells its player and takes the console out */
    /* a Per player game (p2_ls_pp.h) */
    P2_LS_EV_PP_DELAY,          /* our seat's delay (a: from or -1, b: to, c: the last frame decided) */
    P2_LS_EV_PP_DROPPED,        /* a D_LS_EDGE of this session was not taken (a: from source, b: the one it names) */
    P2_LS_EV_PP_STALL,          /* release waits for over 2 s (a: its frame, b: -1 at the host's horizon, c: the
                                   sources it lacks, a bit each) */
    P2_LS_EV_PP_SEAT,           /* host of a Per player game: a seat's delay (a: source, b: to, c: from frame) */
    P2_LS_EV_PP_IDLE,           /* ... seat a is an idle pad from frame b on: it said its last words */
    P2_LS_EV_PP_VIA,            /* ... it passes source b's pads on to the helper of source a from now on */
    P2_LS_EV_MODE,              /* host: the room's delay mode (a: from, b: to, P2_DM_; c: at frame) */
    P2_LS_EV_STORE_SPARE        /* our console has caught up: the piece lent holds no row (c: its rows), and
                                   p2_ls_store_less gives it back. Once a piece */
};
enum { P2_LS_NEWS_LEFT = 1, P2_LS_NEWS_NO_LOAD, P2_LS_NEWS_NOBODY,
       P2_LS_NEWS_FAR,          /* b stopped watching: its link does not keep up (h:7746) */
       P2_LS_NEWS_NO_LINK };    /* b is out: no link to source c, whose helper or its own is too old (h:7779) */

/* what the engine asks its caller (io.ask) */
enum {
    P2_LS_ASK_RETRY_BOOT,       /* load the console's disc again (arg: game): 0 cannot, 1 done, 2 a load that calls back */
    P2_LS_ASK_LEAVE_TO_ROOM,    /* a launcher loads the disc it goes back with: 1 done */
    P2_LS_ASK_HOOK_RESET,       /* may the hook reset the console for this next game (arg)? 0: a launcher loads it */
    P2_LS_ASK_DRAIN,            /* read what the console sent meanwhile (p2_ls_from_saturn may be called from it) */
    P2_LS_ASK_STORE_MORE        /* fewer than P2_LS_STORE_LOW rows are free in our console's store (arg: the bytes that
                                   P2_LS_STORE_STEP more rows take): lend a block with p2_ls_store_more, called from
                                   inside the ask, and say 1; or 0: none (P2_LS_EV_STORE_LOW follows) */
};

typedef struct {
    void *ctx;
    /* a datagram body for the helper of a source (the caller seals it) */
    void (*send)(void *ctx, int to_src, uint8_t dtype, const uint8_t *body, size_t n);
    /* bit 0: we hold a session with that source's helper; bit 1: it is linked; bit 2: it says that it takes no pads
     * passed on by a Per player game's host (its INFO without X_VIA) */
    int (*peer)(void *ctx, int src);
    void (*console)(void *ctx, const uint8_t *data, size_t n);
    int (*ask)(void *ctx, int what, uint32_t arg);
    void (*event)(void *ctx, int ev, int32_t a, int32_t b, int32_t c);
    /* The caller's own buffers, lent for as long as the session stands (the engine keeps no copy of a datagram or of
     * the console's bytes). tx: P2_LS_BODY_MAX bytes, where each datagram body is built before io.send is called
     * with it; never the buffer a datagram body is handed in from. out: P2_LS_FEED_OUT bytes, the console's bytes
     * of one io.console call. */
    uint8_t *tx, *out;
    /* May be NULL: always 0. How many datagrams with pads (D_LS_IN, D_LS_BUNDLE, D_LS_EDGE) were given to io.send
     * and still wait in the caller's radio. At P2_LS_UNSENT_MOST and more none is made: what is due goes into the
     * one made when the radio has room again, with every pad up to then (the helper has no such count: its
     * system's queue takes all). */
    int (*unsent)(void *ctx);
} p2_ls_io_t;
#define P2_LS_UNSENT_MOST 2

#define P2_LS_RTT_ALL 0xFFFF
#define P2_LS_PATHS 24

typedef struct p2_ls p2_ls_t;
int p2_ls_unsent(const p2_ls_t *ls);
struct p2_ls_cfg;
/* Per player's part of the session (p2_ls_pp.c), given by the caller in cfg.pp: an engine without it takes no Per
 * player start. All of it is called by the engine alone. */
typedef struct {
    size_t (*size)(const struct p2_ls_cfg *c, int host);        /* its bytes in the session's block */
    void (*begin)(p2_ls_t *ls, void *mem);
    void (*own)(p2_ls_t *ls);                                   /* our console's new pads are in ls->segs */
    void (*edge)(p2_ls_t *ls, int from, const uint8_t *body, size_t n);         /* a D_LS_EDGE */
    void (*tick)(p2_ls_t *ls);                                  /* measure, send, release into our console's store */
    void (*watch)(p2_ls_t *ls);                                 /* after the pump: a release that waits */
    int (*behind)(p2_ls_t *ls, int src, int32_t *run);          /* host: a source's last run as its checks say, 0: none yet */
    int (*over)(p2_ls_t *ls);                                   /* a P2_LS_WHY_ our console must leave for, or 0 */
    size_t (*last_words)(p2_ls_t *ls, uint8_t *out, size_t cap);        /* the tail of a leaving seat's END */
    int32_t (*hold)(p2_ls_t *ls, int32_t frame);        /* no frame at or past it is played (P2_LS_NONE, the host's
                                                           stop: the horizon). Returns the frame */
    /* the host's */
    void (*start)(p2_ls_t *ls);                                 /* who is there is set (h:7670) */
    uint32_t (*gone)(p2_ls_t *ls);                              /* the sources dropped, a bit each */
    void (*leave)(p2_ls_t *ls, int src, const uint8_t *body, size_t n);         /* a seat's END (h:6875) */
    void (*stopping)(p2_ls_t *ls);                              /* before each look at a stop (h:7032) */
    int32_t (*ports)(p2_ls_t *ls);                              /* relay.ports changed: the frame, or P2_LS_NONE */
    void (*fig)(const p2_ls_t *ls, int s, int *n, int *ask_ms); /* source s: its delay in runs and what its path asks for, -1: not known */
} p2_ls_pp_ops_t;

typedef struct p2_ls_cfg {
    uint32_t sid, game;
    uint8_t seats, width, nsrc, delay;
    uint8_t src;                /* our console's source */
    uint8_t host_src;           /* the lockstep host's */
    uint8_t room;               /* a room's start: a console that never plays goes back to the room */
    uint8_t dmode;              /* the room's delay mode (P2_DM_*) */
    int16_t game_fixed;         /* the game's own delay, or < 0 */
    uint8_t active_player;      /* the helper's "active player" setting */
    uint8_t room_active;        /* the game is one where a lone competing player plays its own pad at once (h:ROOM_ACTIVE) */
    /* host only */
    uint32_t ready;             /* a bit per other source whose helper is on the disc */
    const uint8_t *hids;        /* nsrc x 8: the sources' helper ids (D_LS_SEAT names helpers); NULL: none */
    const uint8_t *save;        /* the shared save (has_save 0: none) */
    uint16_t save_n;
    uint8_t has_save;
    /* a seat only */
    uint8_t *save_buf;          /* room for the host's save */
    uint16_t save_cap;
    uint32_t feed_rows;         /* 0: P2_LS_FEED_ROWS */
    uint8_t per_player;         /* this session is a Per player game's (the helper's `edge` of _begin, h:6785: decided
                                   at the game's start, h:8404; NOT dmode, a Per player room may bundle, h:8632): what
                                   only bundling uses is not held. 0: the bundled game's block, as ever. 1: a Per player
                                   room's; 2: outside one (a host with --sync edge) */
    const p2_ls_pp_ops_t *pp;   /* with per_player: &p2_ls_pp_ops */
    /* ... the next round trip to that source's helper not yet taken: its ms, when (now's clock). ctx: the io's.
     * *at: what was taken (P2_LS_RTT_ALL at first: all that is still held is new). 0: none. NULL: never any */
    int (*pp_rtt)(void *ctx, int src, uint16_t *at, uint16_t *ms, double *when);        /* *at counts round at 256 */
    /* ... host: do the helpers of sources a and b name each other as linked, by their last INFO (unknown: 1)?
     * NULL: always */
    int (*pp_linked)(void *ctx, int a, int b);
    uint8_t pp_nsrc;            /* ... the sources that decide pads as the START names them, watchers too (0: the seats) */
    uint16_t up_bps;            /* our console's serial line as it said, 0: it did not (14400) */
    uint8_t pp_late, pp_pairs;  /* ... its depths (0: 32 pads a port past the horizon, 64): p2_ls_edge.h, p2_ls_edge_delay.h */
    uint16_t pp_rows, pp_sched; /* ... (0: 448 frames, 80 entries and 16 a port) */
    uint8_t by_place;           /* host of a bundled game: the collector's arrival times and leads are held for the
                                   sources on ports and two more, not for every source (P2_LS_RELAY_BY_PLACE, which
                                   says what a watching console then lacks). For a room whose block does not fit
                                   otherwise. 0: for every source, as ever */
    p2_ls_waits_t *waits;       /* the caller's: our console's waits of this game are counted there. NULL: nowhere */
} p2_ls_cfg_t;

typedef struct {
    int32_t f[P2_LS_NEEDS];
    int16_t v[P2_LS_NEEDS];     /* a need in runs: an ask of at most 65.5 s at 60 a second is under 4,000 */
    uint8_t head, n;
} p2_ls_needs_t;

/* One history (a source's stalls, or its last pads in): the helper's deque of (frame, count) (h:7562), kept as
 * its oldest entry in full and, for each later one, a byte at that frame's place in the shared ring of frames: how
 * much the count rose since the entry before (P2_LS_HIST_NONE: no entry at that frame; P2_LS_HIST_MORE: 254 or more,
 * the amount is in `more`). No pointer here, so a block is the same size wherever it is built. */
#define P2_LS_HIST_NONE 255
#define P2_LS_HIST_MORE 254
#define P2_LS_HIST_BIG 6        /* rises of 254 or more held per history at once (over 4 s of waiting in one frame) */
typedef struct {
    int32_t f0, last_f;         /* the oldest entry's frame; the newest one's */
    uint32_t next;              /* the entries after the oldest are at this count of frames and later */
    uint16_t n0, last_n;        /* the oldest entry's count; the newest one's */
    uint8_t any;
} p2_ls_hist_t;

/* The large rises among a history's rows: held with the rows, in the judged console's place. */
typedef struct {
    uint16_t at[P2_LS_HIST_BIG], v[P2_LS_HIST_BIG];     /* its frame's count (low 16 bits), the rise */
    uint8_t n;
} p2_ls_big_t;

typedef struct { int32_t frame; uint16_t count; uint8_t pad[P2_LS_W_MAX]; } p2_ls_seg_t;

struct p2_ls {
    p2_ls_io_t io;
    double now;
    uint8_t on;                 /* a session stands */
    p2_ls_cfg_t c;
    uint8_t host;
    p2_ls_feed_t feed;
    p2_ls_relay_t relay;        /* host only */
    int8_t ports[P2_LS_SEATS_MAX];      /* a seat: as the host last said */
    uint8_t pending, active, solo, solo_heard, left, game_capped;
    uint8_t start_body[P2_LS_START_LEN];
    double go_t, boot_retry, alive_t, t0, last_tick, save_t, t_first;
    double next_send, next_start, next_health, lower_after, backoff, empty_t;
    double unfed_t;             /* a seat: the host's first report since its last bundles (h:6702) */
    double trial;               /* until then a raise or a new step rate's delay is on trial (host, h:6454) */
    uint32_t recv, acked;       /* host: a bit per source */
    uint32_t in_has;            /* host: whose D_LS_IN has come (Per player: relay.heard has when) */
    double *far_t;              /* host [nsrc]: a source out of the game: when it was last sent back to the room */
    int8_t seat_due[P2_LS_SEATS_MAX];   /* host: the ports the room's host wants, one of them not ready yet (h:6640) */
    uint8_t seat_due_n, has_seat_due;
    struct p2_ls_lend {         /* Adaptive's host: how fast our console runs right now, and the delay lent for it (h:6643) */
        p2_pace_t pace;
        double fast;            /* the faster rate it lends the delay for */
        uint8_t on;
    } *lend;
    int16_t *lent_waits;        /* [nsrc]: each console's waits then */
    int32_t *have;              /* [nsrc] */
    struct p2_ls_stat { uint32_t stalls, drops, rx_bad; } *stats;       /* [nsrc] */
    uint32_t stats_has, links_has, runs_has, turns_has, in_rate_has;
    p2_ls_link_t *links;        /* [nsrc] */
    int32_t *asked;             /* [nsrc]: -2 never, -1 "none", else the waits count */
    int32_t *runs;              /* [nsrc] */
    struct p2_ls_turn { uint32_t run; uint8_t mask; } *turns;           /* [nsrc] */
    p2_ls_bucket_t *in_rate;    /* [nsrc] */
    p2_ls_bucket_t pace;
    uint8_t has_pace;
    uint8_t emit_due;           /* a packet of this pass may have completed frames (h:6382) */
    uint8_t has_lowered, has_paced, has_delay_time, has_fixed, has_live, live_has_n;
    int32_t lowered_f, lowered_k;
    uint32_t paced;
    double dt_rate, dt_secs;
    int dt_runs, fixed, game_fixed, live_mode, live_n;
    uint8_t dmode, room_dmode;
    /* the histories (host) */
    int32_t *ax_f;              /* [P2_LS_HIST] */
    uint16_t ax_head, ax_count;
    uint32_t ax_seq;            /* frames ever dropped from the front */
    p2_ls_hist_t *hist[2];      /* [nsrc] each: stalls, last pad in (one array, the stalls first) */
    /* The window part of the histories is held for hpool consoles, not for every source: only a console a port
     * plays is judged for the delay (h:8322), and a game has at most `seats` of those at once. A console gets a
     * place when it is first judged; when none is free it takes the one of the console judged longest ago (two
     * spare places: a port handed over and back inside the window). */
    uint8_t hpool;              /* places: min(nsrc, seats + P2_LS_HPOOL_SPARE) */
    uint8_t *hslot;             /* [nsrc]: a source's place, or P2_LS_HSLOT_NONE */
    uint8_t *hslot_src;         /* [hpool]: the source there, or P2_LS_HSLOT_NONE */
    int32_t *hslot_f;           /* [hpool]: the frame it was last judged at */
    uint8_t *hist_d;            /* [2 * hpool][P2_LS_HIST]: a history's rises, beside the shared frames */
    p2_ls_big_t *hbig;          /* [2 * hpool]: the large ones among them */
    p2_ls_needs_t *needs;       /* [hpool] each judged console's asks of the last window, with the margin (h:8209) */
    /* a seat */
    uint8_t has_host_pnext;
    int32_t host_pnext, host_next;
    uint8_t *in_pad;            /* [P2_LS_INPUTS][width] */
    uint8_t *in_flag;           /* [P2_LS_INPUTS]: bit 7 held, bits 0-1 times its START went up late */
    int32_t in_lo, in_hi;       /* frames in_lo .. in_hi - 1 */
    uint32_t in_full;
    uint8_t store_low, store_full, store_spare;         /* told (P2_LS_EV_STORE_LOW / _FULL / _SPARE) */
    /* the report */
    uint8_t has_health, health_n, health_delay;
    double health_t, mark_t;
    int32_t health_frame, mark_f;
    uint16_t health_fps10;
    uint8_t has_mark;
    uint8_t health_rows[P2_LS_SEATS_MAX][11];
    /* the save */
    uint8_t shared;             /* 0: none; 1: the session has one (maybe empty) */
    const uint8_t *save;
    uint16_t save_n;
    uint8_t save_wait;
    uint16_t save_total;
    uint32_t save_crc, save_got;
    /* the stop */
    struct p2_ls_stop {
        uint8_t on, has_frame, own, gone, done, why, news, news_src;
        int32_t frame;
        uint32_t game;
        double t, sent;
    } stop, leaver_stop;
    uint8_t has_end_after, end_why, end_tell;
    uint8_t leaver, leaver_load;
    double leaver_t;
    /* the local stretch */
    int64_t raced;
    uint8_t has_loc_told, loc_told_src, loc_told_port;
    int32_t loc_told_x, loc_told_lim, loc_void;
    uint8_t has_loc_need, has_turn_sent, has_ended_sent, turn_sent_v;
    int32_t loc_need, turn_sent_run, ended_sent;
    uint32_t loc_seen;
    uint8_t over_news, over_news_src;
    /* scratch */
    uint8_t *tx;                /* P2_LS_BODY_MAX */
    uint8_t *out;               /* P2_LS_FEED_OUT */
    p2_ls_seg_t *segs;
    uint16_t nsegs;
#ifdef P2_CTL
    struct { int32_t first, last; uint8_t bits[P2_LS_W_MAX], on; } ctl;      /* h:7429: the remote pad, runs first .. last */
#endif
    /* a Per player game */
    struct p2_ls_pp *pp;        /* in the block; NULL: the host bundles */
    double pp_path, pp_path_t;  /* our seat's path in its last game, s, and when it was had (kept between games, h:7798) */
    /* a Per player host: each helper's path in its last game (L.edge_paths, h:7803; the helper keeps every one, used
     * for 600 s; here the P2_LS_PATHS latest). Kept between games: the last member, begin() clears what is before it */
    struct p2_ls_path { uint8_t hid[8]; double t, b; } paths[P2_LS_PATHS];
};

/* Once, before anything else: no session. */
void p2_ls_init(p2_ls_t *ls, const p2_ls_io_t *io);
/* Bytes of memory a session of this shape needs, as the host (host 1) or as a seat. */
size_t p2_ls_size(const p2_ls_cfg_t *c, int host);
/* The host starts the room's game (h:7952; the caller has checked that the consoles are on the disc): mem is
 * p2_ls_size(c, 1) bytes aligned for a double, kept until the next session begins (a console that left by its
 * own reset is watched through it after the end). A session that stands ends first. */
void p2_ls_begin_host(p2_ls_t *ls, void *mem, const p2_ls_cfg_t *c, double now);
/* A seat: a START came from the helper of source `from` (h:7184). room: our room's start as the lobby holds it
 * (sid, game, seats, width, host_src; nsrc: every member of the room, playing or watching, since a watcher
 * takes the source the host names; src: our seat, or >= seats when we watch); mem as above for host 0;
 * ready: our console is in the switchboard on the START's game (body + 4, four bytes, high first). Returns 1
 * when a session began, 0 otherwise, -1 for a START of the other kind than room->per_player says (without cfg.pp: any
 * Per player start). */
int p2_ls_on_start(p2_ls_t *ls, void *mem, double now, int from, const uint8_t *body, size_t n,
                   const p2_ls_cfg_t *room, int ready);
/* The START for our console's next POLL into out (P2_LS_START_LEN), or 0: none is waiting. */
int p2_ls_pending(const p2_ls_t *ls, uint8_t *out);
/* For Per player's part: a frame every console plays, into our console's store. */
void p2_ls_store_add(p2_ls_t *ls, int32_t frame, const uint8_t *row);
/* ... and what p2_ls.c has for it: Lockstep._up_rate and delay_mode, seat_left, _seat_news, and the place of a
 * helper's last path (NULL: none; make: the oldest gives way). */
double p2_ls_up_rate(p2_ls_t *ls, double rate);
int p2_ls_delay_mode(const p2_ls_t *ls);
/* What a source's console asks the delay to be, in runs with its margin (host of a bundled game); -1: not known. */
int p2_ls_ask_runs(p2_ls_t *ls, int src);
/* The game that runs now, for figures: [0] our seat, [1] another one (the longest of them). A bundled game has one delay, in both. */
typedef struct {
    int32_t run;                /* our console's */
    uint8_t mode, seats, src, host;     /* P2_DM_; our source; we host */
    int16_t n[2], ask_ms[2];    /* the delay in runs; what the line asks for, with its margin. -1: not known here */
    uint32_t naks;              /* bundles sent to our console again because it said it had not got them: how often */
} p2_ls_fig_t;
int p2_ls_fig(const p2_ls_t *ls, p2_ls_fig_t *out);     /* 0: no game runs */
void p2_ls_seat_left(p2_ls_t *ls, int src, int why, int news);
void p2_ls_seat_news(p2_ls_t *ls, int src, int news);
struct p2_ls_path *p2_ls_path(p2_ls_t *ls, const uint8_t *hid, int make);
/* Our console said GO for this game. 1: it is this session's. */
int p2_ls_go(p2_ls_t *ls, double now, uint32_t game);
/* Bytes from our console while it plays. */
void p2_ls_from_saturn(p2_ls_t *ls, double now, const uint8_t *data, size_t n);
/* A datagram body from the helper of a source. room_host: that helper is the room's host and the room's start is
 * this session (D_LS_SEAT is taken from no other). */
void p2_ls_datagram(p2_ls_t *ls, double now, int from, uint8_t dtype, const uint8_t *body, size_t n, int room_host);
void p2_ls_tick(p2_ls_t *ls, double now);
#ifdef P2_CTL                   /* measuring builds only: unattended tests press our console's buttons in a game */
/* h:7429, --debug-remote's pad: `pad` (smpcpad.h bits) is ORed into our console's own pad for its next `runs` runs before the
 * pad leaves, so every console plays it; A+B+C+Start is our player's leave. runs 0: nothing is held any more. 0 and the first
 * of those runs in *first, or why not. */
enum { P2_CTL_NO_GAME = -1, P2_CTL_NO_PAD = -2, P2_CTL_NO_SEAT = -3, P2_CTL_BUSY = -4 };
int p2_ls_ctl_pad(p2_ls_t *ls, uint16_t pad, int runs, int32_t *first);
int32_t p2_ls_run(const p2_ls_t *ls);                           /* our console's run now; -1: no game, or none yet */
#endif
/* Seconds until the next tick is due, or < 0: no session. */
double p2_ls_next_due(const p2_ls_t *ls, double now);
void p2_ls_end(p2_ls_t *ls, double now, int why, int tell, int over);
/* Host: every console stops at one frame, then the session ends (game: the next one, or P2_LS_LOBBY_PICK).
 * Returns the frame, or P2_LS_NONE. */
int32_t p2_ls_stop_all(p2_ls_t *ls, double now, uint32_t game);
/* Host: the ports play these sources from the next frame (-1: an idle pad). Returns that frame or P2_LS_NONE. */
int32_t p2_ls_seat_ports(p2_ls_t *ls, double now, const int8_t *srcs, int n);
/* Host: why this source's console can be given no port now (h:8693): every console would stand still until it is there. */
enum { P2_LS_PORT_OK, P2_LS_PORT_STARTING, P2_LS_PORT_BEHIND };
int p2_ls_port_wait(p2_ls_t *ls, double now, int src);         /* src under 0: nobody, it can */
/* Host: a source is told to go back to the room, no more than once a second (h:7941); one that cannot keep up is
 * given up on first (h:7930). */
void p2_ls_send_home(p2_ls_t *ls, int src);
void p2_ls_watch_far(p2_ls_t *ls, int src);
/* The room's delay mode changed. */
void p2_ls_set_mode(p2_ls_t *ls, int dmode);
/* Host: its player switches the "active player" setting, for a running game too (h:15222). It counts from the next
 * bundles made (h:7310, h:7433); cfg.room_active, the game's, stays as the session began. */
void p2_ls_set_active_player(p2_ls_t *ls, int on);
/* Host, while playing: Adaptive (n < 0) or Fixed n. 0, or why not: 1 not the host, 3 the game keeps its own, 4 bad. */
int p2_ls_method(p2_ls_t *ls, double now, int mode, int n);
void p2_ls_saturn_spoke(p2_ls_t *ls, double now);       /* a frame from our console on the helper call */
int p2_ls_reattach(p2_ls_t *ls, double now);            /* it is back on the call after the boot retry (h:6449) */
uint32_t p2_ls_reloading(const p2_ls_t *ls);            /* the game it must boot again, or 0 */
void p2_ls_back_to_room(p2_ls_t *ls, double now);
void p2_ls_save_moved(p2_ls_t *ls, double now);         /* a save frame went to or came from our console */
/* Rows for our console's store beyond cfg.feed_rows, lent while it trails the game (the helper holds every bundle;
 * here the caller finds the bytes). The engine holds ONE lent block at a time beside the session's own, never
 * allocates and never frees. p2_ls_store_more: a block of `bytes` (all its rows are used; any size that brings
 * P2_LS_STORE_LEAST rows more than the block held). Returns the block held before, for the caller to free; NULL when
 * there was none; `mem` itself when the block is no gain and was not taken. p2_ls_store_less: the block, when no row
 * is in it (after P2_LS_EV_STORE_SPARE), or NULL: still in use. p2_ls_store_piece: the block held, or NULL; after
 * the session's end it is the caller's to free with the session's memory. p2_ls_store_bytes: what `rows` rows take. */
void *p2_ls_store_more(p2_ls_t *ls, void *mem, size_t bytes);
void *p2_ls_store_less(p2_ls_t *ls);
void *p2_ls_store_piece(const p2_ls_t *ls);
size_t p2_ls_store_bytes(const p2_ls_t *ls, uint32_t rows);
/* The session's shared save: 0 none, 1 with *p and *n (n 0: the host has none). */
int p2_ls_shared(const p2_ls_t *ls, const uint8_t **p, uint16_t *n);
int p2_ls_seat(const p2_ls_t *ls);                      /* our console's port now, or -1 */
int p2_ls_seat_gone(const p2_ls_t *ls, int seat);
int p2_ls_leaver_may_hold(const p2_ls_t *ls, double now);

#ifdef P2_LS_TEST               /* the simulator's own tick drives these one by one */
void p2_ls_t_send_in(p2_ls_t *ls, double now);
void p2_ls_t_resend(p2_ls_t *ls, double now);
void p2_ls_t_adapt(p2_ls_t *ls, double now);
void p2_ls_t_emit(p2_ls_t *ls, double now);
void p2_ls_t_flush(p2_ls_t *ls, double now);    /* the end of a pass, without the timers */
void p2_ls_t_pump(p2_ls_t *ls, double now);
/* host: the share of the last frames a count rose on (kind 0 the stalls, 1 the last pad in), as the delay reads it */
double p2_ls_t_share(p2_ls_t *ls, int kind, int src, int32_t frame, uint32_t n);
extern uint32_t p2_ls_hist_limit;       /* a large rise of a history that found no room */
extern uint32_t p2_ls_pool_limit;       /* a history's place taken while its rows were still inside the window */
extern uint32_t p2_ls_pool_taken;       /* places taken from another console in all */
void p2_ls_t_hist_clear(p2_ls_t *ls);
#endif

#endif
