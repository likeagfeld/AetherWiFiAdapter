/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the two STUN messages the helper uses to learn its public address.
 * SPEC, lobby part, sections 9.1 and 9.2 (the helper's stun_request, stun_parse). Pure C: no socket, no clock. */
#ifndef P2_STUN_H
#define P2_STUN_H
#include <stddef.h>
#include <stdint.h>

#define P2_STUN_MAGIC 0x2112A442u
#define P2_STUN_REQ_LEN 20
#define P2_STUN_TXID_LEN 12

/* A Binding request with this transaction id into out. Returns 20; -1 when cap is under 20. */
int p2_stun_request(const uint8_t txid[P2_STUN_TXID_LEN], uint8_t *out, size_t cap);

typedef struct {
    uint8_t txid[P2_STUN_TXID_LEN];
    uint8_t ip[4];              /* as on the wire: 203.0.113.7 is CB 00 71 07 */
    uint16_t port;
} p2_stun_answer_t;

/* 1 and a filled when d is a Binding success response that carries an IPv4 address: XOR-MAPPED-ADDRESS wins over
 * MAPPED-ADDRESS wherever each stands; an address of another family is skipped. 0 otherwise (a is untouched).
 * The caller compares a->txid with the request it is waiting for. */
int p2_stun_parse(const uint8_t *d, size_t n, p2_stun_answer_t *a);
#endif
