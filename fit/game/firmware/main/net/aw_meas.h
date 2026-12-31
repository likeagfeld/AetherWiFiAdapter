/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: the measuring image's pages (aw_meas.c). Only in a build with CONFIG_AW_MEAS. */
#ifndef AW_MEAS_H
#define AW_MEAS_H
#include <stddef.h>
#include "esp_err.h"
#include <stdint.h>
#include "esp_http_server.h"

void aw_meas_start(void);                    /* after the settings store is up */
/* For the modem side's built-in helper (firmware-modem/chip/aw_mchip.c): the same platform layer, and its UDP
 * socket opened (1) or closed (0) without the measuring page's helper task. 1 done; 0: that task has it. */
#if CONFIG_AW_MODEM_HELPER
struct aefw;
struct aefw *aw_meas_fw(void);
int aw_meas_net(int on);
/* CONFIG_AW_MM_KEEP: heap readings around the matchmaker's kept connection: free before its last making and after
 * it, free before the last question on a standing one, the heap's lowest-ever mark before and after that question. */
void aw_meas_keep_heap(uint32_t out[5]);
#endif
void aw_meas_tick(void);                     /* once a second */
int aw_meas_diag(char *out, size_t cap);     /* more fields for /api/diag, starting with a comma */
esp_err_t aw_meas_get(httpd_req_t *req);     /* the caller has checked who asks */
esp_err_t aw_meas_do(httpd_req_t *req);
esp_err_t aw_meas_last(httpd_req_t *req);
esp_err_t aw_meas_lastlog(httpd_req_t *req);
esp_err_t aw_meas_slot(httpd_req_t *req);    /* the update slot that is not running, byte for byte */
esp_err_t aw_meas_walk(httpd_req_t *req);    /* the heap block by block (text) */

#endif
