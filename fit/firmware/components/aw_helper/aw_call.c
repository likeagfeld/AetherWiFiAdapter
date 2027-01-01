/* SPDX-License-Identifier: GPL-3.0-only
 * Based on SATURNET by shurBAYO (Los SaturninoS): controller port 2 link, modem firmware and game patches.
 * SATURNET - Copyright (C) 2026 shurBAYO. This file: Aether WiFi Adapter, 2026.
 *
 * See aw_call.h. "r:NN" names the line of SATURNET 0.7.1's red.h a rule comes from. tests/test_net.cpp runs
 * that red.h itself beside this file in the same made-up world and compares everything the two do, to the
 * millisecond. Where upstream waits in a loop, this file leaves the step and comes back; the waits of 20 ms
 * (r:68, r:286) are kept as they are so that the two stay in step. */
#include "aw_call.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CTX (c->port.ctx)
static const char DS[] = "<dataSplit>", PS[] = "<packetSplit>";    /* r:162 */

static uint32_t now_of(aw_call_t *c) { return c->port.now_ms(CTX); }
static void tap(aw_call_t *c, int what, const uint8_t *d, unsigned n)
{
    if (c->tap != NULL) {
        c->tap(c->tap_ctx, what, d, n);
    }
}
static int is_digit(char ch) { return ch >= '0' && ch <= '9'; }

void aw_call_init(aw_call_t *c, const aw_call_port_t *port)
{
    memset(c, 0, sizeof(*c));
    c->port = *port;
    c->ping_last = -1;
}

/* ---- the pieces */
void aw_call_stun_request(uint8_t q[20], const uint32_t rnd[3])    /* r:38-39 */
{
    static const uint8_t head[8] = {0, 1, 0, 0, 0x21, 0x12, 0xA4, 0x42};

    memcpy(q, head, 8);
    memcpy(q + 8, rnd, 12);
}

int aw_call_stun_answer(const uint8_t q[20], const uint8_t *r, int n, char ip12[13], uint16_t *port) /* r:50-60 */
{
    if (n < 20 || r[0] != 1 || r[1] != 1 || memcmp(r + 4, q + 4, 16) != 0) {
        return 0;
    }
    for (int i = 20; i + 4 <= n;) {
        int type = r[i] << 8 | r[i + 1], l = r[i + 2] << 8 | r[i + 3];

        if ((type == 0x20 || type == 1) && l >= 8 && i + 12 <= n && r[i + 5] == 1) {
            const uint8_t *p = r + i + 6;
            int x = type == 0x20;

            if (port != NULL) {
                *port = (uint16_t)((p[0] << 8 | p[1]) ^ (x ? 0x2112 : 0));
            }
            if (ip12 != NULL) {
                snprintf(ip12, 13, "%03u%03u%03u%03u", (unsigned)(p[2] ^ (x ? 0x21 : 0)), (unsigned)(p[3] ^ (x ? 0x12 : 0)),
                         (unsigned)(p[4] ^ (x ? 0xA4 : 0)), (unsigned)(p[5] ^ (x ? 0x42 : 0)));
            }
            if (x) {
                break;
            }
        }
        i += 4 + ((l + 3) & ~3);
    }
    return 1;
}

/* r:82-98. "opponent ip_address": ["012034056078", "20002"]. A port of more than 5 digits is refused here;
 * upstream hands such a number to atoi, whose answer then depends on the C library. */
