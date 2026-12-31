/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the platform layer's rules, against a scripted port (no socket, no clock of its own).
 * With -DWITH_POW the two power routines are stand-ins defined here (what is tested is the timing harness and the
 * comparison); without it nothing named p2_pow_* is linked and the harness must say so. */
#include "at.h"
#include "aefw.h"
#ifdef WITH_POW
#include "p2_crypto.h"
#endif

/* ---------------------------------------------------------------- the scripted port */
typedef struct { uint32_t ip; uint16_t port; int n; uint8_t d[4096]; } dg_t;
static struct {
    uint64_t now;
    dg_t in[80]; int n_in, at_in;
    dg_t out[8]; int n_out;
    int https_calls, https_ret, https_status; const char *https_body; size_t https_body_len;
    char seen_url[96], seen_method[8]; size_t seen_body_len;
    aefw_t *fw_in_https; int game_ret_in_https, active_in_https, nested_ret;
    uint8_t nv[4][AEFW_NV_MAX + 8]; int nv_len[4]; char nv_key[4][8]; int nv_sets, nv_fail;
    aefw_heap_t heap, heap_in_https;
    uint32_t stack;
    int pow_hw_calls, pow_hw_wrong;
    char log[8][160]; int n_log;
} P;

static int p_send(void *c, uint32_t ip, uint16_t port, const uint8_t *d, size_t n)
{
    (void)c;
    if (P.n_out >= COUNT(P.out)) return -1;
    dg_t *o = &P.out[P.n_out++];
    o->ip = ip; o->port = port; o->n = (int)n; memcpy(o->d, d, n);
    return 0;
}
static int p_recv(void *c, uint8_t *buf, size_t cap, uint32_t *ip, uint16_t *port)
{
    (void)c;
    if (P.at_in >= P.n_in) return 0;
    dg_t *i = &P.in[P.at_in++];
    size_t n = (size_t)i->n < cap ? (size_t)i->n : cap;    /* as a socket: a longer datagram is cut to the room */
    memcpy(buf, i->d, n); *ip = i->ip; *port = i->port;
    return (int)n;
}
static uint64_t p_now(void *c) { (void)c; return P.now; }
static void p_random(void *c, uint8_t *o, size_t n) { (void)c; for (size_t i = 0; i < n; i++) o[i] = (uint8_t)(0x40 + i); }
static int p_https(void *c, const aefw_req_t *q, aefw_resp_t *a)
{
    (void)c;
    P.https_calls++;
    snprintf(P.seen_url, sizeof P.seen_url, "%s", q->url); snprintf(P.seen_method, sizeof P.seen_method, "%s", q->method);
    P.seen_body_len = q->body_len;
    if (P.fw_in_https) {
        uint8_t b2[4];
        aefw_resp_t r2 = {b2, sizeof b2, 0, 0, 0};
        aefw_t *fw = P.fw_in_https;
        P.fw_in_https = NULL;                           /* one level only, whatever the layer lets through */
        P.active_in_https = aefw_tls_active(fw);
        P.nested_ret = aefw_https(fw, q, &r2);
        P.heap = P.heap_in_https;
        P.now += 3000;
        aefw_step(fw);                                  /* the helper task's turn while the request runs */
        P.game_ret_in_https = aefw_game(fw, 1);
    }
    P.now += 250000;
    if (P.https_ret) return P.https_ret;
    a->status = P.https_status;
    a->len = P.https_body_len < a->cap ? P.https_body_len : a->cap;
    a->truncated = P.https_body_len > a->cap;
    if (a->len) memcpy(a->buf, P.https_body, a->len);
    return 0;
}
static int nv_slot(const char *key, int make)
{
    for (int i = 0; i < 4; i++) if (!strcmp(P.nv_key[i], key)) return i;
    if (make) for (int i = 0; i < 4; i++) if (!P.nv_key[i][0]) { snprintf(P.nv_key[i], sizeof P.nv_key[i], "%s", key); return i; }
    return -1;
}
static int p_nv_get(void *c, const char *key, void *out, size_t cap)
{
    (void)c;
    int i = nv_slot(key, 0);
    if (i < 0 || (size_t)P.nv_len[i] > cap) return -1;
    memcpy(out, P.nv[i], (size_t)P.nv_len[i]);
    return P.nv_len[i];
}
static int p_nv_set(void *c, const char *key, const void *d, size_t n)
{
    (void)c;
    P.nv_sets++;
    if (P.nv_fail) return -1;
    int i = nv_slot(key, 1);
    if (i < 0 || n > sizeof P.nv[i]) return -1;
    memcpy(P.nv[i], d, n); P.nv_len[i] = (int)n;
    return 0;
}
static void p_heap(void *c, aefw_heap_t *h) { (void)c; *h = P.heap; }
static uint32_t p_stack(void *c) { (void)c; return P.stack; }
static void p_log(void *c, const char *l) { (void)c; if (P.n_log < COUNT(P.log)) snprintf(P.log[P.n_log++], sizeof P.log[0], "%s", l); }

