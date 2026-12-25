/* SPDX-License-Identifier: GPL-3.0-only
 * The store: what is kept across power cycles, on a pretend flash that behaves like the real one (erase to FF in
 * 4 KB sectors, writes can only clear bits) and can lose power at any byte. */
#include "ae_store.h"
#include "at.h"

#define FLASH 0x30000u
static uint8_t mem[FLASH];
static long budget = -1;      /* bytes of flash work left before the power goes; -1 = no cut */
static int fail_write, fail_erase, cut_happened;
static uint32_t lo = FLASH, hi = 0, erased_sectors;

static int f_read(void *c, uint32_t off, void *buf, uint32_t n) { (void)c; if (off + n > FLASH) return -1; memcpy(buf, mem + off, n); return 0; }
static int f_write(void *c, uint32_t off, const void *buf, uint32_t n)
{
    (void)c;
    if (off + n > FLASH || fail_write) return -1;
    if (off < lo) lo = off;
    if (off + n > hi) hi = off + n;
    for (uint32_t i = 0; i < n; i++) {
        if (budget == 0) { cut_happened = 1; return -1; }
        if (budget > 0) budget--;
        mem[off + i] &= ((const uint8_t *)buf)[i];
    }
    return 0;
}
static int f_erase(void *c, uint32_t off, uint32_t n)
{
    (void)c;
    if (off % 4096 || n % 4096 || off + n > FLASH || fail_erase) return -1;
    if (off < lo) lo = off;
    if (off + n > hi) hi = off + n;
    for (uint32_t s = off; s < off + n; s += 4096) {
        if (budget == 0) { cut_happened = 1; return -1; }
        if (budget > 0) {                       /* a sector erase costs 64 units; cut inside it: half-erased rubbish */
            if (budget < 64) { for (uint32_t i = 0; i < 4096; i++) mem[s + i] |= (uint8_t)(i * 37 + budget); budget = 0; cut_happened = 1; return -1; }
            budget -= 64;
        }
        memset(mem + s, 0xFF, 4096);
        erased_sectors++;
    }
    return 0;
}
static const ae_flash_t F = {NULL, f_read, f_write, f_erase};

static uint8_t buf[40000], a[40000], b[40000], c3[40000];
static void fill(uint8_t *p, uint32_t n, unsigned seed) { for (uint32_t i = 0; i < n; i++) p[i] = (uint8_t)(seed + i * 7 + (i >> 8)); }

