/* SPDX-License-Identifier: GPL-3.0-only
 * See aw_calls.h. */
#include "aw_calls.h"
#include <stdio.h>
#include <string.h>

static uint32_t since(const aw_calls_one_t *o, uint32_t now_ms)
{
    uint32_t t = now_ms - o->dial_ms;

    return t ? t : 1;               /* 0 says: it did not come */
}

static void bytes(aw_calls_way_t *w, uint32_t at, const uint8_t *d, unsigned n)
{
    unsigned k = n < AW_CALLS_BYTES - w->n ? n : AW_CALLS_BYTES - w->n;

    if (n == 0) {
        return;
    }
    memcpy(w->b + w->n, d, k);
    w->n = (uint8_t)(w->n + k);
    if (w->marks < AW_CALLS_MARKS) {
        w->len[w->marks] = (uint8_t)(n < 255 ? n : 255);
        w->at[w->marks++] = at;
    }
    for (unsigned i = 0; i < n; i++) {
        w->last[(w->bytes + i) % AW_CALLS_LAST] = d[i];
    }
    w->last_at = at;
    w->bytes += n;
    w->pieces++;
}

static void waits_from(aw_calls_waits_t *w, const aw_modem_t *m, uint32_t now_ms)
{
    memcpy(w->was, m->waits, sizeof(w->was));
    w->from_ms = now_ms;
}

static void waits_cut(aw_calls_waits_t *w, const aw_modem_t *m, uint32_t now_ms)
{
    for (unsigned d = 0; d < 2; d++) {
        for (unsigned k = 0; k < AW_MODEM_WAITS; k++) {
            uint32_t v = m->waits[d][k], n = v - w->was[d][k];

            w->cut[w->n % AW_CALLS_CUTS][d][k] = (uint16_t)(n < 0xFFFFu ? n : 0xFFFFu);
            w->was[d][k] = v;
        }
    }
    w->from_ms = now_ms;
    w->n++;
}

static void counts(aw_calls_one_t *o, const aw_call_t *c)
{
    if (!o->match) {                    /* before a match they are the call's before */
        return;
    }
    o->gaps = c->gaps;
    o->rescued = c->rescued;
    o->pings_lost = c->pings_lost;
    o->ping = c->ping_last;
    o->refused = c->refused;
    o->refused_most = c->refused_most;
    o->refused_why = c->refused_why;
    o->never_out = c->never_out;
    o->stuck_most = c->stuck_most;
}

static aw_calls_dial_t *dial_of(aw_calls_t *r, uint32_t calls)
{
    for (unsigned i = 0; i < AW_CALLS_DIALS; i++) {
        if (r->dial[i].calls == calls && calls) {
            return &r->dial[i];
        }
    }
    return NULL;
}

void aw_calls_dial(aw_calls_t *r, const aw_modem_t *m, uint32_t now_ms)
{
    aw_calls_dial_t *l;
    uint8_t room = aw_call_room(m->number);

    if (room == AW_CALL_NO_ROOM) {
        return;
    }
    l = &r->dial[r->dials++ % AW_CALLS_DIALS];
    memset(l, 0, sizeof(*l));
    l->calls = m->calls;
    l->at_ms = now_ms;
    l->rings0 = m->rings;
    l->connects0 = m->connects;
    l->no_carriers0 = m->no_carriers;
    l->waiting = (uint8_t)aw_modem_waits(m);
    l->room = room;
}

static void dial_look(aw_calls_t *r, const aw_modem_t *m, uint32_t now_ms)
{
    aw_calls_dial_t *l = dial_of(r, m->calls);

    if (l == NULL || l->what || m->dialled) {
        return;
    }
    l->word = now_ms - l->at_ms ? now_ms - l->at_ms : 1u;
    /* a byte typed into a dial makes the modem say NO CARRIER too: that is the console's own doing */
    l->what = m->rings != l->rings0 ? 'R' : m->connects != l->connects0 ? 'C' :
              m->no_carriers != l->no_carriers0 && (m->done || now_ms - m->dial_ms > (l->waiting ? 2u : 1u) * AW_MODEM_NO_PEER_MS) ? 'N' : 'b';
}

