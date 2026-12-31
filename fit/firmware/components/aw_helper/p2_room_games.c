/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the games a room knows by name. See p2_room_games.h. */
#include <string.h>

#include "p2_room_games.h"
#include "p2_room_games_table.h"

#define N_ROWS (sizeof(ROWS) / sizeof(ROWS[0]))
#define N_IDS  (sizeof(IDS) / sizeof(IDS[0]))

static uint8_t upper(uint8_t c) { return c >= 'a' && c <= 'z' ? (uint8_t)(c - 32) : c; }

/* key (upper case) stands somewhere in title, whatever title's case */
static int holds(const uint8_t *title, size_t len, const char *key)
{
    size_t kn = strlen(key), i, j;
    if (kn > len) return 0;
    for (i = 0; i + kn <= len; i++) {
        for (j = 0; j < kn && upper(title[i + j]) == (uint8_t)key[j]; j++) {}
        if (j == kn) return 1;
    }
    return 0;
}

void p2_room_game(const uint8_t *title, size_t len, uint32_t game, p2_room_game_t *out)
{
    size_t lo = 0, hi = N_IDS, row = N_ROWS, i;
    uint8_t id_pad = 0, id_seats = 0;
    while (lo < hi) {                   /* by its match id */
        size_t mid = lo + (hi - lo) / 2;
        if (IDS[mid].id == game) {
            row = IDS[mid].row;
            id_pad = IDS[mid].pad;
            id_seats = IDS[mid].seats;
            break;
        }
        if (IDS[mid].id < game) lo = mid + 1;
        else hi = mid;
    }
    for (i = 0; row == N_ROWS && i < N_ROWS; i++) {     /* else the first row whose title the game's holds */
        if (!ROWS[i].id_only && holds(title, len, ROWS[i].key)) row = i;
    }
    if (row == N_ROWS) {                /* every other game: two seats through the relay (h:9172) */
        for (i = 0; i < sizeof(RELAY_IDS) / sizeof(RELAY_IDS[0]) && RELAY_IDS[i] != game; i++) {}
        out->known = i < sizeof(RELAY_IDS) / sizeof(RELAY_IDS[0]);
        out->members = P2_ROOM_PEOPLE;
        out->found = 0;
        out->seats = 2;
        out->kind = P2_K_RELAY;
        out->pad = 1;
        out->delay = 0;
        out->active = 0;
        out->key = NULL;
        return;
    }
    out->found = 1;
    out->known = 1;
    out->members = ROWS[row].members;
    out->seats = id_seats ? id_seats : ROWS[row].seats;
    out->kind = ROWS[row].kind;
    out->pad = id_pad ? id_pad : ROWS[row].pad;
    out->delay = ROWS[row].delay;
    out->active = ROWS[row].active;
    out->key = ROWS[row].key;
}
