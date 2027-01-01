/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: our console's presence and what is held for it while it is away. The part of the
 * Links object of Rudger's helper (sbhelper.py at 369c47ca) that the console side decides: here or away, idle,
 * loading, returning from a game, reconnecting; how long its room, seat and place in the lobby are held; when the
 * lobby is left and joined again; and what INFO tells the peers of all that.
 *
 * Pure: times are passed in (microseconds). Leaving and joining the lobby are the peers' side's to carry out:
 * p2_away_tick says when, and has already counted us in or out. */
#ifndef P2_LOBBY_AWAY_H
#define P2_LOBBY_AWAY_H

#include <stdint.h>

#define P2_IDLE_US           120000000u    /* shown idle after this long untouched (IDLE_S, h:288) */
#define P2_IDLE_LEAVE_US     600000000u    /* and out of the lobby after this long, unless in a room (IDLE_LEAVE_S, h:289) */
#define P2_GONE_LEAVE_US     120000000u    /* a console away this long leaves the lobby (GONE_LEAVE_S, h:290) ... */
#define P2_LOAD_HOLD_US      240000000u    /* ... this long when it loads, returns from a game or reboots: its room,
                                              seat and start are held (LOAD_HOLD_S, h:299) */
#define P2_RECONNECT_SAY_US  8000000u      /* a held console is said to be reconnecting once away this long
                                              (RECONNECT_SAY_S, h:300) */
#define P2_RETURN_SAY_US     90000000u     /* ... on its way back from a game this long (RETURN_SAY_S, Rudger's 01631a75) */
#define P2_ABSENT_NEVER      0xFFFFu       /* INFO's absent seconds: never on the call yet (h:152) */

/* INFO's lobby flags and last byte, the bits decided here (L_*, h:149-151; X_*, h:153-158). */
#define P2_AWAY_L_LOBBY      0x01
#define P2_AWAY_L_PRESENT    0x02
#define P2_AWAY_L_IDLE       0x04
#define P2_AWAY_L_LOADING    0x08
#define P2_AWAY_L_LEFT       0x80
#define P2_AWAY_X_RETURNING    0x01
#define P2_AWAY_X_RECONNECTING 0x02

/* What p2_away_tick asks of the peers' side. */
enum { P2_AWAY_NOTHING = 0,
       P2_AWAY_JOIN,            /* join the lobby (Links.join_lobby, h:3452) */
       P2_AWAY_LEAVE_OFFLINE,   /* leave it (Links.leave_lobby, h:3471): the player went offline */
       P2_AWAY_LEAVE_IDLE,      /* ... idle for ten minutes, in no room */
       P2_AWAY_LEAVE_GONE };    /* ... our console has been away past its hold */

typedef struct {
    uint8_t  lobby_on, online, in_lobby, idle_left, gone_left;
    uint8_t  present, ever_present, reconnecting, returning;
    /* Written by the console's session, as the helper's does:
     *   loading       the console said LOADING (h:12822); over at its next HELLO (h:12953)
     *   bye           it said BYE on this call: its going away is meant (h:13074); cleared here when it is back
     *   slow_back     it is in a game (its GO, h:13145), or on a disc with no menu to go back to (h:12934)
     *   touch_counts  it can say that it was touched: version 4 up and not unattended (h:12951) */
    uint8_t  loading, bye, slow_back, touch_counts;
    uint8_t  playing;                   /* a relayed game runs, its console on the line or redialling (Links._playing) */
    uint64_t absent_since, returning_until, last_touch;
} p2_away_t;

void p2_away_init(p2_away_t *a, int lobby_on, uint64_t now);
/* Each returns 1 when what INFO says changed (the caller then has it sent). */
int  p2_away_present(p2_away_t *a, int on, uint64_t now);       /* Links.set_present, h:3396 */
int  p2_away_returning(p2_away_t *a, int on, uint64_t now);     /* Links.set_returning, h:3426 */
void p2_away_touch(p2_away_t *a, uint64_t now);                 /* Links.touch, h:3435 */
void p2_away_online(p2_away_t *a, int on);                      /* Links.set_online, h:3441 */
/* Every round: the returning hold's end (Links.tick, h:3283). Returns 1 when what INFO says changed. */
int  p2_away_expire(p2_away_t *a, uint64_t now);
/* The lobby's round, after it (Links._lobby_tick, h:3720-3743). ls_active: a lockstep game runs. in_room: we are
 * in a room. Returns a P2_AWAY_ action for the peers' side; on a LEAVE the rooms are left too (h:3475). */
int  p2_away_lobby(p2_away_t *a, uint64_t now, int ls_active, int in_room);

int      p2_away_held(const p2_away_t *a, int in_room);         /* Links.held_away, h:3413 */
uint64_t p2_away_hold_us(const p2_away_t *a, int in_room);      /* Links.away_hold_s, h:3417 */
int      p2_away_said(const p2_away_t *a, uint64_t now, int in_room);   /* Links.away_said, h:3421 */
uint16_t p2_away_absent(const p2_away_t *a, uint64_t now);      /* Links._absent_out, h:1683 */
uint8_t  p2_away_lflags(const p2_away_t *a, uint64_t now);      /* the bits above of Links._lflags, h:1671 */
uint8_t  p2_away_xflags(const p2_away_t *a, uint64_t now, int in_room);     /* the bits above of INFO's last byte */

#endif
