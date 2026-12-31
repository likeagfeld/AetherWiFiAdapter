/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the rooms. What Rudger's helper keeps in its Rooms object (sbhelper.py at
 * 369c47ca, h:8944-10893): the rooms heard of, the one our player is in, what our player does there and what the
 * console is shown of both.
 *
 * BUILT SO FAR, each with the helper as its reference. A guest's side: a D_ROOM is taken or not as the helper
 * takes it (_on_room, h:9902), a D_ROOM_NO is read (_on_no, h:10013), our player joins, leaves, answers an
 * invite, takes or asks for a seat, watches, waits and says Ready by asking the room's host (three D_ROOM_REQ
 * each, _req h:9890). A host's side: a room made, private or not, its game, its delay mode, invites, the seats
 * of anyone, requests given or ignored, the wait line, Ready, a member removed, the members that go by
 * themselves, who sits out for having no game, who is reconnecting, and the room sent to every peer at each
 * change and every 2 s (h:9189-9887, tick h:10072). Our own room's host is asked for it from 5 s on and gone only when
 * nothing at all of it came for 10 s, or it said since that it holds the room no more. A room whose host is not heard for 10 s: the next member
 * takes it, we or another (h:10119-10156). And the console's ROOMS and ROOM answers (h:10787-10893).
 * Our part in a start of a room another helper hosts (_maybe_start h:10024, _unstart h:9617, _end_here h:10569,
 * and where _on_room, tick and leave end it): what the other sides are to do is said through p2_part_if_t
 * (p2_iface.h), call for call as the helper does it; who played in a start is noted (p2_rooms_note_play) so a
 * player back from the game reads as in the room, not loading.
 * The host's side: START, DECIDE, END, the countdown and the phases of a start, a room taken over while it starts
 * or plays; SWITCH (Rooms.switch, _switch_go: a lockstep game our session carries is stopped at one frame first,
 * through p2_part_if_t.ls_stop_all, and p2_rooms_switch_go starts the game when the lockstep side says they have
 * stopped); seats moved while a lockstep game plays (_live_ports, _move_live, _send_ports). NOT BUILT YET: what a
 * start checks for Per player. No action answers P2_ROOMS_LATER any more.
 * A seat granted while a lockstep game plays, in a room taken over whose request names a seat the room has not:
 * the helper would stop with an error; here it is answered busy.
 *
 * Where a room this side hosts came off the wire (handed over, or taken from a silent host), what its old host
 * sent is used as it came. The helper would stop with an error on a request for a seat the room has not; here
 * that request is refused (AEL_E_SEAT) and stays.
 *
 * Which version of a listed game each disc is decides who may sit (p2_room_vers.h, t->vers): what our console says
 * of its discs and what the peers' helpers say of theirs is given to t->vers by the owner of the rooms.
 *
 * A room that is not ours is kept as what the list and the rules above read of it (p2_room_entry_t); ours also
 * whole, as its host last sent it. P2_ROOMS_MAX entries hold all the helper ever keeps (four rooms of each of
 * twenty peers, h:543 and h:212); with fewer, the room heard longest ago that is not ours goes first, which the
 * helper never does. Of a room that is not ours the members are kept as places in one table of ids
 * (P2_ROOMS_IDS): every member that is a peer of ours, or we, is always in it; of members that are no peer of
 * ours, as many as there is room for, the others are counted and not known by id until their room is heard
 * again (every 2 s) with room in the table. The helper keeps every id. Likewise 16 declined invites are remembered
 * (the oldest forgotten first), and of the hosts asked within 10 s the refusals of 20. The helper also writes to its
 * state file that its player is in a
 * room, to say so after a restart (h:10176, h:10205); the adapter keeps nothing over a restart.
 *
 * Of each listed room's start the stamp, the game, who is in it and who played are kept, for P2_ROOMS_STARTS
 * rooms (24: a helper hosts one room, so 21 stand at most among 20 peers and us). A further room's start is not
 * known here until a place is free: its players read as in their room, and no part of ours begins in it; the
 * room we are in always has a place. The helper keeps every room whole.
 *
 * No allocation, no globals, no clock: times are passed in, in microseconds. */
#ifndef P2_ROOMS_H
#define P2_ROOMS_H

#include <stddef.h>
#include <stdint.h>

