/* SPDX-License-Identifier: GPL-3.0-only
 * main/net/aw_ota.c as the chip runs it, ESP-IDF played: test_ota <project name>. With two slots of ours the other one is
 * written; with any other name nothing is, by hand or by the firmware's own update: there "the next slot" is the loader. */
#include "t.h"
#include "../main/net/aw_ota.c"

static const esp_partition_t run_slot = {"ota_0", 0x1E0000}, next_slot = {"ota_1", 0x1E0000};
static esp_app_desc_t desc;
static int begins, writes, ends, boots, stored, pend, refuse;
static esp_ota_img_states_t state = ESP_OTA_IMG_VALID;
static size_t begin_n;
esp_err_t esp_ota_begin(const esp_partition_t *p, size_t n, esp_ota_handle_t *h) { CHECK(p == &next_slot); begins++; begin_n = n; *h = 1; return 0; }
esp_err_t esp_ota_write(esp_ota_handle_t h, const void *d, size_t n) { (void)h; (void)d; (void)n; writes++; return 0; }
esp_err_t esp_ota_end(esp_ota_handle_t h) { (void)h; ends++; return 0; }
esp_err_t esp_ota_abort(esp_ota_handle_t h) { (void)h; return 0; }
esp_err_t esp_ota_set_boot_partition(const esp_partition_t *p) { CHECK(p == &next_slot); boots++; return 0; }
const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *f) { (void)f; return &next_slot; }
const esp_partition_t *esp_ota_get_running_partition(void) { return &run_slot; }
esp_err_t esp_ota_mark_app_invalid_rollback_and_reboot(void) { return 0; }
esp_err_t esp_ota_mark_app_valid_cancel_rollback(void) { if (refuse) return -1; state = ESP_OTA_IMG_VALID; return 0; }
esp_err_t esp_ota_get_state_partition(const esp_partition_t *p, esp_ota_img_states_t *st) { CHECK(p == &run_slot); *st = state; return 0; }
void esp_restart(void) {}
const esp_app_desc_t *esp_app_get_description(void) { return &desc; }
static int s_str(void *c, const char *k, const char *v) { (void)c; (void)k; (void)v; stored++; return 0; }
static const aw_store_t st = {s_str, NULL, NULL, NULL};
const aw_store_t *aw_store(void) { return &st; }
void aw_store_get_str(const char *k, char *o, size_t n) { (void)k; if (n) o[0] = 0; }
uint8_t aw_store_get_u8(const char *k) { return strcmp(k, K_PEND) ? 0 : (uint8_t)pend; }
void aw_store_set_u8(const char *k, uint8_t v) { if (!strcmp(k, K_PEND)) pend = v; stored++; }

int main(int argc, char **argv)
{
    int two;
    aw_pieces_t *p;
    const aw_update_ops_t *o;
    static uint8_t piece[4096];

    CHECK(argc == 2);
    snprintf(desc.project_name, sizeof(desc.project_name), "%s", argv[1]);
    two = !strcmp(argv[1], "aether-wifi-adapter");
    CHECK_EQ(aw_ota_slot_size(), two ? 0x1E0000 : 0);
    p = aw_ota_pieces();                                        /* by hand */
    CHECK_EQ(aw_pieces_offer(p, 100000, 0, sizeof(piece), 1, 0, 1), two ? AW_PCS_GO : AW_PCS_BAD);
    CHECK_EQ(aw_pieces_offer(p, 100000, 0, 100000, 0, 0, 1), two ? AW_PCS_GO : AW_PCS_BAD);
    CHECK_EQ(begins + writes + boots + stored, 0);              /* nothing before a header was seen */
    for (int k = 0; k < 2; k++) {                               /* and the steps themselves, by hand and by itself */
        o = k ? aw_ota_self_ops() : &p->ops;
        begins = boots = stored = 0;
        CHECK_EQ(o->begin(o->ctx, 100000), two ? 0 : -1);
        CHECK_EQ(begins, two);
        if (two) CHECK_EQ(begin_n, k ? OTA_WITH_SEQUENTIAL_WRITES : 100000);
        CHECK_EQ(o->set_boot(o->ctx), two ? 0 : -1);
        CHECK_EQ(boots, two);
        CHECK_EQ(stored != 0, two);
    }
    /* on trial: by the boot loader's word or by our own; noted as good only when the boot loader took it */
    pend = 0; state = ESP_OTA_IMG_VALID; CHECK_EQ(aw_ota_on_trial(), 0);
    state = ESP_OTA_IMG_PENDING_VERIFY; CHECK_EQ(aw_ota_on_trial(), 1);
    pend = 1; refuse = 1; CHECK_EQ(aw_ota_confirm(), -1); CHECK_EQ(aw_ota_on_trial(), 1); CHECK_EQ(pend, 1);
    refuse = 0; CHECK_EQ(aw_ota_confirm(), 0); CHECK_EQ(aw_ota_on_trial(), 0); CHECK_EQ(pend, 0);
    pend = 1; CHECK_EQ(aw_ota_on_trial(), 1);
    printf("test_ota %s: %d failed\n", argv[1], t_fails);
    return t_fails != 0;
}
