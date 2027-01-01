/* SPDX-License-Identifier: GPL-3.0-only
 * Based on SATURNET by shurBAYO (Los SaturninoS): controller port 2 link, modem firmware and game patches.
 * SATURNET - Copyright (C) 2026 shurBAYO. This file: Aether WiFi Adapter, 2026.
 *
 * See aw_modem.h. "m:NN" names the line of SATURNET 0.7.1's modem.h a rule comes from, "r:NN" of its red.h.
 * tests/test_modem.cpp runs that modem.h itself beside this file and compares every byte. */
#include "aw_modem.h"
#include <string.h>

#if !defined(AW_MODEM_BARRIER) && defined(__XTENSA__)
#define AW_MODEM_BARRIER() __asm__ __volatile__("memw")   /* the chip: the port core and the network task */
#endif
#ifndef AW_MODEM_BARRIER
#define AW_MODEM_BARRIER() ((void)0)
#endif

/* ---- the two call queues: one side fills, the other empties (m:23-30) */
typedef char waits_reach_the_queues[(AW_MODEM_QUEUE_DOWN <= 1 << (AW_MODEM_WAITS - 1) && AW_MODEM_QUEUE_UP <= AW_MODEM_QUEUE_DOWN) ? 1 : -1];
static unsigned q_held(const aw_modem_q_t *q) { return (unsigned)(q->in - q->out); }
typedef char aw_modem_down_is_a_power_of_two[(AW_MODEM_QUEUE_DOWN & (AW_MODEM_QUEUE_DOWN - 1)) == 0 ? 1 : -1];
typedef char aw_modem_up_is_a_power_of_two[(AW_MODEM_QUEUE_UP & (AW_MODEM_QUEUE_UP - 1)) == 0 ? 1 : -1];
#define DOWN(m) &(m)->to_console, (m)->down_buf, AW_MODEM_QUEUE_DOWN
#define UP(m)   &(m)->to_net, (m)->up_buf, AW_MODEM_QUEUE_UP
static unsigned q_room(const aw_modem_q_t *q, const uint8_t *b, unsigned size) { (void)b; return size - q_held(q); }
static void q_put(aw_modem_q_t *q, uint8_t *b, unsigned size, uint8_t c)
{
    b[q->in % size] = c;
    AW_MODEM_BARRIER();
    q->in = q->in + 1;
    if (q_held(q) > q->high) {
        q->high = q_held(q);
    }
}
static uint8_t q_get(aw_modem_q_t *q, const uint8_t *b, unsigned size)
{
    uint8_t c = b[q->out % size];

    AW_MODEM_BARRIER();
    q->out = q->out + 1;
    return c;
}

/* ---- words for the console (m:37-38): the ring is written without a check for room, as upstream's */
static void say(aw_modem_t *m, const char *s)
{
    while (*s) {
        m->reply[m->reply_in] = (uint8_t)*s++;
        m->reply_in = (uint16_t)((m->reply_in + 1u) % AW_MODEM_REPLY);
    }
}
static void result(aw_modem_t *m, const char *s)
{
    say(m, "\r\n");
    say(m, s);
    say(m, "\r\n");
}

/* m:42: the call's state is gone; a call that is up is to be ended by the network side */
static void finish(aw_modem_t *m, uint8_t by)
{
    m->carrier = 0;
    m->ringing = 0;
    m->data = 0;
    m->plus = 0;
    if (m->placing) {                               /* AS_TUNNEL before the match: the dial goes with the call */
        m->placing = 0;
        m->dialled = 0;
    }
    if (m->link == AW_MODEM_UP) {
        if (!m->hang) {
            m->hang_by = by;
        }
        m->hang = 1;
    }
}

static int starts(const char *l, const char *w) { return strncmp(l, w, strlen(w)) == 0; }
/* as String::indexOf(w) > 0: found, and not at the very start */
static int has_later(const char *l, const char *w)
{
    const char *p = strstr(l, w);

    return p != NULL && p != l;
}

/* m:44-65. l: upper case, starts at the first AT, n characters */
/* How much of a dialled text stands before its number: a digit for an outside line and commas for its pause, or a code against call
 * waiting. Cut only where a #...# follows the last comma, or #0NN# / #1NN# ends the text; any other text is a number as it is. */
static int prefix(const char *t)
{
    const char *c = strrchr(t, ','), *e;
    size_t n = strlen(t);

    if (c != NULL && c[1] == '#') {
        return (int)(c + 1 - t);
    }
    if (n <= 5) {
        return 0;
    }
    e = t + n - 5;
    return e[0] == '#' && (e[1] == '0' || e[1] == '1') && strspn(e + 2, "0123456789") == 2 && e[4] == '#' ? (int)(e - t) : 0;
}

