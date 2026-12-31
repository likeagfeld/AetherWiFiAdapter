#include "aw_net.h"
#include <string.h>
#include "aw_update.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"

static const char *TAG = "aw_ota";

#define K_PEND "u_pend"
#define K_TRY "u_try"
#define K_SLOT "u_slot"

typedef struct {
    const esp_partition_t *part;
    esp_ota_handle_t h;
} ctx_t;

static int o_begin(void *c, uint32_t size)
{
    ctx_t *x = c;

    return esp_ota_begin(x->part, size, &x->h) == ESP_OK ? 0 : -1;
}

static int o_write(void *c, const uint8_t *d, size_t n)
{
    return esp_ota_write(((ctx_t *)c)->h, d, n) == ESP_OK ? 0 : -1;
}

static int o_end(void *c)
{
    return esp_ota_end(((ctx_t *)c)->h) == ESP_OK ? 0 : -1; /* ESP-IDF checks the image again here */
}

static int o_boot(void *c)
{
    ctx_t *x = c;

    /* Arm the boot guard before the boot slot changes, so a power cut between the two is harmless. */
    aw_store()->set_str(NULL, K_SLOT, x->part->label);
    aw_store_set_u8(K_TRY, 0);
    aw_store_set_u8(K_PEND, 1);
    if (esp_ota_set_boot_partition(x->part) != ESP_OK) {
        aw_store_set_u8(K_PEND, 0);
        return -1;
    }
    return 0;
}

static void o_abort(void *c)
{
    esp_ota_abort(((ctx_t *)c)->h);
}

const char *aw_ota_running_label(void)
{
    return esp_ota_get_running_partition()->label;
}

uint32_t aw_ota_slot_size(void)
{
    const esp_partition_t *p = esp_ota_get_next_update_partition(NULL);

    return p ? p->size : 0;
}

int aw_ota_receive(uint32_t size, int (*read)(void *ctx, uint8_t *buf, size_t cap), void *rctx, char *version, size_t vcap)
{
    static aw_update_t u; /* one upload at a time: the caller holds the portal's upload lock */
    static uint8_t buf[1024];
    ctx_t x = {esp_ota_get_next_update_partition(NULL), 0};
    const aw_update_ops_t ops = {o_begin, o_write, o_end, o_boot, o_abort, &x};
    aw_upd_err_t e;
    uint32_t left = size;

    if (!x.part) {
        return AW_UPD_ERR_WRITE;
    }
    e = aw_update_begin(&u, &ops, esp_app_get_description()->project_name, size, x.part->size);
    while (left) {
        int n = read(rctx, buf, left < sizeof(buf) ? left : sizeof(buf));
        if (n <= 0) {
            break; /* upload stopped: aw_update_finish reports it as cut short */
        }
        left -= (uint32_t)n;
        if (e == AW_UPD_OK) {
            e = aw_update_feed(&u, buf, (size_t)n); /* after a refusal the rest is read and dropped */
        }
    }
    e = aw_update_finish(&u);
    strlcpy(version, u.version, vcap);
    ESP_LOGI(TAG, "upload of %u bytes into %s: %s", (unsigned)size, x.part->label, aw_update_err_text(e));
    return e;
}

void aw_ota_boot_check(void)
{
    uint8_t pending = aw_store_get_u8(K_PEND), tries = aw_store_get_u8(K_TRY);
    uint8_t p0 = pending, t0 = tries;
    char slot[20];
    int back;

    aw_store_get_str(K_SLOT, slot, sizeof(slot));
    back = aw_bootguard_on_boot(&pending, &tries, strcmp(slot, aw_ota_running_label()) == 0);
    if (pending != p0) {
        aw_store_set_u8(K_PEND, pending);
    }
    if (tries != t0) {
        aw_store_set_u8(K_TRY, tries);
    }
    if (back) {
        const esp_partition_t *other = esp_ota_get_next_update_partition(NULL);
        ESP_LOGE(TAG, "new firmware in %s never came up: going back to %s", slot, other ? other->label : "?");
        /* With our bootloader this marks the slot bad and restarts into the previous one. */
        esp_ota_mark_app_invalid_rollback_and_reboot();
        /* Another bootloader (no rollback support): switch the boot slot ourselves. */
        if (other && esp_ota_set_boot_partition(other) == ESP_OK) {
            esp_restart();
        }
    }
}

void aw_ota_confirm(void)
{
    uint8_t pending = aw_store_get_u8(K_PEND), tries = 0;

    if (pending) {
        aw_bootguard_confirm(&pending, &tries);
        aw_store_set_u8(K_PEND, 0);
        aw_store_set_u8(K_TRY, 0);
    }
    esp_ota_mark_app_valid_cancel_rollback(); /* harmless when nothing is pending */
    ESP_LOGI(TAG, "firmware in %s confirmed", aw_ota_running_label());
}
