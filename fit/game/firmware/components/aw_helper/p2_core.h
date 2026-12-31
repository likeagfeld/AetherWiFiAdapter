/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the built-in helper joined. One object holds the peers' side (p2_links), the
 * console's session (p2_lobby with its call, hold and load), the people's rows and the rooms, and gives each the
 * other's side of p2_iface.h and p2_lobby.h's model. The helper this stands in for: Rudger's sbhelper.py (its
 * Helper, Links and Rooms objects as one process has them).
 *
 * Pure C99, no allocation, no clock, no socket: the caller gives the time with every call and a port for what
 * goes out. All calls on one thread. Times are microseconds from one clock that never goes back.
 *
 * JOINED: the matchmaker and STUN (p2_mm), the peers' game lists (p2_glist), the pair's actions and its relayed
 * game (p2_match, p2_relay), the room's lockstep game (p2_ls: the host bundles; its memory is lent by the shell,
 * p2_core_ls_lend).
 * NOT JOINED YET (each answers as "nothing there", none is faked): Per player (a room in that mode gets a
 * host-bundled game from us; a Per player START is counted, not taken), the disc versions' check, a host's
 * shared save, the room's news of a game (who left), FIND's direct role, stored names and recent peers. */
#ifndef P2_CORE_H
#define P2_CORE_H
#include <stddef.h>
#include <stdint.h>
#include "ael_link.h"
#include "p2_links.h"
#include "p2_iface.h"
#include "p2_lobby.h"
#include "p2_lobby_away.h"
#include "p2_lobby_call.h"
#include "p2_lobby_pair.h"
#include "p2_lobby_rows.h"
#include "p2_glist.h"
#include "p2_match.h"
#include "p2_dte.h"
#include "p2_relay.h"
#include "p2_ls.h"
#include "p2_ls_pp.h"

#define P2_CORE_GO_RETRY_US  3000000u     /* GO_RETRY_S, h:237 */
#define P2_CORE_QUIET_US     1000000u     /* REATTACH_QUIET_S, h:234 */
#define P2_CORE_LEAVER_S     10.0         /* a console that left its game and is silent so long is watched no more: its block goes back */
#define P2_CORE_HOLD_US      150000u      /* HOLD_S, h:235 */
#define P2_CORE_HOLD_MAX     192          /* HOLD_MAX, h:236 */
#define P2_CORE_GAME_BITS    1            /* of a group power, in a step while a game runs (p2_core_step) */
/* No memory for a session's block: the rule and the player's line, PROVISIONAL (the user confirms both). One
 * switch: P2_CORE_NOMEM_RULE 1 = hosting, the start ends for the room; a seat or a watcher leaves the room when
 * the start is made and the others start at once. Never a silent seat, never a held start. No other rule is
 * built: another value does not compile. */
#define P2_CORE_NOMEM_RULE   1
#define P2_CORE_NOMEM_TEXT   P2_NOMEM_TEXT
#define P2_CORE_LS_SRCS      28           /* a room start's sources: its 12 seats, then its 16 members watching */
#define P2_CORE_LS_LAPSE_US  310000000u   /* START_EXPIRE_S + ROOM_LOST_S (h:544, h:563) */
#include "p2_mm.h"
#include "p2_stun.h"
#include "p2_rooms.h"

