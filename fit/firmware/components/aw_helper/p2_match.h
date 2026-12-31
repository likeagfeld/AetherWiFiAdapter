/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the pair's actions and the latch that agrees a start between two helpers (Rudger's
 * sbhelper.py at d1e8b425a: partner_peer h:2001, ask_peer h:2009, _set_ask h:2022, decline h:2030, _on_decline
 * h:2043, pick_want h:2049, drop_want h:2063, _adopt_want h:2074, _ready_target h:2083, _update_ready h:2093,
 * ready h:2965, unready h:2983, clear_ready h:2992, _they_ready h:3008, _try_match h:3021, _commit h:3038, _on_go
 * h:3050, start_body h:3062, go h:3070, end_patch h:3148, _peer_ended h:3223, the pick's end in tick h:3316).
 *
 * Pure C99, no malloc, no socket, no clock: the caller gives the time (microseconds) and what is known of the peers
 * and of ourselves through p2_mt_if_t, and sends what `send` says. The choices themselves (whom we asked, whom we
 * are ready for, the game wanted, the epoch) stay in the console side's p2_pair_t, which INFO is built from.
 *
 * Not here: the relayed game after our console's GO (D_DATA 6, D_HANGUP 7; Patch's counters, held and early
 * bytes), and mark_played. p2_match_go only marks the start as running. */
#ifndef P2_MATCH_H
#define P2_MATCH_H

#include <stddef.h>
#include <stdint.h>
#include "p2_links.h"
#include "p2_lobby_pair.h"

#define P2_MT_D_GO         4
#define P2_MT_D_DECLINE    8
#define P2_MT_GO_REPLY     0x01
#define P2_MT_WANT_US      300000000u   /* WANT_S: a picked game waits this long for both consoles to load it */
#define P2_MT_DECLINED_US  10000000u    /* DECLINED_S */
#define P2_MT_GO_RESEND_US 500000u      /* GO_RESEND_S */
#define P2_MT_START_LEN    22           /* START's body: idx, game, master, seed, the partner's name in 12 bytes */
#define P2_MT_NAME         12

typedef struct {                    /* a peer as these rules read it */
    uint8_t  state;                 /* 0: nobody in that row; 1 linked; 2 lost; 3 gone (kept until forgotten) */
    uint8_t  idx;
    uint8_t  left;                  /* INFO's L_LEFT */
    uint8_t  members;               /* its INFO has the lobby fields (an older helper's has not) */
    uint8_t  where;                 /* P2_W_ */
    uint8_t  ready_us;              /* our id is in its ready list */
    uint8_t  has_ask;
    uint8_t  name_len;
    uint8_t  hid[P2_HID], ask[P2_HID], partner[P2_HID], name[P2_MT_NAME];
    uint32_t game, want, want_t, epoch;
} p2_mt_peer_t;

typedef struct {                    /* ourselves */
    uint8_t  hid[P2_HID];
    uint32_t game;                  /* Links.local["game"] */
    uint8_t  where;                 /* Links.local["where"] */
    uint8_t  lobby_on, present;
    uint8_t  has_mate, mate[P2_HID]; /* Rooms.mate: the other seat of the relay game our room is starting */
} p2_mt_self_t;

typedef struct {
    void *ctx;
    int  (*peer)(void *ctx, unsigned row, p2_mt_peer_t *out);      /* 1 and *out, or 0: nobody in that row */
    void (*self)(void *ctx, p2_mt_self_t *out);
    void (*send)(void *ctx, unsigned row, uint8_t type, const uint8_t *body, size_t n);
    void (*info_all)(void *ctx);                                    /* Links._info_all */
    void (*on_want)(void *ctx, uint32_t game);                      /* the partner picked a game (Links.on_want) */
    void (*playing)(void *ctx);                                     /* set_local(where=W_PLAYING, partner) */
    uint32_t (*rand32)(void *ctx);
} p2_mt_if_t;

typedef struct {                    /* Patch: a start agreed with one peer; pending until our console's GO */
    uint8_t  has, active, idx, master, name_len;
    uint8_t  hid[P2_HID], name[P2_MT_NAME], my_go[16];
    uint32_t game, seed, pid, theirs;
} p2_patch_t;

typedef struct {
    p2_pair_t *pr;
    const p2_mt_if_t *x;
    uint32_t want_t, want_done_t;
    uint8_t  want_pick, has_want_until;
    uint64_t want_until;
    uint8_t  has_go_sent, go_hid[P2_HID];       /* Links.go_sent: its key, our nonce, when it is sent again */
    uint32_t go_game, go_epoch, go_pepoch, go_nonce;
    uint64_t go_next;
    struct {
        uint8_t  hide_ask;          /* we declined its ask: not shown until it asks anew */
        uint8_t  has_go;
        uint32_t go[4];             /* its last GO: game, its epoch, ours as it saw it, its nonce */
        uint64_t declined_until;    /* it declined our ask: shown until then */
    } peer[P2_MAX_PEERS];
    p2_patch_t patch;
    uint32_t go_tx;
} p2_match_t;

void p2_match_init(p2_match_t *m, p2_pair_t *pr, const p2_mt_if_t *x);
void p2_match_peer_new(p2_match_t *m, unsigned row);                /* that row holds a new peer */

/* The console's requests: 0 or the AEL_E_ code. */
int  p2_match_ask(p2_match_t *m, uint64_t now, uint8_t idx);        /* ask it to play, or accept its ask */
int  p2_match_decline(p2_match_t *m, uint64_t now, uint8_t idx);
int  p2_match_pick(p2_match_t *m, uint64_t now, uint32_t game);     /* pick_want */
void p2_match_drop_want(p2_match_t *m, uint64_t now);               /* our console cannot load the pick */
int  p2_match_ready(p2_match_t *m, uint64_t now, uint8_t idx, uint32_t game);
int  p2_match_unready(p2_match_t *m, uint64_t now);
void p2_match_clear_ready(p2_match_t *m, uint64_t now, int forget);
/* START's body for our console's POLL while a start waits for its GO: P2_MT_START_LEN, or 0. */
size_t p2_match_start(const p2_match_t *m, uint8_t out[P2_MT_START_LEN]);
int  p2_match_go(p2_match_t *m, uint8_t idx, uint32_t game);        /* our console's GO: 1 taken, 0 no such start */
uint32_t p2_match_end_patch(p2_match_t *m);                         /* the start, or the game, ends: its game or 0 */

/* What arrives and what passes. */
void p2_match_info(p2_match_t *m, uint64_t now, unsigned row);      /* its INFO was read */
void p2_match_dgram(p2_match_t *m, uint64_t now, unsigned row, uint8_t type, const uint8_t *body, size_t n);
void p2_match_peer_ended(p2_match_t *m, uint64_t now, const uint8_t hid[P2_HID]);
void p2_match_ready_changed(p2_match_t *m, uint64_t now);           /* a room's start or its end changed the pick (_update_ready) */
void p2_match_local(p2_match_t *m, uint64_t now);                   /* our game or where changed (set_local) */
void p2_match_tick(p2_match_t *m, uint64_t now);

/* The partner's row, or -1 (partner_peer). */
int  p2_match_partner(const p2_match_t *m, p2_mt_peer_t *out);
int  p2_match_they_ready(const p2_match_t *m, const p2_mt_peer_t *p);

#endif
