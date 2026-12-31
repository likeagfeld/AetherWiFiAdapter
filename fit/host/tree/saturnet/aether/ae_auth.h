/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: what goes over the wire to a game server before the console's own bytes, as
 * eaudunord's netlink.py does it (netlink_standard_server), and its optional PPP flag repair.
 * Plain C, tested on the PC against netlink.py itself (saturnet/tools/gen_oracle.py). */
#ifndef AE_AUTH_H
#define AE_AUTH_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* The sign-in: magic, one byte with the secret's length, the secret (netlink.py:2189-2193).
 * Returns the number of bytes written to out, 0 when there is no secret (nothing is sent), -1 when the
 * secret is longer than 255 bytes (netlink.py stops there too) or out is too small. */
int ae_auth_frame(const uint8_t *magic, size_t nmagic, const uint8_t *secret, size_t nsecret, uint8_t *out, size_t cap);

/* The server's answer: exactly one byte is read; 01 lets the call through (netlink.py:2200-2202).
 * n is how many bytes arrived before the wait ended (0: none, or the server closed). */
int ae_auth_answer_ok(const uint8_t *answer, size_t n);

/* "true", "1", "yes" in any case; everything else is off (netlink.py:1891). NULL is off. */
int ae_truth(const char *v);

/* ppp_fix_delimiters (netlink.py:1851-1885) for one chunk: runs of 7E become one, every 7E is doubled, and a
 * chunk that follows one ending in 7E gets a 7E in front unless it starts with one. *flag carries
 * "the chunk before ended with 7E" between calls (start with 0). out must hold 2 * n + 1 bytes. Returns the count. */
size_t ae_ppp_fix(const uint8_t *in, size_t n, uint8_t *out, int *flag);

#ifdef __cplusplus
}
#endif
#endif