/* AT%U?, AT%U=1, AT%U=R, AT%U=L (ours; SATURNET says OK to each). 0: another line */
static int offer(aw_modem_t *m, const char *l, int n)
{
    int call = m->carrier || m->link == AW_MODEM_UP, ok = 0;
    char w[24] = "%U:0";

    if (!starts(l, "AT%U") || !((n == 5 && l[4] == '?') || (n == 6 && l[4] == '=' && strchr("1RL", l[5]) != NULL))) {
        return 0;
    }
    if (l[4] == '?') {
        uint8_t is = m->upd_later ? AW_MODEM_U_NONE : m->upd_ask == 1 ? AW_MODEM_U_RUNS : m->upd;
        unsigned v = is == AW_MODEM_U_RUNS && m->upd != AW_MODEM_U_RUNS ? 0 : m->upd_n;
        char *p = w + 4;

        w[3] = (char)('0' + is);
        if (is != AW_MODEM_U_NONE) {
            *p++ = ',';
        }
        if (is == AW_MODEM_U_READY || is == AW_MODEM_U_DONE) {
            strcpy(p, m->upd_ver);
        } else if (is != AW_MODEM_U_NONE) {
            if (v >= 100) {
                *p++ = (char)('0' + v / 100 % 10);
            }
            if (v >= 10) {
                *p++ = (char)('0' + v / 10 % 10);
            }
            *p++ = (char)('0' + v % 10);
            *p = 0;
        }
        result(m, w);
        ok = 1;
    } else if (l[5] == 'L') {
        m->upd_later = 1;
        ok = 1;
    } else if (l[5] == '1' && !call && (m->upd == AW_MODEM_U_READY || m->upd == AW_MODEM_U_RUNS || m->upd == AW_MODEM_U_FAILED)) {
        if (m->upd != AW_MODEM_U_RUNS) {
            m->upd_ask = 1;
        }
        ok = 1;
    } else if (l[5] == 'R' && !call && m->upd == AW_MODEM_U_DONE) {
        m->upd_ask = 2;
        ok = 1;
    }
    result(m, ok ? "OK" : "ERROR");
    return 1;
}

/* AT%I?, AT%B?, AT%B=, AT%BP?: aw_back.h answers. 0: another line */
static void back_say(void *m, const char *s) { say((aw_modem_t *)m, s); }
static int back(aw_modem_t *m, const char *l)
{
    if (m->back_line == NULL || (!starts(l, "AT%I") && !starts(l, "AT%B"))) {
        return 0;
    }
    if ((unsigned)(m->reply_in + AW_MODEM_REPLY - m->reply_out) % AW_MODEM_REPLY + 360u >= AW_MODEM_REPLY) {    /* AW_BACK_SAY: the ring has no check */
        result(m, "ERROR");                         /* it asks on before it has read */
        return 1;
    }
    return m->back_line(m->back, l, m->carrier || m->link == AW_MODEM_UP, back_say, m);
}

