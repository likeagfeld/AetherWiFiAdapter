/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: see ae_dial.h. */
#include "ae_dial.h"
#include "ae_auth.h"
#include <string.h>

static const uint8_t MAGIC_DEFAULT[] = "AUTH";
static const ae_route_t FIXED[] = {
    /* shurBAYO's SATURNET table (red.h SERVIDORES) */
    {"0118983344", "Dragon's Dream", "shumania.ddns.net", NULL, MAGIC_DEFAULT, 21340, 0, 4, 5000, AE_SRC_FIXED, 1, 0, AE_WHY_OK},
    /* netlink.py:132 sets this one after reading the file */
    {"0352002700", "SegaRally2", "shumania.ddns.net", NULL, MAGIC_DEFAULT, 21330, 0, 4, 5000, AE_SRC_FIXED, 1, 0, AE_WHY_OK},
};

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int same_nocase(const char *a, const char *b)
{
    while (*a && *b && lower(*a) == lower(*b)) { a++; b++; }
    return !*a && !*b;
}
static int dialable(const char *code)
{
    size_t n = strlen(code);
    if (n == 0 || n > 31) return 0;
    for (; *code; code++) if (!((*code >= '0' && *code <= '9') || *code == '*' || *code == '#')) return 0;
    return 1;
}
static int host_ok(const char *h)
{
    size_t n = strlen(h);
    if (n == 0 || n > 253) return 0;
    for (; *h; h++) if (!((*h >= 'a' && *h <= 'z') || (*h >= 'A' && *h <= 'Z') || (*h >= '0' && *h <= '9') || *h == '.' || *h == '-' || *h == '_')) return 0;
    return 1;
}
static int loopback(const char *h) { return same_nocase(h, "localhost") || !strncmp(h, "127.", 4) || !strcmp(h, "0.0.0.0"); }

/* Python's int() as far as a port goes: an optional plus sign, digits. 0 when it is not a port. */
static unsigned port_of(const char *s)
{
    unsigned v = 0;
    if (*s == '+') s++;
    if (!*s) return 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9') return 0;
        v = v * 10 + (unsigned)(*s - '0');
        if (v > 65535) return 0;
    }
    return v;
}
/* Seconds as written ("5.0", "10", ".25") to milliseconds, capped at ten minutes; -1 when it is not such a number. */
static long wait_of(const char *s)
{
    unsigned long whole = 0, frac = 0, scale = 1;
    int digits = 0;
    if (*s == '+') s++;
    for (; *s >= '0' && *s <= '9'; s++) { if (whole < 100000) whole = whole * 10 + (unsigned long)(*s - '0'); digits++; }
    if (*s == '.') for (s++; *s >= '0' && *s <= '9'; s++) { if (scale < 1000) { frac = frac * 10 + (unsigned long)(*s - '0'); scale *= 10; } digits++; }
    if (*s || !digits) return -1;
    whole = whole * 1000 + frac * 1000 / scale;
    return whole > 600000 ? 600000 : (long)whole;
}

/* One [server:<code>] section as netlink.py would use it. Strings point into the ini's pool. */
static void entry(const ae_ini_t *ini, int s, ae_route_t *r)
{
    const char *v, *handler = ae_ini_get(ini, s, "handler");
    long w;
    memset(r, 0, sizeof *r);
    r->code = ini->sec[s] + 7;
    r->why = dialable(r->code) ? AE_WHY_OK : AE_WHY_BAD_CODE;
#define WHY(x) do { if (r->why == AE_WHY_OK) r->why = (x); } while (0)
    r->transparent = handler && !strcmp(handler, "transparent");
    r->host = ae_ini_get(ini, s, "host");
    if (!r->host) {
        if (r->transparent) r->host = "127.0.0.1";         /* netlink.py:1888 */
        else { r->host = ""; WHY(AE_WHY_NO_HOST); }
    } else if (!host_ok(r->host)) WHY(r->host[0] ? AE_WHY_BAD_HOST : AE_WHY_NO_HOST);
    if (loopback(r->host)) WHY(AE_WHY_LOOPBACK);
    v = ae_ini_get(ini, s, "port");
    r->port = (uint16_t)(v ? port_of(v) : r->transparent ? 8020 : 0);   /* :1889; a server-type entry needs one (:2111) */
    if (!r->port) WHY(AE_WHY_BAD_PORT);
    v = ae_ini_get(ini, s, "name");
    r->name = v ? v : r->host;
    v = ae_ini_get(ini, s, "auth_timeout");
    w = v ? wait_of(v) : 5000;
    if (w < 0) { w = 5000; WHY(AE_WHY_BAD_WAIT); }
    r->wait_ms = (uint32_t)w;
    v = ae_ini_get(ini, s, "auth_magic");
    r->magic = v ? (const uint8_t *)v : MAGIC_DEFAULT;
    r->magic_len = (uint16_t)(v ? strlen(v) : 4);
    v = ae_ini_get(ini, s, "shared_secret");
    if (v && strlen(v) > 255) { WHY(AE_WHY_SECRET_LONG); v = NULL; }   /* one length byte: netlink.py cannot send it either */
    r->secret = (const uint8_t *)v;
    r->secret_len = (uint16_t)(v ? strlen(v) : 0);
    r->fix_ppp = (uint8_t)ae_truth(ae_ini_get(ini, s, "ppp_fix_delimiters"));
#undef WHY
}