int aw_call_opponent(const char *body, uint8_t ip[4], uint16_t *port)
{
    const char *p = strstr(body, "opponent ip_address");
    char a[13];
    int n = 0, pn = 0;
    unsigned long v = 0;

    if (p == NULL) {
        return 0;
    }
    p += 19;
    while (*p && !is_digit(*p)) {
        p++;
    }
    while (is_digit(*p)) {
        if (n < 12) {
            a[n] = *p;
        }
        n++;
        p++;
    }
    while (*p && !is_digit(*p)) {
        p++;
    }
    while (is_digit(*p)) {
        v = v * 10 + (unsigned long)(*p - '0');
        pn++;
        p++;
        if (pn > 5) {
            return 0;
        }
    }
    if (n != 12 || !pn) {
        return 0;
    }
    for (int k = 0; k < 4; k++) {
        int o = (a[k * 3] - '0') * 100 + (a[k * 3 + 1] - '0') * 10 + a[k * 3 + 2] - '0';

        if (o > 255) {
            return 0;
        }
        ip[k] = (uint8_t)o;
    }
    *port = (uint16_t)v;
    return *port != 0;
}

int aw_call_direct(const char *number, uint8_t ip[4])              /* r:230-237 */
{
    unsigned p[4];
    int end = 0;

    /* the menu's "Direct IP dial like #127*0*0*1#": four numbers, as the tunnel program takes them; SATURNET knows only twelve digits */
    if (sscanf(number, "#%3u*%3u*%3u*%3u#%n", &p[0], &p[1], &p[2], &p[3], &end) == 4 && end && !number[end]) {
        for (int i = 0; i < 4; i++) {
            if (p[i] > 255) {
                return 0;
            }
            ip[i] = (uint8_t)p[i];
        }
        return 1;
    }
    char d[12];
    int k = 0;

    for (const char *p = number; *p; p++) {
        if (is_digit(*p)) {
            if (k == 12) {
                return 0;
            }
            d[k++] = *p;
        }
    }
    if (k != 12 || number[0] != '#') {
        return 0;
    }
    for (int i = 0; i < 4; i++) {
        int o = (d[i * 3] - '0') * 100 + (d[i * 3 + 1] - '0') * 10 + d[i * 3 + 2] - '0';

        if (o > 255) {
            return 0;
        }
        ip[i] = (uint8_t)o;
    }
    return 1;
}

int aw_call_game_server(const char *number)                        /* r:100-109: the one number of its list */
{
    char n[32];
    int k = 0;

    for (const char *p = number; *p && k < 31; p++) {
        if (is_digit(*p)) {
            n[k++] = *p;
        }
    }
    n[k] = 0;
    return strcmp(n, "0118983344") == 0;
}

uint8_t aw_call_room(const char *number)            /* #0NN# waits, #1NN# asks: the room NN, as eaudunord's tunnel program has it */
{
    const char *n = number;

    return n[0] == '#' && (n[1] == '0' || n[1] == '1') && is_digit(n[2]) && is_digit(n[3]) && n[4] == '#' && !n[5]
               ? (uint8_t)((n[2] - '0') * 10 + n[3] - '0') : (uint8_t)AW_CALL_NO_ROOM;
}
void aw_call_game_id(uint8_t room, char id[4])      /* always two characters: "01" */
{
    if (room > 99) {
        strcpy(id, AW_CALL_GAME_ID);
        return;
    }
    id[0] = (char)('0' + room / 10);
    id[1] = (char)('0' + room % 10);
    id[2] = 0;
}

/* the number the modem holds now is this call's: the same side, the same room */
static int same_call(const aw_call_t *c, const aw_modem_t *m)
{
    return aw_modem_waits(m) == c->waiting && aw_call_room(m->number) == c->room;
}

/* The waiting console is still there for it. SATURNET waits on when the console took its dial back or was told NO CARRIER (r:157), and
 * whoever asks then is connected to nobody. The same number dialled again within AW_CALL_GAVE_UP_MS keeps the place, with its full time. */
static int still_waits(aw_call_t *c, const aw_modem_t *m)
{
#if AW_CALL_GAVE_UP_MS
    if (m->dialled && m->calls != c->calls_done && same_call(c, m)) {
        c->calls_done = m->calls;
        c->wait_from_ms = now_of(c);
    }
    if (m->dialled) {
        c->gone = 0;
    } else if (!c->gone) {
        c->gone = 1;
        c->gone_ms = now_of(c);
    }
    return !c->gone || now_of(c) - c->gone_ms < AW_CALL_GAVE_UP_MS;
#else
    (void)c;
    (void)m;
    return 1;
#endif
}

