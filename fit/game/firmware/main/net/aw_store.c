#include "aw_net.h"
#include <string.h>
#include "nvs.h"
#include "nvs_flash.h"

#define NS "aw"

void aw_store_init(void)
{
    esp_err_t e = nvs_flash_init();

    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
}

static int set_blob(void *ctx, const char *key, const uint8_t *val, size_t len)
{
    nvs_handle_t h;
    esp_err_t e;

    (void)ctx;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) {
        return -1;
    }
    e = nvs_set_blob(h, key, val, len);
    if (e == ESP_OK) {
        e = nvs_commit(h);
    }
    nvs_close(h);
    return e == ESP_OK ? 0 : -1;
}

static int set_str(void *ctx, const char *key, const char *val)
{
    return set_blob(ctx, key, (const uint8_t *)val, strlen(val) + 1);
}

static int erase(void *ctx, const char *key)
{
    nvs_handle_t h;
    esp_err_t e;

    (void)ctx;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) {
        return -1;
    }
    e = nvs_erase_key(h, key);
    if (e == ESP_OK) {
        e = nvs_commit(h);
    }
    nvs_close(h);
    return (e == ESP_OK || e == ESP_ERR_NVS_NOT_FOUND) ? 0 : -1;
}

static const aw_store_t store = {set_str, set_blob, erase, NULL};

const aw_store_t *aw_store(void)
{
    return &store;
}

static size_t get_blob(const char *key, void *out, size_t cap)
{
    nvs_handle_t h;
    size_t n = cap;

    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) {
        return 0;
    }
    if (nvs_get_blob(h, key, out, &n) != ESP_OK) {
        n = 0;
    }
    nvs_close(h);
    return n;
}

void aw_store_get_str(const char *key, char *out, size_t cap)
{
    size_t n = get_blob(key, out, cap);     /* its closing 0 is stored with it: a text that just fits comes back whole */

    out[n < cap ? n : cap - 1] = 0;
}

bool aw_store_get_admin(uint8_t blob[AW_ADMIN_BLOB])
{
    return get_blob(AW_K_ADMIN, blob, AW_ADMIN_BLOB) == AW_ADMIN_BLOB;
}

uint8_t aw_store_get_u8(const char *key)
{
    uint8_t v = 0;

    return get_blob(key, &v, 1) == 1 ? v : 0;
}

void aw_store_set_u8(const char *key, uint8_t v)
{
    set_blob(NULL, key, &v, 1);
}

void aw_store_forget_wifi(void)
{
    aw_portal_forget_net(&store);
}

void aw_store_forget_admin(void)
{
    erase(NULL, AW_K_ADMIN);
}
