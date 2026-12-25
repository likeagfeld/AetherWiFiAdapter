/* SPDX-License-Identifier: GPL-3.0-only
 * When the list is asked for and what happens to the answer, with the real ini, the real store code and a pretend
 * flash. */
#include "ae_list.h"
#include "ae_dial.h"
#include "at.h"
#include "oracle.h"

#define FLASH 0x30000u
static uint8_t mem[FLASH];
static int fail_write, erases;
static int f_read(void *c, uint32_t off, void *buf, uint32_t n) { (void)c; if (off + n > FLASH) return -1; memcpy(buf, mem + off, n); return 0; }
static int f_write(void *c, uint32_t off, const void *buf, uint32_t n) { (void)c; if (off + n > FLASH || fail_write) return -1; for (uint32_t i = 0; i < n; i++) mem[off + i] &= ((const uint8_t *)buf)[i]; return 0; }
static int f_erase(void *c, uint32_t off, uint32_t n) { (void)c; if (off % 4096 || n % 4096 || off + n > FLASH) return -1; memset(mem + off, 0xFF, n); erases++; return 0; }
static const ae_flash_t F = {NULL, f_read, f_write, f_erase};

static char scratch[AE_DIAL_SCRATCH(AE_INI_MAX_BYTES)], got[AE_INI_MAX_BYTES], text[AE_INI_MAX_BYTES];
static ae_list_t l;
static ae_st_info_t info;

/* The real file with another version number. */
static size_t with_version(const char *v)
{
    const char *at = strstr(O_REAL_INI, "202612210958");
    size_t head = (size_t)(at - O_REAL_INI), n;
    memcpy(text, O_REAL_INI, head);
    strcpy(text + head, v);
    strcat(text, at + 12);
    n = strlen(text);
    return n;
}

