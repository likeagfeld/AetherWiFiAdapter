/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the envelope of every datagram between helpers. SPEC, links part, sections 1.1-1.3
 * and 3.3.   tagged:  "SBL2" | type | sender id[8] | counter u32 BE | body | tag[8]
 *            HELLO:   "SBL2" | 01   | sender id[8] | ver | flags | target u16 | ext u16 | n[8] | echo[8] | [pub 256] | mac[16]
 * Pure C. Needs p2_crypto. Says nothing about what a body means. */
#ifndef P2_DGRAM_H
#define P2_DGRAM_H
#include <stddef.h>
#include <stdint.h>
#include "p2_crypto.h"

#define P2_DGRAM_HEAD 13                 /* magic, type, id */
#define P2_TAG_LEN 8
#define P2_DGRAM_OVERHEAD (P2_DGRAM_HEAD + 4 + P2_TAG_LEN)   /* 25: the shortest tagged datagram */
#define P2_DGRAM_MAX 2048             /* what the helper reads at once (recvfrom(2048), h:2305); over 1,472 the IP layer fragments */
#define P2_D_HELLO 1
#define P2_HELLO_MAC 16
#define P2_HELLO_LEN 51
#define P2_HELLO_FIRST_LEN 307
#define P2_HELLO_REPLY 0x01
#define P2_HELLO_FIRST 0x02
#define P2_HELLO_LAN 0x04
#define P2_REPLAY_WINDOW 64

/* One direction pair of a link's session: what tagging and the replay rule need, nothing else. */
typedef struct {
    uint8_t sess[P2_KEY_LEN];
    uint32_t tx_ctr;                     /* the last counter sent; 0 at a new session */
    uint32_t rx_max;                     /* the highest counter accepted */
    uint64_t rx_mask;                    /* bit d: counter rx_max - d was accepted */
} p2_session_t;

void p2_session_begin(p2_session_t *s, const uint8_t sess[P2_KEY_LEN]);

/* A tagged datagram into out: the counter is raised first (the first one of a session carries 1). Returns its
 * length; -1 when it would pass cap or P2_DGRAM_MAX, or the counter is at FFFFFFFFH (the link must be rekeyed:
 * nothing is sent, the counter does not wrap). */
int p2_dgram_seal(p2_session_t *s, uint8_t type, const uint8_t my_hid[P2_HID_LEN], const uint8_t *body, size_t n,
                  uint8_t *out, size_t cap);

typedef enum {
    P2_DG_OK = 0,        /* tagged, tag good, counter fresh: body and ctr are set */
    P2_DG_NOT_OURS,      /* not "SBL2": may be a STUN answer */
    P2_DG_SHORT,         /* under 13 bytes (a strike), or a tagged one under 25 (no strike) */
    P2_DG_BAD_TAG,       /* (a strike) */
    P2_DG_REPLAY         /* tag good, counter seen or over 63 behind */
} p2_dg_result_t;

/* The fixed head of any datagram. Returns P2_DG_OK, P2_DG_NOT_OURS or P2_DG_SHORT (under 13). */
p2_dg_result_t p2_dgram_head(const uint8_t *d, size_t n, uint8_t *type, const uint8_t **hid);
/* A tagged datagram (type != HELLO) on the session of the peer its head names. The tag is checked before the
 * counter. On P2_DG_OK the replay state has taken the counter. */
p2_dg_result_t p2_dgram_open(p2_session_t *s, const uint8_t *d, size_t n, const uint8_t **body, size_t *body_len,
                             uint32_t *ctr);
/* The replay rule alone (the helper's _fresh): 1 = accept and remember, 0 = reject. */
int p2_replay_fresh(p2_session_t *s, uint32_t ctr);

typedef struct {
    uint8_t hid[P2_HID_LEN];
    uint8_t ver, flags;
    uint16_t target, ext;
    uint8_t n[P2_NONCE_LEN], echo[P2_NONCE_LEN];
    const uint8_t *pub;                  /* 256 bytes inside the datagram when P2_HELLO_FIRST, else NULL */
    const uint8_t *head; size_t head_len;/* what the MAC covers: ver .. pub (22 or 278 bytes) */
    const uint8_t *mac;                  /* 16 bytes inside the datagram */
} p2_hello_t;

/* A HELLO into out (cap >= 307). key NULL: 16 zero bytes for the MAC. pub must be given exactly when flags has
 * P2_HELLO_FIRST. Returns 51 or 307; -1 on a bad argument. */
int p2_hello_build(const uint8_t my_hid[P2_HID_LEN], uint8_t ver, uint8_t flags, uint16_t target, uint16_t ext,
                   const uint8_t n[P2_NONCE_LEN], const uint8_t echo[P2_NONCE_LEN], const uint8_t *pub,
                   const uint8_t *key, uint8_t *out, size_t cap);
/* 1 and h filled when d is a HELLO of a right length (51 without FIRST, 307 with) whose n is not all zero. */
int p2_hello_parse(const uint8_t *d, size_t n, p2_hello_t *h);
/* 1 when the MAC is the one key gives (K3). */
int p2_hello_verify(const p2_hello_t *h, const uint8_t key[P2_KEY_LEN]);
#endif
