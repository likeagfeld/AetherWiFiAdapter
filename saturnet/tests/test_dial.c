/* SPDX-License-Identifier: GPL-3.0-only
 * The dial list: the real netlink_config.ini, the merge rule and the dialled-number rules against netlink.py's
 * own results (oracle.h), and the adapter's additions to them (helper route, fixed entries, what is left out). */
#include "ae_dial.h"
#include "ae_ini.h"
#include "at.h"
#include "oracle.h"

#define LIT(s) s, sizeof(s) - 1
static ae_dial_t d;
static char scratch[70000];

static const ae_route_t *find(const char *code)
{
    for (int i = 0; i < d.n; i++) if (!strcmp(d.r[i].code, code)) return &d.r[i];
    return NULL;
}
static const ae_note_t *note(const char *code)
{
    for (int i = 0; i < d.nnote; i++) if (!strcmp(d.note[i].code, code)) return &d.note[i];
    return NULL;
}
static void build(const char *file, const char *mine)
{
    memset(&d, 0xA5, sizeof d);
    ae_dial_build(&d, file, file ? strlen(file) : 0, mine, mine ? strlen(mine) : 0, scratch, sizeof scratch);
}
/* Every entry that came from a file must say what Python read for that code; and no code is missing or extra. */
static void same_as_dump(const char *what, const char *dump)
{
    char v[400], w[32];
    int from_files = 0;
    for (int i = 0; i < d.n; i++) {
        const ae_route_t *r = &d.r[i];
        if (r->src == AE_SRC_FIXED) continue;
        from_files++;
        t_checks++;
        if (!dump_get(dump, r->code, "host", v, sizeof v) && r->why != AE_WHY_LOOPBACK && r->why != AE_WHY_NO_HOST) { t_fails++; printf("FAIL %s: code %s is not in python's table\n", what, r->code); continue; }
        if (dump_get(dump, r->code, "host", v, sizeof v)) CHECK_STR(r->host, v);
        if (dump_get(dump, r->code, "port", v, sizeof v) && r->why == AE_WHY_OK) { snprintf(w, sizeof w, "%u", (unsigned)r->port); CHECK_STR(w, v); }
        if (dump_get(dump, r->code, "name", v, sizeof v)) CHECK_STR(r->name, v); else CHECK_STR(r->name, r->host);
        if (dump_get(dump, r->code, "shared_secret", v, sizeof v)) { CHECK_EQ(r->secret_len, strlen(v)); CHECK(!memcmp(r->secret, v, strlen(v))); } else CHECK_EQ(r->secret_len, 0);
        if (dump_get(dump, r->code, "auth_magic", v, sizeof v)) { CHECK_EQ(r->magic_len, strlen(v)); CHECK(!memcmp(r->magic, v, strlen(v))); } else { CHECK_EQ(r->magic_len, 4); CHECK(!memcmp(r->magic, "AUTH", 4)); }
        CHECK_EQ(r->transparent, dump_get(dump, r->code, "handler", v, sizeof v) && !strcmp(v, "transparent"));
    }
    t_checks++;
    if (from_files != dump_codes(dump)) { t_fails++; printf("FAIL %s: %d codes from files, python has %d\n", what, from_files, dump_codes(dump)); }
}

