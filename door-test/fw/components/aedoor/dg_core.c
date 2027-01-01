/* SPDX-License-Identifier: GPL-3.0-only
 * Which of the three programs runs at power-on, and the way back. Every step is written so that a power cut inside it
 * leaves BlueRetro, or the state before. BlueRetro's own places are never written. */
#include <stddef.h>
#include <string.h>
#include "dg_core.h"

typedef struct { uint32_t seq; uint8_t label[20]; uint32_t state, crc; } entry;     /* ESP-IDF's otadata entry */
#define FREE  0xFFFFFFFFu
#define DEAD  3u                /* ESP_OTA_IMG_INVALID: every bit of "undefined" can be programmed to it, no erase */
#define START 0xFFFF0000u       /* the counter's words: a start, a request for the Door, a start that went well */
#define ASKED 0xFFFFFF00u
#define WELL  0u
#define WORDS (DG_SECTOR / 4)

#ifdef AEDOOR_FULL
static uint32_t *buf;                       /* the full firmware lends it for the moment (dg_one.c) */
void dg_lend(uint32_t *b) { buf = b; }
#else
static uint32_t buf[DG_SECTOR / 4];       /* whole sectors: the running Door pays by the read, not by the byte */
#endif

static int same(const void *a, const void *b, uint32_t n) { const uint8_t *x = a, *y = b; while (n--) if (*x++ != *y++) return 0; return 1; }

static int put(const dg_ops *f, uint32_t od, uint32_t at, const void *from, uint32_t n)
{
    uint8_t back[32];
    if (n > sizeof back || !((at >= od && at + n <= od + 2 * DG_SECTOR) || (at >= DG_COUNT && at + n <= DG_COUNT + DG_SECTOR))) return 1;
    return f->wr(at, from, n) || f->rd(at, back, n) || !same(back, from, n);
}
static int blank(const dg_ops *f, uint32_t at)
{
    for (uint32_t i = 0; i < DG_SECTOR; i += DG_SECTOR) {
        if (f->rd(at + i, buf, DG_SECTOR)) return 0;
        for (unsigned k = 0; k < WORDS; k++) if (buf[k] != FREE) return 0;
    }
    return 1;
}
static int wipe(const dg_ops *f, uint32_t od, uint32_t at)
{
    if (at != od && at != od + DG_SECTOR && at != DG_COUNT) return 1;
    return f->er(at) || !blank(f, at);
}

/* ---- the partition table: where otadata is, which slot we are in, whether it is BlueRetro's as we know it ---- */
typedef struct { uint32_t od; int slots, mine, known; } table;
static void table_read(const dg_ops *f, uint32_t own, table *t)
{
    static const struct { uint8_t type, sub; uint32_t at, n; } want[7] = {
#ifndef AEDOOR_REHEARSE
        { 1, 2, 0x9000, 0x4000 }, { 1, 0, DG_OD, 0x2000 }, { 1, 1, 0xF000, 0x1000 }, { 0, 0, DG_FACTORY, 0x100000 },
        { 0, 0x10, DG_DOOR, 0x100000 }, { 0, 0x11, DG_SLOT2, 0x100000 }, { 1, 0x82, DG_OWN_END, 0xF0000 } };
#else
        { 1, 2, DG_BRNVS, 0x4000 }, { 1, 0, DG_OD, 0x2000 }, { 1, 1, 0xF000, 0x1000 }, { 0, 0, DG_FACTORY, 0xA0000 },
        { 0, 0x10, DG_DOOR, 0xC0000 }, { 0, 0x11, DG_SLOT2, 0x10000 }, { 1, 0x82, DG_STORE, 0x28000 } };
