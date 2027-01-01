/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: the modem side on the chip (CONFIG_AW_MODEM): SATURNET's link on the plug beside our
 * own (aw_share.h), the modem, and the network side's task (aw_shell.h). See aw_mchip.c. */
#ifndef AW_MCHIP_H
#define AW_MCHIP_H

#include <stdint.h>
#include "esp_err.h"
#include "esp_http_server.h"
#include "aw_share.h"

/* Before the port's task starts: the plug's link (set 0) and how many cycle-counter ticks make a millisecond. */
void aw_mchip_init(aw_link_t *link, uint32_t ticks_per_ms);
/* The port core only. Return values as aw_share.h. */
int aw_mchip_edge(int th, int tr);
int aw_mchip_idle(uint32_t now_ticks, int th, int tr);
const aw_wire_t *aw_mchip_wire(void);
uint32_t aw_mchip_settle(void);              /* us the port waits between D and U for the bit just taken */
void aw_mchip_answered(uint32_t seen, uint32_t now);    /* the look that saw the edge; U is written */
/* Core 0, once WiFi is started: the network side's task. */
void aw_mchip_start(void);
/* The main task, once a second: a game's lowest heap and every task's unused stack go into the log. */
void aw_mchip_tick(void);
extern aw_modem_t aw_mchip_modem;
int aw_mchip_free(int want);                  /* 1: no helper holds its memory, or it only stays and nobody comes back to it; want: it goes now */
int aw_mchip_busy(void);                      /* 1: a call is up or dialled, or a helper holds its memory */
void aw_mchip_rssi(int dbm);                    /* the signal's strength, once a second: the game's figures */
int32_t aw_mchip_console_ms(uint32_t *frames);  /* since the console's last good frame, -1: none yet; how many there were */
esp_err_t aw_mchip_get(httpd_req_t *req);     /* GET  /api/modem */
esp_err_t aw_mchip_wait(httpd_req_t *req);   /* POST /api/modem/wait?us=0..4: the port's wait, as AT%W */
esp_err_t aw_mchip_end(httpd_req_t *req);    /* POST /api/modem/end: ends the classic game that is up */
esp_err_t aw_mchip_calls(httpd_req_t *req);   /* GET /api/calls: the last two classic calls and the last 16 dials (aw_calls.h) */
esp_err_t aw_mchip_reset(httpd_req_t *req);   /* POST /api/modem/reset: the queues' marks start again */
/* POST /api/modem/stand (CONFIG_AW_MODEM_STAND, measuring images only): a program on the home network in the console's place. */
#define AW_STAND_PORT 7926
esp_err_t aw_mchip_stand(httpd_req_t *req);
/* POST /api/modem/pad (the same images): a press for the console's seat, for scripted games on hardware (aw_mchip.c). */
esp_err_t aw_mchip_pad(httpd_req_t *req);
int aw_mchip_press(uint16_t pad, int runs, int32_t *first, int32_t *at);
/* POST /api/modem/name: the player's name for the built-in helper. 0 taken (stored when no call is up, used from
 * the next dial); -1 not a name; -2 this image has no built-in helper. */
int aw_mchip_name(const char *text, size_t n);

#endif