/* ---- a call's end: r:290-294 */
static int finish(aw_call_t *c, aw_modem_t *m, uint8_t end)
{
    c->port.udp_close(CTX);
    c->end = end;
    c->ends++;
    if (c->leaving && end == AW_CALL_END_HUNG_UP) {
        c->how = AW_CALL_HOW_LEFT;
    }
    for (int i = 0; c->state == AW_CALL_GAME && i < c->hist_n; i++) {
        if (!c->hist[i].out) {
            c->never_out++;
        }
    }
    tap(c, AW_CALL_TAP_END, NULL, 0);
    if (c->leaving) {                                   /* the dial the modem holds now may be somebody else's */
        if (m->calls == c->calls_done) {
            aw_modem_net_done(m);
        }
        c->state = AW_CALL_IDLE;
        return c->state;
    }
#if AW_CALL_GAVE_UP_MS
    if (m->calls == c->calls_done) {    /* a dial that came meanwhile is a call of its own: it is not told NO CARRIER for this one */
        aw_modem_net_done(m);
    }
#else                                   /* as SATURNET, for the comparison with it */
    aw_modem_net_done(m);
    if (same_call(c, m)) {              /* what the game dialled again meanwhile was the same call */
        c->calls_done = m->calls;
    }
#endif
    c->state = AW_CALL_IDLE;
    c->wake_ms = now_of(c) + 20;
    return c->state;
}

/* ---- STUN: r:36-64. begin: 0 when it cannot even be asked */
static int stun_begin(aw_call_t *c)
{
    uint32_t rnd[3];

    if (!c->stun_known) {
        if (!c->port.resolve_stun(CTX, c->stun_ip)) {
            return 0;
        }
        c->stun_known = 1;
    }
    for (int i = 0; i < 3; i++) {
        rnd[i] = c->port.random(CTX);
    }
    aw_call_stun_request(c->q, rnd);
    while (c->port.udp_recv(CTX, c->scratch, 256) > 0) {   /* what was left from before */
    }
    (void)c->port.udp_send(CTX, c->stun_ip, AW_CALL_STUN_PORT, c->q, 20);
    c->stun_ms = now_of(c);
    return 1;
}
/* 1: answered; 0: not yet; -1: a second went by */
static int stun_poll(aw_call_t *c, int keep)
{
    for (;;) {
        int n;

        if (now_of(c) - c->stun_ms >= 1000) {
            return -1;
        }
        n = c->port.udp_recv(CTX, c->scratch, 256);
        if (n <= 0) {
            return 0;
        }
        if (aw_call_stun_answer(c->q, c->scratch, n, keep ? c->ip_try : NULL, keep ? &c->port_try : NULL)) {
            return 1;
        }
    }
}

/* ---- one question to the matchmaker: r:66-80. 0: not yet (its 3 seconds); else the status, the body in scratch */
static int ask(aw_call_t *c, const char *action, int with_port, int *status)
{
    char q[112];
    uint32_t now = now_of(c);
    char id[4];

    if ((int32_t)(now - c->wake_ms) < 0) {
        return 0;
    }
    if (c->asked && now - c->asked_ms < AW_CALL_ASK_EVERY_MS) {
        c->wake_ms = now + 20;
        return 0;
    }
    aw_call_game_id(c->room, id);
    if (with_port) {
        snprintf(q, sizeof(q), "action=%s&gameID=%s&client_ip=%s&port=%d", action, id, c->ip12, (int)c->my_port);
    } else {
        snprintf(q, sizeof(q), "action=%s&gameID=%s&client_ip=%s", action, id, c->ip12);
    }
    c->scratch[0] = 0;
    *status = c->port.ask(CTX, q, (char *)c->scratch, AW_CALL_SCRATCH);
    if (*status <= 0) {
        c->scratch[0] = 0;
    }
    c->scratch[AW_CALL_SCRATCH - 1] = 0;
    c->asked_ms = now_of(c);
    c->asked = 1;
    tap(c, AW_CALL_TAP_ANSWER, (const uint8_t *)action, *status > 0 ? (unsigned)*status : 0u);
    return 1;
}
static void to_ask(aw_call_t *c, uint8_t state)
{
    c->state = state;
    c->wake_ms = now_of(c);
}

