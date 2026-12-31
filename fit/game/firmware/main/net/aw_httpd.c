#include "aw_net.h"
#include "sdkconfig.h"
#if CONFIG_AW_MEAS_PAGES
#include "aw_meas.h"
#endif
#include <stdio.h>
#include <string.h>
#include "aw_port.h"
#include "aw_update.h"
#include "aw_upload.h"
#include "esp_app_desc.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "lwip/sockets.h"

static const char *TAG = "aw_httpd";

extern const char index_html_start[] asm("_binary_index_html_start");
extern const char index_html_end[] asm("_binary_index_html_end");

static httpd_handle_t server;
static volatile bool restart_pending, uploading;

bool aw_httpd_running(void)
{
    return server != NULL;
}

static void restart_cb(void *arg)
{
    (void)arg;
    esp_restart();
}

void aw_restart_soon(void)
{
    static const esp_timer_create_args_t a = {.callback = restart_cb, .name = "aw_restart"};
    esp_timer_handle_t t;

    if (!restart_pending && esp_timer_create(&a, &t) == ESP_OK) {
        restart_pending = true;
        esp_timer_start_once(t, 1500000); /* time for the answer to reach the browser */
    }
}

/* Every request: local network only. Changes (every POST) need our own request header, which a page on
 * another site cannot add, and the adapter password once one is set. Reading (status, log, capture)
 * is open to the local network. Returns false after answering. */
static bool guard(httpd_req_t *req, bool api)
{
    struct sockaddr_in peer = {0};
    socklen_t len = sizeof(peer);
    uint8_t blob[AW_ADMIN_BLOB];
    char hdr[200];

    if (getpeername(httpd_req_to_sockfd(req), (struct sockaddr *)&peer, &len) != 0 ||
        peer.sin_family != AF_INET || !aw_wifi_peer_is_local(peer.sin_addr.s_addr)) {
        httpd_resp_set_status(req, "403 Forbidden");
        httpd_resp_sendstr(req, "local network only");
        return false;
    }
    if (req->method == HTTP_POST && httpd_req_get_hdr_value_len(req, "X-Aether") == 0) {
        httpd_resp_set_status(req, "403 Forbidden");
        httpd_resp_sendstr(req, "not from the adapter's own page");
        return false;
    }
    if (api && req->method == HTTP_POST && aw_store_get_admin(blob)) {
        bool ok = httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof(hdr)) == ESP_OK &&
                  aw_portal_auth_ok(hdr, blob);
        memset(hdr, 0, sizeof(hdr));
        if (!ok) {
            httpd_resp_set_status(req, "401 Unauthorized");
            httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"Aether WiFi Adapter\"");
            httpd_resp_sendstr(req, "adapter password needed");
            return false;
        }
    }
    return true;
}

static esp_err_t answer(httpd_req_t *req, bool ok, const char *msg)
{
    char esc[160], out[220];

    if (aw_json_escape(esc, sizeof(esc), msg) < 0) {
        esc[0] = 0;
    }
    snprintf(out, sizeof(out), "{\"ok\":%s,\"msg\":\"%s\"}", ok ? "true" : "false", esc);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, out);
}

/* Reads a small form body. Returns its length, or -1 after answering. */
static int read_form(httpd_req_t *req, char *buf, size_t cap)
{
    size_t got = 0;

    if (req->content_len >= cap) {
        answer(req, false, "Too much text in the form.");
        return -1;
    }
    while (got < req->content_len) {
        int n = httpd_req_recv(req, buf + got, req->content_len - got);
        if (n <= 0) {
            answer(req, false, "The form did not arrive whole.");
            return -1;
        }
        got += (size_t)n;
    }
    buf[got] = 0;
    return (int)got;
}

static esp_err_t h_index(httpd_req_t *req)
{
    if (!guard(req, false)) {
        return ESP_OK;
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Content-Security-Policy",
                       "default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; "
                       "img-src data:; connect-src 'self'; form-action 'none'; frame-ancestors 'none'");
    return httpd_resp_send(req, index_html_start, (ssize_t)(index_html_end - index_html_start - 1));
}

