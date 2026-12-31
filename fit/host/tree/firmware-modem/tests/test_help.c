/* SPDX-License-Identifier: GPL-3.0-only
 * aw_help.c with the real helper core (p2_core and its library), the real platform layer (aefw.c) on a scripted
 * port, and the real aw_shell, aw_side, aw_door, aw_call, aw_modem. No socket, no network: what the core sends
 * is counted, what it is to receive is handed to it. PC only.
 * What this shows: the door's dial makes a real core and frees it by the core's own leave and quiet, memory
 * taken is given back, datagrams and matchmaker questions reach the core and its answers the port, and nothing
 * is asked of the matchmaker in a game. It does not show a lobby: there is no other helper here. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include "../aw_help.h"

static int fails, checks;
#define OK(c) do { checks++; if (!(c)) { fails++; if (fails < 40) printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static uint32_t now;                /* ms */
static aw_modem_t M;
static aw_shell_t SH;
static aw_help_t H;
static aefw_t *FW;

/* ---- the platform layer's port, scripted */
static int sent, sent_bytes, https_calls, https_status, nv_n, nv_sets;
static uint32_t sent_ip; static uint16_t sent_port;
static uint8_t nv_d[80];
static struct { uint32_t ip; uint16_t port; uint8_t d[320]; int n; } inq[8];
static int in_n;
static char https_url[400], https_agent[200];
#define STUN_IP 0xC6336407u     /* 198.51.100.7, a made-up STUN server; it answers that we are 203.0.113.9:20011 */
static int stun_asked;
static int no_send = -1, word_at_once;
static void word_now(const uint8_t *d, size_t n);
/* the board (aw_live): what it was sent, and how it answers: 0 not at all, 1 by its rule (another token: "T", else
 * "K"), 2 always "T". With AW_BOARD=<port> it is the real server on 127.0.0.1. */
#define BOARD_IP 0xCB000005u
static char board[8][340]; static int board_n, board_says, board_sock = -1;
static int f_send(void *c, uint32_t ip, uint16_t port, const uint8_t *d, size_t n)
{
    static const uint8_t addr[12] = { 0, 0x20, 0, 8, 0, 1, 0x4E ^ 0x21, 0x2B ^ 0x12, 203 ^ 0x21, 0 ^ 0x12, 113 ^ 0xA4, 9 ^ 0x42 };

    (void)c;
    if (ip == STUN_IP && port == 3478 && n == 20) {
        stun_asked++;
        if (in_n < 8) {
            memcpy(inq[in_n].d, d, 20); inq[in_n].d[0] = 1; inq[in_n].d[1] = 1; inq[in_n].d[2] = 0; inq[in_n].d[3] = 12;
            memcpy(inq[in_n].d + 20, addr, 12);
            inq[in_n].n = 32; inq[in_n].ip = ip; inq[in_n].port = port; in_n++;
        }
        return 0;
    }
    if (n > 4 && d[4] == no_send) { errno = 12; return -1; }      /* the WiFi driver has no room: this kind is refused */
    if (word_at_once) word_now(d, n);
    sent++; sent_bytes += (int)n; sent_ip = ip; sent_port = port;
    if (port == 8792 && ip == BOARD_IP) {
        const char *w = NULL;

        if (board_sock >= 0) return send(board_sock, d, n, 0) == (ssize_t)n ? 0 : -1;
        if (board_n < 8 && n < sizeof board[0]) { memcpy(board[board_n], d, n); board[board_n][n] = 0; }
        board_n++;
        if (board_says == 2 || (board_says == 1 && (n < 21 || memcmp(d, "AB1 00112233445566aa ", 21)))) w = "AB1 T 00112233445566aa";
        else if (board_says == 1) w = "AB1 K";
        if (w && in_n < 8) { inq[in_n].ip = ip; inq[in_n].port = port; inq[in_n].n = (int)strlen(w); memcpy(inq[in_n].d, w, strlen(w)); in_n++; }
    }
    return 0;
}
static int f_recv(void *c, uint8_t *b, size_t cap, uint32_t *ip, uint16_t *port)
{
    int n;
    (void)c;
    if (board_sock >= 0 && (n = (int)recv(board_sock, b, cap, MSG_DONTWAIT)) > 0) { *ip = BOARD_IP; *port = 8792; return n; }
    if (!in_n) return 0;
    in_n--; n = inq[in_n].n;
    if ((size_t)n > cap) return 0;
    memcpy(b, inq[in_n].d, (size_t)n); *ip = inq[in_n].ip; *port = inq[in_n].port;
    return n;
}
static uint64_t f_now(void *c) { (void)c; return (uint64_t)now * 1000u; }
static void f_random(void *c, uint8_t *o, size_t n) { (void)c; while (n--) *o++ = (uint8_t)rand(); }
static int f_https(void *c, const aefw_req_t *q, aefw_resp_t *a)
{
    (void)c;
    https_calls++;
    snprintf(https_url, sizeof https_url, "%s", q->url);
    snprintf(https_agent, sizeof https_agent, "%s", q->agent ? q->agent : "");
    now += 700;                                             /* a secure request takes its time */
    a->status = https_status;
    a->len = 2; memcpy(a->buf, "{}", 2);
    return https_status ? AEFW_OK : AEFW_E_IO;                /* 500: the request was made, the answer is no */
}
#ifdef AEFW_KEEP
/* the kept connection and its server: made at a question outside a game, found closed on order */
static int kconn, kconnects, kdrops, k_dead, wakes, with_task;
static int f_keep_ask(void *c, const aefw_req_t *q, aefw_resp_t *a, int connect, int *alive)
{
    (void)c;
    if (!kconn) {
        if (!connect) return AEFW_E_CLOSED;
        kconnects++; kconn = 1; now += 600;                 /* the making */
    } else if (k_dead) {
        https_calls++;
        return AEFW_E_CLOSED;
    }
    https_calls++;
    snprintf(https_url, sizeof https_url, "%s", q->url);
    snprintf(https_agent, sizeof https_agent, "%s", q->agent ? q->agent : "");
    now += 100;
    a->status = https_status;
    a->len = 2; memcpy(a->buf, "{}", 2);
    if (!https_status) return AEFW_E_IO;
    *alive = 1;
    return AEFW_OK;
}
static void f_keep_drop(void *c) { (void)c; if (kconn) kdrops++; kconn = 0; }
static void h_wake(void *c) { (void)c; wakes++; }
#endif
static uint8_t nm_d[64]; static int nm_n, name_sets, nm_refuse;
static int f_nv_get(void *c, const char *k, void *o, size_t cap)
{
    (void)c;
    if (!strcmp(k, "name")) { if (!nm_n || (size_t)nm_n > cap) return -1; memcpy(o, nm_d, (size_t)nm_n); return nm_n; }
    if (!nv_n || (size_t)nv_n > cap) return -1;
    memcpy(o, nv_d, (size_t)nv_n); return nv_n;
}
static int f_nv_set(void *c, const char *k, const void *d, size_t n)
{
    (void)c;
    if (!strcmp(k, "name")) { if (nm_refuse || n > sizeof nm_d) return -1; memcpy(nm_d, d, n); nm_n = (int)n; name_sets++; return 0; }
    if (n > sizeof nv_d) return -1;
    memcpy(nv_d, d, n); nv_n = (int)n; nv_sets++; return 0;
}
static void f_heap(void *c, aefw_heap_t *h) { (void)c; memset(h, 0, sizeof *h); }

/* ---- aw_help's port: memory that is counted, and refused on order */
static size_t take_n[8];
static int takes, gives, live, refuse_at, net_on, net_calls, pows;
static size_t live_bytes, most_bytes;
static void *h_take(void *c, size_t n)
{
    size_t *p;
    (void)c;
    if (takes < 8) take_n[takes] = n;
    if (refuse_at && takes + 1 == refuse_at) { takes++; return NULL; }
    p = (size_t *)calloc(1, n + 16);
    if (!p) return NULL;
    p[0] = n; takes++; live++; live_bytes += n; if (live_bytes > most_bytes) most_bytes = live_bytes;
    return p + 2;
}
static void h_give(void *c, void *q) { size_t *p = (size_t *)q - 2; (void)c; gives++; live--; live_bytes -= p[0]; free(p); }
static int h_net(void *c, int on) { (void)c; net_calls++; net_on = on; return 1; }
static void h_ip(void *c, uint8_t ip[4]) { (void)c; ip[0] = 192; ip[1] = 168; ip[2] = 1; ip[3] = 50; }
static int pow_good, with_room, room_asked;
static int table_titles;
static size_t room_now, room_place;     /* room_place: what the largest piece loses while the place for a save is held */
static size_t h_room(void *c) { (void)c; room_asked++; return room_now - (H.save ? room_place : 0); }
/* the chip's unit: it cannot (as before), or it makes the power (here by the library's own routine) */
static int h_pow(void *c, const uint8_t *b, const uint8_t *e, uint8_t *o)
{
    p2_pow_t w;
    (void)c; pows++;
    if (!pow_good) return -1;
    p2_pow_begin(&w, b, e);
    while (!p2_pow_step(&w, 256)) { }
    p2_pow_result(&w, o);
    return 0;
}
static char logged[2048];
static aefw_t *layer_now; static int by_layer;
static aefw_t *h_layer(void *c) { (void)c; return layer_now; }
static void h_log(void *c, const char *l) { (void)c; if (strlen(logged) + strlen(l) + 2 < sizeof logged) { strcat(logged, l); strcat(logged, "\n"); } }

/* ---- the classic call's port: no internet at all (no classic call is made here to its end) */
static uint32_t p_now(void *x) { (void)x; return now; }
static int p_zero(void *x) { (void)x; return 0; }
static int p_stun(void *x, uint8_t ip[4]) { (void)x; (void)ip; return 0; }
static uint32_t p_rnd(void *x) { (void)x; return (uint32_t)rand(); }
static void p_open(void *x, uint16_t p) { (void)x; (void)p; }
static void p_close(void *x) { (void)x; }
static void p_send(void *x, const uint8_t ip[4], uint16_t p, const uint8_t *d, int n) { (void)x; (void)ip; (void)p; (void)d; (void)n; }
static int p_recv(void *x, uint8_t *b, int cap) { (void)x; (void)b; (void)cap; return 0; }
static int p_ask(void *x, const char *q, char *b, int cap) { (void)x; (void)q; (void)b; (void)cap; return 0; }
static int p_tcp(void *x, const uint8_t ip[4]) { (void)x; (void)ip; return 0; }
static aw_call_t CALL; static int call_live, both;
static aw_call_t *c_make(void *x) { (void)x; if (H.core) both++; call_live = 1; return &CALL; }
static void c_free(void *x, aw_call_t *c) { (void)x; (void)c; call_live = 0; }
static const aw_call_port_t CPORT = { NULL, p_now, p_now, p_zero, p_stun, p_rnd, p_open, p_close, p_send, p_recv, p_ask, p_tcp };
static struct p2_core *t_make(void *x) { if (call_live) both++; return aw_help_make(x); }
static void leave(struct p2_core *c, uint64_t us) { p2_core_leave(c, us); }
static int quiet(const struct p2_core *c) { return p2_core_quiet(c); }

