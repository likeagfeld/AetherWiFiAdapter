/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the matchmaker's connection kept between questions (aefw.h, AEFW_KEEP), against a
 * scripted port that plays the connection and its server. No socket, no clock of its own. Built with -DAEFW_KEEP. */
#include "at.h"
#include "aefw.h"

static struct {
    uint64_t now;
    aefw_heap_t heap;
    int conn;                       /* the port's connection stands */
    int asks, connects, drops, none_sent, plain;
    int dead, says_close, io_fail, connect_fails, lies_alive;
    size_t body_len;
    int last_connect; uint32_t last_timeout; char last_url[120];
    aefw_t *nest, *game_at_ask; int nest_ask, nest_drop, nest_active, nest_game;
} K;

static int k_send(void *c, uint32_t ip, uint16_t port, const uint8_t *d, size_t n) { (void)c; (void)ip; (void)port; (void)d; (void)n; return 0; }
static int k_recv(void *c, uint8_t *b, size_t cap, uint32_t *ip, uint16_t *port) { (void)c; (void)b; (void)cap; (void)ip; (void)port; return 0; }
static uint64_t k_now(void *c) { (void)c; return K.now; }
static void k_random(void *c, uint8_t *o, size_t n) { (void)c; memset(o, 7, n); }
static int k_https(void *c, const aefw_req_t *q, aefw_resp_t *a)
{
    (void)c; (void)q;
    K.plain++; K.now += 250000;
    a->status = 200; a->len = 0;
    return 0;
}
static int k_nv_get(void *c, const char *k, void *o, size_t cap) { (void)c; (void)k; (void)o; (void)cap; return -1; }
static int k_nv_set(void *c, const char *k, const void *d, size_t n) { (void)c; (void)k; (void)d; (void)n; return 0; }
static void k_heap(void *c, aefw_heap_t *h) { (void)c; *h = K.heap; }

static int k_ask(void *c, const aefw_req_t *q, aefw_resp_t *a, int connect, int *alive)
{
    (void)c;
    K.asks++; K.last_connect = connect; K.last_timeout = q->timeout_ms;
    snprintf(K.last_url, sizeof K.last_url, "%s", q->url);
    if (K.nest) {
        uint8_t b2[4];
        aefw_resp_t r2 = {b2, sizeof b2, 0, 0, 0};
        aefw_t *fw = K.nest;
        K.nest = NULL;
        K.nest_active = aefw_tls_active(fw);
        K.nest_ask = aefw_https_keep(fw, q, &r2);
        K.nest_drop = aefw_keep_drop(fw);
        K.nest_game = aefw_game(fw, 1);
    }
    if (!K.conn) {
        if (!connect) { K.none_sent++; return AEFW_E_CLOSED; }
        K.connects++;
        K.now += 600000;                                /* the handshake */
        if (K.connect_fails) return AEFW_E_IO;
        K.conn = 1;
    } else if (K.dead) {
        K.dead = 0;                                     /* the next connection is a good one */
        if (K.game_at_ask) { (void)aefw_game(K.game_at_ask, 1); K.game_at_ask = NULL; }
        return AEFW_E_CLOSED;                           /* the port leaves the dropping to the layer here */
    }
    K.now += 80000;
    if (K.io_fail) { *alive = K.lies_alive; return AEFW_E_IO; }
    a->status = 200;
    a->len = K.body_len < a->cap ? K.body_len : a->cap;
    a->truncated = K.body_len > a->cap;
    memset(a->buf, 'x', a->len);
    *alive = K.lies_alive ? 1 : !K.says_close;
    return 0;
}
static void k_drop(void *c) { (void)c; K.drops++; K.conn = 0; }

static aefw_t *fresh(int with_keep)
{
    aefw_port_t p;
    memset(&K, 0, sizeof K); memset(&p, 0, sizeof p);
    K.now = 5000000; K.body_len = 5;
    K.heap.total = 247000; K.heap.free_now = 22848; K.heap.lowest = 20000; K.heap.largest = 12000;
    p.udp_send = k_send; p.udp_recv = k_recv; p.now_us = k_now; p.random = k_random; p.https = k_https;
    p.nv_get = k_nv_get; p.nv_set = k_nv_set; p.heap = k_heap;
    if (with_keep) { p.keep_ask = k_ask; p.keep_drop = k_drop; }
    return aefw_new(&p);
}