#if CONFIG_AW_MODEM
#include "aw_mchip.h"
#endif
static esp_err_t h_status(httpd_req_t *req)
{
    static char js[1400]; /* handlers run one at a time in the server task */
    char ssid[33], ip[16], helper[80], host[64], port[8], bssid[18];
    uint8_t blob[AW_ADMIN_BLOB];
    aw_port_snapshot_t p = {0};
    aw_status_t s = {0};
    const esp_app_desc_t *d = esp_app_get_description();

    if (!guard(req, true)) {
        return ESP_OK;
    }
    aw_store_get_str(AW_K_SSID, ssid, sizeof(ssid));
    aw_store_get_str(AW_K_HELPER, host, sizeof(host));
    aw_store_get_str(AW_K_HPORT, port, sizeof(port));
    helper[0] = 0;
    if (host[0]) {
        snprintf(helper, sizeof(helper), "%s:%s", host, port);
    }
    aw_wifi_ip(ip, sizeof(ip));
    if (aw_port_count() > 0) {
        aw_port_snapshot(0, &p);
    }
    s.version = d->version;
    s.variant = "net";
    s.mode = aw_wifi_mode();
    s.ssid = ssid;
    s.ip = ip;
    s.helper = helper;
    s.ap_name = aw_wifi_ap_name();
    s.rssi = aw_wifi_ap(bssid, &s.channel);
    s.bssid = bssid;
    aw_store_get_str(AW_K_PASS, js, 66);
    s.pass_set = js[0] != 0;
    memset(js, 0, 66);
    s.admin_set = aw_store_get_admin(blob);
    s.pending_restart = restart_pending;
    s.uptime_s = (uint32_t)(esp_timer_get_time() / 1000000);
    s.port_linked = p.linked;
    s.port_awake = p.awake;
    s.port_mode = p.mode;
    s.last_contact_ms = p.last_contact_ms;
    s.frames = p.stats.frames;
#if CONFIG_AW_MODEM
    s.last_contact_ms = aw_mchip_console_ms(&s.frames);
    s.port_linked = s.last_contact_ms >= 0 && s.last_contact_ms < 15000;   /* as aw_call.h's AW_CALL_UNSEEN_MS */
#endif
    s.steps = p.stats.steps;
    s.up_ok = p.stats.up_ok;
    s.up_bytes = p.stats.up_bytes;
    s.up_refused = p.stats.up_refused;
    s.up_dup = p.stats.up_dup;
    s.down_ok = p.stats.down_ok;
    s.down_bytes = p.stats.down_bytes;
    s.down_resent = p.stats.down_resent;
    s.dropped = p.stats.fifo_drop;
    s.knocks = p.stats.knocks;
    s.sleeps = p.stats.sleeps;
    s.worst_answer_us_x10 = p.worst_answer_us_x10;
    s.up_per_s = aw_rates.up_per_s;
    s.down_per_s = aw_rates.down_per_s;
    s.slot = aw_ota_running_label();
    s.slot_size = aw_ota_slot_size();
    if (aw_portal_status_json(js, sizeof(js), &s) < 0) {
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, js);
}

static int dry_str(void *c, const char *k, const char *v) { (void)c; (void)k; (void)v; return 0; }
static int dry_blob(void *c, const char *k, const uint8_t *v, size_t n) { (void)c; (void)k; (void)v; (void)n; return 0; }
static int dry_erase(void *c, const char *k) { (void)c; (void)k; return 0; }
static const aw_store_t dry_store = {dry_str, dry_blob, dry_erase, NULL};

extern int aw_upload_hold(void);
/* Nothing is written to the flash while a call is up, for a write stops the port and the WiFi with it (aw_upload.h), and no
 * page restarts the adapter then. The button does: it is the way out. */
static bool in_call(httpd_req_t *req)
{
    if (!aw_upload_hold()) {
        return false;
    }
    answer(req, false, "The Saturn is online. Do this after the game.");
    return true;
}

static esp_err_t h_wifi(httpd_req_t *req)
{
    char body[400], admin[66];
    uint8_t salt[16], blob[AW_ADMIN_BLOB];
    int n, has_admin;
    aw_p_err_t e;

    if (!guard(req, true) || (n = read_form(req, body, sizeof(body))) < 0 || in_call(req)) {
        return ESP_OK;
    }
    /* check the WiFi fields first (dry run), so a refused form saves nothing at all */
    e = aw_portal_set_wifi(&dry_store, body, (size_t)n);
    has_admin = aw_form_get(body, (size_t)n, "admin", admin, sizeof(admin)) > 0;
    if (e == AW_P_OK && !has_admin && !aw_store_get_admin(blob)) {
        memset(body, 0, sizeof(body));
        return answer(req, false, "Choose an adapter password (8 to 63 characters). It protects updates and restarts.");
    }
    if (e == AW_P_OK && has_admin) {
        esp_fill_random(salt, sizeof(salt));
        e = aw_portal_set_admin(aw_store(), body, (size_t)n, salt);
    }
    if (e == AW_P_OK) {
        e = aw_portal_set_wifi(aw_store(), body, (size_t)n);
    }
    memset(body, 0, sizeof(body));
    memset(admin, 0, sizeof(admin));
    if (e != AW_P_OK) {
        return answer(req, false, aw_portal_err_text(e));
    }
    aw_restart_soon();
    return answer(req, true, "Saved. The adapter restarts and joins that network.");
}