#ifdef WITH_POW
/* Stand-ins: "power" = the exponent repeated, XOR the base's first byte. Both routines agree unless told not to. */
static void fake_pow(const uint8_t *base, const uint8_t *exp, uint8_t *out) { for (int i = 0; i < 256; i++) out[i] = (uint8_t)(exp[i & 31] ^ (base ? base[0] : 2) ^ i); }
void p2_pow_begin(p2_pow_t *w, const uint8_t base[P2_DH_LEN], const uint8_t exp[P2_DH_EXP_LEN])
{
    memset(w, 0, sizeof *w); memcpy(w->exp, exp, 32); w->x[0] = base ? base[0] : 2u; w->x[1] = base != NULL;
}
int p2_pow_step(p2_pow_t *w, int max_bits) { w->bit = (uint16_t)(w->bit + max_bits); P.now += 700u * (unsigned)max_bits; if (w->bit >= 256) w->done = 1; return w->done; }
void p2_pow_result(const p2_pow_t *w, uint8_t out[P2_DH_LEN]) { uint8_t b = (uint8_t)w->x[0]; fake_pow(w->x[1] ? &b : NULL, w->exp, out); }
#endif
static int p_pow_hw(void *c, const uint8_t *base, const uint8_t exp[32], uint8_t out[256])
{
    (void)c;
    P.pow_hw_calls++; P.now += 40000;
    for (int i = 0; i < 256; i++) out[i] = (uint8_t)(exp[i & 31] ^ (base ? base[0] : 2) ^ i);
    if (P.pow_hw_wrong) out[7] ^= 1;
    return 0;
}

static aefw_port_t mk_port(void)
{
    aefw_port_t p = {0, p_send, p_recv, p_now, p_random, p_https, p_nv_get, p_nv_set, p_heap, p_stack, p_pow_hw, p_log};
    return p;
}
static aefw_t *fresh(void)
{
    static aefw_port_t p;
    memset(&P, 0, sizeof P);
    P.now = 1000000; P.https_status = 200; P.https_body = "hello"; P.https_body_len = 5;
    P.heap.total = 235000; P.heap.free_now = 111000; P.heap.lowest = 90000; P.heap.largest = 60000; P.stack = 5000;
    p = mk_port();
    return aefw_new(&p);
}
static void push(uint32_t ip, uint16_t prt, const void *d, int n) { dg_t *i = &P.in[P.n_in++]; i->ip = ip; i->port = prt; i->n = n; memcpy(i->d, d, (size_t)(n < 4096 ? n : 4096)); }

static int got_n, got_len; static uint32_t got_ip; static uint16_t got_port; static uint8_t got_first;
static void on_dg(void *u, uint32_t ip, uint16_t prt, const uint8_t *d, size_t n) { (void)u; got_n++; got_len = (int)n; got_ip = ip; got_port = prt; got_first = d[0]; }

/* ---------------------------------------------------------------- tests */
static void test_new_needs_the_port(void)
{
    aefw_port_t p = mk_port();
    p.https = NULL;
    CHECK(aefw_new(&p) == NULL);
    p = mk_port(); p.udp_recv = NULL;
    CHECK(aefw_new(&p) == NULL);
    p = mk_port(); p.stack_left = NULL; p.pow_hw = NULL; p.log = NULL;        /* these three may be missing */
    aefw_t *fw = aefw_new(&p);
    CHECK(fw != NULL);
    aefw_free(fw);
}

