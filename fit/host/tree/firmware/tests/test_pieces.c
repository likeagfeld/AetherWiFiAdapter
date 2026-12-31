/* SPDX-License-Identifier: GPL-3.0-only */
#include "t.h"
#include "aw_pieces.h"

#define PROJECT "aether-wifi-adapter"
#define SLOT 0x1E0000u
#define PIECE 4096u

typedef struct {
    int begins, ends, boots, aborts;
    size_t written;
    uint8_t data[300000];
    int fail_write_after;
} flash_t;

static flash_t fl;
static int f_begin(void *c, uint32_t size) { flash_t *f = c; (void)size; f->begins++; f->written = 0; return 0; }
static int f_write(void *c, const uint8_t *d, size_t n)
{
    flash_t *f = c;
    if (f->fail_write_after >= 0 && f->written + n > (size_t)f->fail_write_after) return -1;
    if (f->written + n > sizeof(f->data)) return -1;
    memcpy(f->data + f->written, d, n);
    f->written += n;
    return 0;
}
static int f_end(void *c) { ((flash_t *)c)->ends++; return 0; }
static int f_boot(void *c) { ((flash_t *)c)->boots++; return 0; }
static void f_abort(void *c) { ((flash_t *)c)->aborts++; }
static aw_update_ops_t ops = {f_begin, f_write, f_end, f_boot, f_abort, &fl};

static uint8_t img[300000];
static size_t img_len;

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static void build(size_t seg2, unsigned seed)
{
    size_t n = 0, seg1 = 0x200, pad_at;
    uint8_t x = 0xEF;
    aw_sha256_t c;

    t_seed = seed;
    memset(img, 0, sizeof(img));
    img[0] = 0xE9; img[1] = 2; img[2] = 2; img[3] = 0x20;
    img[14] = 1; img[23] = 1;
    n = 24;
    put32(img + n, 0x3F400020); put32(img + n + 4, (uint32_t)seg1); n += 8;
    put32(img + n, 0xABCD5432);
    strcpy((char *)img + n + 16, "0.9.9");
    strcpy((char *)img + n + 48, PROJECT);
    for (size_t i = 112; i < seg1; i++) img[n + i] = (uint8_t)t_rand();
    n += seg1;
    put32(img + n, 0x40080000); put32(img + n + 4, (uint32_t)seg2); n += 8;
    for (size_t i = 0; i < seg2; i++) img[n + i] = (uint8_t)t_rand();
    n += seg2;
    pad_at = n;
    for (size_t i = 32; i < 32 + seg1; i++) x ^= img[i];
    for (size_t i = 32 + seg1 + 8; i < pad_at; i++) x ^= img[i];
    n |= 15;
    img[n++] = x;
    img_len = n + 32;
    aw_sha256_init(&c);
    aw_sha256_update(&c, img, img_len - 32);
    aw_sha256_final(&c, img + img_len - 32);
}

static aw_pieces_t P;
static uint32_t now;

static void fresh(void)
{
    memset(&fl, 0, sizeof(fl));
    fl.fail_write_after = -1;
    aw_pieces_init(&P, &ops, PROJECT, SLOT);
    now = 1000;
}

/* one piece: offered at off, `arrive` of its `len` bytes come (a cut when fewer), in reads of 1,024 */
static int piece(uint32_t off, uint32_t len, uint32_t arrive, aw_pcs_end_t *end)
{
    aw_pcs_offer_t o = aw_pieces_offer(&P, (uint32_t)img_len, off, len, 1, 0, now);

    if (o != AW_PCS_GO) return (int)o;
    for (uint32_t at = 0; at < arrive; at += 1024) {
        uint32_t n = arrive - at < 1024 ? arrive - at : 1024;
        (void)aw_pieces_feed(&P, img + off + at, n, now);
    }
    *end = aw_pieces_end(&P, now);
    return 0;
}

static void installed_whole_after(int drops)
{
    CHECK_EQ(fl.boots, 1);
    CHECK_EQ(fl.ends, 1);
    CHECK_EQ(fl.aborts, drops);
    CHECK_EQ(fl.written, img_len);
    CHECK(memcmp(fl.data, img, img_len) == 0);      /* what the flash got is the file, byte for byte */
    CHECK(strcmp(aw_pieces_version(&P), "0.9.9") == 0);
    CHECK_EQ(aw_pieces_have(&P), 0);                /* nothing is open afterwards */
}

