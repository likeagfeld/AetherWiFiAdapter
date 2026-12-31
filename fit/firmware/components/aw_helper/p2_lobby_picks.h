/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the pick list, the rows GAMES? gives a lobby console (Rudger's helper, sbhelper.py
 * at d1e8b425a: Helper.pick_list h:13086, Helper.room_rows h:13064, pick_rows h:11783, Generations h:11470).
 * Alone: the card's list, each game here and playable. In a room: every game we or a member list, ours first.
 * With a partner: both sides' games, those both have first.
 * Pure C99: no allocation, no globals; the rows are built into the caller's array, in the helper's order. A list
 * of more games than the array holds ends there (its first rows are still the helper's first rows).
 * The generation moves on when the list changes; the list is known again by a 32-bit sum of its rows, where the
 * helper keeps the rows themselves: two lists of one sum would keep one generation. */
#ifndef P2_LOBBY_PICKS_H
#define P2_LOBBY_PICKS_H

#include <stddef.h>
#include <stdint.h>

#define P2_PICK_TITLE 24                /* TITLE_MAX */
enum { P2_PICKS_ALONE = 0, P2_PICKS_ROOM = 1, P2_PICKS_PAIR = 2 };
enum { P2_PICK_HERE = 0x01, P2_PICK_THEIRS = 0x02, P2_PICK_PLAYABLE = 0x04, P2_PICK_OTHER_VERSION = 0x08 };  /* h:258 */

typedef struct {
    uint32_t id;
    uint8_t  flags;                     /* P2_GAME_ bits */
    uint8_t  title_len, title[P2_PICK_TITLE];   /* a byte of the card's nobody could read is FF: it sorts last */
} p2_pick_t;

typedef struct {
    void *ctx;
    /* our side's game i, from 0: the card's list in its order (by title, then id); a console with no list: the
     * disc in its drive, if any, when in a room or with a partner, and nothing when alone. 0: no such game. */
    int (*mine)(void *ctx, unsigned i, p2_pick_t *out);
    /* the others' game i, from 0, in the order the helper meets them. A room: each member's list as that helper
     * sent it (Peer.games), member by member in the room's order. A partner: what its console can load
     * (Links.peer_games). 0: no such game. */
    int (*theirs)(void *ctx, unsigned i, p2_pick_t *out);
    /* a room: P2_PICK_HERE we have it, _THEIRS another member has it, _PLAYABLE every member that counts has it */
    uint8_t (*room_flags)(void *ctx, uint32_t game);
} p2_picks_src_t;

/* The list for mode (P2_PICKS_), into rows[cap]; the number of rows. */
unsigned p2_picks_build(int mode, const p2_picks_src_t *src, p2_pick_t *rows, unsigned cap);

typedef struct {
    uint8_t  has, gen;
    uint32_t sum;
} p2_picks_gen_t;                       /* zero it at a console's first HELLO of a helper's life */

/* The list's generation (Generations, key "pick"): `first` (1..255, drawn by the caller) for the first list seen,
 * one on (255 wraps to 1) when the list or whose it is changed. who: a partner's index, else 0. */
uint8_t p2_picks_gen(p2_picks_gen_t *g, int mode, unsigned who, const p2_pick_t *rows, unsigned n, uint8_t first);

/* GAMES for GAMES? start (GameShelf.page, h:11761): gen, flags, total, start, n, then n rows that fit in
 * cap bytes (the frame's body, AEL_MAX_BODY). The body's length. */
size_t p2_picks_page(const p2_pick_t *rows, unsigned n, uint8_t gen, int busy, unsigned start, uint8_t *out, size_t cap);

#endif
