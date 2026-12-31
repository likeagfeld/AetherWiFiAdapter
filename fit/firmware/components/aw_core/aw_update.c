#include "aw_update.h"
#include <string.h>

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static aw_upd_err_t fail(aw_update_t *u, aw_upd_err_t e)
{
    if (u->state != AW_UPD_FAILED) {
        if (u->begun && u->ops.abort) {
            u->ops.abort(u->ops.ctx);
        }
        u->begun = 0;
        u->state = AW_UPD_FAILED;
        u->err = e;
    }
    return u->err;
}

aw_upd_err_t aw_update_begin(aw_update_t *u, const aw_update_ops_t *ops, const char *project,
                             uint32_t declared_size, uint32_t slot_size)
{
    memset(u, 0, sizeof(*u));
    u->ops = *ops;
    strncpy(u->project, project, sizeof(u->project) - 1);
    u->declared = declared_size;
    u->slot_size = slot_size;
    u->state = AW_UPD_HEADER;
    u->xor_sum = 0xEF;
    aw_sha256_init(&u->sha);
    if (declared_size < AW_UPD_MIN_SIZE || declared_size > slot_size) {
        return fail(u, AW_UPD_ERR_SIZE);
    }
    return AW_UPD_OK;
}

static aw_upd_err_t check_head(aw_update_t *u)
{
    const uint8_t *h = u->head;
    const char *name = (const char *)h + 32 + 48;

    if (h[0] != 0xE9) {
        return AW_UPD_ERR_MAGIC;
    }
    if (h[1] == 0 || h[1] > AW_UPD_MAX_SEGMENTS) {
        return AW_UPD_ERR_SEGMENTS;
    }
    if ((uint16_t)(h[12] | (h[13] << 8)) != AW_UPD_CHIP_ESP32) {
        return AW_UPD_ERR_CHIP;
    }
    if (h[23] != 1) {
        return AW_UPD_ERR_HASH;
    }
    if (le32(h + 32) != 0xABCD5432u) {
        return AW_UPD_ERR_APPDESC;
    }
    if (strnlen(name, 32) != strlen(u->project) || strncmp(name, u->project, 32) != 0) {
        return AW_UPD_ERR_PROJECT;
    }
    memcpy(u->version, h + 32 + 16, 32);
    u->version[32] = 0;
    return AW_UPD_OK;
}

/* Walks the image structure over bytes [p, p+n) that start at file offset `at`. */
static aw_upd_err_t walk(aw_update_t *u, const uint8_t *p, size_t n, uint32_t at)
{
    while (n) {
        if (u->in_tail) {
            uint32_t digest_at = u->tail_at + 1;
            if (at < u->tail_at) {
                /* padding */
            } else if (at == u->tail_at) {
                if (*p != u->xor_sum) {
                    return AW_UPD_ERR_CHECKSUM;
                }
            } else if (at - digest_at < 32) {
                u->digest_rx[at - digest_at] = *p;
                p++; n--; at++;
                continue; /* the digest itself is not hashed */
            } else {
                return AW_UPD_ERR_OVERRUN;
            }
            aw_sha256_update(&u->sha, p, 1);
            p++; n--; at++;
        } else if (u->data_left) {
            size_t take = n < u->data_left ? n : u->data_left;
            for (size_t i = 0; i < take; i++) {
                u->xor_sum ^= p[i];
            }
            aw_sha256_update(&u->sha, p, take);
            u->data_left -= (uint32_t)take;
            p += take; n -= take; at += (uint32_t)take;
            if (!u->data_left && !u->seg_left) {
                u->in_tail = 1;
                u->tail_at = at | 15u; /* checksum byte ends the 16-byte block */
                if (u->tail_at + 33u != u->declared) {
                    return AW_UPD_ERR_SEGMENTS;
                }
            }
        } else {
            /* segment header */
            u->hdr[u->hdr_fill++] = *p;
            aw_sha256_update(&u->sha, p, 1);
            p++; n--; at++;
            if (u->hdr_fill == 8) {
                u->hdr_fill = 0;
                u->data_left = le32(u->hdr + 4);
                u->seg_left--;
                if (u->data_left == 0 || u->data_left > u->declared - at) {
                    return AW_UPD_ERR_SEGMENTS;
                }
            }
        }
    }
    return AW_UPD_OK;
}

/* Checks bytes [p, p+n) at file offset `at`, then writes them (with `lead` earlier bytes that were
 * already checked and sit right before p). */
static aw_upd_err_t body(aw_update_t *u, const uint8_t *p, size_t n, uint32_t at, size_t lead)
{
    aw_upd_err_t e = walk(u, p, n, at);

    if (e != AW_UPD_OK) {
        return fail(u, e);
    }
    if (u->ops.write(u->ops.ctx, p - lead, n + lead) != 0) {
        return fail(u, AW_UPD_ERR_WRITE);
    }
    return AW_UPD_OK;
}