static void command(aw_modem_t *m, uint32_t now_ms, const char *l, int n)
{
    int d = -1;

    m->lines++;
    if (offer(m, l, n) || back(m, l)) {
        return;
    }
    if (starts(l, "AT%K?") || (starts(l, "AT%K=") && n > 5 && n - 5 < (int)sizeof(m->kept))) {     /* ours; SATURNET says OK, or dials if the text has a D and a digit: ask first */
        char w[1 + sizeof(m->kept)] = "K";

        if (l[4] == '=') {
            memcpy(m->kept, l + 5, (size_t)(n - 5));
            m->kept[n - 5] = 0;
            AW_MODEM_BARRIER();
            m->kept_new = 1;
        }
        strcpy(w + 1, m->kept);
        result(m, w);
        return;
    }
    /* a dial: D, DT or DP and then a digit, #, * or a comma; the D of &D is not one (m:46-50) */
    for (int i = 2; i + 1 < n && d < 0; i++) {
        if (l[i] == 'D' && l[i - 1] != '&') {
            int k = i + 1;

            if (l[k] == 'T' || l[k] == 'P') {
                k++;
            }
            while ((m->quirks & AW_MODEM_Q_DIAL_SPACE) && l[k] == ' ') {
                k++;
            }
            if (k < n && strchr("0123456789#*,", l[k]) != NULL) {
                d = k;
            }
        }
    }
    if (d > 0) {                                    /* m:51-58: no word now; the result comes later */
        d += (m->quirks & AW_MODEM_Q_PREFIX) ? prefix(l + d) : 0;
        size_t len = strlen(l + d);

        if (len > AW_MODEM_NUMBER - 1u) {
            len = AW_MODEM_NUMBER - 1u;
        }
        memcpy(m->number, l + d, len);
        m->number[len] = 0;
        m->dial_ms = now_ms;
        m->done = 0;
        m->dialled = 1;
        AW_MODEM_BARRIER();
        m->calls = m->calls + 1;
        m->dials++;
        if (m->quirks & AW_MODEM_Q_E0_WITH_DIAL) {  /* at_modem.py: settings left to right, then the dial */
            for (int i = 2; i + 1 < d; i++) {
                if (l[i] == 'E' && (l[i + 1] == '0' || l[i + 1] == '1')) {
                    m->echo = (uint8_t)(l[i + 1] == '1');
                }
            }
        }
        if (m->mode == AW_MODEM_AS_TUNNEL) {        /* mister_netlink.py _run: begin_call, CONNECT, then the match */
            m->placing = 1;
            m->data = m->carrier = 1;
            m->plus = 0;
            m->to_net.out = m->to_net.in;
            m->connects++;
            result(m, "CONNECT");
        }
        return;
    }
    if (starts(l, "ATA") && m->ringing && m->link == AW_MODEM_UP) {   /* m:60 */
        m->ringing = 0;
        m->data = m->carrier = 1;
        m->plus = 0;
        m->connects++;
        result(m, (m->quirks & AW_MODEM_Q_PLAIN_CONNECT) ? "CONNECT" : "CONNECT 14400");
        return;
    }
    if (starts(l, "AT%W") && n == 5 && l[4] >= '0' && l[4] <= '4') {     /* ours; SATURNET says OK to it */
        char w[3] = {'W', l[4], 0};

        m->settle = (uint8_t)(l[4] - '0');
        result(m, w);
        return;
    }
    if (starts(l, "ATH") || starts(l, "ATZ")) {     /* m:61 */
        finish(m, AW_MODEM_HANG_COMMAND);
    }
    if (has_later(l, "E0")) {                       /* m:62-63 */
        m->echo = 0;
    }
    if (has_later(l, "E1")) {
        m->echo = 1;
    }
    result(m, "OK");                                /* m:64: every other line, known or not */
}

void aw_modem_init(aw_modem_t *m)
{
    memset(m, 0, sizeof(*m));
    m->echo = 1;                                    /* m:11 */
    m->quirks = AW_MODEM_Q_DIAL_SPACE | AW_MODEM_Q_PREFIX;
    m->settle = 4;                                  /* AW_WIRE_SETTLE_US */
}

void aw_modem_rx(aw_modem_t *m, uint32_t now_ms, uint8_t c)
{
    if (m->data) {                                  /* m:68-73: a call's byte */
        if (q_room(UP(m))) {
            q_put(UP(m), c);
        } else {
            m->to_net_dropped++;
        }
        m->plus = (uint8_t)(c == '+' ? (m->plus < 255 ? m->plus + 1 : 255) : 0);
        m->last_rx_ms = now_ms;
        return;
    }
    if (m->dialled) {                               /* m:74: typing during a dial ends it */
        m->dialled = 0;
        m->no_carriers++;
        result(m, "NO CARRIER");
    }
    if (m->echo) {                                  /* m:75 */
        char e[2] = {(char)c, 0};

        say(m, e);
    }
    if (c == '\r') {                                /* m:76-80 */
        char *at;

        for (int i = 0; i < m->line_n; i++) {
            if (m->line[i] >= 'a' && m->line[i] <= 'z') {
                m->line[i] = (char)(m->line[i] - 32);
            }
        }
        m->line[m->line_n] = 0;
        at = strstr(m->line, "AT");
        if (at != NULL) {
            command(m, now_ms, at, (int)strlen(at));
        }
        m->line_n = 0;
    } else if (c == 8) {                            /* m:81 */
        if (m->line_n) {
            m->line_n--;
        }
    } else if (c > 31 && m->line_n < AW_MODEM_LINE) { /* m:82 */
        m->line[m->line_n++] = (char)c;
    }
}

/* At every visit, before it takes its piece: one count each way, no loop. AW_NO_WAITS leaves it out, to measure what it costs. */
static inline void visit(aw_modem_t *m)
{
#ifndef AW_NO_WAITS
    uint32_t down = m->to_console.in - m->to_console.out, up = m->to_net.in - m->to_net.out;

    m->waits[0][down ? 32u - (unsigned)__builtin_clz(down) : 0u]++;     /* never more than the queue: 2048 is place 12 */
    m->waits[1][up ? 32u - (unsigned)__builtin_clz(up) : 0u]++;
#else
    (void)m;
#endif
}

