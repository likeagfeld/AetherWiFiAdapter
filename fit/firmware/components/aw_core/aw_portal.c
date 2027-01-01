#include "aw_portal.h"
#include "aw_sha256.h"
#include <stdio.h>
#include <string.h>

const char *aw_portal_err_text(aw_p_err_t e)
{
    switch (e) {
    case AW_P_OK: return "Saved.";
    case AW_P_SSID: return "The network name must be 1 to 32 characters.";
    case AW_P_PASS: return "The WiFi password must be 8 to 63 characters, or empty for an open network.";
    case AW_P_HOST: return "The helper address may only have letters, digits, dots and hyphens.";
    case AW_P_PORT: return "The helper port must be a number from 1 to 65535.";
    case AW_P_ADMIN: return "The adapter password must be 8 to 63 characters.";
    case AW_P_STORE: return "The adapter could not save that. Try again.";
    default: return "Something is missing from the form.";
    }
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int aw_form_get(const char *body, size_t len, const char *key, char *out, size_t cap)
{
    size_t klen = strlen(key);
    size_t i = 0;

    while (i < len) {
        size_t end = i;
        while (end < len && body[end] != '&') {
            end++;
        }
        if (end - i > klen && memcmp(body + i, key, klen) == 0 && body[i + klen] == '=') {
            size_t n = 0;
            for (size_t p = i + klen + 1; p < end; p++) {
                int c = (unsigned char)body[p];
                if (c == '+') {
                    c = ' ';
                } else if (c == '%') {
                    int hi, lo;
                    if (p + 2 >= end) return -3;
                    hi = hexval(body[p + 1]);
                    lo = hexval(body[p + 2]);
                    if (hi < 0 || lo < 0) return -3;
                    c = hi * 16 + lo;
                    p += 2;
                }
                if (c == 0) return -3;
                if (n + 1 >= cap) return -2;
                out[n++] = (char)c;
            }
            out[n] = 0;
            return (int)n;
        }
        i = end + 1;
    }
    return -1;
}

static int printable(const char *s)
{
    for (; *s; s++) {
        if ((unsigned char)*s < 0x20 || (unsigned char)*s == 0x7F) return 0;
    }
    return 1;
}

aw_p_err_t aw_portal_set_wifi(const aw_store_t *st, const char *body, size_t len)
{
    char ssid[34], pass[66];
    int n = aw_form_get(body, len, "ssid", ssid, sizeof(ssid));
    int m = aw_form_get(body, len, "pass", pass, sizeof(pass));

    if (n == -1 || n == -3 || m == -3) return AW_P_MISSING;
    if (n < 1 || n > 32 || !printable(ssid)) return AW_P_SSID;
    if (m == -1) { m = 0; pass[0] = 0; }
    if (m == -2 || (m != 0 && (m < 8 || m > 63)) || !printable(pass)) return AW_P_PASS;
    if (st->set_str(st->ctx, AW_K_SSID, ssid) != 0 || st->set_str(st->ctx, AW_K_PASS, pass) != 0) {
        return AW_P_STORE;
    }
    return AW_P_OK;
}

aw_p_err_t aw_portal_set_helper(const aw_store_t *st, const char *body, size_t len)
{
    char host[66], port[8];
    int n = aw_form_get(body, len, "host", host, sizeof(host));
    int m = aw_form_get(body, len, "port", port, sizeof(port));
    unsigned v = 0;

    if (n == -1 || n == -3 || m == -3) return AW_P_MISSING;
    if (n == -2 || n > 63) return AW_P_HOST;
    for (int i = 0; i < n; i++) {
        char c = host[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
        if (!ok) return AW_P_HOST;
    }
    if (m == -1 || m == 0) { strcpy(port, AW_HELPER_PORT_DEFAULT); m = (int)strlen(port); }
    if (m == -2 || m > 5) return AW_P_PORT;
    for (int i = 0; i < m; i++) {
        if (port[i] < '0' || port[i] > '9') return AW_P_PORT;
        v = v * 10u + (unsigned)(port[i] - '0');
    }
    if (v < 1 || v > 65535) return AW_P_PORT;
    if (st->set_str(st->ctx, AW_K_HELPER, host) != 0 || st->set_str(st->ctx, AW_K_HPORT, port) != 0) {
        return AW_P_STORE;
    }
    return AW_P_OK;
}

int aw_portal_forget_net(const aw_store_t *st)
{
    static const char *const keys[] = {AW_K_SSID, AW_K_PASS, AW_K_HELPER, AW_K_HPORT};
    int rc = 0;

    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        if (st->erase(st->ctx, keys[i]) != 0) rc = -1;
    }
    return rc;
}

static void admin_hash(const uint8_t salt[16], const char *pw, size_t n, uint8_t out[32])
{
    aw_sha256_t c;

    aw_sha256_init(&c);
    aw_sha256_update(&c, salt, 16);
    aw_sha256_update(&c, (const uint8_t *)pw, n);
    aw_sha256_final(&c, out);
}

aw_p_err_t aw_portal_set_admin(const aw_store_t *st, const char *body, size_t len, const uint8_t salt[16])
{
    char pw[66];
    uint8_t blob[AW_ADMIN_BLOB];
    int n = aw_form_get(body, len, "admin", pw, sizeof(pw));

    if (n == -1 || n == -3) return AW_P_MISSING;
    if (n == 0) {
        return st->erase(st->ctx, AW_K_ADMIN) == 0 ? AW_P_OK : AW_P_STORE;
    }
    /* ':' cannot be told apart from the separator in the browser's sign-in header */
    if (n < 8 || n > 63 || !printable(pw)) return AW_P_ADMIN;
    memcpy(blob, salt, 16);
    admin_hash(salt, pw, (size_t)n, blob + 16);
    memset(pw, 0, sizeof(pw));
    return st->set_blob(st->ctx, AW_K_ADMIN, blob, sizeof(blob)) == 0 ? AW_P_OK : AW_P_STORE;
}

static int b64val(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

int aw_portal_auth_ok(const char *h, const uint8_t blob[AW_ADMIN_BLOB])
{
    char dec[132];
    size_t n = 0;
    uint32_t acc = 0;
    int bits = 0;
    const char *colon;
    uint8_t digest[32];
    uint8_t diff = 0;

    if (!h || strncmp(h, "Basic ", 6) != 0) return 0;
    for (h += 6; *h == ' '; h++) {
    }
    for (; *h && *h != '='; h++) {
        int v = b64val(*h);
        if (v < 0) return 0;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n + 1 >= sizeof(dec)) return 0;
            dec[n++] = (char)(acc >> bits);
        }
    }
    dec[n] = 0;
    colon = memchr(dec, ':', n);
    if (!colon) return 0;
    colon++;
    admin_hash(blob, colon, n - (size_t)(colon - dec), digest);
    for (int i = 0; i < 32; i++) {
        diff |= (uint8_t)(digest[i] ^ blob[16 + i]);
    }
    memset(dec, 0, sizeof(dec));
    return diff == 0;
}

