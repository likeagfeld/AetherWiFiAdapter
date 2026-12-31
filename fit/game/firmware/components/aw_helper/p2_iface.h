/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: what the console side (p2_lobby, p2_rooms) needs from the peers' side (p2_links,
 * p2_mm) and from the lockstep side (p2_session, p2_feed), and what it gives them. First cut, from what Rudger's
 * helper's console and room code calls on its Links and Lockstep objects (sbhelper.py at 369c47ca; the line of
 * each use is given). Nothing here is implemented by the console side: its tests use a stand-in, and the helper
 * itself as the reference for both ends.
 *
 * IN USE, each field and call read by code with a test behind it: p2_peer_t, p2_self_t, and of p2_links_if_t
 * self, peer_at and peer_by_hid (p2_lobby_rows, p2_rooms), rx_ctr, title_for, peer_has_game, rand32, send and ask
 * (p2_rooms). PROPOSED, used by nothing yet and open to change: the rest of p2_links_if_t, p2_start_t and
 * p2_ls_if_t; they are fixed as the room's starts reach them. REQUIRED of the peers' side: at EVERY session
 * establishment with a peer (the first, and each later one that gives the link new keys: a relink, a peer back
 * from lost or gone) it calls p2_rooms_peer_linked(rooms, hid) before any datagram of the new session is handed to
 * p2_rooms_dgram. The helper forgets that peer's room request counter there (p.room_ctr = None, h:2684-2685);
 * without the call the peer's requests, numbered from the start again, are dropped as old ones.
 *
 * All calls are made on one thread, from p2_core's step. Times are microseconds from the caller's clock. A pointer
 * handed out is good until the next call into the side that gave it. */
#ifndef P2_IFACE_H
#define P2_IFACE_H

#include <stddef.h>
#include <stdint.h>

#ifndef P2_HID_LEN
#define P2_HID_LEN 8                    /* a helper id (as p2_crypto.h has it) */
#endif
#ifndef P2_HID
#define P2_HID 8                        /* as p2_body.h has it */
#endif

/* ---- a peer, as the peers' side knows it (sbhelper.py Peer, h:1029-1075): read-only for the console side ---- */
enum { P2_PEER_LINKED = 0, P2_PEER_LOST = 1, P2_PEER_GONE = 2 };

typedef struct {
    uint8_t  hid[P2_HID];
    uint8_t  idx;                       /* the console's number for it, 1 up; never reused while it is listed */
    uint8_t  state;                     /* P2_PEER_* */
    uint8_t  ver;                       /* its helper's version (INFO) */
    uint8_t  where;                     /* W_* of its INFO */
    uint8_t  lflags, xflags;            /* INFO's L_* and X_* bytes */
    uint16_t absent;                    /* seconds its console has been off its helper's call; FFFF never on */
    uint32_t game, pick, want;          /* its disc; the disc it switches to; the game it picked to start */
    uint8_t  partner[P2_HID];           /* who it plays with (all FF: nobody) */
    uint8_t  has_ask, ask[P2_HID];      /* whom it asked to play; all zero when has_ask is 0 (so with ours below) */
    uint8_t  hide_ask;                  /* we declined its ask */
    uint8_t  ready_for_us;              /* our id is among those it chose to start its game with (ready_for) */
    uint8_t  name_len, name[12];
    uint64_t declined_until_us;         /* it declined our ask: shown until then */
    uint16_t rtt_ms;                    /* round trip to its helper, smoothed, to the nearest ms, FFFE at most;
                                           FFFF not measured (Links.ping_ms, h:1648) */
    uint8_t  sess;                      /* its link has its keys: a datagram can be sent to it (Peer.sess) */
    uint8_t  no_games;                  /* why it is not counted for a room's game, 0 it is (Links.no_games, h:1872) */
    uint8_t  out_why;                   /* ... or its list is still due (Links.out_why, h:1883) */
    uint8_t  list_due;                  /* its game list may still come (Links.list_due, h:1862) */
    uint64_t since;                     /* when its state last changed (Peer.since): how long it has been lost */
    uint64_t play_t;                    /* when it went from its disc's switchboard into the game, 0 never (h:1043) */
    uint32_t small_for;                 /* the room's game its helper has no memory for (Peer.small_for); 0 none */
    uint64_t heard;                     /* when anything of its helper's last came (Peer.last_rx) */
} p2_peer_t;

