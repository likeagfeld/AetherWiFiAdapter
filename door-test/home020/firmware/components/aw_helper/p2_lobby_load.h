/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the disc our console is told to load, and what POLL answers before STATE. The
 * part of the Helper object of Rudger's helper (sbhelper.py at 369c47ca) that decides START, LOAD and STATE for a
 * POLL, and that keeps "the load": set by the player's PICK, by the partner's or the room's pick, by a HELLO that
 * finds a start waiting, and by the return to the room; ended by LOADING, by the next HELLO, or when its reason
 * is gone. Also the call's marks (LOADING, returning, BYE) that the kept call and the hold read.
 * A disc a menu launched that was RESET is sent back to that menu (Helper._was_reset, Helper._reset_back, in the
 * helper's update d1e8b425a; the h: lines given elsewhere are those of 369c47ca).
 *
 * The adapter loads no disc itself (the helper can, on a MiSTer): every branch of the helper that needs its
 * launcher or its games folder is the "it cannot" branch here.
 *
 * Pure: times are passed in (microseconds); what the peers' side, the rooms and the lockstep side know is passed
 * in as facts, and what they are to do comes back as P2_LD_ bits. */
#ifndef P2_LOBBY_LOAD_H
#define P2_LOBBY_LOAD_H

#include <stdint.h>

#define P2_LOAD_OWN      1              /* LOAD's reason: our player picked it (h:257) */
#define P2_LOAD_PARTNER  2              /* the partner or the room did */
#define P2_LOAD_RETURN   3              /* back to the menu that launched the disc */
#define P2_LOBBY_PICK    0xFFFFFFFFu    /* "the menu" as a game (h:259) */
#define P2_PICK_US       120000000u     /* a pick is shown to peers this long (PICK_S, h:247) */
#define P2_LOAD_PICK_US  240000000u     /* ... a pick that is loading, this long (LOAD_HOLD_S, h:299, h:12825) */
#define P2_RESET_REDIAL_US 60000000u    /* a disc that redials this soon after its console fell silent was RESET */
#define P2_RESET_LOADS   6              /* POLLs of a RESET disc answered with that LOAD before it keeps its lobby */
#define P2_ROOM_FIRST_POLLS 3           /* h:260 */
#define P2_LD_FAILED     1              /* LOADING's status: it cannot (h:263) */
#define P2_BYE_KEEP      2              /* BYE's reason: back to the menu on this line (h:162) */
enum { P2_PICK_PUT_IN = 0, P2_PICK_THIS_DISC = 2, P2_PICK_LOAD_IT = 3 };     /* OK's arg to PICK (h:256) */
#define P2_GAME_PLAYABLE 0x04           /* a GAMES row's flag (h:255) */

/* What the caller is to do, in this order. */
#define P2_LD_RETURNING_OFF 0x0001      /* Links.set_returning(False) */
#define P2_LD_RETURNING_ON  0x0002      /* Links.set_returning(True) */
#define P2_LD_DROP_WANT     0x0004      /* Links.drop_want */
#define P2_LD_HOLD_NEWS     0x0008      /* Rooms.hold_news */
#define P2_LD_LOADING       0x0010      /* the hold's loading mark on (p2_away_t.loading) */
#define P2_LD_LOADED        0x0020      /* ... off */
#define P2_LD_LAUNCH_ON     0x0040      /* Links.want_launch on */
#define P2_LD_LAUNCH_OFF    0x0080      /* ... off */
#define P2_LD_INFO          0x0100      /* tell the peers (Links._info_all) */
#define P2_LD_BYE           0x0200      /* the hold's bye mark (p2_away_t.bye) */
#define P2_LD_LEAVE_ALL     0x0400      /* Rooms.leave_all: our player hung up */
#define P2_LD_RELOAD_SENT   0x0800      /* the lockstep side's boot retry was told (ls.reload_sent) */
#define P2_LD_RESET_NEWS    0x2000      /* in a room: its news "Reset pressed: back to the room" (Rooms._tell) */
#define P2_LD_PICK_ENDED    0x1000      /* p2_load_tick: the pick ran out (tell the peers: Links.set_local(pick=0)) */

/* What the others know, at the time of the call. */
typedef struct {
    uint8_t  has_partner;               /* Links.partner_peer() */
    uint8_t  in_start;                  /* Rooms.cur: a room's start we are in */
    uint8_t  returning, loading;        /* the hold's (p2_away_t) */
    uint8_t  present, switchboard;      /* the hold's; our "where" is the switchboard */
    uint8_t  has_ls, reload_sent;       /* a lockstep side exists (Links.ls); its boot retry's LOAD was told */
    uint32_t want, want_t;              /* Links.want and its stamp */
    uint32_t reloading;                 /* the game to boot again after a boot retry, else 0 (h:6460) */
    uint32_t ls_start;                  /* the game of the start the lockstep side has waiting for our console's
                                           disc, else 0 (Lockstep.pending_start(game)[0]) */
    uint8_t  kept_line;                 /* our console's line was kept from the call before (the call's kept_line) */
    uint64_t away_us;                   /* how long our console has been silent, 0 while it is here (away_since) */
} p2_play_t;

typedef struct {
    uint8_t  has, why;                  /* the load */
    uint32_t game;
    uint32_t pick;                      /* our pick as the peers are told it (Links.set_local(pick=)) */
    uint8_t  pick_runs, loading_runs;
    uint64_t pick_until, loading_until;
    uint8_t  has_loaded;                /* the start (want_t) our console last said LOADING for */
    uint32_t loaded_t;
    uint8_t  return_sent, sat_menu;
    uint8_t  menu_has, menu_loads;      /* the disc a menu launched, while it may go back to it; the LOADs left */
    uint32_t menu_game;
    /* the console, by its last HELLO; caps 0 once its call ended */
    uint32_t con_game, caps;
    uint8_t  ver;
    /* the call's */
    uint8_t  c_loading, c_returning, c_bye, c_keep, c_stated;
    uint8_t  c_hello, c_was_reset;      /* it said HELLO; its disc was RESET (Helper._was_reset) */
    uint32_t c_caps, c_hello_game;
    uint32_t c_room_first;
} p2_load_t;

typedef struct {
    uint32_t game;
    uint8_t  why;
    uint8_t  named;         /* 1: with the game's title and, when there is a partner, the partner's shown name;
                               0: both strings empty (the return to the menu) */
} p2_load_out_t;

enum { P2_POLL_STATE = 0, P2_POLL_START, P2_POLL_LOAD };

void     p2_load_init(p2_load_t *l);
void     p2_load_call(p2_load_t *l);                    /* a new call (Helper.new_call) */
void     p2_load_call_ended(p2_load_t *l);              /* Helper.call_ended, h:12701 */
/* A HELLO that was taken (h:12919-12979). f: as the peers' side has it after its own part of the HELLO (a
 * console before version 5 forgets its pick there, h:2975). */
unsigned p2_load_hello(p2_load_t *l, const p2_play_t *f, uint8_t ver, uint32_t caps, uint32_t game);
/* POLL (h:13044-13058). start_game: the game of a lockstep start that waits for this console, when has_start.
 * LOAD: *out says which; the caller adds the strings. */
int      p2_load_poll(p2_load_t *l, const p2_play_t *f, int has_start, uint32_t start_game, p2_load_out_t *out,
                      unsigned *acts);
/* LOADING with a body of 5 bytes or more (h:12796): always answered OK. */
unsigned p2_load_loading(p2_load_t *l, const p2_play_t *f, uint32_t game, uint8_t status, uint64_t now);
/* PICK with a body of 4 bytes or more (h:12653). row: the flags of the game's row in the pick list, or -1 when it
 * has none; read only with a partner and a version 5+ console. pick_want: Links.pick_want (0 or an E_ code).
 * Returns 0 and *arg (OK's second byte), or the E_ code and *arg (ERROR's). */
int      p2_load_pick(p2_load_t *l, const p2_play_t *f, uint32_t game, int row, int (*pick_want)(void *, uint32_t),
                      void *ctx, uint64_t now, uint8_t *arg);
/* BYE (h:13071). keep_line: the helper keeps the line (it does, here). reason: the body's first byte, 0 when it is empty. */
unsigned p2_load_bye(p2_load_t *l, const p2_play_t *f, int keep_line, int reason);
/* The partner picked game, or our room started it (Helper._partner_pick, h:12333). has_list, listed: the card
 * sent a list; game is in it. */
unsigned p2_load_partner_pick(p2_load_t *l, const p2_play_t *f, uint32_t game, int has_list, int listed);
/* The room's start for game ended before it began here (Helper._unstart, h:12383). */
unsigned p2_load_unstart(p2_load_t *l, uint32_t game);
/* A room's start ended before our console's GO (Helper._start_cancelled, h:12462). */
unsigned p2_load_start_cancelled(p2_load_t *l, const p2_play_t *f, uint32_t game);
/* The pick's time (h:12573) and LOADING's: no HELLO within P2_LOAD_PICK_US of it (h:12576). */
unsigned p2_load_tick(p2_load_t *l, uint64_t now);

#endif