static uint8_t buf[16];
static int ask(aefw_t *fw, const char *url)
{
    aefw_req_t q = {"GET", url, NULL, NULL, NULL, 0, 0};
    aefw_resp_t a = {buf, sizeof buf, 0, 0, 0};
    return aefw_https_keep(fw, &q, &a);
}
#define MM "https://mm.invalid/m.php?a=1"
static aefw_keep_t G;
static const aefw_keep_t *st(aefw_t *fw) { aefw_keep_get(fw, &G); return &G; }

static void test_port_without_it_is_as_before(void)
{
    aefw_t *fw = fresh(0);
    CHECK_EQ(ask(fw, MM), AEFW_OK);
    CHECK_EQ(K.plain, 1); CHECK_EQ(K.asks, 0);
    aefw_game(fw, 1);
    CHECK_EQ(ask(fw, MM), AEFW_E_GAME);
    CHECK_EQ(K.plain, 1); CHECK_EQ(aefw_meas(fw)->tls_refused, 1);
    CHECK_EQ(st(fw)->alive, 0); CHECK_EQ(st(fw)->made, 0);
    CHECK_EQ(aefw_keep_drop(fw), 0); CHECK_EQ(K.drops, 0);
    aefw_free(fw);
}

static void test_outside_a_game(void)
{
    aefw_t *fw = fresh(1);
    /* a fresh time of 0: every question outside a game on a new connection, which is then left standing */
    CHECK_EQ(AEFW_KEEP_FRESH_MS, 4700);         /* the server closes after 5 s without a question */
    aefw_keep_set(fw, 0, AEFW_KEEP_REMAKE_BYTES, AEFW_KEEP_REMAKE_BLOCK);
    CHECK_EQ(ask(fw, MM), AEFW_OK);
    CHECK_EQ(K.connects, 1); CHECK_EQ(K.last_connect, 1); CHECK_EQ(K.plain, 0); CHECK_EQ(K.last_timeout, 0);
    CHECK_STR(K.last_url, MM);
    CHECK_EQ(st(fw)->made, 1); CHECK_EQ(st(fw)->alive, 1); CHECK_EQ(st(fw)->kept, 0); CHECK_EQ(K.conn, 1);
    CHECK_EQ(aefw_meas(fw)->tls_done, 1); CHECK_EQ(aefw_meas(fw)->tls_ms, 680); CHECK_EQ(aefw_meas(fw)->tls_status, 200);
    CHECK_EQ(aefw_meas(fw)->tls_len, 5); CHECK_EQ(aefw_tls_active(fw), 0);
    K.now += 1000000;
    CHECK_EQ(st(fw)->idle_ms, 1000);
    CHECK_EQ(ask(fw, MM), AEFW_OK);
    CHECK_EQ(K.connects, 2); CHECK_EQ(K.drops, 1); CHECK_EQ(st(fw)->made, 2); CHECK_EQ(st(fw)->stale, 1); CHECK_EQ(st(fw)->kept, 0);
    /* with a fresh time: used again inside it, made anew after it */
    aefw_keep_set(fw, 5000, AEFW_KEEP_REMAKE_BYTES, AEFW_KEEP_REMAKE_BLOCK);
    K.now += 5000000;
    CHECK_EQ(ask(fw, MM), AEFW_OK);
    CHECK_EQ(K.connects, 2); CHECK_EQ(st(fw)->kept, 1); CHECK_EQ(st(fw)->made, 2); CHECK_EQ(st(fw)->stale, 1);
    K.now += 5001000;
    CHECK_EQ(ask(fw, MM), AEFW_OK);
    CHECK_EQ(K.connects, 3); CHECK_EQ(st(fw)->kept, 1); CHECK_EQ(st(fw)->made, 3); CHECK_EQ(st(fw)->stale, 2);
    /* another server: the standing one is closed (not counted stale), a new one made */
    CHECK_EQ(ask(fw, "https://other.invalid/x"), AEFW_OK);
    CHECK_EQ(K.connects, 4); CHECK_EQ(K.drops, 3); CHECK_EQ(st(fw)->stale, 2); CHECK_EQ(st(fw)->made, 4);
    CHECK_EQ(ask(fw, "https://other.invalid:444/x"), AEFW_OK);      /* the port is part of the server's name */
    CHECK_EQ(K.connects, 5);
    CHECK_EQ(ask(fw, "https://other.invalid:444"), AEFW_OK);        /* no path: the same server */
    CHECK_EQ(K.connects, 5); CHECK_EQ(st(fw)->kept, 2);
    CHECK_EQ(K.last_timeout, AEFW_KEEP_GAME_MS);            /* on one that stands no question waits longer than this */
    /* the server closed it meanwhile: the same question once more on a new connection, so none is lost */
    { uint32_t asks = K.asks;
      K.dead = 1;
      CHECK_EQ(ask(fw, "https://other.invalid:444/y"), AEFW_OK);
      CHECK_EQ(K.asks, asks + 2); CHECK_EQ(K.last_timeout, 0); CHECK_STR(K.last_url, "https://other.invalid:444/y"); }
    CHECK_EQ(st(fw)->lost_idle, 1); CHECK_EQ(st(fw)->alive, 1); CHECK_EQ(K.conn, 1); CHECK_EQ(st(fw)->lost_game, 0);
    CHECK_EQ(K.connects, 6); CHECK_EQ(st(fw)->made, 6); CHECK_EQ(st(fw)->kept, 2); CHECK_EQ(aefw_meas(fw)->tls_status, 200);
    /* not when a game has started meanwhile: from there no connection is made */
    { uint32_t asks = K.asks;
      K.dead = 1; K.game_at_ask = fw;
      CHECK_EQ(ask(fw, "https://other.invalid:444/y"), AEFW_E_CLOSED);
      CHECK_EQ(K.asks, asks + 1); CHECK_EQ(K.connects, 6); CHECK_EQ(st(fw)->alive, 0); CHECK_EQ(st(fw)->lost_idle, 2);
      (void)aefw_game(fw, 0); }
    CHECK_EQ(ask(fw, "https://other.invalid:444/y"), AEFW_OK);
    /* nor a POST: the server may have done it */
    { aefw_req_t q; aefw_resp_t a; uint8_t b[32]; uint32_t asks = K.asks;
      memset(&q, 0, sizeof q); memset(&a, 0, sizeof a);
      q.method = "POST"; q.url = "https://other.invalid:444/y"; a.buf = b; a.cap = sizeof b;
      K.dead = 1;
      CHECK_EQ(aefw_https_keep(fw, &q, &a), AEFW_E_CLOSED);
      CHECK_EQ(K.asks, asks + 1); }
    K.dead = 0;
    /* the making fails: nothing stands, nothing counted as made */
    { uint32_t made = st(fw)->made;
      K.connect_fails = 1;
      CHECK_EQ(ask(fw, MM), AEFW_E_IO);
      CHECK_EQ(st(fw)->made, made); CHECK_EQ(st(fw)->alive, 0); CHECK_EQ(st(fw)->lost_idle, 3); }
    aefw_free(fw);
}