/* ---- our own side of the lobby (Links fields the console's answers read: h:1941-1954, h:1665-1700) ---- */
typedef struct {
    uint8_t  hid[P2_HID];
    uint8_t  where;                     /* W_* as INFO would say it before "away" (Links.local["where"]) */
    uint32_t game;                      /* our console's disc */
    uint8_t  lobby_on, online, in_lobby, idle_left, gone_left, full, looking;
    uint8_t  present, loading, returning;
    uint16_t absent;                    /* as a peer's (Links._absent_out, h:1683) */
    uint8_t  has_ask, ask[P2_HID];      /* whom our player asked */
    uint8_t  has_ready, ready_for[P2_HID];
    uint32_t want;                      /* the game to start with the partner */
    uint8_t  name_len, name[12];        /* our player's name */
    uint8_t  no_games, out_why;         /* Links.no_games and out_why of ourselves (h:1872, h:1883) */
    uint8_t  menu;                      /* our console is a menu that said its version (Links.menu_ver) */
    uint8_t  away_said;                 /* our console is off and its seat held: Links.away_said (p2_away_said) */
    uint8_t  list_due;                  /* our own game list may still come (Links.list_due, h:1862) */
    uint8_t  rooms_client;              /* our console shows rooms (Links.rooms_client) */
    uint8_t  playing;                   /* a relay game of ours runs (Links._playing, h:3449) */
    /* what a room's host reads of its own side for the room's start (Rooms._ready, _live, _hung_up, _save_time) */
    uint32_t ls_sid;                    /* the lockstep session set up or running, 0 none (Lockstep.sid) */
    uint8_t  ls_active;                 /* ... it runs (Lockstep.active) */
    uint8_t  ls_hosts;                  /* ... and we host it with its relay up (ls.host and ls.relay) */
    uint16_t ls_off;                    /* ... its ports with no pad plugged in at the start, bit per port
                                         * (relay.absent); 0 unless ls_hosts */
    uint8_t  patch_active;              /* a relay game of ours is set up and runs (Links.patch.active) */
    uint32_t patch_game;                /* the game of the relay game set up, 0 none (Links.patch.game) */
    uint8_t  save_due;                  /* a shared save is still to be sent (Links.save_due) */
    uint32_t save_total;                /* the shared save's bytes, 0 none (Links.save_total) */
} p2_self_t;

/* A datagram of the rooms' own (D_ROOM 15, D_ROOM_REQ 16, D_ROOM_NO 17, D_DISC 26, D_PICK 29, D_LS_SEAT):
 * the body only; the envelope, the key and the counter are the peers' side's. */
