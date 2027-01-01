/* SPDX-License-Identifier: GPL-3.0-only
 * Based on SATURNET by shurBAYO (Los SaturninoS): controller port 2 link, modem firmware and game patches.
 * SATURNET - Copyright (C) 2026 shurBAYO. This file: Aether WiFi Adapter, 2026.
 *
 * The network side of a NetLink game's call: SATURNET 0.7.1's red.h (its lines 36-64, 82-98, 156-296) as plain
 * C in steps instead of a task that waits. The matchmaker and the tunnel's messages are eaudunord's.
 *   a dial (aw_modem.h) -> our outside address by STUN -> the matchmaker: "match" for the asking side, "wait"
 *   and then "status" for the waiting side -> the game: UDP to the other player, each packet the last 5 chunks,
 *   the new one first, sent twice -> the end ("timeout" to the matchmaker when nobody came).
 * The room: a dial of #0NN# or #1NN# asks for NN, as eaudunord's tunnel program does; any other for SATURNET's "-3".
 * The matchmaker's terms, kept here whoever calls: one question at most every 3 seconds.
 * NOT here, on purpose: the matchmaker's address and key. This file makes the query from "action=" on; the
 * port's `ask` puts its own head and tail around it and does the request. Also not here: the numbers that lead
 * to a game server (red.h:99-154): such a dial ends as "not ours".
 * No allocation. One step does at most one blocking thing (ask, tcp_ready); everything else never waits. */
#ifndef AW_CALL_H
#define AW_CALL_H

#include <stdint.h>
#include "aw_modem.h"

#define AW_CALL_GAME_ID      "-3"      /* where the number names no room (red.h:9) */
#define AW_CALL_NO_ROOM      255u
#define AW_CALL_ASK_EVERY_MS 3000u     /* red.h:10 */
#ifndef AW_CALL_MATCH_FOR_MS
#define AW_CALL_MATCH_FOR_MS 10000u    /* the asking side asks again for so long; 0: once, as SATURNET */
#endif
#ifndef AW_CALL_GAVE_UP_MS
#define AW_CALL_GAVE_UP_MS 3000u       /* a waiting console without its dial for so long has gone; 0: waits on, as SATURNET */
#endif
#define AW_CALL_WAIT_MAX_MS  90000u    /* red.h:10 */
#define AW_CALL_UNSEEN_MS    15000     /* the console has not looked at the modem for this long: stop waiting */
#define AW_CALL_AWAY_MS      60000     /* ours: no good frame from the console for this long in a game: it was switched off or reset, the call ends. The
                                        * longest silence in a match was 4.3 s, a load (one disc, 8 runs in the emulator, 14 consoles); a console that
                                        * starts its program anew ends the call at once by itself (aw_modem_fresh) */
#define AW_CALL_SILENT_MS    10000u    /* the other player has not been heard for this long: the game is over */
#define AW_CALL_PORT_WAIT    20001     /* our UDP port when we wait, and the port of a direct call's far side */
#define AW_CALL_PORT_ASK     20002
#define AW_CALL_STUN_PORT    19302
#define AW_CALL_CHUNK        64
#define AW_CALL_HISTORY      5
#define AW_CALL_SCRATCH      1024

typedef struct {
    void *ctx;
    uint32_t (*now_ms)(void *ctx);
    uint32_t (*seen_ms)(void *ctx);                                /* the console's last good visit to the modem */
    int (*online)(void *ctx);
    int (*resolve_stun)(void *ctx, uint8_t ip[4]);                 /* the STUN server's address; 0: not found */
    uint32_t (*random)(void *ctx);
    void (*udp_open)(void *ctx, uint16_t local_port);
    void (*udp_close)(void *ctx);
    /* 0: the stack took it; else why not (errno): it is gone, nobody sends it again */
    int (*udp_send)(void *ctx, const uint8_t ip[4], uint16_t port, const uint8_t *d, int n);
    int (*udp_recv)(void *ctx, uint8_t *buf, int cap);             /* one packet (cut to cap) or 0; never waits */
    /* GET <head><query><tail>; the body, ended with 0, into body. Returns the HTTP status, <= 0: no answer. */
    int (*ask)(void *ctx, const char *query, char *body, int cap);
    /* a direct call: TCP to ip:65432, send "readyip", read 5 bytes. 0: they were "g2gip"; 1: nobody; 2: other */
    int (*tcp_ready)(void *ctx, const uint8_t ip[4]);
} aw_call_port_t;

