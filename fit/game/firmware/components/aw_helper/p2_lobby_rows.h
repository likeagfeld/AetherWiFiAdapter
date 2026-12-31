/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the people list's rows, worked out here from what the peers' side knows of each
 * peer (p2_iface.h) as Rudger's helper does it (sbhelper.py: Links.shown, _row_where h:1774, status_of h:1892,
 * _state_row h:1924, shown_name h:1719, ping_ms and ping_stepped h:1648-1663). What a row says depends on the
 * console's version: before 5 one plain "where" and two yes/no bytes; from 5 the lobby's codes and flag bytes;
 * from 6 also "in a room" (the room's handle as the game), "offline" and "reconnecting".
 * p2_people_row() has the shape of p2_model_t.person, so p2_core can put it behind the lobby session. */
#ifndef P2_LOBBY_ROWS_H
#define P2_LOBBY_ROWS_H

#include "p2_iface.h"
#include "p2_lobby.h"

/* STATE's "where" (the helper's W_*) and the flag bytes of a version 5+ row. */
enum { P2_W_CONNECTING = 0, P2_W_SWITCHBOARD = 1, P2_W_PLAYING = 2, P2_W_WITH_OTHER = 3, P2_W_AWAY = 4,
       P2_W_LOST = 5, P2_W_GONE = 6, P2_W_SWITCHING = 7, P2_W_LOADING = 8, P2_W_IDLE = 9, P2_W_RETURNING = 10,
       P2_W_RECONNECTING = 11, P2_W_IN_ROOM = 12, P2_W_OFFLINE = 13 };
#define P2_R_ASKED       0x01
#define P2_R_PARTNER     0x02
#define P2_R_READY       0x04
#define P2_R_THEY_ASKED  0x01
#define P2_R_DECLINED    0x02
#define P2_R_THEY_READY  0x04
#define P2_L_IDLE        0x04           /* INFO's lobby flags (L_*, h:149-151) */
#define P2_L_LOADING     0x08
#define P2_L_LEFT        0x80
#define P2_X_RETURNING   0x01           /* INFO's last byte (X_*, h:153-158) */
#define P2_X_VIA         0x40           /* it plays a living seat's pads that the lockstep host passes on */
#define P2_X_RECONNECTING 0x02
#define P2_X_NO_MEMORY   0x80           /* its helper (an adapter) has no memory for the game of the room it is in */
#define P2_AWAY_GRACE_S  30             /* a console off the call reads Reconnecting this long, then Offline (h:119) */
#define P2_PING_UNKNOWN  0xFFFF

/* What the rooms know of a player, for a version 6+ row (the rooms' part of status_of, h:1915-1922). */
typedef struct {
    uint8_t  handle;                    /* its room's ROOMS handle */
    uint32_t game;                      /* its room's game */
    uint8_t  has_start;                 /* the room has a start; then: */
    uint8_t  phase;                     /* the room's PH_*: 0 idle, 1 loading, 2 the host decides, 3 playing */
    uint8_t  included;                  /* the player is among the start's players or watchers */
    uint8_t  played;                    /* the player was seen in that start's game (Links.played, h:1886) */
    uint32_t start_game;
    uint32_t rid;                       /* the room, for p2_rooms_view_t.handle */
} p2_room_fact_t;

typedef struct {
    void *ctx;
    int (*room_of)(void *ctx, const uint8_t hid[P2_HID], p2_room_fact_t *out);     /* 0: in no open room */
    /* the other seat of a relay game our room started (Rooms.mate, h:8962): 1 and its id, or 0 */
    int (*mate)(void *ctx, uint8_t hid[P2_HID]);
    /* NULL, or the handle of the room rid: asked only when a player is shown in that room, as the helper gives
     * a room its handle when it is first shown (Rooms.handle, h:9138); then p2_room_fact_t.handle is not read. */
    uint8_t (*handle)(void *ctx, uint32_t rid);
} p2_rooms_view_t;

/* Kept per peer for as long as the adapter runs, as the helper keeps them for its session: how many bytes of its
 * id are shown after a name that another player has too (once given, kept), and the ping step last shown (held
 * near a step's edge). The caller gives the room: as many entries as the peers' side can hold peers, and nothing
 * differs from the helper while a peer stays in that table. An entry of a peer no longer there is reused first. */
typedef struct {
    uint8_t hid[P2_HID];
    uint8_t used;
    uint8_t sfx;                        /* id bytes shown, 1..3; 0 none */
    uint8_t step;                       /* index into the ping steps; FF none */
} p2_shown_t;

typedef struct {
    p2_shown_t *e;
    size_t      cap;
} p2_people_t;

void p2_people_init(p2_people_t *t, p2_shown_t *e, size_t cap);

/* Row i (0-based) of the people that console is shown (Links.shown and _state_row): 1, or 0 past the end.
 * ping_step is worked out, and the step kept, only for a roster console that reads pings, as in the helper. */
int p2_people_row(p2_people_t *t, const p2_links_if_t *links, const p2_rooms_view_t *rooms, const p2_view_t *v,
                  unsigned i, uint64_t now_us, p2_person_t *out);

/* Where a player is, as a version 6+ console is shown it (Links.status_of): our own id, a peer's or anyone's. */
void p2_people_status(const p2_links_if_t *links, const p2_rooms_view_t *rooms, const uint8_t hid[P2_HID],
                      int switching, uint8_t *where, uint32_t *game);

/* A peer's name as shown (Links.shown_name): n bytes into out[12]. */
size_t p2_people_name(p2_people_t *t, const p2_links_if_t *links, const p2_peer_t *p, uint8_t out[12]);

/* The idx of the peer our player is paired with (Links.partner_peer, h:1983), 0 none; STATE's lobby state
 * (Links.lobby_state, h:1941). */
uint8_t p2_people_partner(const p2_links_if_t *links, const p2_rooms_view_t *rooms);
uint8_t p2_people_lobby_state(const p2_self_t *me);

#endif
