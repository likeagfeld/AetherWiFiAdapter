/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: see ae_store.h.
 * A record: 64-byte header, then the payload.
 *   0 "AEST" | 4 format (1) | 5 kind | 6 two zero bytes | 8 seq | 12 len | 16 version (8) | 24 when | 28 four zero bytes
 *   32 SHA-256 over bytes 0..31 and the payload.        Numbers little-endian. */
#include "ae_store.h"
#include "aw_sha256.h"
#include <string.h>

#define SECTOR 4096u
static const struct { uint32_t base, size; } PLACE[AE_ST_KINDS] = {{0x00000, 0x8000}, {0x10000, 0x4000}, {0x18000, 0x1000}};

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

uint32_t ae_store_cap(int kind)
{
    return kind >= 0 && kind < AE_ST_KINDS ? PLACE[kind].size - AE_ST_HEADER : 0;
}

/* Is the record at this place whole? 1 and *info when it is. */
static int whole(const ae_flash_t *f, int kind, int slot, ae_st_info_t *info)
{
    uint8_t h[AE_ST_HEADER], piece[256], sum[32];
    uint32_t off = PLACE[kind].base + (uint32_t)slot * PLACE[kind].size, len;
    aw_sha256_t c;
    if (f->read(f->ctx, off, h, sizeof h)) return 0;
    if (memcmp(h, "AEST", 4) || h[4] != 1 || h[5] != kind) return 0;
    len = get32(h + 12);
    if (len > ae_store_cap(kind)) return 0;
    aw_sha256_init(&c);
    aw_sha256_update(&c, h, 32);
    for (uint32_t i = 0; i < len;) {
        uint32_t k = len - i > sizeof piece ? (uint32_t)sizeof piece : len - i;
        if (f->read(f->ctx, off + AE_ST_HEADER + i, piece, k)) return 0;
        aw_sha256_update(&c, piece, k);
        i += k;
    }
    aw_sha256_final(&c, sum);
    if (memcmp(sum, h + 32, 32)) return 0;
    info->seq = get32(h + 8);
    info->len = len;
    info->version = (uint64_t)get32(h + 16) | (uint64_t)get32(h + 20) << 32;
    info->when = get32(h + 24);
    return 1;
}

/* The newest whole record's place (0 or 1), or -1. */
static int newest(const ae_flash_t *f, int kind, ae_st_info_t *info)
{
    ae_st_info_t a, b;
    int ha = whole(f, kind, 0, &a), hb = whole(f, kind, 1, &b);
    if (ha && (!hb || (int32_t)(a.seq - b.seq) > 0)) { *info = a; return 0; }
    if (hb) { *info = b; return 1; }
    return -1;
}

int ae_store_info(const ae_flash_t *f, int kind, ae_st_info_t *info)
{
    if (kind < 0 || kind >= AE_ST_KINDS) return -1;
    return newest(f, kind, info) < 0 ? -1 : 0;
}

int ae_store_load(const ae_flash_t *f, int kind, void *buf, uint32_t cap, ae_st_info_t *info)
{
    ae_st_info_t i;
    int slot;
    if (kind < 0 || kind >= AE_ST_KINDS) return -1;
    slot = newest(f, kind, &i);
    if (slot < 0 || i.len > cap) return -1;
    if (i.len && f->read(f->ctx, PLACE[kind].base + (uint32_t)slot * PLACE[kind].size + AE_ST_HEADER, buf, i.len)) return -1;
    if (info) *info = i;
    return (int)i.len;
}

int ae_store_save(const ae_flash_t *f, int kind, const void *data, uint32_t len, uint64_t version, uint32_t when)
{
    uint8_t h[AE_ST_HEADER];
    ae_st_info_t i, check;
    aw_sha256_t c;
    uint32_t off, sectors;
    int slot;
    if (kind < 0 || kind >= AE_ST_KINDS || len > ae_store_cap(kind)) return -1;
    slot = newest(f, kind, &i);
    if (slot < 0) i.seq = 0;
    slot = slot == 0 ? 1 : 0;                              /* never the place of the newest whole record */
    off = PLACE[kind].base + (uint32_t)slot * PLACE[kind].size;
    memset(h, 0, sizeof h);
    memcpy(h, "AEST", 4);
    h[4] = 1;
    h[5] = (uint8_t)kind;
    put32(h + 8, i.seq + 1);
    put32(h + 12, len);
    put32(h + 16, (uint32_t)version);
    put32(h + 20, (uint32_t)(version >> 32));
    put32(h + 24, when);
    aw_sha256_init(&c);
    aw_sha256_update(&c, h, 32);
    aw_sha256_update(&c, data, len);
    aw_sha256_final(&c, h + 32);
    sectors = (AE_ST_HEADER + len + SECTOR - 1) / SECTOR;
    if (f->erase(f->ctx, off, sectors * SECTOR)) return -1;
    if (len && f->write(f->ctx, off + AE_ST_HEADER, data, len)) return -1;
    if (f->write(f->ctx, off, h, sizeof h)) return -1;      /* the header last: until it is there, the record does not count */
    return whole(f, kind, slot, &check) && check.seq == i.seq + 1 ? 0 : -1;
}
