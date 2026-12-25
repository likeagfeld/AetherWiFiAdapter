/* SPDX-License-Identifier: GPL-3.0-only
 * ae_ini against Python's configparser as netlink.py uses it (oracle.h), and its own limits. */
#include "ae_ini.h"
#include "at.h"
#include "oracle.h"

static ae_ini_t ini;
static char pool[65536], out[65536];

static int cmp_line(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }
static void esc(char **o, const char *s)
{
    for (; *s; s++) {
        if (*s == '\\') { *(*o)++ = '\\'; *(*o)++ = '\\'; }
        else if (*s == '\n') { *(*o)++ = '\\'; *(*o)++ = 'n'; }
        else if (*s == '\t') { *(*o)++ = '\\'; *(*o)++ = 't'; }
        else if (*s == '\r') { *(*o)++ = '\\'; *(*o)++ = 'r'; }
        else *(*o)++ = *s;
    }
}
/* What netlink.py:372-375 keeps: for every section "server:<code>", its keys (those of DEFAULT included) with
 * the percent rule applied. Returns 0 and the sorted dump, or -1 when the text is refused. */
static int servers_dump(const char *text, size_t n)
{
    static char lines[65536], *at[1024], val[4096];
    char *o = lines;
    int nl = 0;
    out[0] = 0;
    if (ae_ini_parse(&ini, text, n, pool, sizeof pool)) return -1;
    for (int s = 0; s < ini.nsec; s++) {
        if (strncmp(ini.sec[s], "server:", 7)) continue;
        for (int k = 0; k < ini.nkv; k++) {
            const ae_ini_kv_t *kv = &ini.kv[k];
            if (kv->sec != s && kv->sec != ini.defaults) continue;
            if (kv->sec != s && ini.defaults != s) {                 /* a DEFAULT key the section itself has: skip */
                int own = 0;
                for (int j = 0; j < ini.nkv; j++) if (ini.kv[j].sec == s && !strcmp(ini.kv[j].key, kv->key)) own = 1;
                if (own) continue;
            }
            snprintf(val, sizeof val, "%s", ae_ini_get(&ini, s, kv->key));
            if (ae_ini_percent(val)) return -1;
            at[nl++] = o;
            esc(&o, ini.sec[s] + 7); *o++ = '\t'; esc(&o, kv->key); *o++ = '='; esc(&o, val); *o++ = '\n'; *o++ = 0;
        }
    }
    qsort(at, (size_t)nl, sizeof at[0], cmp_line);
    for (int i = 0; i < nl; i++) strcat(out, at[i]);
    return 0;
}

