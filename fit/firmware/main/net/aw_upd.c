/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: see aw_upd.h. One look has its own task, made for it and gone after it; so is its memory. */
#include "aw_upd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aw_back.h"
#include "aw_mchip.h"
#include "aw_net.h"
#include "aw_offer.h"
#include "aw_portal.h"
#include "aw_self.h"
#include "aw_self_ca.h"         /* made by the build: the roots the file's server may hang on */
#include "aw_self_keys.h"       /* made by the build: the public halves of the two signing keys */
#include "aw_upload.h"
#if __has_include("aedoor.h")     /* built with the Door's component: this file may run beside BlueRetro */
#include "aedoor.h"
#include "dg_core.h"
#include "esp_flash.h"
#define WITH_DOOR 1
#else
#define WITH_DOOR 0
#endif
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/pk.h"
#include "nvs.h"
#include "sdkconfig.h"

static const char *TAG = "aw_upd";

#define UPD_STACK 8192
#define UPD_FREE 64000u         /* a secure request took 43,720 at its lowest on the adapter; ours, the checks and a reserve on top */
#define UPD_PIECE 20000u        /* the largest record is 16 KB and some */

static ae_upd_state_t state;
static aw_self_when_t when;
static aw_self_in_t in;
static aw_offer_t offer;
static aw_back_t back;                          /* two slots of our own: locked, it only says so. Beside BlueRetro: with the Door */
static aw_trial_t trial;
static uint8_t watched;                         /* this start of a new version has the watchdog on the main task */
static volatile uint8_t image, dialling;        /* the image comes in; a dial waits for the look to be over */
static volatile uint8_t yield, want, on = 1;
static volatile int came_to = -1;               /* the last look's result; -1: none yet */
static uint32_t looked_ms, frames0;
static esp_tls_t *tls;
static uint32_t low_free;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

/* ---- the port of a look */
static int c_connect(void *c, const char *host)
{
    esp_tls_cfg_t cfg = {0};
    int r;

    (void)c;
    if (tls == NULL && (tls = esp_tls_init()) == NULL) {
        return -1;
    }
    cfg.cacert_buf = (const unsigned char *)AW_SELF_CA;
    cfg.cacert_bytes = sizeof(AW_SELF_CA);
    cfg.non_block = true;
    cfg.timeout_ms = 10000;
    r = esp_tls_conn_new_async(host, (int)strlen(host), 443, &cfg, tls);
    if (r == 0) {
        vTaskDelay(pdMS_TO_TICKS(20));
        return 0;
    }
    if (r < 0) {
        int code = 0, flags = 0;
        esp_tls_error_handle_t e = NULL;

        if (esp_tls_get_error_handle(tls, &e) == ESP_OK) {
            (void)esp_tls_get_and_clear_last_error(e, &code, &flags);
        }
        ESP_LOGW(TAG, "no connection to %s: %d, certificate flags %x", host, code, flags);
        return flags != 0 ? -2 : -1;
    }
    return 1;
}
static int c_send(void *c, const char *d, size_t n)
{
    size_t at = 0;

    (void)c;
    for (int i = 0; at < n && i < 100; i++) {
        ssize_t k = esp_tls_conn_write(tls, d + at, n - at);

        if (k > 0) {
            at += (size_t)k;
        } else if (k == ESP_TLS_ERR_SSL_WANT_READ || k == ESP_TLS_ERR_SSL_WANT_WRITE) {
            vTaskDelay(pdMS_TO_TICKS(20));
        } else {
            return -1;
        }
    }
    return at == n;
}
static int c_read(void *c, uint8_t *d, size_t cap)
{
    ssize_t k = esp_tls_conn_read(tls, d, cap);
    uint32_t fr = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_8BIT);

    (void)c;
    low_free = fr < low_free ? fr : low_free;
    if (k == ESP_TLS_ERR_SSL_WANT_READ || k == ESP_TLS_ERR_SSL_WANT_WRITE) {
        vTaskDelay(pdMS_TO_TICKS(20));
        return 0;
    }
    vTaskDelay(1);                              /* a flash write per piece: the others get their turn */
    return k > 0 ? (int)k : -1;
}
static void c_close(void *c)
{
    (void)c;
    if (tls != NULL) {
        (void)esp_tls_conn_destroy(tls);
        tls = NULL;
    }
}
static int busy_now(void)
{
    const aw_pieces_t *p = aw_ota_pieces();

    /* an upload by hand that nobody goes on with is no reason to wait for ever */
    return aw_mchip_busy() || (aw_pieces_have(p) != 0 && now_ms() - p->last_ms <= AW_PCS_WAIT_MS);
}
static int c_stop(void *c)
{
    uint32_t n;

    (void)c;
    (void)aw_mchip_console_ms(&n);
    return yield || dialling || (image && !offer.asked && n != frames0) || busy_now();
}
static int c_room(void *c)
{
    (void)c;
    return heap_caps_get_free_size(MALLOC_CAP_8BIT) >= UPD_FREE && heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) >= UPD_PIECE;
}
static uint32_t c_now(void *c) { (void)c; return now_ms(); }
static int c_sig(void *c, const uint8_t *text, size_t n, const uint8_t *sig, size_t ns)
{
    uint8_t h[32];
    aw_sha256_t s;
    int good = 0;

    (void)c;
    aw_sha256_init(&s);
    aw_sha256_update(&s, text, n);
    aw_sha256_final(&s, h);
    for (int k = 0; k < AW_SELF_KEYS && !good; k++) {
        mbedtls_pk_context pk;

        mbedtls_pk_init(&pk);
        good = mbedtls_pk_parse_public_key(&pk, AW_SELF_KEY[k], sizeof(AW_SELF_KEY[k])) == 0 &&
               mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, h, sizeof(h), sig, ns) == 0;
        mbedtls_pk_free(&pk);
    }
    return good;
}
static int c_save(void *c, const ae_upd_state_t *s)
{
    (void)c;
    return aw_store()->set_blob(NULL, "u_self", (const uint8_t *)s, sizeof(*s));
}