/* p2_core_ls_shell (below) */
enum { P2_TAKE_BLOCK, P2_TAKE_SAVE };    /* what is asked for: a session's block, or a save's buffer */
typedef void *(*p2_core_ls_take_fn)(void *ctx, int what, size_t need, size_t *got);
typedef void (*p2_core_ls_give_fn)(void *ctx, void *mem);
typedef struct {
    void *ctx;
    void (*udp_send)(void *ctx, const uint8_t ip[4], uint16_t port, const uint8_t *d, size_t n);
    /* Bytes to the console on the call. pace: 1 for a relayed game's bytes, which the shell must hand over no
     * faster than 16 in any 25 ms (Server._relay_flush, h:15875; ael_con's paced bytes); 0 for the menu's frames
     * and for a lockstep game's bytes, which the engine has paced itself (p2_ls_feed, h:5232-5317: its own
     * window, shorter for a hook that reads twice a field, and one packet it lets pass whole) and which a second
     * pace would hold back. Bytes go to the console in the order of the calls. */
    void (*con_send)(void *ctx, const uint8_t *d, size_t n, int pace);
    void (*random)(void *ctx, uint8_t *out, size_t n);
    void (*log)(void *ctx, const char *line);                   /* may be NULL */
    /* May be NULL: then the three tables are lent once, at their longest. Else called before each console frame
     * and each peer's list page is taken, with the rows each table must have for it: the card's
     * list (p2_lobby_games_need), the peers' games (p2_glist_need) and the pick list (p2_lobby_picks_need). The
     * shell lends at least that with p2_core_games_lend, p2_core_lists_lend and p2_core_picks_lend, inside this
     * call, and may lend less again when less is asked. What it cannot lend is refused as before (games_short,
     * left_out, a pick list that ends early). */
    void (*tables)(void *ctx, size_t card, size_t peers, size_t picks);
    /* The core is two pieces, so that neither needs a hole of 66,000 bytes: p2_core_t, the shell's own, and the
     * links' (sizeof(p2_links_t), aligned for a double), asked for once in p2_core_init and given back in p2_core_end.
     * NULL from take: refused. Both must be there. */
    void *(*take)(void *ctx, size_t need);
    void (*give)(void *ctx, void *mem);
    int (*udp_unsent)(void *ctx);       /* may be NULL: p2_ls_io_t's unsent */
} p2_core_port_t;

typedef struct {
    uint32_t frames, replies, later, dropped;   /* console frames taken; answered; of a later slice; with no call */
    uint32_t dgrams, room_dgrams, other_dgrams; /* datagrams in; of the rooms; of a type nobody here takes yet */
    uint32_t linked, sessions, stun_asked, saves;
    uint32_t stun_tx, stun_rx;                  /* STUN requests sent; answers taken */
    uint32_t part_later;                        /* calls of our part in a room's start that nothing here acts on yet */
    uint32_t relay_hang_ups, relay_over, relay_go_again, relay_reattach;
    /* the lockstep side: sessions begun; ended; a session the lent block is too small for; a Per player START (not
     * joined); events nothing here acts on yet (the room's news line, a line to drop, a console only its player
     * can reset); GO said again */
    uint32_t ls_edge_dropped, ls_edge_stalls;
    uint32_t ls_begun, ls_ended, ls_no_mem, ls_edge_starts, ls_later, ls_go_again, ls_reattach;
    uint32_t ls_takes, ls_gives;        /* p2_core_ls_shell: blocks taken for a game, given back */
    uint32_t save_takes, save_gives;    /* ... save buffers taken, given back */
    uint32_t save_no_mem;               /* a SAVE_PUT refused: no room lent for our Saturn's save */
    uint32_t save_given_up;             /* one buffer for both saves: ours gave way to a host's (a game we host
                                         * before our console says HELLO again shares none: the helper would) */
    uint32_t pair_frames;                       /* the pair's frames answered (ASK, ANSWER, READY, UNREADY, DROP, FIND, CANCEL_FIND) */
    uint32_t lists_asked, lists_sent, lists_got; /* D_GAMES_Q sent; our list sent; a peer's list completed */
    uint32_t rooms_rounds, rooms_round_tx, rooms_round_bytes;   /* the rooms' rounds run; datagrams and bytes they sent */
} p2_core_stats_t;