enum {
    AW_CALL_IDLE = 0, AW_CALL_STUN1, AW_CALL_STUN2, AW_CALL_ASK_MATCH, AW_CALL_ASK_WAIT, AW_CALL_ASK_STATUS,
    AW_CALL_KEEP, AW_CALL_ASK_TIMEOUT, AW_CALL_GAME
};
enum {                                  /* how the last call ended (red.h's own words, in its order) */
    AW_CALL_END_NONE = 0, AW_CALL_END_OFFLINE, AW_CALL_END_NOT_OURS, AW_CALL_END_NO_INTERNET,
    AW_CALL_END_NO_ADDRESS, AW_CALL_END_SERVER, AW_CALL_END_NOBODY_WAITS, AW_CALL_END_NOBODY_CAME,
    AW_CALL_END_HUNG_UP, AW_CALL_END_SILENT, AW_CALL_END_DIRECT_NOBODY, AW_CALL_END_DIRECT_BAD,
    AW_CALL_END_GAVE_UP                 /* ours: the console took its dial back, or was told NO CARRIER, before there was a match */
};

enum { AW_CALL_TAP_DIAL = 1, AW_CALL_TAP_MATCH, AW_CALL_TAP_UP, AW_CALL_TAP_DOWN, AW_CALL_TAP_END, AW_CALL_TAP_ANSWER };   /* ANSWER: d = the question, n = the HTTP status, 0: none */
enum { AW_CALL_HOW_AWAY = 4, AW_CALL_HOW_LEFT };        /* `how` behind AW_CALL_END_HUNG_UP; 1 to 3: AW_MODEM_HANG_* */

typedef struct {
    uint8_t b[AW_CALL_CHUNK];
    uint8_t n, out;                     /* out: 1: one packet with it was taken */
    uint32_t num;
} aw_call_chunk_t;

typedef struct {
    aw_call_port_t port;
    /* told of each step and each byte, for a record (aw_calls.h); NULL: nobody. It changes nothing here. */
    void (*tap)(void *ctx, int what, const uint8_t *d, unsigned n);
    void *tap_ctx;
    uint8_t how;                        /* who hung up, with AW_CALL_END_HUNG_UP */
    uint8_t state, end, waiting, stun_known, asked, woken, gone;
    uint8_t leaving;                    /* aw_call_leave was called: no new dial is taken */
    uint8_t room;                       /* what the matchmaker is asked for: aw_call_room of this call's number */
    uint32_t calls_done, wake_ms;
    uint32_t ends;                      /* one more with every call that ended; `end` says how */
    /* STUN */
    uint8_t stun_ip[4], q[20];
    uint32_t stun_ms;
    char ip12[13], ip_try[13];          /* our outside address, 012034056078; the one being asked for */
    uint16_t my_port, port_try;
    /* the matchmaker */
    uint32_t dial_ms, asked_ms, wait_from_ms, keep_ms, gone_ms;
    /* the game */
    uint8_t peer_ip[4];
    uint16_t peer_port;
    aw_call_chunk_t hist[AW_CALL_HISTORY];
    uint8_t hist_n, ping_open;
    uint32_t num, next, ping_ms, heard_ms, ping_sent_ms;
    int32_t ping_last;                  /* ms, -1: lost */
    uint32_t down, up, rescued, gaps, pings_lost;
    uint32_t refused, refused_run, refused_most;    /* packets of this game not taken, how many in a row now and at most */
    uint32_t never_out;                 /* our chunks none of whose packets was taken: lost for good */
    int32_t refused_why;                /* the last one's errno */
    uint32_t stuck_ms, stuck_most;      /* since when none is taken; the longest such time, ms: from the first one refused to the next one taken */
    uint8_t scratch[AW_CALL_SCRATCH];
} aw_call_t;

void aw_call_init(aw_call_t *c, const aw_call_port_t *port);
/* Often (every millisecond or so). Returns the state after the step. */
int aw_call_step(aw_call_t *c, aw_modem_t *m);
/* The call is to end although the console did not end it (the slot is wanted for something else): a waiting
 * call that the matchmaker knows of tells it "timeout" first (its next question, so up to 3 s later, r:10);
 * every other state ends at once. Keep stepping until aw_call_quiet. The modem is told "nothing will come of
 * this dial" only when the dial it holds is still this call's. */
void aw_call_leave(aw_call_t *c, aw_modem_t *m);
int aw_call_quiet(const aw_call_t *c);            /* 1: idle, nothing asked of anyone, the socket closed */

/* the pieces, also for tests */
void aw_call_stun_request(uint8_t q[20], const uint32_t rnd[3]);
/* 1: r answers q. ip12 and port are written when r holds our address and they are not NULL. */
int aw_call_stun_answer(const uint8_t q[20], const uint8_t *r, int n, char ip12[13], uint16_t *port);
int aw_call_opponent(const char *body, uint8_t ip[4], uint16_t *port);     /* red.h:82-98 */
int aw_call_direct(const char *number, uint8_t ip[4]);                     /* red.h:230-237 */
uint8_t aw_call_room(const char *number);       /* the room a dialled number asks for: 0 to 99, AW_CALL_NO_ROOM: SATURNET's -3 */
void aw_call_game_id(uint8_t room, char id[4]);                            /* that room as the matchmaker's gameID */
int aw_call_game_server(const char *number);                               /* red.h:100-109 */

#endif
