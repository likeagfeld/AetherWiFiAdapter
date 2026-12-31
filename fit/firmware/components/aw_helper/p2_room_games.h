/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the games a room knows by name: their seats, how they are played, the bytes of a
 * pad and the lockstep delay. From Rudger's helper (sbhelper.py at d96183dc): _room_game h:9160, game_seats
 * h:9168, game_members, seats_known; the rows themselves are the helper's (p2_room_games_table.h, written from it by a tool).
 * Pure: no allocation, no globals. */
#ifndef P2_ROOM_GAMES_H
#define P2_ROOM_GAMES_H

#include <stddef.h>
#include <stdint.h>

#define P2_K_RELAY    1         /* two seats through the relay (h:559) */
#define P2_K_LOCKSTEP 2
#define P2_ROOM_PEOPLE 16       /* ROOM_MEMBERS: people in a room whose game says no other number */

typedef struct {
    uint8_t     found;          /* the game has a row; else two seats through the relay, the rest as below */
    uint8_t     seats, kind, pad, delay;
    uint8_t     active;         /* the one player its game says competes plays its own pad at once (h:580) */
    uint8_t     members;        /* the most people in a room with it, watchers too (game_members) */
    uint8_t     known;          /* its seats are its own, not the default (seats_known) */
    const char *key;            /* the row's title, NULL without a row */
} p2_room_game_t;

/* A game by its match id, else by its title (any title that holds a row's, whatever the case; the rows known by
 * id alone are not found by title). title: ASCII, len bytes. */
void p2_room_game(const uint8_t *title, size_t len, uint32_t game, p2_room_game_t *out);

#endif
