/* SPDX-License-Identifier: GPL-3.0-only
 * What may be here, the full firmware's way into the flash, and what starts next. */
#include "door.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aw_self.h"
#include "aw_self_ca.h"
#include "aw_self_keys.h"
#ifdef AEDOOR_REHEARSE
#include "br_rehearse.h"                /* only the BlueRetro inside the chooser's file */
#else
#include "br_known.h"
#endif
#include "dg_ops.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/pk.h"

#define ROOM (DG_NVS - DG_FULL)

door_look_t door_seen;
static SemaphoreHandle_t lock;          /* dg_core has one buffer: one caller at a time */
static char full[33];
static volatile int fetching, kept;
static const char *text = "";
#define LOCK()   xSemaphoreTake(lock, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(lock)

/* ---- reading back what is in the flash */
/* the digest over n bytes from `at`; the first 16 of them may come from memory instead (see f_end) */
static int digest(uint32_t at, uint32_t n, const uint8_t *first, uint8_t out[32])
{
    static uint8_t b[4096]; aw_sha256_t s; uint32_t k;

    aw_sha256_init(&s);
    for (uint32_t i = 0; i < n; i += k) {
        k = n - i < sizeof(b) ? n - i : sizeof(b);
        if (esp_flash_read(NULL, b, at + i, k) != ESP_OK) return 1;
        if (!i && first) memcpy(b, first, 16);
        aw_sha256_update(&s, b, k);
    }
    aw_sha256_final(&s, out);
    return 0;
}
static void full_look(void)
{
    dg_image m;

    full[0] = 0;
    if (!dg_image_check(&dg_flash, DG_FULL, DG_NVS, DG_NAME_ONE, &m) && esp_flash_read(NULL, full, DG_FULL + 48, 32) == ESP_OK) full[32] = 0;
    else full[0] = 0;
}

/* ---- is this an adapter the Door may stay on? Nothing is written before this is answered with yes */
static int revision_ok(unsigned r)
{
#ifdef DG_TEST
    if (r == 300) return 1;             /* the emulated chip */
#endif
    return r == 100;                    /* the only one a real adapter has shown */
}
static int flash_ok(uint32_t id)
{
#ifdef DG_TEST
    if (id >> 16 == 0xC8) return 1;     /* the emulated one */
#endif
    return id >> 16 == 0x5E;            /* the only maker a real adapter has shown */
}
void door_look(void)
{
    esp_chip_info_t c; uint32_t id = 0; dg_image m; uint8_t is[32], said[32]; size_t b = 0;

    lock = xSemaphoreCreateMutex();
    kept = !dg_started.once;
    full_look();
    esp_chip_info(&c);
    esp_err_t e = esp_flash_read_id(NULL, &id);
#ifdef DG_TEST                          /* orders 22 and 23: another chip, another flash */
    dg_orders o;
    if (esp_flash_read(NULL, &o, DG_ORDERS, sizeof(o)) == ESP_OK && o.magic == 0x54534554) { if (o.todo == 22) c.revision = 301; if (o.todo == 23) id = 0xEF4016; }
#endif
#define NO(...) do { snprintf(door_seen.why, sizeof(door_seen.why), __VA_ARGS__); door_seen.ok = kept; return; } while (0)      /* one that is in use here stays usable */
    if (c.model != CHIP_ESP32 || !revision_ok(c.revision)) NO("its chip (revision %u.%u) has not been tested yet", c.revision / 100u, c.revision % 100u);
    if (e != ESP_OK || (id & 0xFF) != 0x16) NO("its memory is not the 4 MB kind");
    if (!flash_ok(id)) NO("its memory (maker %02x) has not been tested yet", (unsigned)(id >> 16) & 0xFFu);
    if (dg_image_check(&dg_flash, DG_FACTORY, DG_FACTORY_END, NULL, &m) || digest(DG_FACTORY, m.end - DG_FACTORY - 32, NULL, is) ||
        esp_flash_read(NULL, said, m.end - 32, 32) != ESP_OK || memcmp(is, said, 32)) NO("the BlueRetro on it could not be checked");
    for (size_t i = 0; i < sizeof(br_known) / sizeof(br_known[0]); i++)
        if (!memcmp(br_known[i].sha, is, 32)) { b = i; strlcpy(door_seen.blueretro, br_known[i].v, sizeof(door_seen.blueretro)); }
    if (!door_seen.blueretro[0]) NO("the BlueRetro on it is not one of the official versions we know");
    /* the program that starts everything, at 0x1000: it has to be the one this version came with (the rehearsal's list names none: there it is our own) */
    if (br_known[b].boot_n && (digest(0x1000, br_known[b].boot_n, NULL, is) || memcmp(br_known[b].boot, is, 32))) NO("the program that starts it is not the one of this BlueRetro version");
    door_seen.ok = 1;
}
const char *door_full(void) { return full; }
int door_kept(void) { return kept; }
int door_busy(void) { return fetching; }
const char *door_text(void) { return text; }

