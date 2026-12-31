/* SPDX-License-Identifier: GPL-3.0-only
 * The Door: the small program beside BlueRetro. It fetches and checks the full firmware, and it is the way back. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "aw_portal.h"
#include "aw_pieces.h"

#ifndef DOOR_URL
#define DOOR_URL "https://raw.githubusercontent.com/likeagfeld/AetherWiFiAdapter/main/update-one.txt"
#endif

/* door_inst.c */
typedef struct {
    int ok;                     /* this adapter is one the Door may stay on */
    char why[90];               /* if not: the reason, for the owner */
    char blueretro[12];         /* the version that is waiting, "" if it is not a known release */
} door_look_t;
extern door_look_t door_seen;
void door_look(void);
const char *door_full(void);    /* version of the full firmware in place; "" if there is no whole one */
int door_kept(void);
int door_busy(void);            /* a fetch is running */
const char *door_text(void);    /* how the last fetch or upload ended */
int door_fetch(void);           /* starts it; 0: started */
const char *door_signed(const char *text, size_t n);    /* the signed file for an upload by hand; NULL: accepted */
uint32_t door_want(void);       /* the size it announced; 0: none */
aw_pieces_t *door_pieces(void);
uint32_t door_have(uint32_t *total);
int door_keep(void);            /* 0: done, the full firmware starts next */
int door_start(void);
int door_back(void);            /* 0: done, BlueRetro starts next */
void door_well(void);           /* this start went well */

/* door_net.c */
void door_store_init(void);
void door_store_wipe(void);
const aw_store_t *door_store(void);
void door_store_get(const char *key, char *out, size_t cap);
bool door_store_admin(uint8_t blob[AW_ADMIN_BLOB]);
void door_net_start(void);
void door_net_join(void);
const char *door_net_state(void);       /* none, joining, home, failed */
const char *door_net_name(void);
bool door_net_local(uint32_t peer);
void door_net_ip(uint32_t peer, char *out, size_t cap);

/* door_web.c */
void door_web_start(void);