#include "ael_msg.h"
#include "p2_iface.h"
#include "p2_lobby.h"
#include "p2_lobby_rows.h"
#include "p2_room_vers.h"
#include "p2_room_wire.h"

#ifndef P2_ROOMS_MAX
#define P2_ROOMS_MAX 80
#endif
#ifndef P2_ROOMS_IDS
#define P2_ROOMS_IDS 48                 /* the ids the listed rooms' members are kept by: every peer's and ours, and
                                         * those of members that are no peer of ours as far as there is room */
#endif
#define P2_ROOMS_NO_ID      0xFF
#ifndef P2_ROOMS_STARTS
#define P2_ROOMS_STARTS 24              /* the listed rooms whose starts are kept: every helper hosts one room, so
                                         * 21 stand at most among 20 peers and us */
#endif
#define P2_ROOMS_NEVER      UINT64_MAX
#define P2_ROOMS_PER_HOST   4           /* ROOMS_PER_HOST, h:543 */
#define P2_ROOMS_DECLINED   16          /* invites our player declined that are remembered (the helper: all) */
#define P2_ROOMS_CTRS       20          /* peers whose newest join or leave is known: one a peer (MAX_PEERS, h:212) */
#define P2_ROOMS_REQ_TO     20          /* hosts whose refusal is awaited: one a peer (MAX_PEERS, h:212) */
#define P2_ROOM_LOST_US     10000000u   /* ROOM_LOST_S, h:540: a room not heard of this long */
#define P2_ROOM_SILENT_US   5000000u    /* ROOM_ASK_S: our room not heard of this long: its host is asked for it */
#define P2_ROOM_ASK_US      2000000u    /* ... this often (ROOM_S) */
#define P2_ROOM_NOTE_US     10000000u   /* ROOM_NOTE_S, h:546: a host's refusal is shown this long */
#define P2_ROOM_NEWS_US     15000000u   /* NEWS_S, h:549 */
#define P2_START_COUNT_US   5000000u    /* START_COUNT_S: a Start counts down this long before the load starts */
#define P2_START_LOAD_US    60000000u   /* START_LOAD_S: the host is asked about the consoles not loaded by then */
#define P2_START_EXPIRE_US  300000000u  /* START_EXPIRE_S: a start that never reaches play is cancelled */
enum { P2_DEC_GO = 1, P2_DEC_WAIT = 2, P2_DEC_CANCEL = 3 };      /* ROOM_DO DECIDE's choices */
#define P2_START_SAVE_BPS    400u       /* START_SAVE_BPS: the shared save's bytes a second, up and down */
#define P2_ROOM_OVER_US     2000000u    /* ROOM_OVER_S: a lockstep host seen out of its session this long */
#define P2_ROOM_REQ_WAIT_US 30000000u   /* REQ_WAIT_S, h:638: a seat request the host has not answered */
#define P2_ROOM_LEAVE_AGAIN_US 1000000u /* LEAVE_AGAIN_S, h:539 */
#define P2_ROOM_HOST_TRIES  2           /* HOST_TRIES, h:541 */
#define P2_ROOMS_HELPER_VER 7           /* ROOMS_HELPER_VERSION, h:53 */
#define P2_MIN_PLAYERS      2           /* MIN_PLAYERS, h:551 */

#define P2_D_ROOM     15                /* the datagrams (h:135) */
#define P2_D_ROOM_REQ 16
#ifndef P2_D_LS_SEAT
#define P2_D_LS_SEAT 20                 /* the room's host asks the session's host to seat them (h:138) */
#endif
#define P2_D_ROOM_NO  17
enum { P2_RQ_JOIN = 1, P2_RQ_LEAVE, P2_RQ_TAKE, P2_RQ_DETACH, P2_RQ_REQUEST, P2_RQ_DECLINE, P2_RQ_WAIT,
       P2_RQ_UNWAIT, P2_RQ_READY, P2_RQ_UNREADY,
       P2_RQ_ASK };  /* h:667-669; ASK: is this room still yours? The room, or a D_ROOM_NO */