static void heard(void)
{
    uint32_t t = now_ms(), n;
    int32_t ago = aw_mchip_console_ms(&n);

    in.any = ago >= 0;
    in.heard = t - (uint32_t)(ago >= 0 ? ago : 0);
}
static int c_found(void *c, const char *version)
{
    (void)c;
    heard();
    (void)aw_mchip_console_ms(&frames0);
    image = 1;
    return aw_offer_found(&offer, version, aw_self_quiet(&when, now_ms(), &in));
}
static void c_part(void *c, uint32_t got, uint32_t size) { (void)c; aw_offer_part(&offer, got, size); }

static void look_task(void *arg)
{
    static ae_upd_now_t n;
    static aw_self_port_t p;
    aw_self_t *w = malloc(sizeof(*w));
    uint32_t before = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_8BIT);
    int r = AW_SELF_NO_ROOM;

    (void)arg;
    low_free = before;
    if (w != NULL) {
        n.channel_url = CONFIG_AW_SELF_URL;
        n.running = esp_app_get_description()->version;
        n.slot_size = aw_ota_slot_size();
        n.project = esp_app_get_description()->project_name;
        n.confirmed = 1;                        /* aw_self_tick asked for that */
        p = (aw_self_port_t){NULL, c_connect, c_send, c_read, c_close, c_stop, c_room, c_now, c_sig, c_save, *aw_ota_self_ops(), c_found, c_part};
        r = aw_self_run(w, &p, &n, &state);
        if (r == AW_SELF_THERE) {
            aw_offer_there(&offer, w->ch.version);
        }
        free(w);
    }
    ESP_LOGI(TAG, "%s (%d; memory free %lu before, %lu at its lowest while reading, %lu after; stack bytes never used: %lu)", aw_self_text(r), r,
             (unsigned long)before, (unsigned long)low_free, (unsigned long)heap_caps_get_free_size(MALLOC_CAP_8BIT), (unsigned long)uxTaskGetStackHighWaterMark(NULL));
    image = 0;
    came_to = r;
    looked_ms = now_ms();
    __sync_synchronize();
    want = 2;                                   /* done: the tick takes it from here */
    vTaskDelete(NULL);
}

void aw_upd_start(void)
{
    nvs_handle_t h;
    size_t n = sizeof(state);
    int have = 0;

    ae_upd_state_init(&state);
    if (nvs_open("aw", NVS_READONLY, &h) == ESP_OK) {
        have = nvs_get_blob(h, "u_self", &state, &n) == ESP_OK && n == sizeof(state);
        nvs_close(h);
    }
    if (!have) {
        ae_upd_state_init(&state);
    }
    {
        esp_reset_reason_t why = esp_reset_reason();

        if (ae_upd_on_boot(&state, esp_app_get_description()->version,
                           why != ESP_RST_POWERON && why != ESP_RST_BROWNOUT && why != ESP_RST_EXT && why != ESP_RST_UNKNOWN)) {
            (void)c_save(NULL, &state);
        }
    }
    on = !aw_store_get_u8("u_off");
    trial.on = aw_ota_on_trial() || state.trying[0] != 0;
    if (trial.on) {     /* until it is noted as good, a hang ends in a restart, and that in the version before */
        const esp_task_wdt_config_t w = {.timeout_ms = 90000, .idle_core_mask = 1, .trigger_panic = true};

        watched = esp_task_wdt_reconfigure(&w) == ESP_OK && esp_task_wdt_add(NULL) == ESP_OK;
    }
}