#endif
    t->od = 0; t->slots = 0; t->mine = -1; t->known = 1;
    for (int i = 0; i < 95; i++) {
        uint32_t e[8];
        if (f->rd(DG_TABLE + i * 32, e, 32)) { t->known = 0; return; }
        if ((e[0] & 0xFFFF) != 0x50AA) { if (i != 7) t->known = 0; return; }
        uint32_t type = (e[0] >> 16) & 0xFF, sub = e[0] >> 24, at = e[1], n = e[2];
        if (type == 1 && sub == 0 && n == 2 * DG_SECTOR && at >= 0x9000 && !(at % DG_SECTOR) && at < 0x3FE000) t->od = at;
        if (type == 0 && sub >= 0x10 && sub < 0x20) { if (at == own) t->mine = sub - 0x10; t->slots++; }
        if (i > 6 || type != want[i].type || sub != want[i].sub || at != want[i].at || (n != want[i].n && !(i == 6 && n == 0x80000))) t->known = 0;
    }
    t->known = 0;
}

int dg_layout(const dg_ops *f) { table t; table_read(f, DG_DOOR, &t); return t.known; }

/* ---- otadata, read the way every bootloader reads it ---- */
static uint32_t crc(uint32_t v)
{
    uint32_t c = v;
    for (int k = 0; k < 32; k++) c = c & 1 ? (c >> 1) ^ 0xEDB88320u : c >> 1;
    return ~c;
}
static int alive(const entry *e) { return e->seq != FREE && e->state != 3 && e->state != 4 && e->crc == crc(e->seq); }
static int entries(const dg_ops *f, uint32_t od, entry e[2]) { return f->rd(od, &e[0], 32) || f->rd(od + DG_SECTOR, &e[1], 32); }
static int active(const entry e[2])
{
    int a = alive(&e[0]), b = alive(&e[1]);
    return a && b ? e[1].seq > e[0].seq : a ? 0 : b ? 1 : -1;
}
static void mark(uint8_t l[20], uint32_t seq)                                       /* BlueRetro copies an old label into its new
                                                                                       entry: only together with its number is it ours */
{
    memset(l, 0xFF, 20); memcpy(l, "AETHKEEP", 8); memcpy(l + 8, &seq, 4);
}
static int is_kept(const entry *e) { uint8_t l[20]; mark(l, e->seq); return same(l, e->label, 20); }
static int lone(const dg_ops *f, uint32_t at)                                       /* the entry, and nothing else in its sector */
{
    if (f->rd(at, buf, DG_SECTOR)) return 0;
    for (unsigned k = sizeof(entry) / 4; k < WORDS; k++) if (buf[k] != FREE) return 0;
    return 1;
}
static int retire(const dg_ops *f, uint32_t od, int i, const entry *e)
{
    uint32_t dead = DEAD, at = od + i * DG_SECTOR;
    if ((e->state & DEAD) == DEAD && !put(f, od, at + offsetof(entry, state), &dead, 4)) return 0;
    if (od != DG_OD && !lone(f, at)) return 1;
    return wipe(f, od, at);
}
static int retire_all(const dg_ops *f, uint32_t od)
{
    entry e[2]; int a, r = 0;
    if (entries(f, od, e)) return 1;
    a = active(e);
    if (a < 0) return 0;
    if (alive(&e[!a])) r |= retire(f, od, !a, &e[!a]);                              /* the older one first: it must not take over */
    return r | retire(f, od, a, &e[a]);
}

/* ---- the start counter: one word a start, no erase ---- */
typedef struct { uint32_t next; int unsure, asked, full; } count;
static int count_read(const dg_ops *f, count *c)
{
    int seen = 0;
    c->next = 0; c->unsure = 0; c->asked = 0; c->full = 0;
    for (uint32_t i = 0; i < WORDS; i++) {
        if (i == 0 && f->rd(DG_COUNT, buf, DG_SECTOR)) return 1;
        uint32_t w = buf[i];
        if (w == FREE) { seen = 1; continue; }
        if (seen) { c->unsure = c->asked = 0; c->full = 1; c->next = 0; return 0; }  /* an erase that was cut short */
        c->next = i + 1; c->asked = w == ASKED;
        c->unsure = !c->asked && (w >> 16) == 0xFFFF ? c->unsure + 1 : 0;            /* also a word whose writing was cut short */
    }
    c->full = !seen;
    return 0;
}
static int count_add(const dg_ops *f, uint32_t od, const count *c, uint32_t word)
{
    uint32_t start = START, n = c->next;
    if (c->full) {
        if (wipe(f, od, DG_COUNT)) return 1;
        for (n = 0; n < (uint32_t)c->unsure && n < 6; n++) if (put(f, od, DG_COUNT + n * 4, &start, 4)) return 1;
    }
    return put(f, od, DG_COUNT + n * 4, &word, 4);
}

