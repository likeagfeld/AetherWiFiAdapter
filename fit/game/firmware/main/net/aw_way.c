/* SPDX-License-Identifier: GPL-3.0-only */
#include "aw_way.h"
extern int aw_upload_hold(void);
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aw_fig.h"
#include "aw_net.h"
#include "aefw.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_private/wifi.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/icmp.h"
#include "lwip/ip.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/raw.h"
#include "lwip/tcpip.h"
#include "lwip/udp.h"

static const char *TAG = "aw_way";
static const char *const NAME[AW_WAY_N] = { "off", "20mhz", "voice", "send1", "take1", "low", "portoff", "bg" };
#define KEY "wifiway"
#define VOICE_TOS 0xC0          /* IP precedence 6: the driver's voice queue (ESP-IDF, Wi-Fi QoS) */
#define ECHO_MS 100             /* one echo each time, the usual queue and the voice queue in turn: the same air for both */
#define LOST_US 1000000
#define JOIN_S 60
#define QUIET_S 180
#define WHY "wifiwaywhy"           /* the reason of the last start nobody asked for, for the next time this image runs: 1 power, 4 crash, 9 supply */

/* [0] the usual queue, [1] the voice queue. there: until the driver said it had left; back: until the router's answer came */
static struct { uint32_t sent; aw_fig_ms_t there, back; } leg[2];
static struct { int64_t at; uint16_t seq; uint8_t k, left, back; } open_[16];
static struct raw_pcb *pcb[2];
static uint16_t seq;
static volatile int todo;
static uint32_t ping_in, pong[2];       /* pings from outside since dir=1: come in here; our answers the driver is through with: confirmed, given up */
static uint32_t done[2];        /* frames the driver is through with: [0] confirmed by the router, [1] given up after its repeats */

/* ---- what is in the air on our channel: every frame we can hear while it listens. Its length and rate give the time it took. */
static struct { uint32_t ms, ours_us, other_us, ours, other, broken, beacons; int32_t noise, rssi; uint32_t slow; } air;
static volatile int listening;
static int64_t air_at;
static uint8_t bss[6];
static esp_timer_handle_t air_end;
static uint32_t took_us(const wifi_pkt_rx_ctrl_t *c)
{
    static const uint16_t LEGACY[16] = { 10, 20, 55, 110, 0, 20, 55, 110, 480, 240, 120, 60, 540, 360, 180, 90 };     /* in 100 kbit/s */
    static const uint16_t HT20[8] = { 65, 130, 195, 260, 390, 520, 585, 650 };
    uint32_t r = c->sig_mode ? HT20[c->mcs & 7] : LEGACY[c->rate & 15];

    if (c->sig_mode && c->cwb) {
        r = r * 27u / 13u;
    }
    return r ? (c->sig_mode ? 36u : (c->rate & 15) < 8 ? 192u : 20u) + c->sig_len * 80u / r : 0;
}
static void heard_one(void *buf, wifi_promiscuous_pkt_type_t type)
{
    const wifi_promiscuous_pkt_t *p = buf;
    const wifi_pkt_rx_ctrl_t *c = &p->rx_ctrl;
    const uint8_t *h = p->payload;
    uint32_t us = took_us(c);

    if (type == WIFI_PKT_MISC) {
        return;
    }
    if (c->rx_state) {
        air.broken++;
        return;
    }
    if (c->sig_len < 24) {
        return;
    }
    if (!memcmp(h + 4, bss, 6) || !memcmp(h + 10, bss, 6) || !memcmp(h + 16, bss, 6)) {
        air.ours++;
        air.ours_us += us;
        if (h[0] == 0x80) {
            air.beacons++;
            air.noise += c->noise_floor;
            air.rssi += c->rssi;
        }
    } else {
        air.other++;
        air.other_us += us;
    }
    air.slow += !c->sig_mode && (c->rate & 15) < 8;
}
static void air_stop(void *arg)
{
    (void)arg;
    (void)esp_wifi_set_promiscuous(false);
    air.ms = (uint32_t)((esp_timer_get_time() - air_at) / 1000);
    listening = 0;
}
static const char *air_start(int s)
{
    const esp_timer_create_args_t a = { .callback = air_stop, .name = "aw_air" };
    const wifi_promiscuous_filter_t f = { .filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA | WIFI_PROMIS_FILTER_MASK_FCSFAIL };
    wifi_ap_record_t ap;

    if (listening || todo > 0) {
        return "It is measuring.";
    }
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) {
        return "Not joined.";
    }
    if (air_end == NULL && esp_timer_create(&a, &air_end) != ESP_OK) {
        return "No memory for it.";
    }
    memcpy(bss, ap.bssid, 6);
    memset(&air, 0, sizeof(air));
    (void)esp_wifi_set_promiscuous_filter(&f);
    (void)esp_wifi_set_promiscuous_rx_cb(heard_one);
    air_at = esp_timer_get_time();
    listening = 1;
    if (esp_wifi_set_promiscuous(true) != ESP_OK || esp_timer_start_once(air_end, (uint64_t)s * 1000000u) != ESP_OK) {
        (void)esp_wifi_set_promiscuous(false);
        listening = 0;
        return "It did not start.";
    }
    return NULL;
}

