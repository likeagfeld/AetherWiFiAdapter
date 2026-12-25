/* SPDX-License-Identifier: GPL-3.0-only */
#include "ae_ring.h"
#include "aw_portal.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

/* A fake settings store, to make the password blob with Aether's own code. */
static uint8_t g_blob[AW_ADMIN_BLOB];
static int s_set_blob(void *ctx, const char *k, const uint8_t *v, size_t n) { (void)ctx; (void)k; if (n != AW_ADMIN_BLOB) return -1; memcpy(g_blob, v, n); return 0; }
static int s_set_str(void *ctx, const char *k, const char *v) { (void)ctx; (void)k; (void)v; return 0; }
static int s_erase(void *ctx, const char *k) { (void)ctx; (void)k; return 0; }

int main(void)
{
    uint8_t buf[16], out[64];
    ae_ring_t r;
    uint32_t from, n;

    ae_ring_init(&r, buf, sizeof(buf));
    from = 0;
    CHECK(ae_ring_get(&r, &from, out, sizeof(out)) == 0 && from == 0);
    ae_ring_put(&r, "hello ", 6);
    ae_ring_put(&r, "world", 5);
    from = 0;
    n = ae_ring_get(&r, &from, out, sizeof(out));
    CHECK(n == 11 && from == 0 && memcmp(out, "hello world", 11) == 0);
    from = 6;
    n = ae_ring_get(&r, &from, out, sizeof(out));
    CHECK(n == 5 && from == 6 && memcmp(out, "world", 5) == 0);
    from = 11;
    CHECK(ae_ring_get(&r, &from, out, sizeof(out)) == 0 && from == 11);
    from = 99; /* beyond the end: nothing, and the reader learns where the end is */
    CHECK(ae_ring_get(&r, &from, out, sizeof(out)) == 0 && from == 11);
    ae_ring_put(&r, "0123456789", 10); /* total 21: the oldest 5 are gone */
    CHECK(ae_ring_first(&r) == 5 && r.total == 21);
    from = 0;
    n = ae_ring_get(&r, &from, out, sizeof(out));
    CHECK(n == 16 && from == 5 && memcmp(out, " world0123456789", 16) == 0);
    from = 7;
    n = ae_ring_get(&r, &from, out, 4); /* a small reader's buffer */
    CHECK(n == 4 && from == 7 && memcmp(out, "orld", 4) == 0);
    ae_ring_put(&r, "ABCDEFGHIJKLMNOPQRSTUVWXYZ", 26); /* more than the ring holds at once */
    CHECK(r.total == 47 && ae_ring_first(&r) == 31);
    from = 0;
    n = ae_ring_get(&r, &from, out, sizeof(out));
    CHECK(n == 16 && from == 31 && memcmp(out, "KLMNOPQRSTUVWXYZ", 16) == 0);

    /* Against a plain model: random writes and reads. */
    {
        static uint8_t model[20000], rb[97], got[200];
        uint32_t total = 0;
        ae_ring_t q;
        ae_ring_init(&q, rb, sizeof(rb));
        srand(7);
        for (int i = 0; i < 4000; i++) {
            uint8_t chunk[5];
            uint32_t k = (uint32_t)(rand() % 6), f, c, cap = (uint32_t)(rand() % 200) + 1;
            for (uint32_t j = 0; j < k; j++) chunk[j] = (uint8_t)rand();
            if (total + k > sizeof(model)) break;
            memcpy(model + total, chunk, k);
            total += k;
            ae_ring_put(&q, chunk, k);
            f = total ? (uint32_t)rand() % (total + 1) : 0;
            from = f;
            c = ae_ring_get(&q, &from, got, cap);
            {
                uint32_t first = total > sizeof(rb) ? total - sizeof(rb) : 0, ef = f < first ? first : f, en = total - ef;
                if (en > cap) en = cap;
                CHECK(from == ef && c == en && memcmp(got, model + ef, en) == 0);
            }
        }
    }

    CHECK(ae_back_check(0, "aether-wifi-adapter", 1) == AE_BACK_NO_SLOT);
    CHECK(ae_back_check(1, "arduino-lib-builder", 1) == AE_BACK_NOT_AETHER);
    CHECK(ae_back_check(1, "aether-wifi-adapter-x", 1) == AE_BACK_NOT_AETHER);
    CHECK(ae_back_check(1, NULL, 1) == AE_BACK_NOT_AETHER);
    CHECK(ae_back_check(1, "aether-wifi-adapter", 0) == AE_BACK_BAD_IMAGE);
    CHECK(ae_back_check(1, "aether-wifi-adapter", 1) == AE_BACK_OK);

    /* The switch-back password is Aether's own: a blob made by Aether's code must open, others not. */
    {
        aw_store_t st = {0};
        static const uint8_t salt[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
        st.set_blob = s_set_blob;
        st.set_str = s_set_str;
        st.erase = s_erase;
        CHECK(aw_portal_set_admin(&st, "admin=correct+horse", 19, salt) == AW_P_OK);
        CHECK(aw_portal_auth_ok("Basic eDpjb3JyZWN0IGhvcnNl", g_blob) == 1);  /* x:correct horse */
        CHECK(aw_portal_auth_ok("Basic eDpjb3JyZWN0IGhvcnNm", g_blob) == 0);  /* last letter differs */
        CHECK(aw_portal_auth_ok("", g_blob) == 0);
    }

    printf("ring/back/auth: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