/* ---- the game: r:165-226 */
static int game_send(aw_call_t *c, const uint8_t *d, int n)     /* 1: taken. Upstream does not look at it; here it is counted, no more */
{
    int why = c->port.udp_send(CTX, c->peer_ip, c->peer_port, d, n);

    if (why != 0 && c->refused_run == 0) {
        c->stuck_ms = now_of(c);
    }
    if ((why != 0 || c->refused_run) && now_of(c) - c->stuck_ms > c->stuck_most) {
        c->stuck_most = now_of(c) - c->stuck_ms;
    }
    if (why == 0) {
        c->refused_run = 0;
        return 1;
    }
    c->refused++;
    c->refused_why = why;
    if (++c->refused_run > c->refused_most) {
        c->refused_most = c->refused_run;
    }
    return 0;
}
static int find(const uint8_t *b, int n, const char *s, int l)     /* r:163 */
{
    for (int i = 0; i + l <= n; i++) {
        if (b[i] == (uint8_t)s[0] && !memcmp(b + i, s, (size_t)l)) {
            return i;
        }
    }
    return -1;
}
static void game_start(aw_call_t *c, aw_modem_t *m, const uint8_t ip[4], uint16_t port)
{
    uint32_t t0 = now_of(c);

    memcpy(c->peer_ip, ip, 4);
    c->peer_port = port;
    c->hist_n = 0;
    c->ping_open = 0;
    c->num = c->next = 0;
    c->ping_ms = t0 - 1000;
    c->heard_ms = t0;
    c->ping_sent_ms = 0;
    c->ping_last = -1;
    c->down = c->up = c->rescued = c->gaps = c->pings_lost = 0;
    if (AW_CALL_GAVE_UP_MS) {
        c->calls_done = m->calls;       /* whatever number stands now, this game answers it */
    }
    c->refused = c->refused_run = c->refused_most = c->never_out = 0;
    c->refused_why = 0;
    c->stuck_most = 0;
    aw_modem_net_up(m);
    c->state = AW_CALL_GAME;
    tap(c, AW_CALL_TAP_MATCH, NULL, 0);
    (void)game_send(c, (const uint8_t *)"OPEN_SHIRO", 10);
}
static void game_packet(aw_call_t *c, aw_modem_t *m, int n)
{
    uint8_t *p = c->scratch;
    struct { int i, n; uint32_t num; } tr[8];
    int nt = 0;

    if (n == 10 && !memcmp(p, "PING_SHIRO", 10)) {
        (void)game_send(c, (const uint8_t *)"PONG_SHIRO", 10);
        return;
    }
    if (n == 10 && !memcmp(p, "PONG_SHIRO", 10)) {
        if (c->ping_open) {
            c->ping_last = (int32_t)(now_of(c) - c->ping_sent_ms);
            c->ping_open = 0;
        }
        return;
    }
    if (n == 10 && !memcmp(p, "OPEN_SHIRO", 10)) {
        return;
    }
    for (int i = 0; i < n && nt < 8;) {
        int f = find(p + i, n - i, PS, 13), d;

        if (f < 0) {
            f = n - i;
        }
        d = find(p + i, f, DS, 11);
        if (d >= 0) {
            char v[12] = {0};
            int l = f - d - 11 < 11 ? f - d - 11 : 11;

            if (l > 0) {
                memcpy(v, p + i + d + 11, (size_t)l);
                tr[nt].i = i;
                tr[nt].n = d;
                tr[nt++].num = (uint32_t)strtoul(v, NULL, 10);
            }
        }
        i += f + 13;
    }
    if (nt && tr[0].num + 1 > c->next) {                    /* from the oldest one missing to the newest */
        if (tr[nt - 1].num > c->next) {
            c->gaps++;
        }
        for (int i = nt - 1; i >= 0; i--) {
            if (tr[i].num >= c->next) {
                if (i) {
                    c->rescued++;
                }
                tap(c, AW_CALL_TAP_DOWN, p + tr[i].i, aw_modem_net_put(m, p + tr[i].i, (unsigned)tr[i].n));   /* what does not fit is lost, as upstream */
                c->down += (uint32_t)tr[i].n;
                c->next = tr[i].num + 1;
            }
        }
    }
}
/* the newest piece and the ones before it, twice (r:196-207). 1: the network took it */
static int game_out(aw_call_t *c)
{
    uint8_t *p = c->scratch;
    int n = 0;

    for (int i = 0; i < c->hist_n; i++) {
        if (i) {
            memcpy(p + n, PS, 13);
            n += 13;
        }
        memcpy(p + n, c->hist[i].b, c->hist[i].n);
        n += c->hist[i].n;
        n += snprintf((char *)p + n, 24, "%s%lu", DS, (unsigned long)c->hist[i].num);
    }
    if (!game_send(c, p, n)) {
        return 0;
    }
    (void)game_send(c, p, n);
    c->hist[0].out = 1;
    return 1;
}
/* 0: goes on; else how it ended */
static int game_step(aw_call_t *c, aw_modem_t *m)
{
    for (;;) {
        uint32_t t = now_of(c);
        uint8_t fresh[AW_CALL_CHUNK];
        int something = 0, k, n;

        if (m->hang) {
            c->how = m->hang_by;
            return AW_CALL_END_HUNG_UP;
        }
        if ((int32_t)(t - c->port.seen_ms(CTX)) > AW_CALL_AWAY_MS) {
            c->how = AW_CALL_HOW_AWAY;
            return AW_CALL_END_HUNG_UP;
        }
#if AW_CALL_GAVE_UP_MS
        if (!m->carrier && !m->ringing &&
            ((int32_t)(t - c->port.seen_ms(CTX)) > AW_CALL_UNSEEN_MS || !still_waits(c, m))) {    /* matched, and no console takes the call */
            return AW_CALL_END_GAVE_UP;
        }
#endif
        if (t - c->heard_ms > AW_CALL_SILENT_MS) {
            return AW_CALL_END_SILENT;
        }
        if (t - c->ping_ms >= 1000) {
            if (c->ping_open) {
                c->ping_last = -1;
                c->pings_lost++;
            }
            (void)game_send(c, (const uint8_t *)"PING_SHIRO", 10);
            c->ping_sent_ms = c->ping_ms = t;
            c->ping_open = 1;
        }
        /* A piece the network did not take is tried again at the next turn, and what the console sends meanwhile waits in the modem's
         * queue, as the tunnel program waits until it can send. SATURNET goes on: more than AW_CALL_HISTORY such pieces in a row were
         * lost for good, and the last one before a silence came only with the console's next byte */
        k = c->hist_n && !c->hist[0].out ? 0 : (int)aw_modem_net_get(m, fresh, AW_CALL_CHUNK);
        if (k) {
            tap(c, AW_CALL_TAP_UP, fresh, (unsigned)k);
            c->up += (uint32_t)k;
            for (int i = AW_CALL_HISTORY - 1; i > 0; i--) {
                c->hist[i] = c->hist[i - 1];
            }
            memcpy(c->hist[0].b, fresh, (size_t)k);
            c->hist[0].n = (uint8_t)k;
            c->hist[0].out = 0;
            c->hist[0].num = c->num++;
            if (c->hist_n < AW_CALL_HISTORY) {
                c->hist_n++;
            }
        }
        if (c->hist_n && !c->hist[0].out && game_out(c)) {
            something = 1;
        }
        n = c->port.udp_recv(CTX, c->scratch, AW_CALL_SCRATCH - 1);
        if (n > 0) {
            something = 1;
            c->scratch[n] = 0;
            c->heard_ms = t;
            game_packet(c, m, n);
        }
        if (!something) {
            return 0;
        }
    }
}

