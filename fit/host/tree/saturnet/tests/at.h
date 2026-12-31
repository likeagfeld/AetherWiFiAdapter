/* SPDX-License-Identifier: GPL-3.0-only
 * Shared by the Part 1 host tests: the check counter, and the text form of a servers table that
 * saturnet/tools/gen_oracle.py writes from Python ("code TAB key=value" lines, sorted). */
#ifndef AT_H
#define AT_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static int t_checks, t_fails;
#define CHECK(c) do { t_checks++; if (!(c)) { t_fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { long long x_ = (long long)(a), y_ = (long long)(b); t_checks++; \
    if (x_ != y_) { t_fails++; printf("FAIL %s:%d: %s = %lld, want %s = %lld\n", __FILE__, __LINE__, #a, x_, #b, y_); } } while (0)
#define CHECK_STR(a, b) do { const char *x_ = (a), *y_ = (b); t_checks++; \
    if (!x_ || !y_ || strcmp(x_, y_)) { t_fails++; printf("FAIL %s:%d: %s = \"%s\", want \"%s\"\n", __FILE__, __LINE__, #a, x_ ? x_ : "(null)", y_ ? y_ : "(null)"); } } while (0)
#define T_DONE(name) do { printf("%s: %d checks, %d failed\n", name, t_checks, t_fails); \
    if (t_checks == 0) { printf("FAIL: no checks ran\n"); return 2; } return t_fails ? 1 : 0; } while (0)
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* The value of "code TAB key=" in an oracle dump, unescaped into out; 0 when the dump has no such line. */
static inline int dump_get(const char *dump, const char *code, const char *key, char *out, size_t cap)
{
    char want[160];
    size_t wl, o = 0;
    snprintf(want, sizeof want, "%s\t%s=", code, key);
    wl = strlen(want);
    for (const char *p = dump; *p;) {
        const char *e = strchr(p, '\n');
        if (!strncmp(p, want, wl)) {
            for (const char *q = p + wl; q < e && o + 1 < cap; q++) {
                if (*q == '\\' && q + 1 < e) { q++; out[o++] = *q == 'n' ? '\n' : *q == 't' ? '\t' : *q == 'r' ? '\r' : *q; }
                else out[o++] = *q;
            }
            out[o] = 0;
            return 1;
        }
        p = e + 1;
    }
    return 0;
}
/* How many different codes a dump has. */
static inline int dump_codes(const char *dump)
{
    int n = 0;
    char last[100] = "\x01";
    for (const char *p = dump; *p;) {
        const char *e = strchr(p, '\n'), *t = (const char *)memchr(p, '\t', (size_t)(e - p));
        size_t l = (size_t)(t - p);
        if (l != strlen(last) || memcmp(p, last, l)) { n++; memcpy(last, p, l); last[l] = 0; }
        p = e + 1;
    }
    return n;
}
#endif