/* The two pieces' sizes in bytes where a pointer has 4 (the chip). A session's block has the memory these leave in one
 * piece: whoever needs a byte more here raises the number knowingly, with the block's table beside it. These are what
 * the block's owner set as hard limits. Beside them the shell has 53,376 for a session's block; the largest is 53,320
 * (WarCraft II hosted here, 12 consoles, one seat empty: test_p2_core_make.c). The core is 37,768, the links 30,848. */
#define P2_CORE_PIECE_MAX  38912u
#define P2_LINKS_PIECE_MAX 31744u
typedef struct p2_core {
    p2_core_port_t port;
    p2_links_t    *links;              /* the second piece: taken in p2_core_init, given back in p2_core_end */
    p2_links_if_t  lif;
    p2_model_t     model;
    p2_rooms_view_t rview;
    p2_lobby_t     lobby;
    p2_call_t      call;
    p2_away_t      away;
    p2_pair_t      pair;
    p2_people_t    people;
    p2_shown_t     shown[P2_MAX_PEERS];
    p2_rooms_t     rooms;
    p2_rooms_io_t  rooms_io;        /* the one D_ROOM read or sent, lent to rooms; may become a buffer the core has */
    ael_dec_t      dec;
    p2_dte_t       dte;                 /* what our Saturn said of its serial line on this call */
    p2_game_t     *games;
    uint64_t       now;                 /* of the call being served */
    uint64_t       rooms_next;
    uint8_t        rooms_client, menu_ver, slow_back, dirty, where;
    /* the room's lockstep game */
    p2_ls_t        ls;
    void          *ls_mem;              /* lent by the shell: one session's block (p2_core_ls_lend) */
    size_t         ls_mem_cap;
    p2_core_ls_take_fn ls_take;         /* p2_core_ls_shell: the block is taken for a game only */
    p2_core_ls_give_fn ls_give;
    void          *ls_shell_ctx;
    size_t         ls_take_cap;         /* what the shell said it could lend */
    uint32_t       left_out_seen;       /* gl.left_out when peers were last asked again for a short list */
    uint8_t        ls_taken;            /* ls_mem is a block taken, to give back */
    uint8_t        ls_want;             /* the shell said "not yet": asked again each pass */
    uint8_t        save_take;           /* the save buffers are taken from the shell too */
    uint8_t       *ls_save;             /* lent: room for the host's save when we are a seat; may be none */
    size_t         ls_save_cap;
    p2_ls_waits_t *ls_waits;            /* the shell's: where a game's waits are counted (p2_ls_feed.h). NULL: nowhere */
    /* our Saturn's save for its disc, as its SAVE_PUT frames bring it (Links.my_save, h:1337): what a game we host
     * shares. Lent (p2_core_save_lend); without it a SAVE_PUT is refused and a game we host shares none. */
    uint8_t       *my_save;
    size_t         my_save_cap;
    uint16_t       my_save_n;            /* its bytes, once whole */
    uint16_t       save_in;              /* the total of the save coming in piece by piece (save_in_on) */
    uint8_t        save_in_on;
    uint8_t        my_save_has;          /* 1: whole (my_save_n 0: our Saturn has none) */
    uint32_t       my_save_game;
    uint8_t        save_due;             /* our Saturn said it sends one (HELLO's CAP_SAVE) and has not yet (h:1339) */
    uint16_t       save_total;           /* Links.save_total */
    struct { uint8_t on, dmode; uint32_t rid; uint64_t t; p2_room_start_t st; } rcfg;   /* Lockstep.rcfg */
    uint8_t        ls_hids[P2_CORE_LS_SRCS][P2_HID];    /* the session's sources, as it began */
    uint64_t       ls_delay_said;       /* the last line of a delay's change: one a second at the most */
    uint16_t       ls_delay_more;       /* changes since then that had none */
    uint64_t       ls_said;             /* our hosted game's last report line (ls_report) */
    uint8_t        ls_nsrc, ls_mode, ls_partner, ls_reload_sent, ls_dmode, reset_needed, ls_refuse, in_round;
    uint8_t        ls_go_ack[16], ls_go_ack_len, ls_go_seq;
    uint32_t       ls_sid, ls_game, ls_stop_rid;
    uint32_t       ls_offered;          /* the session whose START this call last had, 0: none (call["ls_offered"]) */
    uint64_t       ls_go_until;
    ael_dec_t      ls_dec;
    uint8_t        ls_tx[P2_LS_TX_MAX], ls_out[P2_LS_FEED_OUT];
    uint8_t        pk_mode;             /* the pick list being made: whose games, and where the walk through them is */
    unsigned       pk_slot, pk_i, pk_m, pk_it;
    uint8_t        other_type;          /* the type of the last datagram nobody here takes yet */
    uint32_t       rx_ctr;              /* of the datagram being handed to the rooms */
    uint8_t        rx_hid[P2_HID];
    p2_part_if_t   part;                /* our part in a room's start, as the rooms ask for it */
    uint8_t        line_new, kept_line; /* the console just called; this call is on a line kept from the one before */
    uint8_t        has_away_since;
    uint64_t       away_since;          /* since when our console has been silent (Helper.away_since) */
    p2_mm_t        mm;                  /* the lobby's matchmaker client */
    p2_mm_req_t    mm_out;              /* a matchmaker request for the worker (p2_core_mm_take) */
    uint8_t        leaving;         /* p2_core_leave was called */
    uint8_t        mm_with_shell;   /* a question is between p2_core_mm_take and p2_core_mm_done */
    uint8_t        leave_ask;       /* the entry's TIMEOUT (in mm_out) waits for the question that is out */
    uint8_t        has_mm_out;
    uint8_t        stun_on, stun_tries; /* a STUN exchange runs; requests sent in it */
    uint8_t        stun_txid[P2_STUN_TXID_LEN];
    uint64_t       stun_due;            /* when the request counts as unanswered */
    p2_addr_t      stun_srv;            /* port 0: none configured */
    p2_self_t      self;                /* handed out by the interface: good until the next call */
    p2_peer_t      peer;
    uint8_t        frame[AEL_FRAME_MAX];
    uint8_t        tx[P2_DGRAM_MAX];
    /* the peers' game lists (p2_glist.h) and what peers are told of ours (Helper.mine, games_source h:12862) */
    p2_glist_t     gl;
    /* the pair's actions and the start latch (p2_match.h), and what our side last looked like to it */
    p2_match_t     match;
    p2_mt_if_t     mif;
    uint32_t       mt_game;
    uint8_t        mt_where, mt_present, mt_lobby_on, mt_seen;
    uint32_t       said_game, said_pick, said_name, said_title;     /* Links.local as set_local last left it (said_local) */
    uint8_t        said_where;
    /* the relayed game of a pair (p2_relay.h) and the call's relay mode (Server._relay_in, h:15967) */
    p2_relay_t     relay;
    p2_rl_if_t     rif;
    uint8_t        relay_mode;                  /* our console's bytes are the game's */
    uint8_t        go_seq, go_ack_len, hold_on, hold_len, resumed;
    uint8_t        go_ack[16], hold[P2_CORE_HOLD_MAX];
    uint64_t       go_until, hold_until, last_raw;
    ael_dec_t      hold_dec;
    uint8_t        say_small;           /* INFO may say P2_X_NO_MEMORY (p2_core_say_small) */
    uint8_t        sync_edge;           /* the setting is Per player (--sync edge): INFO says X_EDGE */
    uint8_t        card_unread;         /* a menu said its card did not answer (Links.card_unread) */
    uint8_t        list_gen, has_list_key, list_stale;
    uint8_t        fit_no[(P2_GAMES_MAX + 7) / 8];      /* a bit a game of the card's list: no memory here for our part of it */
    uint8_t        fit_room_no, fit_news;   /* ... and for our room's game: our player was told, beside that news of the room */
    uint32_t       fit_key;             /* of what that was looked at with: the room as it stands, what the shell lends */
    uint32_t       list_key;            /* of (a list was sent, plain, the list): a change counts list_gen on */
    uint8_t        disc_len[P2_MAX_PEERS], disc[P2_MAX_PEERS][P2_TITLE_MAX];    /* Peer.title: its disc's, from INFO */
    uint8_t        page[P2_GL_PAGE_MAX];
    p2_core_stats_t stats;
#ifdef P2_CTL
    struct { uint64_t t, ready; uint16_t pad; uint8_t runs, seq, on; } ctl;     /* a press for the menu, until its next question */
#endif
} p2_core_t;