static void test_https_passes_through(void)
{
    aefw_t *fw = fresh();
    uint8_t buf[16];
    aefw_req_t q = {"GET", "https://example.org/a?b=1", NULL, NULL, NULL, 0, 0};
    aefw_resp_t a = {buf, sizeof buf, 0, 0, 0};
    CHECK_EQ(aefw_https(fw, &q, &a), AEFW_OK);
    CHECK_EQ(P.https_calls, 1);
    CHECK_STR(P.seen_url, "https://example.org/a?b=1");
    CHECK_EQ(a.status, 200); CHECK_EQ(a.len, 5); CHECK_EQ(a.truncated, 0); CHECK(!memcmp(buf, "hello", 5));
    const aefw_meas_t *m = aefw_meas(fw);
    CHECK_EQ(m->tls_done, 1); CHECK_EQ(m->tls_refused, 0); CHECK_EQ(m->tls_ms, 250); CHECK_EQ(m->tls_status, 200);
    CHECK_EQ(m->tls_len, 5); CHECK_EQ(m->tls_result, 0);
    CHECK_EQ(aefw_tls_active(fw), 0);
    aefw_free(fw);
}

static void test_no_https_while_a_game_runs(void)
{
    aefw_t *fw = fresh();
    uint8_t buf[16];
    aefw_req_t q = {"GET", "https://example.org/", NULL, NULL, NULL, 0, 0};
    aefw_resp_t a = {buf, sizeof buf, 0, 0, 0};
    CHECK_EQ(aefw_game(fw, 1), 0);                       /* nothing was running */
    for (int i = 0; i < 1000; i++) CHECK_EQ(aefw_https(fw, &q, &a), AEFW_E_GAME);
    CHECK_EQ(P.https_calls, 0);                          /* the port was never asked */
    CHECK_EQ(aefw_meas(fw)->tls_refused, 1000); CHECK_EQ(aefw_meas(fw)->tls_done, 0);
    CHECK_EQ(aefw_tls_active(fw), 0);
    aefw_game(fw, 0);
    CHECK_EQ(aefw_https(fw, &q, &a), AEFW_OK);           /* and again after the game */
    CHECK_EQ(P.https_calls, 1);
    aefw_free(fw);
}

static void test_a_game_that_starts_in_a_request_is_told(void)
{
    aefw_t *fw = fresh();
    uint8_t buf[16];
    aefw_req_t q = {"GET", "https://example.org/", NULL, NULL, NULL, 0, 0};
    aefw_resp_t a = {buf, sizeof buf, 0, 0, 0};
    P.fw_in_https = fw;
    P.heap_in_https.total = 235000; P.heap_in_https.free_now = 52000; P.heap_in_https.lowest = 51000; P.heap_in_https.largest = 17000;
    CHECK_EQ(aefw_https(fw, &q, &a), AEFW_OK);           /* the one that was running ends by itself */
    CHECK_EQ(P.active_in_https, 1);
    CHECK_EQ(P.nested_ret, AEFW_E_BUSY);                 /* never two at once */
    CHECK_EQ(P.game_ret_in_https, 1);                    /* "a request is still running: wait" */
    CHECK_EQ(P.https_calls, 1);
    CHECK_EQ(aefw_tls_active(fw), 0);
    const aefw_meas_t *m = aefw_meas(fw);
    CHECK_EQ(m->tls_before.free_now, 111000); CHECK_EQ(m->tls_before.largest, 60000);
    CHECK_EQ(m->tls_low_free, 52000); CHECK_EQ(m->tls_low_largest, 17000); CHECK(m->tls_samples >= 1);
    CHECK_EQ(m->tls_after.free_now, 52000);
    P.fw_in_https = NULL;
    CHECK_EQ(aefw_https(fw, &q, &a), AEFW_E_GAME);       /* the game is on now */
    CHECK_EQ(P.https_calls, 1);
    aefw_free(fw);
}

