/* SPDX-License-Identifier: GPL-3.0-only
 * From the form on the page to the WiFi driver: aw_portal.c, aw_store.c and aw_wifi.c as the chip runs them, ESP-IDF played.
 * Every length the form takes has to come out whole; the longest ones once did not. */
#include "join_stub.h"
#include "t.h"
#include "aw_store.c"
#include "aw_wifi.c"

static struct { char key[16]; uint8_t v[128]; size_t n; } kept[8];
static wifi_config_t told;
static int tells, wmode;

static int at(const char *k) { for (int i = 0; i < 8; i++) if (!strcmp(kept[i].key, k)) return i; return -1; }
esp_err_t nvs_flash_init(void) { return 0; }
esp_err_t nvs_flash_erase(void) { return 0; }
esp_err_t nvs_open(const char *ns, int how, nvs_handle_t *h) { (void)how; CHECK(!strcmp(ns, "aw")); *h = 1; return 0; }
void nvs_close(nvs_handle_t h) { (void)h; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return 0; }
esp_err_t nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t n)
{
    int i = at(k) >= 0 ? at(k) : at("");

    (void)h;
    if (i < 0 || n > sizeof(kept[0].v)) return -1;
    snprintf(kept[i].key, sizeof(kept[i].key), "%s", k); memcpy(kept[i].v, v, n); kept[i].n = n;
    return 0;
}
esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *n)   /* as ESP-IDF: a place too small gets nothing */
{
    int i = at(k);

    (void)h;
    if (i < 0) return ESP_ERR_NVS_NOT_FOUND;
    if (*n < kept[i].n) { *n = kept[i].n; return ESP_ERR_NVS_INVALID_LENGTH; }
    memcpy(v, kept[i].v, *n = kept[i].n);
    return 0;
}
esp_err_t nvs_erase_key(nvs_handle_t h, const char *k) { int i = at(k); (void)h; if (i < 0) return ESP_ERR_NVS_NOT_FOUND; kept[i].key[0] = 0; return 0; }
esp_err_t esp_wifi_set_config(int which, wifi_config_t *c) { if (which == WIFI_IF_STA) { told = *c; tells++; } return 0; }
esp_err_t esp_wifi_set_mode(int m) { wmode = m; return 0; }

static void text(char *o, int n, char from) { for (int i = 0; i < n; i++) o[i] = (char)(from + i % 26); o[n] = 0; }

static void join(int n, int m)
{
    char name[40], pass[70], form[200]; uint8_t want[32] = {0};

    text(name, n, 'A'); text(pass, m, 'a'); memcpy(want, name, (size_t)n);
    CHECK_EQ(aw_portal_set_wifi(aw_store(), form, (size_t)snprintf(form, sizeof(form), "ssid=%s&pass=%s", name, pass)), AW_P_OK);
    memset(&told, 0xEE, sizeof(told)); tells = 0; wmode = -1;
    aw_wifi_start();
    CHECK_EQ(tells, 1); CHECK_EQ(wmode, WIFI_MODE_STA); CHECK(!strcmp(aw_wifi_mode(), "joining"));
    if (memcmp(told.sta.ssid, want, 32)) printf("a name of %d is not what the driver gets\n", n);
    CHECK(!memcmp(told.sta.ssid, want, 32));
    CHECK(!strcmp((char *)told.sta.password, pass));
}

int main(void)
{
    char host[70], got[64], form[120];

    aw_wifi_start();                                    /* nothing saved: set-up mode, no join */
    CHECK_EQ(tells, 0); CHECK_EQ(wmode, WIFI_MODE_AP); CHECK(!strcmp(aw_wifi_mode(), "setup"));
    for (int n = 1; n <= 32; n++) join(n, n % 3 ? 63 : 8);
    join(32, 0); join(5, 63);                           /* the longest, then a short one: nothing of the long one is left */
    CHECK_EQ(aw_portal_set_wifi(aw_store(), "ssid=ABCDEFGHIJKLMNOPQRSTUVWXYZABCDEFG&pass=", 43), AW_P_SSID);     /* 33 */
    for (int n = 1; n <= 63; n++) {                     /* the helper's address, into the place aw_pipe.c and aw_httpd.c give it */
        text(host, n, 'a');
        CHECK_EQ(aw_portal_set_helper(aw_store(), form, (size_t)snprintf(form, sizeof(form), "host=%s&port=20031", host)), AW_P_OK);
        aw_store_get_str(AW_K_HELPER, got, sizeof(got));
        if (strcmp(got, host)) printf("an address of %d is not read back\n", n);
        CHECK(!strcmp(got, host));
    }
    got[0] = 'x'; aw_store_get_str("absent", got, sizeof(got)); CHECK(!got[0]);
    { char small[8] = "xxxxxxx"; aw_store_get_str(AW_K_HELPER, small, sizeof(small)); CHECK(!small[0]); }         /* does not fit: none */
    T_DONE("test_join");
}
