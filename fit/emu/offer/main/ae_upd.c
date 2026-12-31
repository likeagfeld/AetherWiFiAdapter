/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: see ae_upd.h. */
#include "ae_upd.h"
#include <string.h>

static int hexval(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
/* n hex digits to bytes; -1 unless all are digits and n is even and fits. */
static int unhex(const char *s, size_t n, uint8_t *out, size_t cap)
{
    if (n % 2 || n / 2 > cap) return -1;
    for (size_t i = 0; i < n; i += 2) {
        int a = hexval(s[i]), b = hexval(s[i + 1]);
        if (a < 0 || b < 0) return -1;
        out[i / 2] = (uint8_t)(a << 4 | b);
    }
    return (int)(n / 2);
}
static int plain(const char *s, size_t n) { for (size_t i = 0; i < n; i++) if ((unsigned char)s[i] <= ' ' || (unsigned char)s[i] > 126) return 0; return n > 0; }

const char *ae_channel_parse(ae_channel_t *c, const char *text, size_t n)
{
    static const char first[] = "aether-adapter-channel 1";
    size_t i = 0;
    int line = 0, seen = 0;                                /* bits: version size sha256 url board sig project */
    memset(c, 0, sizeof *c);
    c->signed_text = text;
    while (i < n) {
        size_t a = i, e, eq, ke, vs;
        const char *nl = memchr(text + i, '\n', n - i);
        int bit;
        if (!nl) return "cut short";                       /* every line ends with a line end, the last one too */
        e = (size_t)(nl - text);
        i = e + 1;
        if (e > a && text[e - 1] == '\r') e--;
        if (seen & 32) return "text after the signature";
        if (line++ == 0) {
            if (e - a != sizeof first - 1 || memcmp(text + a, first, e - a)) return "not a channel file of this kind";
            continue;
        }
        for (eq = a; eq < e && text[eq] != '='; eq++) {}
        if (eq == e) { if (e == a) continue; return "a line without ="; }
        for (ke = eq; ke > a && text[ke - 1] == ' '; ke--) {}
        for (vs = eq + 1; vs < e && text[vs] == ' '; vs++) {}
        while (e > vs && text[e - 1] == ' ') e--;
#define IS(name) (ke - a == sizeof(name) - 1 && !memcmp(text + a, name, ke - a))
        bit = IS("version") ? 1 : IS("size") ? 2 : IS("sha256") ? 4 : IS("url") ? 8 : IS("board") ? 16 : IS("sig") ? 32 : IS("project") ? 64 : 0;
#undef IS
        if (!bit) continue;                                /* a key of a later firmware */
        if (seen & bit) return "a key twice";
        seen |= bit;
        if (bit == 1) {
            if (e - vs >= sizeof c->version || !plain(text + vs, e - vs)) return "bad version";
            memcpy(c->version, text + vs, e - vs);
        } else if (bit == 2) {
            uint64_t v = 0;
            if (e == vs || e - vs > 10) return "bad size";
            for (size_t k = vs; k < e; k++) { if (text[k] < '0' || text[k] > '9') return "bad size"; v = v * 10 + (uint64_t)(text[k] - '0'); }
            if (v == 0 || v > 0xFFFFFFFFu) return "bad size";
            c->size = (uint32_t)v;
        } else if (bit == 4) {
            if (e - vs != 64 || unhex(text + vs, 64, c->sha256, 32) != 32) return "bad sha256";
        } else if (bit == 8) {
            if (e - vs >= sizeof c->url || !plain(text + vs, e - vs)) return "bad url";
            memcpy(c->url, text + vs, e - vs);
        } else if (bit == 16) {
            if (e - vs >= sizeof c->board || !plain(text + vs, e - vs)) return "bad board";
            memcpy(c->board, text + vs, e - vs);
        } else if (bit == 64) {
            if (e - vs >= sizeof c->project || !plain(text + vs, e - vs)) return "bad project";
            memcpy(c->project, text + vs, e - vs);
        } else {
            int k = unhex(text + vs, e - vs, c->sig, sizeof c->sig);
            if (k <= 0) return "bad signature text";
            c->sig_len = (size_t)k;
            c->signed_len = a;
        }
    }
    if (line == 0) return "empty";
    if (seen != 127) return "a key is missing";
    return NULL;
}

/* The numbers of s[0..n) left to right into v; returns how many (at most cap). */
static int numbers(const char *s, size_t n, uint32_t *v, int cap)
{
    int k = 0;
    for (size_t i = 0; i < n && k < cap;) {
        if (s[i] < '0' || s[i] > '9') { i++; continue; }
        v[k] = 0;
        while (i < n && s[i] >= '0' && s[i] <= '9') { if (v[k] < 100000000u) v[k] = v[k] * 10 + (uint32_t)(s[i] - '0'); i++; }
        k++;
    }
    return k;
}
/* Splits at the last "+aether": the length of what is before it, and our own number (0 when none). */
static uint32_t ours(const char *s, size_t *base)
{
    static const char mark[] = "+aether";
    const char *last = NULL, *p = s;
    uint32_t v = 0;
    while ((p = strstr(p, mark)) != NULL) { last = p; p++; }
    *base = last ? (size_t)(last - s) : strlen(s);
    if (last && last[7] == '.') numbers(last + 8, strlen(last + 8), &v, 1);
    return v;
}

int ae_version_cmp(const char *a, const char *b)
{
    uint32_t va[8], vb[8];
    size_t la, lb;
    uint32_t oa = ours(a, &la), ob = ours(b, &lb);
    int na, nb;
    if (oa != ob) return oa < ob ? -1 : 1;
    na = numbers(a, la, va, 8);
    nb = numbers(b, lb, vb, 8);
    for (int i = 0; i < na && i < nb; i++) if (va[i] != vb[i]) return va[i] < vb[i] ? -1 : 1;
    return na == nb ? 0 : na < nb ? -1 : 1;
}

void ae_upd_state_init(ae_upd_state_t *s)
{
    memset(s, 0, sizeof *s);
    s->magic = AE_UPD_MAGIC;
}

int ae_upd_on_boot(ae_upd_state_t *s, const char *running, int crashed)
{
    int changed = 0;
    if (s->magic != AE_UPD_MAGIC) { ae_upd_state_init(s); return 1; }
    for (int i = 0; i < AE_UPD_FAILED_MAX + 2; i++) {      /* read from flash: make sure every text ends */
        char *t = i < AE_UPD_FAILED_MAX ? s->failed[i] : i == AE_UPD_FAILED_MAX ? s->trying : s->once;
        if (t[31]) { t[31] = 0; changed = 1; }
    }
    if (s->trying[0] && strcmp(s->trying, running)) {      /* another version runs: the one on trial did not stay up */
        int at = -1;
        if (!crashed) {
            /* switched off before it confirmed: says nothing about it */
        } else if (strcmp(s->once, s->trying)) {
            memcpy(s->once, s->trying, sizeof s->once);
        } else {
            for (int i = 0; i < AE_UPD_FAILED_MAX; i++) if (!s->failed[i][0] && at < 0) at = i;
            if (at < 0) { memmove(s->failed[0], s->failed[1], sizeof s->failed[0] * (AE_UPD_FAILED_MAX - 1)); at = AE_UPD_FAILED_MAX - 1; }
            memcpy(s->failed[at], s->trying, sizeof s->trying);
            memset(s->once, 0, sizeof s->once);
        }
        memset(s->trying, 0, sizeof s->trying);
        changed = 1;
    }
    return changed;
}

int ae_upd_confirm(ae_upd_state_t *s, const char *running)
{
    if (!s->trying[0] || strcmp(s->trying, running)) return 0;
    memset(s->trying, 0, sizeof s->trying);
    memset(s->once, 0, sizeof s->once);
    return 1;
}

void ae_upd_note_trial(ae_upd_state_t *s, const char *version)
{
    memset(s->trying, 0, sizeof s->trying);
    strncpy(s->trying, version, sizeof s->trying - 1);
}

int ae_upd_may_check(const ae_upd_now_t *now)
{
    if (!now->channel_url || !now->channel_url[0]) return AE_UPD_OFF;
    if (now->in_call) return AE_UPD_BUSY;
    if (!now->confirmed) return AE_UPD_ON_TRIAL;
    return AE_UPD_GO;
}

int ae_upd_decide(const ae_upd_now_t *now, const ae_channel_t *c, const ae_upd_state_t *s, ae_sig_fn verify, void *ctx)
{
    int may = ae_upd_may_check(now);
    if (may != AE_UPD_GO) return may;
    if (!verify || verify(ctx, (const uint8_t *)c->signed_text, c->signed_len, c->sig, c->sig_len) != 1) return AE_UPD_BAD_SIG;
    if (strncmp(c->url, "https://", 8)) return AE_UPD_BAD_URL;
    if (strcmp(c->board, AE_UPD_BOARD)) return AE_UPD_OTHER_BOARD;
    if (!now->project || strcmp(c->project, now->project)) return AE_UPD_OTHER_LAYOUT;
    if (ae_version_cmp(c->version, now->running) <= 0) return AE_UPD_NOT_NEWER;
    for (int i = 0; i < AE_UPD_FAILED_MAX; i++) if (!strncmp(s->failed[i], c->version, sizeof s->failed[i])) return AE_UPD_FAILED_BEFORE;
    if (now->slot_size && c->size > now->slot_size) return AE_UPD_TOO_BIG;
    return AE_UPD_GO;
}

const char *ae_upd_text(int why)
{
    static const char *const t[] = {
        "a newer version is there", "self-update is off in this firmware", "waiting: a game is using the modem",
        "up to date", "that version did not start here before; not tried again", "that version does not fit",
        "the channel file's signature is wrong", "the channel file's address is not https",
        "this firmware is still on trial", "that version is for another adapter", "that version is for an adapter installed another way"};
    return why >= 0 && why <= AE_UPD_OTHER_LAYOUT ? t[why] : "unknown";
}

uint32_t ae_upd_next_s(int last_try_worked)
{
    return last_try_worked ? AE_UPD_CHECK_S : AE_UPD_RETRY_S;
}