static esp_err_t h_helper(httpd_req_t *req)
{
    char body[200];
    int n;
    aw_p_err_t e;

    if (!guard(req, true) || (n = read_form(req, body, sizeof(body))) < 0 || in_call(req)) {
        return ESP_OK;
    }
    e = aw_portal_set_helper(aw_store(), body, (size_t)n);
    return answer(req, e == AW_P_OK, aw_portal_err_text(e));
}

static esp_err_t h_admin(httpd_req_t *req)
{
    char body[300];
    uint8_t salt[16];
    int n;
    aw_p_err_t e;

    if (!guard(req, true) || (n = read_form(req, body, sizeof(body))) < 0 || in_call(req)) {
        return ESP_OK;
    }
    esp_fill_random(salt, sizeof(salt)); /* the radio is on, so this is the hardware generator */
    e = aw_portal_set_admin(aw_store(), body, (size_t)n, salt);
    memset(body, 0, sizeof(body));
    return answer(req, e == AW_P_OK, aw_portal_err_text(e));
}

#include "aw_way.h"
#include "aw_way_page.h"
static esp_err_t h_way_page(httpd_req_t *req)
{
    if (!guard(req, false)) {
        return ESP_OK;
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, WAY_PAGE, HTTPD_RESP_USE_STRLEN);
}
/* how fast a body comes in; it is thrown away */
static esp_err_t h_way_sink(httpd_req_t *req)
{
    static char part[1024];
    size_t got = 0;

    if (!guard(req, true)) {
        return ESP_OK;
    }
    while (got < req->content_len) {
        size_t left = req->content_len - got;
        int n = httpd_req_recv(req, part, left < sizeof(part) ? left : sizeof(part));

        if (n <= 0) {
            return ESP_FAIL;
        }
        got += (size_t)n;
    }
    return answer(req, true, "Taken.");
}
static esp_err_t h_way_get(httpd_req_t *req)
{
    static char t[1800];

    if (!guard(req, true)) {
        return ESP_OK;
    }
    if (!aw_way_text(t, sizeof(t))) {
        return answer(req, false, "Too long.");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, t, HTTPD_RESP_USE_STRLEN);
}
static esp_err_t h_way(httpd_req_t *req)
{
    char body[60], way[8], back[4], echo[6], air[4], dir[4];
    const char *bad;
    int n, restart;

    if (!guard(req, true) || (n = read_form(req, body, sizeof(body))) < 0) {
        return ESP_OK;
    }
    if (aw_form_get(body, (size_t)n, "way", way, sizeof(way)) <= 0) {
        way[0] = 0;
    }
    if (aw_form_get(body, (size_t)n, "back", back, sizeof(back)) <= 0) {
        back[0] = 0;
    }
    if (aw_form_get(body, (size_t)n, "echo", echo, sizeof(echo)) <= 0) {
        echo[0] = 0;
    }
    if (aw_form_get(body, (size_t)n, "air", air, sizeof(air)) <= 0) {
        air[0] = 0;
    }
    if (aw_form_get(body, (size_t)n, "dir", dir, sizeof(dir)) <= 0) {
        dir[0] = 0;
    }
    bad = aw_way_do(way, back, echo, air, dir, &restart);
    if (bad != NULL) {
        return answer(req, false, bad);
    }
    if (restart) {
        aw_restart_soon();
    }
    return answer(req, true, restart ? "The adapter restarts." : "It measures.");
}

static esp_err_t h_restart(httpd_req_t *req)
{
    if (!guard(req, true) || in_call(req)) {
        return ESP_OK;
    }
    aw_restart_soon();
    return answer(req, true, "Restarting.");
}

static esp_err_t h_setup(httpd_req_t *req)
{
    if (!guard(req, true) || in_call(req)) {
        return ESP_OK;
    }
    aw_store_forget_wifi();
    aw_restart_soon();
    return answer(req, true, "WiFi details forgotten. The adapter restarts in set-up mode.");
}