static void test_https_failure_and_bad_arguments(void)
{
    aefw_t *fw = fresh();
    uint8_t buf[4];
    aefw_req_t q = {"GET", "https://example.org/", NULL, NULL, NULL, 0, 0};
    aefw_resp_t a = {buf, sizeof buf, 0, 0, 0};
    P.https_ret = AEFW_E_IO;
    CHECK_EQ(aefw_https(fw, &q, &a), AEFW_E_IO);
    CHECK_EQ(aefw_meas(fw)->tls_result, AEFW_E_IO); CHECK_EQ(aefw_tls_active(fw), 0);
    P.https_ret = 0;
    CHECK_EQ(aefw_https(fw, &q, &a), AEFW_OK);
    CHECK_EQ(a.len, 4); CHECK_EQ(a.truncated, 1);        /* the caller's room is never passed */
    int before = P.https_calls;
    q.url = NULL; CHECK_EQ(aefw_https(fw, &q, &a), AEFW_E_ARG);
    q.url = "https://example.org/"; q.method = "PUT"; CHECK_EQ(aefw_https(fw, &q, &a), AEFW_E_ARG);
    q.method = "GET"; a.buf = NULL; CHECK_EQ(aefw_https(fw, &q, &a), AEFW_E_ARG);
    CHECK_EQ(aefw_https(fw, NULL, &a), AEFW_E_ARG);
    CHECK_EQ(P.https_calls, before);
    aefw_free(fw);
}

static void test_step_hands_datagrams_on(void)
{
    aefw_t *fw = fresh();
    aefw_on_dgram(fw, on_dg, NULL);
    got_n = 0;
    push(0xC0A80105u, 20011, "\x53one", 4);
    push(0x08080808u, 4000, "\x54three", 6);
    CHECK_EQ(aefw_step(fw), 2);
    CHECK_EQ(got_n, 2); CHECK_EQ(got_len, 6); CHECK_EQ(got_ip, 0x08080808u); CHECK_EQ(got_port, 4000); CHECK_EQ(got_first, 0x54);
    const aefw_meas_t *m = aefw_meas(fw);
    CHECK_EQ(m->rx, 2); CHECK_EQ(m->rx_bytes, 10); CHECK_EQ(m->rx_max, 6); CHECK_EQ(m->steps, 1);
    CHECK_EQ(aefw_step(fw), 0);
    aefw_free(fw);
}

static void test_step_reads_at_most_64_a_turn(void)
{
    aefw_t *fw = fresh();
    aefw_on_dgram(fw, on_dg, NULL);
    got_n = 0;
    for (int i = 0; i < 70; i++) push(1, 2, "x", 1);
    CHECK_EQ(aefw_step(fw), AEFW_READS);
    CHECK_EQ(aefw_step(fw), 70 - AEFW_READS);
    CHECK_EQ(got_n, 70);
    aefw_free(fw);
}

static void test_a_datagram_over_the_buffer_is_dropped_whole(void)
{
    aefw_t *fw = fresh();
    static uint8_t big[3188];
    aefw_on_dgram(fw, on_dg, NULL);
    got_n = 0;
    memset(big, 7, sizeof big);
    push(1, 2, big, (int)AEFW_RX_BYTES);                 /* exactly the buffer: taken */
    push(1, 2, big, (int)AEFW_RX_BYTES + 1);             /* one more: refused whole, never cut */
    push(1, 2, big, 3188);
    CHECK_EQ(aefw_step(fw), 3);
    CHECK_EQ(got_n, 1); CHECK_EQ(got_len, (int)AEFW_RX_BYTES);
    CHECK_EQ(aefw_meas(fw)->rx_over, 2); CHECK_EQ(aefw_meas(fw)->rx, 1); CHECK_EQ(aefw_meas(fw)->rx_max, AEFW_RX_BYTES);
    aefw_free(fw);
}