int main(void)
{
    const ae_route_t *r;
    char num[40];
    int line = 0;
    static char real[8192];
    memcpy(real, O_REAL_INI, O_REAL_INI_N); real[O_REAL_INI_N] = 0;

    /* ---- the real file */
    CHECK(ae_dial_check_file(O_REAL_INI, O_REAL_INI_N, scratch, sizeof scratch, &line) == NULL);
    build(real, NULL);
    CHECK_EQ(d.version, 202612210958ULL);
    CHECK(d.mine_err == NULL);
    same_as_dump("real file", O_INI[COUNT(O_INI) - 2].dump);
    CHECK_STR(O_INI[COUNT(O_INI) - 2].name, "the real netlink_config.ini");
    CHECK_EQ(d.n, 13);                                                  /* 12 in his file + Sega Rally 2 (fixed); Dragon's Dream comes from his file */
    r = find("199401");
    CHECK(r && r->src == AE_SRC_FILE && r->why == AE_WHY_OK && !r->transparent && r->port == 4821 && r->wait_ms == 5000 && !r->fix_ppp);
    if (r) { CHECK_STR(r->name, "Coup"); CHECK_STR(r->host, "saturncoup.duckdns.org"); CHECK_EQ(r->secret_len, 32); CHECK(!memcmp(r->secret, "SaturnCoup2025!NetLink#SecretKey", 32)); }
    r = find("199407");
    CHECK(r && r->transparent && r->secret_len == 0 && r->port == 4827);
    r = find("0118983344");
    CHECK(r && r->src == AE_SRC_FILE && r->transparent && r->port == 21340);
    if (r) { CHECK_STR(r->name, "Dragon's Dream"); CHECK_STR(r->host, "shumania.ddns.net"); }
    r = find("0352002700");
    CHECK(r && r->src == AE_SRC_FIXED && r->transparent && r->port == 21330);
    r = find("199411");
    CHECK(r && r->why == AE_WHY_LOOPBACK);                              /* on a DreamPi itself: listed quietly, never dialled */
    r = find("199412");
    CHECK(r && r->why == AE_WHY_LOOPBACK);
    CHECK_EQ(d.nnote, 0);                                               /* and that is no complaint */
    {
        int usable = 0;
        for (int i = 0; i < d.n; i++) usable += d.r[i].why == AE_WHY_OK;
        CHECK_EQ(usable, 11);
    }

    /* ---- dialled numbers, with the real list: netlink.py's own answers */
    for (int i = 0; i < COUNT(O_DIAL); i++) {
        ae_kind_t k;
        const ae_route_t *got = NULL;
        ae_dial_number(O_DIAL[i].text, num, sizeof num);
        t_checks++;
        if (strcmp(num, O_DIAL[i].dial)) { t_fails++; printf("FAIL dialled \"%s\": looked up \"%s\", netlink.py \"%s\"\n", O_DIAL[i].text, num, O_DIAL[i].dial); }
        k = ae_dial_route(&d, O_DIAL[i].text, &got);
        t_checks++;
        if (!strcmp(O_DIAL[i].dial, "7926")) { if (k != AE_R_HELPER) { t_fails++; printf("FAIL dialled \"%s\": not the helper route\n", O_DIAL[i].text); } continue; }
        if (!strcmp(O_DIAL[i].client, "netlink_server")) {
            int loop = !strcmp(O_DIAL[i].code, "199411") || !strcmp(O_DIAL[i].code, "199412");
            if (k != (loop ? AE_R_REFUSED : AE_R_SERVER) || !got || strcmp(got->code, O_DIAL[i].code)) { t_fails++; printf("FAIL dialled \"%s\": kind %d, netlink.py goes to server %s\n", O_DIAL[i].text, (int)k, O_DIAL[i].code); }
        } else if (k != AE_R_NONE || got) { t_fails++; printf("FAIL dialled \"%s\": kind %d, netlink.py says %s\n", O_DIAL[i].text, (int)k, O_DIAL[i].client); }
    }
    CHECK_EQ(ae_dial_route(&d, "S91=15S92=15DT7926", &r), AE_R_NONE);   /* the caller hands over what follows DT, as SATURNET's modem does */
    CHECK_EQ(ae_dial_route(&d, "7926", &r), AE_R_HELPER);
    CHECK(r == NULL);
    CHECK_EQ(ae_dial_route(&d, "79-26", &r), AE_R_HELPER);
    CHECK_EQ(ae_dial_route(&d, "#7926#", &r), AE_R_NONE);
    CHECK_EQ(ae_dial_route(&d, "199469", &r), AE_R_NONE);               /* Aether's old code: not routed (decided 2026-12-24) */
    CHECK_EQ(ae_dial_route(NULL, "7926", &r), AE_R_HELPER);             /* no list at all: the helper route still works */
    CHECK_EQ(ae_dial_route(NULL, "199401", &r), AE_R_NONE);
    {   /* a number longer than the buffer is cut, not overrun */
        char small[6];
        ae_dial_number("12345678901234567890", small, sizeof small);
        CHECK_STR(small, "12345");
        ae_dial_number("9,1234567890", small, sizeof small);
        CHECK_STR(small, "12345");
    }

    /* ---- the merge: his file wins on the same code, the player's lines only add */
    for (int i = 0; i < COUNT(O_MERGE); i++) {
        build(O_MERGE[i].up, O_MERGE[i].local[0] ? O_MERGE[i].local : NULL);
        same_as_dump(O_MERGE[i].name, O_MERGE[i].dump);
        CHECK_EQ(d.version, 10);
    }
    build(O_MERGE[1].up, O_MERGE[1].local);                             /* "same code: the downloaded one wins" */
    r = find("100");
    CHECK(r && r->src == AE_SRC_FILE);
    if (r) CHECK_STR(r->host, "up.example");
    CHECK(note("100") && note("100")->src == AE_SRC_MINE && note("100")->why == AE_WHY_SAME_CODE);
    CHECK_EQ(d.nnote, 1);
    build(O_MERGE[0].up, O_MERGE[0].local);
    r = find("300");
    CHECK(r && r->src == AE_SRC_MINE && r->why == AE_WHY_OK && r->port == 3);
    CHECK_EQ(d.nnote, 0);
    CHECK_EQ(ae_dial_route(&d, "300", &r), AE_R_SERVER);

    /* ---- nothing stored yet: the fixed entries, and the player's lines still count */
    build(NULL, NULL);
    CHECK_EQ(d.version, 0);
    CHECK_EQ(d.n, 2);
    r = find("0118983344");
    CHECK(r && r->src == AE_SRC_FIXED && r->transparent && r->port == 21340);
    if (r) CHECK_STR(r->host, "shumania.ddns.net");
    CHECK_EQ(ae_dial_route(&d, "011-898-3344", &r), AE_R_SERVER);
    build(NULL, "[server:0118983344]\nhost = mine.example\nport = 7\n[server:5]\nhost = five.example\nport = 5\n");
    r = find("0118983344");
    CHECK(r && r->src == AE_SRC_MINE);                                  /* a fixed entry only fills a code nobody else has */
    CHECK_EQ(d.n, 3);

    /* ---- left out, with the reason */
    build("[Metadata]\nversion = 3\n"
          "[server:7926]\nhost = elsewhere.example\nport = 1\n"
          "[server:1]\nhost = ok.example\nport = 65535\n"
          "[server:2]\nhost = ok.example\nport = 0\n"
          "[server:3]\nhost = ok.example\nport = 65536\n"
          "[server:4]\nhost = ok.example\nport = 12x\n"
          "[server:5]\nport = 5\n"
          "[server:6]\nhost = bad host\nport = 5\n"
          "[server:7]\nhost = ok.example\n"
          "[server:8]\nhost = ok.example\nport = 5\nauth_timeout = soon\n"
          "[server:9]\nhost = localhost\nport = 5\n"
          "[server:10]\nhost = LocalHost\nport = 5\n"
          "[server:11]\nhost = 127.9.9.9\nport = 5\n"
          "[server:12]\nhost = ok.example\nport = 5\nshared_secret = 50%%\n"
          "[server:13]\nhost = ok.example\nport = +21\n"
          "[server:14]\nhandler = transparent\n"
          "[server:15]\nhost = 0.0.0.0\nport = 5\n"
          "[server:has space]\nhost = ok.example\nport = 5\n"
          "[server:]\nhost = ok.example\nport = 5\n",
          "[server:7926]\nhost = mine.example\nport = 2\n");
    CHECK_EQ(ae_dial_route(&d, "7926", &r), AE_R_HELPER);               /* the built-in route wins over both files */
    CHECK(find("7926") == NULL);
    CHECK(note("7926") && note("7926")->why == AE_WHY_HELPER_CODE);
    CHECK(find("1") && find("1")->why == AE_WHY_OK && find("1")->port == 65535);
    CHECK(find("2") && find("2")->why == AE_WHY_BAD_PORT);
    CHECK(find("3") && find("3")->why == AE_WHY_BAD_PORT);
    CHECK(find("4") && find("4")->why == AE_WHY_BAD_PORT);
    CHECK(find("5") && find("5")->why == AE_WHY_NO_HOST);
    CHECK(find("6") && find("6")->why == AE_WHY_BAD_HOST);
    CHECK(find("7") && find("7")->why == AE_WHY_BAD_PORT);              /* a server-type entry needs its port (netlink.py:2111) */
    CHECK(find("8") && find("8")->why == AE_WHY_BAD_WAIT);
    CHECK(find("9") && find("9")->why == AE_WHY_LOOPBACK);
    CHECK(find("10") && find("10")->why == AE_WHY_LOOPBACK);
    CHECK(find("11") && find("11")->why == AE_WHY_LOOPBACK);
    CHECK(find("12") && find("12")->why == AE_WHY_OK && find("12")->secret_len == 3 && !memcmp(find("12")->secret, "50%", 3));
    CHECK(find("13") && find("13")->why == AE_WHY_OK && find("13")->port == 21);   /* python's int() takes a plus sign */
    CHECK(find("14") && find("14")->why == AE_WHY_LOOPBACK);            /* transparent without a host is 127.0.0.1:8020 in netlink.py */
    CHECK(find("15") && find("15")->why == AE_WHY_LOOPBACK);
    CHECK(find("has space") && find("has space")->why == AE_WHY_BAD_CODE);   /* listed, can never be dialled */
    CHECK(find("") && find("")->why == AE_WHY_BAD_CODE);
    CHECK_EQ(d.nnote, 2);                                               /* 7926 twice: his line and the player's */
    CHECK_EQ(ae_dial_route(&d, "2", &r), AE_R_REFUSED);
    CHECK(r && r->why == AE_WHY_BAD_PORT);
    CHECK_EQ(ae_dial_route(&d, "9", &r), AE_R_NONE);                    /* "9" is netlink.py's VPN prefix before any list */
    CHECK_EQ(ae_dial_route(&d, "1", &r), AE_R_SERVER);

    /* "0" and "00" wait for a call before any list is looked at */
    build("[Metadata]\nversion = 3\n[server:0]\nhost = a.example\nport = 1\n[server:00]\nhost = a.example\nport = 1\n[server:000]\nhost = a.example\nport = 1\n", NULL);
    CHECK_EQ(ae_dial_route(&d, "0", &r), AE_R_NONE);
    CHECK_EQ(ae_dial_route(&d, "00", &r), AE_R_NONE);
    CHECK_EQ(ae_dial_route(&d, "000", &r), AE_R_SERVER);

    /* values of one entry */
    build("[Metadata]\nversion = 3\n[server:1]\nhost = a.example\nport = 1\nshared_secret = s\nauth_timeout = 2.5\nppp_fix_delimiters = YES\nauth_magic =\n"
          "[server:2]\nhost = a.example\nport = 2\nauth_timeout = 10\nppp_fix_delimiters = on\nhandler = Transparent\n"
          "[server:3]\nhost = a.example\nport = 3\nauth_timeout = .25\n[server:4]\nhost = a.example\nport = 4\nauth_timeout = 0\n"
          "[server:5]\nhost = a.example\nport = 5\nauth_timeout = -1\n[server:6]\nhost = a.example\nport = 6\nauth_timeout = 99999\n"
          "[server:7]\nhost = 10.0.0.7\nport = 7\nname =\n", NULL);
    r = find("1"); CHECK(r && r->wait_ms == 2500 && r->fix_ppp == 1 && r->magic_len == 0 && r->secret_len == 1);
    r = find("2"); CHECK(r && r->wait_ms == 10000 && r->fix_ppp == 0 && r->transparent == 0);
    r = find("3"); CHECK(r && r->wait_ms == 250);
    r = find("4"); CHECK(r && r->why == AE_WHY_OK && r->wait_ms == 0);
    r = find("5"); CHECK(r && r->why == AE_WHY_BAD_WAIT);
    r = find("6"); CHECK(r && r->why == AE_WHY_OK && r->wait_ms == 600000);           /* capped at ten minutes */
    r = find("7"); CHECK(r && r->why == AE_WHY_OK); if (r) CHECK_STR(r->name, "");   /* an empty name stays empty, as in his log */

    /* a secret of 255 bytes is the longest; 256 is listed but cannot be dialled */
    {
        static char t[1200];
        int n = sprintf(t, "[Metadata]\nversion = 3\n[server:1]\nhost = a.example\nport = 1\nshared_secret = ");
        memset(t + n, 'k', 255); n += 255;
        n += sprintf(t + n, "\n[server:2]\nhost = a.example\nport = 1\nshared_secret = ");
        memset(t + n, 'k', 256); n += 256;
        t[n++] = '\n'; t[n] = 0;
        build(t, NULL);
        CHECK(find("1") && find("1")->why == AE_WHY_OK && find("1")->secret_len == 255);
        CHECK(find("2") && find("2")->why == AE_WHY_SECRET_LONG);
    }

    /* ---- the player's lines unreadable: they add nothing, his file is untouched */
    build(O_MERGE[0].up, "[server:300]\nhost = x.example\nthis line is nothing\n");
    CHECK(d.mine_err != NULL);
    CHECK_EQ(d.mine_err_line, 3);
    CHECK(find("300") == NULL && find("100") != NULL);
    CHECK(ae_dial_check_mine(LIT("[server:300]\nhost = x.example\nthis line is nothing\n"), scratch, sizeof scratch, &line) != NULL);
    CHECK_EQ(line, 3);
    CHECK(ae_dial_check_mine(LIT("[server:300]\nhost = x.example\nport = 3\n"), scratch, sizeof scratch, &line) == NULL);
    CHECK(ae_dial_check_mine(LIT(""), scratch, sizeof scratch, &line) == NULL);                    /* an empty box is fine */
    CHECK(ae_dial_check_mine(LIT("[server:300]\nhost = x.example\nport = 99999\n"), scratch, sizeof scratch, &line) != NULL);   /* an entry that could never be dialled is said at once */
    CHECK(ae_dial_check_mine(LIT("[server:300]\nhost = 127.0.0.1\nport = 3\n"), scratch, sizeof scratch, &line) != NULL);
    CHECK(ae_dial_check_mine(LIT("[server:7926]\nhost = x.example\nport = 3\n"), scratch, sizeof scratch, &line) != NULL);
    CHECK(ae_dial_check_mine(LIT("[Other]\nx = 1\n"), scratch, sizeof scratch, &line) == NULL);

    /* ---- may a download become the stored copy? */
    CHECK(ae_dial_check_file(LIT(""), scratch, sizeof scratch, &line) != NULL);
    CHECK(ae_dial_check_file(LIT("[server:1]\nhost = a.example\nport = 1\n"), scratch, sizeof scratch, &line) != NULL);                        /* no version */
    CHECK(ae_dial_check_file(LIT("[Metadata]\nversion = 4\n"), scratch, sizeof scratch, &line) != NULL);                                        /* no server */
    CHECK(ae_dial_check_file(LIT("[Metadata]\nversion = 4\n[server:1]\nhost = 127.0.0.1\nport = 1\n"), scratch, sizeof scratch, &line) != NULL); /* none usable */
    CHECK(ae_dial_check_file(LIT("[Metadata]\nversion = 4\n[server:1]\nhost = a.example\nport = 1\n"), scratch, sizeof scratch, &line) == NULL);
    CHECK(ae_dial_check_file(LIT("[Metadata]\nversion = 4\n[server:1]\nhost = a.example\nport = 1\nhost = b\n"), scratch, sizeof scratch, &line) != NULL);
    CHECK_EQ(line, 6);
    CHECK(ae_dial_check_file(LIT("<html><body>404: Not Found</body></html>\n"), scratch, sizeof scratch, &line) != NULL);
    CHECK(ae_dial_check_file(LIT("[Metadata]\nversion = 4\n[server:1]\nhost = a.example\nport = 1\n\0"), scratch, sizeof scratch, &line) != NULL);
    {
        static char big[AE_INI_MAX_BYTES + 200];
        int n = sprintf(big, "[Metadata]\nversion = 4\n[server:1]\nhost = a.example\nport = 1\n");
        memset(big + n, ';', sizeof big - (size_t)n);
        for (size_t i = (size_t)n + 60; i < sizeof big; i += 61) big[i] = '\n';
        big[AE_INI_MAX_BYTES - 1] = '\n';
        CHECK(ae_dial_check_file(big, AE_INI_MAX_BYTES, scratch, sizeof scratch, &line) == NULL);
        CHECK(ae_dial_check_file(big, AE_INI_MAX_BYTES + 1, scratch, sizeof scratch, &line) != NULL);
    }
    /* his real file with one line cut off anywhere must never crash, and is taken or refused as a whole */
    for (size_t cut = 0; cut <= O_REAL_INI_N; cut += 7) {
        const char *why = ae_dial_check_file(O_REAL_INI, cut, scratch, 20000, &line);
        memcpy(scratch + 40000, O_REAL_INI, cut); scratch[40000 + cut] = 0;
        ae_dial_build(&d, scratch + 40000, cut, NULL, 0, scratch, 20000);
        t_checks++;
        if (!why && d.version != 202612210958ULL) { t_fails++; printf("FAIL cut at %d: accepted without its version\n", (int)cut); }
    }

    /* ---- more entries than fit: the rest is noted, nothing overruns */
    {
        static char t[30000], guard_before[8], guard_after[8];
        int n = sprintf(t, "[Metadata]\nversion = 3\n");
        (void)guard_before; (void)guard_after;
        for (int i = 0; i < AE_DIAL_MAX + 10; i++) n += sprintf(t + n, "[server:%d]\nhost = h%d.example\nport = %d\n", 1000 + i, i, i + 1);
        build(t, NULL);
        CHECK_EQ(d.n, AE_DIAL_MAX);
        CHECK(d.nnote > 0 && d.note[0].why == AE_WHY_FULL);
        CHECK(d.used <= AE_DIAL_POOL);
        CHECK(find("1000") != NULL && find("1057") == NULL);
        /* long values fill the text space before the count is reached */
        n = sprintf(t, "[Metadata]\nversion = 3\n");
        for (int i = 0; i < 40; i++) {
            n += sprintf(t + n, "[server:%d]\nport = 1\nhost = ", 2000 + i);
            memset(t + n, 'h', 200); n += 200;
            n += sprintf(t + n, ".example\nshared_secret = ");
            memset(t + n, 's', 250); n += 250;
            t[n++] = '\n';
        }
        t[n] = 0;
        build(t, NULL);
        CHECK(d.n > 5 && d.n < 40);
        CHECK(d.used <= AE_DIAL_POOL);
        CHECK(d.nnote > 0 && d.note[d.nnote - 1].why == AE_WHY_FULL);
        for (int i = 0; i < d.n; i++) CHECK(d.r[i].src != AE_SRC_FILE || (strlen(d.r[i].host) == 208 && d.r[i].secret_len == 250));
    }
    CHECK(ae_dial_why_text(AE_WHY_SAME_CODE)[0] && ae_dial_why_text(AE_WHY_LOOPBACK)[0] && ae_dial_why_text(99)[0]);
    CHECK(ae_dial_src_text(AE_SRC_FILE)[0] && ae_dial_src_text(AE_SRC_MINE)[0] && ae_dial_src_text(AE_SRC_FIXED)[0]);
    T_DONE("test_dial");
}
