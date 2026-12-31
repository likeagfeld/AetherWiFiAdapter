/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the console's connection to the built-in helper. The rules Rudger gave for the
 * adapter (likeagfeld/Aether issue 15, comment 8050378912 of 2026-12-24, point 2), each also a line of his helper
 * (sbhelper.py at 369c47ca):
 *   - one console per helper; a new connection replaces the old one (so a door asks for a greeting and a key
 *     before it connects, and never replaces a console that is on: that is the door's part, not this file's);
 *   - a connection that drops ends the game for that player;
 *   - menu replies are not paced, up to 260 bytes at once: about 512 bytes of buffer toward the console;
 *   - game bytes go out at most 16 per 25 ms;
 *   - in a game, 1.5 s of silence from a console whose hook keeps alive counts as a reset, 6 s while its last
 *     packet said it waits.
 * No allocation, no globals, no clock: times are the caller's, in microseconds. */
#ifndef AEL_CON_H
#define AEL_CON_H

#include <stddef.h>
#include <stdint.h>

#define AEL_CON_BUF           512        /* bytes held for the console (8050378912) */
#define AEL_CON_MENU_BURST    260        /* a menu reply's most, sent at once (8050378912; AEL_FRAME_MAX is 263) */
#define AEL_CON_GAME_BYTES    16         /* game bytes in any window (8050378912; LS_FIFO, h:358) */
#define AEL_CON_GAME_WIN_US   25000u     /* ... of this length (8050378912; LS_FIFO_WIN_S = 1.5 fields, h:359) */
#define AEL_CON_QUIET_US      1500000u   /* silence that is a reset (8050378912; LS_QUIET_S, h:365) */
#define AEL_CON_QUIET_WAIT_US 6000000u   /* ... while the console waits (8050378912; LS_QUIET_WAIT_S, h:370) */

#define AEL_CON_REPLACED   1             /* attach: another connection was on; the caller closes it */
#define AEL_CON_GAME_ENDED 2             /* attach, detach: it was in a game, which is over for this player */

typedef struct {
    uint8_t  buf[AEL_CON_BUF];
    uint16_t head, len;                  /* a ring: len bytes from head */
    uint16_t plain;                      /* of them, the first this many are menu bytes (not paced) */
    uint8_t  on, game, keepalive, waiting;
    uint32_t conn;                       /* the caller's name for the connection that is on */
    uint64_t last_rx;
    uint8_t  win_n;                      /* game bytes sent within the window: when, how many */
    uint8_t  win_bytes[AEL_CON_GAME_BYTES];
    uint64_t win_t[AEL_CON_GAME_BYTES];
} ael_con_t;

void ael_con_init(ael_con_t *c);

/* A console connected. Whatever was on is replaced: its queued bytes and its game are gone. Returns
 * AEL_CON_REPLACED and AEL_CON_GAME_ENDED as they apply. */
int  ael_con_attach(ael_con_t *c, uint32_t conn, uint64_t now_us);
/* That connection dropped. One that was replaced earlier changes nothing (0). */
int  ael_con_detach(ael_con_t *c, uint32_t conn);

void ael_con_heard(ael_con_t *c, uint64_t now_us);          /* bytes came from the console */
void ael_con_game(ael_con_t *c, int on, uint64_t now_us);   /* the call went to the game's stream, or back */
void ael_con_keepalive(ael_con_t *c);                       /* its hook showed that it keeps alive */
void ael_con_waiting(ael_con_t *c, int on);                 /* its last packet said it waits (or no longer) */
/* 1: in a game, a console that keeps alive has been silent for the limit: it was reset. */
int  ael_con_quiet(const ael_con_t *c, uint64_t now_us);

/* Bytes for the console, in order. All of them or none: n, or 0 when they do not fit or nobody is on.
 * paced: game bytes. Menu bytes put behind game bytes still waiting go out at the game's pace too. */
size_t ael_con_put(ael_con_t *c, const uint8_t *data, size_t n, int paced);
/* What may go to the console now, cap bytes at most (one exchange of the cable carries 16). */
size_t ael_con_take(ael_con_t *c, uint64_t now_us, uint8_t *out, size_t cap);
/* Microseconds until ael_con_take can give a byte: 0 now, UINT64_MAX with nothing queued. */
uint64_t ael_con_due(const ael_con_t *c, uint64_t now_us);

#endif