aw_upd_err_t aw_update_feed(aw_update_t *u, const uint8_t *data, size_t len)
{
    if (u->state == AW_UPD_FAILED) {
        return u->err;
    }
    if (u->state != AW_UPD_HEADER && u->state != AW_UPD_BODY) {
        return fail(u, AW_UPD_ERR_STATE);
    }
    if (len > u->declared - u->received) {
        return fail(u, AW_UPD_ERR_OVERRUN);
    }
    while (len) {
        if (u->state == AW_UPD_HEADER) {
            size_t take = AW_UPD_HEAD - u->head_fill;
            aw_upd_err_t e;
            if (take > len) {
                take = len;
            }
            memcpy(u->head + u->head_fill, data, take);
            u->head_fill = (uint16_t)(u->head_fill + take);
            u->received += (uint32_t)take;
            data += take;
            len -= take;
            if (u->head_fill < AW_UPD_HEAD) {
                break;
            }
            e = check_head(u);
            if (e != AW_UPD_OK) {
                return fail(u, e);
            }
            if (u->ops.begin(u->ops.ctx, u->declared) != 0) {
                return fail(u, AW_UPD_ERR_WRITE);
            }
            u->begun = 1;
            u->state = AW_UPD_BODY;
            u->seg_left = u->head[1];
            aw_sha256_update(&u->sha, u->head, 24);
            e = body(u, u->head + 24, AW_UPD_HEAD - 24, 24, 24);
            if (e != AW_UPD_OK) {
                return e;
            }
        } else {
            aw_upd_err_t e = body(u, data, len, u->received, 0);
            if (e != AW_UPD_OK) {
                return e;
            }
            u->received += (uint32_t)len;
            len = 0;
        }
    }
    return AW_UPD_OK;
}

aw_upd_err_t aw_update_finish(aw_update_t *u)
{
    uint8_t digest[32];

    if (u->state == AW_UPD_FAILED) {
        return u->err;
    }
    if (u->state == AW_UPD_DONE) {
        return fail(u, AW_UPD_ERR_STATE);
    }
    if (u->state != AW_UPD_BODY || u->received != u->declared) {
        return fail(u, AW_UPD_ERR_TRUNCATED);
    }
    aw_sha256_final(&u->sha, digest);
    if (memcmp(digest, u->digest_rx, 32) != 0) {
        return fail(u, AW_UPD_ERR_HASH);
    }
    if (u->ops.end(u->ops.ctx) != 0) {
        u->begun = 0; /* the flash layer closed its handle itself */
        return fail(u, AW_UPD_ERR_WRITE);
    }
    u->begun = 0;
    if (u->ops.set_boot(u->ops.ctx) != 0) {
        return fail(u, AW_UPD_ERR_WRITE);
    }
    u->state = AW_UPD_DONE;
    return AW_UPD_OK;
}

const char *aw_update_err_text(aw_upd_err_t e)
{
    switch (e) {
    case AW_UPD_OK: return "ok";
    case AW_UPD_ERR_SIZE: return "wrong size for this adapter";
    case AW_UPD_ERR_MAGIC: return "not a firmware file";
    case AW_UPD_ERR_CHIP: return "made for another chip";
    case AW_UPD_ERR_APPDESC: return "not a firmware file";
    case AW_UPD_ERR_PROJECT: return "not a firmware for this adapter and the way it was installed";
    case AW_UPD_ERR_SEGMENTS: return "file is damaged";
    case AW_UPD_ERR_CHECKSUM: return "file is damaged";
    case AW_UPD_ERR_HASH: return "file is damaged";
    case AW_UPD_ERR_TRUNCATED: return "upload stopped early";
    case AW_UPD_ERR_OVERRUN: return "file is damaged";
    case AW_UPD_ERR_WRITE: return "could not write to the adapter";
    default: return "update not possible now";
    }
}

int aw_bootguard_on_boot(uint8_t *pending, uint8_t *tries, int running_is_new)
{
    if (!*pending) {
        return 0;
    }
    if (!running_is_new) {
        /* The bootloader already went back by itself: nothing left to guard. */
        *pending = 0;
        *tries = 0;
        return 0;
    }
    if (*tries >= AW_BOOT_TRIES) {
        *pending = 0;
        *tries = 0;
        return 1;
    }
    (*tries)++;
    return 0;
}

void aw_bootguard_confirm(uint8_t *pending, uint8_t *tries)
{
    *pending = 0;
    *tries = 0;
}
