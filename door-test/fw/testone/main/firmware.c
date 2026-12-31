/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "todo.h"
/* what the full firmware has and the component asks for */
/* as in aw_ota.c: 0 is "noted"; on trial is only what the start entry says */
int aw_ota_confirm(void) { esp_err_t e = esp_ota_mark_app_valid_cancel_rollback(); printf("##OWN CONFIRM %d\n", e); return e == ESP_OK ? 0 : -1; }
int aw_ota_on_trial(void) { esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED; return esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY; }
int aw_upload_hold(void) { return (todo & ONLINE) || ((todo & CALL_TO_18) && esp_timer_get_time() < 18000000); }
bool aw_store_get_admin(uint8_t blob[48]) { memset(blob, 0, 48); return !!(todo & PASSWORD); }
int aw_portal_auth_ok(const char *header, const uint8_t blob[48]) { (void)blob; return !strcmp(header, "Basic right"); }
bool aw_wifi_peer_is_local(uint32_t peer) { return peer != 0; }