/* ---- the full firmware's place. Its first 16 bytes are written last, after everything was read back: what is cut off
 * never looks like a program */
static struct { uint32_t at, clean, want; uint8_t head[16], sha[32], use_sha; } w;
static int f_begin(void *c, uint32_t n)
{
    (void)c;
    if (n > ROOM || !door_seen.ok) return -1;
    w.at = w.clean = DG_FULL; w.want = n; full[0] = 0;
    return 0;
}
static int f_write(void *c, const uint8_t *d, size_t n)
{
    static uint8_t none[16];

    (void)c;
    if (n > DG_FULL + w.want - w.at) return -1;
    while (w.clean < w.at + n) {
        if (esp_flash_erase_region(NULL, w.clean, DG_SECTOR) != ESP_OK) return -1;
        w.clean += DG_SECTOR;
    }
    if (w.at == DG_FULL) {
        if (n < 16) return -1;
        memcpy(w.head, d, 16); memset(none, 0xFF, 16);
        if (esp_flash_write(NULL, none, w.at, 16) != ESP_OK || (n > 16 && esp_flash_write(NULL, d + 16, w.at + 16, n - 16) != ESP_OK)) return -1;
    } else if (esp_flash_write(NULL, d, w.at, n) != ESP_OK) return -1;
    w.at += n;
    return 0;
}
static int f_end(void *c)
{
    uint8_t is[32], said[32]; int bad;

    (void)c;
    if (w.at != DG_FULL + w.want || w.want < 64) return -1;
    LOCK();
    bad = digest(DG_FULL, w.want - 32, w.head, is) || esp_flash_read(NULL, said, w.at - 32, 32) != ESP_OK || memcmp(is, said, 32) ||
          (w.use_sha && (digest(DG_FULL, w.want, w.head, is) || memcmp(is, w.sha, 32))) ||
          esp_flash_write(NULL, w.head, DG_FULL, 16) != ESP_OK;
    if (!bad) full_look();
    UNLOCK();
    return bad || !full[0] ? -1 : 0;
}
static int f_boot(void *c) { (void)c; return 0; }       /* what starts is decided by "keep", never by an upload */
static void f_abort(void *c) { (void)c; }
static const aw_update_ops_t ops = { f_begin, f_write, f_end, f_boot, f_abort, NULL };

/* ---- by hand: the signed file first, then the image in pieces */
static int sig_ok(void *c, const uint8_t *t, size_t n, const uint8_t *sig, size_t ns)
{
    uint8_t h[32]; aw_sha256_t s; int good = 0;

    (void)c;
    aw_sha256_init(&s); aw_sha256_update(&s, t, n); aw_sha256_final(&s, h);
    for (int k = 0; k < AW_SELF_KEYS && !good; k++) {
        mbedtls_pk_context pk;

        mbedtls_pk_init(&pk);
        good = mbedtls_pk_parse_public_key(&pk, AW_SELF_KEY[k], sizeof(AW_SELF_KEY[k])) == 0 && mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, h, sizeof(h), sig, ns) == 0;
        mbedtls_pk_free(&pk);
    }
    return good;
}
static const ae_upd_now_t now_ = { .channel_url = DOOR_URL, .running = "0", .slot_size = ROOM, .in_call = 0, .confirmed = 1, .project = DG_NAME_ONE };
static ae_upd_state_t none_;            /* no list of failed versions: the owner is here and decides */
static uint32_t want;
const char *door_signed(const char *t, size_t n)
{
    static char keep[AW_SELF_FILE_MAX + 1]; static ae_channel_t ch; int r;

    want = 0;
    if (!door_seen.ok || fetching) return "Not now.";
    if (n == 0 || n > AW_SELF_FILE_MAX) return "This is not one of our firmware files.";
    memcpy(keep, t, n); keep[n] = 0;
    if (ae_channel_parse(&ch, keep, n) != NULL) return "This is not one of our firmware files.";
    ae_upd_state_init(&none_);
    r = ae_upd_decide(&now_, &ch, &none_, sig_ok, NULL);
    if (r != AE_UPD_GO) return aw_self_text(r);
    memcpy(w.sha, ch.sha256, 32); w.use_sha = 1; want = ch.size; text = "";
    aw_pieces_init(door_pieces(), &ops, DG_NAME_ONE, ROOM);
    return NULL;
}
uint32_t door_want(void) { return want; }
aw_pieces_t *door_pieces(void) { static aw_pieces_t p; return &p; }

