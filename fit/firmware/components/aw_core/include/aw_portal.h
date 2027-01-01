/* Portal logic with no hardware or network calls: form parsing, checks, password hash, status text,
 * the set-up mode DNS answer. Settings go through aw_store_t (NVS on the adapter, a mock in tests). */
#ifndef AW_PORTAL_H
#define AW_PORTAL_H
#include <stddef.h>
#include <stdint.h>

/* settings keys (NVS namespace "aw") */
#define AW_K_SSID "ssid"
#define AW_K_PASS "pass"
#define AW_K_HELPER "helper"
#define AW_K_HPORT "hport"
#define AW_K_ADMIN "admin" /* 16-byte salt + 32-byte SHA-256(salt + password) */

#define AW_ADMIN_BLOB 48u
#define AW_HELPER_PORT_DEFAULT "20011"

typedef struct {
    int (*set_str)(void *ctx, const char *key, const char *val);
    int (*set_blob)(void *ctx, const char *key, const uint8_t *val, size_t len);
    int (*erase)(void *ctx, const char *key);
    void *ctx;
} aw_store_t;

typedef enum {
    AW_P_OK = 0,
    AW_P_MISSING,  /* a field is missing or the form is malformed */
    AW_P_SSID,     /* network name must be 1 to 32 characters */
    AW_P_PASS,     /* WiFi password must be empty (open network) or 8 to 63 characters */
    AW_P_HOST,     /* helper address: letters, digits, dots, hyphens; at most 63 */
    AW_P_PORT,     /* helper port: 1 to 65535 */
    AW_P_ADMIN,    /* admin password: 8 to 63 characters, or empty to remove it */
    AW_P_STORE,    /* the settings store refused */
} aw_p_err_t;

const char *aw_portal_err_text(aw_p_err_t e);

/* application/x-www-form-urlencoded field. Returns the decoded length, -1 if the key is absent,
 * -2 if it does not fit in cap (with the terminating 0), -3 on a bad escape or an embedded 0. */
int aw_form_get(const char *body, size_t len, const char *key, char *out, size_t cap);

aw_p_err_t aw_portal_set_wifi(const aw_store_t *st, const char *body, size_t len);
aw_p_err_t aw_portal_set_helper(const aw_store_t *st, const char *body, size_t len);
/* Back to set-up: the WiFi details and a saved helper address go. 0, or -1 if the store refused one of them. */
int aw_portal_forget_net(const aw_store_t *st);
/* salt: 16 fresh random bytes from the caller. An empty "admin" field removes the password. */
aw_p_err_t aw_portal_set_admin(const aw_store_t *st, const char *body, size_t len, const uint8_t salt[16]);

/* HTTP Basic check against the stored blob. The user name is ignored. 1 = accepted. */
int aw_portal_auth_ok(const char *authorization_header, const uint8_t blob[AW_ADMIN_BLOB]);

/* 1 if peer is on the interface's own subnet (addresses and mask as 4 bytes, network order). */
int aw_same_subnet(const uint8_t ip[4], const uint8_t mask[4], const uint8_t peer[4]);

/* Copies src as JSON string content (no quotes). Returns the length, or -1 if it does not fit. */
int aw_json_escape(char *out, size_t cap, const char *src);

typedef struct {
    const char *version, *variant, *mode; /* mode: "setup", "home", "setup-fallback" */
    const char *update;  /* a newer version that was found and is not installed yet; empty: none */
    const char *ssid, *ip, *helper, *ap_name;
    int rssi;            /* dBm; 0 = not connected */
    const char *bssid;   /* the access point's address; "" = not connected */
    int channel;
    int pass_set, admin_set, pending_restart;
    uint32_t uptime_s;
    int port_linked, port_awake, port_mode;
    int32_t last_contact_ms; /* -1 = never */
    uint32_t frames, steps;              /* frames and steps seen */
    uint32_t up_ok, up_bytes;            /* up payloads taken, and their bytes */
    uint32_t up_refused, up_dup;         /* up frames refused (CRC, header); copies dropped */
    uint32_t down_ok, down_bytes;        /* down payloads the console accepted, and their bytes */
    uint32_t down_resent, dropped;       /* down frames not accepted; bytes dropped (queue full) */
    uint32_t knocks, sleeps;
    uint32_t worst_answer_us_x10;        /* the adapter's slowest answer to a step, 0.1 us */
    uint32_t up_per_s, down_per_s;       /* payload bytes in the last second */
    uint32_t slot_size, image_size;
    const char *slot;
} aw_status_t;

/* Returns the length written, or -1 if it does not fit. Never includes a password. */
int aw_portal_status_json(char *out, size_t cap, const aw_status_t *s);

/* Set-up mode DNS: answers any A question with `ip`, anything else with an empty answer.
 * Returns the reply length, or 0 to stay silent. */
size_t aw_dns_reply(const uint8_t *query, size_t qlen, const uint8_t ip[4], uint8_t *out, size_t cap);

#endif
