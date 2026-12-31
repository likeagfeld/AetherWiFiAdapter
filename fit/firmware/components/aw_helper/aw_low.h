/* SPDX-License-Identifier: GPL-3.0-only
 * Measuring images: the free memory's true low point, looked at after every allocation, for each phase. The heap's own
 * figure adds up every region's lowest, reached at different times, and samples once a second miss what lasts a moment. */
#ifndef AW_LOW_H
#define AW_LOW_H
#include <stddef.h>
#include <stdint.h>

enum { AW_LOW_START = 0, AW_LOW_ALONE, AW_LOW_LOBBY, AW_LOW_READY, AW_LOW_GAME, AW_LOW_AFTER, AW_LOW_PHASES };
#define AW_LOW_LAST 16u         /* the allocations up to the low point */

typedef struct { uint32_t size, ms; char who[8]; } aw_low_take_t;
typedef struct {
    struct { uint32_t low, ms, size; char who[8]; } at[AW_LOW_PHASES];      /* low 0xFFFFFFFF: nothing was taken in it */
    aw_low_take_t ring[AW_LOW_LAST], last[AW_LOW_LAST];     /* the newest; those up to the lowest point of all since a game's block was taken */
    uint32_t n, last_n, game_low;
    uint32_t fails, fail_size, fail_ms, fail_free, fail_piece;  /* refused: how many; the largest one, when, and what was free then */
    char fail_who[8];
    uint8_t fail_phase, was_game;
} aw_low_t;

void aw_low_init(aw_low_t *l);
/* made: the helper is there; lent: a game's block is held; game: it runs */
int  aw_low_phase(aw_low_t *l, int net, int made, int lent, int game);
void aw_low_took(aw_low_t *l, int phase, uint32_t free_now, uint32_t size, uint32_t ms, const char *who);
void aw_low_refused(aw_low_t *l, int phase, uint32_t free_now, uint32_t piece, uint32_t size, uint32_t ms, const char *who);
/* As JSON, an object without a leading comma; its length, 0: cap is too small. */
size_t aw_low_text(const aw_low_t *l, char *out, size_t cap);
#endif