/* ---- the two directions apart: a PC sends counted packets to port 20099. The answer says how many came in until then and when, so the
 * PC knows what was lost on the way to us, and what of our answers on the way back. Odd ones are answered in the voice queue. */
#define DIR_PORT 20099
static struct udp_pcb *dir_pcb;
static uint32_t dir_in;
static void put32(uint8_t *b, uint32_t v) { b[0] = (uint8_t)(v >> 24); b[1] = (uint8_t)(v >> 16); b[2] = (uint8_t)(v >> 8); b[3] = (uint8_t)v; }
static void dir_came(void *arg, struct udp_pcb *u, struct pbuf *p, const ip_addr_t *from, u16_t port)
{
    uint8_t d[32];

    (void)arg;
    if (p->tot_len == sizeof(d) && pbuf_copy_partial(p, d, sizeof(d), 0) == sizeof(d) && !memcmp(d, "AWD1", 4)) {
        struct pbuf *o = pbuf_alloc(PBUF_TRANSPORT, sizeof(d), PBUF_RAM);

        dir_in = (d[4] | d[5] | d[6] | d[7]) ? dir_in + 1 : 1;                 /* number 0 begins a new count */
        put32(d + 8, dir_in);
        put32(d + 12, (uint32_t)esp_timer_get_time());
        if (o != NULL) {
            (void)pbuf_take(o, d, sizeof(d));
            u->tos = (d[7] & 1) ? VOICE_TOS : 0;
            (void)udp_sendto(u, o, from, port);
            pbuf_free(o);
        }
    }
    pbuf_free(p);
}
/* every ping from outside is counted and goes on to the stack, which answers it */
static u8_t ping_came(void *arg, struct raw_pcb *p_, struct pbuf *p, const ip_addr_t *from)
{
    uint8_t h[21];

    (void)arg; (void)p_; (void)from;
    if (pbuf_copy_partial(p, h, sizeof(h), 0) == sizeof(h) && h[0] == 0x45 && h[20] == 8) {
        ping_in++;
    }
    return 0;
}

static void dir_open(void *arg)
{
    static struct raw_pcb *ping;

    (void)arg;
    ping_in = pong[0] = pong[1] = 0;
    if (ping == NULL && (ping = raw_new(IP_PROTO_ICMP)) != NULL) {
        raw_recv(ping, ping_came, NULL);
        (void)raw_bind(ping, IP_ADDR_ANY);
    }
    if (dir_pcb == NULL && (dir_pcb = udp_new()) != NULL) {
        if (udp_bind(dir_pcb, IP_ADDR_ANY, DIR_PORT) != ERR_OK) {
            udp_remove(dir_pcb);
            dir_pcb = NULL;
            return;
        }
        udp_recv(dir_pcb, dir_came, NULL);
    }
}
static esp_timer_handle_t tick;
static uint32_t joined_ms, joins, drops;
static esp_timer_handle_t guard_;
static volatile uint32_t asked_s;   /* when the page was last asked for */
static volatile uint32_t armed_s;   /* a game: until then nobody has to ask. This start only */
static volatile uint32_t lost_s;    /* since when the WiFi is gone, 0: it is there */
#define GAME_MIN 40

int aw_way(void)
{
    static int way = -1;
    char s[8];

    if (way < 0) {
        aw_store_get_str(KEY, s, sizeof(s));
        way = AW_WAY_OFF;
        for (int i = 0; i < AW_WAY_N; i++) {
            if (!strcmp(s, NAME[i])) {
                way = i;
            }
        }
    }
    return way;
}
const char *aw_way_name(void) { return NAME[aw_way()]; }

