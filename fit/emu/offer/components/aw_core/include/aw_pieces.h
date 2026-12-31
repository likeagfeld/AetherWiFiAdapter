/* SPDX-License-Identifier: GPL-3.0-only */
/* A firmware upload in pieces that can be sent again, on top of the upload checker (aw_update).
 * The checker and the flash take bytes in order only, so the count of bytes taken is the one truth: a piece is
 * taken at that count or below it (what lies below was taken before and is skipped), never above it. A piece cut
 * short keeps what arrived. The boot slot changes only when the last byte came and every check of the checker
 * passed. The state is in memory: after a restart an upload starts at 0. No hardware access. */
#ifndef AW_PIECES_H
#define AW_PIECES_H
#include "aw_update.h"

#define AW_PCS_WAIT_MS 600000u    /* a half-sent image waits this long for its next piece, then it is dropped */

typedef enum {
    AW_PCS_GO = 0,   /* send the body: aw_pieces_feed, then aw_pieces_end */
    AW_PCS_AT,       /* not from there: the answer says where (aw_pieces_have) */
    AW_PCS_HOLD,     /* not now (the caller's reason, e.g. a call is up): nothing changed */
    AW_PCS_BAD       /* refused: aw_pieces_err says why; nothing is open */
} aw_pcs_offer_t;

typedef enum {
    AW_PCS_MORE = 0, /* kept; more pieces to come */
    AW_PCS_DONE,     /* all checks passed and the boot slot was changed */
    AW_PCS_FAILED    /* refused: aw_pieces_err says why; nothing is open */
} aw_pcs_end_t;

typedef struct {
    aw_update_t u;
    aw_update_ops_t ops;
    char project[32];
    uint32_t slot_size;
    uint8_t open;         /* an image is part-way in */
    uint8_t keep;         /* of the piece being read: a cut leaves the image open */
    uint8_t reading;      /* between a GO and its end */
    uint32_t total;
    uint32_t skip;        /* bytes of the piece being read that were taken before */
    uint32_t left;        /* bytes of the piece being read still to come */
    uint32_t last_ms;
    aw_upd_err_t err;
    struct { uint32_t starts, pieces, again, at, dropped, done, failed; } stats;
} aw_pieces_t;

void aw_pieces_init(aw_pieces_t *p, const aw_update_ops_t *ops, const char *project, uint32_t slot_size);
/* A piece of `len` bytes at offset `off` of an image of `total` bytes is about to arrive.
 * keep 0: the whole image in one body, the way before pieces: a cut drops it at once.
 * hold not 0: the caller may not write now. */
aw_pcs_offer_t aw_pieces_offer(aw_pieces_t *p, uint32_t total, uint32_t off, uint32_t len, int keep, int hold,
                               uint32_t now_ms);
/* Bytes of the piece, in order. Not AW_UPD_OK: the image was refused; read the rest of the body and drop it. */
aw_upd_err_t aw_pieces_feed(aw_pieces_t *p, const uint8_t *data, size_t n, uint32_t now_ms);
/* The piece's body ended, whole or cut. */
aw_pcs_end_t aw_pieces_end(aw_pieces_t *p, uint32_t now_ms);
/* Drops an image that waited too long. Also done by every offer. */
void aw_pieces_tick(aw_pieces_t *p, uint32_t now_ms);
uint32_t aw_pieces_have(const aw_pieces_t *p);     /* bytes taken of the open image; 0 when none is open */
uint32_t aw_pieces_total(const aw_pieces_t *p);    /* of the open image; 0 when none is open */
aw_upd_err_t aw_pieces_err(const aw_pieces_t *p);
const char *aw_pieces_version(const aw_pieces_t *p);
/* What a body of that many bytes may stand still, in seconds, before the server gives it up. Measured on the
 * adapter 2026-12-24: on a weak link a body stood still longer than the server's 10 s. */
#define AW_BODY_WAIT_SHORT_S 10u
#define AW_BODY_WAIT_LONG_S 60u
#define AW_BODY_LONG_BYTES 4096u
uint32_t aw_body_wait_s(uint32_t content_len);

#endif
