/* Firmware upload checker: a byte-stream state machine between the portal's upload handler and the
 * flash. It writes into the slot that is NOT running and only asks for the boot slot to change after
 * every check passed. No hardware access: flash calls go through aw_update_ops_t (mocked in tests).
 *
 * Image layout checked (ESP-IDF application image, per esp_app_format.h of the pinned ESP-IDF):
 *   24-byte header (magic 0xE9, segment count, ..., chip id at 12, hash-appended flag at 23),
 *   segments (8-byte header: load address, length; then data; the first one starts with the
 *   application description: magic 0xABCD5432, version at +16, project name at +48),
 *   zero padding so that the next byte ends a 16-byte block, one XOR checksum byte (0xEF ^ all
 *   segment data), then a 32-byte SHA-256 of everything before it. */
#ifndef AW_UPDATE_H
#define AW_UPDATE_H
#include <stddef.h>
#include <stdint.h>
#include "aw_sha256.h"

#define AW_UPD_HEAD 256u          /* bytes held back until the header checks pass */
#define AW_UPD_MIN_SIZE 4096u
#define AW_UPD_MAX_SEGMENTS 16u
#define AW_UPD_CHIP_ESP32 0x0000u

typedef enum {
    AW_UPD_OK = 0,
    AW_UPD_ERR_STATE,     /* called in the wrong order */
    AW_UPD_ERR_SIZE,      /* declared size missing, too small or larger than the slot */
    AW_UPD_ERR_MAGIC,     /* not an ESP application image */
    AW_UPD_ERR_CHIP,      /* built for another chip */
    AW_UPD_ERR_APPDESC,   /* no application description where it must be */
    AW_UPD_ERR_PROJECT,   /* another project's firmware */
    AW_UPD_ERR_SEGMENTS,  /* segment table does not match the declared size */
    AW_UPD_ERR_CHECKSUM,  /* XOR checksum byte wrong */
    AW_UPD_ERR_HASH,      /* no appended SHA-256, or it does not match */
    AW_UPD_ERR_TRUNCATED, /* upload ended early */
    AW_UPD_ERR_OVERRUN,   /* more bytes than declared */
    AW_UPD_ERR_WRITE,     /* the flash layer refused */
} aw_upd_err_t;

typedef struct {
    int (*begin)(void *ctx, uint32_t image_size);            /* 0 = ok */
    int (*write)(void *ctx, const uint8_t *data, size_t len);
    int (*end)(void *ctx);                                   /* close + the flash layer's own verify */
    int (*set_boot)(void *ctx);                              /* make the written slot the boot slot */
    void (*abort)(void *ctx);                                /* drop a begun write */
    void *ctx;
} aw_update_ops_t;

typedef enum { AW_UPD_IDLE = 0, AW_UPD_HEADER, AW_UPD_BODY, AW_UPD_DONE, AW_UPD_FAILED } aw_upd_state_t;

typedef struct {
    aw_update_ops_t ops;
    aw_upd_state_t state;
    aw_upd_err_t err;
    uint32_t declared, slot_size, received;
    uint8_t begun;
    char project[32];
    char version[33];     /* of the uploaded image, for the answer */
    /* image walk */
    uint8_t seg_left;     /* segments still to come */
    uint8_t hdr_fill;     /* bytes of the current segment header collected */
    uint8_t hdr[8];
    uint8_t in_tail;      /* past the last segment */
    uint8_t xor_sum;
    uint32_t data_left;   /* bytes left in the current segment */
    uint32_t tail_at;     /* offset of the checksum byte */
    uint8_t digest_rx[32];
    aw_sha256_t sha;
    uint16_t head_fill;
    uint8_t head[AW_UPD_HEAD];
} aw_update_t;

/* declared_size = the upload's Content-Length; slot_size = size of the slot to write. */
aw_upd_err_t aw_update_begin(aw_update_t *u, const aw_update_ops_t *ops, const char *project,
                             uint32_t declared_size, uint32_t slot_size);
aw_upd_err_t aw_update_feed(aw_update_t *u, const uint8_t *data, size_t len);
/* Call when the upload ended (for any reason). Only AW_UPD_OK means the boot slot was changed. */
aw_upd_err_t aw_update_finish(aw_update_t *u);
const char *aw_update_err_text(aw_upd_err_t e);

/* Boot guard for a just-updated image, independent of the bootloader's own rollback:
 * the updater sets *pending = 1, *tries = 0 before restarting. Call once per boot;
 * running_is_new = the slot now running is the one the update wrote.
 * Returns 1 when the new image used up its tries without being confirmed: go back. */
#define AW_BOOT_TRIES 3u
int aw_bootguard_on_boot(uint8_t *pending, uint8_t *tries, int running_is_new);
void aw_bootguard_confirm(uint8_t *pending, uint8_t *tries);

#endif