/* ---- power-on ---- */
#define OD DG_OD

static dg_go gone(const dg_ops *f, uint32_t od, int i, const entry *e, dg_info *info, dg_go then)
{
    if (!retire(f, od, i, e)) return then;
    info->why = DG_WRITE_ERROR; info->once = 0; return DG_GO_DOOR;
}
uint32_t dg_far = DG_FAR_NONE;                                                       /* initialised: at power-on .bss isn't cleared yet */
#ifndef AEDOOR_REHEARSE
void dg_md5(const void *p, uint32_t n, uint8_t out[16])                             /* n: a multiple of 4, as the rows of a table are */
{
    static const uint32_t K[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391 };
    static const uint8_t S[16] = { 7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21 };
    const uint32_t *w = p; uint32_t h[4] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476 }, all = (n / 4 + 1 + 2 + 15) / 16 * 16;
    for (uint32_t b = 0; b < all; b += 16) {
        uint32_t m[16], v[4] = { h[0], h[1], h[2], h[3] };
        for (uint32_t i = 0; i < 16; i++) m[i] = b + i < n / 4 ? w[b + i] : b + i == n / 4 ? 0x80 : b + i == all - 2 ? n * 8 : 0;
        for (uint32_t i = 0; i < 64; i++) {
            uint32_t x = v[1], y = v[2], z = v[3], g = i / 16, t;
            t = g == 0 ? (x & y) | (~x & z) : g == 1 ? (x & z) | (y & ~z) : g == 2 ? x ^ y ^ z : y ^ (x | ~z);
            t += v[0] + K[i] + m[(g == 0 ? i : g == 1 ? 5 * i + 1 : g == 2 ? 3 * i + 5 : 7 * i) % 16];
            v[0] = z; v[3] = y; v[2] = x; v[1] = x + (t << S[g * 4 + i % 4] | t >> (32 - S[g * 4 + i % 4]));
        }
        for (int i = 0; i < 4; i++) h[i] += v[i];
    }
    memcpy(out, h, 16);
}
/* A partition table at this sector, whole and with its own sum right, in which we run from one of the places. */
#define FLASH 0x400000u
static int sound(const dg_ops *f, uint32_t at, uint32_t own, table *t)
{
    uint8_t sum[16]; int n = 0, ods = 0;
    if (f->rd(at, buf, 4) || (buf[0] & 0xFFFF) != 0x50AA || f->rd(at, buf, DG_SECTOR)) return 0;
    t->od = 0; t->slots = 0; t->mine = -1; t->known = 0;
    for (; n < 95 && (buf[n * 8] & 0xFFFF) == 0x50AA; n++) {
        const uint32_t *e = buf + n * 8; uint32_t type = (e[0] >> 16) & 0xFF, sub = e[0] >> 24;
        if (e[1] < 0x9000 || e[1] % DG_SECTOR || !e[2] || e[1] + e[2] < e[1] || e[1] + e[2] > 0x1000000 || (e[1] < at + DG_SECTOR && at < e[1] + e[2])) return 0;
        for (int k = 0; k < n; k++) if (e[1] < buf[k * 8 + 1] + buf[k * 8 + 2] && buf[k * 8 + 1] < e[1] + e[2]) return 0;
        if (type == 1 && sub == 0) { if (e[2] != 2 * DG_SECTOR || e[1] + e[2] > FLASH) return 0; t->od = e[1]; ods++; }
        if (type == 0 && e[1] % 0x10000) return 0;
        if (type == 0 && sub >= 0x10 && sub < 0x20) { if (e[1] == own) t->mine = sub - 0x10; t->slots++; }
    }
    if (ods != 1 || t->mine < 0 || (buf[n * 8] & 0xFFFF) != 0xEBEB) return 0;
    dg_md5(buf, n * 32, sum);
    return same(sum, buf + n * 8 + 4, 16);
}
static int ours(const dg_ops *f, const table *t, entry e[2])                         /* the entry by which this table starts us, or -1 */
{
    int a = entries(f, t->od, e) ? -1 : active(e);
    return a >= 0 && (int)((e[a].seq - 1) % t->slots) == t->mine ? a : -1;
}
#endif

