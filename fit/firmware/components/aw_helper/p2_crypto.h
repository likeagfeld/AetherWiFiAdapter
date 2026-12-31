/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: what the links' keying needs, in portable C (the same code is tested on the PC and
 * runs on the adapter). SPEC, links part, sections 3.1 and 3.2 (K1, K3-K6). SHA-256 is the project's aw_sha256.
 * The power is a job in steps: on the chip one whole power takes too long for the helper's own turn. */
#ifndef P2_CRYPTO_H
#define P2_CRYPTO_H
#include <stddef.h>
#include <stdint.h>

#define P2_DH_LEN 256          /* RFC 3526 group 14, values big-endian, left zero-padded */
#define P2_DH_EXP_LEN 32
#define P2_KEY_LEN 32
#define P2_HID_LEN 8
#define P2_NONCE_LEN 8

/* HMAC-SHA256(key, parts[0] || parts[1] || ...): the helper's _mac(key, *parts). */
void p2_mac(const uint8_t *key, size_t key_len, const uint8_t *const parts[], const size_t lens[], int nparts,
            uint8_t out[32]);
/* 1 when the two are equal, in time that does not depend on where they differ. */
int p2_equal(const uint8_t *a, const uint8_t *b, size_t n);
/* zlib's CRC-32. Start with crc = 0. */
uint32_t p2_crc32(const uint8_t *p, size_t n, uint32_t crc);

typedef struct {
    uint32_t x[64], acc[64];   /* base and running value, Montgomery form */
    uint8_t exp[P2_DH_EXP_LEN];
    uint16_t bit;              /* exponent bits done, 0..256 */
    uint8_t done;
} p2_pow_t;                    /* 548 bytes */

/* base ^ exp mod the group's prime. base NULL: the generator, 2. */
void p2_pow_begin(p2_pow_t *w, const uint8_t base[P2_DH_LEN], const uint8_t exp[P2_DH_EXP_LEN]);
/* At most max_bits more exponent bits. Returns 1 once the result is ready. */
int p2_pow_step(p2_pow_t *w, int max_bits);
void p2_pow_result(const p2_pow_t *w, uint8_t out[P2_DH_LEN]);
/* 1 when a peer's public value may be used: 1 < pub < p - 1 (SPEC 3.1). */
int p2_dh_pub_ok(const uint8_t pub[P2_DH_LEN]);

/* K1: SHA256("sbl2 pair" || shared || the lower id || the higher id). Either order of a and b gives the same key. */
void p2_pair_key(const uint8_t shared[P2_DH_LEN], const uint8_t hid_a[P2_HID_LEN], const uint8_t hid_b[P2_HID_LEN],
                 uint8_t out[P2_KEY_LEN]);
/* K4: HMAC(token, "session" || the nonce of the helper with the lower id || the other's). */
void p2_session_key(const uint8_t token[P2_KEY_LEN], const uint8_t hid_mine[P2_HID_LEN], const uint8_t n_mine[P2_NONCE_LEN],
                    const uint8_t hid_theirs[P2_HID_LEN], const uint8_t n_theirs[P2_NONCE_LEN], uint8_t out[P2_KEY_LEN]);
/* K6: an introduction's token masked for the link it travels on: out = token XOR HMAC(sess, "intro" || salt).
 * The same call unmasks. */
void p2_intro_mask(const uint8_t sess[P2_KEY_LEN], const uint8_t salt[8], const uint8_t token[P2_KEY_LEN],
                   uint8_t out[P2_KEY_LEN]);
#endif
