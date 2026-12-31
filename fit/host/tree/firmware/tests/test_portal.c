#include "t.h"
#include "aw_portal.h"

/* ---- mock settings store ---- */
typedef struct { char key[16]; uint8_t val[80]; size_t len; int used; } slot_t;
static slot_t slots[8];
static int writes, fail_store;

static slot_t *find(const char *k, int make)
{
    for (int i = 0; i < 8; i++) if (slots[i].used && !strcmp(slots[i].key, k)) return &slots[i];
    if (make) for (int i = 0; i < 8; i++) if (!slots[i].used) { slots[i].used = 1; strcpy(slots[i].key, k); return &slots[i]; }
    return NULL;
}
static int s_blob(void *c, const char *k, const uint8_t *v, size_t n)
{
    slot_t *s;
    (void)c;
    if (fail_store) return -1;
    s = find(k, 1);
    memcpy(s->val, v, n); s->len = n; writes++;
    return 0;
}
static int s_str(void *c, const char *k, const char *v) { return s_blob(c, k, (const uint8_t *)v, strlen(v) + 1); }
static int s_erase(void *c, const char *k) { slot_t *s = find(k, 0); (void)c; if (fail_store) return -1; if (s) s->used = 0; writes++; return 0; }
static const aw_store_t st = {s_str, s_blob, s_erase, NULL};
static const char *get(const char *k) { slot_t *s = find(k, 0); return s ? (const char *)s->val : NULL; }
#define BODY(s) (s), strlen(s)

/* both ways back to set-up (the page, the button) go through aw_portal_forget_net */
static void back_to_setup(void)
{
    static const uint8_t salt[16] = {9};

    CHECK_EQ(aw_portal_set_wifi(&st, BODY("ssid=HomeWiFi&pass=longenough")), AW_P_OK);
    CHECK_EQ(aw_portal_set_helper(&st, BODY("host=192.168.1.20&port=20031")), AW_P_OK);
    CHECK_EQ(aw_portal_set_admin(&st, BODY("admin=secret99"), salt), AW_P_OK);
    CHECK_EQ(aw_portal_forget_net(&st), 0);
    CHECK(get(AW_K_SSID) == NULL && get(AW_K_PASS) == NULL);
    CHECK(get(AW_K_HELPER) == NULL && get(AW_K_HPORT) == NULL);
    CHECK(get(AW_K_ADMIN) != NULL);         /* the button takes the password too, by its own call */
    CHECK_EQ(aw_portal_forget_net(&st), 0); /* nothing saved: fine */
    fail_store = 1;
    CHECK_EQ(aw_portal_forget_net(&st), -1);
    fail_store = 0;
    aw_portal_set_admin(&st, BODY("admin="), salt);
}

