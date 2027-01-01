/* SPDX-License-Identifier: GPL-3.0-only
 * Stands in for the full firmware: the same calls in the same order (settings, start confirmed, update into the other slot, web server), without the radio. */
#include <stdio.h>
#include <string.h>
#include "aedoor.h"
#include "esp_app_desc.h"
#include "esp_eth.h"
#include "esp_event.h"
#include "esp_flash.h"
#include "esp_flash_internal.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "dg_ops.h"

#include "todo.h"
unsigned long todo;
extern int dg_here;

int aw_ota_confirm(void), aw_ota_on_trial(void), aw_upload_hold(void);        /* firmware.c: a file of its own, as in the full firmware, else the component would not get the calls */
/* as aw_upd.c does it: only a version on trial is noted as good, and again until it worked */
static void note(void)
{
    if (todo & NEVER_HOME) { printf("##TRIAL %d\n", aw_ota_on_trial()); return; }
    if (!aw_ota_on_trial()) { printf("##NOT ON TRIAL\n"); return; }
    for (int i = 1; i <= 3; i++) { int bad = aw_ota_confirm(); printf("##NOTED %d try %d, now on trial %d\n", bad, i, aw_ota_on_trial()); if (!bad) return; }
}
/* the table can't be read, or is a stranger's */
int __real_dg_layout(const dg_ops *f);
int __wrap_dg_layout(const dg_ops *f) { return todo & BAD_TABLE ? 0 : __real_dg_layout(f); }

