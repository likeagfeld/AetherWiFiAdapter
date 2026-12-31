/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the platform layer's port on a PC (tests only, never in the firmware): the real
 * socket code over loopback, the PC's clock and random source, a store in memory, and a plain-HTTP stand-in for the
 * secure request (http://127.0.0.1:<port>/...). What it proves is the layer's logic, not the chip's TLS. */
#ifndef AEFW_HOST_H
#define AEFW_HOST_H
#include "aefw.h"
typedef struct {
    int fd;
    aefw_heap_t heap;                 /* what the "heap" says: set by the test */
    struct { char key[16]; uint8_t d[AEFW_NV_MAX + 8]; int n; } nv[4];
    const uint8_t *stack_base;        /* a painted stack: stack_left counts the bytes never written */
    size_t stack_bytes;
    char last_log[160];
} aefw_host_t;
int aefw_host_open(aefw_host_t *h, uint16_t udp_port, aefw_port_t *port);   /* 0, or below when the socket cannot be had */
void aefw_host_close(aefw_host_t *h);
#endif
