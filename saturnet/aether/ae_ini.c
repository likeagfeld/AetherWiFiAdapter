/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: see ae_ini.h. The steps follow configparser's reader (RawConfigParser._read) line
 * by line, written anew in C; where Python raises, this refuses the whole text. */
#include "ae_ini.h"
#include <string.h>

/* What Python's str.strip() removes, as far as single bytes go. */
static int blank(unsigned char c) { return c == ' ' || (c >= 9 && c <= 13) || (c >= 0x1c && c <= 0x1f); }

static int fail(ae_ini_t *ini, int line, const char *why)
{
    ini->err = why;
    ini->err_line = line;
    return -1;
}

static void rstrip(char *start, char **end)
{
    while (*end > start && blank((unsigned char)(*end)[-1])) (*end)--;
}

int ae_ini_parse(ae_ini_t *ini, const char *text, size_t n, char *pool, size_t cap)
{
    char *w = pool;            /* next free byte of the pool */
    char *val = NULL;          /* the open value (the key read last), not yet closed with a zero */
    int cur = -1;              /* current section */
    int have_key = 0;          /* configparser's "optname" */
    size_t indent = 0, i = 0;
    int line = 0;

    ini->nsec = ini->nkv = 0;
    ini->defaults = -1;
    ini->err = NULL;
    ini->err_line = 0;
    if (cap < n + 2) return fail(ini, 0, "not enough room");
    if (memchr(text, 0, n)) return fail(ini, 0, "not a text file");

    while (i < n) {
        size_t a = i, e, first, b, z;
        /* one line: up to LF, CR or CRLF (Python reads with universal newlines) */
        while (i < n && text[i] != '\n' && text[i] != '\r') i++;
        e = i;
        if (i < n) i += (text[i] == '\r' && i + 1 < n && text[i + 1] == '\n') ? 2 : 1;
        line++;
        for (first = a; first < e && blank((unsigned char)text[first]); first++) {}
        for (z = e; z > first && blank((unsigned char)text[z - 1]); z--) {}
        b = first;                                         /* text[b..z) is the stripped line */
        if (b < z && (text[b] == '#' || text[b] == ';')) continue;   /* a comment line: as if it were not there */
        if (b == z) {                                      /* an empty line belongs to an open value */
            if (cur >= 0 && have_key && val) *w++ = '\n';
            continue;
        }
        if (cur >= 0 && have_key && first - a > indent) {  /* indented deeper than its key: the value goes on */
            *w++ = '\n';
            memcpy(w, text + b, z - b);
            w += z - b;
            continue;
        }
        indent = first - a;
        if (val) { rstrip(val, &w); *w++ = 0; val = NULL; }
        if (text[b] == '[') {                              /* [name]: from the first [ to the last ] of the line */
            size_t close = z;
            while (close > b + 1 && text[close - 1] != ']') close--;
            if (close > b + 2) {
                const char *name = w;
                int s;
                memcpy(w, text + b + 1, close - 1 - (b + 1));
                w += close - 1 - (b + 1);
                *w++ = 0;
                for (s = 0; s < ini->nsec; s++) if (!strcmp(ini->sec[s], name)) break;
                if (s < ini->nsec) {
                    if (strcmp(name, "DEFAULT")) return fail(ini, line, "a section twice");
                } else {
                    if (ini->nsec == AE_INI_MAX_SECTIONS) return fail(ini, line, "too many sections");
                    ini->sec[ini->nsec++] = name;
                    if (!strcmp(name, "DEFAULT")) ini->defaults = s;
                }
                cur = s;
                have_key = 0;
                continue;
            }
        }
        if (cur < 0) return fail(ini, line, "text before the first section");
        {                                                  /* key = value, or key: value */
            size_t d = b, ke;
            char *key = w;
            while (d < z && text[d] != '=' && text[d] != ':') d++;
            if (d == z) return fail(ini, line, "a line that is neither a key nor a section");
            for (ke = d; ke > b && blank((unsigned char)text[ke - 1]); ke--) {}
            if (ke == b) return fail(ini, line, "a value without a key");
            for (size_t k = b; k < ke; k++) { char ch = text[k]; *w++ = (ch >= 'A' && ch <= 'Z') ? (char)(ch + 32) : ch; }
            *w++ = 0;
            for (int k = 0; k < ini->nkv; k++)
                if (ini->kv[k].sec == cur && !strcmp(ini->kv[k].key, key)) return fail(ini, line, "a key twice in one section");
            if (ini->nkv == AE_INI_MAX_KEYS) return fail(ini, line, "too many keys");
            for (d++; d < z && blank((unsigned char)text[d]); d++) {}
            val = w;
            memcpy(w, text + d, z - d);
            w += z - d;
            ini->kv[ini->nkv].key = key;
            ini->kv[ini->nkv].value = val;
            ini->kv[ini->nkv].sec = (uint16_t)cur;
            ini->nkv++;
            have_key = 1;
        }
    }
    if (val) { rstrip(val, &w); *w++ = 0; }
    return 0;
}

const char *ae_ini_get(const ae_ini_t *ini, int s, const char *key)
{
    for (int pass = 0; pass < 2; pass++) {
        int want = pass ? ini->defaults : s;
        if (want < 0) continue;
        for (int k = 0; k < ini->nkv; k++)
            if (ini->kv[k].sec == want && !strcmp(ini->kv[k].key, key)) return ini->kv[k].value;
    }
    return NULL;
}

int ae_ini_percent(char *v)
{
    char *o = v;
    for (; *v; v++) {
        if (*v == '%') {
            if (v[1] != '%') return -1;
            v++;
        }
        *o++ = *v;
    }
    *o = 0;
    return 0;
}

uint64_t ae_ini_version(const char *text, size_t n)
{
    static const char word[] = "version", eq[] = "version=";
    size_t i = 0;
    while (i < n) {
        char t[96];
        size_t a = i, e, l = 0, p;
        uint64_t v = 0;
        int found = 0;
        while (i < n && text[i] != '\n' && text[i] != '\r') i++;   /* bytes.splitlines(): LF, CR, CRLF */
        e = i;
        if (i < n) i += (text[i] == '\r' && i + 1 < n && text[i + 1] == '\n') ? 2 : 1;
        for (p = a; p + 7 <= e; p++) if (!memcmp(text + p, word, 7)) { found = 1; break; }
        if (!found) continue;
        /* this line decides: spaces out, then what follows the first "version=" */
        for (p = a; p < e; p++) if (text[p] != ' ') { if (l + 1 >= sizeof t) return 0; t[l++] = text[p]; }
        t[l] = 0;
        {
            const char *q = strstr(t, eq), *z;
            if (!q) return 0;
            q += 8;
            z = t + l;
            while (q < z && blank((unsigned char)*q)) q++;
            while (z > q && blank((unsigned char)z[-1])) z--;
            if (q == z) return 0;
            for (; q < z; q++) {
                if (*q < '0' || *q > '9') return 0;
                if (v > (UINT64_MAX - (uint64_t)(*q - '0')) / 10) return 0;
                v = v * 10 + (uint64_t)(*q - '0');
            }
        }
        return v;
    }
    return 0;
}
