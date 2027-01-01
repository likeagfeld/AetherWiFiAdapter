/* SPDX-License-Identifier: GPL-3.0-only */
#include "aw_fig.h"
#include <stdio.h>
#include <string.h>

static const uint16_t STEP[AW_FIG_BINS] = { 2, 4, 6, 8, 10, 15, 20, 30, 40, 60, 80, 100, 150, 200, 300, 65535 };
#define ECHO_ID 0xAE7Eu

void aw_fig_new(aw_fig_t *f)
{
    uint32_t game = f->game + 1;

    memset(f, 0, sizeof(*f));
    f->game = game;
    f->run = f->run0 = f->late_run = -1;
    for (int k = 0; k < 2; k++) {
        f->start[k] = f->now[k] = f->most[k] = f->ask[k] = f->ask_most[k] = -1;
    }
}

void aw_fig_step(aw_fig_t *f, uint32_t ms, const aw_fig_now_t *x)
{
    int second = f->on && (int32_t)(ms - f->next) >= 0;

    f->mode = x->mode;
    f->modes |= (uint8_t)(1u << (x->mode & 7u));
    f->seats = x->seats;
    f->src = x->src;
    f->host = x->host;
    f->naks = x->naks;
    for (int k = 0; k < 2; k++) {
        f->now[k] = x->n[k];
        if (f->start[k] < 0) {
            f->start[k] = x->n[k];
        }
        if (x->n[k] > f->most[k]) {
            f->most[k] = x->n[k];
        }
        f->ask[k] = x->ask_ms[k];
        if (x->ask_ms[k] > f->ask_most[k]) {
            f->ask_most[k] = x->ask_ms[k];
        }
    }
    if (x->run < AW_FIG_PLAY) {
        return;
    }
    if (!f->on) {
        f->on = 1;
        f->run0 = x->run;
        f->t0 = f->t1 = ms;
        f->next = ms + 1000;
    }
    if (x->run > f->run) {
        f->run = x->run;
        f->t1 = ms;
    }
    if (second) {
        f->next = ms + 1000;
        for (int k = 0; k < 2; k++) {
            if (x->n[k] >= 0) {
                uint16_t *c = &f->n[k][x->n[k] < AW_FIG_N ? x->n[k] : AW_FIG_N - 1];

                *c = (uint16_t)(*c + (*c < 65535u));
            }
        }
    }
}

void aw_fig_late(aw_fig_t *f, uint32_t us)
{
    if (!f->on || us <= 50000u) {
        return;
    }
    f->late[0]++;
    f->late[1] += us > 100000u;
    if (us > f->late_us) {
        f->late_us = us;
        f->late_run = f->run;
    }
}

void aw_fig_ms(aw_fig_ms_t *m, uint32_t ms)
{
    unsigned i = 0;

    if (ms > 65535u) {
        ms = 65535u;
    }
    while (ms > STEP[i]) {
        i++;
    }
    m->n[i] = (uint16_t)(m->n[i] + (m->n[i] < 65535u));
    if (ms > m->most) {
        m->most = (uint16_t)ms;
    }
}

int aw_fig_usual(const aw_fig_t *f, int k)
{
    uint32_t all = 0, n = 0;

    for (int i = 0; i < AW_FIG_N; i++) {
        all += f->n[k][i];
    }
    for (int i = 0; i < AW_FIG_N; i++) {
        n += f->n[k][i];
        if (n && n * 2 >= all) {
            return i;
        }
    }
    return -1;
}

int aw_fig_quant(const aw_fig_ms_t *m, unsigned per_mille)
{
    uint32_t all = 0, n = 0;

    for (int i = 0; i < AW_FIG_BINS; i++) {
        all += m->n[i];
    }
    for (int i = 0; i < AW_FIG_BINS; i++) {
        n += m->n[i];
        if (n && n * 1000u >= all * per_mille) {
            return STEP[i] < m->most ? STEP[i] : m->most;
        }
    }
    return -1;
}

uint32_t aw_fig_rate10(const aw_fig_t *f)
{
    uint32_t ms = f->t1 - f->t0;

    return ms ? (uint32_t)(((uint64_t)(uint32_t)(f->run - f->run0) * 10000u + ms / 2) / ms) : 0;
}

static unsigned took(const aw_fig_ms_t *m)
{
    unsigned n = 0;

    for (int i = 0; i < AW_FIG_BINS; i++) {
        n += m->n[i];
    }
    return n;
}

