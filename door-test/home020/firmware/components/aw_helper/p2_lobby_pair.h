/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the console's pairing choices (whom our player asked, whom it chose to start
 * with, the game wanted), which Rudger's helper keeps on its Links and the peers' side here leaves to the console
 * side (p2_links.h: "the caller's part"). First rule: a choice does not outlast its peer. */
#ifndef P2_LOBBY_PAIR_H
#define P2_LOBBY_PAIR_H

#include "p2_iface.h"

typedef struct {
    uint8_t  has_ask, ask[P2_HID];      /* whom our player asked, or accepted; all zero when none */
    uint8_t  has_ready, ready[P2_HID];  /* the one peer our console chose to start with; all zero when none */
    uint32_t want;                      /* the game to start with the partner, 0 none */
    uint8_t  want_launch;
    uint32_t epoch;                     /* counted on at every cleared Ready (INFO says it) */
} p2_pair_t;

/* That peer ended: it hung up or we did, it was lost, its helper stopped, we left the lobby (the peers' side's
 * P2_LK_GONE and P2_LK_LOST; Links._peer_ended, sbhelper.py h:3201-3207). The ask for it goes, with the game
 * wanted; the Ready for it goes, and the epoch counts on (clear_ready, h:2970). Returns 1 when anything changed:
 * the caller then copies the pair into what INFO says and calls p2_links_local_changed. */
int p2_pair_peer_ended(p2_pair_t *pr, const uint8_t hid[P2_HID]);

#endif