/* Not at the usual place: a table we do not know, or nothing chose us and the bootloader had nothing better. */
static dg_go elsewhere(const dg_ops *f, uint32_t own, dg_info *info)
{
    table t; entry e[2], x; uint32_t best = 0, seq = 0, end = own < DG_DOOR || own > 0x400000 ? DG_DOOR : own; int a;
    table_read(f, own, &t);
    info->why = t.known ? DG_NO_ENTRY : DG_TABLE_ODD;
    if (t.known) return DG_GO_DOOR;                                                  /* a restart would only end here again */
#ifdef AEDOOR_REHEARSE
    if (t.od && t.slots) {
        if (entries(f, t.od, e) || (a = active(e)) < 0 || (int)((e[a].seq - 1) % t.slots) != t.mine) return DG_GO_DOOR;
        return gone(f, t.od, a, &e[a], info, DG_GO_BLUERETRO);
    }
    (void)x; (void)best; (void)seq; (void)end; return DG_GO_DOOR;                    /* here a search could find our own firmware's start entries */
#else
    if (t.od && t.slots && t.mine >= 0 && (a = ours(f, &t, e)) >= 0) {
        dg_far = t.od + a * DG_SECTOR;
        return gone(f, t.od, a, &e[a], info, DG_GO_BLUERETRO);
    }
    /* the table isn't where every BlueRetro we know has it: look for it in the whole chip. It counts when it is whole and its start entry is the one that
     * started us. Two such tables with entries of their own: nobody can say which, so nothing is written */
    {
        uint32_t od = 0; table o; int here = t.od && t.slots;
        for (uint32_t s = 0x1000; s < FLASH; s += DG_SECTOR) {
            if (!sound(f, s, own, &o) || ours(f, &o, e) < 0 || o.od == od) continue;
            if (od) { info->why = DG_TABLES_TWO; return DG_GO_DOOR; }
            od = o.od; t = o;
        }
        if (od && (a = ours(f, &t, e)) >= 0) { dg_far = od + a * DG_SECTOR; return gone(f, od, a, &e[a], info, DG_GO_BLUERETRO); }
        if (here) return DG_GO_DOOR;                                                 /* there is a table, and by it nothing started us */
    }
    /* no table at all: a sector with a sound entry and otherwise empty can be nothing else.
     * Its state word may be anything that still counts: also our own mark, cut short by the power */
    for (uint32_t s = 0x9000; s < end; s += DG_SECTOR) {
        if (f->rd(s, &x, 32)) return DG_GO_DOOR;
        if (!alive(&x) || x.seq <= seq || f->rd(s, buf, DG_SECTOR)) continue;
        a = 1; for (unsigned k = 1; k < WORDS; k++) if (k != 6 && k != 7 && buf[k] != FREE) a = 0;
        if (a) { best = s; seq = x.seq; e[0] = x; }
    }
    return best ? gone(f, best, 0, &e[0], info, DG_GO_BLUERETRO) : DG_GO_DOOR;
#endif
}
dg_go dg_start(const dg_ops *f, uint32_t own, dg_info *info)
{
    table t; entry e[2]; count c; dg_image m; int a, bad; uint32_t start = START;
    info->once = 1; info->starts = 0; info->why = DG_OK; dg_far = DG_FAR_NONE;
    /* A fault from here to the first write is the one BlueRetro does not come back from: two reads, no more. The checksum says
     * that these are the start entries; everything else is asked afterwards. */
    a = entries(f, OD, e) ? -1 : active(e);
    if (a < 0 || own != ((e[a].seq & 1) ? DG_DOOR : DG_SLOT2)) return elsewhere(f, own, info);
    if (!is_kept(&e[a]) || alive(&e[!a])) {
        if (gone(f, OD, a, &e[a], info, DG_GO_BLUERETRO) == DG_GO_DOOR) return DG_GO_DOOR;
        table_read(f, own, &t);
        if (t.od && t.od != OD) return elsewhere(f, own, info);
        info->why = !t.known ? DG_TABLE_ODD : own != DG_DOOR ? DG_SLOT_ODD : alive(&e[!a]) ? DG_NOT_FACTORY : DG_OK;
        return info->why == DG_OK ? DG_GO_DOOR : DG_GO_BLUERETRO;
    }
    info->once = 0;
    if (count_read(f, &c)) { info->why = DG_WRITE_ERROR; return DG_GO_DOOR; }
    info->starts = c.unsure;
    bad = c.asked ? put(f, OD, DG_COUNT + (c.next - 1) * 4, &start, 4) : count_add(f, OD, &c, START);
    if (c.unsure >= 5) {
        info->why = DG_GAVE_UP;
        if (!dg_back(f)) return DG_GO_BLUERETRO;
        bad = 1;
    }
    if (bad) { info->why = DG_WRITE_ERROR; return DG_GO_DOOR; }
    if (c.asked) { info->why = DG_ASKED; return DG_GO_DOOR; }
    if (c.unsure >= 3) { info->why = DG_FAILED_STARTS; return DG_GO_DOOR; }
    if (dg_image_check(f, DG_FULL, DG_NVS, DG_NAME_ONE, &m)) { info->why = DG_NO_FULL; return DG_GO_DOOR; }
    return DG_GO_FULL;
}