/* "This version is good", from the main task or before a call; whoever takes the trial writes the note. */
static void note(const char *when_)
{
    int64_t t = esp_timer_get_time();
    int bad;

    if (!__atomic_exchange_n(&trial.on, 0, __ATOMIC_ACQ_REL)) {
        return;
    }
    bad = aw_ota_confirm();
    if (!bad && ae_upd_confirm(&state, esp_app_get_description()->version)) {
        bad = c_save(NULL, &state);
    }
    if (bad) {
        trial.on = 1;                           /* the main task tries again */
    }
    ESP_LOGI(TAG, "this version is %s: %s, %lu us", bad ? "NOT NOTED as good" : "good", when_, (unsigned long)(esp_timer_get_time() - t));
}

void aw_upd_no_dial(void) { dialling = 0; }

const char *aw_newer_version(void) { return aw_offer_newer(&offer); }     /* for /api/status (aw_httpd.c) */

int aw_upd_dial(int stands, int32_t since_ms)
{
    static uint32_t since;
    static uint8_t looked;
    uint32_t n;
    int due;

    if (!dialling) {
        since = now_ms();
        dialling = 1;
    }
    if (when.running && want != 2 && now_ms() - since < 1000) {     /* a name's lookup cannot be broken off: the call goes first then */
        looked = 1;
        return 0;
    }
    if (looked && now_ms() - since > 20) {
        ESP_LOGI(TAG, "the dial waited %lu ms for the look to end", (unsigned long)(now_ms() - since));
    }
    looked = 0;
    (void)aw_mchip_console_ms(&n);
    due = aw_trial_dial(&trial, aw_wifi_rssi() != 0, aw_httpd_running(), n, stands, since_ms);
    if (due > 0) {
        note("the Saturn dials");
    }
    if (due != 0) {
        return 0;                               /* after the note too: the dial may have been taken back while it was written */
    }
    dialling = 0;
    return 1;
}

#if WITH_DOOR
/* The original BlueRetro's version as it stands in its own file; "": there is none that could be read */
static void orig_version(char to[33])
{
    esp_app_desc_t d;
    const size_t n = offsetof(esp_app_desc_t, version) + sizeof(d.version);

    to[0] = 0;
    if (esp_flash_read(NULL, &d, DG_FACTORY + sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t), n) == ESP_OK &&
        d.magic_word == ESP_APP_DESC_MAGIC_WORD) {
        memcpy(to, d.version, sizeof(d.version));
        to[sizeof(d.version)] = 0;
    }
}

/* Only the original, and only as far as the Door's component goes: it checks, it writes, and it asks for itself whether a call is up */
static void back_do(int what)
{
    static uint8_t checking;

    if (checking && aedoor_back_state() != AEDOOR_BACK_CHECKING) {
        checking = 0;
        aw_back_done(&back, aedoor_back_state() == AEDOOR_BACK_READY ? 0 : AW_SELF_BAD_IMAGE);
    }
    if (what == AW_BACK_CHECK) {
        checking = aedoor_back_check() == 0;
        if (!checking) {
            aw_back_done(&back, AW_SELF_NO_ROOM);
        }
    }
    if (what == AW_BACK_GO) {
        ESP_LOGW(TAG, "the Saturn asked: back to BlueRetro");
        if (aedoor_back() == 0) {
            esp_restart();
        }
        ESP_LOGE(TAG, "that did not work, this firmware stays");
        aw_back_done(&back, AW_SELF_FLASH);
    }
}
#endif

/* The console's AT%I? and AT%B lines: what this adapter is, how its WiFi stands, and beside BlueRetro the way back to it */
static void back_tick(void)
{
    const char *m = aw_wifi_mode();
    aw_back_list_t *old;
    int what;

    if (aw_mchip_modem.back_line == NULL) {
#if WITH_DOOR
        if (aedoor_here()) {
            char v[33];

            orig_version(v);
            aw_back_init(&back, esp_app_get_description()->version, 'B', v);
            back.state = AW_BACK_IDLE;          /* no list of other versions yet: it is not looked for */
        } else
#endif
        aw_back_init(&back, esp_app_get_description()->version, aw_ota_slot_size() != 0 ? 'C' : '?', "");
        aw_mchip_modem.back = &back;
        __sync_synchronize();
        aw_mchip_modem.back_line = aw_back_line;
    }
    back.wifi = !strcmp(m, "home") ? 2 : !strcmp(m, "joining") ? 1 : !strcmp(m, "setup") ? 0 : 3;
    what = aw_back_turn(&back, aw_mchip_busy(), &old);
#if WITH_DOOR
    back_do(what);
#else
    (void)what;
#endif
}