static aefw_t *standing(void)       /* a connection made outside a game, then the game starts */
{
    aefw_t *fw = fresh(1);
    CHECK_EQ(ask(fw, MM), AEFW_OK);
    CHECK_EQ(aefw_game(fw, 1), 0);
    return fw;
}

static void test_in_a_game_on_the_standing_connection(void)
{
    aefw_t *fw = standing();
    K.now += 30000000;
    CHECK_EQ(ask(fw, MM), AEFW_OK);
    CHECK_EQ(K.connects, 1); CHECK_EQ(K.last_connect, 0); CHECK_EQ(K.asks, 2);
    CHECK_EQ(K.last_timeout, AEFW_KEEP_GAME_MS);            /* a question in a game does not wait ten seconds */
    CHECK_EQ(st(fw)->in_game, 1); CHECK_EQ(st(fw)->kept, 1); CHECK_EQ(st(fw)->alive, 1); CHECK_EQ(st(fw)->stale, 0);
    CHECK_EQ(aefw_meas(fw)->tls_refused, 0); CHECK_EQ(aefw_meas(fw)->tls_done, 2); CHECK_EQ(aefw_meas(fw)->tls_ms, 80);
    { aefw_req_t q = {"GET", MM, NULL, NULL, NULL, 0, 1500};          /* a shorter wait of the caller's is kept */
      aefw_resp_t a = {buf, sizeof buf, 0, 0, 0};
      CHECK_EQ(aefw_https_keep(fw, &q, &a), AEFW_OK); CHECK_EQ(K.last_timeout, 1500); }
    { aefw_req_t q = {"GET", MM, NULL, NULL, NULL, 0, 9000};
      aefw_resp_t a = {buf, sizeof buf, 0, 0, 0};
      CHECK_EQ(aefw_https_keep(fw, &q, &a), AEFW_OK); CHECK_EQ(K.last_timeout, AEFW_KEEP_GAME_MS); }
    /* the plain way stays shut in a game, and does not touch the standing connection */
    { aefw_req_t q = {"GET", MM, NULL, NULL, NULL, 0, 0};
      aefw_resp_t a = {buf, sizeof buf, 0, 0, 0};
      CHECK_EQ(aefw_https(fw, &q, &a), AEFW_E_GAME); CHECK_EQ(K.plain, 0); CHECK_EQ(st(fw)->alive, 1); }
    /* another server in a game: not put, the standing connection is left alone */
    CHECK_EQ(ask(fw, "https://other.invalid/x"), AEFW_E_GAME);
    CHECK_EQ(st(fw)->other_host, 1); CHECK_EQ(st(fw)->alive, 1); CHECK_EQ(K.drops, 0); CHECK_EQ(K.asks, 4);
    CHECK_EQ(aefw_meas(fw)->tls_refused, 2);
    /* the game ends: the standing one serves on, and once it has rested too long a new one is made */
    aefw_game(fw, 0);
    CHECK_EQ(ask(fw, MM), AEFW_OK);
    CHECK_EQ(K.connects, 1); CHECK_EQ(K.last_timeout, AEFW_KEEP_GAME_MS);
    K.now += AEFW_KEEP_FRESH_MS * 1000u;
    CHECK_EQ(aefw_keep_ready(fw), 1);
    K.now += 1000u;
    CHECK_EQ(aefw_keep_ready(fw), 0);
    CHECK_EQ(ask(fw, MM), AEFW_OK);
    CHECK_EQ(K.connects, 2); CHECK_EQ(K.last_timeout, 0);
    aefw_free(fw);
}

