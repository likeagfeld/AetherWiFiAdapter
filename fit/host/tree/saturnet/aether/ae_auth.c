/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: see ae_auth.h. */
#include "ae_auth.h"
#include <string.h>

int ae_auth_frame(const uint8_t *magic, size_t nmagic, const uint8_t *secret, size_t nsecret, uint8_t *out, size_t cap)
{
    if (nsecret == 0) return 0;
    if (nsecret > 255 || nmagic + 1 + nsecret > cap) return -1;
    memcpy(out, magic, nmagic);
    out[nmagic] = (uint8_t)nsecret;
    memcpy(out + nmagic + 1, secret, nsecret);
    return (int)(nmagic + 1 + nsecret);
}

int ae_auth_answer_ok(const uint8_t *answer, size_t n)
{
    return n >= 1 && answer[0] == 0x01;
}

int ae_truth(const char *v)
{
    static const char *const yes[] = {"true", "1", "yes"};
    if (!v) return 0;
    for (int i = 0; i < 3; i++) {
        const char *a = v, *b = yes[i];
        while (*a && *b && ((*a >= 'A' && *a <= 'Z') ? *a + 32 : *a) == *b) { a++; b++; }
        if (!*a && !*b) return 1;
    }
    return 0;
}

size_t ae_ppp_fix(const uint8_t *in, size_t n, uint8_t *out, int *flag)
{
    size_t o = 0;
    if (n == 0) return 0;                                  /* nothing in: nothing out, and the note stays */
    if (*flag && in[0] != 0x7e) out[o++] = 0x7e;
    for (size_t i = 0; i < n; i++) {
        if (in[i] != 0x7e) { out[o++] = in[i]; continue; }
        if (i && in[i - 1] == 0x7e) continue;              /* a run counts once */
        out[o++] = 0x7e;
        out[o++] = 0x7e;
    }
    *flag = in[n - 1] == 0x7e;
    return o;
}
