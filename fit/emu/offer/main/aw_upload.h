/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef AW_UPLOAD_H
#define AW_UPLOAD_H
#include "aw_pieces.h"
#include "esp_http_server.h"

const aw_update_ops_t *aw_ota_self_ops(void);  /* aw_ota.c: the same slot for the firmware's own update, erased as it is written */
aw_pieces_t *aw_ota_pieces(void);              /* aw_ota.c: the one upload state, writing the slot that is not running */
esp_err_t aw_upload_post(httpd_req_t *req);    /* POST /api/update[?off=&total=] */
esp_err_t aw_upload_get(httpd_req_t *req);     /* GET /api/update: how much the adapter has */
int aw_upload_hold(void);                      /* weak, 0; the modem side's says 1 while a call is up */

int aw_upload_mine(void);                      /* weak, 1; the self-update's: it stops for an upload by hand. 0: not stopped yet */

#endif
