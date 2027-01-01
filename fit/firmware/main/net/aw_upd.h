/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: the firmware's own update on the chip (CONFIG_AW_SELF). The rules are in aw_self.h and ae_upd.h. */
#ifndef AW_UPD_H
#define AW_UPD_H
#include "esp_err.h"
#include "esp_http_server.h"

void aw_upd_start(void);                        /* once, after the store: what the last new version came to */
void aw_upd_tick(int up);                       /* the main task, once a second; up: the page and the WiFi are there */
/* The modem's network task, before it places a dialled call: a look that runs is stopped, and a new version that is on
 * trial is noted as good. stands, since_ms: aw_trial_dial's. 1: place it; 0: ask again in a moment, if it still stands. */
int aw_upd_dial(int stands, int32_t since_ms);
const char *aw_newer_version(void);             /* found and not installed yet; "": none */
void aw_upd_no_dial(void);                      /* none waits (any more) */
esp_err_t aw_upd_get(httpd_req_t *req);         /* GET  /api/self */
esp_err_t aw_upd_post(httpd_req_t *req, const char *body, size_t n);    /* POST /api/self: on=0|1, or check=1; it answers */

#endif