/* hid: our helper id. dh_x: 32 random bytes. name: the stored player name. games: room for the card's list
 * (P2_GAMES_MAX entries hold all the helper ever holds; see p2_lobby_games_lend). own: our socket's address.
 * 0; or -1: the second piece was refused (or the port has no take). Then nothing is held, nothing was sent, c is all
 * zero and a line was said (port.log): the shell gives p2_core_t's piece back and answers its console as it does when that
 * one is refused, and may try again whenever it likes. */
int  p2_core_init(p2_core_t *c, const p2_core_port_t *port, const uint8_t hid[P2_HID], const uint8_t dh_x[32],
                  const uint8_t *name, size_t name_len, p2_game_t *games, size_t games_cap,
                  const uint8_t own_ip[4], uint16_t own_port, uint64_t now_us);
/* The core is over: the links' piece is wiped and given back, and c is wiped (both hold keys). The caller then frees c. The
 * memory lent (tables, saves, a session's block) is the shell's to free, as before. Again, or for one that was not made: nothing. */
void p2_core_end(p2_core_t *c);
/* The setting Per player (the helper's --sync edge) on or off: INFO announces it (X_EDGE). On at init. */
void p2_core_sync_edge(p2_core_t *c, int on);
/* Whether our INFO may say that we have no memory for our room's game (P2_X_NO_MEMORY). OFF at init: the bit is the helper's of
 * the update after the coming one; the shell turns it on once that is out. An older host goes by our game list, as before. What a
 * peer says is always read. */
