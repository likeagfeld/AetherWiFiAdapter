/* SPDX-License-Identifier: GPL-3.0-only
 * The updater's rules: the channel file, versions, when it may run, what it remembers. */
#include "ae_upd.h"
#include "at.h"

#define HEX64 "00112233445566778899aabbccddeeff00112233445566778899AABBCCDDEEFF"
static const char GOOD[] =
    "aether-adapter-channel 1\n"
    "version = saturnet-0.7.1+aether.3\n"
    "size = 1250000\n"
    "sha256 = " HEX64 "\n"
    "url = https://example.org/fw/a.bin\n"
    "sig = 3045aabb\n";

static int sig_calls, sig_answer;
static const uint8_t *sig_text; static size_t sig_n, sig_len;
static int sig(void *ctx, const uint8_t *text, size_t n, const uint8_t *s, size_t ns) { (void)ctx; (void)s; sig_calls++; sig_text = text; sig_n = n; sig_len = ns; return sig_answer; }

static const char *with(const char *from, const char *to)   /* GOOD with one piece replaced */
{
    static char t[1024];
    const char *p = strstr(GOOD, from);
    size_t pre = (size_t)(p - GOOD);
    memcpy(t, GOOD, pre); strcpy(t + pre, to); strcat(t, p + strlen(from));
    return t;
}

