/* SPDX-License-Identifier: GPL-3.0-only
 * Based on SATURNET by shurBAYO (Los SaturninoS): controller port 2 link, modem firmware and game patches.
 * SATURNET - Copyright (C) 2026 shurBAYO. This file: Aether WiFi Adapter, 2026.
 * See aw_wire.h. e:N is line N of SATURNET 0.7.1's enlace2.h. */
#include <stdio.h>
#include "aw_wire.h"
#include <string.h>

void aw_wire_init(aw_wire_t *w)
{
    memset(w, 0, sizeof(*w));
    w->clk = w->dat = 1;                            /* e:8 */
    w->ret = w->ack = 1;
}

static void close_it(aw_wire_t *w, uint32_t now_ms) /* e:13 */
{
    w->open = 0;
    w->loose = 1;
    w->falls = 0;                                   /* ours: a start with no clock edge after it, and 300 ms of rest: the next start counts from none */
    w->t_ms = now_ms;
}

static int one_bit(aw_wire_t *w, aw_frame_t *f, aw_modem_t *m, uint32_t now_ms, int c, int d) /* e:15-28 */
{
    uint8_t next = 0;

    w->in = (uint8_t)((w->in << 1) | (d ? 1 : 0));
    w->ret = (uint8_t)(w->out >> 7);
    w->out = (uint8_t)(w->out << 1);
    w->ack = (uint8_t)(c ? 1 : 0);
    if (++w->bits < 8) {
        return AW_WIRE_BIT;
    }
    w->bits = 0;
    w->t_ms = now_ms;
    if (f->n == 0 && w->in != AW_FRAME_MARK && w->in != AW_FRAME_MARK2) {
        w->marks++;
    }
    if (aw_frame_byte(f, m, now_ms, w->in, &next) != AW_FRAME_MORE) {   /* e:23-26 */
        close_it(w, now_ms);
        return AW_WIRE_BIT;
    }
    w->out = next;                                  /* e:27 */
    return AW_WIRE_BIT;
}

void aw_wire_track(aw_wire_t *w, int c, int d)
{
    w->clk = (uint8_t)(c ? 1 : 0);
    w->dat = (uint8_t)(d ? 1 : 0);
    w->falls = 0;
}

int aw_wire_look(aw_wire_t *w, aw_frame_t *f, aw_modem_t *m, uint32_t now_ms, int c, int d)
{
    c = c ? 1 : 0;
    d = d ? 1 : 0;
    if (c != w->clk) {                              /* e:32-36 */
        w->clk = (uint8_t)c;
        w->dat = (uint8_t)d;
        w->falls = 0;
        w->th_edges++;
        return w->open ? one_bit(w, f, m, now_ms, c, d) : AW_WIRE_NONE;
    }
    if (d != w->dat) {                              /* e:37-48 */
        w->dat = (uint8_t)d;
        w->tr_edges++;
        if (!d && c && ++w->falls == AW_WIRE_FALLS) {
            if (w->open && w->bits && !f->n) {      /* e:40; aw_frame_open counts the one with whole bytes */
                f->bad++;
            }
            w->starts++;
            w->out = aw_frame_open(f, m, now_ms);   /* e:42-43 */
            w->bits = 0;
            w->ret = w->ack = 1;                    /* e:44 */
            w->open = 1;
            w->loose = 0;
            w->t_ms = now_ms;
            return AW_WIRE_REST;
        }
        return AW_WIRE_NONE;
    }
    if (w->open) {                                  /* e:49 */
        if (now_ms - w->t_ms > AW_WIRE_STILL_MS) {
            if (f->n || w->bits) {
                f->bad++;
                f->n = 0;                           /* counted here, as upstream; not again at the next open */
            } else {
                w->empty++;
            }
            w->bits = 0;
            aw_frame_abandon(f);
            close_it(w, now_ms);
        }
    } else if (w->loose && now_ms - w->t_ms > AW_WIRE_LOOSE_MS) {   /* e:50 */
        w->loose = 0;
        w->ret = w->ack = 1;
        return AW_WIRE_REST;
    }
    return AW_WIRE_NONE;
}

uint32_t aw_wire_ans_mid(const aw_wire_ans_t *a)
{
    uint32_t n = 0, half = a->n / 2u;

    for (uint32_t k = 0; k < AW_WIRE_ANS_N && a->n; k++) {
        n += a->b[k];
        if (n > half) {
            return k * AW_WIRE_ANS_STEP + AW_WIRE_ANS_STEP / 2u;
        }
    }
    return 0;
}

int aw_wire_cuts(char *out, size_t cap, const aw_wire_len_t *l, uint32_t ticks_per_us)
{
    size_t k;
    uint32_t have = l->cuts < AW_WIRE_LAST_N ? l->cuts : AW_WIRE_LAST_N, top = AW_WIRE_CUT_N;
    int n = snprintf(out, cap, ",\"edge_ns\":[");

#define AW_MORE(...) do { if (n < 0 || (size_t)n >= cap) goto no; k = (size_t)n; n += snprintf(out + k, cap - k, __VA_ARGS__); } while (0)
    for (uint32_t i = 0; i < 3; i++) {
        uint32_t e = l->step[i].e ? l->step[i].e : l->be, t = l->step[i].e ? l->step[i].t : l->bt;      /* no full block yet: what there is */

        AW_MORE("%s%lu", i ? "," : "", (unsigned long)(e ? (uint64_t)t * 1000u / ticks_per_us / e : 0));
    }
    AW_MORE("],\"cut_after4\":%lu,\"cut_bytes\":[", (unsigned long)l->at4);
    while (top > 1 && !l->at[top - 1]) {
        top--;
    }
    for (uint32_t i = 0; i < top; i++) {
        AW_MORE("%s%lu", i ? "," : "", (unsigned long)l->at[i]);
    }
    AW_MORE("],\"cut_last\":[");
    for (uint32_t i = 0; i < have; i++) {
        uint32_t j = (l->cuts - 1u - i) % AW_WIRE_LAST_N;

        AW_MORE("%s[%lu,%lu]", i ? "," : "", (unsigned long)l->was[j].bits, (unsigned long)(l->was[j].ticks / ticks_per_us));
    }
    AW_MORE("]");
#undef AW_MORE
    if ((size_t)n < cap) {
        return n;
    }
no:
    if (cap) {
        out[0] = 0;
    }
    return 0;
}