void p2_core_say_small(p2_core_t *c, int on);
/* Room for the peers' game lists: one table for all of them (p2_glist.h says what a full table costs). Without
 * this call no peer's list is held, and a peer counts by the disc it announces. */
/* The next round trip to the helper of source src of the game that runs, in ms; *at as cfg.pp_rtt has it (P2_LS_RTT_ALL at first). 0: none new. */
int p2_core_ls_rtt(p2_core_t *c, int src, uint16_t *at, uint16_t *ms);
/* The memory of one lockstep session, lent for good: mem aligned for a double. A room's game whose session
 * needs more than cap bytes does not start here (counted in stats.ls_no_mem). save: room for the host's shared
 * save when we are a seat (P2_LS_SAVE_MAX holds any), or NULL. */
void p2_core_ls_lend(p2_core_t *c, void *mem, size_t cap, uint8_t *save, size_t save_cap);
/* The same block taken only for a game (QUESTIONS-HELPER 73, in place of a block lent for good): the lobby keeps
 * the whole heap for its own requests. cap: what the shell could lend now, at the most; the room is answered by it
 * before any console is sent to load, and the console store's depth is sized by it (call again when it changes;
 * a block in use stays). take: asked when a room's START is set up here (host or seat), for `need` bytes aligned for a double;
 * the shell sets its in-game rule first and returns the block and its size in *got (more than need is fine); or
 * NULL with *got 0: it has none, and the start ends with the no-memory line before any console is sent to load
 * (stats.ls_no_mem); or NULL with *got not 0: not yet (a request of its own is still open): it is asked again
 * every step. Meanwhile a host does not begin (until the start lapses) and a seat lets the host's START go by
 * (the host says it again; it counts a seat silent after 3 s, h:370). give: no start is set up, the session is over and the engine
 * holds no pointer into the block (it is kept while a console that was counted as gone is still watched through
 * it); called from p2_core_step, at most once a take. A new session that follows at once uses the block held if
 * it is large enough.
 * save NULL with save_cap not 0: the save buffers too are taken with `take` (and given with `give`), `what`
 * P2_TAKE_SAVE, each of
 * exactly the save's bytes: our own Saturn's when its console sends it (SAVE_PUT's first piece; a shell that has
 * none or says "not yet" then: that save is refused, stats.save_no_mem; it may give one while a request of its
 * own is open, the core holds nothing that a save's buffer disturbs), kept until the console says HELLO again
 * and no session is left; a seat's buffer for the host's save when the START names its size (none to be had:
 * the buffer of our own save serves, as with one buffer lent, and if that is too small ours is given back and
 * the piece asked again; still none: the seat is refused like a block that does not fit). The order of taking
 * is the block first (at the start's set-up: the largest piece, before the consoles load), then the saves, each
 * as small as it is; given back in that order too. Do not call p2_core_save_lend with a buffer then. */