static char seen[8192];
static int force_live;  /* the console that is not here: 1 it left the lobby, 2 it is in it, 3 in a room too (its presence is the core's to judge) */
static int force_game, force_count, force_room; /* force_count: a room's start is so many ms away, at every turn; force_room: in a room, 1 + its phase */
static void turn(void)
{
    uint8_t o[64];
    unsigned n;

    now++;
    aw_shell_step(&SH, now, (uint64_t)now * 1000u);
    if (force_game && H.core) H.core->relay_mode = 1;   /* no peer here to play with: the core's flag is held up */
    if (force_live && H.core) {
        H.core->away.online = 1; H.core->away.present = H.core->away.in_lobby = H.core->links->in_lobby = force_live > 1;
        H.core->away.last_touch = H.core->away.absent_since = (uint64_t)now * 1000u; H.core->rooms.has_mine = force_live == 3;
    }
    if ((force_count || force_room) && H.core) {
        static p2_rooms_t was;

        was = H.core->rooms;
        H.core->rooms.has_mine = 1; H.core->rooms.room.has_count = force_count != 0; H.core->rooms.room.phase = (uint8_t)(force_room ? force_room - 1 : 0); H.core->rooms.room.count_end = (uint64_t)(now + (uint32_t)force_count) * 1000u;
        aw_help_step(&H, (uint64_t)now * 1000u);
        if (H.core) H.core->rooms = was;
    } else {
        aw_help_step(&H, (uint64_t)now * 1000u);
    }
    if (force_game && H.core) H.core->relay_mode = 0;
    OK(!(H.core && call_live));
    aw_modem_tick(&M, now);
    n = aw_modem_take(&M, o, sizeof o);
    if (strlen(seen) + n < sizeof seen) { memcpy(seen + strlen(seen) + 0, o, n); }
}
static void wait_ms(int ms) { while (ms-- > 0) turn(); }
static void word_now(const uint8_t *d, size_t n) { static uint8_t f[400]; if (n > 16 && n < 300 && (d[4] == 12 || d[4] == 13 || d[4] == 25)) { memcpy(f + 42, d, n); aw_help_left(&H, f, n + 42); } }
static void type(const char *l) { for (; *l; l++) aw_modem_rx(&M, now, (uint8_t)*l); wait_ms(4); }
static void begin(int keep, const char *mm_url, size_t ls_bytes)
{
    aw_shell_port_t sp;
    aw_help_port_t hp;
    aw_help_cfg_t cfg;

    memset(&hp, 0, sizeof hp);
    hp.take = h_take; hp.give = h_give; hp.net = h_net; hp.own_ip = h_ip; hp.pow_hw = h_pow; hp.log = h_log;
    hp.layer = by_layer ? h_layer : NULL;
    hp.room = with_room ? h_room : NULL;
#ifdef AEFW_KEEP
    hp.wake = with_task ? h_wake : NULL;
#endif
    memset(&cfg, 0, sizeof cfg);
    cfg.mm_url = mm_url; cfg.udp_port = AEFW_UDP_PORT; cfg.work_bits = 2; cfg.ls_bytes = ls_bytes; cfg.ls_min = 12800;
    cfg.lan_ip[0] = cfg.lan_ip[1] = cfg.lan_ip[2] = cfg.lan_ip[3] = 255;
    cfg.titles = (uint16_t)table_titles;
    strcpy(cfg.name, "TESTER");
    cfg.stun_ip[0] = 198; cfg.stun_ip[1] = 51; cfg.stun_ip[2] = 100; cfg.stun_ip[3] = 7; cfg.stun_port = 3478;
    now += 100000;
    aw_modem_init(&M);
    memset(&sp, 0, sizeof sp);
    sp.ctx = &H; sp.helper_make = t_make; sp.core_leave = leave; sp.core_quiet = quiet; sp.tls_active = aw_help_tls_active;
    sp.helper_free = aw_help_free; sp.console = aw_help_console; sp.console_bytes = aw_help_console_bytes;
    sp.call_make = c_make; sp.call_free = c_free; sp.game = aw_help_game; sp.call_port = &CPORT;
    aw_shell_init(&SH, &M, &sp, keep);
    aw_help_init(&H, by_layer ? NULL : FW, &SH, &hp, &cfg);
    memset(seen, 0, sizeof seen); logged[0] = 0;
    sent = sent_bytes = https_calls = in_n = stun_asked = 0; https_status = 200;
    takes = gives = refuse_at = net_calls = pows = 0;
}
static void dgram_in(uint32_t ip, uint16_t port, const char *d)
{
    inq[in_n].ip = ip; inq[in_n].port = port; inq[in_n].n = (int)strlen(d); memcpy(inq[in_n].d, d, strlen(d)); in_n++;
}
/* the disc's HELLO frame, as a console sends it; said again it keeps the console present */
static uint32_t hello_game, hello_disc, hello_build;
static void hello(void)
{
    ael_hello_t hl;
    uint8_t body[64], fr[160];
    size_t n, k;

    memset(&hl, 0, sizeof hl);
    hl.ver = AEL_HELPER_VERSION; hl.title_len = 4; memcpy(hl.title, "TEST", 4);
    hl.game = hello_game; hl.disc = hello_disc; hl.build = hello_build; hl.has_disc = hello_disc != 0;
    n = ael_hello_build(&hl, body, sizeof body);
    k = ael_enc_frame(AEL_T_HELLO, 0, body, n, fr, sizeof fr);
    for (size_t i = 0; i < k; i++) aw_modem_rx(&M, now, fr[i]);
}
static void present_s(int s) { while (s-- > 0) { hello(); wait_ms(1000); } }
static void hang_up(void)
{
    type("+++"); wait_ms(1200); type("ATH\r");
    for (int s = 0; s < 40 && H.core; s++) wait_ms(500);
}