static void on_left(uint8_t ifidx, uint8_t *data, uint16_t *len, bool ok)
{
    (void)ifidx;
    if (data != NULL && len != NULL) {
        aw_way_left(data, *len, ok);
    }
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)data;
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        uint32_t ms = (uint32_t)(esp_timer_get_time() / 1000);

        joins++;
        lost_s = 0;
        if (!joined_ms) {
            joined_ms = ms;
        }
        (void)esp_wifi_set_tx_done_cb(on_left);     /* counted from now on; a game's own (aw_mchip.c) takes its place and counts too */
        ESP_LOGW(TAG, "MEASURING BUILD, not for players. The radio's way: %s. Joined %lu ms after the start", aw_way_name(), (unsigned long)ms);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        drops++;
        if (joins && !lost_s) {
            lost_s = (uint32_t)(esp_timer_get_time() / 1000000);
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START && aw_way() == AW_WAY_LOW) {
        if (esp_wifi_set_max_tx_power(34) != ESP_OK) {      /* 8.5 dBm in place of 20: under what holds the drift of issue 19621 */
            ESP_LOGE(TAG, "the lower power was refused");
        }
    }
}

/* The player's firmware comes back by itself, no cable and no PC needed: after every start nobody asked for (the power was off, a crash, the
 * supply fell), when the WiFi is not joined within a minute or stays away for one, and when nobody has asked about us for three: a game
 * armed by command puts that last one off, for 40 minutes at most. */
static const char *go_back(void)
{
    const esp_partition_t *o = esp_ota_get_next_update_partition(NULL);
    esp_app_desc_t d;

    (void)aw_store()->set_str(NULL, KEY, NAME[AW_WAY_OFF]);
    if (o == NULL || esp_ota_get_partition_description(o, &d) != ESP_OK) {
        return "There is no other firmware to go back to.";
    }
    if (esp_ota_set_boot_partition(o) != ESP_OK) {              /* it checks that image first */
        return "The other firmware is not whole.";
    }
    ESP_LOGW(TAG, "back to %s in %s", d.version, o->label);
    return NULL;
}

static void on_guard(void *arg)
{
    uint32_t at = (uint32_t)(esp_timer_get_time() / 1000000);
    uint32_t lost = lost_s;
    int quiet = at - asked_s >= QUIET_S && at >= armed_s, away = lost && at - lost >= JOIN_S;

    (void)arg;
    if ((!joins && at >= JOIN_S) || quiet || away) {
        const char *bad = go_back();

        ESP_LOGE(TAG, "%s: %s. %s", aw_way_name(), away ? "the WiFi stays away" : quiet ? "nobody asks any more" : "not joined", bad ? bad : "The other firmware again");
        esp_timer_stop(guard_);
        if (bad == NULL || aw_way() != AW_WAY_OFF) {
            aw_restart_soon();
        }
    }
}

void aw_way_init_cfg(wifi_init_config_t *cfg)
{
    ESP_LOGW(TAG, "MEASURING BUILD, not for players. The radio's way: %s", aw_way_name());
    if (aw_way() == AW_WAY_SEND1) {
        cfg->ampdu_tx_enable = 0;
    }
    if (aw_way() == AW_WAY_TAKE1) {
        cfg->ampdu_rx_enable = 0;
    }
    if (esp_reset_reason() != ESP_RST_SW) {
        const char *bad = go_back();

        aw_store_set_u8(WHY, (uint8_t)esp_reset_reason());
        ESP_LOGE(TAG, "a start nobody asked for, reason %d. %s", (int)esp_reset_reason(), bad ? bad : "The other firmware again");
        if (bad == NULL) {
            aw_restart_soon();
        }
    } else {
        const esp_timer_create_args_t a = { .callback = on_guard, .name = "aw_wayg" };

        if (esp_timer_create(&a, &guard_) == ESP_OK) {
            esp_timer_start_periodic(guard_, 5000000);
        }
    }
    aefw_sock_voice = aw_way() == AW_WAY_VOICE;
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_event, NULL);
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_START, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
}