void aw_modem_tick(aw_modem_t *m, uint32_t now_ms)
{
    visit(m);
    if (m->dialled && m->link == AW_MODEM_UP && aw_modem_waits(m)) {      /* m:86: the waiting side rings */
        m->dialled = 0;
        m->rings++;
        if (!m->placing) {
            m->ringing = 1;
            result(m, "RING");
        } else {                                    /* the tunnel's two writes, in the call */
            m->placing = 0;
            say(m, "RING\r\nCONNECT\r\n");
        }
    }
    if (m->ringing && m->link != AW_MODEM_UP) {                           /* m:87 */
        m->ringing = 0;
        m->no_carriers++;
        result(m, "NO CARRIER");
    }
    if (m->dialled && m->link == AW_MODEM_UP) {                           /* m:88: the asking side connects */
        m->dialled = 0;
        if (m->placing) {                           /* it has its CONNECT since the dial */
            m->placing = 0;
        } else {
            m->data = m->carrier = 1;
            m->plus = 0;
            m->connects++;
            result(m, (m->quirks & AW_MODEM_Q_PLAIN_CONNECT) ? "CONNECT" : "CONNECT 14400");
        }
    }
    if (m->carrier && !m->placing && m->link != AW_MODEM_UP && !q_held(&m->to_console)) { /* m:89: the far side ended it */
        finish(m, AW_MODEM_HANG_COMMAND);
        m->no_carriers++;
        result(m, "NO CARRIER");
    }
    if (m->data && m->plus == 3 && now_ms - m->last_rx_ms > AW_MODEM_PLUS_QUIET_MS) { /* m:90 */
        m->data = 0;
        m->plus = 0;
        if (m->placing) {                           /* left before the match: no other word follows */
            finish(m, AW_MODEM_HANG_COMMAND);
        }
        result(m, "OK");
    }
    if (m->dialled && (m->done || now_ms - m->dial_ms > (m->held ? AW_MODEM_HELD_MS : (aw_modem_waits(m) ? 2u : 1u) * AW_MODEM_NO_PEER_MS))) { /* m:91 */
        if (m->placing) {
            finish(m, AW_MODEM_HANG_COMMAND);
        }
        m->dialled = 0;
        m->no_carriers++;
        result(m, "NO CARRIER");
    }
}

unsigned aw_modem_take(aw_modem_t *m, uint8_t *out, unsigned cap)
{
    unsigned n = 0;

    if (m->reply_out != m->reply_in) {              /* m:92-94 */
        while (n < cap && m->reply_out != m->reply_in) {
            out[n++] = m->reply[m->reply_out];
            m->reply_out = (uint16_t)((m->reply_out + 1u) % AW_MODEM_REPLY);
        }
    } else if (m->data) {                           /* m:95-97 */
        while (n < cap && q_held(&m->to_console)) {
            out[n++] = q_get(DOWN(m));
        }
    }
    return n;
}

void aw_modem_fresh(aw_modem_t *m)                  /* m:121-126 */
{
    m->carrier = 0;
    m->echo = 1;
    m->reply_in = m->reply_out = 0;
    m->line_n = 0;
    m->dialled = 0;
    finish(m, AW_MODEM_HANG_FRESH);
}

void aw_modem_console_dropped(aw_modem_t *m)        /* m:134 */
{
    if (m->carrier) {
        finish(m, AW_MODEM_HANG_DROPPED);
    }
}

int aw_modem_carrier(const aw_modem_t *m) { return m->carrier; }

int aw_modem_waits(const aw_modem_t *m)             /* r:156 */
{
    const char *n = m->number;

    return !strcmp(n, "0") || !strcmp(n, "00") || !strcmp(n, "000") || (n[0] == '#' && n[1] == '0' && strlen(n) == 5);
}

void aw_modem_net_up(aw_modem_t *m)                 /* r:123-125, r:171-173 */
{
    m->to_console.out = m->to_console.in;
    if (!(m->placing && !aw_modem_waits(m))) {      /* the asking side keeps what it sent since its CONNECT */
        m->to_net.out = m->to_net.in;
    }
    m->hang = 0;
    m->link = AW_MODEM_UP;
}

int aw_modem_net_cut(aw_modem_t *m)                 /* r:148-150 */
{
    int mine = m->hang;

    m->link = AW_MODEM_CUT;
    return mine;
}

void aw_modem_net_done(aw_modem_t *m) { m->done = 1; } /* r:292 */

unsigned aw_modem_net_room(const aw_modem_t *m) { return q_room(DOWN(m)); }

unsigned aw_modem_net_put(aw_modem_t *m, const uint8_t *d, unsigned n)
{
    unsigned k = 0;

    while (k < n && q_room(DOWN(m))) {
        q_put(DOWN(m), d[k++]);
    }
    m->to_console_dropped += n - k;
    return k;
}

unsigned aw_modem_net_get(aw_modem_t *m, uint8_t *out, unsigned cap)
{
    unsigned k = 0;

    while (k < cap && q_held(&m->to_net)) {
        out[k++] = q_get(UP(m));
    }
    return k;
}
