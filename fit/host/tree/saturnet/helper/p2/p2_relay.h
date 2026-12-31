/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the relayed game of a pair. After a pair's start (p2_match.h: both GOs crossed,
 * START, our console's GO) every byte of our console goes to the partner's helper and back, as the helper of
 * Rudger does it (sbhelper.py at d1e8b425a, class Links): relay_out h:3093, _on_data h:3110, flush_early h:3086,
 * hold_patch h:3164, resume_patch h:3185, _on_hangup h:3197, _back h:3212, _end_held h:3217, the held game's end
 * in tick h:3313, and what a partner's INFO says of the game h:2898-2908.
 *
 * The wire: D_DATA 6 is the relay's id (u32) and up to five payloads (seq u32, len u16, bytes), the newest first:
 * every datagram carries the last five again and goes out twice. D_HANGUP 7 is id u32, drops u16, lost u8, three
 * times.
 *
 * Differences from the helper, by design:
 * - Data that comes after a relay ended is not counted against the ended relay (the helper keeps the last four,
 *   for its log's totals): it is counted as ignored.
 * - "Hang up" (hold_patch's hang_up) is the caller's: the adapter has no line to drop (p2_lobby_call.h).
 *
 * Pure: no clock (times are passed in, microseconds), no allocation, no globals. */
#ifndef P2_RELAY_H
#define P2_RELAY_H

#include <stddef.h>
#include <stdint.h>

#include "p2_match.h"

#define P2_RL_D_DATA    6
#define P2_RL_D_HANGUP  7
#define P2_RL_CHUNK     240                 /* DATA_CHUNK, h:230 */
#define P2_RL_HISTORY   5                   /* DATA_HISTORY, h:231 */
#define P2_RL_EARLY     4096                /* EARLY_MAX, h:232: the partner's bytes kept between START and our GO */
#define P2_RL_HELD_US   150000000u          /* HELD_S, h:238 */
#define P2_RL_BODY_MAX  (4 + P2_RL_HISTORY * (6 + P2_RL_CHUNK))

typedef struct {
    void *ctx;
    /* The patch's peer: 0 none, 1 linked, 2 lost, 3 gone (Peer.state). */
    int  (*peer_state)(void *ctx, const uint8_t hid[P2_HID]);
    void (*send)(void *ctx, const uint8_t hid[P2_HID], uint8_t type, const uint8_t *body, size_t n);
    int  (*deliver)(void *ctx, const uint8_t *d, size_t n);     /* to our console; 0: it could not take them */
    void (*hang_up)(void *ctx);                                 /* Links.hangup */
    void (*played)(void *ctx, const uint8_t hid[P2_HID]);       /* mark_played */
    void (*game_over)(void *ctx, uint32_t game);                /* on_game_over: the partner left the game */
    /* The relay ends (end_patch); away: and our console is no longer in a game (set_local(where=W_AWAY)). */
    void (*end)(void *ctx, int away);
} p2_rl_if_t;

typedef struct {
    const p2_patch_t *pt;               /* the pair's start (p2_match_t.patch) */
    const p2_rl_if_t *x;
    uint32_t pid;                       /* the relay this state is of: another id starts it anew */
    uint8_t  has;
    uint8_t  held, lost_drop, joined, left;
    uint8_t  n_hist, hist_at;
    uint16_t hist_len[P2_RL_HISTORY];
    uint32_t hist_seq[P2_RL_HISTORY];
    uint32_t tx_seq, rx_next;
    uint32_t tx_bytes, rx_bytes, lost, dropped;
    uint16_t drops, peer_drops, resumes, early_len;
    uint64_t held_since;
    uint32_t relay_dropped, ignored, data_tx, data_rx;     /* Links.stats */
    uint8_t  hist[P2_RL_HISTORY][P2_RL_CHUNK];
    uint8_t  early[P2_RL_EARLY];
} p2_relay_t;

void p2_relay_init(p2_relay_t *r, const p2_patch_t *pt, const p2_rl_if_t *x);
/* Our console's bytes (relay_out). buf: room for one datagram's body, P2_RL_BODY_MAX. */
void p2_relay_out(p2_relay_t *r, const uint8_t *d, size_t n, uint8_t *buf);
void p2_relay_data(p2_relay_t *r, const uint8_t hid[P2_HID], const uint8_t *body, size_t n);    /* _on_data */
void p2_relay_flush_early(p2_relay_t *r);
void p2_relay_hold(p2_relay_t *r, uint64_t now, int tell, int hang_up, int lost);               /* hold_patch */
uint32_t p2_relay_resume(p2_relay_t *r);                                                         /* resume_patch */
void p2_relay_hangup(p2_relay_t *r, uint64_t now, const uint8_t hid[P2_HID], const uint8_t *body, size_t n);
void p2_relay_back(p2_relay_t *r, const uint8_t hid[P2_HID]);                                    /* _back */
/* The partner's INFO was read: playing_us: it says PLAYING with us as its partner (h:2898-2908). */
void p2_relay_info(p2_relay_t *r, const uint8_t hid[P2_HID], int playing_us);
void p2_relay_tick(p2_relay_t *r, uint64_t now);

#endif
