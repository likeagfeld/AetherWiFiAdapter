/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: see aw_self.h. */
#include "aw_self.h"
#include "aw_layout.h"
#include <stdio.h>
#include <string.h>

/* https://host/path -> its two parts; no port, no name in it. 0: not such an address. */
static int split(const char *url, char *host, size_t cap, const char **path)
{
    const char *h = url + 8, *e;

    if (strncmp(url, "https://", 8) || (e = strchr(h, '/')) == NULL || e == h || (size_t)(e - h) >= cap) {
        return 0;
    }
    for (const char *q = h; q < e; q++) {
        if (!((*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9') || *q == '.' || *q == '-')) {
            return 0;
        }
    }
    memcpy(host, h, (size_t)(e - h));
    host[e - h] = 0;
    *path = e;
    return 1;
}

static char low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

/* The value of "name: value" when the line is that one (name in small letters), else NULL. */
static const char *value(const char *line, const char *name)
{
    while (*name && low(*line) == *name) {
        line++;
        name++;
    }
    if (*name || *line != ':') {
        return NULL;
    }
    for (line++; *line == ' ' || *line == '\t'; line++) {}
    return line;
}

/* A whole header line. 0, or AW_SELF_ANSWER: not an answer we can take. */
static int line_in(aw_self_t *w)
{
    const char *v;
    int first = !w->status_ok;

    w->line[w->line_n] = 0;
    if (first) {
        if (strncmp(w->line, "HTTP/1.", 7) || w->line_n < 12 || strncmp(w->line + 8, " 200", 4) || (w->line[12] && w->line[12] != ' ')) {
            w->missing = !strncmp(w->line, "HTTP/1.", 7) && w->line_n >= 12 && !strncmp(w->line + 8, " 404", 4) && (!w->line[12] || w->line[12] == ' ');
            return AW_SELF_ANSWER;
        }
        w->status_ok = 1;
        return 0;
    }
    if (w->line_n == 0) {
        if (!w->has_length) {
            return AW_SELF_ANSWER;
        }
        w->in_body = 1;
        return 0;
    }
    if (value(w->line, "transfer-encoding") || ((v = value(w->line, "content-encoding")) != NULL && strcmp(v, "identity"))) {
        return AW_SELF_ANSWER;          /* the bytes would not be the file's */
    }
    if ((v = value(w->line, "content-length")) != NULL) {
        uint64_t n = 0;
        if (w->has_length || w->line_long || !*v) {
            return AW_SELF_ANSWER;
        }
        for (; *v >= '0' && *v <= '9'; v++) {
            n = n * 10 + (uint64_t)(*v - '0');
            if (n > 0xFFFFFFFFu) {
                return AW_SELF_ANSWER;
            }
        }
        if (*v) {
            return AW_SELF_ANSWER;
        }
        w->length = (uint32_t)n;
        w->has_length = 1;
    }
    return 0;
}

/* Header bytes, up to the empty line. *used: how many of them were the header's. */
static int head_in(aw_self_t *w, const uint8_t *d, size_t n, size_t *used)
{
    size_t i = 0;

    while (i < n && !w->in_body) {
        char c = (char)d[i++];
        int r;
        if (++w->head > AW_SELF_HEAD_MAX) {
            return AW_SELF_ANSWER;
        }
        if (c != '\n') {
            if (w->line_n < sizeof(w->line) - 1) {
                w->line[w->line_n++] = c;
            } else {
                w->line_long = 1;
            }
            continue;
        }
        if (w->line_n && !w->line_long && w->line[w->line_n - 1] == '\r') {
            w->line_n--;
        }
        r = line_in(w);
        w->line_n = w->line_long = 0;
        if (r) {
            return r;
        }
    }
    *used = i;
    return 0;
}

/* Asks for url and hands every body byte to sink. want: the length it must have, or 0 for at most `most`. */
int aw_self_get(aw_self_t *w, const char *url, uint32_t want, uint32_t most, int (*sink)(aw_self_t *, const uint8_t *, size_t))
{
    const aw_self_port_t *p = w->p;
    char host[64];
    const char *path;
    uint32_t t = p->now(p->c);
    int n, r = 0;

    if (!split(url, host, sizeof(host), &path)) {
        return AE_UPD_BAD_URL;
    }
    n = snprintf(w->req, sizeof(w->req), "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: adapter\r\nAccept-Encoding: identity\r\n"
                 "Cache-Control: no-cache\r\nConnection: close\r\n\r\n", path, host);
    if (n <= 0 || (size_t)n >= sizeof(w->req)) {
        return AE_UPD_BAD_URL;
    }
    w->head = w->length = w->got = 0;
    w->in_body = w->has_length = w->status_ok = w->line_n = w->line_long = w->missing = 0;
    if (p->stop(p->c)) {
        return AW_SELF_DROPPED;
    }
    if (!p->room(p->c)) {
        return AW_SELF_NO_ROOM;
    }
    while ((n = p->connect(p->c, host)) == 0) {
        if (p->stop(p->c)) {
            r = AW_SELF_DROPPED;
            break;
        }
        if (p->now(p->c) - t >= AW_SELF_CONNECT_MS) {
            r = AW_SELF_NO_NET;
            break;
        }
    }
    if (!r && n < 0) {
        r = n == -2 ? AW_SELF_NO_TRUST : AW_SELF_NO_NET;
    }
    if (!r && p->stop(p->c)) {
        r = AW_SELF_DROPPED;
    }
    if (!r && p->send(p->c, w->req, strlen(w->req)) != 1) {
        r = AW_SELF_CUT;
    }
    w->heard = p->now(p->c);
    while (!r && !(w->in_body && w->got == w->length)) {
        size_t used = 0;
        uint32_t now;

        n = p->read(p->c, w->buf, sizeof(w->buf));
        now = p->now(p->c);
        if (p->stop(p->c)) {            /* before the bytes go anywhere */
            r = AW_SELF_DROPPED;
            break;
        }
        if (n < 0 || now - w->heard >= AW_SELF_SILENT_MS || now - w->t0 >= AW_SELF_WHOLE_MS) {
            r = AW_SELF_CUT;
            break;
        }
        if (n == 0) {
            continue;
        }
        w->heard = now;
        if (!w->in_body) {
            r = head_in(w, w->buf, (size_t)n, &used);
            if (!r && w->in_body && (want ? w->length != want : w->length == 0 || w->length > most)) {
                r = AW_SELF_ANSWER;
            }
        }
        if (!r && (size_t)n > used) {
            size_t k = (size_t)n - used;
            if (k > w->length - w->got) {
                r = AW_SELF_ANSWER;     /* more than it said */
                break;
            }
            r = sink(w, w->buf + used, k);
            w->got += (uint32_t)k;
            if (want && p->part != NULL) {
                p->part(p->c, w->got, want);
            }
        }
    }
    p->close(p->c);
    return r;
}

static int file_in(aw_self_t *w, const uint8_t *d, size_t n)
{
    memcpy(w->to + w->got, d, n);     /* aw_self_get() let no more in than fits */
    return 0;
}

void aw_self_begin(aw_self_t *w, const aw_self_port_t *p)
{
    memset(w, 0, sizeof(*w));
    w->p = p;
    w->t0 = p->now(p->c);
}
int aw_self_get_text(aw_self_t *w, const char *url, char *to, uint32_t most)
{
    w->to = to;
    return aw_self_get(w, url, 0, most, file_in);
}

static int image_in(aw_self_t *w, const uint8_t *d, size_t n)
{
    aw_upd_err_t e;

    aw_sha256_update(&w->sha, d, n);
    e = aw_update_feed(&w->up, d, n);
    return e == AW_UPD_OK ? 0 : e == AW_UPD_ERR_WRITE ? AW_SELF_FLASH : AW_SELF_BAD_IMAGE;
}

/* ---- the flash steps, with ours between them */
static int f_begin(void *c, uint32_t n) { const aw_update_ops_t *f = &((aw_self_t *)c)->p->flash; return f->begin(f->ctx, n); }
static int f_write(void *c, const uint8_t *d, size_t n) { const aw_update_ops_t *f = &((aw_self_t *)c)->p->flash; return f->write(f->ctx, d, n); }
static void f_abort(void *c) { const aw_update_ops_t *f = &((aw_self_t *)c)->p->flash; f->abort(f->ctx); }
static int f_end(void *c)
{
    aw_self_t *w = c;
    const aw_self_port_t *p = w->p;
    uint8_t is[32];

    aw_sha256_final(&w->sha, is);
    if (memcmp(is, w->ch.sha256, 32) || strcmp(w->up.version, w->ch.version)) {
        w->why = AW_SELF_BAD_IMAGE;
    } else if (p->stop(p->c)) {
        w->why = AW_SELF_DROPPED;
    }
    if (w->why) {
        p->flash.abort(p->flash.ctx);
        return -1;
    }
    return p->flash.end(p->flash.ctx);
}
static int f_boot(void *c)
{
    aw_self_t *w = c;
    const aw_self_port_t *p = w->p;

    if (p->stop(p->c)) {                /* the last moment: from here on the next start is the new one's */
        w->why = AW_SELF_DROPPED;
        return -1;
    }
    ae_upd_note_trial(w->st, w->ch.version);        /* first: a new version that never comes up must be known */
    if (p->save(p->c, w->st)) {
        memset(w->st->trying, 0, sizeof(w->st->trying));
        return -1;
    }
    if (p->flash.set_boot(p->flash.ctx)) {
        memset(w->st->trying, 0, sizeof(w->st->trying));
        (void)p->save(p->c, w->st);
        return -1;
    }
    return 0;
}

int aw_self_run(aw_self_t *w, const aw_self_port_t *p, const ae_upd_now_t *now, ae_upd_state_t *st)
{
    ae_upd_now_t n = *now;
    aw_update_ops_t ops = {f_begin, f_write, f_end, f_boot, f_abort, NULL};
    aw_upd_err_t e;
    int r;

    aw_self_begin(w, p);
    w->st = st;
    n.in_call = p->stop(p->c);
    r = ae_upd_may_check(&n);
    if (r != AE_UPD_GO) {
        return r == AE_UPD_BUSY ? AW_SELF_DROPPED : r;
    }
    r = aw_self_get_text(w, n.channel_url, w->file, AW_SELF_FILE_MAX);
    if (r) {
        return r == AW_SELF_ANSWER && w->missing ? AW_SELF_NONE : r;
    }
    if (ae_channel_parse(&w->ch, w->file, w->got) != NULL) {
        return AW_SELF_BAD_FILE;
    }
    r = ae_upd_decide(&n, &w->ch, st, p->sig, p->c);
    if (r != AE_UPD_GO) {
        return r;
    }
    if (aw_layout(n.project) != AW_LAY_TWO || n.slot_size == 0) {       /* 0: two slots by name, but BlueRetro has the other one */
        return AW_SELF_THERE;           /* looked and said, no more */
    }
    if (p->found != NULL && !p->found(p->c, w->ch.version)) {
        return AW_SELF_READY;
    }
    ops.ctx = w;
    aw_sha256_init(&w->sha);
    if (aw_update_begin(&w->up, &ops, n.project, w->ch.size, n.slot_size) != AW_UPD_OK) {
        return AW_SELF_BAD_IMAGE;
    }
    r = aw_self_get(w, w->ch.url, w->ch.size, 0, image_in);
    if (r) {
        (void)aw_update_finish(&w->up);     /* short of its length, or failed already: drops what was begun */
        return r;
    }
    e = aw_update_finish(&w->up);
    return e == AW_UPD_OK ? AW_SELF_INSTALLED : w->why ? w->why : e == AW_UPD_ERR_WRITE ? AW_SELF_FLASH : AW_SELF_BAD_IMAGE;
}

int aw_self_worked(int r) { return r == AW_SELF_INSTALLED || r == AW_SELF_THERE || r == AW_SELF_NONE || r == AW_SELF_READY || r == AE_UPD_NOT_NEWER || r == AE_UPD_FAILED_BEFORE || r == AE_UPD_OTHER_BOARD || r == AE_UPD_OTHER_LAYOUT || r == AE_UPD_TOO_BIG; }

const char *aw_self_text(int r)
{
    static const char *const t[] = {
        "A new version is installed. It starts when the adapter restarts.",
        "Stopped: the Saturn needed the adapter. It tries again later.",
        "Not enough free memory just now. It tries again later.",
        "The update server could not be reached. It tries again later.",
        "The update server could not be trusted. Nothing was installed.",
        "The update server gave no usable answer. It tries again later.",
        "The download broke off. It tries again later.",
        "The update list could not be read. Nothing was installed.",
        "The download was damaged. Nothing was installed. It tries again later.",
        "The new version could not be stored. The adapter keeps its current one.",
        "A newer version is out.",
        "No update found.",
        "A newer version is out. It goes in once the Saturn is quiet."};

    if (r >= AW_SELF_INSTALLED && r <= AW_SELF_READY) {
        return t[r - AW_SELF_INSTALLED];
    }
    switch (r) {
    case AE_UPD_NOT_NEWER: return "This is the newest version.";
    case AE_UPD_FAILED_BEFORE: return "The new version did not start here twice. The next one will be tried.";
    case AE_UPD_BAD_SIG: return "The update list is not signed by us. Nothing was installed.";
    case AE_UPD_OTHER_BOARD: return "The new version is for another adapter.";
    case AE_UPD_OTHER_LAYOUT: return "The new version is for adapters installed another way.";
    case AE_UPD_ON_TRIAL: return "This version has only just been installed. It looks again later.";
    case AE_UPD_OFF: return "This firmware does not update itself.";
    default: return "The new version cannot be installed on this adapter.";
    }
}

/* ---- when to look */
int aw_self_quiet(const aw_self_when_t *w, uint32_t now, const aw_self_in_t *in)
{
    return !in->busy && now - w->busy_ms >= AW_SELF_QUIET_MS && (!in->any || now - in->heard >= AW_SELF_QUIET_MS);
}

int aw_self_tick(aw_self_when_t *w, uint32_t now, const aw_self_in_t *in)
{
    if (!w->made) {
        w->made = 1;
        w->busy_ms = now - AW_SELF_QUIET_MS;
        w->due = now;
    }
    if (in->busy) {
        w->busy_ms = now;
    }
    if (in->joined && !w->joined && (int32_t)(w->due - (now + AW_SELF_JOINED_MS)) < 0) {
        w->due = now + AW_SELF_JOINED_MS;
    }
    w->joined = in->joined;
    if (w->running || w->installed || !in->joined || !in->confirmed || in->busy) {
        return AW_SELF_WAIT;
    }
    /* the short look needs no quiet; the image that follows unasked does */
    if (!(in->asked || w->want || (in->on && (int32_t)(now - w->due) >= 0 && (!in->known || aw_self_quiet(w, now, in))))) {
        return AW_SELF_WAIT;
    }
    w->want = 0;
    w->running = 1;
    return AW_SELF_LOOK;
}

void aw_self_want(aw_self_when_t *w) { w->want = 1; }

void aw_self_done(aw_self_when_t *w, uint32_t now, int result)
{
    w->running = 0;
    w->installed = result == AW_SELF_INSTALLED;
    w->due = result == AW_SELF_READY ? now : now + 1000u * ae_upd_next_s(aw_self_worked(result));
}