/* ---- over the internet */
static esp_tls_t *tls;
static volatile uint32_t f_have, f_total;
static int c_connect(void *c, const char *host)
{
    esp_tls_cfg_t cfg = { .cacert_buf = (const unsigned char *)AW_SELF_CA, .cacert_bytes = sizeof(AW_SELF_CA), .non_block = true, .timeout_ms = 10000 };
    int r;

    (void)c;
    if (!tls && !(tls = esp_tls_init())) return -1;
    r = esp_tls_conn_new_async(host, (int)strlen(host), 443, &cfg, tls);
    if (r == 0) { vTaskDelay(pdMS_TO_TICKS(20)); return 0; }
    if (r < 0) {
        int code = 0, flags = 0; esp_tls_error_handle_t e = NULL;

        if (esp_tls_get_error_handle(tls, &e) == ESP_OK) (void)esp_tls_get_and_clear_last_error(e, &code, &flags);
        return flags ? -2 : -1;
    }
    return 1;
}
static int c_send(void *c, const char *d, size_t n)
{
    size_t at = 0;

    (void)c;
    for (int i = 0; at < n && i < 200; i++) {
        ssize_t k = esp_tls_conn_write(tls, d + at, n - at);

        if (k > 0) at += (size_t)k;
        else if (k == ESP_TLS_ERR_SSL_WANT_READ || k == ESP_TLS_ERR_SSL_WANT_WRITE) vTaskDelay(pdMS_TO_TICKS(20));
        else return -1;
    }
    return at == n;
}
static int c_read(void *c, uint8_t *d, size_t cap)
{
    ssize_t k = esp_tls_conn_read(tls, d, cap);

    (void)c;
    if (k == ESP_TLS_ERR_SSL_WANT_READ || k == ESP_TLS_ERR_SSL_WANT_WRITE) { vTaskDelay(pdMS_TO_TICKS(20)); return 0; }
    return k > 0 ? (int)k : -1;
}
static void c_close(void *c) { (void)c; if (tls) (void)esp_tls_conn_destroy(tls); tls = NULL; }
static int c_stop(void *c) { (void)c; f_have = f_total ? w.at - DG_FULL : 0; return 0; }
static int c_room(void *c) { (void)c; return heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) >= 20000; }
static uint32_t c_now(void *c) { (void)c; return (uint32_t)(esp_timer_get_time() / 1000); }
static int c_save(void *c, const ae_upd_state_t *s) { (void)c; (void)s; return 0; }
static int g_begin(void *c, uint32_t n) { f_total = n; return f_begin(c, n); }
static void fetch_task(void *arg)
{
    aw_self_t *s = malloc(sizeof(*s)); int r = AW_SELF_NO_ROOM;

    (void)arg;
    if (s) {
        static aw_self_port_t p;

        p = (aw_self_port_t){ NULL, c_connect, c_send, c_read, c_close, c_stop, c_room, c_now, sig_ok, c_save, ops };
        p.flash.begin = g_begin;
        ae_upd_state_init(&none_);
        r = aw_self_run(s, &p, &now_, &none_);
        free(s);
    }
    text = r == AW_SELF_INSTALLED ? (full[0] ? "" : "This firmware can't run beside BlueRetro. A newer one is needed.") : r == AW_SELF_FLASH ? "It could not be stored. Try again." : aw_self_text(r);
    f_total = f_have = 0;
    __sync_synchronize();
    fetching = 0;
    vTaskDelete(NULL);
}
int door_fetch(void)
{
    if (!door_seen.ok || fetching || strcmp(door_net_state(), "home")) return 1;
    fetching = 1; w.use_sha = 0; want = 0; text = ""; f_total = f_have = 0;
    aw_pieces_init(door_pieces(), &ops, DG_NAME_ONE, ROOM);
    if (xTaskCreatePinnedToCore(fetch_task, "fetch", 9216, NULL, 2, NULL, 0) != pdPASS) { fetching = 0; return 1; }
    return 0;
}
uint32_t door_have(uint32_t *total)
{
    *total = fetching ? f_total : aw_pieces_total(door_pieces());
    return fetching ? f_have : aw_pieces_have(door_pieces());
}

/* ---- what starts next */
int door_keep(void)
{
    int r = 1;

    if (!door_seen.ok || fetching || kept || !full[0]) return 1;
    LOCK(); r = dg_keep(&dg_flash); UNLOCK();
    if (!r) kept = 1;
    return r;
}
int door_start(void)
{
    int r;

    if (!kept || fetching || !full[0]) return 1;
    LOCK(); r = dg_confirm(&dg_flash); UNLOCK();
    return r;
}
int door_back(void)
{
    dg_image m; int r;

    LOCK();
    r = kept && (dg_image_check(&dg_flash, DG_FACTORY, DG_FACTORY_END, NULL, &m) || dg_back(&dg_flash));      /* not kept: BlueRetro starts next anyway */
    UNLOCK();
    if (!r) kept = 0;
    return r;
}
void door_well(void)
{
    /* after three failed starts of the full firmware the count stays: three more, and BlueRetro is back without anybody's help */
    if (!kept || dg_started.why == DG_FAILED_STARTS) return;
    LOCK(); (void)dg_confirm(&dg_flash); UNLOCK();
}