/* Without the port's loop core 1 rests. The Saturn does not see the adapter then, so the next start has all as ever again. */
int aw_way_port(void)
{
    if (aw_way() != AW_WAY_PORTOFF) {
        return 1;
    }
    (void)aw_store()->set_str(NULL, KEY, NAME[AW_WAY_OFF]);
    ESP_LOGW(TAG, "the Saturn's port is not served until the next start");
    return 0;
}

void aw_way_sta(void)
{
    if (aw_way() == AW_WAY_20MHZ && esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW_HT20) != ESP_OK) {
        ESP_LOGE(TAG, "20 MHz was refused");
    }
    /* no 802.11n: no bundles in either direction, no 40 MHz, 54 Mbit/s at most */
    if (aw_way() == AW_WAY_BG && esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G) != ESP_OK) {
        ESP_LOGE(TAG, "802.11b/g was refused");
    }
}

/* ---- the measure: all on the network stack's task but aw_way_left, which is the WiFi task's */
void aw_way_left(const uint8_t *f, size_t n, int ok)
{
    int64_t now = esp_timer_get_time();

    done[!ok]++;
    if (n >= 14 + 28 && f[12] == 8 && f[13] == 0 && f[14] == 0x45 && f[23] == 1 && f[34] == 0) {
        pong[!ok]++;
    }

    if (n < 14 + 28 || f[12] != 8 || f[13] != 0 || f[14] != 0x45 || f[23] != 1 || f[34] != 8 || f[38] != 0xAE || f[39] != 0x7E) {
        return;
    }
    for (int i = 0; i < 16; i++) {
        uint16_t s = (uint16_t)(f[40] << 8 | f[41]);

        if (open_[i].at && open_[i].seq == s && !open_[i].left) {
            open_[i].left = 1;
            aw_fig_ms(&leg[open_[i].k].there, (uint32_t)((now - open_[i].at + 500) / 1000));
        }
    }
}
static u8_t came(void *arg, struct raw_pcb *p_, struct pbuf *p, const ip_addr_t *from)
{
    uint8_t d[72];
    u16_t n = pbuf_copy_partial(p, d, sizeof(d), 0);
    int64_t now = esp_timer_get_time();

    (void)arg; (void)p_; (void)from;
    for (int i = 0; i < 16; i++) {
        if (open_[i].at && aw_fig_echo_is(d, n, open_[i].seq)) {
            if (!open_[i].back) {
                open_[i].back = 1;
                aw_fig_ms(&leg[open_[i].k].back, (uint32_t)((now - open_[i].at + 500) / 1000));
            }
            pbuf_free(p);
            return 1;
        }
    }
    return 0;
}
static void swept(int i)
{
    if (open_[i].at) {
        leg[open_[i].k].there.lost += !open_[i].left;
        leg[open_[i].k].back.lost += !open_[i].back;
        open_[i].at = 0;
    }
}
static void ask(void *arg)
{
    int64_t now = esp_timer_get_time();
    struct pbuf *p;
    ip_addr_t to;
    int i, k;

    (void)arg;
    for (i = 0; i < 16; i++) {
        if (open_[i].at && now - open_[i].at > LOST_US) {
            swept(i);
        }
    }
    if (todo <= 0) {
        if (todo-- < -(LOST_US / 1000 / ECHO_MS) - 1) {         /* the last ones had their second */
            esp_timer_stop(tick);
        }
        return;
    }
    if (netif_default == NULL || ip4_addr_isany_val(*netif_ip4_gw(netif_default))) {
        return;
    }
    todo--;
    seq++;
    k = seq & 1;
    i = seq % 16;
    if (pcb[k] == NULL) {
        pcb[k] = raw_new(IP_PROTO_ICMP);
        if (pcb[k] == NULL) {
            return;
        }
        pcb[k]->tos = k ? VOICE_TOS : 0;
        raw_recv(pcb[k], came, NULL);
        (void)raw_bind(pcb[k], IP_ADDR_ANY);
    }
    p = pbuf_alloc(PBUF_IP, AW_FIG_ECHO, PBUF_RAM);
    if (p == NULL) {
        return;
    }
    swept(i);
    aw_fig_echo(p->payload, seq);
    ip_addr_copy_from_ip4(to, *netif_ip4_gw(netif_default));
    open_[i].seq = seq;
    open_[i].k = (uint8_t)k;
    open_[i].left = open_[i].back = 0;
    open_[i].at = now;
    leg[k].sent++;
    if (raw_sendto(pcb[k], p, &to) != ERR_OK) {
        swept(i);
    }
    pbuf_free(p);
}
static void on_tick(void *arg) { (void)arg; (void)tcpip_try_callback(ask, NULL); }

