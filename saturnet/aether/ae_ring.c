/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: see ae_ring.h. */
#include "ae_ring.h"
#include <string.h>

#define AE_PROJECT "aether-wifi-adapter"

void ae_ring_init(ae_ring_t *r, uint8_t *buf, uint32_t cap)
{
    r->buf = buf;
    r->cap = cap;
    r->total = 0;
}

void ae_ring_put(ae_ring_t *r, const void *data, uint32_t n)
{
    const uint8_t *p = (const uint8_t *)data;

    if (n > r->cap) { /* only the end fits; the byte numbers still count all of it */
        p += n - r->cap;
        r->total += n - r->cap;
        n = r->cap;
    }
    while (n) {
        uint32_t at = r->total % r->cap, k = r->cap - at;
        if (k > n) {
            k = n;
        }
        memcpy(r->buf + at, p, k);
        r->total += k;
        p += k;
        n -= k;
    }
}

uint32_t ae_ring_first(const ae_ring_t *r)
{
    return r->total > r->cap ? r->total - r->cap : 0;
}

uint32_t ae_ring_get(const ae_ring_t *r, uint32_t *from, void *out, uint32_t cap)
{
    uint32_t first = ae_ring_first(r), f = *from, n, done = 0;

    if (f < first) {
        f = first;
    }
    if (f > r->total) {
        f = r->total;
    }
    *from = f;
    n = r->total - f;
    if (n > cap) {
        n = cap;
    }
    while (done < n) {
        uint32_t at = (f + done) % r->cap, k = r->cap - at;
        if (k > n - done) {
            k = n - done;
        }
        memcpy((uint8_t *)out + done, r->buf + at, k);
        done += k;
    }
    return n;
}

int ae_back_check(int have_other, const char *other_project, int image_ok)
{
    if (!have_other) {
        return AE_BACK_NO_SLOT;
    }
    if (!other_project || strcmp(other_project, AE_PROJECT) != 0) {
        return AE_BACK_NOT_AETHER;
    }
    if (!image_ok) {
        return AE_BACK_BAD_IMAGE;
    }
    return AE_BACK_OK;
}

const char *ae_back_text(int why)
{
    switch (why) {
    case AE_BACK_OK: return "ok";
    case AE_BACK_NO_SLOT: return "there is no other firmware slot";
    case AE_BACK_NOT_AETHER: return "the other slot does not hold Aether WiFi Adapter firmware";
    case AE_BACK_BAD_IMAGE: return "the firmware in the other slot is damaged";
    default: return "?";
    }
}