int main(void)
{
    static const uint8_t peer[4] = { 192, 168, 1, 77 };
    aefw_port_t fp;
    uint8_t hid1[P2_HID];
    int n;

    memset(&fp, 0, sizeof fp);
    fp.udp_send = f_send; fp.udp_recv = f_recv; fp.now_us = f_now; fp.random = f_random; fp.https = f_https;
    fp.nv_get = f_nv_get; fp.nv_set = f_nv_set; fp.heap = f_heap;
#ifdef AEFW_KEEP
    fp.keep_ask = f_keep_ask; fp.keep_drop = f_keep_drop;
#endif
    FW = aefw_new(&fp);
    OK(FW != NULL);

    /* 0. as on the adapter: the platform layer is made after the modem side and is asked for when needed.
     * Before it is there: a classic game's flag and the shell's question about a secure request do no harm,
     * the helper's number gets NO CARRIER. Once it is there: the classic game's flag reaches the layer (no
     * secure request while it is up), and the number is answered. */
    by_layer = 1; layer_now = NULL;
    begin(0, NULL, 0);
    aw_help_game(&H, 1); aw_help_game(&H, 0);
    OK(aw_help_tls_active(&H) == 0);
    type("ATE0\r");
    type("ATS91=15S92=15DT7926\r");
    wait_ms(200);
    OK(!H.core && H.no_net == 1 && live == 0 && strstr(seen, "NO CARRIER") != NULL);
    layer_now = FW;
    { aefw_req_t q; aefw_resp_t a; uint8_t b[8];
      memset(&q, 0, sizeof q); memset(&a, 0, sizeof a); q.method = "GET"; q.url = "https://x.invalid/"; a.buf = b; a.cap = sizeof b;
      aw_help_game(&H, 1);
      OK(aefw_https(FW, &q, &a) == AEFW_E_GAME);
      aw_help_game(&H, 0);
      OK(aefw_https(FW, &q, &a) == AEFW_OK); }
    memset(seen, 0, sizeof seen);
    type("ATS91=15S92=15DT7926\r");
    wait_ms(200);
    OK(H.core && strstr(seen, "CONNECT") != NULL);
    hang_up();
    OK(!H.core && live == 0);
    by_layer = 0; nv_n = 0; nv_sets = 0;

    /* 1. the helper's number: a real core is made of four pieces, the socket opened, the new id stored once */
    begin(0, "https://mm.invalid/m.php", 0);
    wait_ms(50);
    OK(!H.core && takes == 0 && net_calls == 0);
    type("ATE0\r");
    type("ATS91=15S92=15DT7926\r");
    wait_ms(50);
    OK(H.core && H.made == 1 && takes == 5 && live == 5 && net_on == 1 && nv_sets == 1);
    OK(live_bytes == aw_help_bytes(&H));
    OK(strstr(seen, "CONNECT") != NULL && SH.door_up && H.call_up);
    memcpy(hid1, H.core->links->hid, P2_HID);
    OK(take_n[0] == sizeof(p2_links_t) && take_n[1] == sizeof(p2_core_t));      /* the order that leaves the largest piece (budget/order.py) */
    { uint8_t v = 1; OK(aefw_nv_save(FW, "x", &v, 1) == AEFW_E_BUSY); }       /* the layer knows a call is up: no flash write */
    OK((hid1[0] & 0xF0) == 0xF0);
    /* a datagram reaches the core, with its sender */
    n = (int)H.core->stats.dgrams;
    dgram_in(0xC0A8014Du, 20011, "not a helper's datagram");
    wait_ms(3);
    OK((int)H.core->stats.dgrams == n + 1);
    /* the core's own datagrams leave through the platform layer, to the address the core names */
    OK(p2_core_candidate(H.core, (uint64_t)now * 1000u, peer, 20011) == 0);
    wait_ms(3000);
    OK(sent >= 1 && sent_ip == 0xC0A8014Du && sent_port == 20011);
    /* the disc says HELLO: the core answers, joins the lobby, asks the STUN server
     * who we are and then has a matchmaker question: one secure request with the URL, the question and the helper's user agent; the answer goes back */
    { uint32_t t0;
      hello();
      wait_ms(20);
      OK(H.core->stats.frames == 1 && H.core->stats.replies >= 1 && H.con_lost == 0);      /* the WELCOME went to the door */
      for (int k = 0; k < 30 && !https_calls; k++) present_s(1);
      t0 = now - 1000;
      OK(strstr(logged, "joining the lobby") != NULL && stun_asked >= 1 && H.core->stats.stun_rx >= 1);
      OK(https_calls == 1 && H.mm_asked == 1 && H.mm_failed == 0);
      OK(!strncmp(https_url, "https://mm.invalid/m.php?", 25) && strlen(https_url) > 30 && !strcmp(https_agent, P2_MM_UA));
      OK(now - t0 >= 700 && H.now_us >= (uint64_t)(t0 + 700) * 1000u && H.now_us <= (uint64_t)now * 1000u); }       /* the core is told the time after the wait */
    /* the named helper answers with its first HELLO from its address: the core takes it as that candidate's
     * (the sender's four bytes and port reach it in the right order; from any other address it is refused) and
     * starts the group power for it */
    { static const uint8_t other[P2_HID] = { 0xF1, 2, 3, 4, 5, 6, 7, 8 }, nn[P2_NONCE_LEN] = { 9, 8, 7, 6, 5, 4, 3, 2 }, ee[P2_NONCE_LEN];
      uint8_t pub[P2_DH_LEN];
      uint32_t refused, powers = (uint32_t)pows;
      (void)p2_core_candidate(H.core, (uint64_t)now * 1000u, peer, 20011);
      wait_ms(50);
      refused = H.core->links->stats.refused;
      memset(pub, 0, sizeof pub); pub[P2_DH_LEN - 1] = 4;
      inq[in_n].n = p2_hello_build(other, P2_HELPER_VERSION, P2_HELLO_FIRST, 0, 0, nn, ee, pub, NULL, inq[in_n].d, sizeof inq[in_n].d);
      OK(inq[in_n].n == P2_HELLO_FIRST_LEN);
      inq[in_n].ip = 0xC0A8014Du; inq[in_n].port = 20011; in_n++;
      present_s(2);
      OK(H.core->links->stats.refused == refused && (uint32_t)pows > powers); }
#ifdef AEFW_KEEP
    /* with the kept connection: the question before the game left one standing; in the game the questions go
     * out on it and nothing is made. The server closes it: one question fails on it, the later ones are not put
     * (as without the option), the game goes on. After the game the next question makes a new one. */
    { int before = https_calls, conns = kconnects; uint32_t asked, failed = H.mm_failed; aefw_keep_t ks;
      aefw_keep_get(FW, &ks);
      OK(ks.alive == 1 && kconn == 1 && ks.made >= 1);
      force_game = 1;
      for (int s = 0; s < 300 && !H.mm_kept_game; s++) present_s(1);
      aefw_keep_get(FW, &ks);
      OK(H.mm_kept_game >= 1 && https_calls > before && kconnects == conns && H.mm_in_game == 0 && H.mm_failed == failed && H.game == 1);
      OK(ks.in_game == H.mm_kept_game && ks.lost_game == 0 && ks.alive == 1 && ks.remade == 0);
      k_dead = 1; before = https_calls; asked = H.mm_asked;
      for (int s = 0; s < 900 && !H.mm_in_game; s++) present_s(1);
      aefw_keep_get(FW, &ks);
      OK(ks.lost_game == 1 && ks.alive == 0 && kconn == 0 && kconnects == conns && H.game == 1);
      OK(H.mm_in_game >= 1 && ks.not_remade == H.mm_in_game && https_calls == before + 1 && H.mm_asked >= asked + 2);
      OK(H.mm_failed == failed + 1 + H.mm_in_game);
      k_dead = 0;
      force_game = 0;
      wait_ms(5);
      OK(H.game == 0);
      for (int s = 0; s < 300 && kconnects == conns; s++) present_s(1);
      aefw_keep_get(FW, &ks);
      OK(kconnects > conns && ks.alive == 1 && kconn == 1 && ks.remade == 0);    /* the core asks again quickly after the failures */
      before = https_calls;
#else
    /* in a game nothing secure is asked: the question is taken and comes back failed */
    { int before = https_calls; uint32_t asked = H.mm_asked;
      force_game = 1;
      for (int s = 0; s < 300 && H.mm_asked == asked; s++) present_s(1);
      OK(H.mm_asked > asked && H.mm_in_game == H.mm_asked - asked && https_calls == before && H.game == 1 && H.mm_failed == H.mm_in_game);
      force_game = 0;
      wait_ms(5);
      OK(H.game == 0);
#endif
      /* and a request that fails is told as failed */
      https_status = 0; asked = H.mm_asked; n = (int)H.mm_failed; (void)before;
      for (int s = 0; s < 300 && H.mm_asked == asked; s++) present_s(1);
      OK(H.mm_asked > asked && https_calls > before && (int)H.mm_failed > n);
      https_status = 500; asked = H.mm_asked; n = (int)H.mm_failed;
      for (int s = 0; s < 300 && H.mm_asked == asked; s++) present_s(1);
      OK(H.mm_asked > asked && (int)H.mm_failed > n);                /* a status other than 200 is a failure too */
      https_status = 200; }
    /* a datagram the socket refuses is counted by its kind, and the time between two room lists that did leave is seen: only while a game runs */
    { static uint8_t d[200] = "SBL2"; static const uint8_t ip[4] = { 192, 168, 1, 77 }; uint32_t all = H.tx_fail;
      void (*out)(void *, const uint8_t *, uint16_t, const uint8_t *, size_t) = H.core->port.udp_send; void *cx = H.core->port.ctx;
static uint32_t cn = 0x01020300u;
#define OUT(k) do { cn++; d[4] = (k); d[13] = (uint8_t)(cn >> 24); d[14] = (uint8_t)(cn >> 16); d[15] = (uint8_t)(cn >> 8); d[16] = (uint8_t)cn; out(cx, ip, 20011, d, sizeof d); } while (0)
      force_game = 1; wait_ms(5); OK(H.game == 1 && H.list_gap_ms == 0);
      memset(H.tx_fail_by, 0, sizeof H.tx_fail_by); all = H.tx_fail;
      OUT(15); wait_ms(2000); OUT(15); OK(H.list_gap_ms >= 1990 && H.list_gap_ms <= 2100);
      no_send = 15;
      for (int s = 0; s < 5; s++) { OUT(15); OUT(2); OUT(25); wait_ms(2000); }
      OK(H.tx_fail == all + 5 && H.tx_fail_by[0] == 5 && !H.tx_fail_by[1] && !H.tx_fail_by[2] && !H.tx_fail_by[3] && H.tx_errno == 12);
      no_send = -1; OUT(15); OK(H.list_gap_ms >= 9990 && H.list_gap_ms <= 10200);
      no_send = 25; OUT(25); no_send = 12; OUT(12); no_send = 2; OUT(2); no_send = 21; OUT(21); no_send = -1;
      OK(H.tx_fail_by[1] == 2 && H.tx_fail_by[2] == 1 && H.tx_fail_by[3] == 1 && H.tx_fail == all + 9);
      /* the pads that wait in the driver: known only once it says that one has left (its frame, headers before our mark) */
      { int (*un)(void *) = H.core->port.udp_unsent; static uint8_t f[300]; uint32_t lost, c, q[400]; unsigned qi = 0, qo = 0, top = 0;
#define LEFT(k, at, c_) do { uint32_t v_ = (c_); memset(f, 0, sizeof f); memcpy(f + (at), "SBL2", 4); f[(at) + 4] = (k); \
        f[(at) + 13] = (uint8_t)(v_ >> 24); f[(at) + 14] = (uint8_t)(v_ >> 16); f[(at) + 15] = (uint8_t)(v_ >> 8); f[(at) + 16] = (uint8_t)v_; aw_help_left(&H, f, 200); } while (0)
        OUT(25); OUT(25); OUT(25); c = cn; wait_ms(3); OK(un(cx) == 0);         /* it never said a word: nothing is held up */
        LEFT(25, 42, c); OK(un(cx) == 0); OUT(25); OUT(13); OUT(12); c = cn; OK(un(cx) == 3);
        LEFT(25, 42, c - 2); OK(un(cx) == 2); LEFT(15, 42, c - 1); OK(un(cx) == 2);
        LEFT(13, 70, c - 1); OK(un(cx) == 1); LEFT(12, 62, c); OK(un(cx) == 0); LEFT(25, 42, c); OK(un(cx) == 0);
        OUT(25); c = cn; OUT(2); OUT(15); OK(un(cx) == 1);
        no_send = 25; OUT(25); no_send = -1; OK(un(cx) == 1);                   /* a refused one does not wait */
        OK(H.pads_none == 7 && H.pads_odd == 1 && H.pads_all == 6);             /* five sent further up and the first two here; the word given twice; six words */
        LEFT(25, 42, 77); OK(un(cx) == 1 && H.pads_odd == 2 && H.pads_none == 7);       /* one that is not ours */
        OUT(25); OUT(25); OK(un(cx) == 3); LEFT(25, 42, cn - 1); OK(un(cx) == 1 && H.pads_none == 8);      /* no word of the first: the next one's says it for both */
        LEFT(25, 42, cn); OK(un(cx) == 0);
        OUT(25); OUT(25); c = cn; wait_ms(60); OK(un(cx) == 2); wait_ms(60); lost = H.pads_lost;
        OK(un(cx) == 0 && H.pads_lost == lost + 1);                             /* no word for so long: one more round ... */
        OUT(25); OUT(25); OK(un(cx) == 2);
        LEFT(25, 42, c - 1); LEFT(25, 42, c); OK(un(cx) == 2);                  /* ... and the two of before are not forgotten: four waited */
        LEFT(25, 42, c + 1); OK(un(cx) == 1); LEFT(25, 42, c + 2); OK(un(cx) == 0);
        /* a radio that sends one in 30 ms and falls silent for 150 ms now and then; we make one every 16 ms when it is let: the wait does not creep up */
        for (uint32_t ms = 1, was = now, calm = 0; ms < 20000; ms++) {
            wait_ms(1);
            calm = now - was > 1 ? 0 : calm + 1; was = now;     /* a question of the lobby's takes 100 ms here: a silence too */
            if (ms % 16 == 0 && un(cx) < 2 && qi < 400 + qo) { OUT(25); q[qi++ % 400] = cn; }
            if (ms % 30 == 0 && ms % 3000 > 150 && qo != qi) { LEFT(25, 42, q[qo % 400]); qo++; }
            if (ms % 3000 > 400 && calm > 250 && qi - qo > top) top = qi - qo;
        }
        printf("test_help: the most that waited, well after each silence: %u\n", top);
        OK(top == 2 && qi > 500);
        while (qo != qi) { LEFT(25, 42, q[qo % 400]); qo++; }
        OK(un(cx) == 0);
        for (int s = 0; s < 25; s++) { OUT(25); wait_ms(120); (void)un(cx); }
        OUT(25); OUT(25); OK(un(cx) == 0 && !H.pads_known);                     /* it says none any more */
        LEFT(25, 42, cn - 1); OK(un(cx) == 1); LEFT(25, 42, cn); OK(un(cx) == 0);      /* and again: the count is right at once */
        memset(f, 0, sizeof f); aw_help_left(&H, f, 3); aw_help_left(&H, f, 0); }
      /* the game's figures for telling the radio from us: how long the driver's word stayed away, how strong the signal was; a new game starts at 0 */
      { int (*un)(void *) = H.core->port.udp_unsent; static uint8_t f[300]; int g0 = H.game;
        force_game = 0; wait_ms(5); aw_help_rssi(&H, -40); OK(H.rssi_n != 1 || H.rssi_low != -40);
        force_game = 1; wait_ms(5); OK(H.game == 1 && H.word_over[0] == 0 && H.word_over[1] == 0 && H.word_most == 0 && H.rssi_n == 0);
        aw_help_rssi(&H, -50); aw_help_rssi(&H, 0); aw_help_rssi(&H, -70); aw_help_rssi(&H, -60);
        OK(H.rssi_n == 3 && H.rssi_low == -70 && H.rssi_sum == -180);
        wait_ms(500); OUT(25); LEFT(25, 42, cn); (void)un(cx); OK(H.word_most < 40 && H.word_over[0] == 0);     /* nothing waited: no wait */
        OUT(25); wait_ms(50); LEFT(25, 42, cn); (void)un(cx); OK(H.word_over[0] == 1 && H.word_over[1] == 0 && H.word_most >= 50 && H.word_most < 90);
        OUT(25); for (int i = 0; i < 250; i++) { wait_ms(1); (void)un(cx); } LEFT(25, 42, cn); (void)un(cx);     /* over a given-up round: still one wait */
        OK(H.word_over[0] == 2 && H.word_over[1] == 1 && H.word_most >= 250);
        /* a wait for the driver, not for our next question: its word at once, we ask 5 s later; and its word while we still hand over */
        H.word_over[0] = H.word_over[1] = H.word_most = 0; OUT(25); LEFT(25, 42, cn); wait_ms(5000); (void)un(cx); OK(H.word_most < 40 && H.word_over[0] == 0);
        word_at_once = 1; for (int i = 0; i < 5; i++) { wait_ms(100); OUT(25); (void)un(cx); } word_at_once = 0; OK(H.word_most < 40 && H.word_over[0] == 0 && un(cx) == 0);
        printf("test_help: the driver's word: over 40 ms %lu, longest %lu ms\n", (unsigned long)H.word_over[0], (unsigned long)H.word_most);
        force_game = g0; wait_ms(5); }
      force_game = 0; wait_ms(5); OK(H.game == 0);
      n = (int)H.list_gap_ms; wait_ms(20000); OUT(15); OK(H.list_gap_ms == (uint32_t)n); }
    /* the page's "who is playing": nothing without a port, else what live_report says, on a change or every 60 s */
    { static p2_rooms_t was; static p2_room_t lroom; p2_away_t away0 = H.core->away; p2_room_t *r = &H.core->rooms.room; char t[AW_LIVE_MAX]; int k = 0; uint32_t n0;
      static const char KEY[] = "0123456789abcdef0123456789abcdef";
      uint8_t in = H.core->links->in_lobby, nl = H.core->lobby.name_len, nm[12];
#define SAYS(x) do { size_t l_ = aw_live_text(H.core, KEY, t, sizeof t); OK(l_ == strlen(x) && !memcmp(t, x, l_)); if (l_) printf("LIVE %.*s\n", (int)l_, t); } while (0)
      wait_ms(40000); OK(H.live.sent == 0);
      was = H.core->rooms; memcpy(nm, H.core->lobby.name, 12);
      H.core->links->in_lobby = 0; SAYS("");
      H.core->links->in_lobby = 1; H.core->rooms.has_mine = 0;
      memcpy(H.core->lobby.name, "FOX", 3); H.core->lobby.name_len = 3;
      SAYS("{\"v\":1,\"state\":\"lobby\",\"name\":\"FOX\",\"key\":\"0123456789abcdef0123456789abcdef\"}");
      #define NAMELESS "{\"v\":1,\"state\":\"lobby\",\"key\":\"0123456789abcdef0123456789abcdef\"}"
      H.core->lobby.name[1] = '"'; SAYS(NAMELESS); H.core->lobby.name[1] = 'O'; H.core->lobby.name[2] = ' '; SAYS(NAMELESS); H.core->lobby.name[2] = 'X';
      memset(r, 0, sizeof *r); H.core->rooms.has_mine = 1; r->rid = 0xBEEF; r->n_seats = 10; r->phase = P2_PH_IDLE;
      memset(r->seats[0].hid, 7, 8); memcpy(r->host, r->seats[0].hid, 8);
      SAYS("{\"v\":1,\"state\":\"room\",\"name\":\"FOX\",\"room\":\"0000beef\",\"seats\":10,\"taken\":1,\"host\":false,\"private\":false,\"key\":\"0123456789abcdef0123456789abcdef\"}");
      r->phase = P2_PH_PLAYING; memcpy(r->title, "WARCRAFT II", 11); r->title_len = 11; r->game = 0xAA8B266E; r->is_private = 1;
      memcpy(r->seats[1].hid, H.core->links->hid, 8); memset(r->seats[5].hid, 9, 8);        /* past the game's two seats: the wait line */
      SAYS("{\"v\":1,\"state\":\"playing\",\"name\":\"FOX\",\"room\":\"0000beef\",\"seats\":2,\"taken\":2,\"host\":false,\"private\":true,\"title\":\"WARCRAFT II\",\"key\":\"0123456789abcdef0123456789abcdef\"}");
      memcpy(r->host, H.core->links->hid, 8); memset(r->seats[1].hid, 0, 8); memcpy(r->title, "SECRET GAME", 11); r->game = 0x01020304;
      SAYS("{\"v\":1,\"state\":\"watching\",\"name\":\"FOX\",\"room\":\"0000beef\",\"seats\":2,\"taken\":1,\"host\":true,\"private\":true,\"title\":\"Unlisted game\",\"key\":\"0123456789abcdef0123456789abcdef\"}");
      {   aw_live_t l; uint32_t at = 100000; memset(&l, 0, sizeof l); memcpy(l.key, KEY, 33);         /* when */
          for (uint32_t ms = 0; ms < 60000; ms++) k += aw_live_due(&l, H.core, at + ms, t, sizeof t) != 0;
          OK(k == 1); at += 60000; k = 0;
          for (uint32_t ms = 0; ms < 60000; ms++) k += aw_live_due(&l, H.core, at + ms, t, sizeof t) != 0;
          OK(k == 1); r->phase = P2_PH_IDLE; k = 0;
          for (uint32_t ms = 60000; ms < 61100; ms++) k += aw_live_due(&l, H.core, at + ms, t, sizeof t) != 0;
          OK(k == 1); r->phase = P2_PH_PLAYING; k = 0;
          for (uint32_t ms = 61100; ms < 64900; ms++) k += aw_live_due(&l, H.core, at + ms, t, sizeof t) != 0;
          OK(k == 0);                                                                                /* changed again too soon */
          for (uint32_t ms = 64900; ms < 67200; ms++) k += aw_live_due(&l, H.core, at + ms, t, sizeof t) != 0;
          OK(k == 1); }
      lroom = *r; H.core->rooms = was; *r = lroom; force_live = 3;
      H.core->lobby.name_len = nl; memcpy(H.core->lobby.name, nm, 12);      /* before a turn: a changed name is the menu's SET_NAME */
      H.cfg.live_port = 8792; H.cfg.live_ip[0] = 203; H.cfg.live_ip[3] = 5; n0 = H.live.sent;
      for (int s = 0; s < 1100 && H.live.sent == n0; s++) wait_ms(1);
      OK(H.live.sent == n0 + 1 && sent_ip == 0xCB000005u && sent_port == 8792 && strlen(H.live.key) == 32);
      /* the frame, the token and the two answers. Every report below is a change; 5.1 s keep them apart */
#define SEES(txt, tok, st) do { OK(strncmp(txt, "AB1 " tok " {\"v\":1,\"state\":\"" st "\",", 21 + 18 + strlen(st)) == 0); } while (0)
#define PHASE(p_) do { r->phase = (p_); board_n = 0; for (int i_ = 0; i_ < 7000 && !board_n; i_++) wait_ms(1); wait_ms(200); } while (0)
      if (!getenv("AW_BOARD")) {
        uint32_t dg;
        OK(board_n == 1); SEES(board[0], "0000000000000000", "watching");
        board_says = 0; PHASE(P2_PH_IDLE); OK(board_n == 1); SEES(board[0], "0000000000000000", "room");         /* no answer: nothing is tried again */
        board_says = 1; PHASE(P2_PH_PLAYING); OK(board_n == 2 && H.live.taken == 1);                              /* not taken: the same again, with its token, at once */
        SEES(board[0], "0000000000000000", "watching"); SEES(board[1], "00112233445566aa", "watching");
        OK(strcmp(board[0] + 21, board[1] + 21) == 0);
        PHASE(P2_PH_IDLE); OK(board_n == 1 && H.live.taken == 2); SEES(board[0], "00112233445566aa", "room");     /* the token is kept */
        board_says = 2; PHASE(P2_PH_PLAYING); OK(board_n == 2 && H.live.taken == 2);                              /* refused twice: once more is all */
        board_n = 0; wait_ms(58000); OK(board_n == 0); wait_ms(3000); OK(board_n == 2);                           /* the next is a minute after */
        wait_ms(5500); dg = H.core->stats.dgrams;
        strcpy(H.live.token, "ffffffffffffffff");                                                                 /* no words of the server's: */
        board_says = 0; r->phase = P2_PH_IDLE; dgram_in(BOARD_IP, 8792, "AB1 T 0011223344556"); dgram_in(BOARD_IP, 8792, "AB1 T 00112233445566AA"); wait_ms(20);
        dgram_in(BOARD_IP, 8792, "AB1 K "); dgram_in(BOARD_IP, 8792, "AB1 T 00112233445566aab"); dgram_in(BOARD_IP + 1, 8792, "AB1 T 00112233445566aa");
        dgram_in(BOARD_IP, 8793, "AB1 T 00112233445566aa"); wait_ms(20);
        OK(!strcmp(H.live.token, "ffffffffffffffff") && H.live.taken == 2);
        dgram_in(BOARD_IP, 8792, "AB1 T 0123456789abcdef"); wait_ms(20); OK(!strcmp(H.live.token, "0123456789abcdef"));   /* a new token is always taken */
        OK(H.core->stats.dgrams == dg + 2);                                                                       /* the core gets none of it, but what others send */
        /* a pad waits in the driver: the report stands back, and goes when it has left */
        wait_ms(6100);
        H.pads_known = 1; H.pads_left = H.pads_out; (void)H.core->port.udp_unsent(H.core->port.ctx);
        board_says = 1; r->phase = P2_PH_PLAYING; H.pads_out++; H.pads_ms = now; H.live.look = now - 2000; board_n = 0; wait_ms(60); OK(board_n == 0);   /* as core_udp takes one */
        /* the lobby is left: "gone" once, then nothing */
        H.pads_left = H.pads_out; wait_ms(1100); OK(board_n == 2); SEES(board[0], "0123456789abcdef", "watching"); SEES(board[1], "00112233445566aa", "watching"); wait_ms(5000); board_n = 0; force_live = 1; wait_ms(6100);
        OK(board_n == 1); SEES(board[0], "00112233445566aa", "gone"); OK(!strstr(board[0], "name"));
        board_n = 0; wait_ms(130000); OK(board_n == 0);
        force_live = 2; wait_ms(1100); OK(board_n == 1);
        /* the longest there is fits */
        H.core->rooms.has_mine = 1;
        memcpy(H.core->lobby.name, "ABCDEFGHIJKL", 12); H.core->lobby.name_len = 12;
        memcpy(r->title, "WARCRAFT II", 11); r->title_len = 11; k = (int)aw_live_text(H.core, KEY, t, sizeof t); OK(k > 0 && strstr(t, "watching")); k += 24 - 11 + 1;      /* the longest title; ten in a seat */
        printf("test_help: the longest report: %d bytes, with its head %d of %u\n", k, k + 21, AW_LIVE_MAX); OK(k + 21 < (int)AW_LIVE_MAX);
        memcpy(H.core->lobby.name, nm, 12); H.core->lobby.name_len = nl; r->title_len = 0;
        board_n = 0; }
      else {          /* the real server: each state stands until it has said "taken", then its reader has a moment */
        struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons((uint16_t)atoi(getenv("AW_BOARD"))), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
        static const char *const st[] = { "lobby", "room", "playing", "gone", "lobby" };
        board_sock = socket(AF_INET, SOCK_DGRAM, 0); OK(board_sock >= 0 && connect(board_sock, (struct sockaddr *)&to, sizeof to) == 0);
        H.live.token[0] = 0; memcpy(H.core->lobby.name, "FOX", 3); H.core->lobby.name_len = 3; memcpy(H.name_cur, "FOX", 4);
        r->is_private = 0; memcpy(r->title, "WARCRAFT II", 11); r->title_len = 11; r->game = 0; memcpy(r->seats[1].hid, H.core->links->hid, 8);
        for (int s = 0; s < 5; s++) { uint32_t got = H.live.taken, was_sent = H.live.sent;
            force_live = s == 3 ? 1 : s == 1 || s == 2 ? 3 : 2; r->phase = s == 2 ? P2_PH_PLAYING : P2_PH_IDLE;
            for (int i = 0; i < 9000 && H.live.taken == got; i++) { wait_ms(1); if (H.live.sent != was_sent) usleep(1000); }
            printf("BOARD %s: %s, %u sent, token %s\n", st[s], H.live.taken == got + 1 ? "taken" : "NOT TAKEN", (unsigned)(H.live.sent - was_sent), H.live.token); fflush(stdout);
            OK(H.live.taken == got + 1 && H.live.sent - was_sent == (s == 0 ? 2u : 1u)); usleep(3500000); }
        close(board_sock); board_sock = -1; }
      board_says = 1; H.live.told = 1; force_live = 0; H.core->rooms = was; H.core->away = away0; H.core->links->in_lobby = in; }
    /* the disc hangs up: the core's own leave and quiet, then every piece is given back and the socket closed */
    board_n = 0; hang_up();
    OK(board_n >= 1 && strstr(board[board_n > 8 ? 7 : board_n - 1], "\"state\":\"gone\"") && !H.live.told);       /* the page hears it at once */
    H.cfg.live_port = 0;
    OK(!H.core && H.freed == 1 && live == 0 && live_bytes == 0 && gives == 5 && net_on == 0 && !H.call_up);
#ifdef AEFW_KEEP
    { aefw_keep_t ks; aefw_keep_get(FW, &ks); OK(kconn == 0 && ks.alive == 0); }     /* the kept connection went with the helper */
#endif
    { uint8_t v = 1; int sets = nv_sets; OK(aefw_nv_save(FW, "id", nv_d + 1, 8) == AEFW_OK && nv_sets == sets + 1); (void)v; nv_sets = 1; }
    dgram_in(0xC0A8014Du, 20011, "late");
    wait_ms(10);                                                    /* nobody to hand it to: dropped by the layer */
    OK(both == 0);

    /* 2. the next dial: the same id (read from the store, not made again) */
    type("ATS91=15S92=15DT7926\r");
    wait_ms(50);
    OK(H.core && H.made == 2 && nv_sets == 1 && !memcmp(hid1, H.core->links->hid, P2_HID));
    hang_up();
    OK(!H.core && live == 0);

    /* 3. no memory, at each of the lobby's four pieces in turn: no helper, everything taken is given back, the
     * socket is closed again, the dial gets NO CARRIER; the dial after it works */
    for (int at = 1; at <= 5; at++) {      /* the core, its links, the three tables */
        begin(0, NULL, 70000);
        wait_ms(50);
        type("ATE0\r");
        refuse_at = at;
        memset(seen, 0, sizeof seen);
        type("ATS91=15S92=15DT7926\r");
        wait_ms(200);
        OK(!H.core && H.no_mem == 1 && live == 0 && takes == at && gives == at - 1 && net_on == 0);
        OK(strstr(seen, "NO CARRIER") != NULL && strstr(seen, "CONNECT") == NULL && !SH.door_up);
        OK(strstr(logged, "no memory") != NULL);
        refuse_at = 0;
        memset(seen, 0, sizeof seen);
        type("ATS91=15S92=15DT7926\r");
        wait_ms(200);
        OK(H.core && live == 6 && live_bytes == aw_help_bytes(&H) && strstr(seen, "CONNECT") != NULL);
        /* no block is held in the lobby: the core has the shell's two calls and what it may count on */
        OK(H.core->ls_mem == NULL && H.core->ls_take != NULL && H.core->ls_give != NULL && H.core->ls_take_cap == 70000 && H.ls_lent == 0 && H.ls_cap == 70000);
        /* no save buffer is lent: the core asks for each save's own bytes; the shell keeps a place for one */
        OK(H.core->ls_save == NULL && H.core->my_save == NULL && H.core->save_take == 1 && H.save != NULL);
        hang_up();
        OK(!H.core && live == 0);
    }
    /* 3a. the save buffer refused (piece six): a helper all the same, without it; nothing is left taken */
    begin(0, NULL, 70000);
    wait_ms(50);
    type("ATE0\r");
    refuse_at = 6;
    memset(seen, 0, sizeof seen);
    type("ATS91=15S92=15DT7926\r");
    wait_ms(200);
    OK(H.core && H.save_none == 1 && live == 5 && live_bytes == aw_help_bytes(&H) && strstr(seen, "CONNECT") != NULL);
    OK(H.core->ls_save == NULL && H.core->my_save == NULL && H.core->save_take == 1 && H.core->ls_take != NULL);
    OK(strstr(logged, "no place for a save") != NULL);
    refuse_at = 0;
    wait_ms(700);
    OK(H.save != NULL && H.save_none == 1 && live == 6);        /* asked for again with the next look at the room */
    hang_up();
    OK(!H.core && live == 0);
    /* 3c. what the core may count on for a block: the shell's room (its heap above its floor, no more than its
     * largest piece), no more than the most wanted, 0 under the least; looked at again twice a second and said
     * again when it changed */
    OK(aw_help_ls_plan(200000, 77231, 12800) == 77224 && aw_help_ls_plan(60000, 77231, 12800) == 60000);
    OK(aw_help_ls_plan(60005, 77231, 12800) == 60000 && aw_help_ls_plan(12800, 77231, 12800) == 12800 && aw_help_ls_plan(12799, 77231, 12800) == 0);
    OK(aw_help_ls_plan(0, 77231, 12800) == 0 && aw_help_ls_plan(200000, 0, 0) == 0);
    with_room = 1;
    { static const size_t rooms[4] = { 200000, 60000, 25000, 0 };
      for (int k = 0; k < 4; k++) {
        size_t want = aw_help_ls_plan(rooms[k], 77231, 12800);
        begin(0, NULL, 77231);
        room_now = rooms[k]; room_asked = 0;
        wait_ms(50);
        type("ATE0\r");
        type("ATS91=15S92=15DT7926\r");
        wait_ms(200);
        OK(H.core && room_asked == 2 && H.ls_lent == 0 && H.ls_cap == want && H.core->ls_take_cap == want && live == 6 && live_bytes == aw_help_bytes(&H));
        wait_ms(250);
        OK(room_asked == 2);                            /* not every turn; the first look: without a save's place, then with it */
        room_now = 57344;
        wait_ms(300);
        OK(room_asked == 3 && H.ls_cap == 57344 && H.core->ls_take_cap == 57344);
        wait_ms(500);
        OK(room_asked == 4 && H.core->ls_take_cap == 57344);
        hang_up();
        OK(!H.core && live == 0);
      } }
    /* 3f. the block itself, taken only for a game. The core's side (when it asks, what it does with the answers)
     * is the integrator's and is tested there; here the shell's two calls are driven as the core drives them. */
    begin(0, NULL, 77231);
    room_now = 60000;
    wait_ms(50);
    type("ATE0\r");
    type("ATS91=15S92=15DT7926\r");
    wait_ms(200);
    { size_t got = 99; int t0 = takes, g0 = gives; void *m, *m2;
      OK(H.core && !H.game && H.ls_lent == 0);
      /* asked: the in-game rule is set before the block is taken (the layer refuses a secure request from here) */
      m = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_BLOCK, 25112, &got);
      OK(m != NULL && got == 25112 && takes == t0 + 1 && H.ls_lent == 25112 && H.ls_taken == 1 && H.game == 1);
      OK(H.save == NULL && gives == g0 + 1 && live == 6);        /* the place for a save goes to the game */
      OK(live_bytes == aw_help_bytes(&H));
      { aefw_req_t q; aefw_resp_t a; uint8_t b[64]; int n0 = https_calls;
        memset(&q, 0, sizeof q); memset(&a, 0, sizeof a); q.method = "GET"; q.url = "https://example.invalid/x"; a.buf = b; a.cap = sizeof b;
        OK(aefw_https(FW, &q, &a) == AEFW_E_GAME && https_calls == n0); }
      /* the room is not looked at while a block is held, and the rule stays for as long as it is */
      room_asked = 0;
      wait_ms(1600);
      OK(room_asked == 0 && H.game == 1 && H.ls_lent == 25112);
      OK(H.plays == 0);                                         /* held with no session: not "in play" for the memory's low */
      /* a second ask while one is held: none (the core never does it; nothing is taken twice) */
      m2 = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_BLOCK, 12800, &got);
      OK(m2 == NULL && got == 0 && takes == t0 + 1 && H.ls_lent == 25112 && H.game == 1);
      /* given back: the memory returns, the rule goes with the next turn, the room is looked at again at once */
      H.core->ls_give(H.core->ls_shell_ctx, (uint8_t *)m + 8);       /* not ours: nothing happens */
      OK(gives == g0 + 1 && H.ls_lent == 25112);
      /* a game's waits are told once, when its block is back */
      OK(H.core->ls_waits == &H.waits && H.waits_told == 0);
      p2_ls_waits_new(&H.waits);
      H.core->ls_give(H.core->ls_shell_ctx, m);
      OK(gives == g0 + 2 && H.ls_lent == 0 && H.ls_given == 1 && live == 5);
      wait_ms(3);
      OK(H.game == 0);
      OK(H.waits_told == 1);
      wait_ms(600);
      OK(room_asked >= 1 && H.save != NULL && live == 6 && live_bytes == aw_help_bytes(&H));     /* the room is looked at again, the place is had again */
      /* the memory refused: none, the rule taken back, nothing held */
      refuse_at = takes + 1;
      m = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_BLOCK, 25112, &got);
      OK(m == NULL && got == 0 && H.ls_none == 2 && H.ls_lent == 0 && live == 6);
      refuse_at = 0;
      wait_ms(3);
      OK(H.game == 0);
      /* hung up with a block held: it is given back with the rest */
      m = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_BLOCK, 25112, &got);
      OK(m != NULL && live == 6);
      hang_up();
      OK(!H.core && live == 0 && H.ls_lent == 0 && H.game == 0); }
    /* 3h. the place never lowers what a game is offered: after a game a kept connection may lie where it was, and it would come out of the
     * large piece (rig, WarCraft II with 12 consoles: 53,248 before the first game, 49,152 after it). Then it waits, and is tried again. */
    begin(0, NULL, 53248);
    room_now = 61440;
    wait_ms(50);
    type("ATE0\r");
    type("ATS91=15S92=15DT7926\r");
    wait_ms(200);
    OK(H.core && H.save != NULL && H.core->ls_take_cap == 53248);
    { size_t got = 0; void *m = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_BLOCK, 53248, &got);
      OK(m != NULL && H.save == NULL);
      room_place = 12288;
      H.core->ls_give(H.core->ls_shell_ctx, m);
      wait_ms(700);
      OK(H.save == NULL && H.core->ls_take_cap == 53248 && live == 5 && live_bytes == aw_help_bytes(&H) && H.save_none == 0);
      room_place = 4096;                                /* the connection went: the place costs the offer nothing now */
      wait_ms(700);
      OK(H.save != NULL && H.core->ls_take_cap == 53248 && live == 6);
      room_place = 0; room_now = 60000; }
    hang_up();
    OK(!H.core && live == 0);
    /* 3g. the saves, each of its own bytes (P2_TAKE_SAVE): the shell's place for one is given first, so the save lies where it was */
    begin(0, NULL, 77231);
    room_now = 60000;
    wait_ms(50);
    type("ATE0\r");
    type("ATS91=15S92=15DT7926\r");
    wait_ms(200);
    { size_t got = 0; int g0 = gives; void *a, *b, *m;
      a = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_SAVE, 2300, &got);
      OK(a != NULL && got == 2300 && H.save == NULL && gives == g0 + 1 && live == 6 && live_bytes == aw_help_bytes(&H));
      OK(H.game == 0 && H.ls_taken == 0 && H.saves_taken == 1);         /* no game: questions go on */
      wait_ms(700);
      OK(H.save == NULL);                               /* one is held: no second place */
      m = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_BLOCK, 25112, &got);
      b = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_SAVE, 12324, &got);
      OK(m != NULL && b != NULL && got == 12324 && live == 8 && live_bytes == aw_help_bytes(&H) && H.game == 1);
      OK(H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_SAVE, 100, &got) == NULL && got == 0 && live == 8);     /* there are two at the most */
      H.core->ls_give(H.core->ls_shell_ctx, m);
      H.core->ls_give(H.core->ls_shell_ctx, b);
      OK(live == 6 && H.ls_given == 1 && H.saves_given == 1 && live_bytes == aw_help_bytes(&H));
      H.core->ls_give(H.core->ls_shell_ctx, a);
      OK(live == 5 && H.saves_given == 2);
      wait_ms(700);
      OK(H.save != NULL && live == 6);
      /* a save that would go under the floor (port.room: what is free above it) is refused, nothing is asked of the heap: a seat then uses
       * the one buffer it has for both saves (the core, ls_save_take) */
      m = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_BLOCK, 25112, &got);
      a = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_SAVE, 11468, &got);
      room_now = 9572; g0 = takes;
      b = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_SAVE, 11468, &got);
      OK(m != NULL && a != NULL && b == NULL && got == 0 && takes == g0 && H.save_none == 2 && live == 7);
      b = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_SAVE, 9572, &got);
      OK(b != NULL && got == 9572 && live == 8);
      room_now = 60000;
      H.core->ls_give(H.core->ls_shell_ctx, m); H.core->ls_give(H.core->ls_shell_ctx, a); H.core->ls_give(H.core->ls_shell_ctx, b);
      wait_ms(700);
      OK(H.save != NULL && live == 6);
      refuse_at = takes + 1;
      a = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_SAVE, 2300, &got);
      OK(a == NULL && got == 0 && H.save_none == 3 && H.ls_none == 0);
      refuse_at = 0;
      a = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_SAVE, 2300, &got);
      OK(a != NULL);
      hang_up();                                        /* hung up with a save held: given back with the rest */
      OK(!H.core && live == 0 && live_bytes == 0); }
    /* the next dial of the same helper: the new core is told the room again, though it is the same figure */
    type("ATS91=15S92=15DT7926\r");
    wait_ms(200);
    OK(H.core && H.core->ls_take != NULL && H.core->ls_take_cap == 60000 && H.ls_cap == 60000);
    hang_up();
    with_room = 0;
    /* 3g. the three tables are as long as what they hold needs (port.tables), in steps of 8 rows, to the image's titles at the most */
    table_titles = 64;
    begin(0, NULL, 60000);
    wait_ms(50);
    type("ATE0\r");
    type("ATS91=15S92=15DT7926\r");
    wait_ms(200);
    OK(H.core && live == 6 && H.rows_games == 8 && H.rows_lists == 8 && H.rows_picks == 8 && H.titles_most == 64);
    OK(H.core->port.tables != NULL && H.core->lobby.games_cap == 8 && H.core->gl.cap == 8 && H.core->lobby.picks_cap == 8 && live_bytes == aw_help_bytes(&H));
    if (H.core->port.tables != NULL) {
        void (*want)(void *, size_t, size_t, size_t) = H.core->port.tables;
        void *x = H.core->port.ctx;
        const void *was;
        int t0;

        H.core->lobby.n_games = 5;                              /* a card's list: what stands in the table moves with it */
        for (int k = 0; k < 5; k++) H.games[k].id = 0x1000u + (uint32_t)k;
        want(x, 23, 18, 42);
        OK(H.rows_games == 24 && H.rows_lists == 24 && H.rows_picks == 48 && live == 6 && live_bytes == aw_help_bytes(&H));
        OK(H.core->lobby.games_cap == 24 && H.core->gl.cap == 24 && H.core->lobby.picks_cap == 48);
        for (int k = 0; k < 5; k++) OK(H.core->lobby.games[k].id == 0x1000u + (uint32_t)k);
        was = H.games; t0 = takes;
        want(x, 20, 17, 41);                                    /* no step smaller: nothing moves */
        OK(H.games == was && takes == t0);
        want(x, 500, 400, 600);                                 /* the image's most, not what is asked */
        OK(H.rows_games == 128 && H.rows_lists == 64 && H.rows_picks == 129 && H.core->lobby.games_cap == 128 && H.core->lobby.picks_cap == 129);
        {   uint16_t t = H.titles_most;                         /* an image with more titles: no more picks than the core has a number for */

            H.titles_most = 200;
            want(x, 500, 400, 600);
            OK(H.rows_picks == P2_PICKS_ROWS && H.core->lobby.picks_cap == P2_PICKS_ROWS);
            H.titles_most = t; }
        want(x, 5, 0, 6);
        OK(H.rows_games == 8 && H.rows_lists == 8 && H.rows_picks == 8 && live == 6);
        for (int k = 0; k < 5; k++) OK(H.core->lobby.games[k].id == 0x1000u + (uint32_t)k);
        refuse_at = takes + 1;                                  /* the memory refused: the table that stands stays */
        want(x, 23, 0, 6);
        OK(H.rows_games == 8 && H.core->lobby.games_cap == 8 && live == 6);
        refuse_at = 0;
        want(x, 23, 0, 6);
        OK(H.rows_games == 24 && live == 6);
        {   size_t got = 0;                                     /* a game's block is held: no table grows into the heap that is left */
            void *m = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_BLOCK, 25112, &got);

            OK(m != NULL && live == 6);
            want(x, 30, 30, 60);
            OK(H.rows_games == 24 && H.rows_lists == 8 && H.rows_picks == 8 && live == 6);
            want(x, 5, 0, 6);                                   /* smaller is right at any time */
            OK(H.rows_games == 8 && live == 6);
            H.core->ls_give(H.core->ls_shell_ctx, m);
            want(x, 30, 30, 60);
            OK(H.rows_games == 32 && H.rows_lists == 32 && H.rows_picks == 64 && live == 5 && live_bytes == aw_help_bytes(&H)); }
        H.core->lobby.n_games = 0;
    }
    hang_up();
    OK(!H.core && live == 0);
    table_titles = 0;
    /* which sessions the core starts on a block: the engine's own price (p2_ls_size) of real shapes */
    { static const struct { const char *what; int host, seats, width, nsrc, active; } sh[] = {
          { "host 2 x 12, 17 sources", 1, 2, 12, 17, 1 }, { "host 10 x 1, 25", 1, 10, 1, 25, 0 }, { "host 7 x 2, 22", 1, 7, 2, 22, 0 },
          { "host 2 x 2, 2", 1, 2, 2, 2, 0 }, { "seat 2 x 12, 17", 0, 2, 12, 17, 1 }, { "seat 7 x 2, 7", 0, 7, 2, 7, 0 }, { "seat 2 x 2, 2", 0, 2, 2, 2, 0 } };
      printf("test_help: the engine's block here (64-bit PC):");
      for (unsigned k = 0; k < sizeof sh / sizeof sh[0]; k++) {
          p2_ls_cfg_t g;
          memset(&g, 0, sizeof g);
          g.seats = (uint8_t)sh[k].seats; g.width = (uint8_t)sh[k].width; g.nsrc = (uint8_t)sh[k].nsrc; g.room = 1; g.room_active = (uint8_t)sh[k].active; g.game_fixed = -1; g.active_player = 1;
          g.host_src = sh[k].host ? 0 : 1;
          printf(" %s %u;", sh[k].what, (unsigned)p2_ls_size(&g, sh[k].host));
          OK(p2_ls_size(&g, sh[k].host) > 8000 && p2_ls_size(&g, sh[k].host) < 90000);
      }
      printf("\n"); }

    /* 3d. the player's name. The helper's rule (its player file): the text stripped and put in capitals, taken
     * only if it is 1 to 12 of A-Z 0-9 space . ! ? _ - */
    { char o[P2_NAME_MAX + 1];
      OK(aw_help_name_clean("  rudi \t", 8, o) == 4 && !strcmp(o, "RUDI"));
      OK(aw_help_name_clean("A.B!?_-9 Z", 10, o) == 10 && !strcmp(o, "A.B!?_-9 Z"));
      OK(aw_help_name_clean("ABCDEFGHIJKL", 12, o) == 12 && aw_help_name_clean("ABCDEFGHIJKLM", 13, o) == 0);
      OK(aw_help_name_clean(" ABCDEFGHIJKL ", 14, o) == 12);
      OK(aw_help_name_clean("", 0, o) == 0 && aw_help_name_clean("   ", 3, o) == 0 && aw_help_name_clean("A\tB", 3, o) == 0);
      OK(aw_help_name_clean("A\x80", 2, o) == 0 && aw_help_name_clean("A<B", 3, o) == 0 && aw_help_name_clean("A\0B", 3, o) == 0 && aw_help_name_clean("A,B", 3, o) == 0); }
    /* nothing stored: the name the image was given */
    begin(0, NULL, 0);
    wait_ms(50);
    type("ATE0\r");
    type("ATS91=15S92=15DT7926\r");
    wait_ms(50);
    OK(H.core && H.core->lobby.name_len == 6 && !memcmp(H.core->lobby.name, "TESTER", 6) && name_sets == 0);
    /* the settings page gives a name while the console is on its call: not written then (no flash write during
     * a call), the call keeps its name; written when the call is over, and the next call has it */
    OK(aw_help_name_ask(&H, "bad,name", 8) == -1 && aw_help_name_ask(&H, "", 0) == -1);
    OK(aw_help_name_ask(&H, " rudi ", 6) == 0);
    /* a game's disc says which it is: told once, not again with every HELLO; the menu's HELLO (no game) says nothing of a disc; another build is told */
    { const char *p;
      hello(); wait_ms(20);
      OK(!strstr(logged, "signed on") && !H.disc[0]);
      hello_game = 0x35D0E4A3u; hello_disc = 0x0A1B2C3Du; hello_build = 0x4E5F6071u;
      logged[0] = 0; present_s(3);
      p = strstr(logged, "the Saturn signed on: match 35D0E4A3, disc 0A1B2C3D, build 4E5F6071\n");
      OK(p);
      OK(!p || !strstr(p + 20, "signed on"));            /* once */
      OK(!H.disc_fig[0]);                                                    /* no game ran */
      /* its game runs: they are the game's, and stay when the menu is back or another disc has signed on */
      aw_help_disc_game(&H);
      OK(H.disc_fig[0] == 0x35D0E4A3u && H.disc_fig[1] == 0x0A1B2C3Du && H.disc_fig[2] == 0x4E5F6071u);
      { char l[112]; aw_help_disc_line(&H, l, sizeof l); OK(!strcmp(l, "disc of game 0: match 35D0E4A3, disc 0A1B2C3D, build 4E5F6071")); }
      hello_disc = 0x92A3B4C5u; hello_build = 0xD6E7F809u; logged[0] = 0; present_s(2);
      OK(strstr(logged, "signed on: match 35D0E4A3, disc 92A3B4C5, build D6E7F809\n") && H.disc_fig[1] == 0x0A1B2C3Du);
      hello_game = hello_disc = hello_build = 0; logged[0] = 0; present_s(1);
      OK(!strstr(logged, "signed on")); }
    hello();
    present_s(2);
    OK(name_sets == 0 && H.name_wait == 1 && !memcmp(H.core->lobby.name, "TESTER", 6));
    hang_up();
    wait_ms(50);
    OK(!H.core && name_sets == 1 && H.name_wait == 0 && H.name_saved == 1);
    type("ATS91=15S92=15DT7926\r");
    wait_ms(50);
    OK(H.core && H.core->lobby.name_len == 4 && !memcmp(H.core->lobby.name, "RUDI", 4));
    /* the console's menu sets a name (SET_NAME): the helper keeps it in its player file; here it is stored when
     * the call is over, and the next call has it. A store that refuses: tried again, the name is not lost. */
    { static const uint8_t body[5] = { 4, 'M', 'I', 'N', 'A' };
      uint8_t fr[64];
      size_t k;
      hello(); wait_ms(20);
      k = ael_enc_frame(AEL_T_SET_NAME, 0, body, sizeof body, fr, sizeof fr);
      for (size_t i = 0; i < k; i++) aw_modem_rx(&M, now, fr[i]);
      present_s(1);
      OK(H.core->lobby.name_len == 4 && !memcmp(H.core->lobby.name, "MINA", 4) && name_sets == 1 && H.name_wait == 1);
      nm_refuse = 1;
      hang_up();
      wait_ms(2500);
      OK(!H.core && name_sets == 1 && H.name_wait == 1 && H.name_refused >= 1 && H.name_refused <= 30);   /* tried again every 2 s, not every turn */
      /* a dial meanwhile: the helper has the name that still waits for the store */
      type("ATS91=15S92=15DT7926\r");
      wait_ms(50);
      OK(H.core && H.core->lobby.name_len == 4 && !memcmp(H.core->lobby.name, "MINA", 4) && name_sets == 1 && H.name_wait == 1);
      hang_up();
      nm_refuse = 0;
      wait_ms(2500);
      OK(name_sets == 2 && H.name_wait == 0);
      type("ATS91=15S92=15DT7926\r");
      wait_ms(50);
      OK(H.core && H.core->lobby.name_len == 4 && !memcmp(H.core->lobby.name, "MINA", 4));
      hang_up(); }
    /* switched off and on: the settings page shows the stored name before any dial */
    begin(0, NULL, 0);
    wait_ms(50);
    OK(!H.core && !strcmp(H.name_cur, "MINA"));
    type("ATE0\r");
    /* a stored value that is no name (an older image's, a damaged one): the image's name */
    nm_d[2] = ','; { uint32_t c = aefw_crc32(nm_d, 14); nm_d[14] = (uint8_t)c; nm_d[15] = (uint8_t)(c >> 8); nm_d[16] = (uint8_t)(c >> 16); nm_d[17] = (uint8_t)(c >> 24); }
    type("ATS91=15S92=15DT7926\r");
    wait_ms(50);
    OK(H.core && H.core->lobby.name_len == 6 && !memcmp(H.core->lobby.name, "TESTER", 6));
    hang_up();
    nm_n = 0;

    /* 3e. the chip's unit makes the group power when it can: asked before the step, its result taken (none is
     * left for the steps), and it is not asked while a game runs (scene below) */
    pow_good = 1;
    begin(0, NULL, 0);
    wait_ms(50);
    type("ATE0\r");
    type("ATS91=15S92=15DT7926\r");
    wait_ms(50);
    { uint8_t b[P2_DH_LEN], e[P2_DH_EXP_LEN];
      OK(H.core && pows >= 1 && H.pow_hw == (uint32_t)pows && H.pow_hw_failed == 0 && p2_core_pow_take(H.core, b, e) == 0);
      /* the unit's result is the core's public value at once: its first HELLO to a helper goes out within
       * 30 turns (made by the steps, two bits a turn, it would take 128) */
      OK(p2_core_candidate(H.core, (uint64_t)now * 1000u, peer, 20011) == 0);
      wait_ms(30);
      OK(sent >= 1 && sent_ip == 0xC0A8014Du && sent_port == 20011); }
    hang_up();
    pow_good = 0;