int aw_same_subnet(const uint8_t ip[4], const uint8_t mask[4], const uint8_t peer[4])
{
    int any = 0;

    for (int i = 0; i < 4; i++) {
        if ((ip[i] & mask[i]) != (peer[i] & mask[i])) return 0;
        any |= mask[i];
    }
    return any != 0; /* an interface with no address or mask accepts nobody */
}

int aw_json_escape(char *out, size_t cap, const char *src)
{
    size_t n = 0;

    for (; *src; src++) {
        unsigned char c = (unsigned char)*src;
        if (c == '"' || c == '\\') {
            if (n + 2 >= cap) return -1;
            out[n++] = '\\';
            out[n++] = (char)c;
        } else if (c < 0x20) {
            if (n + 6 >= cap) return -1;
            n += (size_t)snprintf(out + n, 7, "\\u%04x", c);
        } else {
            if (n + 1 >= cap) return -1;
            out[n++] = (char)c;
        }
    }
    if (n >= cap) return -1;
    out[n] = 0;
    return (int)n;
}

int aw_portal_status_json(char *out, size_t cap, const aw_status_t *s)
{
    char ssid[200], helper[80], ap[80];
    int n;

    if (aw_json_escape(ssid, sizeof(ssid), s->ssid ? s->ssid : "") < 0 ||
        aw_json_escape(helper, sizeof(helper), s->helper ? s->helper : "") < 0 ||
        aw_json_escape(ap, sizeof(ap), s->ap_name ? s->ap_name : "") < 0) {
        return -1;
    }
    n = snprintf(out, cap,
                 "{\"product\":\"Aether WiFi Adapter\",\"version\":\"%s\",\"update\":\"%s\",\"variant\":\"%s\",\"mode\":\"%s\","
                 "\"ssid\":\"%s\",\"pass_set\":%s,\"ip\":\"%s\",\"rssi\":%d,\"bssid\":\"%s\",\"channel\":%d,\"ap\":\"%s\",\"helper\":\"%s\","
                 "\"admin_set\":%s,\"pending_restart\":%s,\"uptime_s\":%lu,"
                 "\"port\":{\"linked\":%s,\"awake\":%s,\"mode\":%d,\"last_contact_ms\":%ld,\"frames\":%lu,"
                 "\"steps\":%lu,\"up_ok\":%lu,\"up_bytes\":%lu,\"up_refused\":%lu,\"up_dup\":%lu,"
                 "\"down_ok\":%lu,\"down_bytes\":%lu,\"down_resent\":%lu,\"dropped\":%lu,\"knocks\":%lu,"
                 "\"sleeps\":%lu,\"worst_answer_us\":%lu.%lu,\"up_per_s\":%lu,\"down_per_s\":%lu},"
                 "\"fw\":{\"slot\":\"%s\",\"slot_size\":%lu,\"image_size\":%lu}}",
                 s->version, s->update ? s->update : "", s->variant, s->mode, ssid, s->pass_set ? "true" : "false", s->ip ? s->ip : "",
                 s->rssi, s->bssid ? s->bssid : "", s->channel, ap, helper, s->admin_set ? "true" : "false", s->pending_restart ? "true" : "false",
                 (unsigned long)s->uptime_s, s->port_linked ? "true" : "false", s->port_awake ? "true" : "false",
                 s->port_mode, (long)s->last_contact_ms, (unsigned long)s->frames, (unsigned long)s->steps,
                 (unsigned long)s->up_ok, (unsigned long)s->up_bytes, (unsigned long)s->up_refused,
                 (unsigned long)s->up_dup, (unsigned long)s->down_ok, (unsigned long)s->down_bytes,
                 (unsigned long)s->down_resent, (unsigned long)s->dropped, (unsigned long)s->knocks,
                 (unsigned long)s->sleeps, (unsigned long)(s->worst_answer_us_x10 / 10),
                 (unsigned long)(s->worst_answer_us_x10 % 10), (unsigned long)s->up_per_s,
                 (unsigned long)s->down_per_s,
                 s->slot ? s->slot : "", (unsigned long)s->slot_size, (unsigned long)s->image_size);
    return (n < 0 || (size_t)n >= cap) ? -1 : n;
}