static int is_server(const ae_ini_t *ini, int s) { return !strncmp(ini->sec[s], "server:", 7); }

/* Reads a text into scratch. NULL = read; otherwise why not. On success *out is the table. */
static const char *read_text(const char *text, size_t n, char *scratch, size_t cap, ae_ini_t **out, int *line)
{
    size_t skip = (size_t)(-(intptr_t)scratch) & (sizeof(void *) - 1);   /* line the table up in the caller's bytes */
    ae_ini_t *ini;
    int servers = 0;
    *line = 0;
    if (cap < skip + sizeof(ae_ini_t) + n + 2) return "not enough working room";
    ini = (ae_ini_t *)(void *)(scratch + skip);
    if (ae_ini_parse(ini, text, n, scratch + skip + sizeof(ae_ini_t), cap - skip - sizeof(ae_ini_t))) { *line = ini->err_line; return ini->err; }
    for (int s = 0; s < ini->nsec; s++) servers += is_server(ini, s);
    /* Python resolves "%" in every key of a server section when it lists it (DEFAULT keys included): a lone "%"
     * there stops netlink.py's reading altogether. Keys of other sections are never looked at. */
    for (int k = 0; servers && k < ini->nkv; k++) {
        int s = ini->kv[k].sec;
        if ((s == ini->defaults || is_server(ini, s)) && ae_ini_percent((char *)(uintptr_t)ini->kv[k].value)) return "a lone % in a value (write %%)";
    }
    *out = ini;
    return NULL;
}

const char *ae_dial_check_file(const char *text, size_t n, char *scratch, size_t cap, int *line)
{
    ae_ini_t *ini;
    const char *why;
    int usable = 0;
    *line = 0;
    if (n == 0) return "empty";
    if (n > AE_INI_MAX_BYTES) return "too long";
    why = read_text(text, n, scratch, cap, &ini, line);
    if (why) return why;
    if (!ae_ini_version(text, n)) return "no version line";
    for (int s = 0; s < ini->nsec; s++) {
        ae_route_t r;
        if (!is_server(ini, s)) continue;
        entry(ini, s, &r);
        usable += r.why == AE_WHY_OK;
    }
    return usable ? NULL : "no usable server entry";
}

const char *ae_dial_check_mine(const char *text, size_t n, char *scratch, size_t cap, int *line)
{
    ae_ini_t *ini;
    const char *why;
    *line = 0;
    if (n > AE_INI_MAX_BYTES / 2) return "too long";
    why = read_text(text, n, scratch, cap, &ini, line);
    if (why) return why;
    for (int s = 0; s < ini->nsec; s++) {
        ae_route_t r;
        if (!is_server(ini, s)) continue;
        entry(ini, s, &r);
        if (!strcmp(r.code, AE_HELPER_CODE)) return ae_dial_why_text(AE_WHY_HELPER_CODE);
        if (r.why != AE_WHY_OK) return ae_dial_why_text(r.why);
    }
    return NULL;
}

static const char *keep(ae_dial_t *d, const void *p, size_t n, int zero)
{
    char *at = d->pool + d->used;
    if (d->used + n + (size_t)zero > AE_DIAL_POOL) return NULL;
    memcpy(at, p, n);
    if (zero) at[n] = 0;
    d->used += n + (size_t)zero;
    return at;
}
static void add_note(ae_dial_t *d, const char *code, int src, int why)
{
    const char *c;
    if (d->nnote == AE_DIAL_NOTES) return;
    c = keep(d, code, strlen(code), 1);
    d->note[d->nnote].code = c ? c : "(more)";
    d->note[d->nnote].src = (uint8_t)src;
    d->note[d->nnote].why = (uint8_t)why;
    d->nnote++;
}
static int find(const ae_dial_t *d, const char *code)
{
    for (int i = 0; i < d->n; i++) if (!strcmp(d->r[i].code, code)) return i;
    return -1;
}