static void answer(aw_calls_t *r, const aw_call_t *c, char asked, unsigned status)
{
    aw_calls_dial_t *l = dial_of(r, c->calls_done);
    uint8_t ip[4];
    uint16_t port;
    char a = asked;

    if (l == NULL) {
        return;
    }
    if (status != 200) {
        a = 'x';
        l->bad = (uint16_t)status;
    } else if (asked == 'm' || asked == 's') {
        a = aw_call_opponent((const char *)c->scratch, ip, &port) ? '+' : '-';
    }
    if (l->asks < AW_CALLS_SAID) {
        l->said[l->asks] = a;
    } else {                            /* the last one is worth more than the last but one */
        l->said[AW_CALLS_SAID - 1] = a;
    }
    l->asks++;
}

void aw_calls_tap(aw_calls_t *r, const aw_call_t *c, const aw_modem_t *m, uint32_t now_ms, int what, const uint8_t *d, unsigned n)
{
    aw_calls_one_t *o = &r->one[(r->n - 1u) % AW_CALLS_KEPT];

    if (what == AW_CALL_TAP_DIAL) {
        o = &r->one[r->n % AW_CALLS_KEPT];
        memset(o, 0, sizeof(*o));
        o->no = ++r->n;
        o->dial_ms = now_ms;
        o->waiting = c->waiting;
        o->room = c->room;
        o->calls = m->calls;
        o->rings0 = m->rings;
        o->connects0 = m->connects;
        o->no_carriers0 = m->no_carriers;
        o->lost0 = m->to_console_dropped;
        o->dropped0 = m->to_net_dropped;
        return;
    }
    if (what == AW_CALL_TAP_ANSWER) {
        answer(r, c, (char)d[0], n);
        return;
    }
    if (what == AW_CALL_TAP_END) {
        aw_calls_dial_t *l = dial_of(r, c->calls_done);

        if (l != NULL && !l->over) {
            l->over = now_ms - l->at_ms ? now_ms - l->at_ms : 1u;
            l->end = c->end;
        }
    }
    if (r->n == 0) {
        return;
    }
    switch (what) {
    case AW_CALL_TAP_MATCH:
        o->match = since(o, now_ms);
        r->waits.no = o->no;
        r->waits.n = 0;
        waits_from(&r->waits, m, now_ms);
        break;
    case AW_CALL_TAP_UP: bytes(&o->up, since(o, now_ms), d, n); break;
    case AW_CALL_TAP_DOWN: bytes(&o->down, since(o, now_ms), d, n); break;
    case AW_CALL_TAP_END:
        aw_calls_look(r, m, now_ms);
        if (o->match && !o->over) {
            waits_cut(&r->waits, m, now_ms);
        }
        o->over = since(o, now_ms);
        o->end = c->end;
        o->how = c->how;
        break;
    default: break;
    }
    counts(o, c);
}

void aw_calls_look(aw_calls_t *r, const aw_modem_t *m, uint32_t now_ms)
{
    aw_calls_one_t *o = &r->one[(r->n - 1u) % AW_CALLS_KEPT];

    dial_look(r, m, now_ms);
    if (r->n == 0) {
        return;
    }
    if (!o->over) {
        if (!o->ring && m->rings != o->rings0) {
            o->ring = since(o, now_ms);
        }
        if (!o->connect && m->connects != o->connects0) {
            o->connect = since(o, now_ms);
            o->held = o->down.bytes;
        }
        o->lost = m->to_console_dropped - o->lost0;
        if (m->to_net_dropped < o->dropped0 + o->dropped) {     /* the page set the modem's count back to 0: what was counted stays */
            o->dropped0 = 0u - o->dropped;
        }
        o->dropped = m->to_net_dropped - o->dropped0;
        if (o->match && m->to_net.in - m->to_net.out > o->queue_most) {
            o->queue_most = m->to_net.in - m->to_net.out;
        }
        if (o->match && now_ms - r->waits.from_ms >= AW_CALLS_CUT_MS) {
            waits_cut(&r->waits, m, now_ms);
        }
    }
    if (!o->no_carrier && m->calls == o->calls && m->no_carriers != o->no_carriers0) {
        o->no_carrier = since(o, now_ms);
    }
}

