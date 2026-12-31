/* SPDX-License-Identifier: GPL-3.0-only  See aw_words.h. */
#include "aw_words.h"

void aw_wring_init(aw_wring_t *r, void *mem, size_t size)
{
    r->w = (volatile uint32_t *)mem;
    r->size = mem ? size & ~(size_t)3 : 0;
    r->head = r->used = 0;
}

void aw_wring_put(aw_wring_t *r, const char *s, size_t n)
{
    if (!r->size) {
        return;
    }
    for (size_t i = 0; i < n; i++) {
        volatile uint32_t *w = &r->w[r->head >> 2];
        unsigned at = (unsigned)(r->head & 3u) * 8u;

        *w = (*w & ~(0xFFu << at)) | (uint32_t)(uint8_t)s[i] << at;
        r->head = r->head + 1 == r->size ? 0 : r->head + 1;
    }
    r->used = r->used + n > r->size ? r->size : r->used + n;
}

size_t aw_wring_copy(const aw_wring_t *r, char *out, size_t cap, size_t skip)
{
    size_t n, at;

    if (skip >= r->used) {
        return 0;
    }
    n = r->used - skip < cap ? r->used - skip : cap;
    at = (r->head + r->size - r->used + skip) % r->size;
    for (size_t i = 0; i < n; i++) {
        out[i] = (char)(r->w[at >> 2] >> ((at & 3u) * 8u));
        at = at + 1 == r->size ? 0 : at + 1;
    }
    return n;
}