typedef struct {
    void *ctx;
    /* -- read -- */
    const p2_self_t *(*self)(void *ctx);
    const p2_peer_t *(*peer_at)(void *ctx, unsigned i);                 /* by idx order (Links.listed), NULL at the end */
    const p2_peer_t *(*peer_by_hid)(void *ctx, const uint8_t hid[P2_HID]);
    /* its link's receive counter for the datagram being handled (a join or leave older than the last is dropped:
     * Peer.room_ctr, h:1036) */
    uint32_t (*rx_ctr)(void *ctx, const uint8_t hid[P2_HID]);
    /* a title for a game, from our disc, a peer's disc or a peer's list (Links.title_for, h:1956); 0: none */
    size_t (*title_for)(void *ctx, uint32_t game, uint8_t title[24]);
    /* whether that player's console can load the game, ours too (Rooms.has_game, h:8998) */
    int  (*peer_has_game)(void *ctx, const uint8_t hid[P2_HID], uint32_t game);
    /* our own adapter has no memory for its part of that game (it is on our card, or our disc); NULL: never */
    int  (*own_short)(void *ctx, uint32_t game);
    /* 1: a's last INFO lists b as linked to it, 0: it does not, -1: a is no peer or its list is not here (Peer.members) */
    int  (*names)(void *ctx, const uint8_t a[P2_HID], const uint8_t b[P2_HID]);
    uint32_t (*rand32)(void *ctx);                                      /* a new room's id, a start's session */
    /* -- act -- */
    int  (*send)(void *ctx, const uint8_t hid[P2_HID], uint8_t type, const uint8_t *body, size_t n);
    /* what INFO says of us changed: where, game and title, name, pick, partner, the room flags (Links.set_local,
     * h:1700; _info_all) */
    void (*local_changed)(void *ctx);
    void (*touch)(void *ctx);                                           /* Links.touch, h:3435 */
    void (*set_present)(void *ctx, int on);                             /* Links.set_present, h:3396 */
    void (*set_returning)(void *ctx, int on);                           /* h:3426 */
    void (*set_online)(void *ctx, int on);                              /* T_ONLINE, h:3441 */
    void (*clear_ready)(void *ctx, int forget);                         /* Links.clear_ready, h:2970 */
    /* the pair's actions, answered with 0 or the E_ code (ASK, ANSWER, READY, UNREADY, DROP, FIND, CANCEL_FIND:
     * h:13119-13156) */
    int  (*ask)(void *ctx, uint8_t idx, int yes);
    int  (*ready)(void *ctx, uint8_t idx, uint32_t game);
    int  (*unready)(void *ctx);
    int  (*drop)(void *ctx, uint8_t idx);
    int  (*find)(void *ctx, const uint8_t *body, size_t n);
    void (*cancel_find)(void *ctx);
} p2_links_if_t;

/* ---- the lockstep side (Lockstep as the room code and POLL use it) ---- */
typedef struct {                        /* a room's start, as the room hands it over (Rooms._start, h:10511) */
    uint32_t rid, sid, stamp, game;
    uint8_t  kind, delay, pad, dmode, go;
    uint8_t  lshost[P2_HID];
    uint8_t  n_plays, n_watchers;
    uint8_t  plays[12][P2_HID];         /* ROOM_SEATS_MAX (h:544); all zero: an empty seat */
    uint8_t  watchers[16][P2_HID];      /* ROOM_MEMBERS (h:542) */
} p2_start_t;

typedef struct {
    void *ctx;
    /* the session now set up or running, 0 none; whether it runs (Lockstep.sid, .active) */
    uint32_t (*sid)(void *ctx);
    int  (*active)(void *ctx);
    /* START for our console's POLL while a match waits for its GO: n bytes of body, 0 none (ls.pending, h:13051) */
    size_t (*start_body)(void *ctx, uint32_t our_game, uint8_t *out, size_t cap);
    /* WELCOME's pending start when no partner holds one (Lockstep.pending_start, h:6312): 1 with game and name */
    int  (*pending_start)(void *ctx, uint32_t our_game, uint32_t *game, uint8_t name[12], uint8_t *len);
    int  (*go)(void *ctx, uint32_t game);                               /* the console's GO (h:6413): 0 no such start */
    void (*configure)(void *ctx, const p2_start_t *st, uint64_t now_us);    /* configure_room h:6255, _sync_ls h:9645 */
    void (*release)(void *ctx, uint32_t sid, int back_to_room);         /* on_release h:6575, back_to_room h:6570 */
    void (*seat_ports)(void *ctx, const uint8_t (*hids)[P2_HID], unsigned n);   /* h:7881 */
    void (*stop_all)(void *ctx, uint32_t next_game);                    /* h:6604: ends, then p2_rooms_stopped() */
    uint32_t (*reloading)(void *ctx);                                   /* the game a boot retry loads again, 0 none */
    int  (*reattach)(void *ctx);                                        /* our console called back into its game */
    void (*console_spoke)(void *ctx);                                   /* saturn_spoke, h:6444 */
} p2_ls_if_t;

/* ---- our part in a start of the room we are in (Rooms._maybe_start h:10024, _unstart h:9617, _end_here
 * h:10569): what the rooms have the other sides do, each call where the helper makes it. IN USE (p2_rooms). The
 * start is the room's own (p2_room_start_t of p2_room_wire.h, declared there), good for the call only. ---- */