static void settings(void)
{
    nvs_handle_t h; uint32_t n = 0; esp_err_t e = nvs_flash_init();

    printf("##NVS %x\n", e); if (e) return;
    if (todo & ERASE) { printf("##ERASE %x\n", nvs_flash_erase()); printf("##NVS again %x\n", nvs_flash_init()); }
    e = nvs_open("one", NVS_READWRITE, &h); if (!e) { nvs_get_u32(h, "n", &n); e = nvs_set_u32(h, "n", ++n); if (!e) e = nvs_commit(h); nvs_close(h); }
    printf("##COUNT %u %x\n", (unsigned)n, e);
}
static void update(uint32_t size)
{
    static uint8_t b[4096]; const esp_partition_t *run = esp_ota_get_running_partition(), *to = aedoor_here() ? NULL : esp_ota_get_next_update_partition(NULL); esp_ota_handle_t h; esp_err_t e;

    if (!to) { printf("##UPDATE no slot\n"); return; }
    e = esp_ota_begin(to, size, &h);
    for (uint32_t i = 0; !e && i < size; i += sizeof b) { e = esp_partition_read(run, i, b, sizeof b); if (!e) e = esp_ota_write(h, b, size - i < sizeof b ? size - i : sizeof b); }
    if (!e) e = esp_ota_end(h);
    if (!e) e = esp_ota_set_boot_partition(to);
    printf("##UPDATE into %s: %x\n", to->label, e); fflush(stdout); if (!e) esp_restart();
}
static void scan(void)
{
    static uint8_t junk[4096]; uint32_t from = 1, n = 0;           /* in the table's sector its last bytes: behind them ESP-IDF itself lets anybody write (partition_target.c) */

    for (uint32_t a = 0; a <= 0x400000; a += 0x1000) {
        int open = a < 0x400000 && (esp_flash_write(NULL, junk, a + (a == 0x8000 ? 0xBFC : 0xFFC), 4) == ESP_OK || esp_flash_erase_region(NULL, a, 0x1000) == ESP_OK);
        if (open && from == 1) from = a;
        if (!open && from != 1) { printf("##OPEN %x-%x\n", (unsigned)from, (unsigned)a); from = 1; n++; }
    }
    printf("##OPENED %u ranges\n", (unsigned)n);
}
static esp_eth_handle_t card;
static void card_stop(void) { esp_eth_stop(card); }
static esp_err_t h_state(httpd_req_t *q) { return httpd_resp_sendstr(q, "{\"net\":\"home\",\"ok\":true}"); }
static void net(void)
{
    esp_netif_config_t nc = ESP_NETIF_DEFAULT_ETH(); eth_mac_config_t mc = ETH_MAC_DEFAULT_CONFIG(); eth_phy_config_t pc = ETH_PHY_DEFAULT_CONFIG(); httpd_handle_t s; httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    static const httpd_uri_t u = { .uri = "/api/state", .method = HTTP_GET, .handler = h_state };

    pc.autonego_timeout_ms = 100; esp_netif_init(); esp_event_loop_create_default(); esp_netif_t *i = esp_netif_new(&nc);
    esp_eth_config_t ec = ETH_DEFAULT_CONFIG(esp_eth_mac_new_openeth(&mc), esp_eth_phy_new_dp83848(&pc));
    ESP_ERROR_CHECK(esp_eth_driver_install(&ec, &card)); ESP_ERROR_CHECK(esp_netif_attach(i, esp_eth_new_netif_glue(card))); ESP_ERROR_CHECK(esp_eth_start(card)); esp_register_shutdown_handler(card_stop);
    c.max_uri_handlers = 1; unsigned before = esp_get_free_heap_size(); ESP_ERROR_CHECK(httpd_start(&s, &c)); ESP_ERROR_CHECK(httpd_register_uri_handler(s, &u));       /* the component's own page does not take the firmware's room */
    printf("##WEB %u at %d ms\n", before - (unsigned)esp_get_free_heap_size(), (int)(esp_timer_get_time() / 1000));
}
static int hold(int from, int secs, int online) { int r = 0; for (int i = from; i < secs; i++) r |= aedoor_button(1, online); return r | aedoor_button(0, online); }
static void button(void)
{
    int r[8];

    r[0] = hold(0, 40, 0);                                          /* down since the start */
    r[1] = hold(0, 4, 0); r[2] = hold(0, 5, 0); r[3] = hold(0, 14, 0); r[4] = hold(0, 15, 1); r[5] = hold(0, 60, 1); r[6] = aedoor_button(0, 0); r[7] = 0;
    for (int i = 0; i < 1000; i++) r[7] |= aedoor_button(1, 0);     /* never let go */
    printf("##BUTTON %d %d %d %d %d %d %d %d\n", r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]); fflush(stdout);
    aedoor_button(0, 1); hold(0, 15, 0); printf("##BUTTON still here\n");
}
/* AT%B from the Saturn: 1 begins the check, R goes back */
static void sat_back(void)
{
    int64_t t = esp_timer_get_time(); int c = 9, r; unsigned heap = esp_get_free_heap_size();

    printf("##SAT begin\n"); fflush(stdout);
    if (!(todo & NO_CHECK)) { c = aedoor_back_check(); printf("##SAT check %d, %u us\n", c, (unsigned)(esp_timer_get_time() - t)); }
    while (aedoor_back_state() == AEDOOR_BACK_CHECKING) vTaskDelay(1);
    printf("##SAT state %d after %u ms, heap %d\n", aedoor_back_state(), (unsigned)((esp_timer_get_time() - t) / 1000), (int)(heap - esp_get_free_heap_size()));
    t = esp_timer_get_time(); r = aedoor_back(); printf("##SAT back %d, %u ms, at %u ms\n", r, (unsigned)((esp_timer_get_time() - t) / 1000), (unsigned)(esp_timer_get_time() / 1000)); fflush(stdout);
    if (!r) esp_restart();
}
void app_main(void)
{
    dg_orders o; esp_flash_read(NULL, &o, DG_ORDERS, sizeof o); todo = o.magic == 0x54534554 ? o.todo : 0;
    const esp_partition_t *run = esp_ota_get_running_partition(); esp_ota_img_states_t st = 99; unsigned heap = esp_get_free_heap_size();

    if (todo & BLIND) dg_here = 1;                                  /* as before 0.1.2: it takes the Door for granted */
    esp_ota_get_state_partition(run, &st); int64_t t = esp_timer_get_time(); int here = aedoor_here();
    printf("\n##ONE runs %s here %d (%d) state %d, looked %u us, heap %d\n", run ? run->label : "-", here, dg_here, (int)st, (unsigned)(esp_timer_get_time() - t), (int)(heap - esp_get_free_heap_size()));
    settings();
    if (!(todo & NO_CONFIRM)) note();
    if ((todo & UPDATE) && st != ESP_OTA_IMG_PENDING_VERIFY) update(o.cut_how);
    if (todo & SCAN) scan();
    if (todo & BUTTON) button();
    if (todo & SAT_BACK) sat_back();
    if (todo & NET) net();
    printf("##DONE FULL 0\n"); fflush(stdout);
    if (!(todo & NET)) return;
    for (int s = 0;; s++) {                                         /* main.c's once a second */
        aedoor_button(0, aw_upload_hold());
        if (s == 13) { printf("##STACK %u never used\n", (unsigned)uxTaskGetStackHighWaterMark(NULL)); fflush(stdout); }
        if ((todo & CRASH_15) && esp_timer_get_time() > 15000000) { printf("##CRASH\n"); fflush(stdout); abort(); }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
