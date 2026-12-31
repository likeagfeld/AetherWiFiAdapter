/* Tiny test harness: CHECK counts, the program exits non-zero on any failure. */
#ifndef T_H
#define T_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int t_checks, t_fails;
#define CHECK(c) do { t_checks++; if (!(c)) { t_fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { long long x_ = (long long)(a), y_ = (long long)(b); t_checks++; \
    if (x_ != y_) { t_fails++; printf("FAIL %s:%d: %s = %lld, want %s = %lld\n", __FILE__, __LINE__, #a, x_, #b, y_); } } while (0)
#define T_DONE(name) do { printf("%s: %d checks, %d failed\n", name, t_checks, t_fails); \
    if (t_checks == 0) { printf("FAIL: no checks ran\n"); return 2; } return t_fails ? 1 : 0; } while (0)

static unsigned t_seed = 12345u;
static inline unsigned t_rand(void) { t_seed = t_seed * 1664525u + 1013904223u; return t_seed >> 8; }
#endif
