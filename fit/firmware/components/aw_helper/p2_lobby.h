/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the console's lobby session. What Rudger's helper (sbhelper.py, Helper.handle and
 * the bodies it sends) answers a console in control mode, as a state machine in C99 on the codec of ael_link.h
 * and ael_msg.h. In: the console's decoded frames. Out: frames for the console. What only the peers' side knows
 * (people, rooms, pings, what a room action does) is asked of a "lobby model" through p2_model_t.
 * No allocation, no globals, no clock: the caller owns the session and the games array.
 *
 * Answered here: HELLO (WELCOME), SET_NAME, MY_GAME, MY_GAMES (the list put together over its pages), POLL (STATE),
 * ROOMS?, ROOM?, ROOM_DO (a resend is answered from memory), GAMES? of a version 5+ console in no room and with
 * no partner, the "say HELLO first" error, and silence for a type the helper does not know. The helper's other
 * types (TITLE?, the other GAMES?, PICK, LOADING, BYE, ASK ..., SAVE, the START and LOAD a POLL may bring) are a
 * later slice: p2_lobby_frame returns P2_LOBBY_LATER for them. */
#ifndef P2_LOBBY_H
#define P2_LOBBY_H

#include <stddef.h>
#include <stdint.h>

#include "ael_link.h"
#include "ael_msg.h"
#include "p2_lobby_load.h"
#include "p2_lobby_picks.h"

/* What the adapter's WELCOME says to a version 6 console: the helper's own CAPS (sbhelper.py h:75-76) without
 * the link test's stream, which is not built in yet (whether the adapter offers it is an open decision: the cap
 * must not be said before the stream exists), and with KEEP_LINE (h:70, h:12997): the link to the console
 * outlasts its restart, so a launch and a return need no new call (p2_lobby_call.h). */
#define P2_ADAPTER_CAPS (AEL_CAP_NAME | AEL_CAP_GAME | AEL_CAP_PEERS | AEL_CAP_PLAY | AEL_CAP_GAMES | AEL_CAP_LOBBY | \
                         AEL_CAP_MENU | AEL_CAP_ROOMS | AEL_CAP_SAVE | AEL_CAP_ROSTER | AEL_CAP_ROOM_STATUS | \
                         AEL_CAP_DISC_REPORT | AEL_CAP_KEEP_LINE)

/* How the console on the call reads what it is sent: set by its HELLO. */
typedef struct {
    uint8_t ver;        /* HELLO's version */
    uint8_t switching;  /* ver 4+: knows "switching" in STATE */
    uint8_t lobby;      /* ver 5+: STATE in pages with a trailer */
    uint8_t status;     /* ver 6+: the status values in STATE, the status byte in ROOM rows */
    uint8_t pings;      /* it reads pings: the PINGS cap, or its HELLO title is AETHER */
    uint8_t roster;     /* ROSTER cap and ver 5+: STATE's rows only when its roster gen moved */
    uint8_t rooms;      /* it shows rooms: the ROOMS cap, or it has asked for them */
} p2_view_t;

/* One STATE row: a player as that console is shown it. */
typedef struct {
    uint8_t  idx, where;
    uint32_t game;
    uint8_t  mine, theirs;
    uint8_t  name_len, name[AEL_NAME_MAX];
    uint16_t ping;      /* ms, FFFF unknown: sent to a pings console without ROSTER */
    uint16_t ping_step; /* the same in the helper's steps (which hold a value near an edge: the peers' side keeps
                           that per peer): sent to a ROSTER console, and part of the roster's generation */
} p2_person_t;

/* STATE's first byte and its trailer. */
typedef struct {
    uint8_t  flags, lobby_state, partner;
    uint32_t want;
    uint8_t  want_launch, games_gen;
    uint8_t  secs;      /* the room's countdown, FF none */
} p2_trailer_t;

