/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: a room as its host sends it, and the D_ROOM datagram's body. From Rudger's helper
 * (sbhelper.py at 369c47ca): class Room h:8770, room_pack h:8834, room_unpack h:8860.
 *
 * The record holds what a host that keeps the helper's own rules can send: 12 seats (ROOM_SEATS_MAX h:544), 16
 * members (the join's limit, h:9833), 16 invites (h:10297), and 16 of each list that holds members only: the
 * requests (h:9879, h:9703), the wait line (h:9298) and a start's watchers (h:9712). Of the ready, a host may
 * list more: one that took the room over keeps the old host's (h:10133); past 16 the members' are kept, which
 * is all a player is shown. The helper itself reads whatever a 2,048-byte datagram holds; a body with more than
 * the record holds is answered P2_ROOM_BIG, which a host that keeps those rules does not send.
 *
 * Pure: no allocation, no globals; times are passed in (microseconds). */
#ifndef P2_ROOM_WIRE_H
#define P2_ROOM_WIRE_H

#include <stddef.h>
#include <stdint.h>

#define P2_RW_HID        8
#define P2_ROOM_SEATS    12
#define P2_ROOM_MEMBERS  16
#define P2_ROOM_TITLE    24             /* TITLE_MAX, h:245 */
#define P2_ROOM_NAME     12
#define P2_ROOM_NEWS     40             /* NEWS_MAX, h:550 */
#define P2_ROOM_BODY_MAX 1361           /* the largest body the record packs to: every list and text full */

#define P2_RF_PRIVATE 0x01              /* the flags byte of the body (h:639) */
#define P2_RF_PLAYING 0x02
#define P2_RF_CLOSED  0x20
enum { P2_PH_IDLE = 0, P2_PH_LOADING, P2_PH_WAITING, P2_PH_PLAYING };      /* h:666 */
#define P2_DM_MODES   4                 /* the delay modes: adaptive, fixed, breaks, edge (h:457) */
#define P2_DM_PER_PLAYER 3             /* edge: p2_ls.h's P2_DM_EDGE */

#define P2_ROOM_OK    0
#define P2_ROOM_CUT   (-1)              /* cut short or not a room: the helper's None */
#define P2_ROOM_BIG   (-2)              /* more than the record holds */

typedef struct {
    uint8_t hid[P2_RW_HID];
    uint8_t flags, pads;                /* M_ bits (h:640); the pads on that console */
    uint8_t name_len, name[P2_ROOM_NAME];
} p2_member_t;

typedef struct {
    uint8_t hid[P2_RW_HID];             /* all zero: nobody */
    uint8_t v;                          /* a seat's pad on that console; a request's seat */
} p2_seat_t;

typedef struct p2_room_start {
    uint32_t stamp, sid, game;          /* stamp 0: no start */
    uint8_t  kind, delay, pad, go;
    uint8_t  lshost[P2_RW_HID];
    uint8_t  n_plays, n_watchers;
    uint8_t  plays[P2_ROOM_SEATS][P2_RW_HID];       /* all zero: an empty seat */
    uint8_t  watchers[P2_ROOM_MEMBERS][P2_RW_HID];
} p2_room_start_t;

typedef struct {
    uint32_t rid, ver;
    uint8_t  host[P2_RW_HID];
    uint8_t  is_private, playing, closed;
    uint32_t game;
    uint8_t  title_len, title[P2_ROOM_TITLE];
    uint8_t  n_seats, n_members, n_invites, n_requests, n_line, n_ready;
    p2_seat_t   seats[P2_ROOM_SEATS];
    p2_member_t members[P2_ROOM_MEMBERS];           /* join order */
    uint8_t     invites[P2_ROOM_MEMBERS][P2_RW_HID];
    p2_seat_t   requests[P2_ROOM_MEMBERS];
    p2_room_start_t start;
    uint8_t  phase, dmode;
    uint8_t  ping10;                    /* who is further from the host than that takes no seat, in 10 ms; 0: no limit */
    uint8_t  has_deadline, has_expires, has_count;
    uint64_t deadline, expires, count_end;          /* when the host is asked about the missing; when the start
                                                       lapses; when the Start countdown ends */
    uint8_t  news_seq, news_len, news[P2_ROOM_NEWS];
    uint32_t ended;                     /* the start stamp the host ended by hand */
    uint8_t  line[P2_ROOM_MEMBERS][P2_RW_HID];      /* the wait line, longest waiting first */
    uint8_t  ready[P2_ROOM_MEMBERS][P2_RW_HID];
} p2_room_t;

/* The body of D_ROOM for r at `now`. Returns its length, or 0 when cap is too small (P2_ROOM_BODY_MAX never is). */
/* ms until r's Start countdown ends: 0 none runs, else 1..65535, 1 once it is due (count_ms, h:8823). */
unsigned p2_room_count_ms(const p2_room_t *r, uint64_t now);
size_t p2_room_pack(const p2_room_t *r, uint64_t now, uint8_t *out, size_t cap);
/* A room from a D_ROOM body received at `now`: P2_ROOM_OK, P2_ROOM_CUT or P2_ROOM_BIG. */
int    p2_room_unpack(p2_room_t *r, const uint8_t *body, size_t n, uint64_t now);

#endif