int main(void)
{
    ae_st_info_t info;
    memset(mem, 0xFF, sizeof mem);

    /* a new adapter: nothing there */
    for (int k = 0; k < AE_ST_KINDS; k++) CHECK_EQ(ae_store_load(&F, k, buf, sizeof buf, &info), -1);
    for (int k = 0; k < AE_ST_KINDS; k++) CHECK_EQ(ae_store_info(&F, k, &info), -1);
    CHECK_EQ(ae_store_load(&F, 7, buf, sizeof buf, &info), -1);
    CHECK(ae_store_cap(AE_ST_LIST) >= 24576 && ae_store_cap(AE_ST_MINE) >= 8192 && ae_store_cap(AE_ST_UPD) >= 512);
    CHECK_EQ(ae_store_cap(9), 0);

    /* save and load each kind; they do not disturb each other */
    fill(a, 3903, 1); fill(b, 700, 2); fill(c3, 200, 3);
    CHECK_EQ(ae_store_save(&F, AE_ST_LIST, a, 3903, 202612210958ULL, 1798000000u), 0);
    CHECK_EQ(ae_store_save(&F, AE_ST_MINE, b, 700, 0, 5), 0);
    CHECK_EQ(ae_store_save(&F, AE_ST_UPD, c3, 200, 0, 0), 0);
    CHECK_EQ(ae_store_load(&F, AE_ST_LIST, buf, sizeof buf, &info), 3903);
    CHECK(!memcmp(buf, a, 3903));
    CHECK(info.version == 202612210958ULL && info.when == 1798000000u && info.len == 3903 && info.seq == 1);
    CHECK_EQ(ae_store_load(&F, AE_ST_MINE, buf, sizeof buf, &info), 700);
    CHECK(!memcmp(buf, b, 700) && info.when == 5 && info.version == 0);
    CHECK_EQ(ae_store_load(&F, AE_ST_UPD, buf, sizeof buf, NULL), 200);
    {   /* what is stored, without reading it out (the firmware asks first, to take only the room it needs) */
        ae_st_info_t i2, i3;
        static char b2[4096];
        CHECK_EQ(ae_store_info(&F, AE_ST_LIST, &i2), 0); CHECK_EQ(i2.len, 3903); 
        CHECK_EQ(ae_store_load(&F, AE_ST_LIST, b2, sizeof b2, &i3), 3903);
        CHECK(i2.seq == i3.seq && i2.len == i3.len && i2.version == i3.version && i2.when == i3.when && i3.len == 3903);
        CHECK_EQ(ae_store_load(&F, AE_ST_LIST, b2, 100, &i3), -1);          /* too little room: nothing read */
        CHECK_EQ(ae_store_info(&F, 7, &i2), -1);
    }
    CHECK(!memcmp(buf, c3, 200));
    CHECK(hi <= AE_ST_USED);                                             /* the rest of the area is never touched */

    /* the next save goes to the other place; the newest is the one read */
    fill(b, 4100, 9);
    CHECK_EQ(ae_store_save(&F, AE_ST_LIST, b, 4100, 202701010000ULL, 1798000100u), 0);
    CHECK_EQ(ae_store_load(&F, AE_ST_LIST, buf, sizeof buf, &info), 4100);
    CHECK(!memcmp(buf, b, 4100) && info.seq == 2 && info.version == 202701010000ULL);

    /* the newest damaged (one bit): the one before comes back */
    {
        static uint8_t keep[FLASH];
        int found = 0;
        memcpy(keep, mem, FLASH);
        for (uint32_t off = 0; off + 4100 <= 0x10000 && !found; off++) if (!memcmp(mem + off, b, 4100)) { mem[off + 2000] ^= 0x10; found = 1; }
        CHECK(found);
        CHECK_EQ(ae_store_load(&F, AE_ST_LIST, buf, sizeof buf, &info), 3903);
        CHECK(!memcmp(buf, a, 3903) && info.seq == 1);
        /* both damaged: nothing, rather than rubbish */
        found = 0;
        for (uint32_t off = 0; off + 3903 <= 0x10000 && !found; off++) if (!memcmp(mem + off, a, 3903)) { mem[off] ^= 0x01; found = 1; }
        CHECK(found);
        CHECK_EQ(ae_store_load(&F, AE_ST_LIST, buf, sizeof buf, &info), -1);
        memcpy(mem, keep, FLASH);
        /* a damaged header field (the length) is caught too */
        for (uint32_t off = 0; off < 0x10000; off += 0x8000) { uint8_t h[AE_ST_HEADER]; memcpy(h, mem + off, sizeof h); }
        CHECK_EQ(ae_store_load(&F, AE_ST_LIST, buf, sizeof buf, &info), 4100);
    }
    /* every single-bit fault in the newest record's header gives the older record or nothing wrong */
    {
        static uint8_t keep[FLASH];
        uint32_t newest = 0;
        memcpy(keep, mem, FLASH);
        for (uint32_t off = 0; off < 0x10000; off += 0x1000) if (off + AE_ST_HEADER + 4100 <= FLASH && !memcmp(mem + off + AE_ST_HEADER, b, 4100)) newest = off;
        CHECK(!memcmp(mem + newest + AE_ST_HEADER, b, 4100));
        for (int bit = 0; bit < AE_ST_HEADER * 8; bit++) {
            int n;
            mem[newest + bit / 8] ^= (uint8_t)(1 << (bit % 8));
            n = ae_store_load(&F, AE_ST_LIST, buf, sizeof buf, &info);
            t_checks++;
            if (!(n == 3903 && !memcmp(buf, a, 3903))) { t_fails++; printf("FAIL header bit %d: load gave %d\n", bit, n); }
            memcpy(mem, keep, FLASH);
        }
    }

    /* too long: refused, nothing changed */
    {
        static uint8_t keep[FLASH];
        memcpy(keep, mem, FLASH);
        CHECK_EQ(ae_store_save(&F, AE_ST_LIST, buf, ae_store_cap(AE_ST_LIST) + 1, 1, 1), -1);
        CHECK_EQ(ae_store_save(&F, 7, buf, 10, 1, 1), -1);
        CHECK(!memcmp(keep, mem, FLASH));
        fill(buf, ae_store_cap(AE_ST_MINE), 4);
        CHECK_EQ(ae_store_save(&F, AE_ST_MINE, buf, ae_store_cap(AE_ST_MINE), 0, 0), 0);      /* exactly full fits */
        memcpy(c3, buf, ae_store_cap(AE_ST_MINE));
        CHECK_EQ(ae_store_load(&F, AE_ST_MINE, buf, sizeof buf, NULL), (int)ae_store_cap(AE_ST_MINE));
        CHECK(!memcmp(buf, c3, ae_store_cap(AE_ST_MINE)));
        CHECK_EQ(ae_store_load(&F, AE_ST_MINE, buf, 100, NULL), -1);                          /* the caller's room is too small: not cut short */
        CHECK_EQ(ae_store_save(&F, AE_ST_MINE, buf, 0, 0, 0), 0);                             /* an emptied box is a record too */
        CHECK_EQ(ae_store_load(&F, AE_ST_MINE, buf, sizeof buf, NULL), 0);
    }

    /* the flash refuses: said, and the record from before stays */
    fill(c3, 500, 11);
    fail_write = 1;
    CHECK_EQ(ae_store_save(&F, AE_ST_LIST, c3, 500, 3, 3), -1);
    fail_write = 0;
    CHECK_EQ(ae_store_load(&F, AE_ST_LIST, buf, sizeof buf, &info), 4100);
    fail_erase = 1;
    CHECK_EQ(ae_store_save(&F, AE_ST_LIST, c3, 500, 3, 3), -1);
    fail_erase = 0;
    CHECK_EQ(ae_store_load(&F, AE_ST_LIST, buf, sizeof buf, &info), 4100);
    CHECK(!memcmp(buf, b, 4100));

    /* power lost at every point of a save: afterwards the old record or the new one, whole; and the next save works */
    {
        static uint8_t before[FLASH];
        int old_seen = 0, new_seen = 0;
        memcpy(before, mem, FLASH);
        fill(c3, 5000, 21);
        for (long cut = 0;; cut += (cut < 700 ? 1 : 13)) {
            int n, r;
            memcpy(mem, before, FLASH);
            budget = cut; cut_happened = 0;
            r = ae_store_save(&F, AE_ST_LIST, c3, 5000, 77, 7);
            budget = -1;
            n = ae_store_load(&F, AE_ST_LIST, buf, sizeof buf, &info);
            t_checks++;
            if (n == 4100 && !memcmp(buf, b, 4100)) old_seen++;
            else if (n == 5000 && !memcmp(buf, c3, 5000) && info.version == 77) new_seen++;
            else { t_fails++; printf("FAIL power cut at %ld: load gave %d\n", cut, n); }
            t_checks++;
            if (cut_happened && r == 0) { t_fails++; printf("FAIL power cut at %ld: the save said it worked\n", cut); }
            if (cut % 50 == 0 || !cut_happened) {            /* and the adapter recovers by itself */
                fill(a, 1234, (unsigned)cut);
                CHECK_EQ(ae_store_save(&F, AE_ST_LIST, a, 1234, 78, 8), 0);
                CHECK_EQ(ae_store_load(&F, AE_ST_LIST, buf, sizeof buf, &info), 1234);
                CHECK(!memcmp(buf, a, 1234));
            }
            if (!cut_happened) break;
        }
        CHECK(old_seen > 100 && new_seen >= 1);
    }

    /* many saves: always the last one; only the record's own sectors are erased each time */
    for (int i = 0; i < 25; i++) {
        uint32_t e0 = erased_sectors;
        fill(a, 2000u + (uint32_t)i, (unsigned)i);
        CHECK_EQ(ae_store_save(&F, AE_ST_LIST, a, 2000u + (uint32_t)i, 1000u + (unsigned)i, (uint32_t)i), 0);
        CHECK_EQ(ae_store_load(&F, AE_ST_LIST, buf, sizeof buf, &info), 2000 + i);
        CHECK(!memcmp(buf, a, 2000u + (uint32_t)i) && info.version == 1000u + (unsigned)i);
        CHECK(erased_sectors - e0 <= 1);                     /* 2 KB and its header fit one 4 KB sector */
    }
    CHECK(hi <= AE_ST_USED);
    {   /* bytes behind the used part stayed FF throughout */
        int clean = 1;
        for (uint32_t i = AE_ST_USED; i < FLASH; i++) if (mem[i] != 0xFF) clean = 0;
        CHECK(clean);
    }
    T_DONE("test_store");
}