typedef struct { uint32_t n; unsigned least, mid, most; } waits_sum_t;     /* visits, and steps */

/* `cuts` pieces from number `from` on */
static waits_sum_t waits_sum(const aw_calls_waits_t *w, unsigned d, uint32_t from, uint32_t cuts)
{
    waits_sum_t s = { 0, AW_MODEM_WAITS, AW_MODEM_WAITS, 0 };
    uint32_t v[AW_MODEM_WAITS] = { 0 }, half = 0;

    for (unsigned k = 0; k < AW_MODEM_WAITS; k++) {
        for (uint32_t i = 0; i < cuts; i++) {
            v[k] += w->cut[(from + i) % AW_CALLS_CUTS][d][k];
        }
        s.n += v[k];
    }
    for (unsigned k = 0; k < AW_MODEM_WAITS; k++) {
        half += v[k];
        if (v[k]) {
            s.least = s.least < k ? s.least : k;
            s.most = k;
        }
        if (s.mid == AW_MODEM_WAITS && half && half * 2u >= s.n) {
            s.mid = k;
        }
    }
    if (s.n == 0) {
        s.least = s.mid = 0;
    }
    return s;
}
static unsigned step_low(unsigned k) { return k ? 1u << (k - 1u) : 0u; }
static unsigned step_high(unsigned k) { return k == AW_MODEM_WAITS - 1u ? AW_MODEM_QUEUE_DOWN : (1u << k) - 1u; }

static const char *const END[] = { "", "offline", "not ours", "no internet", "no address", "server", "nobody waits", "nobody came",
                                   "hung up", "other player silent", "direct: nobody", "direct: wrong answer", "gave up" };

size_t aw_calls_dial_text(const aw_calls_t *r, unsigned back, char *out, size_t cap)
{
    aw_calls_dial_t l;
    int k;

    if (back >= AW_CALLS_DIALS || back >= r->dials) {
        return 0;
    }
    l = r->dial[(r->dials - 1u - back) % AW_CALLS_DIALS];
    k = snprintf(out, cap, "{\"side\":\"%s\",\"room\":%u,\"at_ms\":%lu,\"asks\":%u,\"said\":\"%.12s\",\"bad\":%u,\"word\":\"%.1s\",\"word_ms\":%lu,\"end\":\"%s\",\"end_ms\":%lu}",
                 l.waiting ? "waits" : "calls", l.room, (unsigned long)l.at_ms, l.asks, l.said, l.bad, l.what ? &l.what : "", (unsigned long)l.word,
                 l.end < sizeof(END) / sizeof(END[0]) ? END[l.end] : "?", (unsigned long)l.over);
    return k > 0 && (size_t)k < cap ? (size_t)k : 0;
}

