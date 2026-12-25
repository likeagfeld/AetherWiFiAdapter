/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: see ae_door.h. */
#include "ae_door.h"
#include <string.h>

#define HELLO_MAX 96 /* the door reads no more (the door's aether_wifi_helper.py, HELLO_MAX), line end included */

static int word(const char *s)
{
    if (!s || !*s) return 0;
    for (; *s; s++) if ((unsigned char)*s <= ' ' || (unsigned char)*s > 126) return 0;
    return 1;
}

int ae_door_hello(char *out, size_t cap, const char *firmware, const char *id, const char *token)
{
    size_t n = 0, need;
    int has_token = token && *token;
    if (!firmware || !*firmware || !word(id) || (has_token && !word(token))) return -1;
    need = 6 + strlen(firmware) + 1 + strlen(id) + (has_token ? 1 + strlen(token) : 0) + 1;
    if (need > HELLO_MAX || need + 1 > cap) return -1;
    memcpy(out, "AWA 1 ", 6); n = 6;
    for (const char *p = firmware; *p; p++) out[n++] = ((unsigned char)*p <= ' ' || (unsigned char)*p > 126) ? '_' : *p;
    out[n++] = ' ';
    memcpy(out + n, id, strlen(id)); n += strlen(id);
    if (has_token) { out[n++] = ' '; memcpy(out + n, token, strlen(token)); n += strlen(token); }
    out[n++] = '\n';
    out[n] = 0;
    return (int)n;
}

static void copy(char *dst, size_t cap, const char *s, size_t n)
{
    if (!dst || !cap) return;
    if (n >= cap) n = cap - 1;
    memcpy(dst, s, n);
    dst[n] = 0;
}

int ae_door_answer(const char *line, char *version, size_t vcap, char *reason, size_t rcap)
{
    const char *v, *ve, *st, *ste, *end = line + strlen(line);
    copy(version, vcap, "", 0);
    copy(reason, rcap, "", 0);
    if (end > line && end[-1] == '\r') end--;
    if (end - line < 7 || memcmp(line, "AWH 1 ", 6)) return AE_DOOR_BAD;
    v = line + 6;
    for (ve = v; ve < end && *ve != ' '; ve++) {}
    if (ve == v || ve == end) return AE_DOOR_BAD;
    st = ve + 1;
    for (ste = st; ste < end && *ste != ' '; ste++) {}
    if (ste - st == 2 && !memcmp(st, "OK", 2) && ste == end) { copy(version, vcap, v, (size_t)(ve - v)); return AE_DOOR_OK; }
    if (ste - st == 2 && !memcmp(st, "NO", 2)) {
        copy(version, vcap, v, (size_t)(ve - v));
        if (ste < end) copy(reason, rcap, ste + 1, (size_t)(end - ste - 1));
        return AE_DOOR_NO;
    }
    return AE_DOOR_BAD;
}

static int port_of(const char *s, size_t n, unsigned *port)
{
    unsigned v = 0;
    if (n == 0 || n > 5) return -1;
    for (size_t i = 0; i < n; i++) { if (s[i] < '0' || s[i] > '9') return -1; v = v * 10 + (unsigned)(s[i] - '0'); }
    if (v < 1 || v > 65535) return -1;
    *port = v;
    return 0;
}

int ae_door_address(const char *setting, const char *port_setting, char *host, size_t hcap, unsigned *port, unsigned port_default)
{
    const char *a, *e, *colon;
    if (!setting) return -1;
    for (a = setting; *a == ' ' || *a == '\t'; a++) {}
    for (e = a + strlen(a); e > a && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n'); e--) {}
    colon = memchr(a, ':', (size_t)(e - a));
    *port = port_default;
    if (colon) { if (port_of(colon + 1, (size_t)(e - colon - 1), port)) return -1; e = colon; }
    else if (port_setting && *port_setting && port_of(port_setting, strlen(port_setting), port)) return -1;
    if (e == a || (size_t)(e - a) >= hcap) return -1;
    for (const char *p = a; p < e; p++) {
        char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_')) return -1;
    }
    memcpy(host, a, (size_t)(e - a));
    host[e - a] = 0;
    return 0;
}