#define P2_PER_PLAYER_VERSION 8         /* an older helper stalls or splits a Per player game (h:46) */
enum { P2_RO_CREATE = 1, P2_RO_JOIN, P2_RO_LEAVE, P2_RO_INVITE, P2_RO_ANSWER, P2_RO_GAME, P2_RO_PRIVATE,
       P2_RO_SEAT, P2_RO_REQUEST, P2_RO_GRANT, P2_RO_START, P2_RO_DECIDE, P2_RO_END, P2_RO_KICK, P2_RO_SWITCH,
       P2_RO_DELAY, P2_RO_WAIT, P2_RO_UNWAIT, P2_RO_READY, P2_RO_UNREADY, P2_RO_DISC = 22, P2_RO_PINGS };  /* h:643-651 */
#define P2_NOMEM_TEXT   "Not enough memory for this game"      /* the adapter's own: no line of the helper's */
#define P2_SEAT_NONE    0xFF            /* h:642 */
#define P2_SEAT_INVITED 0xFE
#define P2_RF_MINE    0x04              /* a ROOMS row's and ROOM's flags, with P2_RF_PRIVATE and _PLAYING (h:639) */
#define P2_RF_HOST    0x08
#define P2_RF_INVITED 0x10
#define P2_M_DETACHED 0x08              /* a member's flags (h:640) */
enum { P2_OUT_NONE = 1, P2_OUT_CARD, P2_OUT_UNREAD };   /* why a player is not counted (h:552) */

/* A room as the list and the rules for its next D_ROOM read it. */
typedef struct {
    uint8_t  used;
    uint8_t  handle;                    /* the console's number for it, 0: none given yet */
    uint8_t  is_private, playing, phase;
    uint8_t  n_seats, taken, n_members;
    uint8_t  invites_us;                /* our id is among its invites */
    uint8_t  host_name_len, host_name[P2_ROOM_NAME];    /* the host's name as the room has it */
    uint8_t  host[P2_RW_HID];
    uint8_t  members[P2_ROOM_MEMBERS];  /* each a place in p2_rooms_t.ids, P2_ROOMS_NO_ID: one that is not kept */
    uint16_t born;                      /* the order the rooms were first kept in (the helper's dict's) */
    uint32_t rid, ver, game;
    uint64_t heard, told_out;           /* when it was last heard; when its host was last told we are not in it,
                                           P2_ROOMS_NEVER: it was not */
} p2_room_entry_t;

/* What is kept of a listed room's start, from its first start for as long as the room is listed. */
typedef struct {
    uint32_t rid;
    uint32_t stamp, game;               /* the start, stamp 0: none now */
    uint32_t done;                      /* the stamp of the start we acted on, 0 none (Rooms.done, h:8953) */
    uint16_t in_start;                  /* a bit a member, in the room's members' order: among the start's
                                           players and watchers */
    uint8_t  used;
    uint8_t  played[(P2_ROOMS_IDS + 7) / 8];    /* a bit a place in p2_rooms_t.ids: that player was seen in this
                                           start's game (Links.played, h:1291), still a member or not */
} p2_rooms_start_t;

/* The one D_ROOM being read or sent, one at a time. Lent by the owner of the rooms: any memory that is free while
   a call into the rooms runs and is NOT the datagram handed to that call (it is read again after a send), and
   NOT the buffer links->send builds its datagram in (io->out is the body handed to send). */
typedef union {
    p2_room_t in;                       /* the D_ROOM being read; read again from its datagram after a send */
    uint8_t   out[P2_ROOM_BODY_MAX];    /* the D_ROOM being sent */
} p2_rooms_io_t;

