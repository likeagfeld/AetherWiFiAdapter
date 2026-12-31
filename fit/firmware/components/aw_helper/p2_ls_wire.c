/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the lockstep game's bytes and small rules (see p2_ls_wire.h). */
#include <math.h>
#include <string.h>
#include "p2_ls_wire.h"

#ifdef P2_LS_TEST
void (*p2_ls_take_note)(const char *part, size_t size, size_t count);
#endif
#include "p2_crypto.h"

uint8_t p2_ls_chk(const uint8_t *d, size_t n)
{
    unsigned c = 0x5A;
    for (size_t i = 0; i < n; i++) c = (((c << 1) | (c >> 7)) & 0xFF) ^ d[i];
    return (uint8_t)c;
}

static size_t closed(uint8_t *out, uint8_t sync, size_t body)
{
    out[0] = sync;
    out[1 + body] = p2_ls_chk(out + 1, body);
    return body + 2;
}

size_t p2_ls_rate(uint8_t *out, uint32_t frame, int runs)
{
    out[1] = (uint8_t)frame;
    out[2] = (uint8_t)runs;
    return closed(out, P2_LS_RATE, 2);
}

size_t p2_ls_reset(uint8_t *out)
{
    out[1] = 'R';
    out[2] = 'S';
    return closed(out, P2_LS_RESET, 2);
}

size_t p2_ls_local(uint8_t *out, uint32_t to, uint32_t n, int seat)
{
    out[1] = (uint8_t)to;
    out[2] = (uint8_t)(n < 255 ? n : 255);
    out[3] = (uint8_t)seat;
    return closed(out, P2_LS_LOCAL, 3);
}

size_t p2_ls_span(uint8_t *out, uint32_t frame, int n)
{
    out[1] = (uint8_t)frame;
    out[2] = (uint8_t)n;
    return closed(out, P2_LS_SPAN, 2);
}

size_t p2_ls_down(uint8_t *out, uint32_t frame, const uint8_t *prev, const uint8_t *cur, int seats, int width)
{
    unsigned mask = 0;
    size_t k = seats > 8 ? 4 : 3;       /* the pads start here */
    for (int i = 0; i < seats; i++) {
        if (memcmp(prev + i * width, cur + i * width, (size_t)width)) {
            mask |= 1u << i;
            memcpy(out + k, cur + i * width, (size_t)width);
            k += (size_t)width;
        }
    }
    out[1] = (uint8_t)frame;
    out[2] = (uint8_t)mask;
    if (seats > 8) out[3] = (uint8_t)(mask >> 8);
    return closed(out, P2_LS_SYNC, k - 1);
}

size_t p2_ls_pad_reset(uint8_t *pkt, size_t n)
{
    if (n && pkt[n - 1] == P2_LS_RESET) pkt[n++] = 0;
    return n;
}

void p2_ls_pad(uint8_t *pad, int width)
{
    if (width == 1 && (pad[0] & 0xF0) == 0xF0 && pad[0] != 0xFF) pad[0] &= 0x3F;
}

int p2_ls_pad_is_sync(const uint8_t *pad, int width)
{
    for (int i = 0; i < width; i++) if (pad[i] != 0xFF) return 0;
    return 1;
}

int p2_ls_pad_is_absent(const uint8_t *pad, int width)
{
    for (int i = 0; i + 1 < width; i++) if (pad[i] != 0xFF) return 0;
    return pad[width - 1] == 0xFE;
}

void p2_ls_pad_sync(uint8_t *pad, int width)
{
    memset(pad, 0xFF, (size_t)width);
}

void p2_ls_pad_absent(uint8_t *pad, int width)
{
    memset(pad, 0xFF, (size_t)width);
    pad[width - 1] = 0xFE;
}

uint32_t p2_ls_start_seed(int seats, int width)
{
    return 0x4C53u << 16 | (uint32_t)seats << 8 | (uint32_t)width;     /* LS_MAGIC, h:316 */
}

uint32_t p2_ls_session_seed(uint32_t sid)
{
    uint8_t b[4] = {(uint8_t)(sid >> 24), (uint8_t)(sid >> 16), (uint8_t)(sid >> 8), (uint8_t)sid};
    uint32_t c = p2_crc32(b, 4, 0);
    return c ? c : 1;
}

int p2_ls_local_window(double rate)
{
    int n = (int)ceil(0.4 * rate);      /* LS_LOCAL_S, h:331 */
    return n < 8 ? 8 : n > 24 ? 24 : n; /* LS_LOCAL_RUNS, h:332 */
}