size_t aw_calls_text(const aw_calls_t *r, unsigned back, char *out, size_t cap)
{
    static const char *const HOW[] = { "", "the console's command", "the console's program started anew", "the console dropped the line",
                                       "the console was silent", "the adapter was wanted for something else" };
    aw_calls_one_t o;
    size_t k = 0;
#define PUT(...) do { int w_ = snprintf(out + k, cap - k, __VA_ARGS__); if (w_ < 0 || (size_t)w_ >= cap - k) { return 0; } k += (size_t)w_; } while (0)

    if (back >= AW_CALLS_KEPT || back >= r->n) {
        return 0;
    }
    o = r->one[(r->n - 1u - back) % AW_CALLS_KEPT];     /* another task may write meanwhile: a figure, not a promise */
    PUT("{\"no\":%lu,\"side\":\"%s\",\"room\":%d,\"at_ms\":%lu,\"match\":%lu,\"ring\":%lu,\"connect\":%lu,\"over\":%lu,\"no_carrier\":%lu,\"end\":\"%s\",\"by\":\"%s\",\"held\":%lu,\"lost\":%lu,\"gaps\":%lu,\"rescued\":%lu,\"pings_lost\":%lu,\"ping\":%ld,\"refused\":%lu,\"refused_most\":%lu,\"refused_why\":%ld,\"never_out\":%lu,\"stuck_ms\":%lu,\"queue_most\":%lu,\"queue\":%u,\"dropped\":%lu",
        (unsigned long)o.no, o.waiting ? "waits" : "calls", o.room == AW_CALL_NO_ROOM ? -1 : (int)o.room, (unsigned long)o.dial_ms,
        (unsigned long)o.match, (unsigned long)o.ring, (unsigned long)o.connect, (unsigned long)o.over, (unsigned long)o.no_carrier,
        o.end < sizeof(END) / sizeof(END[0]) ? END[o.end] : "?", o.how < sizeof(HOW) / sizeof(HOW[0]) ? HOW[o.how] : "?",
        (unsigned long)o.held, (unsigned long)o.lost, (unsigned long)o.gaps, (unsigned long)o.rescued, (unsigned long)o.pings_lost, (long)o.ping,
        (unsigned long)o.refused, (unsigned long)o.refused_most, (long)o.refused_why, (unsigned long)o.never_out,
        (unsigned long)o.stuck_most, (unsigned long)o.queue_most, (unsigned)AW_MODEM_QUEUE_UP, (unsigned long)o.dropped);
    if (o.dropped) {
        PUT(",\"note\":\"%lu bytes from this console were dropped: the queue to the network was full\"", (unsigned long)o.dropped);
    }
    for (int i = 0; i < 2; i++) {
        const aw_calls_way_t *w = i ? &o.down : &o.up;

        PUT(",\"%s\":{\"bytes\":%lu,\"pieces\":%lu,\"last_at\":%lu,\"at\":[", i ? "down" : "up", (unsigned long)w->bytes, (unsigned long)w->pieces, (unsigned long)w->last_at);
        for (unsigned j = 0; j < w->marks && j < AW_CALLS_MARKS; j++) {
            PUT("%s[%lu,%u]", j ? "," : "", (unsigned long)w->at[j], w->len[j]);
        }
        PUT("],\"first\":\"");
        for (unsigned j = 0; j < w->n && j < AW_CALLS_BYTES; j++) {
            PUT("%02x", w->b[j]);
        }
        PUT("\",\"last\":\"");
        for (uint32_t j = w->bytes < AW_CALLS_LAST ? 0 : w->bytes - AW_CALLS_LAST; j != w->bytes; j++) {
            PUT("%02x", w->last[j % AW_CALLS_LAST]);
        }
        PUT("\"}");
    }
    for (unsigned d = 0; d < 2 && r->waits.no == o.no && r->waits.n; d++) {
        uint32_t cuts = r->waits.n < AW_CALLS_CUTS ? r->waits.n : AW_CALLS_CUTS, from = r->waits.n - cuts;
        waits_sum_t s = waits_sum(&r->waits, d, from, cuts);

        PUT(",\"wait_%s\":{\"mid\":%u,\"most\":%u,\"by_10s\":[", d ? "up" : "down", step_high(s.mid), step_high(s.most));
        for (uint32_t i = 0; i < cuts; i++) {
            s = waits_sum(&r->waits, d, from + i, 1);
            PUT("%s[%lu,%u,%u,%u]", i ? "," : "", (unsigned long)s.n, step_low(s.least), step_high(s.mid), step_high(s.most));
        }
        PUT("]}");
    }
    PUT("}");
    return k;
#undef PUT
}
