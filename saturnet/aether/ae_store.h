/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: what the adapter keeps in its "store" flash area (192 KB, data subtype 0x40 of our
 * partition table): the last good copy of eaudunord's file, the player's own lines, the updater's notes.
 * Each kind has two places written in turn: header last, checked by SHA-256 when read, so a power cut
 * during a save leaves the copy from before. Plain C over three flash calls, tested on the PC. */
#ifndef AE_STORE_H
#define AE_STORE_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    void *ctx;
    int (*read)(void *ctx, uint32_t off, void *buf, uint32_t n);        /* 0 = ok */
    int (*write)(void *ctx, uint32_t off, const void *buf, uint32_t n); /* NOR: can only clear bits */
    int (*erase)(void *ctx, uint32_t off, uint32_t n);                  /* whole 4 KB sectors */
} ae_flash_t;

enum { AE_ST_LIST = 0, AE_ST_MINE = 1, AE_ST_UPD = 2, AE_ST_KINDS = 3 };
#define AE_ST_HEADER 64
#define AE_ST_USED 0x1A000u /* bytes of the area in use; the rest is left alone */

typedef struct {
    uint32_t seq;     /* rises with every save */
    uint32_t len;
    uint64_t version; /* the list's version (0 for the other kinds) */
    uint32_t when;    /* seconds since 1970 when it was fetched or saved; 0 = clock not set */
} ae_st_info_t;

/* Largest payload of a kind. */
uint32_t ae_store_cap(int kind);
/* Loads the newest whole record of a kind into buf. Returns its length, or -1 when there is none (never stored,
 * or both places damaged). info may be NULL. */
/* What the newest whole record of this kind is, without reading it out. 0, or -1 when there is none. */
int ae_store_info(const ae_flash_t *f, int kind, ae_st_info_t *info);
int ae_store_load(const ae_flash_t *f, int kind, void *buf, uint32_t cap, ae_st_info_t *info);
/* Saves a new record over the older place and reads it back. 0 = stored; -1 = too long, or the flash failed
 * (the record from before is still the newest whole one). */
int ae_store_save(const ae_flash_t *f, int kind, const void *data, uint32_t len, uint64_t version, uint32_t when);

#ifdef __cplusplus
}
#endif
#endif
