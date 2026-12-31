/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: a text ring that remembers how many bytes ever went in, so a reader can ask
 * "everything from byte N" and stitch repeated reads together. Plain C, tested on the PC. */
#ifndef AE_RING_H
#define AE_RING_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t *buf;
    uint32_t cap;   /* bytes in buf */
    uint32_t total; /* bytes ever written */
} ae_ring_t;

void ae_ring_init(ae_ring_t *r, uint8_t *buf, uint32_t cap);
void ae_ring_put(ae_ring_t *r, const void *data, uint32_t n);
/* The oldest byte number still held. */
uint32_t ae_ring_first(const ae_ring_t *r);
/* Copies up to cap bytes starting at byte number *from (moved up to the oldest held one when older).
 * Returns the count; *from is the number of the first byte copied. */
uint32_t ae_ring_get(const ae_ring_t *r, uint32_t *from, void *out, uint32_t cap);

/* May the adapter switch to the other slot? 0 = yes; otherwise the reason. */
enum { AE_BACK_OK = 0, AE_BACK_NO_SLOT, AE_BACK_NOT_AETHER, AE_BACK_BAD_IMAGE };
int ae_back_check(int have_other, const char *other_project, int image_ok);
const char *ae_back_text(int why);

#ifdef __cplusplus
}
#endif
#endif