const char *aw_way_do(const char *way, const char *back, const char *echo, const char *air_s, const char *dir, int *restart)
{
    *restart = 0;
    asked_s = (uint32_t)(esp_timer_get_time() / 1000000);
    if (strncmp(way, "game", 4) && strcmp(way, "mark") && strcmp(way, "nomark") && aw_upload_hold()) {      /* those three need no restart: also with the Saturn in the lobby */
        return "The Saturn is online. Do this after the game.";
    }
    if (back[0]) {      /* the firmware of the other place starts again */
        const char *bad = go_back();

        *restart = bad == NULL;
        return bad;
    }
    if (dir[0] == '2') {        /* its repeats, time-outs, broken frames and full buffers since the start: a table in the log */
        ESP_LOGI(TAG, "DRIVER %lu", (unsigned long)(esp_timer_get_time() / 1000));
        return esp_wifi_statis_dump(WIFI_STATIS_BUFFER | WIFI_STATIS_RXTX | WIFI_STATIS_HW) == ESP_OK ? NULL : "The driver told nothing.";
    }
    if (dir[0]) {
        return tcpip_callback(dir_open, NULL) == ERR_OK ? NULL : "It did not open.";
    }
    if (air_s[0]) {
        int s = atoi(air_s);

        return s >= 5 && s <= 60 ? air_start(s) : "5 to 60 seconds.";
    }
    if (echo[0]) {
        const esp_timer_create_args_t a = { .callback = on_tick, .name = "aw_way" };
        int s = atoi(echo);

        if (s < 10 || s > 120) {
            return "10 to 120 seconds.";
        }
        if (todo > 0 || listening) {
            return "It is measuring.";
        }
        if (tick == NULL && esp_timer_create(&a, &tick) != ESP_OK) {
            return "No memory for it.";
        }
        esp_timer_stop(tick);
        memset(leg, 0, sizeof(leg));
        memset(open_, 0, sizeof(open_));
        todo = s * 1000 / ECHO_MS;
        return esp_timer_start_periodic(tick, ECHO_MS * 1000) == ESP_OK ? NULL : "It did not start.";
    }
    /* without a restart, and for this start only: between two games, both players in the lobby */
    if (!strncmp(way, "game", 4)) {
        int m = atoi(way + 4);

        if (m < 1 || m > GAME_MIN) {
            return "game1 to game40: minutes.";
        }
        armed_s = asked_s + (uint32_t)m * 60u;
        ESP_LOGW(TAG, "a game: nobody has to ask for %d minutes", m);
        return NULL;
    }
    if (!strcmp(way, "mark") || !strcmp(way, "nomark")) {
        aefw_sock_voice = way[0] == 'm';
        ESP_LOGW(TAG, "the pads are %s from now on", aefw_sock_voice ? "marked" : "not marked");
        return NULL;
    }
    for (int i = 0; i < AW_WAY_N; i++) {
        if (!strcmp(way, NAME[i])) {
            *restart = 1;
            return aw_store()->set_str(NULL, KEY, way) == 0 ? NULL : "Not saved.";
        }
    }
    return "way: off, 20mhz, voice, send1, take1, low, portoff or bg.";
}

/* The sender's own state, read only: private memory of ESP-IDF 5.5.7's libphy.a, places as in espressif/esp-idf issue 19621. table: 24 steps of
 * damping from the calibration at the start, signed; 57 or more in it = that calibration failed and the sender is weak. gain: the correction
 * while it runs, near 0 when well, falling on and on when it drifts. */
