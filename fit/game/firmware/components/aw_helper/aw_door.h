/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: between the modem (aw_modem.h) and a helper built into the adapter, for a call to the
 * helper's own number. The helper's core hands bytes for the console to its port's con_send and applies no
 * pace; Rudger's rules for the adapter (ael_con.h) do: menu replies at once, game bytes at most 16 per 25 ms,
 * about 512 bytes held. This piece is those rules in the shell: con_send's bytes go into an ael_con_t, and
 * what the rules let through goes on into the modem's queue, never more than the queue has room for.
 * It calls nothing of the lobby or the core. No allocation, the caller's clock (microseconds, as ael_con's). */
#ifndef AW_DOOR_H
#define AW_DOOR_H

#include <stddef.h>
#include <stdint.h>
#include "ael_con.h"
#include "aw_modem.h"

typedef struct {
    ael_con_t con;
    uint32_t conn;              /* one more with every call taken */
    uint8_t up;
    uint32_t refused, refused_bytes; /* con_send blocks that did not fit and were not held (all or none) */
    uint32_t to_console;        /* bytes handed to the modem */
} aw_door_t;

void aw_door_init(aw_door_t *d);
/* The dialled number is the helper's and the helper takes the call: the modem is told the call is up. Returns
 * ael_con_attach's flags (a call that was on is replaced). The caller then tells the core its console called. */
int aw_door_open(aw_door_t *d, aw_modem_t *m, uint64_t now_us);
/* The call is over (the console's wish to hang up, a fresh start, the helper gone). Returns ael_con_detach's
 * flags; 1 more in bit 7 when the console ended it. The caller then tells the core its console is down. */
int aw_door_close(aw_door_t *d, aw_modem_t *m);
/* The core's con_send: n bytes for the console. game: they are a game's bytes (paced). 1 taken, 0 not held. */
int aw_door_send(aw_door_t *d, const uint8_t *data, size_t n, int game);
/* Often: what the pace allows goes to the modem. Returns the bytes moved. */
size_t aw_door_pump(aw_door_t *d, aw_modem_t *m, uint64_t now_us);
/* Bytes the console sent in the call, for the core's console_bytes; the pace's silence clock is fed. */
size_t aw_door_recv(aw_door_t *d, aw_modem_t *m, uint64_t now_us, uint8_t *out, size_t cap);

#endif