int dg_keep(const dg_ops *f)
{
    table t; entry e[2], k; dg_image m; uint32_t top = 2; int s;      /* never number 1: that is the one a new install gets */
    table_read(f, DG_DOOR, &t);
    if (!t.known || entries(f, t.od, e) || active(e) >= 0) return 1;
    if (dg_image_check(f, DG_FACTORY, DG_FACTORY_END, NULL, &m) || dg_image_check(f, DG_FULL, DG_NVS, DG_NAME_ONE, &m)) return 1;
    for (int i = 0; i < 2; i++) if (e[i].seq != FREE && e[i].crc == crc(e[i].seq) && e[i].seq > top) top = e[i].seq;
    if (top > 0xFFFFFF00u) top = 2;
    memset(&k, 0xFF, sizeof k);
    k.seq = top + 1 + (top & 1); mark(k.label, k.seq); k.crc = crc(k.seq);           /* odd: the first slot */
    s = blank(f, t.od + DG_SECTOR) ? 1 : 0;
    if (wipe(f, t.od, DG_COUNT) || (!blank(f, t.od + s * DG_SECTOR) && wipe(f, t.od, t.od + s * DG_SECTOR))) return 1;
    return put(f, t.od, t.od + s * DG_SECTOR, &k, 28) || put(f, t.od, t.od + s * DG_SECTOR + 28, &k.crc, 4);
}
int dg_back(const dg_ops *f)
{
    table t; table_read(f, DG_DOOR, &t);
    return !t.od || retire_all(f, t.od);
}
int dg_confirm(const dg_ops *f)
{
    table t; count c; uint32_t well = WELL; table_read(f, DG_DOOR, &t);
    if (!t.known || count_read(f, &c)) return 1;
    if (c.full && !c.next) return 0;
    return c.unsure ? put(f, t.od, DG_COUNT + (c.next - 1) * 4, &well, 4) : 0;
}
int dg_ask_door(const dg_ops *f)
{
    table t; count c; table_read(f, DG_DOOR, &t);
    if (!t.known || count_read(f, &c)) return 1;
    if (c.asked) return 0;
    c.unsure = 0;
    return count_add(f, t.od, &c, ASKED);
}