static void test_lost_in_a_game(void)
{
    aefw_t *fw = standing();
    K.dead = 1;                                             /* the server closed it meanwhile */
    CHECK_EQ(ask(fw, MM), AEFW_E_CLOSED);
    CHECK_EQ(st(fw)->lost_game, 1); CHECK_EQ(st(fw)->alive, 0); CHECK_EQ(K.drops, 1); CHECK_EQ(K.conn, 0);
    CHECK_EQ(K.connects, 1); CHECK_EQ(st(fw)->in_game, 0);
    K.dead = 0;
    /* nothing stands and the game's heap has not the room: the question is not put (as without the option) */
    CHECK_EQ(ask(fw, MM), AEFW_E_GAME);
    CHECK_EQ(K.asks, 2); CHECK_EQ(st(fw)->not_remade, 1); CHECK_EQ(aefw_meas(fw)->tls_refused, 1); CHECK_EQ(K.connects, 1);
    CHECK_EQ(aefw_tls_active(fw), 0);
    aefw_free(fw);

    fw = standing();                                        /* an input error on it */
    K.io_fail = 1;
    CHECK_EQ(ask(fw, MM), AEFW_E_IO);
    CHECK_EQ(st(fw)->lost_game, 1); CHECK_EQ(st(fw)->alive, 0); CHECK_EQ(K.drops, 1);
    aefw_free(fw);

    fw = standing();                                        /* a failed question never leaves one standing, whatever the port says */
    K.io_fail = 1; K.lies_alive = 1;
    CHECK_EQ(ask(fw, MM), AEFW_E_IO);
    CHECK_EQ(st(fw)->alive, 0); CHECK_EQ(K.drops, 1); CHECK_EQ(K.conn, 0);
    aefw_free(fw);

    fw = standing();                                        /* the answer came, and the server said close */
    K.says_close = 1;
    CHECK_EQ(ask(fw, MM), AEFW_OK);
    CHECK_EQ(st(fw)->in_game, 1); CHECK_EQ(st(fw)->lost_game, 1); CHECK_EQ(st(fw)->alive, 0); CHECK_EQ(K.drops, 1);
    CHECK_EQ(ask(fw, MM), AEFW_E_GAME); CHECK_EQ(st(fw)->not_remade, 1);
    aefw_free(fw);

    fw = standing();                                        /* an answer that was not read whole: never used again */
    K.body_len = sizeof buf + 1; K.lies_alive = 1;
    CHECK_EQ(ask(fw, MM), AEFW_OK);
    CHECK_EQ(st(fw)->alive, 0); CHECK_EQ(K.drops, 1); CHECK_EQ(st(fw)->lost_game, 1);
    aefw_free(fw);

    fw = fresh(1);                                          /* said close outside a game: nothing lost, nothing stands */
    K.says_close = 1;
    CHECK_EQ(ask(fw, MM), AEFW_OK);
    CHECK_EQ(st(fw)->alive, 0); CHECK_EQ(st(fw)->made, 1); CHECK_EQ(st(fw)->lost_game, 0); CHECK_EQ(st(fw)->lost_idle, 0);
    CHECK_EQ(K.drops, 1);
    aefw_game(fw, 1);
    CHECK_EQ(ask(fw, MM), AEFW_E_GAME); CHECK_EQ(st(fw)->not_remade, 1);
    aefw_free(fw);
}