#define installed_whole() installed_whole_after(0)

int main(void)
{
    aw_pcs_end_t e = AW_PCS_FAILED;
    uint32_t off;

    build(200000, 7);

    /* 1. in order, piece by piece: installed, and only at the last byte */
    fresh();
    for (off = 0; off < img_len; off += PIECE) {
        uint32_t len = img_len - off < PIECE ? (uint32_t)(img_len - off) : PIECE;
        CHECK_EQ(fl.boots, 0);
        CHECK_EQ(piece(off, len, len, &e), 0);
        CHECK_EQ(e, off + len == img_len ? AW_PCS_DONE : AW_PCS_MORE);
        if (off + len < img_len) CHECK_EQ(aw_pieces_have(&P), off + len);
    }
    installed_whole();
    CHECK_EQ(P.stats.done, 1);

    /* 2. a link that stalls: a piece cut after some bytes keeps them; the sender asks where and goes on from
     * there, or sends the whole piece again: both install the same file */
    for (int again = 0; again < 2; again++) {
        fresh();
        for (off = 0; off < img_len;) {
            uint32_t len = img_len - off < PIECE ? (uint32_t)(img_len - off) : PIECE;
            uint32_t cut = (off / PIECE) % 3 == 1 ? 1 + t_rand() % (len - 1) : len;

            CHECK_EQ(piece(off, len, cut, &e), 0);
            if (cut < len) {
                CHECK_EQ(e, AW_PCS_MORE);
                CHECK_EQ(aw_pieces_have(&P), off + cut);
                CHECK_EQ(fl.boots, 0);
                if (again) {                          /* the same piece from its start */
                    CHECK_EQ(piece(off, len, len, &e), 0);
                    off += len;
                } else {                              /* from where the adapter says */
                    off += cut;
                }
            } else {
                off += len;
            }
        }
        CHECK_EQ(e, AW_PCS_DONE);
        installed_whole();
        CHECK(P.stats.again > 0 || !again);
    }

    /* 3. a piece sent twice (its answer was lost): acknowledged, not written twice */
    fresh();
    for (off = 0; off < img_len; off += PIECE) {
        uint32_t len = img_len - off < PIECE ? (uint32_t)(img_len - off) : PIECE;
        size_t w;
        CHECK_EQ(piece(off, len, len, &e), 0);
        if (off + len == img_len) break;
        w = fl.written;
        CHECK_EQ(piece(off, len, len, &e), 0);
        CHECK_EQ(e, AW_PCS_MORE);
        CHECK_EQ(fl.written, w);
        CHECK_EQ(aw_pieces_have(&P), off + len);
        if (off >= PIECE) {                           /* and an older one */
            CHECK_EQ(piece(off - PIECE, PIECE, PIECE, &e), 0);
            CHECK_EQ(fl.written, w);
        }
    }
    CHECK_EQ(e, AW_PCS_DONE);
    installed_whole();

    /* 4. a piece from further on than what was taken: refused, told where, nothing changed */
    fresh();
    CHECK_EQ(piece(0, PIECE, PIECE, &e), 0);
    CHECK_EQ(piece(2 * PIECE, PIECE, PIECE, &e), AW_PCS_AT);
    CHECK_EQ(aw_pieces_have(&P), PIECE);
    CHECK_EQ(piece(PIECE + 1, PIECE, PIECE, &e), AW_PCS_AT);
    CHECK_EQ(piece(PIECE, PIECE, PIECE, &e), 0);
    CHECK_EQ(aw_pieces_have(&P), 2 * PIECE);
    /* with nothing open only offset 0 starts */
    fresh();
    CHECK_EQ(piece(PIECE, PIECE, PIECE, &e), AW_PCS_AT);
    CHECK_EQ(aw_pieces_have(&P), 0);
    CHECK_EQ(fl.begins, 0);

    /* 5. the last piece never comes: never installed; after the wait the half image is dropped, once */
    fresh();
    for (off = 0; off + PIECE < img_len; off += PIECE) CHECK_EQ(piece(off, PIECE, PIECE, &e), 0);
    CHECK_EQ(e, AW_PCS_MORE);
    CHECK_EQ(fl.boots, 0);
    CHECK_EQ(fl.ends, 0);
    now += AW_PCS_WAIT_MS;
    aw_pieces_tick(&P, now);
    CHECK_EQ(aw_pieces_have(&P), off);                /* at the limit it still waits */
    CHECK_EQ(fl.aborts, 0);
    now += 1;
    aw_pieces_tick(&P, now);
    CHECK_EQ(aw_pieces_have(&P), 0);
    CHECK_EQ(fl.aborts, 1);
    CHECK_EQ(fl.boots, 0);
    aw_pieces_tick(&P, now + 5);
    CHECK_EQ(fl.aborts, 1);
    CHECK_EQ(P.stats.dropped, 1);
    CHECK_EQ(piece(off, (uint32_t)(img_len - off), (uint32_t)(img_len - off), &e), AW_PCS_AT);   /* the late last piece */
    CHECK_EQ(fl.boots, 0);
    /* each piece that comes moves the wait on */
    fresh();
    CHECK_EQ(piece(0, PIECE, PIECE, &e), 0);
    now += AW_PCS_WAIT_MS;
    CHECK_EQ(piece(PIECE, PIECE, PIECE, &e), 0);
    now += AW_PCS_WAIT_MS;
    aw_pieces_tick(&P, now);
    CHECK_EQ(aw_pieces_have(&P), 2 * PIECE);
    /* an offer after the wait finds nothing open: the old one is dropped before it is looked at */
    now += AW_PCS_WAIT_MS + 1;
    CHECK_EQ(piece(2 * PIECE, PIECE, PIECE, &e), AW_PCS_AT);
    CHECK_EQ(aw_pieces_have(&P), 0);
    CHECK_EQ(fl.aborts, 1);

    /* 6. a new upload from 0 over a half-done one: the same file goes on by skipping; another size starts
     * afresh and the old write is dropped */
    fresh();
    CHECK_EQ(piece(0, PIECE, PIECE, &e), 0);
    CHECK_EQ(piece(PIECE, PIECE, PIECE, &e), 0);
    CHECK_EQ(piece(0, PIECE, PIECE, &e), 0);
    CHECK_EQ(aw_pieces_have(&P), 2 * PIECE);
    CHECK_EQ(fl.begins, 1);
    {
        static uint8_t first[sizeof(img)];
        size_t first_len = img_len;

        memcpy(first, img, img_len);
        build(150000, 99);                            /* another image, another size */
        CHECK(img_len != first_len);
        CHECK_EQ(piece(PIECE, PIECE, PIECE, &e), AW_PCS_AT);     /* not from the middle */
        CHECK_EQ(aw_pieces_have(&P), 2 * PIECE);                 /* the old one still waits */
        CHECK_EQ(fl.aborts, 0);
        for (off = 0; off < img_len; off += PIECE) {
            uint32_t len = img_len - off < PIECE ? (uint32_t)(img_len - off) : PIECE;
            CHECK_EQ(piece(off, len, len, &e), 0);
        }
        CHECK_EQ(fl.aborts, 1);
        CHECK_EQ(fl.begins, 2);
        CHECK_EQ(e, AW_PCS_DONE);
        installed_whole_after(1);       /* the old half image was dropped, once */
        /* another file of the SAME size sent from 0 over a half-done one: its first bytes are skipped, so the
         * mix is refused at the end by the checker's hash and never installed; the next try from 0 is clean */
        fresh();
        build(200000, 8);
        CHECK_EQ(img_len, first_len);
        {
            static uint8_t second[sizeof(img)];
            memcpy(second, img, img_len);
            memcpy(img, first, img_len);
            CHECK_EQ(piece(0, PIECE, PIECE, &e), 0);
            CHECK_EQ(piece(PIECE, PIECE, PIECE, &e), 0);
            memcpy(img, second, img_len);
            for (off = 0; off < img_len; off += PIECE) {
                uint32_t len = img_len - off < PIECE ? (uint32_t)(img_len - off) : PIECE;
                CHECK_EQ(piece(off, len, len, &e), 0);
            }
            CHECK_EQ(e, AW_PCS_FAILED);
            CHECK_EQ(fl.boots, 0);
            CHECK_EQ(fl.aborts, 1);
            CHECK(aw_pieces_err(&P) != AW_UPD_OK);
            CHECK_EQ(aw_pieces_have(&P), 0);
            for (off = 0; off < img_len; off += PIECE) {
                uint32_t len = img_len - off < PIECE ? (uint32_t)(img_len - off) : PIECE;
                CHECK_EQ(piece(off, len, len, &e), 0);
            }
            CHECK_EQ(e, AW_PCS_DONE);
            CHECK_EQ(fl.boots, 1);
        }
    }

    /* 7. not while the caller may not write: nothing changes, and it goes on afterwards */
    build(200000, 7);
    fresh();
    CHECK_EQ(aw_pieces_offer(&P, (uint32_t)img_len, 0, PIECE, 1, 1, now), AW_PCS_HOLD);
    CHECK_EQ(fl.begins, 0);
    CHECK_EQ(piece(0, PIECE, PIECE, &e), 0);
    CHECK_EQ(aw_pieces_offer(&P, (uint32_t)img_len, PIECE, PIECE, 1, 1, now), AW_PCS_HOLD);
    CHECK_EQ(aw_pieces_have(&P), PIECE);
    CHECK_EQ(piece(PIECE, PIECE, PIECE, &e), 0);
    CHECK_EQ(aw_pieces_have(&P), 2 * PIECE);

    /* 8. sizes: a piece past the end, an empty piece, an image larger than the slot or too small */
    fresh();
    CHECK_EQ(piece(0, PIECE, PIECE, &e), 0);
    CHECK_EQ(aw_pieces_offer(&P, (uint32_t)img_len, PIECE, (uint32_t)img_len, 1, 0, now), AW_PCS_BAD);
    CHECK_EQ(aw_pieces_err(&P), AW_UPD_ERR_OVERRUN);
    CHECK_EQ(aw_pieces_have(&P), PIECE);              /* a wrong piece does not cost the image */
    CHECK_EQ(aw_pieces_offer(&P, (uint32_t)img_len, PIECE, 0, 1, 0, now), AW_PCS_BAD);
    CHECK_EQ(aw_pieces_offer(&P, (uint32_t)img_len, 0xFFFFF000u, 0x2000u, 1, 0, now), AW_PCS_BAD);   /* no wrap */
    fresh();
    CHECK_EQ(aw_pieces_offer(&P, SLOT + 1, 0, PIECE, 1, 0, now), AW_PCS_BAD);
    CHECK_EQ(aw_pieces_err(&P), AW_UPD_ERR_SIZE);
    CHECK_EQ(aw_pieces_offer(&P, 100, 0, 100, 1, 0, now), AW_PCS_BAD);
    CHECK_EQ(fl.begins, 0);

    /* 9. a damaged file in pieces: refused when the damage is seen, the write dropped, never installed */
    fresh();
    img[5000] ^= 1;
    for (off = 0; off < img_len; off += PIECE) {
        uint32_t len = img_len - off < PIECE ? (uint32_t)(img_len - off) : PIECE;
        int r = piece(off, len, len, &e);
        if (r != 0 || e == AW_PCS_FAILED) break;
    }
    img[5000] ^= 1;
    CHECK_EQ(e, AW_PCS_FAILED);
    CHECK_EQ(fl.boots, 0);
    CHECK_EQ(fl.aborts, 1);
    CHECK_EQ(aw_pieces_have(&P), 0);
    /* the flash refuses a write in the middle: the same */
    fresh();
    fl.fail_write_after = 50000;
    for (off = 0; off < img_len; off += PIECE) {
        uint32_t len = img_len - off < PIECE ? (uint32_t)(img_len - off) : PIECE;
        if (piece(off, len, len, &e) != 0 || e == AW_PCS_FAILED) break;
    }
    CHECK_EQ(e, AW_PCS_FAILED);
    CHECK_EQ(aw_pieces_err(&P), AW_UPD_ERR_WRITE);
    CHECK_EQ(fl.boots, 0);
    CHECK_EQ(fl.aborts, 1);

    /* 10. the whole image in one body, the way before pieces: installed; cut: dropped at once, not kept */
    fresh();
    CHECK_EQ(aw_pieces_offer(&P, (uint32_t)img_len, 0, (uint32_t)img_len, 0, 0, now), AW_PCS_GO);
    for (off = 0; off < img_len; off += 1024) {
        CHECK_EQ(aw_pieces_feed(&P, img + off, img_len - off < 1024 ? img_len - off : 1024, now), AW_UPD_OK);
    }
    CHECK_EQ(aw_pieces_end(&P, now), AW_PCS_DONE);
    installed_whole();
    fresh();
    CHECK_EQ(aw_pieces_offer(&P, (uint32_t)img_len, 0, (uint32_t)img_len, 0, 0, now), AW_PCS_GO);
    CHECK_EQ(aw_pieces_feed(&P, img, 30000, now), AW_UPD_OK);
    CHECK_EQ(aw_pieces_end(&P, now), AW_PCS_FAILED);
    CHECK_EQ(aw_pieces_err(&P), AW_UPD_ERR_TRUNCATED);
    CHECK_EQ(aw_pieces_have(&P), 0);
    CHECK_EQ(fl.aborts, 1);
    CHECK_EQ(fl.boots, 0);
    /* and a whole body over a half-done upload in pieces drops that one first */
    fresh();
    CHECK_EQ(piece(0, PIECE, PIECE, &e), 0);
    CHECK_EQ(aw_pieces_offer(&P, (uint32_t)img_len, 0, (uint32_t)img_len, 0, 0, now), AW_PCS_GO);
    CHECK_EQ(fl.aborts, 1);
    for (off = 0; off < img_len; off += 1024) (void)aw_pieces_feed(&P, img + off, img_len - off < 1024 ? img_len - off : 1024, now);
    CHECK_EQ(aw_pieces_end(&P, now), AW_PCS_DONE);
    CHECK_EQ(fl.written, img_len);
    CHECK(memcmp(fl.data, img, img_len) == 0);

    /* a body that never reached its end (the server gave the request up) does not keep the image alive */
    fresh();
    CHECK_EQ(piece(0, PIECE, PIECE, &e), 0);
    CHECK_EQ(aw_pieces_offer(&P, (uint32_t)img_len, PIECE, PIECE, 1, 0, now), AW_PCS_GO);
    CHECK_EQ(aw_pieces_feed(&P, img + PIECE, 100, now), AW_UPD_OK);
    now += AW_PCS_WAIT_MS + 1;
    aw_pieces_tick(&P, now);
    CHECK_EQ(aw_pieces_have(&P), PIECE + 100);        /* while a body is being read nothing is dropped */
    CHECK_EQ(piece(PIECE + 100, PIECE, PIECE, &e), AW_PCS_AT);
    CHECK_EQ(aw_pieces_have(&P), 0);
    CHECK_EQ(fl.aborts, 1);
    /* a whole body is the whole image from 0, nothing else */
    fresh();
    CHECK_EQ(aw_pieces_offer(&P, (uint32_t)img_len, 0, PIECE, 0, 0, now), AW_PCS_BAD);
    CHECK_EQ(aw_pieces_err(&P), AW_UPD_ERR_SIZE);
    CHECK_EQ(fl.begins, 0);
    CHECK_EQ(aw_pieces_have(&P), 0);

    /* 11. more bytes than the piece said, and calls out of order, change nothing */
    fresh();
    CHECK_EQ(aw_pieces_feed(&P, img, 10, now), AW_UPD_ERR_STATE);
    CHECK_EQ(aw_pieces_end(&P, now), AW_PCS_FAILED);
    CHECK_EQ(fl.begins, 0);
    CHECK_EQ(aw_pieces_offer(&P, (uint32_t)img_len, 0, PIECE, 1, 0, now), AW_PCS_GO);
    CHECK_EQ(aw_pieces_feed(&P, img, PIECE, now), AW_UPD_OK);
    CHECK_EQ(aw_pieces_feed(&P, img + PIECE, 1, now), AW_UPD_ERR_OVERRUN);   /* past the piece: not taken */
    CHECK_EQ(aw_pieces_end(&P, now), AW_PCS_MORE);
    CHECK_EQ(aw_pieces_have(&P), PIECE);

    /* 12. how long a body may stand still */
    CHECK_EQ(aw_body_wait_s(0), 10);
    CHECK_EQ(aw_body_wait_s(4096), 10);
    CHECK_EQ(aw_body_wait_s(4097), 60);
    CHECK_EQ(aw_body_wait_s(65536), 60);
    CHECK_EQ(aw_body_wait_s(1418000), 60);

    T_DONE("test_pieces");
}