struct p2_room_start;
typedef struct {
    void *ctx;
    /* peers' side */
    void (*end_wait)(void *ctx, const uint8_t hid[P2_HID]);     /* Links.end_wait, h:1867 */
    /* the game our console is to load for a room's start: want_t = max(want_t, want_done_t) + 1; want = game;
     * want_until = now + WANT_S; want_launch off; want_pick on (h:10047-10049), and Versions.starting (h:8682) */
    void (*want)(void *ctx, uint32_t game, uint64_t now);
    /* that want is over: want_done_t = max(want_t, want_done_t); want 0, no want_until, want_launch off
     * (h:9636-9637). Called only while self()->want is the start's game. */
    void (*want_done)(void *ctx);
    void (*ready_changed)(void *ctx);                           /* Links._update_ready */
    void (*info)(void *ctx);                                    /* Links._info_all */
    /* a relay game of ours for that game that is set up and not running ends (h:9633: the peers' side checks
     * that there is one) */
    void (*end_patch)(void *ctx, uint32_t game);
    /* lockstep side */
    void (*ls_configure)(void *ctx, uint32_t rid, const struct p2_room_start *st, uint8_t dmode, uint64_t now);
    void (*ls_sync)(void *ctx, const struct p2_room_start *st);  /* _sync_ls h:9645: plays, watchers, go, if its */
    /* our part in session sid ends: its configuration is dropped if it is still that one, the session released
     * if it runs (h:9628-9632) */
    void (*ls_release)(void *ctx, uint32_t sid);
    /* the room's game ends on this console (_end_here, h:10572-10577): a running session sid sends our console
     * back to the room and is released; else, for a game that is not lockstep, as end_patch */
    void (*end_here)(void *ctx, uint32_t sid, uint8_t kind, uint32_t game);
    /* our session, which we host, stops every console at one frame for a switch to game (Lockstep.stop_all);
     * when they have stopped, p2_rooms_switch_go is called */
    void (*ls_stop_all)(void *ctx, uint32_t game);
    /* in our session, which we host: that helper's console runs the game (ls.srcs less relay.dead) */
    int  (*ls_in_game)(void *ctx, const uint8_t *hid);
    /* ... why that helper's console can be given no port now (Lockstep.port_wait): 1 its game is still starting,
     * 2 it is too far behind; 0: it can */
    int  (*ls_port_wait)(void *ctx, const uint8_t *hid);
    /* our session, which we host: its n ports play these helpers' pads from the next frame bundled
     * (Lockstep.seat_ports; all zero: an idle pad) */
    void (*ls_seat_ports)(void *ctx, const uint8_t (*hids)[P2_HID], unsigned n);
    /* console side */
    void (*discs_begin)(void *ctx, uint32_t rid, const uint8_t *title, size_t title_len,
                        const struct p2_room_start *st);        /* Discs.begin, h:10060 */
    void (*discs_end)(void *ctx);
    void (*on_start)(void *ctx, uint32_t game);                 /* Helper._partner_pick, h:12282 */
    void (*on_unstart)(void *ctx, uint32_t game);               /* Helper._unstart, h:12385 */
    /* a start of a listed game ended before our console's GO: one already on its disc goes back to the room
     * (Helper._start_cancelled) */
    void (*start_cancelled)(void *ctx, uint32_t game);
} p2_part_if_t;

/* ---- what the console side gives back, as built (p2_rooms.h, p2_lobby.h; p2_core.c makes the calls) ----
 *   p2_rooms_dgram(rooms, now_us, hid, type, body, n)      D_ROOM 15, D_ROOM_REQ 16, D_ROOM_NO 17
 *   p2_rooms_peer_linked(rooms, hid)                       at every new session (above)
 *   p2_rooms_tick(rooms, now_us)                           every 100 ms from p2_core_step
 *   p2_rooms_leave_all, p2_rooms_hold_news                 the lobby is left; the load's P2_LD_ bits
 *   p2_rooms_part(rooms, &part)                            the p2_part_if_t above, before the first datagram
 *   p2_rooms_note_play(rooms, hid)                         a peer, or we, seen in a game
 * Not built yet on either side: the end of a lockstep session told to the rooms, the rooms' stop of every game,
 * D_DISC 26 and D_PICK 29, the peers' game lists (D_GAMES_Q 9, D_GAMES 10: a request is counted and not answered). */

#endif
