/* SPDX-License-Identifier: GPL-3.0-only
 * See aw_low.h. */
#include "aw_low.h"
#include <stdio.h>
#include <string.h>

void aw_low_init(aw_low_t *l)
{
    memset(l, 0, sizeof(*l));
    for (unsigned i = 0; i < AW_LOW_PHASES; i++) {
        l->at[i].low = UINT32_MAX;
    }
    l->game_low = UINT32_MAX;
}

int aw_low_phase(aw_low_t *l, int net, int made, int lent, int game)
{
    if (!lent) {
        l->was_game = 0;
        return !net ? AW_LOW_START : made ? AW_LOW_LOBBY : AW_LOW_ALONE;
    }
    if (game) {
        l->was_game = 1;
        return AW_LOW_GAME;
    }
    return l->was_game ? AW_LOW_AFTER : AW_LOW_READY;
}

static void named(char to[8], const char *who)
{
    unsigned i = 0;

    for (; i < 7 && who[i] != 0; i++) {
        to[i] = who[i] < ' ' || who[i] > '~' || who[i] == '"' || who[i] == '\\' ? '?' : who[i];
    }
    memset(to + i, 0, 8u - i);
}

void aw_low_took(aw_low_t *l, int phase, uint32_t free_now, uint32_t size, uint32_t ms, const char *who)
{
    aw_low_take_t *r = &l->ring[l->n % AW_LOW_LAST];

    r->size = size;
    r->ms = ms;
    named(r->who, who);
    l->n++;
    if (free_now < l->at[phase].low) {
        l->at[phase].low = free_now;
        l->at[phase].ms = ms;
        l->at[phase].size = size;
        memcpy(l->at[phase].who, r->who, sizeof(r->who));
    }
    if (phase >= AW_LOW_READY && free_now < l->game_low) {
        l->game_low = free_now;
        l->last_n = l->n < AW_LOW_LAST ? l->n : AW_LOW_LAST;
        for (unsigned i = 0; i < l->last_n; i++) {
            l->last[i] = l->ring[(l->n - l->last_n + i) % AW_LOW_LAST];
        }
    }
}

void aw_low_refused(aw_low_t *l, int phase, uint32_t free_now, uint32_t piece, uint32_t size, uint32_t ms, const char *who)
{
    l->fails++;
    if (size > l->fail_size) {
        l->fail_size = size;
        l->fail_ms = ms;
        l->fail_free = free_now;
        l->fail_piece = piece;
        l->fail_phase = (uint8_t)phase;
        named(l->fail_who, who);
    }
}

size_t aw_low_text(const aw_low_t *l, char *out, size_t cap)
{
    static const char *const NAME[AW_LOW_PHASES] = { "start", "alone", "lobby", "ready", "game", "after" };
    size_t k = 0;
#define PUT(...) do { int w_ = snprintf(out + k, cap - k, __VA_ARGS__); if (w_ < 0 || (size_t)w_ >= cap - k) { return 0; } k += (size_t)w_; } while (0)

    PUT("{");
    for (unsigned i = 0; i < AW_LOW_PHASES; i++) {
        if (l->at[i].low == UINT32_MAX) {
            PUT("\"%s\":null,", NAME[i]);
        } else {
            PUT("\"%s\":[%lu,%lu,%lu,\"%s\"],", NAME[i], (unsigned long)l->at[i].low, (unsigned long)l->at[i].ms, (unsigned long)l->at[i].size, l->at[i].who);
        }
    }
    PUT("\"refused\":[%lu,%lu,%lu,%lu,%lu,\"%s\",%u],\"up_to_low\":[", (unsigned long)l->fails, (unsigned long)l->fail_size, (unsigned long)l->fail_ms,
        (unsigned long)l->fail_free, (unsigned long)l->fail_piece, l->fail_who, l->fail_phase);
    for (unsigned i = 0; i < l->last_n; i++) {
        PUT("%s[%lu,%lu,\"%s\"]", i ? "," : "", (unsigned long)l->last[i].size, (unsigned long)l->last[i].ms, l->last[i].who);
    }
    PUT("]}");
    return k;
#undef PUT
}