#ifdef AEFW_KEEP
    /* 3b. the question's own task: the question waits for it and the turns go on meanwhile (nothing of the
     * game's bytes waits for the network); its answer reaches the core on the turn after. A hang-up meanwhile
     * waits for the task before the helper is freed. */
    with_task = 1; wakes = 0; kconnects = 0;
    begin(0, "https://mm.invalid/m.php", 0);
    wait_ms(50);
    type("ATE0\r");
    type("ATS91=15S92=15DT7926\r");
    wait_ms(50);
    OK(H.core != NULL);
    for (int k = 0; k < 30 && !wakes; k++) present_s(1);
    OK(wakes == 1 && H.mm_state == 1 && H.mm_asked == 1 && https_calls == 0 && aw_help_tls_active(&H) == 1);
    { uint32_t steps = H.core->stats.frames; uint64_t t = H.now_us;
      present_s(3);                                                 /* three seconds of turns: nothing waits */
      OK(H.core->stats.frames > steps && H.now_us >= t + 3000000u && H.mm_state == 1 && H.mm_asked == 1 && wakes == 1 && https_calls == 0); }
    /* a peer's group power comes due while the question is with its task: the chip's unit is not asked then (the
     * request and the unit's numbers on the heap together: not measured), the steps make that power */
    { static const uint8_t other[P2_HID] = { 0xF1, 2, 3, 4, 5, 6, 7, 9 }, nn[P2_NONCE_LEN] = { 9, 8, 7, 6, 5, 4, 3, 2 }, ee[P2_NONCE_LEN];
      uint8_t pub[P2_DH_LEN];
      int p0;
      pow_good = 1;
      (void)p2_core_candidate(H.core, (uint64_t)now * 1000u, peer, 20011);
      wait_ms(50);
      p0 = pows;
      memset(pub, 0, sizeof pub); pub[P2_DH_LEN - 1] = 4;
      inq[in_n].n = p2_hello_build(other, P2_HELPER_VERSION, P2_HELLO_FIRST, 0, 0, nn, ee, pub, NULL, inq[in_n].d, sizeof inq[in_n].d);
      inq[in_n].ip = 0xC0A8014Du; inq[in_n].port = 20011; in_n++;
      present_s(2);
      OK(pows == p0 && H.pow_waited >= 1 && H.mm_state == 1);
      pow_good = 0; }
    OK(aw_help_mm_job(&H) == 1 && H.mm_state == 3 && https_calls == 1 && kconnects == 1);
    OK(aw_help_mm_job(&H) == 0 && https_calls == 1);
    OK(aw_help_tls_active(&H) == 0);
    wait_ms(2);
    OK(H.mm_state == 0 && H.mm_failed == 0 && H.core->mm_with_shell == 0);
    /* a room's start is near: a question that would need a new connection (1.9 s on the chip, and the game's memory waits for its end) is
     * left with the core until the start is over, one that finds a standing connection goes out */
    (void)aefw_keep_drop(FW);
    force_count = AW_HELP_START_MS;
    present_s(9);
    OK(wakes == 1 && H.mm_state == 0 && H.mm_asked == 1 && H.mm_held == 1 && aefw_keep_ready(FW) == 0);
    present_s(8);                                                   /* a countdown that never ends holds it 12 s, no longer */
    OK(wakes == 2 && H.mm_state == 1);
    OK(aw_help_mm_job(&H) == 1 && kconnects == 2 && aefw_keep_ready(FW) == 1);
    for (int k = 0; k < 5 && wakes == 2; k++) { present_s(1); if (wakes == 2) (void)aefw_keep_drop(FW); }
    force_count = AW_HELP_START_MS + 50;                            /* further away: it goes out */
    for (int k = 0; k < 300 && wakes == 2; k++) present_s(1);
    OK(wakes == 3 && H.mm_state == 1);
    /* in a room before its start: a connection with AW_HELP_RENEW questions behind it is made anew at the next one, so that a game begins with
     * nearly all of the 75 the server allows; not in the last moments of the countdown, not once the discs load, not outside a room */
    OK(aw_help_mm_job(&H) == 1);
    { int conns, want;
      aefw_keep_set(FW, 60000u, AEFW_KEEP_REMAKE_BYTES, AEFW_KEEP_REMAKE_BLOCK);      /* the server's 5 s are not in this one */
      for (int part = 0; part < 4; part++) {
        static const struct { int room, count, renew; } c[4] = { { 0, 0, 0 }, { P2_PH_IDLE + 1, AW_HELP_START_MS, 0 }, { P2_PH_LOADING + 1, 0, 0 }, { P2_PH_IDLE + 1, 0, 1 } };
        aefw_keep_t ks;
        force_room = c[part].room; force_count = c[part].count;
        conns = kconnects;
        for (int q = 0; q < AW_HELP_RENEW + 3; q++) {
            want = wakes + 1;
            H.mm_hold_us = 0;
            for (int k = 0; k < 60 && wakes < want; k++) present_s(1);
            OK(wakes == want && aw_help_mm_job(&H) == 1);
        }
        aefw_keep_get(FW, &ks);
        if (c[part].renew ? kconnects <= conns || ks.asked > AW_HELP_RENEW : kconnects != conns) printf("part %d: made %d, asked %u\n", part, kconnects - conns, (unsigned)ks.asked);
        OK(c[part].renew ? kconnects > conns && ks.asked <= AW_HELP_RENEW : kconnects == conns);
      } }
    force_room = 0; force_count = 0;
    aefw_keep_set(FW, AEFW_KEEP_FRESH_MS, AEFW_KEEP_REMAKE_BYTES, AEFW_KEEP_REMAKE_BLOCK);
    for (int k = 0; k < 300 && H.mm_state != 1; k++) present_s(1);
    OK(H.mm_state == 1);
    type("+++"); wait_ms(1200); type("ATH\r");
    wait_ms(5000);
    OK(H.core != NULL && H.mm_state == 1);                          /* the shell waits for the question's task */
    OK(aw_help_mm_job(&H) == 1);
    for (int s = 0; s < 40 && H.core; s++) { (void)aw_help_mm_job(&H); wait_ms(500); }      /* it may take itself off the matchmaker's list first */
    OK(!H.core && live == 0 && kconn == 0 && H.mm_state == 0);
    with_task = 0;
