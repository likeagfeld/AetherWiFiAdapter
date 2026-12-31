/* Pipe mode: while the console is linked in mode 0, one TCP connection to the helper's WiFi door carries the
 * console's bytes both ways, untouched (docs/HELPER-SIDE.md section 3). Runs on core 0. */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "aw_link.h"
#include "aw_net.h"
#include "aw_port.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"

static const char *TAG = "aw_pipe";
static const char *volatile state = "off";

const char *aw_pipe_state(void)
{
    return state;
}

static void hang_up(int *s, const char *why)
{
    if (*s >= 0) {
        close(*s);
        *s = -1;
        ESP_LOGI(TAG, "helper connection closed: %s", why);
    }
    aw_port_set_helper_up(0);
}

/* Connects and exchanges the hello lines. Returns the socket or -1. */
static int dial(void)
{
    char host[64], port[8], line[96];
    struct addrinfo hint = {0}, *ai = NULL;
    struct timeval tv = {3, 0};
    uint8_t mac[6];
    fd_set w;
    int s, one = 1, idle = 2, intvl = 1, cnt = 3, err = 0, n = 0;
    socklen_t el = sizeof(err);

    aw_store_get_str(AW_K_HELPER, host, sizeof(host));
    aw_store_get_str(AW_K_HPORT, port, sizeof(port));
    if (!host[0]) {
        state = "no helper address set";
        return -1;
    }
    hint.ai_family = AF_INET;
    hint.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port[0] ? port : AW_HELPER_PORT_DEFAULT, &hint, &ai) != 0 || !ai) {
        state = "helper name not found";
        return -1;
    }
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) {
        freeaddrinfo(ai);
        return -1;
    }
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
    connect(s, ai->ai_addr, ai->ai_addrlen);
    freeaddrinfo(ai);
    FD_ZERO(&w);
    FD_SET(s, &w);
    tv.tv_sec = 2;
    if (select(s + 1, NULL, &w, NULL, &tv) != 1 || getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &el) != 0 || err) {
        state = "helper not reachable";
        close(s);
        return -1;
    }
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) & ~O_NONBLOCK);
    tv.tv_sec = 3;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));
    setsockopt(s, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
    setsockopt(s, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof(intvl));
    setsockopt(s, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof(cnt));

    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(line, sizeof(line), "AWA 1 %s %02x%02x%02x\n", esp_app_get_description()->version, mac[3], mac[4], mac[5]);
    if (send(s, line, strlen(line), 0) != (ssize_t)strlen(line)) {
        state = "helper not answering";
        close(s);
        return -1;
    }
    while (n < (int)sizeof(line) - 1) { /* the answer line, a byte at a time: what follows it is the console's */
        if (recv(s, line + n, 1, 0) != 1) {
            state = "helper not answering";
            close(s);
            return -1;
        }
        if (line[n] == '\n') {
            break;
        }
        n++;
    }
    line[n] = 0;
    if (strncmp(line, "AWH 1 ", 6) != 0 || n < 3 || strcmp(line + n - 3, " OK") != 0) {
        ESP_LOGW(TAG, "helper refused: %.60s", line);
        state = "helper refused the adapter";
        close(s);
        return -1;
    }
    ESP_LOGI(TAG, "helper connected: %.60s", line);
    state = "connected";
    return s;
}

static void pipe_task(void *arg)
{
    static uint8_t buf[256];
    aw_port_snapshot_t p;
    int64_t next_try = 0;
    uint32_t session = 0;
    int s = -1;

    (void)arg;
    for (;;) {
        size_t n, room;

        vTaskDelay(1);
        if (aw_port_count() == 0) {
            continue;
        }
        aw_port_snapshot(0, &p);
        if (!p.linked || p.mode != AW_MODE_PIPE) {
            hang_up(&s, "the console left");
            state = "off";
            continue;
        }
        if (s >= 0 && p.stats.hellos != session) {
            hang_up(&s, "the console started again"); /* a new hello is a new call */
        }
        if (s < 0) {
            if (esp_timer_get_time() < next_try) {
                continue;
            }
            next_try = esp_timer_get_time() + 2000000;
            if (!aw_wifi_ready()) {
                state = "no network";
                continue;
            }
            session = p.stats.hellos;
            s = dial();
            if (s < 0) {
                continue;
            }
            aw_port_set_helper_up(1);
        }
        while ((n = aw_port_pipe_take(buf, sizeof(buf))) > 0) {
            if (send(s, buf, n, 0) != (ssize_t)n) {
                hang_up(&s, "send failed");
                state = "helper connection lost";
                break;
            }
        }
        room = s >= 0 ? aw_port_pipe_room() : 0;
        if (room) {
            int r = recv(s, buf, room < sizeof(buf) ? room : sizeof(buf), MSG_DONTWAIT);
            if (r > 0) {
                aw_port_pipe_give(buf, (size_t)r);
            } else if (r == 0 || (errno != EWOULDBLOCK && errno != EAGAIN)) {
                hang_up(&s, r == 0 ? "the helper hung up" : "receive failed");
                state = "helper hung up";
            }
        }
    }
}

void aw_pipe_start(void)
{
    xTaskCreatePinnedToCore(pipe_task, "aw_pipe", 4608, NULL, 6, NULL, 0);
}