static void add_all(ae_dial_t *d, const ae_ini_t *ini, int src)
{
    for (int s = 0; s < ini->nsec; s++) {
        ae_route_t r, *o;
        size_t mark = d->used;
        if (!is_server(ini, s)) continue;
        entry(ini, s, &r);
        if (!strcmp(r.code, AE_HELPER_CODE)) { add_note(d, r.code, src, AE_WHY_HELPER_CODE); continue; }
        if (find(d, r.code) >= 0) { add_note(d, r.code, src, AE_WHY_SAME_CODE); continue; }   /* only the player's lines can get here */
        if (d->n == AE_DIAL_MAX) { add_note(d, r.code, src, AE_WHY_FULL); continue; }
        o = &d->r[d->n];
        *o = r;
        o->src = (uint8_t)src;
        o->code = keep(d, r.code, strlen(r.code), 1);
        o->host = keep(d, r.host, strlen(r.host), 1);
        o->name = r.name == r.host ? o->host : keep(d, r.name, strlen(r.name), 1);
        o->magic = r.magic == MAGIC_DEFAULT ? MAGIC_DEFAULT : (const uint8_t *)keep(d, r.magic, r.magic_len, 0);
        o->secret = r.secret_len ? (const uint8_t *)keep(d, r.secret, r.secret_len, 0) : NULL;
        if (!o->code || !o->host || !o->name || !o->magic || (r.secret_len && !o->secret)) {
            d->used = mark;                                /* no room for its text: left out whole */
            add_note(d, strlen(r.code) < 40 ? r.code : "(more)", src, AE_WHY_FULL);
            continue;
        }
        d->n++;
    }
}

void ae_dial_build(ae_dial_t *d, const char *file, size_t nfile, const char *mine, size_t nmine, char *scratch, size_t cap)
{
    ae_ini_t *ini;
    int line;
    d->n = d->nnote = 0;
    d->used = 0;
    d->version = 0;
    d->mine_err = NULL;
    d->mine_err_line = 0;
    if (file && nfile && !read_text(file, nfile, scratch, cap, &ini, &line)) {
        d->version = ae_ini_version(file, nfile);
        add_all(d, ini, AE_SRC_FILE);
    }
    if (mine && nmine) {
        const char *why = read_text(mine, nmine, scratch, cap, &ini, &line);
        if (why) { d->mine_err = why; d->mine_err_line = line; }
        else add_all(d, ini, AE_SRC_MINE);
    }
    for (size_t i = 0; i < sizeof FIXED / sizeof FIXED[0]; i++)
        if (find(d, FIXED[i].code) < 0 && d->n < AE_DIAL_MAX) d->r[d->n++] = FIXED[i];
}

char *ae_dial_number(const char *dialled, char *out, size_t cap)
{
    size_t n = 0;
    int comma = 0;
    if (!cap) return out;
    for (const char *p = dialled; *p; p++) if (*p == ',') { comma = 1; break; }
    for (const char *p = dialled; *p; p++) {
        if (*p == ',') { if (comma == 1) { comma = 2; n = 0; } continue; }   /* what stood before the first comma was a prefix */
        if (!((*p >= '0' && *p <= '9') || *p == '*' || *p == '#')) continue;
        if (n + 1 < cap) out[n++] = *p;
    }
    out[n] = 0;
    return out;
}

ae_kind_t ae_dial_route(const ae_dial_t *d, const char *dialled, const ae_route_t **r)
{
    char num[40];
    int i;
    if (r) *r = NULL;
    ae_dial_number(dialled, num, sizeof num);
    /* netlink.py:550-560: these three are taken before any list */
    if (!strcmp(num, "0") || !strcmp(num, "00") || !strcmp(num, "9")) return AE_R_NONE;
    if (!strcmp(num, AE_HELPER_CODE)) return AE_R_HELPER;
    if (!d || (i = find(d, num)) < 0) return AE_R_NONE;
    if (r) *r = &d->r[i];
    return d->r[i].why == AE_WHY_OK ? AE_R_SERVER : AE_R_REFUSED;
}

const char *ae_dial_why_text(int why)
{
    static const char *const t[] = {
        "in use", "for a DreamPi's own programs", "eaudunord's list has this code: his entry is used",
        "7926 is the Aether helper's number", "no host", "the host is not a name or address", "the port is not 1 to 65535",
        "auth_timeout is not a number of seconds", "the secret is longer than 255 bytes", "a value cannot be used",
        "the code has characters that cannot be dialled", "no room for more entries"};
    return why >= 0 && why <= AE_WHY_FULL ? t[why] : "unknown";
}

const char *ae_dial_src_text(int src)
{
    return src == AE_SRC_FILE ? "eaudunord's list" : src == AE_SRC_MINE ? "My additions" : src == AE_SRC_FIXED ? "built in" : "unknown";
}