int p2_ls_margin(double fps)
{
    if (fps <= 0) return 3;             /* LS_DELAY_MARGIN, h:381 */
    return (int)ceil(3 * (fps < 60.0 ? fps : 60.0) / 60.0 - 1e-9);
}

double p2_ls_step_rate(double fps)
{
    static const double snap[3] = {60.0, 30.0, 20.0};
    if (fps <= 0) return 60.0;
    for (int i = 0; i < 3; i++) if (fabs(fps - snap[i]) <= 0.08 * snap[i]) return snap[i];    /* LS_RATE_SNAP, h:394 */
    return fps < 15.0 ? 15.0 : fps > 60.0 ? 60.0 : fps;                                        /* LS_RATE_FPS, h:393 */
}

int p2_ls_rate_near(double a, double b)
{
    return fabs(a - b) <= 0.15 * (a > b ? a : b);       /* LS_RATE_NEAR, h:395 */
}

double p2_ls_rate_up(double fps)
{
    return fps > 30.0 * (1 + 0.08) ? 60.0 : fps > 20.0 * (1 + 0.08) ? 30.0 : 20.0;
}

int p2_ls_runs(double seconds, double rate)
{
    int n = (int)nearbyint(seconds * rate);     /* Python's round(): halves go to the even one */
    return n < 1 ? 1 : n;
}

int p2_ls_hold_runs(double secs, double rate, double rate0, int ask, int cap)
{
    int want = (int)ceil(secs * rate - 1e-9);
    if (rate > rate0 && ask >= 0 && ask < want) want = ask;
    if (want < P2_LS_DELAY_MIN) want = P2_LS_DELAY_MIN;
    if (cap < P2_LS_DELAY_MIN) cap = P2_LS_DELAY_MIN;
    return want < cap ? want : cap;
}

void p2_ls_bucket_init(p2_ls_bucket_t *b, double rate, double most, double now)
{
    b->rate = rate;
    b->most = most;
    b->t = now;
    b->left = most;
}

int p2_ls_bucket_fill(p2_ls_bucket_t *b, double now)
{
    double d = now - b->t, v;
    if (d < 0.0) d = 0.0;
    v = b->left + d * b->rate;
    b->left = b->most < v ? b->most : v;
    b->t = now;
    return (int)b->left;
}

int p2_ls_bucket_take(p2_ls_bucket_t *b, double now)
{
    int ok = p2_ls_bucket_fill(b, now) >= 1;
    b->left -= ok;
    return ok;
}

void p2_ls_upp_init(p2_ls_upp_t *p, int width)
{
    memset(p, 0, sizeof *p);
    p->width = (uint8_t)width;
}

static int is_up_sync(uint8_t b)
{
    return b == P2_LS_SYNC || b == P2_LS_UPSYNC2 || b == P2_LS_UPSYNC3 || b == P2_LS_UPLOCAL;
}

/* What the bytes held make: packets out, bytes that begin none dropped (h:4040-4062). */
static void upp_run(p2_ls_upp_t *p, p2_ls_up_fn fn, void *ctx)
{
    for (;;) {
        unsigned i = 0, w = p->width, v3, pads, n;
        while (i < p->n && !is_up_sync(p->buf[i])) i++;
        if (i) {
            p->n = (uint8_t)(p->n - i);
            memmove(p->buf, p->buf + i, p->n);
        }
        if (!p->n) return;
        v3 = p->buf[0] == P2_LS_UPSYNC3 || p->buf[0] == P2_LS_UPLOCAL;
        pads = p->buf[0] == P2_LS_UPLOCAL ? 3 : 1;
        n = 4 + pads * w + v3;
        if (p->n < n) return;
        if (p2_ls_chk(p->buf + 1, n - 2) == p->buf[n - 1]) {
            if (p->buf[0] != P2_LS_SYNC) p->v2 = 1;
            if (fn) {
                p2_ls_up_t up;
                memset(&up, 0, sizeof up);
                up.run8 = p->buf[1];
                memcpy(up.pad, p->buf + 2, w);
                up.info = p->buf[n - 2 - v3];
                up.lead = v3 ? (int16_t)p->buf[n - 2] : (int16_t)-1;
                if (pads == 3) {
                    up.has_hist = 1;
                    memcpy(up.hist[0], p->buf + 2 + w, w);
                    memcpy(up.hist[1], p->buf + 2 + 2 * w, w);
                }
                fn(ctx, &up);
            }
            p->n = (uint8_t)(p->n - n);
            memmove(p->buf, p->buf + n, p->n);
        } else {
            p->bad++;
            p->n--;
            memmove(p->buf, p->buf + 1, p->n);
        }
    }
}