#define PUT(...) do { int w_ = snprintf(out + k, cap - k, __VA_ARGS__); if (w_ < 0 || (size_t)w_ >= cap - k) { return 0; } k += (size_t)w_; } while (0)
size_t aw_fig_text(const aw_fig_t *f, char *out, size_t cap)
{
    const aw_fig_ms_t *m[2] = { &f->peer, &f->router };
    uint32_t r = aw_fig_rate10(f);
    size_t k = 0;

    PUT("{\"game\":%lu,\"mode\":%u,\"modes\":%u,\"seat\":%u,\"seats\":%u,\"host\":%u,\"run\":%ld,\"rate\":%lu.%lu,\"naks\":%lu,\"late\":[%lu,%lu,%lu,%ld]",
        (unsigned long)f->game, f->mode, f->modes, f->src + 1u, f->seats, f->host, (long)f->run, (unsigned long)(r / 10), (unsigned long)(r % 10),
        (unsigned long)f->naks, (unsigned long)f->late[0], (unsigned long)f->late[1], (unsigned long)f->late_us, (long)f->late_run);
    for (int i = 0; i < 2; i++) {       /* the delay: at the start, usual, now, most; its line's ask in ms: now, most */
        PUT(",\"%s\":[%d,%d,%d,%d,%d,%d]", i ? "other" : "own", f->start[i], aw_fig_usual(f, i), f->now[i], f->most[i], f->ask[i], f->ask_most[i]);
    }
    for (int i = 0; i < 2; i++) {       /* ms: taken, lost, half, 95 %, 99.5 %, most */
        PUT(",\"%s\":[%u,%u,%d,%d,%d,%u]", i ? "router" : "peer", took(m[i]), m[i]->lost, aw_fig_quant(m[i], 500), aw_fig_quant(m[i], 950), aw_fig_quant(m[i], 995), m[i]->most);
    }
    PUT("}");
    return k;
}

size_t aw_fig_line(const aw_fig_t *f, char *out, size_t cap)
{
    static const char *const MODE[4] = { "adaptive", "fixed", "breaks", "edge" };
    uint32_t r = aw_fig_rate10(f);
    size_t k = 0;

    PUT("game %lu: %s, seat %u of %u%s, %lu.%lu runs/s; delay start %d usual %d most %d, partner's %d %d %d; asks ms %d %d; late turns %lu/%lu, longest %lu us at run %ld; to the partner ms %d/%d/%u; to the router ms %d/%d/%u, lost %u; sent again %lu",
        (unsigned long)f->game, MODE[f->mode & 3], f->src + 1u, f->seats, f->host ? ", host" : "", (unsigned long)(r / 10), (unsigned long)(r % 10),
        f->start[0], aw_fig_usual(f, 0), f->most[0], f->start[1], aw_fig_usual(f, 1), f->most[1], f->ask_most[0], f->ask_most[1],
        (unsigned long)f->late[0], (unsigned long)f->late[1], (unsigned long)f->late_us, (long)f->late_run,
        aw_fig_quant(&f->peer, 500), aw_fig_quant(&f->peer, 995), f->peer.most, aw_fig_quant(&f->router, 500), aw_fig_quant(&f->router, 995), f->router.most, f->router.lost,
        (unsigned long)f->naks);
    return k;
}
#undef PUT

static uint16_t sum16(const uint8_t *d, size_t n)
{
    uint32_t s = 0;

    for (size_t i = 0; i + 1 < n; i += 2) {
        s += (uint32_t)d[i] << 8 | d[i + 1];
    }
    s = (s & 0xFFFFu) + (s >> 16);
    s += s >> 16;
    return (uint16_t)~s;
}

void aw_fig_echo(uint8_t out[AW_FIG_ECHO], uint16_t seq)
{
    uint16_t c;

    memset(out, 0, AW_FIG_ECHO);
    out[0] = 8;
    out[4] = (uint8_t)(ECHO_ID >> 8);
    out[5] = (uint8_t)(ECHO_ID & 255u);
    out[6] = (uint8_t)(seq >> 8);
    out[7] = (uint8_t)seq;
    c = sum16(out, AW_FIG_ECHO);
    out[2] = (uint8_t)(c >> 8);
    out[3] = (uint8_t)c;
}

int aw_fig_echo_is(const uint8_t *ip, size_t n, uint16_t seq)
{
    size_t h = n ? (size_t)(ip[0] & 15u) * 4u : 0;

    return n >= 20 && ip[0] >> 4 == 4 && h >= 20 && n >= h + 8 && ip[9] == 1 && ip[h] == 0 && ip[h + 4] == ECHO_ID >> 8 && ip[h + 5] == (ECHO_ID & 255u) &&
           ip[h + 6] == seq >> 8 && ip[h + 7] == (seq & 255u);
}