typedef struct {
    const p2_links_if_t *links;
    p2_people_t         *people;
    p2_room_entry_t      e[P2_ROOMS_MAX];
    const p2_part_if_t  *part;          /* our part in a start: p2_rooms_part() */
    struct {                            /* the start we are in, until it ends here (Rooms.cur, h:8963) */
        uint8_t  has, has_expires;
        uint32_t rid, stamp, game, sid;
        uint32_t ended;                 /* its room's "ended by hand" stamp and lapse time as last heard */
        uint64_t expires;
    } cur;
    uint8_t  has_mate, mate[P2_RW_HID]; /* the other seat of a relay game this room started (Rooms.mate) */
    p2_rooms_start_t starts[P2_ROOMS_STARTS];
    uint8_t  ids[P2_ROOMS_IDS][P2_RW_HID];      /* the members' ids, each kept once; all zero: a free place */
    uint8_t  order[P2_ROOMS_MAX], n_order;      /* the list in the order shown, made when its first row is asked */
    uint8_t  next_handle;
    uint8_t  has_mine, has_joining, has_asked, asked_seat, asked_seen;
    uint8_t  news_held, has_need;
    uint8_t  n_declined, n_req_to;
    uint32_t mine, joining, asked_rid;
    uint64_t joining_until, asked_t;
    uint64_t game_t;                    /* when we, as its host, picked our room's game (Room.game_t); 0 never */
    p2_room_t room;                     /* ours, whole, while has_mine */
    p2_vers_t vers;                     /* which version of the room's game each player has */
    uint64_t shown;                     /* when our room was last asked for (its rows ask by no clock) */
    uint64_t host_asked, host_no;       /* ours: when its host was last asked for it, and when it said it holds it no
                                           more (Room.ask_t, denied); 0 never */
    uint8_t  passed[P2_ROOM_MEMBERS];   /* ours: how often each member was taken for the host in vain */
    p2_rooms_io_t *io;                  /* lent (p2_rooms_scratch); none: no D_ROOM is read or sent */
    uint8_t  note;                      /* the last refusal a host sent us, shown until note_until */
    uint8_t  note_inf, news_inf;        /* ... until a ROOM? is answered, then that long more */
    uint64_t note_until, news_until;
    uint8_t  news_seq, news_len, news[P2_ROOM_NEWS];    /* what just happened in our room, for our player */
    uint8_t  need_seq;                  /* the line said while our player waits, as it last appeared: its number, */
    uint32_t need_sum;                  /* and of which line (the page's, whole: the console's may be cut) */
    uint8_t  told_none, told_why;       /* our player was told why it is not counted: for which room, game, why */
    uint32_t told_rid, told_game;
    uint16_t born;
    /* -- the room we host -- */
    uint64_t next_send;                 /* when it is sent again unchanged */
    uint64_t start_t, ask_t;            /* its start: when it was made; from when the host may be asked early */
    uint64_t over_since;                /* ... its game seen over since then, while has_over */
    uint8_t  switching;                 /* we host it and every console is leaving its game for switch_game */
    uint32_t switch_rid, switch_game;
    uint8_t  save_timed, save_said;     /* ... the shared save's time was added; the room was told of the save */
    uint8_t  has_over, count_n, count_late;     /* the countdown: how many play; what holds it was said */
    uint8_t  n_sat_out, n_away, ctr_next;
    uint8_t  sat_out[P2_ROOM_MEMBERS][P2_RW_HID];       /* the members not counted, as last looked at (Room.sat_out) */
    uint8_t  away[P2_ROOM_MEMBERS][P2_RW_HID];          /* the members the room was told are reconnecting */
    struct { uint8_t used, told, hid[P2_RW_HID]; uint32_t rid, ctr, told_ms; } ctr[P2_ROOMS_CTRS];  /* Peer.room_ctr,
                                           h:1036; when it was last sent the room it asked for (Peer.room_told) */
    uint32_t declined[P2_ROOMS_DECLINED];
    struct { uint8_t hid[P2_RW_HID]; uint64_t until; } req_to[P2_ROOMS_REQ_TO];
} p2_rooms_t;

void p2_rooms_init(p2_rooms_t *t, const p2_links_if_t *links, p2_people_t *people);
/* Lends the room of p2_rooms_io_t (NULL takes it away). To be called after p2_rooms_init and before the first
   datagram or tick; it may be another memory at every call into the rooms: nothing is kept in it between calls. */
void p2_rooms_scratch(p2_rooms_t *t, p2_rooms_io_t *io);

/* A datagram of the rooms' from the linked peer `from`: P2_D_ROOM, P2_D_ROOM_REQ or P2_D_ROOM_NO, and what its
   helper says of its console's discs: P2_D_PICK, P2_D_DISC (p2_room_vers.h). */
void p2_rooms_dgram(p2_rooms_t *t, uint64_t now, const uint8_t from[P2_RW_HID], uint8_t type, const uint8_t *body,
                    size_t n);
/* Who is told of our part in a room's start; before the first datagram and action. */
void p2_rooms_part(p2_rooms_t *t, const p2_part_if_t *part);
/* The start we are in: 1 and rid, stamp, game, sid; 0 none. The other seat of a relay game: 1 and its id. */
int  p2_rooms_cur(const p2_rooms_t *t, uint32_t out[4]);
int  p2_rooms_mate(const p2_rooms_t *t, uint8_t hid[P2_RW_HID]);
/* That player's console, ours too, went into a game (Links._note_play, h:1887): from then it is not shown as
 * loading for the start its room has. */