int main(void)
{
    for (int i = 0; i < COUNT(O_INI); i++) {
        int r = servers_dump(O_INI[i].text, O_INI[i].n);
        t_checks++;
        if ((r == 0) != O_INI[i].ok) { t_fails++; printf("FAIL reader \"%s\": %s, python %s (%s, line %d)\n", O_INI[i].name, r ? "refused" : "read", O_INI[i].ok ? "reads it" : "raises", ini.err ? ini.err : "-", ini.err_line); continue; }
        t_checks++;
        if (!r && strcmp(out, O_INI[i].dump)) { t_fails++; printf("FAIL reader \"%s\":\n--- got\n%s--- python\n%s", O_INI[i].name, out, O_INI[i].dump); }
    }
    for (int i = 0; i < COUNT(O_INI_C_REJECTS); i++) CHECK(servers_dump(O_INI_C_REJECTS[i].text, strlen(O_INI_C_REJECTS[i].text)) == -1);

    for (int i = 0; i < COUNT(O_VER); i++) {
        unsigned long long v = ae_ini_version(O_VER[i].text, O_VER[i].n);
        t_checks++;
        if (v != O_VER[i].version) { t_fails++; printf("FAIL version case %d: %llu, want %llu\n", i, v, O_VER[i].version); }
    }
    CHECK_EQ(ae_ini_version(O_REAL_INI, O_REAL_INI_N), 202612210958ULL);
    CHECK_EQ(ae_ini_version("", 0), 0);
    CHECK_EQ(ae_ini_version("version=5", 9), 5);                          /* no line end */
    CHECK_EQ(ae_ini_version("version=5\0version=6\n", 19), 0);            /* a zero byte is not a digit */

    /* the real file: every section and key, by name */
    CHECK_EQ(ae_ini_parse(&ini, O_REAL_INI, O_REAL_INI_N, pool, sizeof pool), 0);
    CHECK_EQ(ini.nsec, 16);
    CHECK_STR(ini.sec[0], "Info");
    CHECK_STR(ini.sec[1], "Metadata");
    CHECK_STR(ae_ini_get(&ini, 1, "version"), "202612210958");
    CHECK_STR(ini.sec[4], "server:199401");
    CHECK_STR(ae_ini_get(&ini, 4, "shared_secret"), "SaturnCoup2025!NetLink#SecretKey");
    CHECK_STR(ae_ini_get(&ini, 15, "name"), "Dragon's Dream");
    CHECK(ae_ini_get(&ini, 15, "shared_secret") == NULL);
    CHECK(ae_ini_get(&ini, 15, "NAME") == NULL);                          /* asked for as stored: lower case */
    CHECK_EQ(ini.err_line, 0);

    /* limits: refused, never written past the end */
    {
        static char big[40000];
        int n = 0;
        const char *t = "[a]\nk = v\n";
        CHECK_EQ(ae_ini_parse(&ini, t, strlen(t), pool, strlen(t) + 2), 0);
        CHECK(ae_ini_parse(&ini, t, strlen(t), pool, strlen(t) + 1) != 0);
        CHECK(ini.err != NULL);
        for (int i = 0; i < AE_INI_MAX_SECTIONS; i++) n += sprintf(big + n, "[s%d]\n", i);
        CHECK_EQ(ae_ini_parse(&ini, big, (size_t)n, pool, sizeof pool), 0);
        CHECK_EQ(ini.nsec, AE_INI_MAX_SECTIONS);
        n += sprintf(big + n, "[one-more]\n");
        CHECK(ae_ini_parse(&ini, big, (size_t)n, pool, sizeof pool) != 0);
        n = sprintf(big, "[s]\n");
        for (int i = 0; i < AE_INI_MAX_KEYS; i++) n += sprintf(big + n, "k%d=v\n", i);
        CHECK_EQ(ae_ini_parse(&ini, big, (size_t)n, pool, sizeof pool), 0);
        CHECK_EQ(ini.nkv, AE_INI_MAX_KEYS);
        n += sprintf(big + n, "more=v\n");
        CHECK(ae_ini_parse(&ini, big, (size_t)n, pool, sizeof pool) != 0);
    }
    /* where the fault is */
    {
        const char *t = "[a]\nk = v\n\nwords only\n[b]\n";
        CHECK(ae_ini_parse(&ini, t, strlen(t), pool, sizeof pool) != 0);
        CHECK_EQ(ini.err_line, 4);
        t = "[a]\nk=1\nK=2\n";
        CHECK(ae_ini_parse(&ini, t, strlen(t), pool, sizeof pool) != 0);
        CHECK_EQ(ini.err_line, 3);
        CHECK(ae_ini_parse(&ini, "[a]\nk=\0x\n", 9, pool, sizeof pool) != 0);   /* a zero byte: not a text file */
    }
    /* the percent rule on its own */
    {
        char a[] = "100%%", b[] = "%", c[] = "a%%b%%%%c", d[] = "x%(y)s", e[] = "plain";
        CHECK_EQ(ae_ini_percent(a), 0); CHECK_STR(a, "100%");
        CHECK_EQ(ae_ini_percent(b), -1);
        CHECK_EQ(ae_ini_percent(c), 0); CHECK_STR(c, "a%b%%c");
        CHECK_EQ(ae_ini_percent(d), -1);
        CHECK_EQ(ae_ini_percent(e), 0); CHECK_STR(e, "plain");
    }
    T_DONE("test_ini");
}