size_t aw_dns_reply(const uint8_t *q, size_t qlen, const uint8_t ip[4], uint8_t *out, size_t cap)
{
    size_t p = 12, n;
    int is_a;

    if (qlen < 17 || (q[2] & 0x80) || (q[2] & 0x78) != 0) return 0; /* queries with opcode 0 only */
    if (q[4] != 0 || q[5] != 1) return 0;                           /* exactly one question */
    while (p < qlen && q[p]) {
        if (q[p] & 0xC0) return 0; /* no compression in a question */
        p += (size_t)q[p] + 1;
    }
    if (p + 5 > qlen) return 0;
    p += 5; /* root label, type, class */
    is_a = q[p - 4] == 0 && q[p - 3] == 1 && q[p - 2] == 0 && q[p - 1] == 1;
    n = p + (is_a ? 16u : 0u);
    if (cap < n) return 0;
    memcpy(out, q, p);
    out[2] = (uint8_t)(0x84 | (q[2] & 0x01)); /* response, authoritative, recursion-desired copied */
    out[3] = 0;
    out[6] = 0; out[7] = (uint8_t)is_a;
    out[8] = out[9] = out[10] = out[11] = 0;
    if (is_a) {
        static const uint8_t rr[12] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 30, 0, 4};
        memcpy(out + p, rr, 12);
        memcpy(out + p + 12, ip, 4);
    }
    return n;
}