void p2_core_ls_shell(p2_core_t *c, p2_core_ls_take_fn take, p2_core_ls_give_fn give, void *ctx, size_t cap,
                      uint8_t *save, size_t save_cap);
/* Room for our own Saturn's save (P2_LS_SAVE_MAX holds any), kept from its SAVE_PUT to the game we host. It may
 * be the buffer lent to p2_core_ls_lend for the host's save: then a seat keeps only the host's (the helper reads
 * its own save only for a game it hosts), counted in stats.save_given_up. */
void p2_core_save_lend(p2_core_t *c, uint8_t *save, size_t cap);
/* Again with another array or length: the rows held move and keep their places; -1 and nothing changed when
 * cap is under what is held (p2_glist_lend, p2_lobby_games_lend). */
int  p2_core_lists_lend(p2_core_t *c, p2_gl_game_t *games, size_t cap);
int  p2_core_games_lend(p2_core_t *c, p2_game_t *games, size_t cap);
/* Room for the pick list, the rows GAMES? pages (p2_lobby_picks.h): P2_PICKS_ROWS rows answer every page as the
 * helper does. Without this call a console is shown no games. It may be called again (port.tables): the rows are
 * made anew before every use, so nothing has to move. */
void p2_core_picks_lend(p2_core_t *c, p2_pick_t *rows, size_t cap);
/* The home network's announce goes to these ports at this address (the helper's --lan-ports, --lan-addr). */
void p2_core_lan(p2_core_t *c, const uint8_t ip[4], const uint16_t *ports, unsigned n);
/* A helper to call that the matchmaker did not name (a test): 0 taken, -1 no room, 1 not taken. */
int  p2_core_candidate(p2_core_t *c, uint64_t now_us, const uint8_t ip[4], uint16_t port);

/* The STUN server (the helper's --stun), already resolved; port 0: none. The core asks it on the link socket. */
void p2_core_stun_server(p2_core_t *c, const uint8_t ip[4], uint16_t port);
/* The matchmaker. The core decides which request is made (p2_mm.h) and reads the answer; the caller's worker makes
 * it: the secure request on the chip (aefw_https, never in a game), plain HTTP in the simulator.
 * take: 0, or the length of the query written to query (cap at least P2_MM_QUERY_MAX) and its P2_MM_ op: GET
 *       <the matchmaker's URL>?<query> with the header User-Agent: P2_MM_UA. One request at a time: nothing more
 *       is handed out until its answer is given.
 * done: ok 0 when the request failed (no connection, a status other than 200); else the answer's body. */
/* Our lockstep session sid ended (news: the text the room shows, NULL none): Rooms.on_session_end. From the
 * lockstep side, once it is joined. */
