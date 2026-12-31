/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the platform layer on a PC, with real sockets over loopback: the UDP socket code
 * that also runs on the adapter (aefw_sock.c), the request with a caller's buffer against a small web server in
 * this program, the stored values, and the helper task's turn on a painted stack. */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "at.h"
#include "aefw.h"
#include "aefw_host.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

#define LOOP 0x7F000001u

static void nap_ms(int ms) { struct timespec t = {ms / 1000, (ms % 1000) * 1000000L}; nanosleep(&t, NULL); }
static uint16_t port_of(int fd) { struct sockaddr_in a; socklen_t l = sizeof a; getsockname(fd, (struct sockaddr *)&a, &l); return ntohs(a.sin_port); }

/* ---------------------------------------------------------------- a web server for one test at a time */
static struct {
    int lfd; uint16_t port; pthread_t th; volatile int stop, conns;
    char req[2048]; int req_len;
    const char *answer; size_t answer_len;
} S;

static void *server(void *arg)
{
    (void)arg;
    while (!S.stop) {
        int c = accept(S.lfd, NULL, NULL), n, want = -1;
        if (c < 0) continue;                                   /* the accept timeout: look at stop again */
        S.conns++; S.req_len = 0;
        while (S.req_len < (int)sizeof S.req - 1 && (n = (int)recv(c, S.req + S.req_len, sizeof S.req - 1 - (size_t)S.req_len, 0)) > 0) {
            char *e, *cl;
            S.req_len += n; S.req[S.req_len] = 0;
            e = strstr(S.req, "\r\n\r\n");
            if (!e) continue;
            cl = strstr(S.req, "Content-Length: ");
            want = (int)(e + 4 - S.req) + (cl ? atoi(cl + 16) : 0);
            if (S.req_len >= want) break;
        }
        send(c, S.answer, S.answer_len, 0);
        close(c);
    }
    return NULL;
}
static void server_start(const char *answer, size_t len)
{
    struct sockaddr_in a;
    struct timeval tv = {0, 100000};
    int one = 1;
    memset(&S, 0, sizeof S);
    S.answer = answer; S.answer_len = len;
    S.lfd = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(S.lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    setsockopt(S.lfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(LOOP);
    if (bind(S.lfd, (struct sockaddr *)&a, sizeof a) || listen(S.lfd, 4)) { printf("FAIL: no server socket\n"); exit(2); }
    S.port = port_of(S.lfd);
    pthread_create(&S.th, NULL, server, NULL);
}
static void server_stop(void) { S.stop = 1; pthread_join(S.th, NULL); close(S.lfd); }

/* ---------------------------------------------------------------- UDP */
static int got_n, got_len; static uint32_t got_ip; static uint16_t got_port; static uint8_t got[AEFW_RX_BYTES];
static void on_dg(void *u, uint32_t ip, uint16_t prt, const uint8_t *d, size_t n) { (void)u; got_n++; got_len = (int)n; got_ip = ip; got_port = prt; memcpy(got, d, n); }

static int step_until(aefw_t *fw, int want)      /* loopback delivery is quick but not instant */
{
    for (int i = 0; i < 200 && got_n < want; i++) { aefw_step(fw); if (got_n < want) nap_ms(2); }
    return got_n;
}

static void test_udp_over_loopback(void)
{
    aefw_host_t h; aefw_port_t p;
    static uint8_t big[4000], back[128];
    CHECK_EQ(aefw_host_open(&h, 0, &p), 0);
    aefw_t *fw = aefw_new(&p);
    int peer = aefw_sock_open(0);
    uint16_t my_port = port_of(h.fd), peer_port = port_of(peer);
    uint32_t ip = 0; uint16_t prt = 0;
    CHECK(fw != NULL); CHECK(peer >= 0); CHECK(my_port != 0 && peer_port != 0 && my_port != peer_port);
    aefw_on_dgram(fw, on_dg, NULL);
    got_n = 0;
    CHECK_EQ(aefw_step(fw), 0);                                 /* nothing there: returns at once */

    CHECK_EQ(aefw_sock_send(peer, LOOP, my_port, (const uint8_t *)"SBL2 hello", 10), 0);
    CHECK_EQ(step_until(fw, 1), 1);
    CHECK_EQ(got_len, 10); CHECK(!memcmp(got, "SBL2 hello", 10));
    CHECK_EQ(got_ip, LOOP); CHECK_EQ(got_port, peer_port);      /* the source, as the links need it */

    CHECK_EQ(aefw_udp_send(fw, LOOP, peer_port, (const uint8_t *)"answer", 6), 0);
    int n = 0;
    for (int i = 0; i < 200 && !n; i++) { n = aefw_sock_recv(peer, back, sizeof back, &ip, &prt); if (!n) nap_ms(2); }
    CHECK_EQ(n, 6); CHECK(!memcmp(back, "answer", 6)); CHECK_EQ(ip, LOOP); CHECK_EQ(prt, my_port);

    /* the buffer's edge on a real socket: 2,048 taken, 2,049 and 3,188 dropped whole */
    for (size_t i = 0; i < sizeof big; i++) big[i] = (uint8_t)(i * 7);
    CHECK_EQ(aefw_sock_send(peer, LOOP, my_port, big, AEFW_RX_BYTES + 1), 0);
    CHECK_EQ(aefw_sock_send(peer, LOOP, my_port, big, 3188), 0);
    CHECK_EQ(aefw_sock_send(peer, LOOP, my_port, big, AEFW_RX_BYTES), 0);
    CHECK_EQ(step_until(fw, 2), 2);
    CHECK_EQ(got_len, (int)AEFW_RX_BYTES); CHECK(!memcmp(got, big, AEFW_RX_BYTES));
    CHECK_EQ(aefw_meas(fw)->rx_over, 2); CHECK_EQ(aefw_meas(fw)->rx, 2);

    /* the bench's echo */
    CHECK_EQ(aefw_sock_send(peer, LOOP, my_port, (const uint8_t *)"AEFW?12345", 10), 0);
    n = 0;
    for (int i = 0; i < 200 && !n; i++) { aefw_step(fw); n = aefw_sock_recv(peer, back, sizeof back, &ip, &prt); if (!n) nap_ms(2); }
    CHECK_EQ(n, 10); CHECK(!memcmp(back, "AEFW!12345", 10));
    CHECK_EQ(got_n, 2);                                         /* the echo was not handed on */

    /* 64 a turn */
    for (int i = 0; i < 70; i++) aefw_sock_send(peer, LOOP, my_port, (const uint8_t *)"x", 1);
    nap_ms(50);
    CHECK_EQ(aefw_step(fw), AEFW_READS);
    CHECK_EQ(aefw_step(fw), 70 - AEFW_READS);

    aefw_sock_close(peer);
    aefw_free(fw); aefw_host_close(&h);
    CHECK(aefw_sock_open(my_port) >= 0);                        /* the port was given back */
}

/* ---------------------------------------------------------------- which datagrams leave first */
int __real_setsockopt(int fd, int level, int name, const void *v, socklen_t n);
int __wrap_setsockopt(int fd, int level, int name, const void *v, socklen_t n);
static int refuse, tos_calls;
int __wrap_setsockopt(int fd, int level, int name, const void *v, socklen_t n)
{
    if (level == IPPROTO_IP && name == IP_TOS) { tos_calls++; if (refuse) { errno = ENOPROTOOPT; return -1; } }
    return __real_setsockopt(fd, level, name, v, n);
}
/* the next datagram as it came over the wire: its mark, -1 none came; its first and last byte in *a, *z */
static int mark_of(int fd, uint8_t *a, uint8_t *z)
{
    uint8_t b[600]; char c[64]; struct iovec v = {b, sizeof b}; struct msghdr m;
    memset(&m, 0, sizeof m); m.msg_iov = &v; m.msg_iovlen = 1; m.msg_control = c; m.msg_controllen = sizeof c;
    ssize_t n = -1;
    for (int i = 0; i < 200 && n < 0; i++) { n = recvmsg(fd, &m, MSG_DONTWAIT); if (n < 0) nap_ms(1); }
    if (n <= 0) return -1;
    *a = b[0]; *z = b[n - 1];
    for (struct cmsghdr *h = CMSG_FIRSTHDR(&m); h; h = CMSG_NXTHDR(&m, h)) if (h->cmsg_level == IPPROTO_IP && h->cmsg_type == IP_TOS) return *CMSG_DATA(h);
    return -2;
}
static void test_the_pads_leave_first(void)
{
    int to = aefw_sock_open(0), fd = aefw_sock_open(0), fd2 = aefw_sock_open(0), one = 1;
    uint16_t p = port_of(to); uint8_t d[64], a, z; static const int len[3] = {17, 40, 64};
    CHECK(to >= 0 && fd >= 0 && fd2 >= 0);
    CHECK_EQ(__real_setsockopt(to, IPPROTO_IP, IP_RECVTOS, &one, sizeof one), 0);
    int wrong = 0, marked = 0;
    for (int l = 0; l < 3; l++) for (int k = 0; k < 256; k++) {       /* every kind there can be: exactly the three that carry pads */
        memset(d, 0, sizeof d); memcpy(d, "SBL2", 4); d[4] = (uint8_t)k; d[len[l] - 1] = (uint8_t)(k ^ 0x5A);
        CHECK_EQ(aefw_sock_send(fd, LOOP, p, d, (size_t)len[l]), 0);
        int m = mark_of(to, &a, &z), want = k == 12 || k == 13 || k == 25 ? 0xC0 : 0;
        wrong += m != want || a != 'S' || z != (uint8_t)(k ^ 0x5A); marked += m == 0xC0;
    }
    CHECK_EQ(wrong, 0); CHECK_EQ(marked, 9);
    memset(d, 0, sizeof d); d[4] = 12;                          /* not ours: a STUN question, the board's report */
    CHECK_EQ(aefw_sock_send(fd, LOOP, p, d, 40), 0); CHECK_EQ(mark_of(to, &a, &z), 0);
    memcpy(d, "SBL2", 4);                                       /* cut short */
    CHECK_EQ(aefw_sock_send(fd, LOOP, p, d, 5), 0); CHECK_EQ(mark_of(to, &a, &z), 0);
    CHECK_EQ(aefw_sock_send(fd, LOOP, p, d, 40), 0); CHECK_EQ(mark_of(to, &a, &z), 0xC0);
    tos_calls = 0;                                              /* a game's stream costs nothing more a datagram */
    for (int i = 0; i < 50; i++) { aefw_sock_send(fd, LOOP, p, d, 40); CHECK_EQ(mark_of(to, &a, &z), 0xC0); }
    CHECK_EQ(tos_calls, 0);
    /* a classic game's bytes have no kind: its caller says so. Two sockets in turn, each its own */
    for (int i = 0; i < 6; i++) {
        CHECK_EQ(aefw_sock_send_first(fd2, LOOP, p, (const uint8_t *)"classic", 7), 0); CHECK_EQ(mark_of(to, &a, &z), 0xC0);
        d[4] = i & 1 ? 12 : 11;
        CHECK_EQ(aefw_sock_send(fd, LOOP, p, d, 40), 0); CHECK_EQ(mark_of(to, &a, &z), i & 1 ? 0xC0 : 0);
        CHECK_EQ(aefw_sock_send(fd2, LOOP, p, (const uint8_t *)"stun", 4), 0); CHECK_EQ(mark_of(to, &a, &z), 0);
    }
    /* closed after a pad and opened anew under the same number: the new one is not taken for marked */
    d[4] = 13; aefw_sock_send(fd, LOOP, p, d, 40); CHECK_EQ(mark_of(to, &a, &z), 0xC0);
    int old = fd; aefw_sock_close(fd); fd = aefw_sock_open(0); CHECK_EQ(fd, old);
    CHECK_EQ(aefw_sock_send(fd, LOOP, p, d, 40), 0); CHECK_EQ(mark_of(to, &a, &z), 0xC0);
    /* the mark refused: the datagram leaves all the same, unmarked, and it is tried again with the next */
    d[4] = 1; aefw_sock_send(fd, LOOP, p, d, 40); CHECK_EQ(mark_of(to, &a, &z), 0);
    refuse = 1; d[4] = 12;
    CHECK_EQ(aefw_sock_send(fd, LOOP, p, d, 40), 0); CHECK_EQ(mark_of(to, &a, &z), 0);
    refuse = 0;
    CHECK_EQ(aefw_sock_send(fd, LOOP, p, d, 40), 0); CHECK_EQ(mark_of(to, &a, &z), 0xC0);
    aefw_sock_close(fd); aefw_sock_close(fd2); aefw_sock_close(to);
}

/* ---------------------------------------------------------------- the request */
static void test_request_with_a_callers_buffer(void)
{
#define BODY "STATUS 1\nPEER 203.0.113.7 20011\n"
    static const char answer[] = "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\n" BODY;
    aefw_host_t h; aefw_port_t p;
    char url[96];
    uint8_t buf[64];
    aefw_resp_t a = {buf, sizeof buf, 0, 0, 0};
    CHECK_EQ(aefw_host_open(&h, 0, &p), 0);
    aefw_t *fw = aefw_new(&p);
    server_start(answer, sizeof answer - 1);
    snprintf(url, sizeof url, "http://127.0.0.1:%u/mm?cmd=status&id=abc", (unsigned)S.port);
    h.heap.free_now = 100000; h.heap.largest = 50000;

    aefw_req_t q = {"GET", url, "netlink test agent", NULL, NULL, 0, 2000};
    CHECK_EQ(aefw_https(fw, &q, &a), AEFW_OK);
    CHECK_EQ(a.status, 200); CHECK_EQ(a.len, sizeof BODY - 1); CHECK_EQ(a.truncated, 0);
    CHECK(!memcmp(buf, BODY, sizeof BODY - 1));
    CHECK(strstr(S.req, "GET /mm?cmd=status&id=abc HTTP/1.0\r\n") == S.req);
    CHECK(strstr(S.req, "User-Agent: netlink test agent\r\n") != NULL);
    CHECK_EQ(S.conns, 1);
    CHECK_EQ(aefw_meas(fw)->tls_done, 1); CHECK_EQ(aefw_meas(fw)->tls_before.free_now, 100000);

    /* a buffer shorter than the answer: filled, marked, never passed */
    uint8_t small[9 + 4];
    memset(small, 0xEE, sizeof small);
    aefw_resp_t a2 = {small, 9, 0, 0, 0};
    CHECK_EQ(aefw_https(fw, &q, &a2), AEFW_OK);
    CHECK_EQ(a2.len, 9); CHECK_EQ(a2.truncated, 1); CHECK(!memcmp(small, "STATUS 1\n", 9));
    CHECK(small[9] == 0xEE && small[12] == 0xEE);

    /* POST: the body arrives */
    aefw_req_t q2 = {"POST", url, NULL, NULL, (const uint8_t *)"name=PLAYER", 11, 2000};
    CHECK_EQ(aefw_https(fw, &q2, &a), AEFW_OK);
    CHECK(strstr(S.req, "POST /mm?cmd=status&id=abc HTTP/1.0\r\n") == S.req);
    CHECK(strstr(S.req, "Content-Length: 11\r\n") != NULL);
    CHECK(S.req_len >= 11 && !memcmp(S.req + S.req_len - 11, "name=PLAYER", 11));
    CHECK_EQ(S.conns, 3);

    /* while a game runs: no connection is made at all */
    aefw_game(fw, 1);
    CHECK_EQ(aefw_https(fw, &q, &a), AEFW_E_GAME);
    CHECK_EQ(aefw_https(fw, &q2, &a), AEFW_E_GAME);
    nap_ms(150);
    CHECK_EQ(S.conns, 3);
    aefw_game(fw, 0);
    CHECK_EQ(aefw_https(fw, &q, &a), AEFW_OK);
    CHECK_EQ(S.conns, 4);
    server_stop();

    /* nobody there */
    CHECK_EQ(aefw_https(fw, &q, &a), AEFW_E_IO);
    CHECK_EQ(aefw_meas(fw)->tls_result, AEFW_E_IO);
    aefw_req_t q3 = {"GET", "http://example.org/", NULL, NULL, NULL, 0, 0};     /* the stand-in leaves this PC for nobody */
    CHECK_EQ(aefw_https(fw, &q3, &a), AEFW_E_ARG);
    aefw_free(fw); aefw_host_close(&h);
}

static void test_not_a_web_answer(void)
{
    static const char answer[] = "garbage with no header end";
    aefw_host_t h; aefw_port_t p;
    char url[64];
    uint8_t buf[16];
    aefw_resp_t a = {buf, sizeof buf, 0, 0, 0};
    aefw_host_open(&h, 0, &p);
    aefw_t *fw = aefw_new(&p);
    server_start(answer, sizeof answer - 1);
    snprintf(url, sizeof url, "http://127.0.0.1:%u/", (unsigned)S.port);
    aefw_req_t q = {"GET", url, NULL, NULL, NULL, 0, 1000};
    CHECK_EQ(aefw_https(fw, &q, &a), AEFW_E_IO);
    CHECK_EQ(aefw_tls_active(fw), 0);
    server_stop();
    aefw_free(fw); aefw_host_close(&h);
}

/* ---------------------------------------------------------------- stored values, through the port */
static void test_stored_values_round_trip(void)
{
    aefw_host_t h; aefw_port_t p;
    aefw_ident_t id, back;
    aefw_settings_t s = {2, 20012}, s2;
    aefw_host_open(&h, 0, &p);
    aefw_t *fw = aefw_new(&p);
    aefw_random(fw, id.hid, sizeof id.hid);
    CHECK_EQ(aefw_ident_load(fw, &back), AEFW_E_NONE);
    CHECK_EQ(aefw_ident_save(fw, &id), AEFW_OK);
    CHECK_EQ(aefw_settings_save(fw, &s), AEFW_OK);
    aefw_free(fw);
    fw = aefw_new(&p);                                          /* "after a restart": the store is the port's */
    CHECK_EQ(aefw_ident_load(fw, &back), AEFW_OK); CHECK(!memcmp(id.hid, back.hid, 8));
    CHECK_EQ(aefw_settings_load(fw, &s2), AEFW_OK); CHECK_EQ(s2.mode, 2); CHECK_EQ(s2.udp_port, 20012);
    uint64_t t0 = aefw_now_ms(fw);
    nap_ms(30);
    uint64_t dt = aefw_now_ms(fw) - t0;
    CHECK(dt >= 29 && dt < 2000);                               /* milliseconds, going forward */
    aefw_free(fw); aefw_host_close(&h);
}

/* ---------------------------------------------------------------- the helper task's turn on a painted stack */
#define STACK_BYTES (256u * 1024u)
static struct { aefw_t *fw; int turns, peer; uint16_t my_port; uint8_t *base; size_t depth; } T;
static void *helper_task(void *arg)
{
    volatile uint8_t mark = 0;                       /* this frame; everything below it is painted afresh, */
    uint8_t *top = (uint8_t *)&mark - 512;           /* so what an earlier thread's start and end left there does not count */
    (void)arg;
    if (top < T.base || top > T.base + STACK_BYTES) top = T.base;   /* a checker that keeps locals elsewhere: no reading */
    for (uint8_t *q = T.base; q < top; q++) *(volatile uint8_t *)q = 0xA5;
    for (int i = 0; i < T.turns; i++) {
        if (T.peer >= 0 && i % 4 == 0) {
            aefw_sock_send(T.peer, LOOP, T.my_port, (const uint8_t *)"AEFW?stack", 10);
            aefw_sock_send(T.peer, LOOP, T.my_port, (const uint8_t *)"SBL2 a datagram for the library", 31);
        }
        aefw_step(T.fw);
    }
    {
        uint8_t *q = T.base;
        while (q < top && *q == 0xA5) q++;
        T.depth = top == T.base ? 0 : (size_t)((uint8_t *)&mark - q);     /* deepest byte the turns wrote, below this frame (512 B if none) */
    }
    return NULL;
}
static uint32_t run_on_painted_stack(aefw_host_t *h, int turns, int traffic)
{
    static uint8_t stack[STACK_BYTES] __attribute__((aligned(4096)));
    pthread_attr_t at;
    pthread_t th;
    memset(stack, 0xA5, sizeof stack);
    h->stack_base = stack; h->stack_bytes = sizeof stack; T.base = stack; T.depth = 0;
    T.turns = turns; T.peer = traffic ? aefw_sock_open(0) : -1; T.my_port = port_of(h->fd);
    pthread_attr_init(&at);
    pthread_attr_setstack(&at, stack, sizeof stack);
    if (pthread_create(&th, &at, helper_task, NULL)) { printf("FAIL: no thread\n"); exit(2); }
    pthread_join(th, NULL);
    if (T.peer >= 0) aefw_sock_close(T.peer);
    size_t left = 0;
    while (left < sizeof stack && stack[left] == 0xA5) left++;
    return (uint32_t)(sizeof stack - left);
}
static void test_helper_task_stack(void)
{
    aefw_host_t h; aefw_port_t p;
    aefw_host_open(&h, 0, &p);
    aefw_t *fw = aefw_new(&p);
    T.fw = fw;
    aefw_on_dgram(fw, on_dg, NULL);
    uint32_t idle = run_on_painted_stack(&h, 0, 0);             /* what a thread costs here before it does anything */
    uint32_t used = run_on_painted_stack(&h, 4000, 1);
    CHECK(aefw_meas(fw)->echo > 100); CHECK(aefw_meas(fw)->rx > 200);
    CHECK(aefw_meas(fw)->stack_left > 0 && aefw_meas(fw)->stack_left < STACK_BYTES);   /* read from inside the task */
    CHECK(used >= idle);
    printf("fw_host: MEASURED helper task stack on this PC (x86-64, not the chip): 4000 turns with traffic reach at most %lu B below the task's first frame (512 B = nothing deeper than the margin); a whole thread here, start and end included, %lu B (%lu B with no turn); the chip's stack is %lu B\n",
           (unsigned long)T.depth, (unsigned long)used, (unsigned long)idle, (unsigned long)AEFW_STACK_BYTES);
#if !defined(__SANITIZE_ADDRESS__)
    CHECK(T.depth >= 512 && T.depth < AEFW_STACK_BYTES / 2);
#endif
#if !defined(__SANITIZE_ADDRESS__)
    CHECK(used - idle < AEFW_STACK_BYTES / 2);                  /* the turn itself is far below the chip's stack */
#endif
    aefw_free(fw); aefw_host_close(&h);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    test_udp_over_loopback();
    test_the_pads_leave_first();
    test_request_with_a_callers_buffer();
    test_not_a_web_answer();
    test_stored_values_round_trip();
    test_helper_task_stack();
    T_DONE("fw_host");
}
