#include "aw_net.h"
#include <string.h>
#include "aw_layout.h"
#include "aw_update.h"
#include "aw_upload.h"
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

/* The slot an update may be written to; none unless this firmware has two slots of its own (aw_layout.h). */
static const esp_partition_t *other_slot(void)
{
    return aw_layout(esp_app_get_description()->project_name) == AW_LAY_TWO ? esp_ota_get_next_update_partition(NULL) : NULL;
}

static int o_begin(void *c, uint32_t size)
{
    ctx_t *x = c;

    return x->part && esp_ota_begin(x->part, size, &x->h) == ESP_OK ? 0 : -1;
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

    if (!x->part) {
        return -1;
    }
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
    const esp_partition_t *p = other_slot();

    return p ? p->size : 0;
}

/* The one upload state: one image at a time, whole or in pieces (aw_upload.c holds the portal's upload lock). */
aw_pieces_t *aw_ota_pieces(void)
{
    static aw_pieces_t pcs;
    static ctx_t x;
    static bool made;

    if (!made) {
        const aw_update_ops_t ops = {o_begin, o_write, o_end, o_boot, o_abort, &x};

        x.part = other_slot();
        aw_pieces_init(&pcs, &ops, esp_app_get_description()->project_name, x.part ? x.part->size : 0);
        made = true;
        ESP_LOGI(TAG, "uploads go into %s", x.part ? x.part->label : "no slot");
    }
    return &pcs;
}

/* A whole slot erased at once stops the chip for seconds: here each 4 KB is erased as the writing gets there. */
static int o_begin_seq(void *c, uint32_t size)
{
    ctx_t *x = c;

    (void)size;
    return x->part && esp_ota_begin(x->part, OTA_WITH_SEQUENTIAL_WRITES, &x->h) == ESP_OK ? 0 : -1;
}

const aw_update_ops_t *aw_ota_self_ops(void)
{
    static ctx_t x;
    static const aw_update_ops_t ops = {o_begin_seq, o_write, o_end, o_boot, o_abort, &x};

    x.part = other_slot();
    return &ops;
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

/* The running firmware was never noted as good: at the next start the boot loader goes back. */
int aw_ota_on_trial(void)
{
    esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;

    return aw_store_get_u8(K_PEND) || (esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY);
}

/* 0: noted */
int aw_ota_confirm(void)
{
    uint8_t pending = aw_store_get_u8(K_PEND), tries = 0;
    esp_err_t e = esp_ota_mark_app_valid_cancel_rollback();     /* first: this is the one that counts; harmless when nothing is pending */

    if (e == ESP_OK && pending) {
        aw_bootguard_confirm(&pending, &tries);
        aw_store_set_u8(K_PEND, 0);
        aw_store_set_u8(K_TRY, 0);
    }
    ESP_LOGI(TAG, "firmware in %s %s", aw_ota_running_label(), e == ESP_OK ? "confirmed" : "could not be confirmed");
    return e == ESP_OK ? 0 : -1;
}
