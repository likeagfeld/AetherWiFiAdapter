/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the console's pairing choices. See p2_lobby_pair.h. */
#include <string.h>

#include "p2_lobby_pair.h"

int p2_pair_peer_ended(p2_pair_t *pr, const uint8_t hid[P2_HID])
{
    int changed = 0;
    if (pr->has_ask && !memcmp(pr->ask, hid, P2_HID)) {
        changed = 1;
        pr->has_ask = 0;
        memset(pr->ask, 0, P2_HID);
        pr->want = 0;
        pr->want_launch = 0;
    }
    if (pr->has_ready && !memcmp(pr->ready, hid, P2_HID)) {
        changed = 1;
        pr->has_ready = 0;
        memset(pr->ready, 0, P2_HID);
        pr->epoch++;
    }
    return changed;
}