static void test_echo_answers_only_the_home_network(void)
{
    aefw_t *fw = fresh();
    aefw_on_dgram(fw, on_dg, NULL);
    got_n = 0;
    push(0xC0A80105u, 5000, "AEFW?abc", 8);              /* 192.168.1.5 */
    push(0x0A000001u, 5001, "AEFW?", 5);                 /* 10.0.0.1 */
    push(0xAC100001u, 5002, "AEFW?", 5);                 /* 172.16.0.1 */
    push(0x08080808u, 5003, "AEFW?abc", 8);              /* not a home address: no answer */
    push(0xAC200001u, 5004, "AEFW?", 5);                 /* 172.32.0.1: not a home address */
    CHECK_EQ(aefw_step(fw), 5);
    CHECK_EQ(P.n_out, 3);
    CHECK_EQ(P.out[0].ip, 0xC0A80105u); CHECK_EQ(P.out[0].port, 5000); CHECK_EQ(P.out[0].n, 8); CHECK(!memcmp(P.out[0].d, "AEFW!abc", 8));
    CHECK_EQ(aefw_meas(fw)->echo, 3); CHECK_EQ(aefw_meas(fw)->tx, 3);
    CHECK_EQ(got_n, 2);                                  /* the two not answered went on as ordinary datagrams */
    aefw_free(fw);
}

static void test_udp_send_counts(void)
{
    aefw_t *fw = fresh();
    CHECK_EQ(aefw_udp_send(fw, 0x01020304u, 9, (const uint8_t *)"hi", 2), 0);
    CHECK_EQ(P.n_out, 1); CHECK_EQ(P.out[0].ip, 0x01020304u); CHECK_EQ(P.out[0].port, 9);
    for (int i = 0; i < 9; i++) aefw_udp_send(fw, 1, 1, (const uint8_t *)"x", 1);   /* the scripted port takes 8 */
    CHECK_EQ(aefw_meas(fw)->tx, 8); CHECK_EQ(aefw_meas(fw)->tx_fail, 2);
    aefw_free(fw);
}

static void test_step_measures_late_turns_and_stack(void)
{
    aefw_t *fw = fresh();
    aefw_step(fw);
    P.now += 1000; aefw_step(fw);
    P.now += 4999; aefw_step(fw);
    CHECK_EQ(aefw_meas(fw)->late, 0); CHECK_EQ(aefw_meas(fw)->late_worst_us, 4999);
    P.now += 23000; aefw_step(fw);
    P.now += 1000; aefw_step(fw);
    CHECK_EQ(aefw_meas(fw)->late, 1); CHECK_EQ(aefw_meas(fw)->late_worst_us, 23000); CHECK_EQ(aefw_meas(fw)->steps, 5);
    CHECK_EQ(aefw_meas(fw)->stack_left, 5000);
    P.stack = 3100; aefw_step(fw); P.stack = 4000; aefw_step(fw);
    CHECK_EQ(aefw_meas(fw)->stack_left, 3100);           /* the lowest seen */
    /* the helper task was stopped and made again: the time it was off is not a late turn */
    { uint32_t late = aefw_meas(fw)->late, worst = aefw_meas(fw)->late_worst_us;
      aefw_rest(fw); P.now += 60000000; aefw_step(fw); P.now += 1000; aefw_step(fw);
      CHECK_EQ(aefw_meas(fw)->late, late); CHECK_EQ(aefw_meas(fw)->late_worst_us, worst); }
    CHECK_EQ(aefw_now_ms(fw), P.now / 1000);
    aefw_free(fw);
}

