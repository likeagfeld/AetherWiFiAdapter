#include "t.h"
#include "aw_update.h"

#define PROJECT "aether-wifi-adapter"
#define SLOT 0x1E0000u

/* ---- mock flash ---- */
typedef struct {
    int begins, ends, boots, aborts;
    uint32_t begin_size;
    size_t written;
    uint8_t data[40000];
    int fail_write_after; /* bytes; -1 = never */
    int fail_end;
} flash_t;

static int f_begin(void *c, uint32_t size) { flash_t *f = c; f->begins++; f->begin_size = size; return 0; }
static int f_write(void *c, const uint8_t *d, size_t n)
{
    flash_t *f = c;
    if (f->fail_write_after >= 0 && f->written + n > (size_t)f->fail_write_after) return -1;
    if (f->written + n > sizeof(f->data)) return -1;
    memcpy(f->data + f->written, d, n);
    f->written += n;
    return 0;
}
static int f_end(void *c) { flash_t *f = c; f->ends++; return f->fail_end ? -1 : 0; }
static int f_boot(void *c) { ((flash_t *)c)->boots++; return 0; }
static void f_abort(void *c) { ((flash_t *)c)->aborts++; }

static flash_t fl;
static aw_update_ops_t ops = {f_begin, f_write, f_end, f_boot, f_abort, &fl};

/* ---- a well-formed image: 2 segments, padding, XOR checksum, SHA-256 ---- */
static uint8_t img[40000];
static size_t img_len, pad_at, sum_at;

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static void reseal(void)
{
    aw_sha256_t c;
    aw_sha256_init(&c);
    aw_sha256_update(&c, img, img_len - 32);
    aw_sha256_final(&c, img + img_len - 32);
}

static void build(const char *project, size_t seg2)
{
    size_t n = 0, seg1 = 0x200;
    uint8_t x = 0xEF;

    memset(img, 0, sizeof(img));
    img[0] = 0xE9; img[1] = 2; img[2] = 2; img[3] = 0x20;
    img[14] = 1; img[23] = 1;
    n = 24;
    put32(img + n, 0x3F400020); put32(img + n + 4, (uint32_t)seg1); n += 8;
    put32(img + n, 0xABCD5432);
    strcpy((char *)img + n + 16, "0.1.0");
    strcpy((char *)img + n + 48, project);
    for (size_t i = 112; i < seg1; i++) img[n + i] = (uint8_t)t_rand();
    n += seg1;
    put32(img + n, 0x40080000); put32(img + n + 4, (uint32_t)seg2); n += 8;
    for (size_t i = 0; i < seg2; i++) img[n + i] = (uint8_t)t_rand();
    n += seg2;
    pad_at = n;
    for (size_t i = 32; i < 32 + seg1; i++) x ^= img[i];
    for (size_t i = 32 + seg1 + 8; i < pad_at; i++) x ^= img[i];
    n |= 15;
    sum_at = n;
    img[n++] = x;
    img_len = n + 32;
    reseal();
}

static aw_upd_err_t run(size_t declared, size_t send, size_t chunk, int finish)
{
    static aw_update_t u;
    aw_upd_err_t e;

    memset(&fl, 0, sizeof(fl));
    fl.fail_write_after = -1;
    e = aw_update_begin(&u, &ops, PROJECT, (uint32_t)declared, SLOT);
    for (size_t at = 0; at < send && e == AW_UPD_OK; at += chunk) {
        size_t n = send - at < chunk ? send - at : chunk;
        e = aw_update_feed(&u, img + at, n);
    }
    if (finish) e = aw_update_finish(&u);
    if (e == AW_UPD_OK && finish) CHECK(strcmp(u.version, "0.1.0") == 0);
    return e;
}

static void expect_refused(aw_upd_err_t got, aw_upd_err_t want, int begun)
{
    CHECK_EQ(got, want);
    CHECK_EQ(fl.boots, 0);              /* the boot slot is never changed for a refused file */
    CHECK_EQ(fl.ends, 0);
    CHECK_EQ(fl.begins, begun);
    CHECK_EQ(fl.aborts, begun);         /* a begun write is dropped exactly once */
}

