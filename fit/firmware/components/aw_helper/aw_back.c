/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: see aw_back.h. */
#include "aw_back.h"
#include <stdio.h>
#include <string.h>

#ifdef __XTENSA__
#define BARRIER() __asm__ __volatile__("memw")
#else
#define BARRIER() __sync_synchronize()
#endif

/* ---- the signed list */
static int hexval(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
static int unhex(const char *s, size_t n, uint8_t *out, size_t cap)
{
    if (n == 0 || n % 2 || n / 2 > cap) {
        return -1;
    }
    for (size_t i = 0; i < n; i += 2) {
        int a = hexval(s[i]), b = hexval(s[i + 1]);

        if (a < 0 || b < 0) {
            return -1;
        }
        out[i / 2] = (uint8_t)(a << 4 | b);
    }
    return (int)(n / 2);
}
static int is_key(const char *l, size_t n, const char *key) { size_t k = strlen(key); return n > k && !memcmp(l, key, k); }

static const char *row_in(aw_back_list_t *l, const char *s, size_t n)
{
    aw_back_row_t *r = &l->row[l->n];
    const char *a = memchr(s, ' ', n), *b;
    size_t k = a ? (size_t)(a - s) : 0;
    uint32_t v = 0;

    if (l->n == AW_BACK_ROWS) {
        return "too many rows";
    }
    if (k < 2 || k >= sizeof(r->version) || s[0] != 'v') {
        return "bad version";
    }
    for (size_t i = 1; i < k; i++) {            /* it is said to the console and becomes a file's name */
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'z') || s[i] == '.' || s[i] == '-')) {
            return "bad version";
        }
    }
    memcpy(r->version, s, k);
    r->version[k] = 0;
    if (!strcmp(r->version, "v1.3")) {
        return "v1.3 is never offered";         /* it changes 27 settings nobody could explain */
    }
    for (int i = 0; i < l->n; i++) {
        if (!strcmp(l->row[i].version, r->version)) {
            return "a version twice";
        }
    }
    for (b = ++a; b < s + n && *b >= '0' && *b <= '9' && b - a < 8; b++) {
        v = v * 10 + (uint32_t)(*b - '0');
    }
    if (b == a || b == s + n || *b != ' ' || v < 4096 || v > AW_BACK_SIZE_MAX) {
        return "bad size";
    }
    r->size = v;
    b++;
    if ((size_t)(s + n - b) != 64 || unhex(b, 64, r->sha256, 32) != 32) {
        return "bad sha256";
    }
    l->n++;
    return NULL;
}

const char *aw_back_list_parse(aw_back_list_t *l, const char *text, size_t n)
{
    static const char first[] = "aether-blueretro-list 1";
    const char *s = text, *end = text + n, *bad;
    int line = 0, board = 0;

    memset(l, 0, sizeof(*l));
    while (s < end) {
        const char *nl = memchr(s, '\n', (size_t)(end - s));
        size_t k;

        if (nl == NULL) {
            return "cut short";
        }
        k = (size_t)(nl - s);
        if (l->sig_len) {
            return "text after the signature";
        }
        if (line++ == 0) {
            if (k != sizeof(first) - 1 || memcmp(s, first, k)) {
                return "not a list of this kind";
            }
        } else if (is_key(s, k, "board = ")) {
            if (board++ || k != 8 + strlen(AE_UPD_BOARD) || memcmp(s + 8, AE_UPD_BOARD, k - 8)) {
                return "another board's";
            }
        } else if (is_key(s, k, "url = ")) {
            if (l->url[0] || k - 6 >= sizeof(l->url) || k < 16 || memcmp(s + 6, "https://", 8) || s[k - 1] != '/' || memchr(s + 6, ' ', k - 6)) {
                return "bad url";
            }
            memcpy(l->url, s + 6, k - 6);
        } else if (is_key(s, k, "row = ")) {
            if ((bad = row_in(l, s + 6, k - 6)) != NULL) {
                return bad;
            }
        } else if (is_key(s, k, "sig = ")) {
            int g = unhex(s + 6, k - 6, l->sig, sizeof(l->sig));

            if (g <= 0) {
                return "bad signature text";
            }
            l->sig_len = (size_t)g;
            l->signed_len = (size_t)(s - text);
        }
        s = nl + 1;
    }
    return !l->sig_len || !board || !l->url[0] || !l->n ? "a line is missing" : NULL;
}

/* ---- the two fetches */
int aw_back_look(aw_self_t *w, const aw_self_port_t *p, const char *url, char *text, aw_back_list_t *l)
{
    int r;

    aw_self_begin(w, p);
    r = aw_self_get_text(w, url, text, AW_BACK_LIST_MAX);
    if (r) {
        return r;
    }
    if (aw_back_list_parse(l, text, w->got) != NULL) {
        return AW_SELF_BAD_FILE;
    }
    if (p->sig == NULL || p->sig(p->c, (const uint8_t *)text, l->signed_len, l->sig, l->sig_len) != 1) {
        memset(l, 0, sizeof(*l));
        return AE_UPD_BAD_SIG;
    }
    return 0;
}

