/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter. See aw_door.h. */
#include "aw_door.h"
#include <string.h>

void aw_door_init(aw_door_t *d)
{
    memset(d, 0, sizeof(*d));
    ael_con_init(&d->con);
}

int aw_door_open(aw_door_t *d, aw_modem_t *m, uint64_t now_us)
{
    int r;

    d->conn++;
    r = ael_con_attach(&d->con, d->conn, now_us);
    d->up = 1;
    aw_modem_net_up(m);
    return r;
}

int aw_door_close(aw_door_t *d, aw_modem_t *m)
{
    int r = ael_con_detach(&d->con, d->conn);

    d->up = 0;
    if (aw_modem_net_cut(m)) {
        r |= 0x80;
    }
    return r;
}

int aw_door_send(aw_door_t *d, const uint8_t *data, size_t n, int game)
{
    if (d->up && n && ael_con_put(&d->con, data, n, game) == n) {
        return 1;
    }
    d->refused++;
    d->refused_bytes += (uint32_t)n;
    return 0;
}

size_t aw_door_pump(aw_door_t *d, aw_modem_t *m, uint64_t now_us)
{
    uint8_t b[64];
    size_t moved = 0;

    while (d->up) {
        unsigned room = aw_modem_net_room(m);
        size_t n;

        if (!room) {
            break;
        }
        n = ael_con_take(&d->con, now_us, b, room < sizeof(b) ? room : sizeof(b));
        if (!n) {
            break;
        }
        aw_modem_net_put(m, b, (unsigned)n);        /* fits: n <= room */
        moved += n;
    }
    d->to_console += (uint32_t)moved;
    return moved;
}

size_t aw_door_recv(aw_door_t *d, aw_modem_t *m, uint64_t now_us, uint8_t *out, size_t cap)
{
    size_t n = d->up ? aw_modem_net_get(m, out, (unsigned)cap) : 0;

    if (n) {
        ael_con_heard(&d->con, now_us);
    }
    return n;
}
