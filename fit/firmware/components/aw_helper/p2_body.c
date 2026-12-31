/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: INFO, INTRO and the address classes, as Rudger's helper reads and writes them
 * (sbhelper.py: _on_info, _info, _on_intro, _send_intro, _private, _lan, _global, _helper_addr). See p2_body.h. */
#include <string.h>
#include "p2_body.h"

static uint32_t rd32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static uint16_t rd16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

/* The helper's _lenstr: a length byte and that many bytes, or nothing when it does not fit or is over limit. */
static int lenstr(const uint8_t *b, size_t n, size_t *off, size_t limit, uint8_t *len, const uint8_t **s) {
    if (*off >= n || b[*off] > limit || *off + 1 + b[*off] > n) return 0;
    *len = b[*off];
    *s = b + *off + 1;
    *off += (size_t)1 + b[*off];
    return 1;
}

int p2_info_parse(const uint8_t *b, size_t n, p2_info_t *o) {
    size_t off = 13, at;
    p2_info_t i;
    memset(&i, 0, sizeof i);
    if (n < 13) return 0;
    i.seq = rd32(b); i.where = b[4]; i.game = rd32(b + 5); i.epoch = rd32(b + 9);
    if (!lenstr(b, n, &off, P2_NAME_MAX, &i.name_len, &i.name)) return 0;
    if (!lenstr(b, n, &off, P2_TITLE_MAX, &i.title_len, &i.title)) return 0;
    i.n_ready = off < n ? b[off] : 0;
    if (off + 1 + (size_t)8 * i.n_ready > n) return 0;
    i.ready = b + off + 1;
    off += (size_t)1 + (size_t)8 * i.n_ready;
    if (off + 8 <= n) memcpy(i.partner, b + off, 8);
    if (off + 12 <= n) i.pick = rd32(b + off + 8);
    off += 12;
    i.absent = P2_ABSENT_NEVER;
    if (off + 25 <= n) {
        i.n_members = b[off + 24];
        at = off + 25 + (size_t)8 * i.n_members;
        if (at > n) return 0;
        i.has_lobby = 1;
        i.lflags = b[off]; i.absent = rd16(b + off + 1);
        memcpy(i.ext_ip, b + off + 3, 4);
        memcpy(i.ask, b + off + 7, 8);
        i.want = rd32(b + off + 15); i.want_t = rd32(b + off + 19); i.games_gen = b[off + 23];
        i.members = b + off + 25;
        if (at + 10 <= n) {
            i.has_stamp = 1;
            i.stamp = rd32(b + at); i.echo = rd32(b + at + 4); i.hold = rd16(b + at + 8);
        }
        if (at + 11 <= n) i.xflags = b[at + 10];
        if (at + 13 <= n) i.ext_port = rd16(b + at + 11);
        if (at + 14 <= n) i.conn = b[at + 13];
        if (at + 15 <= n) i.line4 = b[at + 14];
    }
    *o = i;
    return 1;
}

int p2_info_build(const p2_info_t *i, uint8_t *out, size_t cap) {
    size_t need, o = 0;
    if (i->name_len > P2_NAME_MAX || i->title_len > P2_TITLE_MAX || i->n_members > P2_MEMBERS_MAX) return -1;
    need = (size_t)13 + 1 + i->name_len + 1 + i->title_len + 1 + (size_t)8 * i->n_ready + 12 + 25 +
           (size_t)8 * i->n_members + 15;
    if (need > cap) return -1;
    wr32(out, i->seq); out[4] = i->where; wr32(out + 5, i->game); wr32(out + 9, i->epoch);
    o = 13;
    out[o++] = i->name_len; if (i->name_len) memcpy(out + o, i->name, i->name_len); o += i->name_len;
    out[o++] = i->title_len; if (i->title_len) memcpy(out + o, i->title, i->title_len); o += i->title_len;
    out[o++] = i->n_ready; if (i->n_ready) memcpy(out + o, i->ready, (size_t)8 * i->n_ready);
    o += (size_t)8 * i->n_ready;
    memcpy(out + o, i->partner, 8); wr32(out + o + 8, i->pick); o += 12;
    out[o] = i->lflags; wr16(out + o + 1, i->absent); memcpy(out + o + 3, i->ext_ip, 4);
    memcpy(out + o + 7, i->ask, 8); wr32(out + o + 15, i->want); wr32(out + o + 19, i->want_t);
    out[o + 23] = i->games_gen; out[o + 24] = i->n_members; o += 25;
    if (i->n_members) memcpy(out + o, i->members, (size_t)8 * i->n_members);
    o += (size_t)8 * i->n_members;
    wr32(out + o, i->stamp); wr32(out + o + 4, i->echo); wr16(out + o + 8, i->hold);
    out[o + 10] = i->xflags; wr16(out + o + 11, i->ext_port);
    out[o + 13] = i->conn; out[o + 14] = i->line4;
    return (int)(o + 15);
}

int p2_intro_parse(const uint8_t *b, size_t n, p2_intro_t *o) {
    size_t off = 46;
    p2_intro_t t;
    if (n < 47) return 0;
    memcpy(t.salt, b, 8); memcpy(t.masked, b + 8, 32); memcpy(t.ip, b + 40, 4);
    t.port = rd16(b + 44);
    if (!lenstr(b, n, &off, P2_NAME_MAX, &t.name_len, &t.name)) return 0;
    *o = t;
    return 1;
}

int p2_intro_build(const p2_intro_t *i, uint8_t *out, size_t cap) {
    if (i->name_len > P2_NAME_MAX || (size_t)47 + i->name_len > cap) return -1;
    memcpy(out, i->salt, 8); memcpy(out + 8, i->masked, 32); memcpy(out + 40, i->ip, 4);
    wr16(out + 44, i->port);
    out[46] = i->name_len;
    if (i->name_len) memcpy(out + 47, i->name, i->name_len);
    return 47 + i->name_len;
}

static int in_net(uint32_t a, uint32_t net, int bits) {
    return ((a ^ net) >> (32 - bits)) == 0;
}

int p2_ip_private(const uint8_t ip[4]) {
    uint32_t a = rd32(ip);
    return in_net(a, 0x00000000u, 8) || in_net(a, 0x0A000000u, 8) || in_net(a, 0x7F000000u, 8) ||
           in_net(a, 0xA9FE0000u, 16) || in_net(a, 0xAC100000u, 12) || in_net(a, 0xC0000000u, 29) ||
           in_net(a, 0xC00000AAu, 31) || in_net(a, 0xC0000200u, 24) || in_net(a, 0xC0A80000u, 16) ||
           in_net(a, 0xC6120000u, 15) || in_net(a, 0xC6336400u, 24) || in_net(a, 0xCB007100u, 24) ||
           in_net(a, 0xF0000000u, 4) || a == 0xFFFFFFFFu;
}

int p2_ip_lan(const uint8_t ip[4]) { return p2_ip_private(ip) && ip[0] != 127; }

int p2_ip_global(const uint8_t ip[4]) {
    return !in_net(rd32(ip), 0x64400000u, 10) && !p2_ip_private(ip);
}

int p2_addr_helper(const uint8_t ip[4], uint16_t port) {
    uint32_t a = rd32(ip);
    return port != 0 && !(in_net(a, 0xE0000000u, 4) || a == 0 || in_net(a, 0xF0000000u, 4));
}

void p2_shown(uint8_t *dst, const uint8_t *src, size_t n) {
    for (size_t k = 0; k < n; k++) dst[k] = (src[k] >= 0x20 && src[k] <= 0x7E) ? src[k] : (uint8_t)'?';
}