int main(void)
{
    ae_channel_t c;
    ae_upd_state_t s;
    ae_upd_now_t now = {"https://example.org/channel.txt", "saturnet-0.7.1+aether.2", 0x1E0000, 0, 1};
    const char *t;

    /* ---- the channel file */
    CHECK(ae_channel_parse(&c, GOOD, strlen(GOOD)) == NULL);
    CHECK_STR(c.version, "saturnet-0.7.1+aether.3");
    CHECK_EQ(c.size, 1250000);
    CHECK_EQ(c.sha256[0], 0x00); CHECK_EQ(c.sha256[1], 0x11); CHECK_EQ(c.sha256[15], 0xff); CHECK_EQ(c.sha256[31], 0xff);
    CHECK_STR(c.url, "https://example.org/fw/a.bin");
    CHECK_EQ(c.sig_len, 4); CHECK_EQ(c.sig[0], 0x30); CHECK_EQ(c.sig[3], 0xbb);
    CHECK(c.signed_text == GOOD);
    CHECK_EQ(c.signed_len, (size_t)(strstr(GOOD, "sig = ") - GOOD));     /* everything before the sig line is signed */
    t = with("\n", "\r\n");
    CHECK(ae_channel_parse(&c, t, strlen(t)) == NULL);
    t = with("size = 1250000\n", "size = 1250000\nnote = ignored by old firmware\n");
    CHECK(ae_channel_parse(&c, t, strlen(t)) == NULL);
    CHECK_EQ(c.signed_len, (size_t)(strstr(t, "sig = ") - t));           /* unknown lines are signed as well */
    /* refused */
    t = with("aether-adapter-channel 1", "aether-adapter-channel 2");      CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with("aether-adapter-channel 1\n", "");                             CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with("version = saturnet-0.7.1+aether.3\n", "");                    CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with("size = 1250000\n", "");                                       CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with("sha256 = " HEX64 "\n", "");                                   CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with("url = https://example.org/fw/a.bin\n", "");                   CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with("sig = 3045aabb\n", "");                                       CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with("size = 1250000", "size = 12x");                               CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with("size = 1250000", "size = 0");                                 CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with("size = 1250000", "size = 99999999999");                       CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with(HEX64, "0011");                                                CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with("00112233", "0011223g");                                       CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with("sig = 3045aabb", "sig = 3045aab");                            CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with("sig = 3045aabb", "sig = ");                                   CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with("size = 1250000\n", "size = 1250000\nsize = 5\n");             CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with("sig = 3045aabb\n", "sig = 3045aabb\nversion = saturnet-9+aether.9\n");
    CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);                      /* nothing may follow the signature: it would be unsigned */
    t = with("sig = 3045aabb\n", "sig = 3045aabb\nnote = unsigned words\n");
    CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with("sig = 3045aabb\n", "sig = 3045aabb\n\n");
    CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with("version = saturnet-0.7.1+aether.3", "version = this-version-text-is-far-longer-than-the-field");
    CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    t = with("version = saturnet-0.7.1+aether.3", "version = two words");  CHECK(ae_channel_parse(&c, t, strlen(t)) != NULL);
    CHECK(ae_channel_parse(&c, "", 0) != NULL);
    CHECK(ae_channel_parse(&c, "<html>404</html>", 16) != NULL);
    CHECK(ae_channel_parse(&c, GOOD, strlen(GOOD) - 1) != NULL);            /* cut before the last line end */
    for (size_t cut = 0; cut < strlen(GOOD); cut++) { t_checks++; if (ae_channel_parse(&c, GOOD, cut) == NULL) { t_fails++; printf("FAIL: a channel file cut at %d was accepted\n", (int)cut); } }
    {   /* a sig longer than the field */
        static char big[600]; int n = (int)(strstr(GOOD, "sig = ") - GOOD);
        memcpy(big, GOOD, (size_t)n); n += sprintf(big + n, "sig = ");
        for (int i = 0; i < 81; i++) n += sprintf(big + n, "ab");
        big[n++] = '\n';
        CHECK(ae_channel_parse(&c, big, (size_t)n) != NULL);
    }

    /* ---- versions */
    CHECK(ae_version_cmp("saturnet-0.7.1+aether.3", "saturnet-0.7.1+aether.2") > 0);
    CHECK(ae_version_cmp("saturnet-0.7.1+aether.2", "saturnet-0.7.1+aether.3") < 0);
    CHECK(ae_version_cmp("saturnet-0.7.1+aether.10", "saturnet-0.7.1+aether.9") > 0);    /* numbers, not text */
    CHECK(ae_version_cmp("saturnet-0.7.1+aether.3", "saturnet-0.7.1+aether.3") == 0);
    CHECK(ae_version_cmp("saturnet-0.7.2+aether.1", "saturnet-0.7.1+aether.9") < 0);     /* our number decides first */
    CHECK(ae_version_cmp("saturnet-0.8+aether.4", "saturnet-0.7.1+aether.4") > 0);       /* then his */
    CHECK(ae_version_cmp("saturnet-0.7.1+aether.4", "saturnet-0.7+aether.4") > 0);
    CHECK(ae_version_cmp("saturnet-0.7-t1+aether", "saturnet-0.7.1+aether.1") < 0);      /* today's test build has no number of ours: oldest */
    CHECK(ae_version_cmp("saturnet-0.7.1+aether.1", "saturnet-0.7-t1+aether") > 0);
    CHECK(ae_version_cmp("", "") == 0);
    CHECK(ae_version_cmp("abc", "xyz") == 0);
    CHECK(ae_version_cmp("0.1.0-b", "saturnet-0.7.1+aether.1") < 0);                     /* the Aether firmware's own numbering is not above ours */

    /* ---- may it look now */
    CHECK_EQ(ae_upd_may_check(&now), AE_UPD_GO);
    now.channel_url = "";      CHECK_EQ(ae_upd_may_check(&now), AE_UPD_OFF);
    now.channel_url = NULL;    CHECK_EQ(ae_upd_may_check(&now), AE_UPD_OFF);
    CHECK_STR(AE_CHANNEL_URL, "");                                           /* as shipped: off, until the channel is decided */
    now.channel_url = "https://example.org/channel.txt";
    now.in_call = 1;           CHECK_EQ(ae_upd_may_check(&now), AE_UPD_BUSY);
    now.in_call = 0; now.confirmed = 0; CHECK_EQ(ae_upd_may_check(&now), AE_UPD_ON_TRIAL);
    now.confirmed = 1;

    /* ---- install it? */
    ae_upd_state_init(&s);
    CHECK(ae_channel_parse(&c, GOOD, strlen(GOOD)) == NULL);
    sig_answer = 1; sig_calls = 0;
    CHECK_EQ(ae_upd_decide(&now, &c, &s, sig, NULL), AE_UPD_GO);
    CHECK_EQ(sig_calls, 1);
    CHECK(sig_text == (const uint8_t *)GOOD && sig_n == c.signed_len && sig_len == 4);
    sig_answer = 0;
    CHECK_EQ(ae_upd_decide(&now, &c, &s, sig, NULL), AE_UPD_BAD_SIG);
    CHECK_EQ(ae_upd_decide(&now, &c, &s, NULL, NULL), AE_UPD_BAD_SIG);       /* no checker: never installs */
    sig_answer = 1;
    now.running = "saturnet-0.7.1+aether.3";  CHECK_EQ(ae_upd_decide(&now, &c, &s, sig, NULL), AE_UPD_NOT_NEWER);
    now.running = "saturnet-0.7.1+aether.4";  CHECK_EQ(ae_upd_decide(&now, &c, &s, sig, NULL), AE_UPD_NOT_NEWER);   /* never backwards */
    now.running = "saturnet-0.7.1+aether.2";
    now.in_call = 1;           CHECK_EQ(ae_upd_decide(&now, &c, &s, sig, NULL), AE_UPD_BUSY);
    now.in_call = 0;
    now.confirmed = 0;         CHECK_EQ(ae_upd_decide(&now, &c, &s, sig, NULL), AE_UPD_ON_TRIAL);
    now.confirmed = 1;
    now.slot_size = 1250000 - 1; CHECK_EQ(ae_upd_decide(&now, &c, &s, sig, NULL), AE_UPD_TOO_BIG);
    now.slot_size = 1250000;   CHECK_EQ(ae_upd_decide(&now, &c, &s, sig, NULL), AE_UPD_GO);
    now.slot_size = 0x1E0000;
    now.channel_url = "";      CHECK_EQ(ae_upd_decide(&now, &c, &s, sig, NULL), AE_UPD_OFF);
    now.channel_url = "https://example.org/channel.txt";
    t = with("url = https://example.org/fw/a.bin", "url = http://example.org/fw/a.bin");
    CHECK(ae_channel_parse(&c, t, strlen(t)) == NULL);
    CHECK_EQ(ae_upd_decide(&now, &c, &s, sig, NULL), AE_UPD_BAD_URL);
    sig_calls = 0; sig_answer = 0;                                           /* the signature is looked at before anything the file says is believed */
    CHECK_EQ(ae_upd_decide(&now, &c, &s, sig, NULL), AE_UPD_BAD_SIG);
    CHECK_EQ(sig_calls, 1);
    sig_answer = 1;
    CHECK(ae_channel_parse(&c, GOOD, strlen(GOOD)) == NULL);

    /* ---- a version that did not come up is not fetched again */
    ae_upd_note_trial(&s, "saturnet-0.7.1+aether.3");
    CHECK_EQ(ae_upd_on_boot(&s, "saturnet-0.7.1+aether.3"), 0);              /* it is running: still on trial, nothing to note */
    CHECK_EQ(ae_upd_decide(&now, &c, &s, sig, NULL), AE_UPD_GO);
    CHECK_EQ(ae_upd_on_boot(&s, "saturnet-0.7.1+aether.2"), 1);              /* the old one is back: the trial failed */
    CHECK_STR(s.trying, "");
    CHECK_STR(s.failed[0], "saturnet-0.7.1+aether.3");
    CHECK_EQ(ae_upd_decide(&now, &c, &s, sig, NULL), AE_UPD_FAILED_BEFORE);
    CHECK_EQ(ae_upd_on_boot(&s, "saturnet-0.7.1+aether.2"), 0);              /* noted once */
    t = with("aether.3", "aether.4");
    CHECK(ae_channel_parse(&c, t, strlen(t)) == NULL);
    CHECK_EQ(ae_upd_decide(&now, &c, &s, sig, NULL), AE_UPD_GO);             /* a later version is tried */
    /* confirmed: the note goes */
    ae_upd_note_trial(&s, "saturnet-0.7.1+aether.4");
    CHECK_EQ(ae_upd_confirm(&s, "saturnet-0.7.1+aether.2"), 0);              /* another version confirming itself is not the trial's success */
    CHECK_STR(s.trying, "saturnet-0.7.1+aether.4");
    CHECK_EQ(ae_upd_confirm(&s, "saturnet-0.7.1+aether.4"), 1);
    CHECK_STR(s.trying, "");
    CHECK_EQ(ae_upd_confirm(&s, "saturnet-0.7.1+aether.4"), 0);
    /* the list of failed versions is short: the oldest goes, the newest stay */
    ae_upd_state_init(&s);
    for (int i = 1; i <= AE_UPD_FAILED_MAX + 2; i++) {
        char v[40]; snprintf(v, sizeof v, "saturnet-0.7.1+aether.%d", 10 + i);
        ae_upd_note_trial(&s, v);
        CHECK_EQ(ae_upd_on_boot(&s, "saturnet-0.7.1+aether.2"), 1);
    }
    {
        int has_last = 0, has_first = 0;
        for (int i = 0; i < AE_UPD_FAILED_MAX; i++) { has_last |= !strcmp(s.failed[i], "saturnet-0.7.1+aether.16"); has_first |= !strcmp(s.failed[i], "saturnet-0.7.1+aether.11"); }
        CHECK(has_last && !has_first);
    }
    {   /* what was read from flash may be anything: wrong magic starts clean, missing end zeros cannot run away */
        ae_upd_state_t junk;
        memset(&junk, 0x41, sizeof junk);
        CHECK_EQ(ae_upd_on_boot(&junk, "saturnet-0.7.1+aether.2"), 1);
        CHECK_EQ(junk.magic, AE_UPD_MAGIC);
        CHECK_STR(junk.trying, "");
        memset(&junk, 0x41, sizeof junk); junk.magic = AE_UPD_MAGIC;
        CHECK_EQ(ae_upd_on_boot(&junk, "saturnet-0.7.1+aether.2"), 1);
        CHECK(strlen(junk.failed[0]) < 32 && strlen(junk.trying) < 32);
        CHECK(ae_channel_parse(&c, GOOD, strlen(GOOD)) == NULL);
        CHECK_EQ(ae_upd_decide(&now, &c, &junk, sig, NULL), AE_UPD_GO);
    }
    CHECK_EQ(ae_upd_next_s(1), AE_UPD_CHECK_S);
    CHECK_EQ(ae_upd_next_s(0), AE_UPD_RETRY_S);
    for (int w = 0; w <= AE_UPD_ON_TRIAL; w++) CHECK(ae_upd_text(w)[0] != 0);
    CHECK(ae_upd_text(99)[0] != 0);
    T_DONE("test_upd");
}