void p2_rooms_note_play(p2_rooms_t *t, const uint8_t hid[P2_RW_HID]);
/* That peer's link has new keys: its datagrams count from 0 again (Links, h:2684: room_ctr = None). */
void p2_rooms_peer_linked(p2_rooms_t *t, const uint8_t hid[P2_RW_HID]);
/* Every second or so (Rooms.tick, h:10069). */
void p2_rooms_tick(p2_rooms_t *t, uint64_t now);
/* Our lockstep session sid ended (Rooms.on_session_end); news: what the room is told when nobody played it any
 * more, NULL none. */
void p2_rooms_session_end(p2_rooms_t *t, uint64_t now, uint32_t sid, const char *news);
/* Every console of our session stopped for the switch of room rid (Rooms._switch_go, what Lockstep.stop_all was
 * given to call when the session it stopped has ended and p2_rooms_session_end was told): the room's game, then
 * a start as the host's Start press makes. Nothing, when that room's switch is no longer asked. */
void p2_rooms_switch_go(p2_rooms_t *t, uint64_t now, uint32_t rid);
/* News from our game (Rooms.game_news, h:9775): to the whole room when we host it, and to our player. text: the
 * line the console shows (the helper's short one; its long one is its page's, which the adapter has not). */
void p2_rooms_game_news(p2_rooms_t *t, uint64_t now, const uint8_t *text, size_t n);
void p2_rooms_tell(p2_rooms_t *t, uint64_t now, const char *text);     /* our own player alone (Rooms._tell) */

#define P2_ROOMS_LATER (-1)             /* an action not built yet: nothing was done */
/* The console's ROOM_DO (Helper._room_do, h:13158): 0 and *arg, an AEL_E_ code, or P2_ROOMS_LATER. */
int  p2_rooms_do(p2_rooms_t *t, uint64_t now, const ael_roomdo_t *d, uint8_t *arg);
/* Our console's HELLO from a game's disc, with the two checksums the disc itself sent (0, 0: it sent none). 1: the
   peers are to hear of the disc at once (p2_vers_send_disc). An action's disc report is read by p2_rooms_do; a
   menu's action that should carry one and does not: p2_vers_menu_silent, before it. */
int  p2_rooms_hello(p2_rooms_t *t, uint64_t now, uint32_t game, uint32_t files, uint32_t whole);
void p2_rooms_leave_all(p2_rooms_t *t, uint64_t now);       /* Rooms.leave_all, h:10742 */
void p2_rooms_hold_news(p2_rooms_t *t, uint64_t now);       /* Rooms.hold_news, h:9289 */

/* What the console is shown: the shapes of p2_model_t's rooms_row, room, room_member and room_read. */
int  p2_rooms_row(p2_rooms_t *t, unsigned i, ael_rooms_row_t *out);
int  p2_rooms_room(p2_rooms_t *t, const p2_view_t *v, uint64_t now, ael_room_t *out);
int  p2_rooms_member(p2_rooms_t *t, const p2_view_t *v, unsigned i, ael_member_t *out);
void p2_rooms_read(p2_rooms_t *t, uint64_t now);

/* Our room's side of the pick list (Helper.room_rows, h:13064; p2_lobby_picks.h). Member i of our room, in the
 * room's order: 1 with its id, 0 when there is none (or no room). A game's flags there: 01 our console can load
 * it, 02 another member's can, 04 every member that counts can (Rooms.counted, h:9533); 0 in no room. */
int     p2_rooms_mine_member(const p2_rooms_t *t, unsigned i, uint8_t hid[P2_RW_HID]);
uint8_t p2_rooms_game_flags(const p2_rooms_t *t, uint32_t game);

/* For the people's rows (p2_rooms_view_t.room_of): the open room hid is in. */
int  p2_rooms_room_of(p2_rooms_t *t, const uint8_t hid[P2_RW_HID], p2_room_fact_t *out);
/* An INFO with X_NO_MEMORY came from hid: the game it speaks of, its room's, or 0: none, or it may still speak of the
 * game before a pick of ours (Links._on_info). The caller keeps it for p2_peer_t.small_for and peer_has_game. */
uint32_t p2_rooms_small_for(p2_rooms_t *t, uint64_t now, const uint8_t hid[P2_RW_HID]);

#endif
