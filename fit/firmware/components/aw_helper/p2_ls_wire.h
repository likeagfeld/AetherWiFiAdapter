/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the lockstep game's bytes and small rules, in portable C (tested on the PC, run on
 * the adapter): the console's up packets, the packets sent down to it, the rates and counts every helper must
 * work out alike. Ported from Rudger's helper (sbhelper.py at 369c47ca; "h:" below is a line of it). SPEC, the
 * lockstep part. No allocation, no clock: times are given in, in seconds as a double (never negative).
 *
 * A pad is `width` bytes, high byte first; a row is one pad per seat. */
#ifndef P2_LS_WIRE_H
#define P2_LS_WIRE_H
#include <stddef.h>
#include <stdint.h>

#define P2_LS_SEATS_MAX 12      /* h:321 */
#define P2_LS_W_MAX 12          /* a transport game's slot (h:318); pads are 1, 2 or 4 bytes */
#define P2_LS_TRANSPORT 12
#define P2_LS_ROW_MAX (P2_LS_SEATS_MAX * P2_LS_W_MAX)
#define P2_LS_PKT_MAX (4 + P2_LS_ROW_MAX + 1)   /* the largest packet down: a bundle with every pad, and RESET's pad */

#define P2_LS_SYNC 0xA5         /* h:78 */
#define P2_LS_UPSYNC2 0xA6      /* h:325 */
#define P2_LS_UPSYNC3 0xA4      /* h:326 */
#define P2_LS_UPLOCAL 0xA3      /* h:330 */
#define P2_LS_SPAN 0xA7         /* h:353 */
#define P2_LS_RATE 0xA8         /* h:327 */
#define P2_LS_RESET 0xA9        /* h:328 */
#define P2_LS_LOCAL 0xAA        /* h:329 */

#define P2_LS_STALL 0x80        /* up-packet info bits (h:503) */
#define P2_LS_VALID 0x40
#define P2_LS_CAP_PARTS 0x01    /* info without VALID (h:505-510) */
#define P2_LS_CAP_READ2 0x02
#define P2_LS_CAP_PROBE 0x04
#define P2_LS_CAP_TURN 0x08
#define P2_LS_CAP_ENDED 0x10
#define P2_LS_CAP_PLACE 0x20     /* ... and it takes the seat its console plays now (a LOCAL of no runs): h:534 */
#define P2_LS_LEAD_NONE 31      /* LEAD (h:339-340, h:349-350) */
#define P2_LS_LEAD_EVERY 0x20
#define P2_LS_LEAD_RESET 0x40
#define P2_LS_LEAD_LEAVE 0x80
#define P2_LS_TURN_HALF 0x20    /* h:335 */
#define P2_LS_TURN_MENU 0x10    /* h:338 */
#define P2_LS_START_BIT 0x08    /* START in a pad's first byte (h:373) */

#define P2_LS_KEEP 256          /* h:464 */
#ifdef P2_LS_TEST
/* the tests' account of the memory: every part of a block as it is handed out (its name, an element's size, how many) */
extern void (*p2_ls_take_note)(const char *part, size_t size, size_t count);
#define P2_LS_NOTE(part, size, count) do { if (p2_ls_take_note) p2_ls_take_note(part, size, count); } while (0)
#else
#define P2_LS_NOTE(part, size, count) do { } while (0)
#endif
#define P2_LS_UPK 5             /* h:462 */
#define P2_LS_QUEUE 8           /* h:323 */
#define P2_LS_QUEUE2 32         /* h:324 */
#define P2_LS_DELAY_MIN 2       /* h:442 */

uint8_t p2_ls_chk(const uint8_t *d, size_t n);

/* Packets down to the console; each returns its length. `out` holds P2_LS_PKT_MAX bytes. */
size_t p2_ls_rate(uint8_t *out, uint32_t frame, int runs);
size_t p2_ls_reset(uint8_t *out);
size_t p2_ls_local(uint8_t *out, uint32_t to, uint32_t n, int seat);
size_t p2_ls_span(uint8_t *out, uint32_t frame, int n);
size_t p2_ls_down(uint8_t *out, uint32_t frame, const uint8_t *prev, const uint8_t *cur, int seats, int width);
/* A packet that ends in A9 gets a 00 after it (h:3895). Returns the new length. */
size_t p2_ls_pad_reset(uint8_t *pkt, size_t n);

/* A pad as the game takes it (h:3942), in place. */
void p2_ls_pad(uint8_t *pad, int width);
int p2_ls_pad_is_sync(const uint8_t *pad, int width);       /* every byte FF */
int p2_ls_pad_is_absent(const uint8_t *pad, int width);     /* FF .. FE */
void p2_ls_pad_absent(uint8_t *pad, int width);
void p2_ls_pad_sync(uint8_t *pad, int width);

uint32_t p2_ls_start_seed(int seats, int width);
uint32_t p2_ls_session_seed(uint32_t sid);
int p2_ls_local_window(double rate);

/* Rates and counts (h:385-432). */
int p2_ls_margin(double fps);
double p2_ls_step_rate(double fps);
int p2_ls_rate_near(double a, double b);
double p2_ls_rate_up(double fps);
int p2_ls_runs(double seconds, double rate);
/* ask < 0: none. */
int p2_ls_hold_runs(double secs, double rate, double rate0, int ask, int cap);

/* At most `rate` a second, `most` saved up (h:4156). */
typedef struct {
    double rate, most, t, left;
} p2_ls_bucket_t;
void p2_ls_bucket_init(p2_ls_bucket_t *b, double rate, double most, double now);
int p2_ls_bucket_fill(p2_ls_bucket_t *b, double now);
int p2_ls_bucket_take(p2_ls_bucket_t *b, double now);

/* An up packet (h:3918). lead < 0: the packet has none; hist: the pads of the two runs before (A3). */
typedef struct {
    uint8_t run8, info, has_hist;
    int16_t lead;
    uint8_t pad[P2_LS_W_MAX];
    uint8_t hist[2][P2_LS_W_MAX];
} p2_ls_up_t;

/* The console's byte stream into up packets (h:4027). */
typedef struct {
    uint8_t width, v2, n;
    uint32_t bad;
    uint8_t buf[4 + 3 * P2_LS_W_MAX + 1];
} p2_ls_upp_t;
typedef void (*p2_ls_up_fn)(void *ctx, const p2_ls_up_t *up);
void p2_ls_upp_init(p2_ls_upp_t *p, int width);
/* Every packet the bytes complete goes to fn (NULL: none, only the state moves). */
void p2_ls_upp_feed(p2_ls_upp_t *p, const uint8_t *data, size_t n, p2_ls_up_fn fn, void *ctx);

/* The console's freeze report (h:811): 1 when the bytes were nothing but one's. */
typedef struct {
    uint8_t n, seen;
    uint8_t buf[56];
    uint32_t last[5];           /* run, pc, sr, pr, word of the newest checked report */
} p2_ls_stuck_t;
int p2_ls_stuck_take(p2_ls_stuck_t *s, const uint8_t *data, size_t n);

/* SHA-1, for the digest of the bundles every helper logs (h:4963). */
typedef struct {
    uint32_t h[5];
    uint64_t len;
    uint8_t buf[64];
} p2_ls_sha1_t;
void p2_ls_sha1_init(p2_ls_sha1_t *s);
void p2_ls_sha1_update(p2_ls_sha1_t *s, const uint8_t *d, size_t n);
/* The digest so far (the state is not ended: more may follow). */
void p2_ls_sha1_peek(const p2_ls_sha1_t *s, uint8_t out[20]);

#endif
