/* SPDX-License-Identifier: GPL-3.0-only
 * Sign-in bytes, the answer byte, the yes/no words and the PPP flag repair, against what netlink.py itself
 * sent to a listener on the test machine and returned (oracle.h). */
#include "ae_auth.h"
#include "ae_dial.h"
#include "at.h"
#include "oracle.h"

int main(void)
{
    static uint8_t out[1024];
    for (int i = 0; i < COUNT(O_AUTH); i++) {
        int n = ae_auth_frame((const uint8_t *)O_AUTH[i].magic, O_AUTH[i].nmagic, (const uint8_t *)O_AUTH[i].secret, O_AUTH[i].nsecret, out, sizeof out);
        t_checks++;
        if (O_AUTH[i].raised) { if (n != -1) { t_fails++; printf("FAIL sign-in \"%s\": built %d bytes, netlink.py stops\n", O_AUTH[i].name, n); } continue; }
        if (n != (int)O_AUTH[i].nsent || memcmp(out, O_AUTH[i].sent, O_AUTH[i].nsent)) { t_fails++; printf("FAIL sign-in \"%s\": %d bytes, netlink.py sent %d\n", O_AUTH[i].name, n, (int)O_AUTH[i].nsent); }
        t_checks++;
        if (ae_auth_answer_ok((const uint8_t *)O_AUTH[i].answer, O_AUTH[i].nanswer) != O_AUTH[i].relay) { t_fails++; printf("FAIL answer \"%s\"\n", O_AUTH[i].name); }
    }
    CHECK_EQ(ae_auth_frame((const uint8_t *)"AUTH", 4, (const uint8_t *)"", 0, out, sizeof out), 0);      /* no secret: nothing is sent */
    CHECK_EQ(ae_auth_frame((const uint8_t *)"AUTH", 4, (const uint8_t *)"abc", 3, out, 7), -1);           /* needs 8 */
    CHECK_EQ(ae_auth_frame((const uint8_t *)"AUTH", 4, (const uint8_t *)"abc", 3, out, 8), 8);
    CHECK_EQ(ae_auth_answer_ok((const uint8_t *)"\x01\x00", 2), 1);                                         /* only the first byte is the answer */
    CHECK_EQ(ae_auth_answer_ok((const uint8_t *)"\x00\x01", 2), 0);
    CHECK_EQ(ae_auth_answer_ok(NULL, 0), 0);

    /* which servers get a sign-in at all: built through the list, as the firmware does */
    for (int i = 0; i < COUNT(O_KIND); i++) {
        static ae_dial_t d;
        static char scratch[AE_DIAL_SCRATCH(512)], ini[512];
        const ae_route_t *r = NULL;
        int n = snprintf(ini, sizeof ini, "[Metadata]\nversion = 1\n[server:55]\nhost = h.example\nport = 5\n");
        if (O_KIND[i].has_handler) n += snprintf(ini + n, sizeof ini - (size_t)n, "handler = %s\n", O_KIND[i].handler);
        if (O_KIND[i].secret[0] || !strcmp(O_KIND[i].name, "empty secret")) n += snprintf(ini + n, sizeof ini - (size_t)n, "shared_secret = %s\n", O_KIND[i].secret);
        ae_dial_build(&d, ini, (size_t)n, NULL, 0, scratch, sizeof scratch);
        CHECK_EQ(ae_dial_route(&d, "55", &r), AE_R_SERVER);
        if (!r) continue;
        n = r->transparent ? 0 : ae_auth_frame(r->magic, r->magic_len, r->secret, r->secret_len, out, sizeof out);
        t_checks++;
        if (n != (int)O_KIND[i].nfirst) { t_fails++; printf("FAIL kind \"%s\": %d bytes first, netlink.py %d\n", O_KIND[i].name, n, (int)O_KIND[i].nfirst); }
    }

    for (int i = 0; i < COUNT(O_BOOL); i++) { t_checks++; if (ae_truth(O_BOOL[i].text) != O_BOOL[i].on) { t_fails++; printf("FAIL yes/no \"%s\"\n", O_BOOL[i].text); } }
    CHECK_EQ(ae_truth(NULL), 0);

    for (int i = 0; i < COUNT(O_PPP); i++) {
        int flag = 0;
        for (int k = O_PPP[i].first; k < O_PPP[i].first + O_PPP[i].n; k++) {
            size_t n = ae_ppp_fix((const uint8_t *)O_PPP_CHUNK[k].in, O_PPP_CHUNK[k].nin, out, &flag);
            t_checks++;
            if (n != O_PPP_CHUNK[k].nout || memcmp(out, O_PPP_CHUNK[k].out, n) || flag != O_PPP_CHUNK[k].ended) { t_fails++; printf("FAIL ppp case %d chunk %d: %d bytes flag %d, want %d flag %d\n", i, k - O_PPP[i].first, (int)n, flag, (int)O_PPP_CHUNK[k].nout, O_PPP_CHUNK[k].ended); }
        }
    }
    {   /* the worst case fills 2n+1 and no more */
        uint8_t in[100], o2[202];
        int flag = 1;
        memset(in, 'a', sizeof in); for (int i = 1; i < 100; i += 2) in[i] = 0x7e;
        memset(o2, 0xEE, sizeof o2);
        CHECK_EQ(ae_ppp_fix(in, 100, o2, &flag), 151);
        CHECK_EQ(o2[151], 0xEE);
    }
    T_DONE("test_auth");
}
