/* SPDX-License-Identifier: GPL-3.0-only */
/* The firmware upload behind POST /api/update: the whole image in one body (as before), or in pieces that can be
 * sent again: POST /api/update?off=<offset>&total=<image bytes> with the piece as the body; GET /api/update says
 * how many bytes the adapter has. The rules are in aw_pieces.h (PC-tested); this file only reads the body. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "aw_net.h"
#include "aw_upload.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/sockets.h"

static const char *TAG = "aw_upload";

/* Not 0: no flash write now (a call is up: the modem side says so). Nothing is lost: the sender tries again. */
__attribute__((weak)) int aw_upload_hold(void) { return 0; }
__attribute__((weak)) int aw_upload_mine(void) { return 1; }

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void body_wait(httpd_req_t *req, uint32_t s)
{
    struct timeval tv = {(time_t)s, 0};

    setsockopt(httpd_req_to_sockfd(req), SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
}

/* again: not taken or not all of it, but the sender goes on from `have` (after a pause) */
static esp_err_t say(httpd_req_t *req, int ok, int done, int again, const char *msg)
{
    aw_pieces_t *p = aw_ota_pieces();
    char js[260];

    snprintf(js, sizeof(js), "{\"ok\":%s,\"done\":%s,\"again\":%s,\"have\":%lu,\"total\":%lu,\"msg\":\"%s\"}",
             ok ? "true" : "false", done ? "true" : "false", again ? "true" : "false", (unsigned long)aw_pieces_have(p), (unsigned long)aw_pieces_total(p), msg);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, js);
}

esp_err_t aw_upload_get(httpd_req_t *req)
{
    aw_pieces_tick(aw_ota_pieces(), now_ms());
    return say(req, 1, 0, 0, aw_pieces_have(aw_ota_pieces()) ? "An upload is part-way in." : "No upload is open.");
}

esp_err_t aw_upload_post(httpd_req_t *req)
{
    static uint8_t buf[1024];
    aw_pieces_t *p = aw_ota_pieces();
    char q[64] = "", v[16], msg[150];
    uint32_t len = (uint32_t)req->content_len, total = len, off = 0, left = len, got = 0;
    int pieces = 0, last = 0, last_errno = 0, cut = 0;
    aw_pcs_offer_t o;
    aw_pcs_end_t end;
    aw_upd_err_t e = AW_UPD_OK;

    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK && httpd_query_key_value(q, "off", v, sizeof(v)) == ESP_OK) {
        pieces = 1;
        off = (uint32_t)strtoul(v, NULL, 10);
        total = httpd_query_key_value(q, "total", v, sizeof(v)) == ESP_OK ? (uint32_t)strtoul(v, NULL, 10) : 0;
    }
    body_wait(req, aw_body_wait_s(len));
    o = aw_pieces_offer(p, total, off, len, pieces, aw_upload_hold() || !aw_upload_mine(), now_ms());
    while (left) {                      /* a refused body is read and dropped, so the answer can be sent */
        int n = httpd_req_recv(req, (char *)buf, left < sizeof(buf) ? left : sizeof(buf));

        last = n;
        if (n <= 0) {
            last_errno = errno;
            break;
        }
        left -= (uint32_t)n;
        got += (uint32_t)n;
        cut |= aw_upload_hold();        /* a call began in the middle of it: the rest is read, not written, and sent again later */
        if (o == AW_PCS_GO && e == AW_UPD_OK && !cut) {
            e = aw_pieces_feed(p, buf, (size_t)n, now_ms());
        }
    }
    body_wait(req, AW_BODY_WAIT_SHORT_S);
    if (o == AW_PCS_HOLD) {
        return say(req, 0, 0, 1, "Not during a call: the console is using the line. The upload goes on afterwards.");
    }
    if (o == AW_PCS_AT) {
        return say(req, 0, 0, 1, "Not from there: send from the byte count in this answer.");
    }
    if (o == AW_PCS_BAD && aw_ota_slot_size() == 0) {
        return say(req, 0, 0, 0, "Not this way: this adapter was installed over Bluetooth and takes its updates another way. Nothing was changed.");
    }
    if (o == AW_PCS_BAD) {
        snprintf(msg, sizeof(msg), "Not installed: %s. The adapter keeps its current firmware.", aw_update_err_text(aw_pieces_err(p)));
        return say(req, 0, 0, 0, msg);
    }
    end = aw_pieces_end(p, now_ms());
    ESP_LOGI(TAG, "%s at %lu: %lu of %lu bytes read, last read %d (errno %d); have %lu of %lu: %s", pieces ? "piece" : "image",
             (unsigned long)off, (unsigned long)got, (unsigned long)len, last, last_errno, (unsigned long)aw_pieces_have(p),
             (unsigned long)total, end == AW_PCS_DONE ? "installed" : end == AW_PCS_MORE ? "kept" : aw_update_err_text(aw_pieces_err(p)));
    if (end == AW_PCS_DONE) {
        snprintf(msg, sizeof(msg), "Version %.32s is installed. Restarting.", aw_pieces_version(p));
        aw_restart_soon();
        return say(req, 1, 1, 0, msg);
    }
    if (end == AW_PCS_MORE) {
        return left || cut ? say(req, 0, 0, 1, "The piece stopped early. Send from the byte count in this answer.") : say(req, 1, 0, 0, "Piece kept.");
    }
    snprintf(msg, sizeof(msg), "Not installed: %s. The adapter keeps its current firmware.", aw_update_err_text(aw_pieces_err(p)));
    return say(req, 0, 0, 0, msg);
}
