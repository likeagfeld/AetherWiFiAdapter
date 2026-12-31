/* SPDX-License-Identifier: GPL-3.0-only
 * "Who is playing" on the Aether page: the report of the helper's live_status.py (live_report), for our own player
 * only, as one datagram to our server: "AB1 <token> <report>". The server's word, read when it is there: "AB1 T
 * <token>" (once more, with this token) or "AB1 K" (taken). Nothing waits for it and nothing is held but this struct.
 * Off unless the shell names a port. A secure request, as the helper makes it, has no room beside a game here. */
#ifndef AW_LIVE_H
#define AW_LIVE_H
#include <stddef.h>
#include <stdint.h>
#include "p2_core.h"

#define AW_LIVE_MIN_MS  5000u       /* no two are closer together, whatever changes (LIVE_MIN_S) */
#define AW_LIVE_KEEP_MS 60000u      /* unchanged: the page drops a player after 90 s (LIVE_KEEP_S) */
#define AW_LIVE_LOOK_MS 1000u
#define AW_LIVE_HEAD    21u         /* "AB1 ", the token's 16 digits, a space */
#define AW_LIVE_MAX     320u

typedef struct {
    char key[33];                   /* this start's, at random; empty: none yet. Never our helper id */
    char token[17];                 /* the server's; empty: none yet, sent as zeros */
    uint8_t said;                   /* one was sent */
    uint8_t told, gone;             /* the page has us; the last one said "gone" */
    uint8_t wait;                   /* AW_LIVE_ASKED.. */
    uint32_t ms, sum, sent, look;   /* when the last one was, and of what; how many; when it was last looked for a change */
    uint32_t taken;                 /* the server's "K"s */
} aw_live_t;

enum { AW_LIVE_NONE = 0, AW_LIVE_ASKED, AW_LIVE_AGAIN, AW_LIVE_LAST };     /* no word due; sent; to be sent once more; that was sent */

/* The report as JSON: its length, 0 outside the lobby. A name the page would refuse is left out, as the helper does. */
size_t aw_live_text(const p2_core_t *c, const char *key, char *out, size_t cap);
/* The length of a datagram due now, in out; 0: none. */
size_t aw_live_due(aw_live_t *l, const p2_core_t *c, uint32_t now_ms, char *out, size_t cap);
/* The helper ends: the "gone" to send at once; 0: the page does not have us. */
size_t aw_live_end(aw_live_t *l, char *out, size_t cap);
/* A datagram from the server. */
void aw_live_answer(aw_live_t *l, const uint8_t *d, size_t n);
#endif