#endif

#ifdef AEFW_KEEP
    /* 3h. the core asks for a block while a secure request is open: "not yet", nothing taken, and the in-game
     * rule is set at once so that no new request starts; the core asks again each step. If it stops asking (the
     * start lapsed) the rule is taken back a second later. When the request has ended the block is had. */
    with_task = 1; wakes = 0; with_room = 1; room_now = 60000;
    begin(0, "https://mm.invalid/m.php", 70000);
    wait_ms(50);
    type("ATE0\r");
    type("ATS91=15S92=15DT7926\r");
    wait_ms(50);
    OK(H.core != NULL && H.core->ls_take != NULL && H.core->ls_take_cap == 60000);
    for (int k = 0; k < 30 && !wakes; k++) present_s(1);
    OK(H.mm_state == 1 && aw_help_tls_active(&H) == 1 && H.game == 0);
    /* the request's own memory is not a smaller room: the core's cap decides a start before take is asked, so
     * a room read while the request is open would turn "not yet" into "not enough memory" */
    room_now = 9000; room_asked = 0;
    wait_ms(1200);
    OK(room_asked == 0 && H.ls_cap == 60000 && H.core->ls_take_cap == 60000);
    { size_t got = 0; int t0 = takes; void *m;
      m = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_BLOCK, 25112, &got);
      OK(m == NULL && got != 0 && takes == t0 && H.ls_not_yet == 1 && H.ls_lent == 0 && H.ls_none == 0);
      { void *a = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_SAVE, 2300, &got);      /* a save never waits: the core would refuse it */
        OK(a != NULL && got == 2300 && H.ls_not_yet == 1 && takes == t0 + 1);
        H.core->ls_give(H.core->ls_shell_ctx, a); t0 = takes; }
      wait_ms(3);
      OK(H.game == 1);
      m = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_BLOCK, 25112, &got);
      OK(m == NULL && got != 0 && H.ls_not_yet == 2 && takes == t0);
      wait_ms(900);
      OK(H.game == 1);                                  /* asked within the last second: the rule stays */
      wait_ms(200);
      OK(H.game == 0 && H.mm_state == 1);               /* no ask for over a second: the start lapsed */
      m = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_BLOCK, 25112, &got);
      OK(m == NULL && got != 0 && H.ls_not_yet == 3);
      OK(aw_help_mm_job(&H) == 1 && H.mm_state == 3);
      wait_ms(2);
      OK(aw_help_tls_active(&H) == 0 && H.game == 1);   /* still within the second of the last ask */
      t0 = takes;
      m = H.core->ls_take(H.core->ls_shell_ctx, P2_TAKE_BLOCK, 25112, &got);
      OK(m != NULL && got == 25112 && takes == t0 + 1 && H.ls_taken == 1 && H.ls_lent == 25112 && H.game == 1);
      wait_ms(1500);
      OK(H.game == 1);                                  /* held: the rule stays without any ask */
      H.core->ls_give(H.core->ls_shell_ctx, m);
      wait_ms(3);
      OK(H.game == 0 && H.ls_given == 1);
      room_now = 50000;
      wait_ms(600);
      OK(room_asked >= 1 && H.core->ls_take_cap == 50000); }  /* no request open: the room counts again */
    type("+++"); wait_ms(1200); type("ATH\r");
    for (int s2 = 0; s2 < 40 && H.core; s2++) { (void)aw_help_mm_job(&H); wait_ms(500); }
    OK(!H.core && live == 0);
    with_task = 0; with_room = 0;