static void test_stored_values(void)
{
    aefw_t *fw = fresh();
    aefw_ident_t id = {{1, 2, 3, 4, 5, 6, 7, 0xF8}}, back = {{0}};
    aefw_settings_t s = {0, 0}, s2 = {1, 20013};
    CHECK_EQ(aefw_ident_load(fw, &back), AEFW_E_NONE);
    CHECK_EQ(aefw_settings_load(fw, &s), AEFW_E_NONE);
    CHECK_EQ(s.mode, 0); CHECK_EQ(s.udp_port, AEFW_UDP_PORT);    /* the defaults */
    CHECK_EQ(aefw_ident_save(fw, &id), AEFW_OK);
    CHECK_EQ(aefw_ident_load(fw, &back), AEFW_OK);
    CHECK(!memcmp(back.hid, id.hid, 8));
    CHECK_EQ(aefw_settings_save(fw, &s2), AEFW_OK);
    CHECK_EQ(aefw_settings_load(fw, &s), AEFW_OK);
    CHECK_EQ(s.mode, 1); CHECK_EQ(s.udp_port, 20013);
    CHECK_EQ(aefw_meas(fw)->nv_saved, 2);
    /* one flipped bit anywhere: not taken */
    int i = nv_slot("id", 0);
    CHECK(i >= 0); CHECK_EQ(P.nv_len[i], 1 + 8 + 4);
    for (int b = 0; b < P.nv_len[i] * 8; b++) {
        P.nv[i][b / 8] ^= (uint8_t)(1 << (b % 8));
        CHECK_EQ(aefw_ident_load(fw, &back), AEFW_E_NONE);
        P.nv[i][b / 8] ^= (uint8_t)(1 << (b % 8));
    }
    CHECK_EQ(aefw_ident_load(fw, &back), AEFW_OK);
    P.nv_len[i]--; CHECK_EQ(aefw_ident_load(fw, &back), AEFW_E_NONE); P.nv_len[i]++;
    {   /* a record of another version, whole and with its own right check sum, is not ours to read */
        uint32_t c;
        P.nv[i][0] = 2;
        c = aefw_crc32(P.nv[i], 9);
        P.nv[i][9] = (uint8_t)c; P.nv[i][10] = (uint8_t)(c >> 8); P.nv[i][11] = (uint8_t)(c >> 16); P.nv[i][12] = (uint8_t)(c >> 24);
        CHECK_EQ(aefw_ident_load(fw, &back), AEFW_E_NONE);
        P.nv[i][0] = 1;
        c = aefw_crc32(P.nv[i], 9);
        P.nv[i][9] = (uint8_t)c; P.nv[i][10] = (uint8_t)(c >> 8); P.nv[i][11] = (uint8_t)(c >> 16); P.nv[i][12] = (uint8_t)(c >> 24);
        CHECK_EQ(aefw_ident_load(fw, &back), AEFW_OK);
    }
    uint8_t big[AEFW_NV_MAX + 1] = {0};
    CHECK_EQ(aefw_nv_save(fw, "x", big, sizeof big), AEFW_E_ARG);
    P.nv_fail = 1; CHECK_EQ(aefw_ident_save(fw, &id), AEFW_E_IO);
    aefw_free(fw);
}

static void test_no_store_write_while_a_call_is_up(void)
{
    aefw_t *fw = fresh();
    aefw_ident_t id = {{9, 9, 9, 9, 9, 9, 9, 9}}, back;
    aefw_call(fw, 1);
    CHECK_EQ(aefw_ident_save(fw, &id), AEFW_E_BUSY);
    CHECK_EQ(P.nv_sets, 0);                              /* the flash was not touched */
    CHECK_EQ(aefw_meas(fw)->nv_refused, 1);
    CHECK_EQ(aefw_ident_load(fw, &back), AEFW_E_NONE);   /* reading is allowed */
    aefw_call(fw, 0);
    CHECK_EQ(aefw_ident_save(fw, &id), AEFW_OK);
    CHECK_EQ(P.nv_sets, 1);
    aefw_free(fw);
}

static void test_crc32_is_zlibs(void)
{
    CHECK_EQ(aefw_crc32((const uint8_t *)"123456789", 9), 0xCBF43926u);
    CHECK_EQ(aefw_crc32((const uint8_t *)"", 0), 0u);
}

static void test_power_timing(void)
{
    aefw_t *fw = fresh();
    const aefw_meas_t *m = aefw_meas(fw);
    CHECK_EQ(m->pow_soft_us, -1); CHECK_EQ(m->pow_hw_us, -1); CHECK_EQ(m->pow_agree, -1);   /* before any run */
#ifdef WITH_POW
    CHECK_EQ(aefw_measure_pow(fw), AEFW_OK);
    CHECK_EQ(m->pow_soft_g_us, 700 * 256); CHECK_EQ(m->pow_soft_us, 700 * 256);
    CHECK_EQ(m->pow_hw_g_us, 40000); CHECK_EQ(m->pow_hw_us, 40000);
    CHECK_EQ(P.pow_hw_calls, 2);
    CHECK_EQ(m->pow_agree, 1);
    P.pow_hw_wrong = 1;
    CHECK_EQ(aefw_measure_pow(fw), AEFW_OK);
    CHECK_EQ(m->pow_agree, 0);                           /* a chip routine that differs from the tested one is seen */
#elif defined(REAL_POW)                                  /* the library's own routine: the harness runs it to the end */
    aefw_free(fw);
    static aefw_port_t pr;
    pr = mk_port(); pr.pow_hw = NULL;
    fw = aefw_new(&pr); m = aefw_meas(fw);
    CHECK_EQ(aefw_measure_pow(fw), AEFW_OK);
    CHECK(m->pow_soft_g_us >= 0); CHECK(m->pow_soft_us >= 0); CHECK_EQ(m->pow_hw_us, -1); CHECK_EQ(m->pow_agree, -1);
#else
    CHECK_EQ(aefw_measure_pow(fw), AEFW_OK);
    CHECK_EQ(m->pow_soft_us, -1);                        /* the portable power is not linked in this program */
    CHECK_EQ(m->pow_hw_us, 40000); CHECK_EQ(m->pow_agree, -1);
    aefw_free(fw);
    static aefw_port_t p;
    fw = fresh(); aefw_free(fw);
    p = mk_port(); p.pow_hw = NULL;
    fw = aefw_new(&p);
    CHECK_EQ(aefw_measure_pow(fw), AEFW_E_NONE);         /* neither exists */
    CHECK_EQ(aefw_meas(fw)->pow_hw_us, -1);
#endif
    aefw_free(fw);
}

