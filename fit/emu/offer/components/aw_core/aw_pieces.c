/* SPDX-License-Identifier: GPL-3.0-only */
#include "aw_pieces.h"
#include <string.h>

void aw_pieces_init(aw_pieces_t *p, const aw_update_ops_t *ops, const char *project, uint32_t slot_size)
{
    memset(p, 0, sizeof(*p));
    p->ops = *ops;
    strncpy(p->project, project, sizeof(p->project) - 1);
    p->slot_size = slot_size;
}

uint32_t aw_pieces_have(const aw_pieces_t *p) { return p->open ? p->u.received : 0; }
uint32_t aw_pieces_total(const aw_pieces_t *p) { return p->open ? p->total : 0; }
aw_upd_err_t aw_pieces_err(const aw_pieces_t *p) { return p->err; }
const char *aw_pieces_version(const aw_pieces_t *p) { return p->u.version; }

uint32_t aw_body_wait_s(uint32_t content_len)
{
    return content_len > AW_BODY_LONG_BYTES ? AW_BODY_WAIT_LONG_S : AW_BODY_WAIT_SHORT_S;
}

/* the open image is given up: the checker drops a begun write, once */
static void drop(aw_pieces_t *p)
{
    if (p->open) {
        (void)aw_update_finish(&p->u);
        p->open = 0;
    }
    p->reading = 0;
}

void aw_pieces_tick(aw_pieces_t *p, uint32_t now_ms)
{
    if (p->open && !p->reading && (uint32_t)(now_ms - p->last_ms) > AW_PCS_WAIT_MS) {
        drop(p);
        p->stats.dropped++;
    }
}

aw_pcs_offer_t aw_pieces_offer(aw_pieces_t *p, uint32_t total, uint32_t off, uint32_t len, int keep, int hold,
                               uint32_t now_ms)
{
    p->reading = 0;                     /* a body that never reached its end */
    aw_pieces_tick(p, now_ms);
    if (hold) {
        return AW_PCS_HOLD;
    }
    if (len == 0 || off > total || len > total - off) {
        p->err = AW_UPD_ERR_OVERRUN;
        return AW_PCS_BAD;
    }
    if (!keep && (off != 0 || len != total)) {
        p->err = AW_UPD_ERR_SIZE;
        return AW_PCS_BAD;
    }
    if (keep && p->open && total == p->total) {
        if (off > p->u.received) {
            p->stats.at++;
            return AW_PCS_AT;
        }
        p->skip = p->u.received - off;
        if (p->skip) {
            p->stats.again++;
        }
    } else {
        aw_upd_err_t e;

        if (off != 0) {
            p->stats.at++;
            return AW_PCS_AT;
        }
        drop(p);
        e = aw_update_begin(&p->u, &p->ops, p->project, total, p->slot_size);
        if (e != AW_UPD_OK) {
            p->err = e;
            return AW_PCS_BAD;
        }
        p->open = 1;
        p->total = total;
        p->skip = 0;
        p->stats.starts++;
    }
    p->err = AW_UPD_OK;
    p->keep = keep ? 1 : 0;
    p->reading = 1;
    p->left = len;
    p->stats.pieces++;
    return AW_PCS_GO;
}

aw_upd_err_t aw_pieces_feed(aw_pieces_t *p, const uint8_t *data, size_t n, uint32_t now_ms)
{
    size_t s;

    if (!p->reading) {
        return AW_UPD_ERR_STATE;
    }
    if (!p->open) {
        return p->err;                  /* refused earlier in this body */
    }
    if (n > p->left) {
        return AW_UPD_ERR_OVERRUN;      /* more than the piece said: not taken */
    }
    p->left -= (uint32_t)n;
    (void)now_ms;
    s = n < p->skip ? n : p->skip;
    p->skip -= (uint32_t)s;
    data += s;
    n -= s;
    if (n) {
        aw_upd_err_t e = aw_update_feed(&p->u, data, n);

        if (e != AW_UPD_OK) {           /* the checker dropped the write */
            p->err = e;
            p->open = 0;
            p->stats.failed++;
            return e;
        }
    }
    return AW_UPD_OK;
}

aw_pcs_end_t aw_pieces_end(aw_pieces_t *p, uint32_t now_ms)
{
    if (!p->reading) {
        p->err = AW_UPD_ERR_STATE;
        return AW_PCS_FAILED;
    }
    p->reading = 0;
    p->last_ms = now_ms;
    if (!p->open) {
        return AW_PCS_FAILED;
    }
    if (p->u.received == p->total) {
        aw_upd_err_t e = aw_update_finish(&p->u);

        p->open = 0;
        if (e == AW_UPD_OK) {
            p->stats.done++;
            return AW_PCS_DONE;
        }
        p->err = e;
        p->stats.failed++;
        return AW_PCS_FAILED;
    }
    if (!p->keep) {
        drop(p);
        p->err = AW_UPD_ERR_TRUNCATED;
        p->stats.failed++;
        return AW_PCS_FAILED;
    }
    return AW_PCS_MORE;
}
