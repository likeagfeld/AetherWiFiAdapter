/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the bodies of the datagrams a link itself needs (Rudger's helper, sbhelper.py:
 * _info / _on_info, _send_intro / _on_intro, _bye), and the address classes its rules ask for.
 *   INFO   seq u32 | where | game u32 | epoch u32 | name len+<=12 | title len+<=24 | R | ready id[R] | partner id |
 *          pick u32 | lflags | absent u16 | public ip[4] | ask id | want u32 | want_t u32 | games gen | M |
 *          members id[M] | stamp u32 | echo u32 | hold u16 | xflags | public port u16 |
 *          how its console is connected (P2_CONN_) | its console's line there and back in 4 ms, rounded up, 0 not known
 *   INTRO  salt[8] | masked token[32] | ip[4] | port u16 | name len+<=12
 *   BYE    reason
 * All numbers big-endian. Pure C: no allocation, no clock. A parsed body points into the datagram it was read from. */
#ifndef P2_BODY_H
#define P2_BODY_H
#include <stddef.h>
#include <stdint.h>

#define P2_HID 8
#define P2_NAME_MAX 12
#define P2_TITLE_MAX 24
#define P2_MEMBERS_MAX 40            /* what a helper sends at most: 20 linked and 20 it hung up on */
#define P2_INFO_MAX 432              /* the longest INFO body with one ready id, as the helper sends at most */

#define P2_D_INFO 2
#define P2_D_INTRO 3
#define P2_D_BYE 5
#define P2_BYE_HANGUP 0
#define P2_BYE_STOPPING 1

/* INFO lobby flags and the last byte's */
#define P2_L_LOBBY 0x01
#define P2_L_PRESENT 0x02
#define P2_L_IDLE 0x04
#define P2_L_LOADING 0x08
#define P2_L_PLAIN 0x10
#define P2_L_FULL 0x20
#define P2_L_ROOMS 0x40
#define P2_L_LEFT 0x80
#define P2_ABSENT_NEVER 0xFFFFu
#define P2_CONN_WIFI 2               /* CONN_WIFI (h:167): this adapter's own word */

typedef struct {
    uint32_t seq;
    uint8_t  where;
    uint32_t game, epoch;
    uint8_t  name_len, title_len;
    const uint8_t *name, *title;
    uint8_t  n_ready;                /* ids at ready */
    const uint8_t *ready;
    uint8_t  partner[P2_HID];        /* zeros when the body ends before it */
    uint32_t pick;
    uint8_t  has_lobby;              /* the lobby fields were there (a helper of version 6 or later) */
    uint8_t  lflags;
    uint16_t absent;
    uint8_t  ext_ip[4];
    uint8_t  ask[P2_HID];
    uint32_t want, want_t;
    uint8_t  games_gen;
    uint8_t  n_members;
    const uint8_t *members;
    uint8_t  has_stamp;
    uint32_t stamp, echo;
    uint16_t hold;
    uint8_t  xflags;
    uint16_t ext_port;
    uint8_t  conn, line4;            /* 0 from an older helper */
} p2_info_t;

/* 1: a body the helper's _on_info takes (o filled; an older, shorter body leaves has_lobby or has_stamp 0).
 * 0: one it drops whole. Bytes after the last field are ignored, as there. */
int p2_info_parse(const uint8_t *b, size_t n, p2_info_t *o);
/* The whole body as the helper sends it. Returns its length, -1 when it would pass cap or a length is over its
 * field's limit (name 12, title 24, members 40). */
int p2_info_build(const p2_info_t *i, uint8_t *out, size_t cap);

typedef struct {
    uint8_t  salt[8], masked[32], ip[4];
    uint16_t port;
    uint8_t  name_len;
    const uint8_t *name;
} p2_intro_t;

int p2_intro_parse(const uint8_t *b, size_t n, p2_intro_t *o);     /* 1, or 0 for what _on_intro drops unread */
int p2_intro_build(const p2_intro_t *i, uint8_t *out, size_t cap);  /* its length (47 + name), or -1 */

/* Python's ipaddress on the reference's Python (3.10), for IPv4: what the helper's _private, _lan, _global and
 * _helper_addr answer. */
int p2_ip_private(const uint8_t ip[4]);
int p2_ip_lan(const uint8_t ip[4]);
int p2_ip_global(const uint8_t ip[4]);
int p2_addr_helper(const uint8_t ip[4], uint16_t port);

/* A peer's text as the helper shows and compares it (_shown): a ? for every byte outside 20h..7Eh. */
void p2_shown(uint8_t *dst, const uint8_t *src, size_t n);
#endif