void p2_ls_upp_feed(p2_ls_upp_t *p, const uint8_t *data, size_t n, p2_ls_up_fn fn, void *ctx)
{
    /* a byte at a time: what is held is always the start of one packet not yet whole, so it never outgrows buf */
    for (size_t i = 0; i < n; i++) {
        if (!p->n && !is_up_sync(data[i])) continue;
        p->buf[p->n++] = data[i];
        upp_run(p, fn, ctx);
    }
}

static int is_hex(uint8_t b)
{
    return (b >= '0' && b <= '9') || (b >= 'A' && b <= 'F');
}

static unsigned hex_of(const uint8_t *p, int n)
{
    unsigned v = 0;
    for (int i = 0; i < n; i++) v = v << 4 | (unsigned)(p[i] <= '9' ? p[i] - '0' : p[i] - 'A' + 10);
    return v;
}

int p2_ls_stuck_take(p2_ls_stuck_t *s, const uint8_t *data, size_t n)
{
    /* "IGR4" then five times " xxxxxxxx", then " xx\r\n": 54 bytes (h:816) */
    int only = 1;
    for (size_t i = 0; i < n; i++) {
        uint8_t b = data[i];
        unsigned k = s->n;
        int ok;
        if (k < 4) ok = b == "IGR4"[k];
        else if (k < 49) ok = (k - 4) % 9 == 0 ? b == ' ' : is_hex(b);
        else if (k == 49) ok = b == ' ';
        else if (k < 52) ok = is_hex(b);
        else ok = b == (k == 52 ? '\r' : '\n');
        if (!ok) {
            s->n = 0;
            if (b != 'I') {
                only = 0;
                continue;
            }
        }
        s->buf[s->n++] = b;
        if (s->n == 54) {
            unsigned sum = 0;
            for (int j = 0; j < 49; j++) sum += s->buf[j];
            if ((sum & 0xFF) == hex_of(s->buf + 50, 2)) {
                for (int j = 0; j < 5; j++) s->last[j] = hex_of(s->buf + 5 + 9 * j, 8);
                if (s->seen < 255) s->seen++;
            }
            s->n = 0;
        }
    }
    return only;
}

static uint32_t rol(uint32_t x, int n) { return x << n | x >> (32 - n); }

static void sha1_block(uint32_t h[5], const uint8_t *p)
{
    uint32_t w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (int i = 0; i < 80; i++) {
        uint32_t f, k, t;
        if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999u; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1u; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6u; }
        t = rol(a, 5) + f + e + k + w[i];
        e = d; d = c; c = rol(b, 30); b = a; a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

void p2_ls_sha1_init(p2_ls_sha1_t *s)
{
    s->h[0] = 0x67452301u; s->h[1] = 0xEFCDAB89u; s->h[2] = 0x98BADCFEu; s->h[3] = 0x10325476u; s->h[4] = 0xC3D2E1F0u;
    s->len = 0;
}

void p2_ls_sha1_update(p2_ls_sha1_t *s, const uint8_t *d, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        s->buf[s->len++ & 63] = d[i];
        if (!(s->len & 63)) sha1_block(s->h, s->buf);
    }
}

void p2_ls_sha1_peek(const p2_ls_sha1_t *s, uint8_t out[20])
{
    uint32_t h[5];
    uint8_t blk[128];
    size_t k = (size_t)(s->len & 63), n = k < 56 ? 64 : 128;
    uint64_t bits = s->len * 8;
    memcpy(h, s->h, sizeof h);
    memset(blk, 0, sizeof blk);
    memcpy(blk, s->buf, k);
    blk[k] = 0x80;
    for (int i = 0; i < 8; i++) blk[n - 1 - i] = (uint8_t)(bits >> (8 * i));
    sha1_block(h, blk);
    if (n == 128) sha1_block(h, blk + 64);
    for (int i = 0; i < 5; i++) {
        out[4 * i] = (uint8_t)(h[i] >> 24); out[4 * i + 1] = (uint8_t)(h[i] >> 16);
        out[4 * i + 2] = (uint8_t)(h[i] >> 8); out[4 * i + 3] = (uint8_t)h[i];
    }
}