enum { P2_EV_HELLO = 1,     /* arg: p2_hello_ev_t. The helper then touches, and unless `again` clears the Ready */
       P2_EV_TOUCH,         /* the player did something (the helper's idle clock) */
       P2_EV_NAME,          /* the stored name changed (the session's name, name_len) */
       P2_EV_GAME,          /* MY_GAME: the session's game and title changed */
       P2_EV_CLEAR_READY,   /* MY_GAME with another game than before */
       P2_EV_GAMES,         /* the card's list was completed, cleared or dropped (games, n_games, has_list) */
       P2_EV_CARD,          /* arg: const uint8_t *: 1 the card did not answer, 0 it did. The peers' side keeps
                               it, and at a HELLO drops it unless that is a version 6+ menu's (h:12936-12937) */
       P2_EV_ROOMS_CLIENT,  /* a console without the ROOMS cap asked for rooms: it shows them */
       P2_EV_CALL_ENDED     /* arg: const uint8_t *: the call that ended had said HELLO (Helper.call_ended, h:12701:
                               the peers' side then ends the pending start and shows us away) */ };

typedef struct {
    const ael_hello_t *hello;
    int                again;   /* the disc's second HELLO, which only adds LOADS_DISCS: not a reset */
} p2_hello_ev_t;

typedef struct {
    void *ctx;
    /* Row i of the people list for that console (0-based, the helper's order): 1, or 0 past the end. */
    int  (*person)(void *ctx, const p2_view_t *v, unsigned i, p2_person_t *out);
    void (*trailer)(void *ctx, const p2_view_t *v, p2_trailer_t *out);
    /* Row i of the rooms list: 1, or 0 past the end. */
    int  (*rooms_row)(void *ctx, const p2_view_t *v, unsigned i, ael_rooms_row_t *out);
    /* Our room's head and tail fields (gen and tail are the session's). 0: in no room (the head and tail the
     * helper sends then); 1: in a room; 2: in a room with a wait line or a Ready. */
    int  (*room)(void *ctx, const p2_view_t *v, ael_room_t *out);
    int  (*room_member)(void *ctx, const p2_view_t *v, unsigned i, ael_member_t *out);
    void (*room_read)(void *ctx);                       /* a ROOM? was answered (the news' clock starts) */
    /* A ROOM_DO that reads well. no_report: a menu's action that should have carried a disc report and did not.
     * Returns 0 and *arg (OK's arg, 255 at most) or the AEL_E_ code. */
    int  (*room_do)(void *ctx, const ael_roomdo_t *d, int no_report, uint8_t *arg);
    /* A start waiting for this console's disc: 1 with its game and the partner's name, else 0. */
    int  (*pending)(void *ctx, uint32_t *game, uint8_t name[AEL_NAME_MAX], uint8_t *len);
    int  (*name_store)(void *ctx, const uint8_t *name, uint8_t len);    /* 0 stored; else ERROR E_STORE */
    void (*event)(void *ctx, int what, const void *arg);
    uint8_t (*random)(void *ctx);                       /* 1..255: a list's first generation */
    /* The pick list's other side (p2_lobby_picks.h; Helper.pick_list, h:13086): P2_PICKS_ALONE, P2_PICKS_ROOM
     * (we are in a room) or P2_PICKS_PAIR (a partner, *who its index). src->ctx, src->theirs and src->room_flags
     * are filled here as that header says; src->mine is the lobby's own (the card's list, or with none the disc).
     * Asked at every STATE, GAMES? and PICK of a version 5+ console, as the helper makes its list at each. */
    int  (*picks)(void *ctx, unsigned *who, p2_picks_src_t *src);
    /* The load's side (p2_lobby_load.h). What the others know now; at a HELLO, after P2_EV_HELLO was handled. */
    void (*play)(void *ctx, p2_play_t *f);
    /* A lockstep start that waits for our console's disc and has its save: 1 with its game and START's body. */
    int  (*start)(void *ctx, uint32_t *game, uint8_t body[AEL_MAX_BODY], uint8_t *len);
    /* A game's title as the peers' side knows it (Links.title_for; len 0: not known), ASCII. */
    int  (*title_for)(void *ctx, uint32_t game, uint8_t title[AEL_TITLE_MAX], uint8_t *len);
    int  (*partner_name)(void *ctx, uint8_t name[AEL_NAME_MAX], uint8_t *len);     /* the partner's shown name */
    int  (*pick_row)(void *ctx, uint32_t game);         /* no longer asked: PICK reads the row in the pick list */
    int  (*pick_want)(void *ctx, uint32_t game);        /* Links.pick_want: 0 or an AEL_E_ code */
    void (*acts)(void *ctx, unsigned bits);             /* P2_LD_ bits: what the others are to do */
} p2_model_t;