int main(void)
{
    char out[64];
    static const uint8_t salt[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

    back_to_setup();
    /* form fields */
    CHECK_EQ(aw_form_get(BODY("ssid=Home+Net&pass=p%40ss%2Bword"), "ssid", out, sizeof(out)), 8);
    CHECK(strcmp(out, "Home Net") == 0);
    CHECK_EQ(aw_form_get(BODY("ssid=Home+Net&pass=p%40ss%2Bword"), "pass", out, sizeof(out)), 9);
    CHECK(strcmp(out, "p@ss+word") == 0);
    CHECK_EQ(aw_form_get(BODY("xssid=a&ssid2=b"), "ssid", out, sizeof(out)), -1);
    CHECK_EQ(aw_form_get(BODY("a=1&ssid="), "ssid", out, sizeof(out)), 0);
    CHECK_EQ(aw_form_get(BODY("ssid=abc%4"), "ssid", out, sizeof(out)), -3);
    CHECK_EQ(aw_form_get(BODY("ssid=abc%zz"), "ssid", out, sizeof(out)), -3);
    CHECK_EQ(aw_form_get(BODY("ssid=a%00b"), "ssid", out, sizeof(out)), -3);
    CHECK_EQ(aw_form_get(BODY("ssid=abcdef"), "ssid", out, 6), -2);
    CHECK_EQ(aw_form_get(BODY("ssid=abcde"), "ssid", out, 6), 5);
    CHECK_EQ(aw_form_get("", 0, "ssid", out, sizeof(out)), -1);

    /* WiFi settings */
    CHECK_EQ(aw_portal_set_wifi(&st, BODY("ssid=Home+Net&pass=correct+horse")), AW_P_OK);
    CHECK(strcmp(get(AW_K_SSID), "Home Net") == 0);
    CHECK(strcmp(get(AW_K_PASS), "correct horse") == 0);
    CHECK_EQ(aw_portal_set_wifi(&st, BODY("ssid=Open&pass=")), AW_P_OK);
    CHECK(strcmp(get(AW_K_PASS), "") == 0);
    writes = 0;
    CHECK_EQ(aw_portal_set_wifi(&st, BODY("pass=12345678")), AW_P_MISSING);
    CHECK_EQ(aw_portal_set_wifi(&st, BODY("ssid=&pass=12345678")), AW_P_SSID);
    CHECK_EQ(aw_portal_set_wifi(&st, BODY("ssid=123456789012345678901234567890123&pass=12345678")), AW_P_SSID);
    CHECK_EQ(aw_portal_set_wifi(&st, BODY("ssid=a%0Ab&pass=12345678")), AW_P_SSID);
    CHECK_EQ(aw_portal_set_wifi(&st, BODY("ssid=Home&pass=1234567")), AW_P_PASS);
    CHECK_EQ(aw_portal_set_wifi(&st, BODY("ssid=Home&pass=1234567890123456789012345678901234567890123456789012345678901234")), AW_P_PASS);
    CHECK_EQ(aw_portal_set_wifi(&st, BODY("ssid=Home&pass=%zz")), AW_P_MISSING);
    CHECK_EQ(writes, 0);                                     /* nothing saved from a refused form */
    CHECK(strcmp(get(AW_K_SSID), "Open") == 0);
    CHECK_EQ(aw_portal_set_wifi(&st, BODY("ssid=12345678901234567890123456789012&pass=123456789012345678901234567890123456789012345678901234567890123")), AW_P_OK);
    fail_store = 1;
    CHECK_EQ(aw_portal_set_wifi(&st, BODY("ssid=Home&pass=12345678")), AW_P_STORE);
    fail_store = 0;

    /* helper address */
    CHECK_EQ(aw_portal_set_helper(&st, BODY("host=192.168.1.20&port=20011")), AW_P_OK);
    CHECK(strcmp(get(AW_K_HELPER), "192.168.1.20") == 0);
    CHECK(strcmp(get(AW_K_HPORT), "20011") == 0);
    CHECK_EQ(aw_portal_set_helper(&st, BODY("host=my-pc.local")), AW_P_OK);
    CHECK(strcmp(get(AW_K_HPORT), AW_HELPER_PORT_DEFAULT) == 0);
    CHECK_EQ(aw_portal_set_helper(&st, BODY("host=&port=1")), AW_P_OK);  /* empty = no helper set */
    writes = 0;
    CHECK_EQ(aw_portal_set_helper(&st, BODY("host=bad%20host&port=1")), AW_P_HOST);
    CHECK_EQ(aw_portal_set_helper(&st, BODY("host=a%2Fb")), AW_P_HOST);
    CHECK_EQ(aw_portal_set_helper(&st, BODY("host=a&port=0")), AW_P_PORT);
    CHECK_EQ(aw_portal_set_helper(&st, BODY("host=a&port=65536")), AW_P_PORT);
    CHECK_EQ(aw_portal_set_helper(&st, BODY("host=a&port=12a")), AW_P_PORT);
    CHECK_EQ(aw_portal_set_helper(&st, BODY("host=a&port=123456")), AW_P_PORT);
    CHECK_EQ(aw_portal_set_helper(&st, BODY("port=5")), AW_P_MISSING);
    CHECK_EQ(writes, 0);
    CHECK_EQ(aw_portal_set_helper(&st, BODY("host=a&port=65535")), AW_P_OK);

    /* admin password: stored only as salt + hash, checked from the browser's sign-in header */
    CHECK_EQ(aw_portal_set_admin(&st, BODY("admin=short"), salt), AW_P_ADMIN);
    CHECK(get(AW_K_ADMIN) == NULL);
    CHECK_EQ(aw_portal_set_admin(&st, BODY("admin=open+sesame"), salt), AW_P_OK);
    {
        slot_t *s = find(AW_K_ADMIN, 0);
        CHECK(s && s->len == AW_ADMIN_BLOB);
        CHECK(s && memcmp(s->val, salt, 16) == 0);
        CHECK(s && memmem(s->val, s->len, "open sesame", 11) == NULL);     /* not stored in clear */
        /* "admin:open sesame" */
        CHECK_EQ(aw_portal_auth_ok("Basic YWRtaW46b3BlbiBzZXNhbWU=", s->val), 1);
        /* any user name: ":open sesame" */
        CHECK_EQ(aw_portal_auth_ok("Basic Om9wZW4gc2VzYW1l", s->val), 1);
        /* "admin:open sesamf", "admin:", no colon, wrong scheme, junk, nothing */
        CHECK_EQ(aw_portal_auth_ok("Basic YWRtaW46b3BlbiBzZXNhbWY=", s->val), 0);
        CHECK_EQ(aw_portal_auth_ok("Basic YWRtaW46", s->val), 0);
        CHECK_EQ(aw_portal_auth_ok("Basic b3BlbiBzZXNhbWU=", s->val), 0);
        CHECK_EQ(aw_portal_auth_ok("Bearer YWRtaW46b3BlbiBzZXNhbWU=", s->val), 0);
        CHECK_EQ(aw_portal_auth_ok("Basic !!!!", s->val), 0);
        CHECK_EQ(aw_portal_auth_ok("", s->val), 0);
        CHECK_EQ(aw_portal_auth_ok(NULL, s->val), 0);
        {
            char longh[400];
            memset(longh, 'A', sizeof(longh)); memcpy(longh, "Basic ", 6); longh[399] = 0;
            CHECK_EQ(aw_portal_auth_ok(longh, s->val), 0);
        }
    }
    CHECK_EQ(aw_portal_set_admin(&st, BODY("admin="), salt), AW_P_OK);        /* empty removes it */
    CHECK(get(AW_K_ADMIN) == NULL);
    CHECK_EQ(aw_portal_set_admin(&st, BODY("x=1"), salt), AW_P_MISSING);

    /* local network only */
    {
        static const uint8_t ip[4] = {192, 168, 4, 1}, mask[4] = {255, 255, 255, 0}, none[4] = {0, 0, 0, 0};
        static const uint8_t in[4] = {192, 168, 4, 77}, outside[4] = {192, 168, 5, 77}, wan[4] = {8, 8, 8, 8};
        CHECK_EQ(aw_same_subnet(ip, mask, in), 1);
        CHECK_EQ(aw_same_subnet(ip, mask, outside), 0);
        CHECK_EQ(aw_same_subnet(ip, mask, wan), 0);
        CHECK_EQ(aw_same_subnet(none, none, wan), 0);                          /* interface down: nobody */
    }

    /* status text: escaped, complete, and no password in it */
    {
        static char js[1400];
        aw_status_t s;
        int n;
        memset(&s, 0, sizeof(s));
        s.version = "0.1.0"; s.variant = "net"; s.mode = "home"; s.ssid = "My \"Net\"\\"; s.ip = "192.168.1.50";
        s.helper = "192.168.1.20:20011"; s.ap_name = "Aether-Adapter-1A2B"; s.rssi = -55; s.bssid = "02:00:5e:00:00:0a"; s.channel = 11; s.pass_set = 1;
        s.last_contact_ms = -1; s.up_refused = 3; s.up_per_s = 1440; s.worst_answer_us_x10 = 17; s.slot = "ota_0"; s.slot_size = 0x1E0000;
        n = aw_portal_status_json(js, sizeof(js), &s);
        CHECK(n > 0 && (size_t)n == strlen(js));
        CHECK(strstr(js, "\"ssid\":\"My \\\"Net\\\"\\\\\"") != NULL);
        CHECK(strstr(js, "\"pass_set\":true") != NULL);
        CHECK(strstr(js, "\"rssi\":-55,\"bssid\":\"02:00:5e:00:00:0a\",\"channel\":11,") != NULL);
        CHECK(strstr(js, "\"up_refused\":3") != NULL);
        CHECK(strstr(js, "\"worst_answer_us\":1.7,") != NULL);
        CHECK(strstr(js, "\"last_contact_ms\":-1") != NULL);
        CHECK(js[0] == '{' && js[n - 1] == '}');
        CHECK_EQ(aw_portal_status_json(js, 300, &s), -1);                      /* too small: refused, not cut */
        CHECK_EQ(aw_json_escape(out, sizeof(out), "a\tb"), 8);
        CHECK(strcmp(out, "a\\u0009b") == 0);
        CHECK_EQ(aw_json_escape(out, 4, "abcd"), -1);
    }

    /* set-up mode name answers */
    {
        static const uint8_t ip[4] = {192, 168, 4, 1};
        uint8_t q[64] = {0x12, 0x34, 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, 0,
                         7, 'e', 'x', 'a', 'm', 'p', 'l', 'e', 3, 'c', 'o', 'm', 0, 0, 1, 0, 1};
        uint8_t r[64];
        size_t qn = 29, n = aw_dns_reply(q, qn, ip, r, sizeof(r));
        CHECK_EQ(n, qn + 16);
        CHECK(r[0] == 0x12 && r[1] == 0x34);
        CHECK_EQ(r[2] & 0x80, 0x80);
        CHECK_EQ(r[7], 1);
        CHECK(memcmp(r + n - 4, ip, 4) == 0);
        CHECK_EQ(aw_dns_reply(q, qn, ip, r, qn + 15), 0);                      /* no room: silent */
        q[26] = 28;                                                            /* AAAA: empty answer */
        n = aw_dns_reply(q, qn, ip, r, sizeof(r));
        CHECK_EQ(n, qn);
        CHECK_EQ(r[7], 0);
        q[26] = 1; q[2] |= 0x80;                                               /* a response: ignored */
        CHECK_EQ(aw_dns_reply(q, qn, ip, r, sizeof(r)), 0);
        q[2] = 0x01;
        CHECK_EQ(aw_dns_reply(q, 20, ip, r, sizeof(r)), 0);                    /* cut short */
        CHECK_EQ(aw_dns_reply(q, 5, ip, r, sizeof(r)), 0);
        q[12] = 0xC0;                                                          /* compressed name in a question */
        CHECK_EQ(aw_dns_reply(q, qn, ip, r, sizeof(r)), 0);
    }
    T_DONE("test_portal");
}