void aw_call_leave(aw_call_t *c, aw_modem_t *m)
{
    c->leaving = 1;
    switch (c->state) {
    case AW_CALL_IDLE:
        break;
    case AW_CALL_KEEP:                                      /* the matchmaker has us as waiting: tell it */
    case AW_CALL_ASK_STATUS:
        to_ask(c, AW_CALL_ASK_TIMEOUT);
        break;
    case AW_CALL_ASK_TIMEOUT:
        break;
    case AW_CALL_GAME:
        aw_modem_net_cut(m);
        finish(c, m, AW_CALL_END_HUNG_UP);
        break;
    default:                                                /* STUN, or a first question not yet put */
        finish(c, m, AW_CALL_END_HUNG_UP);
        break;
    }
}
int aw_call_quiet(const aw_call_t *c) { return c->state == AW_CALL_IDLE; }

/* ---- the call: r:239-296 */
int aw_call_step(aw_call_t *c, aw_modem_t *m)
{
    uint32_t now = now_of(c);
    int status = 0, r;
    uint8_t ip[4];
    uint16_t port = 0;

    if (!c->woken) {                                        /* r:286: the first look comes after 20 ms */
        c->woken = 1;
        c->wake_ms = now + 20;
    }
    for (;;) {
        switch (c->state) {
        case AW_CALL_IDLE:
            if ((int32_t)(now - c->wake_ms) < 0) {
                return c->state;
            }
            if (c->leaving || m->calls == c->calls_done) {
                c->wake_ms = now + 20;
                return c->state;
            }
            c->calls_done = m->calls;
            c->waiting = (uint8_t)aw_modem_waits(m);
            c->room = aw_call_room(m->number);
            c->end = AW_CALL_END_NONE;
            c->dial_ms = now;
            c->how = 0;
            tap(c, AW_CALL_TAP_DIAL, NULL, 0);
            if (!c->port.online(CTX)) {
                return finish(c, m, AW_CALL_END_OFFLINE);
            }
            if (aw_call_game_server(m->number)) {
                return finish(c, m, AW_CALL_END_NOT_OURS);
            }
            c->port.udp_close(CTX);
            c->port.udp_open(CTX, c->waiting ? AW_CALL_PORT_WAIT : AW_CALL_PORT_ASK);
            if (aw_call_direct(m->number, ip)) {
                r = c->port.tcp_ready(CTX, ip);
                if (r) {
                    return finish(c, m, r == 1 ? AW_CALL_END_DIRECT_NOBODY : AW_CALL_END_DIRECT_BAD);
                }
                game_start(c, m, ip, AW_CALL_PORT_WAIT);
                break;
            }
            c->ip_try[0] = 0;
            c->port_try = 0;
            c->state = AW_CALL_STUN1;
            if (!stun_begin(c)) {
                c->state = AW_CALL_STUN2;
                if (!stun_begin(c)) {
                    return finish(c, m, AW_CALL_END_NO_INTERNET);
                }
            }
            break;
        case AW_CALL_STUN1:
        case AW_CALL_STUN2:
            r = stun_poll(c, 1);
            if (!r) {
                return c->state;
            }
            if (r < 0) {
                if (c->state == AW_CALL_STUN2 || !stun_begin(c)) {
                    return finish(c, m, AW_CALL_END_NO_INTERNET);
                }
                c->state = AW_CALL_STUN2;
                break;
            }
            if (strlen(c->ip_try) != 12) {
                return finish(c, m, AW_CALL_END_NO_ADDRESS);
            }
            memcpy(c->ip12, c->ip_try, 13);
            c->my_port = c->port_try;
            to_ask(c, c->waiting ? AW_CALL_ASK_WAIT : AW_CALL_ASK_MATCH);
            break;
        case AW_CALL_ASK_MATCH:
            if (AW_CALL_MATCH_FOR_MS && (!m->dialled || m->calls != c->calls_done)) {   /* the console gave up between two questions */
                return finish(c, m, AW_CALL_END_GAVE_UP);
            }
            if (!ask(c, "match", 1, &status)) {
                return c->state;
            }
            if (status == 200 && aw_call_opponent((const char *)c->scratch, ip, &port)) {
                game_start(c, m, ip, port);
                break;
            }
            /* The one who waits may dial a moment later: asked again, as the tunnel program does (its do_netlink: 10 s) */
            if (c->asked_ms + AW_CALL_ASK_EVERY_MS - c->dial_ms < AW_CALL_MATCH_FOR_MS) {
                to_ask(c, AW_CALL_ASK_MATCH);
                break;
            }
            return finish(c, m, status == 200 ? AW_CALL_END_NOBODY_WAITS : AW_CALL_END_SERVER);
            break;
        case AW_CALL_ASK_WAIT:
            if (!ask(c, "wait", 1, &status)) {
                return c->state;
            }
            if (status != 200) {
                return finish(c, m, AW_CALL_END_SERVER);
            }
            c->wait_from_ms = c->keep_ms = now_of(c);
            c->state = AW_CALL_KEEP;                        /* to the top of the wait, below */
            c->stun_ms = now_of(c) - 1000;
            break;
        case AW_CALL_KEEP:                                  /* r:268-271, between two questions */
            if (now_of(c) - c->stun_ms < 1000 && stun_poll(c, 0) == 0) {
                return c->state;
            }
            if (still_waits(c, m) && c->port.online(CTX) && same_call(c, m) &&
                (int32_t)(now_of(c) - c->port.seen_ms(CTX)) < AW_CALL_UNSEEN_MS && now_of(c) - c->wait_from_ms < AW_CALL_WAIT_MAX_MS) {
                to_ask(c, AW_CALL_ASK_STATUS);
            } else {
                to_ask(c, AW_CALL_ASK_TIMEOUT);             /* always: the matchmaker is told we left */
            }
            break;
        case AW_CALL_ASK_STATUS:
            if (AW_CALL_GAVE_UP_MS && (!still_waits(c, m) || !same_call(c, m))) {
                to_ask(c, AW_CALL_ASK_TIMEOUT);
                break;
            }
            if (!ask(c, "status", 0, &status)) {
                return c->state;
            }
            if (status == 200 && aw_call_opponent((const char *)c->scratch, ip, &port)) {
                game_start(c, m, ip, port);
                break;
            }
            c->state = AW_CALL_KEEP;
            c->stun_ms = now_of(c) - 1000;                  /* no question out: straight to the top */
            if (now_of(c) - c->keep_ms > 5000) {            /* so that the router keeps the port open */
                c->keep_ms = now_of(c);
                if (!stun_begin(c)) {
                    c->stun_ms = now_of(c) - 1000;
                }
            }
            break;
        case AW_CALL_ASK_TIMEOUT:
            if (!ask(c, "timeout", 0, &status)) {
                return c->state;
            }
            /* NO CARRIER after the modem's own time is no giving up */
            return finish(c, m, c->gone && c->gone_ms - m->dial_ms < 2u * AW_MODEM_NO_PEER_MS ? AW_CALL_END_GAVE_UP : AW_CALL_END_NOBODY_CAME);
        case AW_CALL_GAME:
            r = game_step(c, m);
            if (!r) {
                return c->state;
            }
            aw_modem_net_cut(m);
            return finish(c, m, (uint8_t)r);
        default:
            c->state = AW_CALL_IDLE;
            return c->state;
        }
        now = now_of(c);
    }
}
