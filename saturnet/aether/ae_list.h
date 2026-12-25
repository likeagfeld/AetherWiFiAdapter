/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: when eaudunord's list is asked for, and what is done with what comes back. No network
 * and no flash calls of its own: the firmware gives it the bytes and the flash functions (ae_store.h).
 * netlink.py's rule (read_config, :281-287) is kept: a downloaded file replaces the stored one only when its
 * version is higher, or when nothing is stored. */
#ifndef AE_LIST_H
#define AE_LIST_H
#include <stddef.h>
#include <stdint.h>
#include "ae_store.h"
#ifdef __cplusplus
extern "C" {
#endif

#define AE_LIST_URL "https://raw.githubusercontent.com/eaudunord/Netlink/main/tunnel/netlink_config.ini" /* netlink.py:255 */
#define AE_LIST_FIRST_S 2u           /* after the network is up: the first look, before a disc has started */
#define AE_LIST_EVERY_S (4u * 3600u) /* then, after an answer that could be read */
#define AE_LIST_RETRY_S 600u         /* after one that could not */

enum { AE_LIST_NEVER = 0, AE_LIST_SAME, AE_LIST_NEW, AE_LIST_BAD, AE_LIST_NO_ANSWER, AE_LIST_NOT_SAVED };

typedef struct {
    uint32_t next_s;      /* uptime when the next look is due; 0 = not set yet */
    uint32_t looked_s;    /* uptime of the last look that got a readable file (0: none since start) */
    uint64_t version;     /* of the stored copy; 0 = none */
    uint32_t stored_when; /* clock time when the stored copy was saved (0: the clock was not set) */
    uint8_t last;         /* AE_LIST_* of the last look */
    char note[64];        /* why the last look changed nothing, in words */
} ae_list_t;

/* At start: what the store has. info may be NULL (nothing stored). */
void ae_list_init(ae_list_t *l, const ae_st_info_t *stored);
/* Is it time? Never during a call, never without the network. Sets the first look AE_LIST_FIRST_S after the
 * network was first seen. */
int ae_list_due(ae_list_t *l, uint32_t up_s, int network, int in_call);
/* The download gave these bytes. Checks them (ae_dial_check_file), and saves them when they are newer than what is
 * stored. Returns AE_LIST_SAME, _NEW, _BAD or _NOT_SAVED; only _NEW means the dial list must be built again.
 * scratch: AE_DIAL_SCRATCH(n) bytes. when: the clock (0 if not set). */
int ae_list_take(ae_list_t *l, const ae_flash_t *f, const char *text, size_t n, uint32_t when, uint32_t up_s, char *scratch, size_t cap);
/* The download failed (no answer, certificate, too long ...). */
void ae_list_failed(ae_list_t *l, uint32_t up_s, const char *why);
const char *ae_list_text(int last);

#ifdef __cplusplus
}
#endif
#endif
