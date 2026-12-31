/* SPDX-License-Identifier: GPL-3.0-only
 * The log's ring and the capture's records in word memory, beside the byte code they replace.
 * A PC cannot refuse a byte access: that every access is a whole word is by the type (volatile uint32_t) and to be read in the
 * chip compiler's output (aw_words.o: no l8ui, s8i, l16, s16 on the ring's address). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aw_words.h"
#include "aw_rec.h"
static unsigned long checks, failed;
#define OK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* aw_log.c as installed */
static char ring[8192];
static size_t RING, head, used;
static void old_put(const char *line, size_t n)
{
    for (size_t i = 0; i < n; i++) { ring[head] = line[i]; head = (head + 1) % RING; }
    used = used + n > RING ? RING : used + n;
}
static size_t old_copy(char *out, size_t cap, size_t skip)
{
    size_t n = 0;
    if (skip < used) {
        size_t start = (head + RING - used + skip) % RING;
        n = used - skip < cap ? used - skip : cap;
        for (size_t i = 0; i < n; i++) out[i] = ring[(start + i) % RING];
    }
    return n;
}
static aw_wring_t R;
static size_t new_copy(char *out, size_t cap, size_t skip) { return aw_wring_copy(&R, out, cap, skip); }

int main(void)
{
    static uint32_t mem[2048 + 2];
    static char a[8300], b[8300];
    static const size_t SIZE[] = { 8, 64, 100, 8192 };

    srand(7);
    for (unsigned z = 0; z < 4; z++) {
        RING = SIZE[z]; head = used = 0;
        mem[RING / 4] = 0x5AA55AA5u;
        aw_wring_init(&R, mem, RING);
        for (int k = 0; k < 4000; k++) {
            char line[200];
            size_t n = (size_t)rand() % sizeof line, cap = (size_t)rand() % sizeof a, skip = (size_t)rand() % (RING + 20), x, y;

            for (size_t i = 0; i < n; i++) line[i] = (char)rand();
            old_put(line, n);
            aw_wring_put(&R, line, n);
            memset(a, 1, sizeof a); memset(b, 1, sizeof b);
            x = old_copy(a, cap, skip); y = new_copy(b, cap, skip);
            OK(x == y && !memcmp(a, b, sizeof a));
        }
        OK(mem[RING / 4] == 0x5AA55AA5u);
        {   /* what a restart keeps (aw_meas.c copies the log's end into the restart record) */
            static aw_rec_t p, q;

            memset(&p, 0, sizeof p); memset(&q, 0, sizeof q);
            aw_rec_log(&p, old_copy, used); aw_rec_log(&q, new_copy, used);
            OK(!memcmp(&p, &q, sizeof p));
        }
    }
    aw_wring_init(&R, NULL, 8192);              /* no memory was had: nothing kept, nothing touched */
    aw_wring_put(&R, "x", 1);
    OK(aw_wring_copy(&R, b, 10, 0) == 0);
    memset(mem, 0xEE, sizeof mem);
    for (int i = 0; i < 1024; i++) aw_wrec_set(mem, i, (uint32_t)i * 7919u, (uint32_t)i & 3, (uint32_t)i & 31, (uint32_t)i & 1);
    for (int i = 0; i < 1024; i++) {
        uint32_t t; uint8_t v[3];

        aw_wrec_get(mem, i, &t, v);
        OK(t == (uint32_t)i * 7919u && v[0] == (i & 3) && v[1] == (i & 31) && v[2] == (i & 1));
    }
    OK(mem[2048] == 0xEEEEEEEEu);
    printf("test_words: %lu checks, %lu failed\n", checks, failed);
    return failed ? 1 : 0;
}