/* A list's one-byte generation as the helper keeps it: a first value by chance, then +1 (255 wraps to 1) each
 * time the content differs from the last. The content is kept as a 32-bit hash, not whole: two different contents
 * in a row with one hash (1 in 2^32) would keep the generation, which the helper's never does. */
typedef struct {
    uint8_t  gen, seen;
    uint32_t hash;
} p2_gen_t;

/* The helper's own most for the card's list (sbhelper.py _my_games, h:12746-12784). A page is one frame: 126 body
 * bytes (MAX_LEN 128, h:83) less 5 of header, 5 bytes an entry at least (id u32, an empty title): 24 entries. Pages
 * are held while their entries number less than the page's total (a byte: 255 at most), so 254 at most wait, and
 * the page that makes the list whole adds its 24: a list of 278. The list before it stands until then: 556 held.
 * With room for P2_GAMES_MAX nothing the helper takes is ever refused here. */
#define P2_GAMES_PAGE_MAX 24
#define P2_GAMES_LIST_MAX (254 + P2_GAMES_PAGE_MAX)
#define P2_GAMES_MAX      (2 * P2_GAMES_LIST_MAX)

/* One game of the card's list, as the helper keeps it: id and title. The title is needed, not only the id: the
 * list is kept and sent by title (GAMES rows to the console, h:12312 and h:13082-13090), LOAD names the game
 * (h:12733), and peers are told our titles. Title upper case, a byte of 80 hex or more kept as FF (it sorts after
 * every letter, as the helper's replacement character does; ael_text_ascii() before it is sent). */
typedef struct {
    uint32_t id;
    uint8_t  page;                      /* while pages arrive: the page's start */
    uint8_t  title_len, title[AEL_TITLE_MAX];
} p2_game_t;

typedef struct {
    const p2_model_t *m;
    uint32_t   caps;                    /* WELCOME's caps to a version 6 console */
    /* the helper's own, across calls */
    uint32_t   game;
    uint8_t    title_len, title[AEL_TITLE_MAX];
    uint32_t   title_unread;            /* bit i: title[i] came as a byte of 80 hex or more (kept here as a ?) */
    uint8_t    name_len, name[AEL_NAME_MAX];
    p2_game_t *games;                   /* [0, n_games): the list, by title then id; then n_part entries of pages */
    uint16_t   games_cap, n_games, n_part;
    uint8_t    has_list;                /* the console sent a whole list (it may be empty) */
    uint8_t    part_gen, part_seen;
    uint8_t    games_short;             /* a page was refused for room: the caller's array is under P2_GAMES_MAX */
    uint16_t   part_ord;                /* pages (starts) come so far, and each one's place in that order: of an */
    uint8_t    page_came[32];           /* id sent twice the later page's title stays, as the helper's dict has it */
    uint8_t    page_ord[256];
    p2_gen_t   roster, rooms, room;
    p2_pick_t *picks;                   /* the pick list as last made: [0, n_picks) */
    uint16_t   picks_cap, n_picks;
    p2_picks_gen_t picks_gen;
    p2_view_t  view;
    /* the call's */
    uint8_t    hello;
    uint32_t   call_caps, hello_game;
    uint8_t    do_seen, do_seq, do_len, do_body[AEL_MAX_BODY];     /* the last ROOM_DO and its answer */
    uint8_t    do_type, do_a, do_b;
    p2_load_t  load;                    /* the disc it is told to load, the call's marks (p2_lobby_load.h) */
    uint64_t   now;                     /* the time, microseconds: written by the caller before each call here */
} p2_lobby_t;

