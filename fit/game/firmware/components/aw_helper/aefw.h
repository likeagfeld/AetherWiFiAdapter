/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the platform layer the built-in helper (the portable p2 library) runs on.
 * One helper task turn (aefw_step), one UDP socket, one way out to the matchmaker (aefw_https), stored identity and
 * settings, and the measurements the first hardware session reads from the state page. No lobby logic.
 *
 * Portable C: the same file is tested on a PC (tests/fw, against aefw_host.c and a scripted port) and runs on the
 * adapter (aefw_esp.cpp gives the port). Two rules live here and nowhere else:
 *   1. No secure (TLS) request while a game runs: aefw_https is the only caller of the port's https function.
 *   2. No write to stored settings while a call is up (a flash write stops the cable's core for milliseconds).
 * State is allocated by aefw_new; this file has no static data. */
#ifndef AEFW_H
#define AEFW_H
#include <stddef.h>
#include <stdint.h>

/* AEFW_KEEP (off unless the build defines it; the adapter's CONFIG_AW_MM_KEEP does): the matchmaker's connection
 * is left standing after a question and may carry questions while a game runs. Without it nothing here differs. */

#ifdef __cplusplus
extern "C" {
#endif

enum { AEFW_OK = 0,
       AEFW_E_GAME = -1,   /* refused: a game runs (rule 1) */
       AEFW_E_BUSY = -2,   /* refused: a call is up (rule 2), or a secure request is already running */
       AEFW_E_IO = -3,     /* the network or the store did not do it */
       AEFW_E_ARG = -4,
       AEFW_E_NONE = -5,   /* nothing stored, or what is stored is not whole */
       AEFW_E_CLOSED = -6 }; /* a kept connection: there is none, or it was found closed (AEFW_KEEP) */

#define AEFW_STACK_BYTES 8192u   /* the helper task's stack (ARCHITECTURE 2.5) */
#define AEFW_RX_BYTES 2048u      /* the longest datagram taken; a longer one is dropped whole and counted */
#define AEFW_READS 64            /* datagrams read per turn at most (the helper's UDP_READS) */
#define AEFW_LATE_US 5000u       /* a turn that starts this long after the one before counts as late */
#define AEFW_UDP_PORT 20011u     /* the helper's DEFAULT_UDP_PORT */

typedef struct { uint32_t total, free_now, lowest, largest; } aefw_heap_t;   /* bytes; lowest = since start */

typedef struct {
    const char *method;      /* "GET" or "POST" */
    const char *url;         /* https://... (the PC's stand-in also takes http://127.0.0.1:port/...) */
    const char *agent;       /* User-Agent, NULL: the port's own */
    const char *ca_pem;      /* the root the chain must reach; NULL: not checked (as SATURNET's own requests) */
    const uint8_t *body;     /* POST only */
    size_t body_len;
    uint32_t timeout_ms;     /* 0: 10,000 (the helper's urlopen timeout) */
} aefw_req_t;

typedef struct {
    uint8_t *buf;            /* the caller's room for the answer's body */
    size_t cap, len;         /* len: bytes put in buf */
    int status;              /* the HTTP status */
    int truncated;           /* 1: the body was longer than cap; the rest was not kept */
} aefw_resp_t;

/* What the surroundings give. Every function but https, nv_set and pow_hw returns at once. */
typedef struct {
    void *ctx;
    int (*udp_send)(void *ctx, uint32_t ip, uint16_t port, const uint8_t *d, size_t n);            /* 0, or below */
    int (*udp_recv)(void *ctx, uint8_t *buf, size_t cap, uint32_t *ip, uint16_t *port);            /* bytes; 0 none */
    uint64_t (*now_us)(void *ctx);                                                                 /* monotonic */
    void (*random)(void *ctx, uint8_t *out, size_t n);
    int (*https)(void *ctx, const aefw_req_t *req, aefw_resp_t *resp);  /* opens, asks, reads, closes: nothing secure stays */
    int (*nv_get)(void *ctx, const char *key, void *out, size_t cap);                              /* bytes, or below 0 */
    int (*nv_set)(void *ctx, const char *key, const void *d, size_t n);                            /* 0, or below */
    void (*heap)(void *ctx, aefw_heap_t *out);
    uint32_t (*stack_left)(void *ctx);   /* bytes of the calling task's stack never used; may be NULL */
    /* base ^ exp mod the group-14 prime with the chip's own big-number code; base NULL: 2. May be NULL. */
    int (*pow_hw)(void *ctx, const uint8_t *base, const uint8_t exp[32], uint8_t out[256]);
    void (*log)(void *ctx, const char *line);   /* may be NULL */
#ifdef AEFW_KEEP
    /* One question on the connection that is left standing. connect 1: the port makes the connection when none
     * stands; 0: it must not (a game runs): with none standing it sends nothing and returns AEFW_E_CLOSED. *alive: 1
     * when the connection stands afterwards and can carry another question (the whole answer was read and the
     * server did not say close). Both may be NULL: then aefw_https_keep is aefw_https. */
    int (*keep_ask)(void *ctx, const aefw_req_t *req, aefw_resp_t *resp, int connect, int *alive);
    void (*keep_drop)(void *ctx);        /* the standing connection closed and its memory given back; none: nothing */
#endif
} aefw_port_t;

typedef struct {
    uint32_t steps, late, late_worst_us;                 /* helper task turns; late ones; the longest gap */
    uint32_t rx, rx_bytes, rx_max, rx_over, tx, tx_fail, echo;
    uint32_t stack_left;                                  /* lowest seen from the helper task; 0: not read */
    uint32_t tls_done, tls_refused, tls_ms, tls_len;
    int32_t  tls_result, tls_status;                      /* of the last request */
    aefw_heap_t tls_before, tls_after;                    /* heap around the last request */
    uint32_t tls_low_free, tls_low_largest, tls_samples;  /* lowest seen by the helper task while it ran */
    int32_t  pow_soft_g_us, pow_soft_us, pow_hw_g_us, pow_hw_us;   /* 2^x and y^x; -1: not linked / not offered */
    int32_t  pow_agree;                                   /* 1 same results, 0 different, -1 only one or none ran */
    uint32_t nv_saved, nv_refused;
} aefw_meas_t;

typedef void (*aefw_dgram_fn)(void *user, uint32_t ip, uint16_t port, const uint8_t *d, size_t n);

typedef struct aefw aefw_t;

aefw_t *aefw_new(const aefw_port_t *port);    /* NULL: no memory, or a needed port function is missing */
void aefw_free(aefw_t *fw);

/* ---- what the p2 library calls */
int aefw_udp_send(aefw_t *fw, uint32_t ip, uint16_t port, const uint8_t *d, size_t n);
void aefw_on_dgram(aefw_t *fw, aefw_dgram_fn fn, void *user);     /* who gets the datagrams aefw_step reads */
uint64_t aefw_now_ms(aefw_t *fw);
void aefw_random(aefw_t *fw, uint8_t *out, size_t n);
/* The one way to the matchmaker. AEFW_E_GAME while a game runs; AEFW_E_BUSY while another request runs. */
int aefw_https(aefw_t *fw, const aefw_req_t *req, aefw_resp_t *resp);

/* A game starts (1) or has ended (0). Returns 1 when a secure request is still running at a start: the caller
 * waits for aefw_tls_active() == 0 before it takes the game's memory. No request starts once this was called. */
int aefw_game(aefw_t *fw, int running);
int aefw_tls_active(const aefw_t *fw);
#ifdef AEFW_KEEP
/* ---- the matchmaker's connection, kept (rule 1 lifted for it alone). A secure connection's cost is its making
 * (the handshake); a question on one that stands costs its two records. So:
 *   outside a game  a question makes the connection (or uses the one that stands, if it carried a question to the
 *                   same server no longer than fresh_ms ago; older: it is closed and made anew) and leaves it
 *                   standing. A GET that finds it closed goes out once more on a new one, unless a game has started;
 *   in a game       a question goes out only on the connection that stands. None, another server, found closed:
 *                   AEFW_E_GAME / the port's error, as without the option (the entry is not refreshed). It is made
 *                   anew in a game only when the heap has remake_bytes + AEFW_KEEP_FLOOR free and remake_block in
 *                   one piece.
 * The caller makes the last question before the game's memory is taken; that one is the connection the game has.
 * AEFW_E_BUSY as aefw_https. A request whose server name is longer than AEFW_KEEP_HOST - 1 goes by aefw_https. */
#define AEFW_KEEP_HOST 80
#define AEFW_KEEP_FLOOR 8000u          /* what stays free whatever happens */
#define AEFW_KEEP_FRESH_MS 4700u       /* the matchmaker's server closes after 5 s without a question ("timeout=5, max=75", 2026-12-28); the core
                                        * asks again after 3 s while it waits, after 4.5 when nobody was there. 0: every question outside a game on a new connection */
#define AEFW_KEEP_REMAKE_BYTES 43720u  /* a whole request as the chip read it (hw3 6a_meas), until the sitting reads less */
#define AEFW_KEEP_REMAKE_BLOCK 17000u  /* its largest piece: the incoming record's buffer at 16,384 */
#define AEFW_KEEP_GAME_MS 3000u        /* in a game a question waits no longer than this */
typedef struct {
    uint32_t made;         /* connections made outside a game */
    uint32_t kept;         /* questions answered on a connection that stood */
    uint32_t in_game;      /* questions answered while a game ran */
    uint32_t lost_game;    /* the connection ended while a game ran (a question failed on it, or the server said close) */
    uint32_t lost_idle;    /* a question outside a game failed on a connection that stood */
    uint32_t stale;        /* outside a game: stood longer than fresh_ms, closed and made anew */
    uint32_t remade;       /* connections made while a game ran (the memory was there) */
    uint32_t not_remade;   /* questions not put in a game: no connection and not the memory to make one */
    uint32_t other_host;   /* questions not put in a game: for another server than the connection's */
    uint32_t dropped;      /* aefw_keep_drop found one standing */
    uint32_t alive;        /* 1: a connection stands */
    uint32_t idle_ms;      /* since its last question (0 when none stands) */
    uint32_t made_ms;      /* the longest question that made its connection, outside a game */
    uint32_t asked;        /* questions put on the one that stands */
} aefw_keep_t;
int aefw_https_keep(aefw_t *fw, const aefw_req_t *req, aefw_resp_t *resp);
int aefw_keep_drop(aefw_t *fw);               /* 0; AEFW_E_BUSY while a request runs. For whoever needs the memory */
/* fresh_ms, and what a making in a game must find free (0 bytes: never in a game). */
int  aefw_keep_ready(aefw_t *fw);      /* 1: the next question outside a game finds a standing connection, none is made for it */
void aefw_keep_set(aefw_t *fw, uint32_t fresh_ms, uint32_t remake_bytes, uint32_t remake_block);
void aefw_keep_get(aefw_t *fw, aefw_keep_t *out);
#endif
void aefw_call(aefw_t *fw, int up);           /* the console's call is up (1) or down (0) */

/* ---- stored values: one version byte, the value, CRC-32 */
int aefw_nv_load(aefw_t *fw, const char *key, uint8_t *out, size_t n);         /* n, or AEFW_E_NONE */
int aefw_nv_save(aefw_t *fw, const char *key, const uint8_t *d, size_t n);     /* 0; AEFW_E_BUSY while a call is up */
#define AEFW_NV_MAX 64
typedef struct { uint8_t hid[8]; } aefw_ident_t;
typedef struct { uint8_t mode; uint16_t udp_port; } aefw_settings_t;   /* mode: 0 off, 1 built in, 2 a helper in the house */
int aefw_ident_load(aefw_t *fw, aefw_ident_t *id);
int aefw_ident_save(aefw_t *fw, const aefw_ident_t *id);
int aefw_settings_load(aefw_t *fw, aefw_settings_t *s);                         /* AEFW_E_NONE: *s = the defaults */
int aefw_settings_save(aefw_t *fw, const aefw_settings_t *s);

/* ---- the helper task's turn: reads the socket, hands on, measures. Returns the datagrams read. Never waits. */
int aefw_step(aefw_t *fw);
/* The helper task stops (it may be made again later): the time until its next turn is not counted as late. */
void aefw_rest(aefw_t *fw);

/* ---- measurements */
int aefw_measure_pow(aefw_t *fw);             /* one 2048-bit power each way that exists; slow: not from the helper task */
const aefw_meas_t *aefw_meas(const aefw_t *fw);
/* The state page's JSON object. extra: more members from the caller ("\"a\":1,\"b\":2") or NULL.
 * Returns the length, or -1 when cap is too small (out is then an empty string). */
int aefw_report(aefw_t *fw, const char *extra, char *out, size_t cap);
uint32_t aefw_crc32(const uint8_t *p, size_t n);

/* ---- the UDP socket (aefw_sock.c: BSD sockets, the same code on the PC and on lwIP) */
extern int aefw_sock_voice;      /* the game's pads leave in the radio's voice queue, all else as ever */
int aefw_sock_open(uint16_t port);            /* the socket, or below 0 */
void aefw_sock_close(int fd);
int aefw_sock_send_first(int fd, uint32_t ip, uint16_t port, const uint8_t *d, size_t n);  /* the same, before all else on the air: a classic game's bytes. aefw_sock_send does it by itself for the pads of ours */
int aefw_sock_send(int fd, uint32_t ip, uint16_t port, const uint8_t *d, size_t n);
int aefw_sock_recv(int fd, uint8_t *buf, size_t cap, uint32_t *ip, uint16_t *port);

#ifdef __cplusplus
}
#endif
#endif
