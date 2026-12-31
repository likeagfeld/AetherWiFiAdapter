/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: what our Saturn says of its own serial line (Rudger's helper, DteDiag h:981): raw text
 * among its bytes, in any mode. "SB" DTE | ATI | RTT, a space, up to 48 characters, a space, the sum of all before that space as
 * two hex digits, CR LF. Pure C, no allocation. */
#ifndef P2_DTE_H
#define P2_DTE_H
#include <stddef.h>
#include <stdint.h>

#define P2_DTE_KEEP 57          /* the longest line without its CR LF */

typedef struct {
    uint8_t  n, cr, buf[P2_DTE_KEEP];
    uint8_t  has_modem;         /* a dial's ATI0 was said */
    uint16_t bps;               /* the last said speed, 0: none */
    uint16_t rtt;               /* its polls' round trip on its own line, ms (65535 at the most), 0: none */
} p2_dte_t;

void   p2_dte_init(p2_dte_t *t);                /* a new call */
/* Takes bytes up to and with the next line it knows. *said: its text (not ended; `len` characters, inside t until the
 * next call), or NULL when the bytes held none. Returns the bytes taken; call again with the rest. */
size_t p2_dte_feed(p2_dte_t *t, const uint8_t *d, size_t n, const char **said, size_t *len);
#endif
