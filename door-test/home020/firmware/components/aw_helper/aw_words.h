/* SPDX-License-Identifier: GPL-3.0-only
 * Bytes kept in memory that takes only whole aligned 32-bit words (the ESP32's IRAM: some 62,000 B lie free in it, chip, hw4).
 * Every access here is one 32-bit load or store. A byte load, a memcpy or a printf on such memory stops the chip, so nobody
 * gets a pointer to use it with: the ring and the records are read and written through these calls only. */
#ifndef AW_WORDS_H
#define AW_WORDS_H
#include <stddef.h>
#include <stdint.h>

/* the last `size` bytes of a text */
typedef struct {
    volatile uint32_t *w;       /* NULL: nothing is kept */
    size_t size;                /* a multiple of 4 */
    size_t head, used;
} aw_wring_t;
void aw_wring_init(aw_wring_t *r, void *mem, size_t size);
void aw_wring_put(aw_wring_t *r, const char *s, size_t n);
/* up to cap bytes, oldest first, from the skip'th kept one on; how many */
size_t aw_wring_copy(const aw_wring_t *r, char *out, size_t cap, size_t skip);

/* a record of two words: a time and three small values (the line capture's, aw_port.h) */
#define AW_WREC_BYTES 8u
static inline void aw_wrec_set(volatile uint32_t *w, int i, uint32_t t, uint32_t a, uint32_t b, uint32_t c)
{
    w[2 * i] = t;
    w[2 * i + 1] = (a & 0xFFu) | (b & 0xFFu) << 8 | (c & 0xFFu) << 16;
}
static inline void aw_wrec_get(const volatile uint32_t *w, int i, uint32_t *t, uint8_t v[3])
{
    uint32_t x = w[2 * i + 1];

    *t = w[2 * i];
    v[0] = (uint8_t)x; v[1] = (uint8_t)(x >> 8); v[2] = (uint8_t)(x >> 16);
}
#endif
