/* SPDX-License-Identifier: GPL-3.0-only
 * MEASURING BUILDS ONLY (build-meas.sh WAY=1): one of seven ways to use the radio, chosen on the page and kept over a restart, and a
 * measure of the way to the router. Without WAY=1 none of this is in an image. */
#ifndef AW_WAY_H
#define AW_WAY_H
#include <stddef.h>
#include <stdint.h>
#include "esp_wifi.h"
enum { AW_WAY_OFF, AW_WAY_20MHZ, AW_WAY_VOICE, AW_WAY_SEND1, AW_WAY_TAKE1, AW_WAY_LOW, AW_WAY_PORTOFF, AW_WAY_BG, AW_WAY_N };    /* one at a time */
int  aw_way(void);
const char *aw_way_name(void);
void aw_way_init_cfg(wifi_init_config_t *cfg);  /* before esp_wifi_init */
int  aw_way_port(void);                         /* once, at the start: 0 = the loop that serves the Saturn is not started (this start only) */
void aw_way_sta(void);                          /* the station's mode is set, it has not started */
void aw_way_left(const uint8_t *f, size_t n, int ok);   /* the driver's word: this frame has left; ok 0: given up, nobody confirmed it */
/* POST /api/way: way=<name> | way=game<minutes>, mark, nomark (no restart: also with the Saturn online) | back=1 | echo=<10..120 s> | air=<5..60 s> | dir=1 | dir=2 (the driver's own counters into the log). NULL: understood and *restart says whether to; else what is wrong */
const char *aw_way_do(const char *way, const char *back, const char *echo, const char *air, const char *dir, int *restart);
size_t aw_way_text(char *out, size_t cap);      /* GET /api/way */
#endif