/* caps: what WELCOME says to a version 6 console (an older one is not told ROOM_STATUS and DISC_REPORT).
 * name: the stored name (the helper reads its file at each HELLO). games: room for the card's list and the pages
 * on their way: P2_GAMES_MAX entries hold all the helper ever holds. With fewer, a page that does not fit is
 * refused with E_BAD_BODY and games_short set, which the helper never does. */
void p2_lobby_init(p2_lobby_t *s, const p2_model_t *m, uint32_t caps, const uint8_t *name, size_t name_len,
                   p2_game_t *games, size_t games_cap);
/* Other room for the list, more or less: what is held (the list and the pages on their way) moves to it. 0, or
 * -1 and nothing changed when it does not hold them. One list is P2_GAMES_LIST_MAX entries at most, and that is
 * all that is held unless pages wait (n_part): so a caller short of memory lends P2_GAMES_LIST_MAX, lends
 * P2_GAMES_MAX before it hands a MY_GAMES frame on, and takes the second half back after a frame that leaves no
 * page waiting. The two arrays may be one array with another length. */
int  p2_lobby_games_lend(p2_lobby_t *s, p2_game_t *games, size_t games_cap);
#define P2_LOBBY_GROWS 1
/* The entries the array must hold for frame f to be taken as the helper takes it ( the caller
 * lends for the lists that exist, not P2_GAMES_MAX): what is held, and for a page of the card's list its
 * entries beside them. f NULL: what is held now. Lend at least that before p2_lobby_frame(f); P2_GAMES_MAX at
 * most is ever asked. */
size_t p2_lobby_games_need(const p2_lobby_t *s, const ael_frame_t *f);
/* The rows the pick list can have when it is next made: our side's (the card's list, or one disc) and the
 * others' side's, theirs being all the games the model's `theirs` can give (the peers' table's rows in use and
 * one disc cover it); P2_PICKS_ROWS at most. Lend that before every frame: a shorter list would end early. */
size_t p2_lobby_picks_need(const p2_lobby_t *s, size_t theirs);
/* Room for the pick list (GAMES? rows): with none, a version 5+ console is shown no games. GAMES? reaches rows
 * 0..275 at most (its start is a byte), so P2_PICKS_ROWS rows answer every page as the helper does; a list
 * longer than the room lent ends there, and a change past its end does not move the generation. */
#define P2_PICKS_ROWS 276
void p2_lobby_picks(p2_lobby_t *s, p2_pick_t *rows, size_t cap);
void p2_lobby_call(p2_lobby_t *s);      /* a new call: the console dialled */
void p2_lobby_call_ended(p2_lobby_t *s);        /* the call ended (the kept call's P2_CALL_ENDED) */
void p2_lobby_reattached(p2_lobby_t *s);        /* the kept call's P2_CALL_REATTACH: the call no longer loads */
void p2_lobby_tick(p2_lobby_t *s);              /* the pick's and LOADING's times, at s->now */
/* From the peers' side and the rooms (p2_lobby_load.h): the partner picked game or our room started it; the
 * room's start for game ended before it began here; it ended before our console's GO. */
void p2_lobby_partner_pick(p2_lobby_t *s, uint32_t game);
void p2_lobby_unstart(p2_lobby_t *s, uint32_t game);
void p2_lobby_start_cancelled(p2_lobby_t *s, uint32_t game);

#define P2_LOBBY_NONE  0                /* nothing to send */
#define P2_LOBBY_REPLY 1                /* out holds one frame, *out_len bytes */
#define P2_LOBBY_LATER 2                /* a type of a later slice: not answered here */
/* One frame from the console. out: AEL_FRAME_MAX bytes at least. */
int p2_lobby_frame(p2_lobby_t *s, const ael_frame_t *f, uint8_t *out, size_t cap, size_t *out_len);

#endif