/* ---- an image the loader may start ---- */
static int within(const dg_seg *s, uint32_t a, uint32_t b) { return s->to >= a && s->to < b && s->n <= b - s->to; }
static int is_code(const dg_seg *s) { return within(s, 0x40080000, 0x400A0000) || within(s, 0x400C0000, 0x400C2000); }
int dg_image_check(const dg_ops *f, uint32_t at, uint32_t limit, const char *name, dg_image *out)
{
    uint8_t h[24]; uint32_t o = at + 24, x = 0; int entry_ok = 0;
    memset(out, 0, sizeof *out);
    if (limit <= at || limit - at < 64 || f->rd(at, h, 24) || h[0] != 0xE9 || h[1] < 1 || h[1] > 16 || h[12] || h[13]) return 1;
    memcpy(&out->entry, h + 4, 4);
    for (int i = 0; i < h[1]; i++) {
        uint32_t sh[2]; dg_seg s;
        if (limit - o < 8 || f->rd(o, sh, 8)) return 1;
        o += 8; s.at = o; s.to = sh[0]; s.n = sh[1];
        if (s.n % 4 || s.n > limit - o) return 1;
        for (uint32_t k = 0; k < s.n; k += DG_SECTOR) {
            uint32_t n = s.n - k < DG_SECTOR ? s.n - k : DG_SECTOR;
            if (f->rd(o + k, buf, n)) return 1;
            for (uint32_t j = 0; j < n / 4; j++) x ^= buf[j];
        }
        o += s.n;
        if (!name || !s.to) continue;                                                /* BlueRetro is only checked for damage */
        if (within(&s, 0x3F400000, 0x3F800000) || within(&s, 0x400D0000, 0x40400000)) {
            dg_seg *m = s.to < 0x40000000 ? &out->drom : &out->irom;
            if (m->n || !s.n || (s.to ^ s.at) & 0xFFFF) return 1;
            *m = s;
        } else {
            if (s.to % 4 || !(is_code(&s) || within(&s, 0x3FFB0000, 0x3FFE0000) || within(&s, 0x50000000, 0x50002000) || within(&s, 0x3FF80000, 0x3FF82000))) return 1;
            if (is_code(&s) && out->entry >= s.to && out->entry - s.to < s.n) entry_ok = 1;
            out->ram[out->nram++] = s;
        }
    }
    o |= 15;
    if (o >= limit || f->rd(o & ~3u, buf, 4)) return 1;
    x ^= x >> 16; x ^= x >> 8;
    if (((x ^ 0xEF) & 0xFF) != ((uint8_t *)buf)[3]) return 1;
    out->end = o + 1 + (h[23] ? 32 : 0);
    if (out->end > limit) return 1;
    if (name) {
        uint32_t d[2]; char is[32]; uint32_t n = strlen(name) + 1;
        if (!entry_ok || !out->drom.n || !out->irom.n || out->drom.n < 0x108 || n > sizeof is) return 1;
        if (f->rd(out->drom.at, d, 4) || d[0] != 0xABCD5432u || f->rd(out->drom.at + 48, is, 32) || !same(is, name, n)) return 1;
        if (same(name, DG_NAME_ONE, sizeof DG_NAME_ONE) && (f->rd(out->drom.at + 256, is, 8) || !same(is, DG_MARK, 8))) return 1;
    }
    return 0;
}

uint32_t dg_wifi_at;
int dg_gate(dg_who who, uint32_t at, uint32_t n)
{
    uint32_t low = who == DG_WHO_DOOR ? DG_FULL : DG_NVS;
    if (!n || at + n < at) return 0;
#ifdef AEDOOR_REHEARSE
    if (at < DG_FLOOR) return 0;
    if (at >= DG_HOME && at + n <= DG_HOME + DG_SECTOR) return 1;
#endif
    if (who == DG_WHO_DOOR && dg_wifi_at > DG_DOOR && dg_wifi_at < DG_FULL && !(dg_wifi_at % DG_SECTOR) && at == dg_wifi_at && n == DG_SECTOR) return 1;
    return (at >= DG_OD && at + n <= DG_OD + 2 * DG_SECTOR) || (at >= low && at + n <= DG_OWN_END);
}
