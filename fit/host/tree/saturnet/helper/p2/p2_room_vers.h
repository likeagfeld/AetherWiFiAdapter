/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: which version of the room's game each player would play, known before the disc loads
 * (RoomVersions of Rudger's helper, h:9304-9660 at d96183dc). What a disc is: the pair of checksums that the disc
 * itself sends in HELLO, or that the console's menu read from its card (ROOM_DO's disc report). Only what a console
 * said is kept and passed on; a pair it did not say stays unknown, and a player with an unknown disc is refused as
 * beside a helper. The list of known versions (p2_room_progs_table.h) only says how two pairs stand to each other.
 *
 * Bounds, where the helper keeps all: of each peer the picks of two games (a helper sends its pick for the game its
 * room has, before every D_ROOM); of our own card the reports of four games; of people the 16 last concerned.
 * No allocation, no globals, no clock. */
#ifndef P2_ROOM_VERS_H
#define P2_ROOM_VERS_H

#include <stddef.h>
#include <stdint.h>

#include "p2_iface.h"
#include "p2_room_wire.h"

#define P2_VERS_PEERS   20
#define P2_VERS_PEOPLE  16
#define P2_VERS_REPORTS 4
#define P2_VERS_PICKS   2
#define P2_D_DISC       26              /* game, the disc's own pair, its file's pair on the helper's host (0, 0) */
#define P2_D_PICK       29              /* game, status, pair */
#define P2_VERS_PICK_LEN 13
#define P2_VERS_WAIT_MS  10000u         /* PICK_WAIT_S: a player on its menu has this long to say its disc */
#define P2_VERS_MAX_MS   60000u         /* PICK_MAX_S: one who is not there yet, this long */
#define P2_VERS_RESEND_MS 5000u         /* DISC_RESEND_S */
#define P2_VERS_OLD_ROOMS 3             /* OLD_HOST_ROOMS, OLD_HOST_S */
#define P2_VERS_OLD_MS   4000u
#define P2_W_CANT_START 0x40            /* beside a ROOM row's status (h:124) */
#define P2_W_UPDATE     0x80

enum { P2_PK_OK, P2_PK_NO_STAMP, P2_PK_NO_CARD, P2_PK_NO_GAME, P2_PK_CANT, P2_PK_WAIT, P2_PK_BAD, P2_PK_NONE };
enum { P2_G_WAIT = -1, P2_G_BEHIND = 1, P2_G_HOST_BEHIND, P2_G_OTHER, P2_G_BAD, P2_G_NO_STAMP, P2_G_NO_CARD,
       P2_G_NO_GAME, P2_G_CANT, P2_G_SILENT, P2_G_OLD, P2_G_NO_HOST, P2_G_OLD_HOST, P2_G_PING };

typedef struct { uint32_t files, whole; } p2_sums_t;    /* files 0: none said */

typedef struct {                        /* what a peer's helper said (Peer.picks, .disc, .unpicked, .pick_sent) */
    uint8_t   hid[8];
    uint32_t  game[P2_VERS_PICKS];      /* the newest first; 0: none */
    p2_sums_t pair[P2_VERS_PICKS];
    uint32_t  disc_game;
    p2_sums_t disc;
    uint32_t  unpicked_game, unpicked_ms;
    uint32_t  sent_ms, disc_ms;         /* our pick, our disc: when last sent to it */
    uint16_t  sent_gen;                 /* the number our pick had when it was last sent to it, 0: never */
    uint8_t   status[P2_VERS_PICKS];
    uint8_t   unpicked_n, disc_gen;
} p2_vers_peer_t;

typedef struct {                        /* a player of our room, ours too */
    uint8_t   hid[8];
    uint32_t  since_ms, menu_ms, silent_ms;     /* waits[...]; the start's "silent" */
    p2_sums_t claim;                    /* host: its pick when the start went out */
    uint32_t  wrong_game, loaded_game;
    p2_sums_t wrong, loaded;
    uint8_t   used, waits, on_menu, over, silent, benched;
    int8_t    gated;                    /* the reason last said (Room.gated), 0: none */
} p2_vers_man_t;