void p2_core_session_end(p2_core_t *c, uint64_t now_us, uint32_t sid, const char *news);
size_t p2_core_mm_take(p2_core_t *c, int *op, char *query, size_t cap);
void p2_core_mm_done(p2_core_t *c, uint64_t now_us, int op, int ok, const char *body, size_t n);

/* The shell is about to free the helper (on the adapter: a classic disc dials, and the two never hold memory
 * together). As a helper whose player went away, at once (Links.leave_lobby h:3518, Rooms.leave h:10815, the
 * call's end h:13262) and for good: the game it is in ends, it leaves its room (the host is asked three times;
 * hosting, the members are told: nobody keeps it as a ghost), hangs up on every link (its own house's too: they
 * forget it at once and link again when it is back), and takes its waiting entry from the matchmaker if it holds one. That last
 * question is the only one handed out after this call (p2_core_mm_take), and it matters to the classic call: an
 * entry left waiting is matched with it ("never stay waiting while away", h:3800). From here on datagrams,
 * console bytes and big-number results are dropped and nothing is started; the core is only good for
 * p2_core_step, p2_core_mm_take/_done, p2_core_pow_done and p2_core_quiet until it is made again (p2_core_init). */
void p2_core_leave(p2_core_t *c, uint64_t now_us);
/* 1 once the shell may free the core after p2_core_leave: every goodbye is sent (they go out in the call
 * itself), no matchmaker question is out or still to come, no big-number job is out. 0 before p2_core_leave. */
int  p2_core_quiet(const p2_core_t *c);
#ifdef P2_CTL                   /* measuring builds only */
/* A scripted pad for our console's seat, and the run it is at: p2_ls.h, p2_ls_ctl_pad() and p2_ls_run(). With no game, a program
 * whose HELLO said CAP_DEBUG (WELCOME says it too then) is sent the press as a PAD frame before the answer to its next question
 * (h:15880), runs its fields, 0 to 255, *first as it was; P2_CTL_BUSY while the one before is not sent yet. It is dropped after
 * 15 s without a question. The press after it waits until this one's hold is over (runs / 50 s and 0.1 s, h:15857). */
int p2_core_ctl_pad(p2_core_t *c, uint16_t pad, int runs, int32_t *first);
int32_t p2_core_ctl_run(const p2_core_t *c);
#endif
void p2_core_console_up(p2_core_t *c, uint64_t now_us);     /* the console called */
void p2_core_console_down(p2_core_t *c, uint64_t now_us);   /* the adapter lost it */
void p2_core_console_bytes(p2_core_t *c, uint64_t now_us, const uint8_t *d, size_t n);
void p2_core_dgram(p2_core_t *c, uint64_t now_us, const uint8_t ip[4], uint16_t port, const uint8_t *d, size_t n);
/* Every few milliseconds. work_bits: how much of a waiting group power this turn may do in software (256: one
 * whole, 390 ms on the chip; one bit is 1.5 ms there). While a game runs the step does P2_CORE_GAME_BITS at most. */
void p2_core_step(p2_core_t *c, uint64_t now_us, int work_bits);
/* The group power for a worker, when the shell has one that does not hold the step up (the chip's hardware
 * unit: 41 ms a power). The shell asks take BEFORE every step: 0 none waits; 1 base ^ exp, 2 generator ^ exp, mod
 * the group's prime (RFC 3526 group 14); exp is our secret: wipe it. The steps make none of that power while
 * it is out (asked after a step, that step has made work_bits of it already: all of it at 256). done: the
 * result, 256 bytes big-endian (for 1 it is the secret shared with a peer: the caller wipes its copy), or NULL
 * when it could not be made: the steps make it then (work_bits), and that power is not handed out again. */
int  p2_core_pow_take(p2_core_t *c, uint8_t base[P2_DH_LEN], uint8_t exp[P2_DH_EXP_LEN]);
void p2_core_pow_done(p2_core_t *c, uint64_t now_us, const uint8_t *out);
#endif