static void test_report(void)
{
    aefw_t *fw = fresh();
    char out[1400], small[40];
    uint8_t buf[8];
    aefw_req_t q = {"GET", "https://example.org/", NULL, NULL, NULL, 0, 0};
    aefw_resp_t a = {buf, sizeof buf, 0, 0, 0};
    push(1, 2, "abc", 3);
    aefw_step(fw);
    aefw_https(fw, &q, &a);
    aefw_game(fw, 1);
    int n = aefw_report(fw, "\"stacks\":{\"red\":4321}", out, sizeof out);
    CHECK(n > 0); CHECK_EQ((size_t)n, strlen(out));
    CHECK(out[0] == '{'); CHECK(out[n - 2] == '}'); CHECK(out[n - 1] == '\n');
    CHECK(strstr(out, "\"heap_total\":235000,\"heap_free\":111000,\"heap_min\":90000,\"heap_largest\":60000") != NULL);
    CHECK(strstr(out, "\"game\":1") != NULL); CHECK(strstr(out, "\"call\":0") != NULL);
    CHECK(strstr(out, "\"rx\":1") != NULL); CHECK(strstr(out, "\"tls_done\":1") != NULL); CHECK(strstr(out, "\"tls_ms\":250") != NULL);
    CHECK(strstr(out, "\"tls_before_free\":111000") != NULL); CHECK(strstr(out, "\"pow_soft_us\":-1") != NULL);
    CHECK(strstr(out, "\"stack_size\":8192") != NULL); CHECK(strstr(out, ",\"stacks\":{\"red\":4321}}") != NULL);
    int depth = 0, quotes = 0;
    for (int i = 0; i < n; i++) { if (out[i] == '{') depth++; if (out[i] == '}') depth--; if (out[i] == '"') quotes++; }
    CHECK_EQ(depth, 0); CHECK_EQ(quotes % 2, 0);
    CHECK_EQ(aefw_report(fw, NULL, small, sizeof small), -1); CHECK_EQ(small[0], 0);
    n = aefw_report(fw, NULL, out, sizeof out);
    CHECK(n > 0 && out[n - 2] == '}' && out[n - 3] != ',');
    aefw_free(fw);
}

int main(void)
{
    test_new_needs_the_port();
    test_https_passes_through();
    test_no_https_while_a_game_runs();
    test_a_game_that_starts_in_a_request_is_told();
    test_https_failure_and_bad_arguments();
    test_step_hands_datagrams_on();
    test_step_reads_at_most_64_a_turn();
    test_a_datagram_over_the_buffer_is_dropped_whole();
    test_echo_answers_only_the_home_network();
    test_udp_send_counts();
    test_step_measures_late_turns_and_stack();
    test_stored_values();
    test_no_store_write_while_a_call_is_up();
    test_crc32_is_zlibs();
    test_power_timing();
    test_report();
#if defined(REAL_POW)
    T_DONE("fw_core (with the library's power)");
#elif defined(WITH_POW)
    T_DONE("fw_core (with the power stand-ins)");
#else
    T_DONE("fw_core");
#endif
}