extern uint8_t chip7_sleep_params[], phy_set_most_tpw_disbg;
size_t aw_way_text(char *out, size_t cap)
{
    const esp_partition_t *o = esp_ota_get_next_update_partition(NULL);
    esp_app_desc_t d;
    wifi_bandwidth_t bw = 0;
    wifi_ap_record_t ap;
    size_t k = 0;
    int second = -1;
    int8_t dbm4 = 0;
    uint8_t proto = 0;
    wifi_phy_mode_t phy = 0;

    asked_s = (uint32_t)(esp_timer_get_time() / 1000000);
    if (o == NULL || esp_ota_get_partition_description(o, &d) != ESP_OK) {
        d.version[0] = 0;
    }
    (void)esp_wifi_get_bandwidth(WIFI_IF_STA, &bw);
    (void)esp_wifi_get_max_tx_power(&dbm4);
    (void)esp_wifi_get_protocol(WIFI_IF_STA, &proto);
    (void)esp_wifi_sta_get_negotiated_phymode(&phy);
    memset(&ap, 0, sizeof(ap));
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        second = (int)ap.second;
    }
#define PUT(...) do { int w_ = snprintf(out + k, cap - k, __VA_ARGS__); if (w_ < 0 || (size_t)w_ >= cap - k) { return 0; } k += (size_t)w_; } while (0)
    PUT("{\"measuring\":true,\"way\":\"%s\",\"other\":\"%s\",\"bandwidth\":%d,\"second\":%d,\"joined_ms\":%lu,\"joins\":%lu,\"drops\":%lu,\"to_go\":%d",
        aw_way_name(), d.version, (int)bw, second, (unsigned long)joined_ms, (unsigned long)joins, (unsigned long)drops, todo > 0 ? todo : 0);
    for (int i = 0; i < 2; i++) {
        PUT(",\"%s\":{\"sent\":%lu", i ? "voice" : "usual", (unsigned long)leg[i].sent);
        for (int j = 0; j < 2; j++) {
            const aw_fig_ms_t *m = j ? &leg[i].back : &leg[i].there;

            PUT(",\"%s\":[%u,%d,%d,%d,%d,%u]", j ? "back" : "left", m->lost, aw_fig_quant(m, 500), aw_fig_quant(m, 900), aw_fig_quant(m, 950), aw_fig_quant(m, 995), m->most);
        }
        PUT("}");
    }
    PUT(",\"protocol\":%d,\"phy\":%d,\"router\":{\"n\":%d,\"ax\":%d}", proto, (int)phy, ap.phy_11n, ap.phy_11ax);      /* what we allow, what was agreed, what the router says it does */
    PUT(",\"sender\":{\"gain\":%d,\"hold\":%u,\"code\":%u,\"table\":[", (int8_t)chip7_sleep_params[184], phy_set_most_tpw_disbg, chip7_sleep_params[188]);
    for (int i = 0; i < 24; i++) {
        PUT("%s%d", i ? "," : "", (int8_t)chip7_sleep_params[96 + i]);
    }
    PUT("],\"backoff\":[");
    for (int i = 0; i < 8; i++) {
        PUT("%s%u", i ? "," : "", chip7_sleep_params[4 + i]);
    }
    PUT("]}");
    PUT(",\"power\":%d,\"port_loop\":%d", (int)dbm4, xTaskGetHandle("aw_port") != NULL);
    PUT(",\"mark\":%d,\"armed_s\":%lu", aefw_sock_voice, (unsigned long)(armed_s > asked_s ? armed_s - asked_s : 0));
    PUT(",\"reset\":%d,\"reset_before\":%u", (int)esp_reset_reason(), aw_store_get_u8(WHY));
    PUT(",\"pings\":{\"in\":%lu,\"answered\":%lu,\"given_up\":%lu}", (unsigned long)ping_in, (unsigned long)pong[0], (unsigned long)pong[1]);
    PUT(",\"frames\":{\"confirmed\":%lu,\"given_up\":%lu}", (unsigned long)done[0], (unsigned long)done[1]);
    PUT(",\"air\":{\"listening\":%d,\"ms\":%lu,\"ours\":%lu,\"ours_us\":%lu,\"other\":%lu,\"other_us\":%lu,\"broken\":%lu,\"slow\":%lu,\"beacons\":%lu,\"noise\":%ld,\"rssi\":%ld}", listening,
        (unsigned long)air.ms, (unsigned long)air.ours, (unsigned long)air.ours_us, (unsigned long)air.other, (unsigned long)air.other_us, (unsigned long)air.broken, (unsigned long)air.slow,
        (unsigned long)air.beacons, air.beacons ? (long)(air.noise / (int32_t)air.beacons) : 0L, air.beacons ? (long)(air.rssi / (int32_t)air.beacons) : 0L);
    PUT("}");
#undef PUT
    return k;
}
