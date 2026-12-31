/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: our Saturn's reports of its serial line. See p2_dte.h. */
#include <string.h>

#include "p2_dte.h"

#define DTE_CLOCK 115200u       /* h:978 */

void p2_dte_init(p2_dte_t *t) { memset(t, 0, sizeof *t); }

static int hex(uint8_t c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static int digit(uint8_t c) { return c >= '0' && c <= '9'; }

/* b[0..n): the body of a line whose sum is right. */
static void take(p2_dte_t *t, const uint8_t *kind, const uint8_t *b, size_t n)
{
    if (kind[0] == 'A') {
        t->has_modem = n > 0;
    } else if (kind[0] == 'R') {
        uint32_t v = 0;
        size_t   i;
        for (i = 0; i < n && digit(b[i]); i++) v = v * 10u + (uint32_t)(b[i] - '0') > 0xFFFF ? 0xFFFF : v * 10u + (uint32_t)(b[i] - '0');
        if (n && i == n) t->rtt = (uint16_t)v;
    } else {                    /* four words, the first 4 or 8, the last two numbers */
        size_t at[5], i;
        int    w = 0;
        at[0] = 0;
        for (i = 0; i <= n; i++) {
            if (i < n && b[i] != ' ') continue;
            if (w == 4) return;
            at[++w] = i + 1;
        }
        if (w != 4 || at[1] != 2 || (b[0] != '4' && b[0] != '8')) return;
        for (w = 2; w < 4; w++) {
            if (at[w + 1] - at[w] < 2) return;
            for (i = at[w]; i + 1 < at[w + 1]; i++) if (!digit(b[i])) return;
        }
        t->bps = (uint16_t)(DTE_CLOCK / (uint32_t)(b[0] - '0'));
    }
}

/* The line that ends here, from the first place it can begin (as the helper's pattern finds it). 0: none. */
static int line(p2_dte_t *t, const char **said, size_t *len)
{
    const uint8_t *b = t->buf;
    unsigned       n = t->n, i, k, sum = 0;
    if (n < 9 || b[n - 3] != ' ' || hex(b[n - 2]) < 0 || hex(b[n - 1]) < 0) return 0;
    for (i = 0; i + 9 <= n; i++) {
        if (b[i] == 'S' && b[i + 1] == 'B' && b[i + 5] == ' ' &&
            (!memcmp(b + i + 2, "DTE", 3) || !memcmp(b + i + 2, "ATI", 3) || !memcmp(b + i + 2, "RTT", 3))) break;
    }
    if (i + 9 > n) return 0;
    for (k = i; k < n - 3; k++) sum += b[k];
    if ((sum & 0xFF) != (unsigned)(hex(b[n - 2]) << 4 | hex(b[n - 1]))) return 0;
    take(t, b + i + 2, b + i + 6, n - 3 - (i + 6));
    *said = (const char *)b + i;
    *len = n - 3 - i;
    return 1;
}

size_t p2_dte_feed(p2_dte_t *t, const uint8_t *d, size_t n, const char **said, size_t *len)
{
    size_t i;
    *said = NULL;
    *len = 0;
    for (i = 0; i < n; i++) {
        uint8_t c = d[i];
        if (t->cr && c == '\n') {
            int got = line(t, said, len);
            t->cr = t->n = 0;
            if (got) return i + 1;
            continue;
        }
        if (t->cr) t->cr = t->n = 0;
        if (c == '\r') { t->cr = 1; continue; }
        if (c < 0x20 || c > 0x7E || c == '+') { t->n = 0; continue; }
        if (t->n == P2_DTE_KEEP) { memmove(t->buf, t->buf + 1, P2_DTE_KEEP - 1u); t->n--; }
        t->buf[t->n++] = c;
    }
    return n;
}