static int part_in(aw_self_t *w, const uint8_t *d, size_t n)
{
    aw_sha256_update(&w->sha, d, n);
    return w->p->flash.write(w->p->flash.ctx, d, n) ? AW_SELF_FLASH : 0;
}

int aw_back_fetch(aw_self_t *w, const aw_self_port_t *p, const char *base, const aw_back_row_t *row)
{
    char url[160];
    uint8_t is[32];
    int r = snprintf(url, sizeof(url), "%s%s.bin", base, row->version);

    if (r <= 0 || (size_t)r >= sizeof(url)) {
        return AE_UPD_BAD_URL;
    }
    aw_self_begin(w, p);
    if (p->stop(p->c)) {
        return AW_SELF_DROPPED;
    }
    if (p->flash.begin(p->flash.ctx, row->size)) {
        return AW_SELF_FLASH;
    }
    aw_sha256_init(&w->sha);
    r = aw_self_get(w, url, row->size, 0, part_in);
    if (!r) {
        aw_sha256_final(&w->sha, is);
        r = memcmp(is, row->sha256, 32) ? AW_SELF_BAD_IMAGE : p->stop(p->c) ? AW_SELF_DROPPED : 0;
    }
    if (r) {
        p->flash.abort(p->flash.ctx);
        return r;
    }
    return p->flash.end(p->flash.ctx) ? AW_SELF_FLASH : 0;
}

/* ---- what the console is told */
static int rows(const aw_back_t *b, const aw_back_list_t *l) { return (b->orig[0] != 0) + (l ? l->n : 0); }

static char low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

void aw_back_init(aw_back_t *b, const char *version, char layout, const char *orig)
{
    memset(b, 0, sizeof(*b));
    b->version = version;
    b->layout = layout;
    if (layout == 'B') {
        size_t n = strcspn(orig, " ");

        n = n < sizeof(b->orig) ? n : sizeof(b->orig) - 1;
        memcpy(b->orig, orig, n);
        for (size_t i = 0; i < n; i++) {                /* there, but under a name the disc would not read: still offered */
            char c = low(orig[i]);

            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '.' || c == '-')) {
                memcpy(b->orig, "original", 9);
                break;
            }
        }
        b->state = AW_BACK_UNSEEN;
    } else {
        b->state = AW_BACK_LOCKED;
    }
}

/* One answer line, put together without printf: this runs on the port's small stack */
typedef struct { char w[64]; uint8_t n; } word_t;
static void add(word_t *t, const char *s) { while (*s && t->n < sizeof(t->w) - 3) t->w[t->n++] = *s++; }
static void add_u(word_t *t, unsigned v)        /* 0 to 255 */
{
    char d[4] = {(char)('0' + v / 100 % 10), (char)('0' + v / 10 % 10), (char)('0' + v % 10), 0};

    add(t, d + (v >= 100 ? 0 : v >= 10 ? 1 : 2));
}
static void start_(word_t *t, const char *s) { t->n = 0; add(t, "\r\n"); add(t, s); }
static void send_(word_t *t, aw_back_say_t say, void *o) { t->w[t->n++] = '\r'; t->w[t->n++] = '\n'; t->w[t->n] = 0; say(o, t->w); }

int aw_back_line(aw_back_t *b, const char *l, int call, aw_back_say_t say, void *o)
{
    word_t t;
    int locked = b->state == AW_BACK_LOCKED, ok = 0;

    if (b->ask_go && !locked) {
        return 1;                       /* see ask_go */
    }
    if (!strcmp(l, "AT%I?")) {
        char lay[2] = {b->layout, 0};

        start_(&t, "%I:hw1,"); add(&t, lay); add(&t, ","); add(&t, b->version); add(&t, ","); add_u(&t, b->wifi);
        send_(&t, say, o);
        ok = 1;
    } else if (!strcmp(l, "AT%B?")) {
        const aw_back_list_t *q = b->list;
        int all = locked ? 0 : rows(b, q), i = 1;

        BARRIER();
        start_(&t, "%B:"); add_u(&t, (unsigned)all); add(&t, ","); add_u(&t, b->state);
        send_(&t, say, o);
        if (all && b->orig[0]) {
            start_(&t, "%B:1,"); add(&t, b->orig); add(&t, ",K");
            send_(&t, say, o);
            i++;
        }
        for (int k = 0; i <= all; i++, k++) {
            start_(&t, "%B:"); add_u(&t, (unsigned)i); add(&t, ","); add(&t, q->row[k].version); add(&t, ",D");
            send_(&t, say, o);
        }
        if (!call && (b->state == AW_BACK_UNSEEN || b->state == AW_BACK_NO_LIST)) {
            b->ask_list = 1;
        }
        ok = 1;
    } else if (!strcmp(l, "AT%BP?")) {
        uint8_t is = b->ask_pick ? AW_BACK_RUNS : b->is;

        start_(&t, "%BP:");
        if (is == AW_BACK_READY) {
            add(&t, "ready");
        } else if (is == AW_BACK_FAILED) {
            add(&t, "fail,"); add_u(&t, b->why);
        } else {
            add_u(&t, is == AW_BACK_RUNS && !b->ask_pick ? b->percent : 0);
        }
        send_(&t, say, o);
        ok = 1;
    } else if (!strcmp(l, "AT%B=R")) {
        ok = !locked && !call && !b->ask_pick && b->is == AW_BACK_READY;
        if (ok) {
            b->ask_go = 1;
        }
    } else if (!strncmp(l, "AT%B=", 5)) {
        int v = 0, k = 5;

        for (; k < 7 && l[k] >= '0' && l[k] <= '9'; k++) {
            v = v * 10 + l[k] - '0';
        }
        if (k > 5 && !l[k] && !locked && !call && v >= 1 && v <= rows(b, b->list)) {
            if (b->ask_pick) {
                ok = b->ask_pick == v;                      /* one at a time */
            } else if (b->is == AW_BACK_RUNS) {
                ok = b->pick == v;
            } else {
                b->ask_pick = (uint8_t)v;
                ok = 1;
            }
        }
    } else {
        return 0;
    }
    say(o, ok ? "\r\nOK\r\n" : "\r\nERROR\r\n");
    return 1;
}