static void test_made_anew_in_a_game_only_with_the_memory(void)
{
    aefw_t *fw = fresh(1);
    aefw_game(fw, 1);
    aefw_keep_set(fw, 0, 20000, 6000);
    K.heap.free_now = 20000 + AEFW_KEEP_FLOOR - 1; K.heap.largest = 6000;
    CHECK_EQ(ask(fw, MM), AEFW_E_GAME); CHECK_EQ(K.asks, 0); CHECK_EQ(st(fw)->not_remade, 1);
    K.heap.free_now = 20000 + AEFW_KEEP_FLOOR; K.heap.largest = 5999;
    CHECK_EQ(ask(fw, MM), AEFW_E_GAME); CHECK_EQ(K.asks, 0); CHECK_EQ(st(fw)->not_remade, 2);
    K.heap.largest = 6000;
    CHECK_EQ(ask(fw, MM), AEFW_OK);
    CHECK_EQ(K.connects, 1); CHECK_EQ(K.last_connect, 1); CHECK_EQ(st(fw)->remade, 1); CHECK_EQ(st(fw)->made, 0);
    CHECK_EQ(st(fw)->in_game, 1); CHECK_EQ(st(fw)->alive, 1); CHECK_EQ(K.last_timeout, AEFW_KEEP_GAME_MS);
    CHECK_EQ(ask(fw, MM), AEFW_OK); CHECK_EQ(K.connects, 1); CHECK_EQ(st(fw)->kept, 1);
    /* 0 bytes: never in a game, whatever is free */
    CHECK_EQ(aefw_keep_drop(fw), 0); CHECK_EQ(st(fw)->dropped, 1); CHECK_EQ(st(fw)->alive, 0);
    aefw_keep_set(fw, 0, 0, 0);
    K.heap.free_now = 200000; K.heap.largest = 100000;
    CHECK_EQ(ask(fw, MM), AEFW_E_GAME); CHECK_EQ(K.connects, 1);
    /* the defaults: a 2-console host's 22,848 is not enough */
    aefw_free(fw);
    fw = fresh(1);
    aefw_game(fw, 1);
    CHECK_EQ(ask(fw, MM), AEFW_E_GAME); CHECK_EQ(K.asks, 0);
    K.heap.free_now = AEFW_KEEP_REMAKE_BYTES + AEFW_KEEP_FLOOR; K.heap.largest = AEFW_KEEP_REMAKE_BLOCK;
    CHECK_EQ(ask(fw, MM), AEFW_OK); CHECK_EQ(st(fw)->remade, 1);
    /* the making fails in a game: nothing stands */
    aefw_keep_drop(fw);
    K.connect_fails = 1;
    CHECK_EQ(ask(fw, MM), AEFW_E_IO); CHECK_EQ(st(fw)->remade, 1); CHECK_EQ(st(fw)->alive, 0); CHECK_EQ(st(fw)->lost_game, 0);
    aefw_free(fw);
}

