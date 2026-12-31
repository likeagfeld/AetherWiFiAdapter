/* SHA-256 (FIPS 180-4), small and portable, so the same code is tested on the PC and runs on the adapter. */
#ifndef AW_SHA256_H
#define AW_SHA256_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t h[8];
    uint64_t total;
    uint8_t buf[64];
    uint8_t fill;
} aw_sha256_t;

void aw_sha256_init(aw_sha256_t *c);
void aw_sha256_update(aw_sha256_t *c, const uint8_t *p, size_t n);
void aw_sha256_final(aw_sha256_t *c, uint8_t out[32]);

#endif
