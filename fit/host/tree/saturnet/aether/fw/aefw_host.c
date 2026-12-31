/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the platform layer's port on a PC. See aefw_host.h. */
#define _POSIX_C_SOURCE 200809L
#include "aefw_host.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static int h_send(void *c, uint32_t ip, uint16_t port, const uint8_t *d, size_t n) { return aefw_sock_send(((aefw_host_t *)c)->fd, ip, port, d, n); }
static int h_recv(void *c, uint8_t *b, size_t cap, uint32_t *ip, uint16_t *port) { return aefw_sock_recv(((aefw_host_t *)c)->fd, b, cap, ip, port); }
static uint64_t h_now(void *c)
{
    struct timespec t;
    (void)c;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}
static void h_random(void *c, uint8_t *out, size_t n)
{
    FILE *f = fopen("/dev/urandom", "rb");
    (void)c;
    if (!f || fread(out, 1, n, f) != n) abort();
    fclose(f);
}

/* GET or POST over plain TCP to 127.0.0.1 only, HTTP/1.0, the body read to the end of the connection. */
static int h_https(void *c, const aefw_req_t *q, aefw_resp_t *a)
{
    char head[512], line[1024];
    const char *p = q->url, *path;
    struct sockaddr_in sa;
    struct timeval tv;
    size_t have = 0;
    char *body;
    int fd, n, port, hl;
    (void)c;
    if (strncmp(p, "http://127.0.0.1:", 17)) return AEFW_E_ARG;
    port = atoi(p + 17);
    path = strchr(p + 17, '/');
    if (port <= 0 || port > 65535 || !path) return AEFW_E_ARG;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return AEFW_E_IO;
    tv.tv_sec = (time_t)((q->timeout_ms ? q->timeout_ms : 10000u) / 1000u); tv.tv_usec = 0;
    if (!tv.tv_sec) tv.tv_sec = 1;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET; sa.sin_addr.s_addr = htonl(0x7F000001u); sa.sin_port = htons((uint16_t)port);
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) != 0) { close(fd); return AEFW_E_IO; }
    hl = snprintf(head, sizeof head, "%s %s HTTP/1.0\r\nHost: 127.0.0.1\r\nUser-Agent: %s\r\nContent-Length: %lu\r\n\r\n",
                  q->method, path, q->agent ? q->agent : "aether-adapter", (unsigned long)(q->body ? q->body_len : 0));
    if (hl <= 0 || (size_t)hl >= sizeof head || send(fd, head, (size_t)hl, 0) != hl ||
        (q->body && q->body_len && send(fd, q->body, q->body_len, 0) != (int)q->body_len)) { close(fd); return AEFW_E_IO; }
    /* the header: read byte by byte up to the empty line (what follows is the body's) */
    while (have + 1 < sizeof line && recv(fd, line + have, 1, 0) == 1) {
        have++;
        if (have >= 4 && !memcmp(line + have - 4, "\r\n\r\n", 4)) break;
    }
    line[have] = 0;
    body = strstr(line, "\r\n\r\n");
    if (!body || strncmp(line, "HTTP/1.", 7) || have < 12) { close(fd); return AEFW_E_IO; }
    a->status = atoi(line + 9);
    a->len = 0; a->truncated = 0;
    for (;;) {
        uint8_t over;
        if (a->len < a->cap) n = (int)recv(fd, a->buf + a->len, a->cap - a->len, 0);
        else { n = (int)recv(fd, &over, 1, 0); if (n > 0) { a->truncated = 1; break; } }
        if (n <= 0) break;
        a->len += (size_t)n;
    }
    close(fd);
    return AEFW_OK;
}

static int h_nv_get(void *c, const char *key, void *out, size_t cap)
{
    aefw_host_t *h = (aefw_host_t *)c;
    for (int i = 0; i < 4; i++)
        if (h->nv[i].n && !strcmp(h->nv[i].key, key)) {
            if ((size_t)h->nv[i].n > cap) return -1;
            memcpy(out, h->nv[i].d, (size_t)h->nv[i].n);
            return h->nv[i].n;
        }
    return -1;
}
static int h_nv_set(void *c, const char *key, const void *d, size_t n)
{
    aefw_host_t *h = (aefw_host_t *)c;
    int at = -1;
    if (n > sizeof h->nv[0].d || strlen(key) >= sizeof h->nv[0].key) return -1;
    for (int i = 0; i < 4; i++) if (h->nv[i].n && !strcmp(h->nv[i].key, key)) at = i;
    for (int i = 0; at < 0 && i < 4; i++) if (!h->nv[i].n) at = i;
    if (at < 0) return -1;
    strcpy(h->nv[at].key, key); memcpy(h->nv[at].d, d, n); h->nv[at].n = (int)n;
    return 0;
}
static void h_heap(void *c, aefw_heap_t *o) { *o = ((aefw_host_t *)c)->heap; }
static uint32_t h_stack(void *c)
{
    aefw_host_t *h = (aefw_host_t *)c;
    size_t i = 0;
    if (!h->stack_base) return 0;
    while (i < h->stack_bytes && h->stack_base[i] == 0xA5) i++;   /* the stack grows down: the low end stays painted */
    return (uint32_t)i;
}
static void h_log(void *c, const char *l) { aefw_host_t *h = (aefw_host_t *)c; snprintf(h->last_log, sizeof h->last_log, "%s", l); }

int aefw_host_open(aefw_host_t *h, uint16_t udp_port, aefw_port_t *port)
{
    memset(h, 0, sizeof *h);
    h->fd = aefw_sock_open(udp_port);
    if (h->fd < 0) return -1;
    memset(port, 0, sizeof *port);
    port->ctx = h; port->udp_send = h_send; port->udp_recv = h_recv; port->now_us = h_now; port->random = h_random;
    port->https = h_https; port->nv_get = h_nv_get; port->nv_set = h_nv_set; port->heap = h_heap; port->stack_left = h_stack;
    port->log = h_log;
    return 0;
}
void aefw_host_close(aefw_host_t *h) { aefw_sock_close(h->fd); h->fd = -1; }