static int up_read(void *ctx, uint8_t *buf, size_t cap)
{
    return httpd_req_recv((httpd_req_t *)ctx, (char *)buf, cap);
}

/* Reads and drops the rest of a request body, so a refused upload leaves the connection in order. */
static void drain(httpd_req_t *req)
{
    static char sink[512];
    size_t left = req->content_len;

    while (left) {
        int n = httpd_req_recv(req, sink, left < sizeof(sink) ? left : sizeof(sink));
        if (n <= 0) {
            break;
        }
        left -= (size_t)n;
    }
}

/* Lets the page ask for the adapter password before it starts a long upload. */
static esp_err_t h_auth(httpd_req_t *req)
{
    if (!guard(req, true)) {
        return ESP_OK;
    }
    return answer(req, true, "");
}

static esp_err_t h_update(httpd_req_t *req)
{
    char version[33], msg[120];
    uint8_t blob[AW_ADMIN_BLOB];
    esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
    int e;

    if (!guard(req, true)) {
        drain(req);
        return ESP_OK;
    }
    if (!aw_store_get_admin(blob)) {
        drain(req);
        return answer(req, false, "Set an adapter password first: firmware is only accepted with one.");
    }
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
        drain(req);
        return answer(req, false, "This firmware was installed a moment ago and is still being checked. Try again in half a minute.");
    }
    if (uploading || restart_pending) {
        drain(req);
        return answer(req, false, "The adapter is busy. Try again after it restarts.");
    }
    uploading = true;
    e = (int)aw_upload_post(req);       /* whole or in pieces; it answers */
    uploading = false;
    (void)version;
    (void)msg;
    return (esp_err_t)e;
}

static esp_err_t h_update_get(httpd_req_t *req) { return guard(req, true) ? aw_upload_get(req) : ESP_OK; }

static esp_err_t h_log(httpd_req_t *req)
{
    static char part[1024];
    size_t at = 0, n;

    if (!guard(req, true)) {
        return ESP_OK;
    }
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    while ((n = aw_log_copy(part, sizeof(part), at)) > 0) {
        if (httpd_resp_send_chunk(req, part, (ssize_t)n) != ESP_OK) {
            return ESP_FAIL;
        }
        at += n;
    }
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t h_diag(httpd_req_t *req)
{
    char js[1400];
    esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
    const esp_app_desc_t *d = esp_app_get_description();
    aw_port_snapshot_t p = {0};

    if (!guard(req, true)) {
        return ESP_OK;
    }
    esp_ota_get_state_partition(esp_ota_get_running_partition(), &st);
    if (aw_port_count() > 0) {
        aw_port_snapshot(0, &p);
    }
    snprintf(js, sizeof(js),
             "{\"version\":\"%s\",\"idf\":\"%s\",\"built\":\"%s %s\",\"slot\":\"%s\",\"slot_state\":%d,"
             "\"guard_pending\":%u,\"guard_tries\":%u,\"reset_reason\":%d,\"uptime_s\":%lu,"
             "\"heap_free\":%lu,\"heap_min\":%lu,\"pin_set\":%u,\"quiet_edges\":%lu,\"knocks\":%lu,"
             "\"strays\":%lu,\"hellos\":%lu,\"sleeps\":%lu,\"fifo_drop\":%lu}",
             d->version, d->idf_ver, d->date, d->time, aw_ota_running_label(), (int)st,
             aw_store_get_u8("u_pend"), aw_store_get_u8("u_try"), (int)esp_reset_reason(),
             (unsigned long)(esp_timer_get_time() / 1000000), (unsigned long)esp_get_free_heap_size(),
             (unsigned long)esp_get_minimum_free_heap_size(), p.pinset_id, (unsigned long)p.stats.quiet_edges,
             (unsigned long)p.stats.knocks, (unsigned long)p.stats.strays, (unsigned long)p.stats.hellos,
             (unsigned long)p.stats.sleeps, (unsigned long)p.stats.fifo_drop);
#if CONFIG_AW_MEAS_PAGES
    {
        size_t at = strlen(js) - 1; /* over the closing brace */
        int more = aw_meas_diag(js + at, sizeof(js) - at - 2);

        strcpy(js + at + more, "}");
    }
#endif
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, js);
}

