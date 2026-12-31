/* SPDX-License-Identifier: GPL-3.0-only
 * signed FILE PROJECT ROOM: the Door's own reading and decision (ae_upd.c, door_inst.c: door_signed) on a signed text, with the public keys in the Door. The sum itself is openssl's */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ae_upd.h"
#include "aw_self.h"
#include "aw_self_keys.h"
static void put(const char *p, const void *b, size_t n) { FILE *f = fopen(p, "wb"); fwrite(b, 1, n, f); fclose(f); }
static int sig_ok(void *c, const uint8_t *t, size_t n, const uint8_t *sig, size_t ns)
{
    (void)c; put("/tmp/st", t, n); put("/tmp/ss", sig, ns);
    for (int k = 0; k < AW_SELF_KEYS; k++) { put("/tmp/sk", AW_SELF_KEY[k], sizeof(AW_SELF_KEY[k])); if (!system("openssl dgst -sha256 -keyform DER -verify /tmp/sk -signature /tmp/ss /tmp/st > /dev/null 2>&1")) return 1; }
    return 0;
}
int main(int c, char **v)
{
    static char b[AW_SELF_FILE_MAX + 1]; static ae_channel_t ch; static ae_upd_state_t none; const char *no; int r; (void)c;
    FILE *f = fopen(v[1], "rb"); size_t n = f ? fread(b, 1, AW_SELF_FILE_MAX, f) : 0;
    const ae_upd_now_t now = { .channel_url = "https://", .running = "0", .slot_size = (uint32_t)strtoul(v[3], NULL, 0), .in_call = 0, .confirmed = 1, .project = v[2] };

    if (!n) { puts("NO: no text"); return 1; }
    if ((no = ae_channel_parse(&ch, b, n))) { printf("NO: %s\n", no); return 1; }
    ae_upd_state_init(&none); r = ae_upd_decide(&now, &ch, &none, sig_ok, NULL);
    printf("%s for %s: decision %d, size %u, sha256 ", r == AE_UPD_GO ? "TAKEN" : "NO", v[2], r, (unsigned)ch.size);
    for (int i = 0; i < 32; i++) printf("%02x", ch.sha256[i]);
    puts(""); return r != AE_UPD_GO;
}