/* ---- the network side */
int aw_back_wanted(const aw_back_t *b) { return b->busy && !b->drop; }

int aw_back_turn(aw_back_t *b, int call, aw_back_list_t **free_)
{
    *free_ = NULL;
    if (b->state == AW_BACK_LOCKED) {
        b->ask_list = b->ask_pick = b->ask_go = 0;
        return AW_BACK_NOTHING;
    }
    if (call) {                                     /* the memory belongs to the game: list and wish go */
        if (b->ask_go) {                            /* its OK is out already: refused, and the disc has to hear it */
            b->why = AW_SELF_DROPPED;
            b->is = AW_BACK_FAILED;     /* stays until the next choice */
        } else if (b->is != AW_BACK_FAILED) {
            b->is = AW_BACK_NONE;
        }
        b->ask_list = b->ask_pick = b->ask_go = 0;
        b->drop = b->busy;
        if (b->list != NULL && !b->busy) {          /* a fetch that has not ended yet still reads its row */
            *free_ = b->list;                       /* the caller frees it a turn later: a line may still be reading it */
            b->list = NULL;
            b->state = AW_BACK_UNSEEN;
        }
        return AW_BACK_NOTHING;
    }
    if (b->busy) {
        return AW_BACK_NOTHING;
    }
    if (b->ask_go == 1) {
        b->ask_go = 2;                              /* its OK goes out first: what comes now stops the port */
        return AW_BACK_NOTHING;
    }
    if (b->ask_go) {
        b->busy = 1;
        return AW_BACK_GO;                          /* only "ready" let the wish in (aw_back_line) */
    }
    if (b->ask_pick) {
        int own = b->orig[0] != 0 && b->ask_pick == 1;

        b->pick = b->ask_pick;
        b->percent = 0;
        b->is = AW_BACK_RUNS;
        BARRIER();
        b->ask_pick = 0;
        b->busy = 1;
        return own ? AW_BACK_CHECK : AW_BACK_FETCH;     /* the original is there: nothing to fetch, the Door reads it whole */
    }
    if (b->ask_list) {
        b->ask_list = 0;
        if (b->list == NULL) {
            b->busy = 1;
            return AW_BACK_LOOK;
        }
    }
    return AW_BACK_NOTHING;
}

int aw_back_listed(aw_back_t *b, aw_back_list_t *l, int result)
{
    int keep = !result && !b->drop;

    if (keep) {
        b->list = l;
        BARRIER();
    }
    b->state = keep ? AW_BACK_IDLE : b->drop || result == AW_SELF_DROPPED ? AW_BACK_UNSEEN : AW_BACK_NO_LIST;
    b->drop = b->busy = 0;
    return keep;
}

const aw_back_row_t *aw_back_row(const aw_back_t *b)
{
    int k = b->pick - 1 - (b->orig[0] != 0);

    return b->list != NULL && k >= 0 && k < b->list->n ? &b->list->row[k] : NULL;
}

void aw_back_part(aw_back_t *b, uint32_t got, uint32_t size)
{
    uint32_t p = size ? (uint32_t)((uint64_t)got * 100u / size) : 0;

    p = p > 99 ? 99 : p;
    if (p > b->percent) {                           /* never back: the disc takes that for a restart */
        b->percent = (uint8_t)p;
    }
}

void aw_back_done(aw_back_t *b, int result)
{
    if (!b->drop) {                                 /* else a call came in between: nobody waits for it any more */
        b->why = (uint8_t)result;
        BARRIER();
        b->is = result ? AW_BACK_FAILED : AW_BACK_READY;
    }
    b->drop = b->busy = b->ask_go = 0;
}
