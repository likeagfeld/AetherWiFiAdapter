/* SPDX-License-Identifier: GPL-3.0-only
 * The Door's page and what its buttons do. */
#include "door.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aw_self.h"
#include "dg_ops.h"
#include "esp_app_desc.h"
#include "esp_flash.h"
#include "esp_http_server.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

extern const char page[] asm("_binary_page_html_start"), page_end[] asm("_binary_page_html_end");
static volatile bool leaving;

/* The answer first, then the restart: at the latest after 20 s, whatever the other side does */
static void restart_cb(void *a) { (void)a; esp_restart(); }
static void leave_begin(void)
{
    static const esp_timer_create_args_t a = { .callback = restart_cb, .name = "restart" }; esp_timer_handle_t t;

    if (leaving) return;
    leaving = true;
    if (esp_timer_create(&a, &t) != ESP_OK || esp_timer_start_once(t, 20000000) != ESP_OK) esp_restart();
}
/* the local network only; a change needs our own header, which a page of another site cannot send, and the adapter's password if one is set */
static uint32_t peer_of(httpd_req_t *q)
{
    struct sockaddr_in p = { 0 }; socklen_t n = sizeof(p);

    return getpeername(httpd_req_to_sockfd(q), (struct sockaddr *)&p, &n) == 0 && p.sin_family == AF_INET ? p.sin_addr.s_addr : 0;
}
static bool guard(httpd_req_t *q)
{
    uint8_t blob[AW_ADMIN_BLOB]; char h[200]; bool ok;

    if (!door_net_local(peer_of(q)) || (q->method == HTTP_POST && !httpd_req_get_hdr_value_len(q, "X-Aether"))) {
        httpd_resp_set_status(q, "403 Forbidden"); httpd_resp_sendstr(q, "only from the adapter's own page");
        return false;
    }
    if (q->method != HTTP_POST || !door_store_admin(blob)) return true;
    ok = httpd_req_get_hdr_value_str(q, "Authorization", h, sizeof(h)) == ESP_OK && aw_portal_auth_ok(h, blob);
    memset(h, 0, sizeof(h));
    if (!ok) {
        httpd_resp_set_status(q, "401 Unauthorized"); httpd_resp_set_hdr(q, "WWW-Authenticate", "Basic realm=\"Aether WiFi Adapter\"");
        httpd_resp_sendstr(q, "adapter password needed");
    }
    return ok;
}
static esp_err_t say(httpd_req_t *q, bool ok, const char *msg)
{
    char esc[200], js[300]; uint32_t total, have = door_have(&total);

#ifdef DG_TEST                          /* order 21: an answer that is slow on its way */
    dg_orders o;
    if (leaving && esp_flash_read(NULL, &o, DG_ORDERS, sizeof(o)) == ESP_OK && o.magic == 0x54534554 && o.todo == 21) vTaskDelay(pdMS_TO_TICKS(2500));
#endif
    if (aw_json_escape(esc, sizeof(esc), msg) < 0) esc[0] = 0;
    snprintf(js, sizeof(js), "{\"ok\":%s,\"have\":%lu,\"total\":%lu,\"msg\":\"%s\"}", ok ? "true" : "false", (unsigned long)have, (unsigned long)total, esc);
    httpd_resp_set_type(q, "application/json"); httpd_resp_set_hdr(q, "Cache-Control", "no-store");
    return httpd_resp_sendstr(q, js);
}
/* a small body as text; -1 after answering */
static int body(httpd_req_t *q, char *b, size_t cap)
{
    size_t n = 0;

    if (q->content_len >= cap) { say(q, false, "That is too long."); return -1; }
    while (n < q->content_len) {
        int k = httpd_req_recv(q, b + n, q->content_len - n);

        if (k <= 0) { say(q, false, "It did not arrive whole. Try again."); return -1; }
        n += (size_t)k;
    }
    b[n] = 0;
    return (int)n;
}
/* says yes, waits until the other side has it (it closes then) or for 5 s of silence, and restarts */
static esp_err_t yes_and_leave(httpd_req_t *q)
{
    struct timeval t = { .tv_sec = 5 }; char b[32]; int fd = httpd_req_to_sockfd(q);

    leave_begin();
    httpd_resp_set_hdr(q, "Connection", "close");
    if (say(q, true, "") == ESP_OK && !shutdown(fd, SHUT_WR) && !setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof(t)))
        while (recv(fd, b, sizeof(b), 0) > 0) { }
    esp_restart();
    return ESP_OK;
}
static esp_err_t h_page(httpd_req_t *q)
{
    if (!guard(q)) return ESP_OK;
    httpd_resp_set_type(q, "text/html; charset=utf-8"); httpd_resp_set_hdr(q, "Cache-Control", "no-store");
    httpd_resp_set_hdr(q, "Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'self'; form-action 'none'; frame-ancestors 'none'");
    return httpd_resp_send(q, page, (ssize_t)(page_end - page - 1));
}
static esp_err_t h_state(httpd_req_t *q)
{
    char js[700], ssid[33], es[80], ew[130], ev[70]; uint32_t total, have = door_have(&total);

    if (!guard(q)) return ESP_OK;
    door_store_get(AW_K_SSID, ssid, sizeof(ssid));
    if (aw_json_escape(es, sizeof(es), ssid) < 0) es[0] = 0;
    if (aw_json_escape(ew, sizeof(ew), door_seen.why) < 0) ew[0] = 0;
    if (aw_json_escape(ev, sizeof(ev), door_full()) < 0) ev[0] = 0;
    snprintf(js, sizeof(js), "{\"door\":\"%s\",\"ok\":%s,\"why\":\"%s\",\"blueretro\":\"%s\",\"start\":%d,\"kept\":%s,\"net\":\"%s\",\"ssid\":\"%s\",\"full\":\"%s\","
             "\"busy\":%s,\"have\":%lu,\"total\":%lu,\"text\":\"%s\",\"leaving\":%s}", esp_app_get_description()->version, door_seen.ok ? "true" : "false", ew, door_seen.blueretro,
             (int)dg_started.why, door_kept() ? "true" : "false", door_net_state(), es, ev, door_busy() ? "true" : "false", (unsigned long)have, (unsigned long)total, door_text(), leaving ? "true" : "false");
    httpd_resp_set_type(q, "application/json"); httpd_resp_set_hdr(q, "Cache-Control", "no-store");
    return httpd_resp_sendstr(q, js);
}
static esp_err_t h_wifi(httpd_req_t *q)
{
    char b[400]; int n; aw_p_err_t e;

    if (!guard(q) || (n = body(q, b, sizeof(b))) < 0) return ESP_OK;
    if (!door_seen.ok || door_busy()) return say(q, false, "Not now.");
    e = aw_portal_set_wifi(door_store(), b, (size_t)n);
    memset(b, 0, sizeof(b));
    if (e == AW_P_OK) door_net_join();
    return say(q, e == AW_P_OK, e == AW_P_OK ? "" : aw_portal_err_text(e));
}
static esp_err_t h_signed(httpd_req_t *q)
{
    static char b[AW_SELF_FILE_MAX + 2]; int n; const char *no;

    if (!guard(q) || (n = body(q, b, sizeof(b))) < 0) return ESP_OK;
    no = door_signed(b, (size_t)n);
    return say(q, !no, no ? no : "");
}
/* POST /api/image?off=N: a piece of the announced image; the answer says how much is there */
static esp_err_t h_image(httpd_req_t *q)
{
    static uint8_t b[1024]; char s[40] = "", v[16]; uint32_t left = q->content_len, t = (uint32_t)(esp_timer_get_time() / 1000); aw_pieces_t *p = door_pieces();
    aw_pcs_offer_t o = AW_PCS_HOLD; aw_pcs_end_t end; struct timeval tv = { 30, 0 };

    if (!guard(q)) return ESP_FAIL;                         /* unread body: the connection goes */
    if (door_want() && !door_busy() && !leaving && httpd_req_get_url_query_str(q, s, sizeof(s)) == ESP_OK && httpd_query_key_value(s, "off", v, sizeof(v)) == ESP_OK)
        o = aw_pieces_offer(p, door_want(), (uint32_t)strtoul(v, NULL, 10), left, 1, 0, t);
    setsockopt(httpd_req_to_sockfd(q), SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    while (left) {
        int n = httpd_req_recv(q, (char *)b, left < sizeof(b) ? left : sizeof(b));

        if (n <= 0) break;
        left -= (uint32_t)n;
        if (o == AW_PCS_GO) (void)aw_pieces_feed(p, b, (size_t)n, (uint32_t)(esp_timer_get_time() / 1000));
    }
    if (o == AW_PCS_HOLD) return say(q, false, "Choose the file again.");
    if (o == AW_PCS_AT) return say(q, true, "");            /* from the count in the answer */
    if (o == AW_PCS_BAD) return say(q, false, aw_update_err_text(aw_pieces_err(p)));
    end = aw_pieces_end(p, (uint32_t)(esp_timer_get_time() / 1000));
    if (end == AW_PCS_FAILED) return say(q, false, aw_update_err_text(aw_pieces_err(p)));
    return say(q, true, end == AW_PCS_DONE ? "done" : "");
}
static esp_err_t h_fetch(httpd_req_t *q) { return !guard(q) ? ESP_OK : door_fetch() ? say(q, false, "The adapter is not on your WiFi yet.") : say(q, true, ""); }
static esp_err_t h_keep(httpd_req_t *q)
{
    if (!guard(q)) return ESP_OK;
    if (door_keep()) return say(q, false, "That did not work. BlueRetro comes back when you switch the power off and on.");
    return yes_and_leave(q);
}
static esp_err_t h_start(httpd_req_t *q)
{
    if (!guard(q)) return ESP_OK;
    if (door_start()) return say(q, false, "There is no whole firmware to start.");
    return yes_and_leave(q);
}
static esp_err_t h_back(httpd_req_t *q)
{
    if (!guard(q)) return ESP_OK;
    if (door_busy()) return say(q, false, "A download is running. Wait for its end.");
    if (door_back()) return say(q, false, "That did not work. Try again.");
    door_store_wipe();
    return yes_and_leave(q);
}
static esp_err_t h_other(httpd_req_t *q)
{
    char ip[16], url[40];

    if (!guard(q)) return ESP_OK;
    door_net_ip(peer_of(q), ip, sizeof(ip));
    snprintf(url, sizeof(url), "http://%s/", ip);
    httpd_resp_set_status(q, "302 Found"); httpd_resp_set_hdr(q, "Location", url);
    return httpd_resp_send(q, NULL, 0);
}
void door_web_start(void)
{
    static const httpd_uri_t u[] = {
        { .uri = "/", .method = HTTP_GET, .handler = h_page }, { .uri = "/api/state", .method = HTTP_GET, .handler = h_state },
        { .uri = "/api/wifi", .method = HTTP_POST, .handler = h_wifi }, { .uri = "/api/fetch", .method = HTTP_POST, .handler = h_fetch },
        { .uri = "/api/signed", .method = HTTP_POST, .handler = h_signed }, { .uri = "/api/image", .method = HTTP_POST, .handler = h_image },
        { .uri = "/api/keep", .method = HTTP_POST, .handler = h_keep }, { .uri = "/api/start", .method = HTTP_POST, .handler = h_start },
        { .uri = "/api/back", .method = HTTP_POST, .handler = h_back }, { .uri = "/*", .method = HTTP_GET, .handler = h_other } };
    httpd_config_t c = HTTPD_DEFAULT_CONFIG(); httpd_handle_t s = NULL;

    c.stack_size = 8192; c.max_uri_handlers = sizeof(u) / sizeof(u[0]); c.uri_match_fn = httpd_uri_match_wildcard; c.recv_wait_timeout = 10; c.lru_purge_enable = true;
    if (httpd_start(&s, &c) != ESP_OK) return;
    for (size_t i = 0; i < sizeof(u) / sizeof(u[0]); i++) httpd_register_uri_handler(s, &u[i]);
}