typedef struct {
    const p2_links_if_t *links;
    uint32_t       cur_game;            /* the game of the start we are in, 0: none (Rooms.cur) */
    p2_vers_peer_t peer[P2_VERS_PEERS];
    p2_vers_man_t  man[P2_VERS_PEOPLE];
    uint32_t       waits_rid, waits_game;
    struct { uint32_t game; p2_sums_t pair; uint8_t status; } report[P2_VERS_REPORTS], pick;    /* pick: what `gen` numbers */
    p2_sums_t      claim, disc;
    uint32_t       disc_game, told_rid, told_game;
    uint16_t       gen;
    uint8_t        gen_disc, next_peer, next_man;
    uint8_t        has_claim, claim_status, menu_reports, next_report;
    int8_t         told_why;
} p2_vers_t;

void p2_vers_init(p2_vers_t *v, const p2_links_if_t *links);
int  p2_vers_listed(uint32_t game);             /* rows(): the helper checks this game's discs */
int  p2_vers_choice(uint32_t game);             /* its players may hold different room programs */

/* -- what our own console says -- */
/* The menu's disc report (status, game, the disc's 64-byte stamp: 69 bytes): 1 when our pick may have changed. */
int  p2_vers_report(p2_vers_t *v, const uint8_t *report);
void p2_vers_menu_silent(p2_vers_t *v);         /* an action of the menu that carries no report */
/* HELLO from a game's disc; files 0: it sent no checksums. 1: our pick is to be sent again. */
int  p2_vers_hello(p2_vers_t *v, uint32_t game, uint32_t files, uint32_t whole);
int  p2_vers_mine(p2_vers_t *v, uint32_t game, p2_sums_t *out);         /* my_pick: P2_PK_*, the pair with P2_PK_OK */
/* What a D_ROOM_REQ to a room with that game adds to its 6 bytes: 13, or 0. */
size_t p2_vers_trailer(p2_vers_t *v, uint32_t game, uint8_t out[P2_VERS_PICK_LEN]);

/* -- between helpers -- */
void p2_vers_on_pick(p2_vers_t *v, const uint8_t hid[8], const uint8_t *body, size_t n);
void p2_vers_on_disc(p2_vers_t *v, const uint8_t hid[8], const uint8_t *body, size_t n);
void p2_vers_gone(p2_vers_t *v, const uint8_t hid[8]);  /* the peer is no longer listed */
int  p2_vers_of(p2_vers_t *v, const uint8_t hid[8], uint32_t game, p2_sums_t *out);     /* pick_of */
/* Our pick for our room's game (r NULL: no room) to every helper that may judge by it, or to the one `to`;
 * again: whether or not it was just sent. */
void p2_vers_send(p2_vers_t *v, uint64_t now, const p2_room_t *r, const uint8_t *to, int again);
void p2_vers_send_disc(p2_vers_t *v, uint64_t now, const uint8_t hid[8], int again);    /* beside INFO, or at a change */

/* -- who may sit (r: our room, or the one asked for) -- */
int  p2_vers_gate(p2_vers_t *v, uint64_t now, const p2_room_t *r, const uint8_t hid[8]);        /* P2_G_*, 0: it may */
void p2_vers_no_answer(p2_vers_t *v, uint64_t now, const p2_room_t *r, const uint8_t hid[8]);
void p2_vers_tick(p2_vers_t *v, const p2_room_t *r);
int  p2_vers_host_old(p2_vers_t *v, uint64_t now, const uint8_t host[8], uint32_t game);        /* -1: not known yet */
void p2_vers_heard(p2_vers_t *v, uint64_t now, const uint8_t host[8], uint32_t game);
uint8_t p2_vers_status(p2_vers_t *v, uint64_t now, const p2_room_t *r, const uint8_t hid[8], int far);
                                                        /* status_bits; far: past the room's ping limit */

/* -- a start -- */
void p2_vers_begin(p2_vers_t *v, const p2_room_start_t *st);            /* host: it goes out */
void p2_vers_starting(p2_vers_t *v, uint32_t game, int hosting);        /* our console is in it */
void p2_vers_unstart(p2_vers_t *v);
void p2_vers_forget(p2_vers_t *v, const uint8_t *hid);                  /* NULL: everyone's */
int  p2_vers_sent(p2_vers_t *v, const uint8_t hid[8], uint32_t game, p2_sums_t *out);   /* the disc itself sent it */
int  p2_vers_held(p2_vers_t *v, uint32_t game, const uint8_t hid[8]);   /* play does not start with it */
p2_vers_man_t *p2_vers_man(p2_vers_t *v, const uint8_t hid[8], int make);

#endif
