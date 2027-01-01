/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: what the last two classic calls did, for the page: when each step came, who ended it, and
 * the first and last bytes each way. aw_shell feeds it; it changes nothing in a call. No player's address, no full number. */
#ifndef AW_CALLS_H
#define AW_CALLS_H

#include <stddef.h>
#include <stdint.h>
#include "aw_call.h"

#define AW_CALLS_KEPT  2u
#define AW_CALLS_BYTES 32u
#define AW_CALLS_LAST  64u     /* a menu's packet is about 70 bytes: enough of the last one to say where the talk stood */
#define AW_CALLS_MARKS 8u

typedef struct {                    /* one direction */
    uint32_t bytes, pieces, last_at;
    uint8_t n, marks;
    uint8_t b[AW_CALLS_BYTES];      /* the first ones */
    uint8_t last[AW_CALLS_LAST];    /* the last ones: a ring, the next goes to bytes % AW_CALLS_LAST */
    uint8_t len[AW_CALLS_MARKS];    /* the first pieces' lengths ... */
    uint32_t at[AW_CALLS_MARKS];    /* ... and times, ms after the dial */
} aw_calls_way_t;

typedef struct {
    uint32_t no;                    /* 1: the first call since the power came on; 0: no call */
    uint32_t dial_ms;               /* on the adapter's clock; every time below: ms after it, 0: it did not come */
    uint32_t match, ring, connect, over, no_carrier;
    uint32_t held;                  /* bytes from the other player already there when the console was told CONNECT */
    uint32_t lost;                  /* from the other player, no room */
    uint32_t gaps, rescued, pings_lost;     /* aw_call.h's: chunks that never came, that came with a later packet; */
    int32_t ping;                           /* and the last answer's way there and back, -1: none */
    uint32_t refused, refused_most, never_out;      /* packets the network did not take, most in a row, our chunks that never went out */
    int32_t refused_why;                            /* the last refusal's errno */
    uint32_t stuck_most;            /* the longest time none was taken, ms */
    uint32_t dropped, dropped0;     /* the console's bytes the full queue to the network did not take: lost for good */
    uint32_t queue_most;            /* the most that ever waited there, looked at once a step */
    uint32_t calls;                 /* the modem's count at this dial */
    uint32_t rings0, connects0, no_carriers0, lost0;
    uint8_t waiting, room, end, how;
    aw_calls_way_t up, down;        /* from the console, to the console */
} aw_calls_one_t;

/* The bytes waiting in the adapter at each visit, over the last minute of the last call that had a match, in pieces of 10 s (the last
 * one shorter). Filled beside the visits, from the modem's counts. */
#define AW_CALLS_CUTS   6u
#define AW_CALLS_CUT_MS 10000u
typedef struct {
    uint32_t no, from_ms, n;        /* the call; when the piece being filled began; pieces closed */
    uint32_t was[2][AW_MODEM_WAITS];
    uint16_t cut[AW_CALLS_CUTS][2][AW_MODEM_WAITS];
} aw_calls_waits_t;

/* The last dials to a room, also those that made no call of their own (the same number again while the call before still waits). `said`:
 * the matchmaker's answers in their order, the first ones: w on the list, - nobody (yet), + the other player, t off the list, x no good answer. */
#define AW_CALLS_DIALS 16u
#define AW_CALLS_SAID  12u
typedef struct {
    uint32_t calls, at_ms;          /* the modem's count at this dial, 0: no dial; on the adapter's clock */
    uint32_t word, over;            /* ms after it: the console's first word or its giving up; the call's end. 0: it did not come */
    uint32_t rings0, connects0, no_carriers0;
    uint16_t asks, bad;             /* questions; the last answer that was no good: its HTTP status, 0: none came */
    uint8_t waiting, room, end;
    char what;                      /* `word`: R RING, C CONNECT, N NO CARRIER, b the console took it back */
    char said[AW_CALLS_SAID];
} aw_calls_dial_t;

typedef struct {
    aw_calls_one_t one[AW_CALLS_KEPT];
    aw_calls_waits_t waits;
    aw_calls_dial_t dial[AW_CALLS_DIALS];
    uint32_t dials;
    uint32_t n;                     /* calls since the start */
} aw_calls_t;

/* aw_call.h's tap */
void aw_calls_tap(aw_calls_t *r, const aw_call_t *c, const aw_modem_t *m, uint32_t now_ms, int what, const uint8_t *d, unsigned n);
/* After every step: the words the modem said meanwhile. */
void aw_calls_look(aw_calls_t *r, const aw_modem_t *m, uint32_t now_ms);
/* The call `back` calls ago (0: the last) as a JSON object. Its length; 0: there is none, or no room. */
/* "wait_down" (for the console) and "wait_up": the middle and the most of the minute, then every 10 s, oldest first: visits, least,
 * middle, most. Counted in steps 0, 1, 2-3, 4-7, 8-15 ...: the least is its step's low end, middle and most the high end. */
#define AW_CALLS_TEXT 2100u
size_t aw_calls_text(const aw_calls_t *r, unsigned back, char *out, size_t cap);
/* A dial the modem took: aw_shell tells it, for the call module does not see each. Numbers that name no room are left out. */
void aw_calls_dial(aw_calls_t *r, const aw_modem_t *m, uint32_t now_ms);
/* The dial `back` dials ago as a JSON object; as aw_calls_text. */
#define AW_CALLS_DIAL_TEXT 200u
size_t aw_calls_dial_text(const aw_calls_t *r, unsigned back, char *out, size_t cap);

#endif