/* Raw line capture: [ticks, TH/TR, TL+nibble, linked] per TH/TR change, 240 ticks per microsecond. */
static esp_err_t h_capture(httpd_req_t *req)
{
    char part[640];
    int armed, n, len;

    if (!guard(req, true)) {
        return ESP_OK;
    }
    n = aw_port_capture_count(&armed);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    len = snprintf(part, sizeof(part), "{\"armed\":%s,\"count\":%d,\"max\":%d,\"ticks_per_us\":%u,\"events\":[",
                   armed ? "true" : "false", n, AW_CAP_MAX, AW_CAP_TICKS_PER_US);
    for (int i = 0; i < n; i++) {
        aw_cap_t c = aw_port_capture_at(i);

        len += snprintf(part + len, sizeof(part) - (size_t)len, "%s[%lu,%u,%u,%u]", i ? "," : "",
                        (unsigned long)c.ticks, c.in, c.out, c.awake);
        if (len > (int)sizeof(part) - 40) {
            if (httpd_resp_send_chunk(req, part, len) != ESP_OK) {
                return ESP_FAIL;
            }
            len = 0;
        }
    }
    len += snprintf(part + len, sizeof(part) - (size_t)len, "]}");
    httpd_resp_send_chunk(req, part, len);
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t h_capture_arm(httpd_req_t *req)
{
    if (!guard(req, true)) {
        return ESP_OK;
    }
    aw_port_capture_arm();
    return answer(req, true, "Recording the next line changes.");
}

static esp_err_t h_port_reset(httpd_req_t *req)
{
    if (!guard(req, true)) {
        return ESP_OK;
    }
    aw_port_reset_stats();
    return answer(req, true, "Counters cleared.");
}

/* Anything else: send the browser to the page (this is what makes phones open it in set-up mode). */
static esp_err_t h_other(httpd_req_t *req)
{
    char ip[16], url[40];

    if (!guard(req, false)) {
        return ESP_OK;
    }
    aw_wifi_ip(ip, sizeof(ip));
    snprintf(url, sizeof(url), "http://%s/", ip);
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", url);
    return httpd_resp_send(req, NULL, 0);
}

#if CONFIG_AW_MEAS_PAGES
static esp_err_t h_meas(httpd_req_t *req) { return guard(req, true) ? aw_meas_get(req) : ESP_OK; }
static esp_err_t h_meas_do(httpd_req_t *req) { return guard(req, true) ? aw_meas_do(req) : ESP_OK; }
static esp_err_t h_meas_last(httpd_req_t *req) { return guard(req, true) ? aw_meas_last(req) : ESP_OK; }
static esp_err_t h_meas_lastlog(httpd_req_t *req) { return guard(req, true) ? aw_meas_lastlog(req) : ESP_OK; }
static esp_err_t h_meas_walk(httpd_req_t *req) { return guard(req, true) ? aw_meas_walk(req) : ESP_OK; }
static esp_err_t h_meas_slot(httpd_req_t *req) { return guard(req, true) ? aw_meas_slot(req) : ESP_OK; }
#endif

#if CONFIG_AW_MODEM
#include "aw_mchip.h"
static esp_err_t h_modem(httpd_req_t *req) { return guard(req, true) ? aw_mchip_get(req) : ESP_OK; }
static esp_err_t h_modem_reset(httpd_req_t *req) { return guard(req, true) ? aw_mchip_reset(req) : ESP_OK; }
static esp_err_t h_modem_end(httpd_req_t *req) { return guard(req, true) ? aw_mchip_end(req) : ESP_OK; }
static esp_err_t h_modem_wait(httpd_req_t *req) { return guard(req, true) ? aw_mchip_wait(req) : ESP_OK; }
#if CONFIG_AW_MODEM_STAND
static esp_err_t h_modem_stand(httpd_req_t *req) { return guard(req, true) ? aw_mchip_stand(req) : ESP_OK; }
#ifdef P2_CTL
static esp_err_t h_modem_pad(httpd_req_t *req) { return guard(req, true) ? aw_mchip_pad(req) : ESP_OK; }
#endif
#endif
static esp_err_t h_modem_name(httpd_req_t *req)
{
    char body[80], name[40];
    int n, k, r;

    if (!guard(req, true) || (n = read_form(req, body, sizeof(body))) < 0) {
        return ESP_OK;
    }
    k = aw_form_get(body, (size_t)n, "name", name, sizeof(name));
    r = k < 0 ? -1 : aw_mchip_name(name, (size_t)k);
    return answer(req, r == 0, r == 0 ? "Saved. Used from your next connection." :
                  r == -2 ? "This firmware has no built-in helper." : "Use 1 to 12 letters, digits, spaces or . ! ? _ -");
}
#endif
#if CONFIG_AW_SELF
#include "aw_upd.h"
static esp_err_t h_self_get(httpd_req_t *req) { return guard(req, true) ? aw_upd_get(req) : ESP_OK; }
static esp_err_t h_self_post(httpd_req_t *req)
{
    char body[40];
    int n;

    if (!guard(req, true) || (n = read_form(req, body, sizeof(body))) < 0 || in_call(req)) {
        return ESP_OK;
    }
    return aw_upd_post(req, body, (size_t)n);
}
#endif

void aw_httpd_start(void)
{
    static const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = h_index},
        {.uri = "/api/status", .method = HTTP_GET, .handler = h_status},
        {.uri = "/api/wifi", .method = HTTP_POST, .handler = h_wifi},
        {.uri = "/api/helper", .method = HTTP_POST, .handler = h_helper},
        {.uri = "/api/admin", .method = HTTP_POST, .handler = h_admin},
        {.uri = "/way", .method = HTTP_GET, .handler = h_way_page},
        {.uri = "/api/way/sink", .method = HTTP_POST, .handler = h_way_sink},
        {.uri = "/api/way", .method = HTTP_GET, .handler = h_way_get},
        {.uri = "/api/way", .method = HTTP_POST, .handler = h_way},
        {.uri = "/api/restart", .method = HTTP_POST, .handler = h_restart},
        {.uri = "/api/setup", .method = HTTP_POST, .handler = h_setup},
        {.uri = "/api/update", .method = HTTP_POST, .handler = h_update},
        {.uri = "/api/update", .method = HTTP_GET, .handler = h_update_get},
        {.uri = "/api/auth", .method = HTTP_POST, .handler = h_auth},
        {.uri = "/api/log", .method = HTTP_GET, .handler = h_log},
        {.uri = "/api/diag", .method = HTTP_GET, .handler = h_diag},
        {.uri = "/api/capture", .method = HTTP_GET, .handler = h_capture},
        {.uri = "/api/capture/arm", .method = HTTP_POST, .handler = h_capture_arm},
        {.uri = "/api/port/reset", .method = HTTP_POST, .handler = h_port_reset},
#if CONFIG_AW_MEAS_PAGES
        {.uri = "/api/meas", .method = HTTP_GET, .handler = h_meas},
        {.uri = "/api/meas/do", .method = HTTP_POST, .handler = h_meas_do},
        {.uri = "/api/meas/last", .method = HTTP_GET, .handler = h_meas_last},
        {.uri = "/api/meas/lastlog", .method = HTTP_GET, .handler = h_meas_lastlog},
        {.uri = "/api/meas/walk", .method = HTTP_GET, .handler = h_meas_walk},
        {.uri = "/api/meas/slot", .method = HTTP_GET, .handler = h_meas_slot},
#endif
#if CONFIG_AW_SELF
        {.uri = "/api/self", .method = HTTP_GET, .handler = h_self_get},
        {.uri = "/api/self", .method = HTTP_POST, .handler = h_self_post},
#endif
#if CONFIG_AW_MODEM
        {.uri = "/api/modem", .method = HTTP_GET, .handler = h_modem},
        {.uri = "/api/modem/reset", .method = HTTP_POST, .handler = h_modem_reset},
        {.uri = "/api/modem/end", .method = HTTP_POST, .handler = h_modem_end},
        {.uri = "/api/modem/wait", .method = HTTP_POST, .handler = h_modem_wait},
        {.uri = "/api/modem/name", .method = HTTP_POST, .handler = h_modem_name},
#if CONFIG_AW_MODEM_STAND
        {.uri = "/api/modem/stand", .method = HTTP_POST, .handler = h_modem_stand},
#ifdef P2_CTL
        {.uri = "/api/modem/pad", .method = HTTP_POST, .handler = h_modem_pad},
#endif
#endif
#endif
        {.uri = "/*", .method = HTTP_GET, .handler = h_other},
    };
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();

    cfg.core_id = 0; /* never on the port's core */
    cfg.stack_size = 8192;
    cfg.max_uri_handlers = sizeof(uris) / sizeof(uris[0]);
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    cfg.recv_wait_timeout = 10;
    cfg.lru_purge_enable = true;
    if (httpd_start(&server, &cfg) != ESP_OK) {
        server = NULL;
        ESP_LOGE(TAG, "portal not started");
        return;
    }
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        httpd_register_uri_handler(server, &uris[i]);
    }
}