int main(void)
{
    size_t n = strlen(O_REAL_INI), m;
    int e;
    memset(mem, 0xFF, sizeof mem);
    CHECK(strstr(O_REAL_INI, "202612210958") != NULL);
    CHECK_STR(AE_LIST_URL, O_LIST_URL);                          /* the address netlink.py itself asks */

    /* when */
    ae_list_init(&l, NULL);
    CHECK_EQ(l.version, 0); CHECK_EQ(l.last, AE_LIST_NEVER);
    CHECK_EQ(ae_list_due(&l, 5, 0, 0), 0);                       /* no network: no look, and the count does not start */
    CHECK_EQ(ae_list_due(&l, 100, 0, 0), 0);
    CHECK_EQ(ae_list_due(&l, 200, 1, 0), 0);                     /* the network is there: a little later */
    CHECK_EQ(ae_list_due(&l, 200 + AE_LIST_FIRST_S - 1, 1, 0), 0);
    CHECK_EQ(ae_list_due(&l, 200 + AE_LIST_FIRST_S, 1, 1), 0);   /* never during a call */
    CHECK_EQ(ae_list_due(&l, 9000, 1, 1), 0);
    CHECK_EQ(ae_list_due(&l, 9000, 0, 0), 0);
    CHECK_EQ(ae_list_due(&l, 9000, 1, 0), 1);                    /* the call is over: now */

    /* the first answer is stored */
    CHECK_EQ(ae_list_take(&l, &F, O_REAL_INI, n, 1798000000u, 9001, scratch, sizeof scratch), AE_LIST_NEW);
    CHECK_EQ(l.last, AE_LIST_NEW); CHECK(l.version == 202612210958ull); CHECK_EQ(l.stored_when, 1798000000u); CHECK_EQ(l.looked_s, 9001);
    CHECK_EQ(ae_store_load(&F, AE_ST_LIST, got, sizeof got, &info), (int)n);
    CHECK(!memcmp(got, O_REAL_INI, n)); CHECK(info.version == 202612210958ull); CHECK_EQ(info.when, 1798000000u);
    CHECK_EQ(ae_list_due(&l, 9002, 1, 0), 0);
    CHECK_EQ(ae_list_due(&l, 9001 + AE_LIST_EVERY_S - 1, 1, 0), 0);
    CHECK_EQ(ae_list_due(&l, 9001 + AE_LIST_EVERY_S, 1, 0), 1);

    /* the same again: nothing is written (flash wears), the time of the look moves */
    e = erases;
    CHECK_EQ(ae_list_take(&l, &F, O_REAL_INI, n, 1798009999u, 30000, scratch, sizeof scratch), AE_LIST_SAME);
    CHECK_EQ(erases, e); CHECK_EQ(l.looked_s, 30000); CHECK_EQ(l.stored_when, 1798000000u); CHECK_EQ(l.last, AE_LIST_SAME);
    CHECK_EQ(ae_list_due(&l, 30000 + AE_LIST_EVERY_S, 1, 0), 1);

    /* an older one, and one with the same version but other bytes: netlink.py keeps its copy, so do we */
    m = with_version("202601010000");
    CHECK_EQ(ae_list_take(&l, &F, text, m, 0, 40000, scratch, sizeof scratch), AE_LIST_SAME);
    CHECK_EQ(erases, e); CHECK(l.version == 202612210958ull);
    m = with_version("202612210958"); text[m - 2] = '9';
    CHECK_EQ(ae_list_take(&l, &F, text, m, 0, 40001, scratch, sizeof scratch), AE_LIST_SAME);
    CHECK_EQ(erases, e);

    /* a newer one replaces it */
    m = with_version("202701020304");
    CHECK_EQ(ae_list_take(&l, &F, text, m, 0, 50000, scratch, sizeof scratch), AE_LIST_NEW);
    CHECK(l.version == 202701020304ull); CHECK_EQ(l.stored_when, 0); CHECK(erases > e);
    CHECK_EQ(ae_store_load(&F, AE_ST_LIST, got, sizeof got, &info), (int)m); CHECK(!memcmp(got, text, m));

    /* answers that are not his file: the stored copy stays, the reason is kept, the next look comes sooner */
    {
        static const char *const bad[] = {"", "<html><body>404: Not Found</body></html>", "[Metadata]\nversion = 999999999999\n",
                                          "[Metadata]\nversion = 999999999999\n[server:1]\nhost = a.example\n", "[server:1]\nhost = a.example\nport = 5\n"};
        e = erases;
        for (int i = 0; i < COUNT(bad); i++) {
            CHECK_EQ(ae_list_take(&l, &F, bad[i], strlen(bad[i]), 0, 60000 + (uint32_t)i, scratch, sizeof scratch), AE_LIST_BAD);
            CHECK(l.note[0] != 0); CHECK_EQ(l.last, AE_LIST_BAD);
        }
        CHECK_EQ(erases, e); CHECK(l.version == 202701020304ull); CHECK_EQ(l.looked_s, 50000);
        CHECK_EQ(ae_store_load(&F, AE_ST_LIST, got, sizeof got, &info), (int)m);
        CHECK_EQ(ae_list_due(&l, 60004 + AE_LIST_RETRY_S - 1, 1, 0), 0);
        CHECK_EQ(ae_list_due(&l, 60004 + AE_LIST_RETRY_S, 1, 0), 1);
    }
    ae_list_failed(&l, 70000, "no answer");
    CHECK_EQ(l.last, AE_LIST_NO_ANSWER); CHECK_STR(l.note, "no answer"); CHECK(l.version == 202701020304ull);
    CHECK_EQ(ae_list_due(&l, 70000 + AE_LIST_RETRY_S - 1, 1, 0), 0);
    CHECK_EQ(ae_list_due(&l, 70000 + AE_LIST_RETRY_S, 1, 0), 1);
    ae_list_failed(&l, 70000, "a reason that is much longer than the room there is for it in the note, far too long to fit");
    CHECK_EQ(strlen(l.note), sizeof l.note - 1);

    /* the flash refuses: said, and the old copy still counts */
    m = with_version("202801010000"); fail_write = 1;
    CHECK_EQ(ae_list_take(&l, &F, text, m, 0, 80000, scratch, sizeof scratch), AE_LIST_NOT_SAVED);
    fail_write = 0;
    CHECK(l.version == 202701020304ull); CHECK_EQ(l.last, AE_LIST_NOT_SAVED);
    CHECK(ae_store_load(&F, AE_ST_LIST, got, sizeof got, &info) > 0); CHECK(info.version == 202701020304ull);
    CHECK_EQ(ae_list_due(&l, 80000 + AE_LIST_RETRY_S, 1, 0), 1);

    /* after a power cycle: what the store has */
    ae_list_init(&l, &info);
    CHECK(l.version == 202701020304ull); CHECK_EQ(l.stored_when, 0); CHECK_EQ(l.looked_s, 0); CHECK_EQ(l.last, AE_LIST_NEVER);
    m = with_version("202701020304");
    CHECK_EQ(ae_list_take(&l, &F, text, m, 5, 10, scratch, sizeof scratch), AE_LIST_SAME);

    /* too little working room is a fault of ours, not of his file: nothing changes */
    CHECK_EQ(ae_list_take(&l, &F, O_REAL_INI, n, 0, 11, scratch, 100), AE_LIST_BAD);

    for (int i = 0; i <= AE_LIST_NOT_SAVED; i++) CHECK(ae_list_text(i)[0] != 0);
    T_DONE("test_list");
}
