/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the helper's one UDP socket, on BSD sockets: the same code runs on the PC (tests/fw,
 * over loopback) and on the adapter (lwIP). Addresses and ports are in host order. Nothing here waits. */
#if !defined(ESP_PLATFORM) && !defined(ARDUINO)
#define _POSIX_C_SOURCE 200809L
#endif
#include "aefw.h"
#include <string.h>
#if defined(ESP_PLATFORM) || defined(ARDUINO)
#include "lwip/sockets.h"
#define AEFW_CLOSE closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#define AEFW_CLOSE close
#endif

int aefw_sock_open(uint16_t port)
{
    struct sockaddr_in a;
    int one = 1, fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);   /* the LAN announce */
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons(port);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) != 0) { AEFW_CLOSE(fd); return -1; }
    return fd;
}

void aefw_sock_close(int fd) { if (fd >= 0) AEFW_CLOSE(fd); }

int aefw_sock_send(int fd, uint32_t ip, uint16_t port, const uint8_t *d, size_t n)
{
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(ip);
    a.sin_port = htons(port);
    return sendto(fd, d, n, MSG_DONTWAIT, (struct sockaddr *)&a, sizeof a) == (int)n ? 0 : -1;
}

/* Bytes read (a datagram longer than cap is cut to cap: the caller gives one byte more than it takes), 0: none. */
int aefw_sock_recv(int fd, uint8_t *buf, size_t cap, uint32_t *ip, uint16_t *port)
{
    struct sockaddr_in a;
    socklen_t al = sizeof a;
    int n;
    memset(&a, 0, sizeof a);
    n = (int)recvfrom(fd, buf, cap, MSG_DONTWAIT, (struct sockaddr *)&a, &al);
    if (n <= 0) return 0;
    *ip = ntohl(a.sin_addr.s_addr);
    *port = ntohs(a.sin_port);
    return n;
}