void aw_upd_tick(int up)
{
    static uint8_t asked;
    uint32_t t = now_ms(), n;
    int32_t ago = aw_mchip_console_ms(&n);
    int rssi = aw_wifi_rssi();

    if (aw_trial_second(&trial, up, aw_upload_hold())) {
        note("up for a while");
    }
    if (watched && trial.on) {
        (void)esp_task_wdt_reset();
    } else if (watched) {
        const esp_task_wdt_config_t w = {.timeout_ms = CONFIG_ESP_TASK_WDT_TIMEOUT_S * 1000, .idle_core_mask = 1, .trigger_panic = false};

        watched = 0;
        (void)esp_task_wdt_delete(NULL);
        (void)esp_task_wdt_reconfigure(&w);
    }
    if (want == 2) {
        want = 0;
        aw_self_done(&when, t, came_to);
        aw_offer_done(&offer, came_to);
    } else if (want == 1 && !asked) {
        aw_self_want(&when);
        asked = 1;
    }
    back_tick();
    in.on = on;
    in.joined = rssi != 0;
    aw_mchip_rssi(rssi);
    in.confirmed = !trial.on;
    in.busy = busy_now() != 0;
    in.any = ago >= 0;
    in.heard = t - (uint32_t)(ago >= 0 ? ago : 0);
    /* offered only when it could be done now: not while a helper waits for a player who comes back */
    if (aw_offer_turn(&offer, &aw_mchip_modem, on && !trial.on && aw_mchip_free(offer.asked), aw_upload_hold())) {
        ESP_LOGI(TAG, "the Saturn asked: restarting into the new version");
        aw_restart_soon();
    }
    in.known = offer.known && !offer.installed;
    in.asked = offer.asked;
    switch (aw_self_tick(&when, t, &in)) {
    case AW_SELF_LOOK:
        asked = 0;
        want = 0;
        yield = 0;
        frames0 = n;
        if (xTaskCreatePinnedToCore(look_task, "aw_upd", UPD_STACK, NULL, 1, NULL, 0) != pdPASS) {
            came_to = AW_SELF_NO_ROOM;
            looked_ms = t;
            aw_self_done(&when, t, came_to);
            aw_offer_done(&offer, came_to);
        }
        break;
    default:
        break;
    }
}

/* An upload by hand goes first: a look that runs is told to stop, and waited for. 0: it has not stopped yet. */
int aw_upload_mine(void)
{
    yield = 1;
    for (int i = 0; when.running && want != 2 && i < 100; i++) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return !when.running || want == 2;
}

esp_err_t aw_upd_get(httpd_req_t *req)
{
    char js[420];
    int wait = want == 1 || when.want;

    snprintf(js, sizeof(js), "{\"on\":%s,\"version\":\"%s\",\"looked_s\":%ld,\"looking\":%s,\"waiting\":%s,\"installed\":%s,\"text\":\"%s\"}",
             on ? "true" : "false", esp_app_get_description()->version, came_to < 0 ? -1L : (long)((now_ms() - looked_ms) / 1000),
             when.running ? "true" : "false", wait ? "true" : "false", when.installed ? "true" : "false", came_to < 0 ? "" : aw_self_text(came_to));
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, js);
}

esp_err_t aw_upd_post(httpd_req_t *req, const char *body, size_t n)
{
    char v[4];
    const char *say = "Send on=0, on=1 or check=1.";
    int ok = 0, k;

    if ((k = aw_form_get(body, n, "on", v, sizeof(v))) == 1 && (v[0] == '0' || v[0] == '1')) {
        on = v[0] == '1';
        aw_store_set_u8("u_off", !on);
        ok = 1;
        say = on ? "The adapter keeps itself up to date." : "The adapter no longer updates itself.";
    } else if (aw_form_get(body, n, "check", v, sizeof(v)) == 1) {
        if (!when.running && want != 2) {
            want = 1;
        }
        ok = 1;
        say = "It looks now, or after the call.";
    }
    {
        char js[160];

        snprintf(js, sizeof(js), "{\"ok\":%s,\"msg\":\"%s\"}", ok ? "true" : "false", say);
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, js);
    }
}
