/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "esp_ota_ops.h"
#include "todo.h"
/* what the full firmware has and the component asks for */
void aw_ota_confirm(void) { printf("##OWN CONFIRM %d\n", esp_ota_mark_app_valid_cancel_rollback()); }
int aw_upload_hold(void) { return !!(todo & ONLINE); }
bool aw_store_get_admin(uint8_t blob[48]) { memset(blob, 0, 48); return !!(todo & PASSWORD); }
int aw_portal_auth_ok(const char *header, const uint8_t blob[48]) { (void)blob; return !strcmp(header, "Basic right"); }
bool aw_wifi_peer_is_local(uint32_t peer) { return peer != 0; }
