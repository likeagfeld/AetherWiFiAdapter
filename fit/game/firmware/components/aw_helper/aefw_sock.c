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

/* IP precedence 6 is the radio's voice queue. The ESP32 never sends that one in bundles; the usual queue it does, and what waits for
 * its bundle comes too late for a game. For small packets only: the WiFi's own management frames share the queue. Refused: it leaves all the same. */
#define FIRST 0xC0
static int marked_fd = -1, marked;      /* the last socket's mark: set only when it changes, in a game nearly every datagram is a pad's */

int aefw_sock_voice;

int aefw_sock_open(uint16_t port)
{
    struct sockaddr_in a;
    marked_fd = -1;                     /* the same number may come again for a new socket */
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

static int out(int fd, uint32_t ip, uint16_t port, const uint8_t *d, size_t n, int tos)
{
    struct sockaddr_in a;
    if (!aefw_sock_voice) tos = 0;
    if (fd != marked_fd || tos != marked) {
        marked_fd = setsockopt(fd, IPPROTO_IP, IP_TOS, &tos, sizeof tos) == 0 ? fd : -1;
        marked = tos;
    }
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(ip);
    a.sin_port = htons(port);
    return sendto(fd, d, n, MSG_DONTWAIT, (struct sockaddr *)&a, sizeof a) == (int)n ? 0 : -1;
}

int aefw_sock_send_first(int fd, uint32_t ip, uint16_t port, const uint8_t *d, size_t n) { return out(fd, ip, port, d, n, FIRST); }
/* "SBL2", then the kind: 12 our seat's pads, 13 the host's bundle, 25 Per player's */
int aefw_sock_send(int fd, uint32_t ip, uint16_t port, const uint8_t *d, size_t n)
{
    return out(fd, ip, port, d, n, n > 16 && !memcmp(d, "SBL2", 4) && (d[4] == 12 || d[4] == 13 || d[4] == 25) ? FIRST : 0);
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