static void test_one_request_at_a_time(void)
{
    aefw_t *fw = fresh(1);
    K.nest = fw;
    CHECK_EQ(ask(fw, MM), AEFW_OK);
    CHECK_EQ(K.nest_active, 1); CHECK_EQ(K.nest_ask, AEFW_E_BUSY); CHECK_EQ(K.nest_drop, AEFW_E_BUSY);
    CHECK_EQ(K.nest_game, 1);                               /* a game that starts meanwhile is told a request runs */
    CHECK_EQ(K.asks, 1); CHECK_EQ(K.drops, 0); CHECK_EQ(st(fw)->alive, 1);
    aefw_free(fw);
}

static void test_drop_free_and_arguments(void)
{
    aefw_t *fw = fresh(1);
    uint8_t b[4];
    aefw_req_t q = {"GET", MM, NULL, NULL, NULL, 0, 0};
    aefw_resp_t a = {b, sizeof b, 0, 0, 0};
    char longhost[200];
    CHECK_EQ(aefw_keep_drop(fw), 0); CHECK_EQ(st(fw)->dropped, 0);
    CHECK_EQ(ask(fw, MM), AEFW_OK);
    CHECK_EQ(aefw_keep_drop(fw), 0); CHECK_EQ(st(fw)->dropped, 1); CHECK_EQ(K.conn, 0); CHECK_EQ(st(fw)->idle_ms, 0);
    CHECK_EQ(ask(fw, MM), AEFW_OK);
    { int d = K.drops; aefw_free(fw); CHECK_EQ(K.drops, d + 1); CHECK_EQ(K.conn, 0); }
    fw = fresh(1);
    q.method = "PUT"; CHECK_EQ(aefw_https_keep(fw, &q, &a), AEFW_E_ARG);
    q.method = "GET"; q.url = NULL; CHECK_EQ(aefw_https_keep(fw, &q, &a), AEFW_E_ARG);
    q.url = MM; a.buf = NULL; CHECK_EQ(aefw_https_keep(fw, &q, &a), AEFW_E_ARG);
    CHECK_EQ(aefw_https_keep(fw, NULL, &a), AEFW_E_ARG); CHECK_EQ(aefw_https_keep(fw, &q, NULL), AEFW_E_ARG);
    CHECK_EQ(K.asks, 0);
    /* a server name too long to remember, or no scheme: by the plain way, nothing kept */
    memset(longhost, 'h', sizeof longhost); memcpy(longhost, "https://", 8); longhost[150] = '/'; longhost[151] = 0;
    CHECK_EQ(ask(fw, longhost), AEFW_OK); CHECK_EQ(K.plain, 1); CHECK_EQ(K.asks, 0); CHECK_EQ(st(fw)->alive, 0);
    CHECK_EQ(ask(fw, "mm.invalid/x"), AEFW_OK); CHECK_EQ(K.plain, 2); CHECK_EQ(K.asks, 0);
    memset(longhost, 'h', sizeof longhost); memcpy(longhost, "https://", 8); longhost[AEFW_KEEP_HOST - 1] = '/'; longhost[AEFW_KEEP_HOST] = 0;
    CHECK_EQ(ask(fw, longhost), AEFW_OK); CHECK_EQ(K.asks, 1); CHECK_EQ(st(fw)->alive, 1);   /* the longest that is kept */
    longhost[AEFW_KEEP_HOST - 1] = 'h'; longhost[AEFW_KEEP_HOST] = '/'; longhost[AEFW_KEEP_HOST + 1] = 0;
    CHECK_EQ(ask(fw, longhost), AEFW_OK); CHECK_EQ(K.plain, 3); CHECK_EQ(K.asks, 1);    /* one longer: by the plain way */
    CHECK_EQ(st(fw)->alive, 1);                                           /* and the standing one is not touched */
    aefw_game(fw, 1);
    CHECK_EQ(ask(fw, longhost), AEFW_E_GAME); CHECK_EQ(K.plain, 3);       /* which is shut in a game */
    aefw_free(fw);
}

int main(void)
{
    test_port_without_it_is_as_before();
    test_outside_a_game();
    test_in_a_game_on_the_standing_connection();
    test_lost_in_a_game();
    test_made_anew_in_a_game_only_with_the_memory();
    test_one_request_at_a_time();
    test_drop_free_and_arguments();
    T_DONE("test_fw_keep");
}