int main(void)
{
    static const uint8_t abc_digest[32] = {
        0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
        0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c, 0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad};
    static const uint8_t two_block_digest[32] = { /* "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq" */
        0x24, 0x8d, 0x6a, 0x61, 0xd2, 0x06, 0x38, 0xb8, 0xe5, 0xc0, 0x26, 0x93, 0x0c, 0x3e, 0x60, 0x39,
        0xa3, 0x3c, 0xe4, 0x59, 0x64, 0xff, 0x21, 0x67, 0xf6, 0xec, 0xed, 0xd4, 0x19, 0xdb, 0x06, 0xc1};
    uint8_t d[32];
    aw_sha256_t c;

    /* SHA-256 against the standard's own vectors */
    aw_sha256_init(&c); aw_sha256_update(&c, (const uint8_t *)"abc", 3); aw_sha256_final(&c, d);
    CHECK(memcmp(d, abc_digest, 32) == 0);
    aw_sha256_init(&c);
    aw_sha256_update(&c, (const uint8_t *)"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56);
    aw_sha256_final(&c, d);
    CHECK(memcmp(d, two_block_digest, 32) == 0);

    /* a good image, in several chunkings and with every padding length */
    for (size_t seg2 = 5000; seg2 < 5016; seg2++) {
        static const size_t chunks[] = {1, 7, 255, 256, 257, 1024, 100000};
        build(PROJECT, seg2);
        for (unsigned k = 0; k < sizeof(chunks) / sizeof(chunks[0]); k++) {
            if (k && seg2 != 5000 && chunks[k] != 1024) continue;
            CHECK_EQ(run(img_len, img_len, chunks[k], 1), AW_UPD_OK);
            CHECK_EQ(fl.begins, 1);
            CHECK_EQ(fl.begin_size, img_len);
            CHECK_EQ(fl.written, img_len);
            CHECK(memcmp(fl.data, img, img_len) == 0);
            CHECK_EQ(fl.ends, 1);
            CHECK_EQ(fl.boots, 1);
            CHECK_EQ(fl.aborts, 0);
        }
    }
    build(PROJECT, 5000);

    /* truncated upload: at every interesting point, the boot slot is left alone */
    {
        static const size_t cuts[] = {0, 1, 100, 255, 256, 257, 3000};
        for (unsigned k = 0; k < sizeof(cuts) / sizeof(cuts[0]); k++) {
            expect_refused(run(img_len, cuts[k], 64, 1), AW_UPD_ERR_TRUNCATED, cuts[k] >= 256);
        }
        expect_refused(run(img_len, img_len - 1, 64, 1), AW_UPD_ERR_TRUNCATED, 1);
    }

    /* bad images */
    img[0] = 0xE8; expect_refused(run(img_len, img_len, 512, 1), AW_UPD_ERR_MAGIC, 0); img[0] = 0xE9;
    img[12] = 9; expect_refused(run(img_len, img_len, 512, 1), AW_UPD_ERR_CHIP, 0); img[12] = 0;
    img[23] = 0; expect_refused(run(img_len, img_len, 512, 1), AW_UPD_ERR_HASH, 0); img[23] = 1;
    img[32] ^= 1; expect_refused(run(img_len, img_len, 512, 1), AW_UPD_ERR_APPDESC, 0); img[32] ^= 1;
    img[1] = 0; expect_refused(run(img_len, img_len, 512, 1), AW_UPD_ERR_SEGMENTS, 0);
    img[1] = 17; expect_refused(run(img_len, img_len, 512, 1), AW_UPD_ERR_SEGMENTS, 0); img[1] = 2;

    build("BlueRetro_hw1_saturn", 5000);       /* another project's valid image */
    expect_refused(run(img_len, img_len, 512, 1), AW_UPD_ERR_PROJECT, 0);
    build(PROJECT "x", 5000);
    expect_refused(run(img_len, img_len, 512, 1), AW_UPD_ERR_PROJECT, 0);
    build("aether-wifi-adapte", 5000);
    expect_refused(run(img_len, img_len, 512, 1), AW_UPD_ERR_PROJECT, 0);
    build(PROJECT, 5000);

    img[2000] ^= 0x40;                           /* one damaged byte: checksum */
    expect_refused(run(img_len, img_len, 512, 1), AW_UPD_ERR_CHECKSUM, 1);
    img[2001] ^= 0x40;                           /* two that cancel in the XOR: caught by the hash */
    expect_refused(run(img_len, img_len, 512, 1), AW_UPD_ERR_HASH, 1);
    img[2000] ^= 0x40; img[2001] ^= 0x40;
    img[img_len - 1] ^= 1;                       /* damaged hash field */
    expect_refused(run(img_len, img_len, 512, 1), AW_UPD_ERR_HASH, 1);
    img[img_len - 1] ^= 1;
    if (sum_at > pad_at) {
        img[pad_at] ^= 1;                        /* damaged padding */
        expect_refused(run(img_len, img_len, 512, 1), AW_UPD_ERR_HASH, 1);
        img[pad_at] ^= 1;
    }
    put32(img + 24 + 4, 0x7FFFFFFF);             /* a segment longer than the file */
    expect_refused(run(img_len, img_len, 512, 1), AW_UPD_ERR_SEGMENTS, 1);
    put32(img + 24 + 4, 0x200);

    /* sizes */
    expect_refused(run(0, 0, 512, 1), AW_UPD_ERR_SIZE, 0);
    expect_refused(run(SLOT + 1, img_len, 512, 1), AW_UPD_ERR_SIZE, 0);
    expect_refused(run(img_len + 16, img_len, 512, 1), AW_UPD_ERR_SEGMENTS, 1);   /* declared != real */
    expect_refused(run(img_len - 16, img_len - 16, 512, 1), AW_UPD_ERR_SEGMENTS, 1);
    {
        static aw_update_t u;                    /* more bytes than declared */
        memset(&fl, 0, sizeof(fl)); fl.fail_write_after = -1;
        CHECK_EQ(aw_update_begin(&u, &ops, PROJECT, (uint32_t)img_len, SLOT), AW_UPD_OK);
        CHECK_EQ(aw_update_feed(&u, img, img_len), AW_UPD_OK);
        CHECK_EQ(aw_update_feed(&u, img, 1), AW_UPD_ERR_OVERRUN);
        CHECK_EQ(aw_update_finish(&u), AW_UPD_ERR_OVERRUN);   /* stays failed */
        CHECK_EQ(aw_update_feed(&u, img, 1), AW_UPD_ERR_OVERRUN);
        CHECK_EQ(fl.boots, 0);
        CHECK_EQ(fl.aborts, 1);
    }
    {
        static aw_update_t u;                    /* flash write fails half way */
        memset(&fl, 0, sizeof(fl)); fl.fail_write_after = 3000;
        CHECK_EQ(aw_update_begin(&u, &ops, PROJECT, (uint32_t)img_len, SLOT), AW_UPD_OK);
        CHECK_EQ(aw_update_feed(&u, img, img_len), AW_UPD_ERR_WRITE);
        CHECK_EQ(fl.boots, 0);
        CHECK_EQ(fl.aborts, 1);
        memset(&fl, 0, sizeof(fl)); fl.fail_write_after = -1; fl.fail_end = 1;   /* flash layer's own verify fails */
        CHECK_EQ(aw_update_begin(&u, &ops, PROJECT, (uint32_t)img_len, SLOT), AW_UPD_OK);
        CHECK_EQ(aw_update_feed(&u, img, img_len), AW_UPD_OK);
        CHECK_EQ(aw_update_finish(&u), AW_UPD_ERR_WRITE);
        CHECK_EQ(fl.boots, 0);
        CHECK_EQ(fl.aborts, 0);
        CHECK_EQ(aw_update_finish(&u), AW_UPD_ERR_WRITE);
        memset(&fl, 0, sizeof(fl)); fl.fail_write_after = -1;                     /* finish twice */
        CHECK_EQ(aw_update_begin(&u, &ops, PROJECT, (uint32_t)img_len, SLOT), AW_UPD_OK);
        CHECK_EQ(aw_update_feed(&u, img, img_len), AW_UPD_OK);
        CHECK_EQ(aw_update_finish(&u), AW_UPD_OK);
        CHECK_EQ(aw_update_finish(&u), AW_UPD_ERR_STATE);
        CHECK_EQ(fl.boots, 1);
    }

    /* boot guard: a new image gets AW_BOOT_TRIES boots to confirm itself, then we go back */
    {
        uint8_t pending = 0, tries = 0;
        CHECK_EQ(aw_bootguard_on_boot(&pending, &tries, 1), 0);   /* nothing pending: normal boot */
        CHECK_EQ(tries, 0);
        pending = 1;
        for (unsigned i = 0; i < AW_BOOT_TRIES; i++) CHECK_EQ(aw_bootguard_on_boot(&pending, &tries, 1), 0);
        CHECK_EQ(aw_bootguard_on_boot(&pending, &tries, 1), 1);   /* go back */
        CHECK_EQ(pending, 0);
        CHECK_EQ(aw_bootguard_on_boot(&pending, &tries, 0), 0);   /* the old image boots normally */
        pending = 1; tries = 0;
        CHECK_EQ(aw_bootguard_on_boot(&pending, &tries, 1), 0);
        aw_bootguard_confirm(&pending, &tries);                   /* healthy: confirmed */
        CHECK_EQ(pending, 0);
        CHECK_EQ(aw_bootguard_on_boot(&pending, &tries, 1), 0);
        CHECK_EQ(tries, 0);
        /* the bootloader already fell back to the old slot: never "go back" from there to the bad one */
        pending = 1; tries = 1;
        for (unsigned i = 0; i < 2 * AW_BOOT_TRIES; i++) CHECK_EQ(aw_bootguard_on_boot(&pending, &tries, 0), 0);
        CHECK_EQ(pending, 0);
    }
    T_DONE("test_update");
}