#endif

    /* 4. the helper kept between dials: there from the start, and gone before a classic call is made */
    begin(1, NULL, 0);
    wait_ms(200);
    OK(H.core && H.made == 1 && live == 5);
    type("ATE0\r");
    type("ATS91=15S92=15DT199405\r");
    for (int s = 0; s < 40 && !call_live; s++) wait_ms(100);
    OK(call_live && !H.core && H.freed == 1 && live == 0 && both == 0);
    /* a name from the page while a classic call has the cable: not written before that call is over */
    { int sets = name_sets;
      OK(aw_help_name_ask(&H, "zed", 3) == 0);
      wait_ms(1);                   /* (this scripted call finds no internet and is over within 20 ms) */
      OK(call_live && SH.side.have == AW_SIDE_CALL && name_sets == sets && H.name_wait == 1);
      for (int k = 0; k < 200 && call_live; k++) wait_ms(100);     /* this call finds no internet and ends */
      wait_ms(2500);
      OK(!call_live && name_sets == sets + 1 && H.name_wait == 0); }

    printf("test_help: %d checks, %d failed; a made helper holds %u bytes here (64-bit PC), %u at the most (with its save buffer and the largest block these scenes took); sizeof(aw_help_t) %u\n",
           checks, fails, (unsigned)(aw_help_bytes(&H)), (unsigned)most_bytes, (unsigned)sizeof(aw_help_t));
    return fails != 0;
}
