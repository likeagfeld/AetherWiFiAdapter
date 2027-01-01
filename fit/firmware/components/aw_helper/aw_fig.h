/* SPDX-License-Identifier: GPL-3.0-only
 * A game's figures: which mode, what delay and what the lines asked for, the runs a second, the turns our helper came late,
 * and two round trips: to the partner's helper (the whole way) and to the home network's router (our WiFi alone).
 * Pure: no allocation, no clock. The last game's, or the one that runs. */
#ifndef AW_FIG_H
#define AW_FIG_H
#include <stddef.h>
#include <stdint.h>

#define AW_FIG_N    61          /* a row for each delay a game may have (P2_EDGE_DELAY_MAX is 60) */
#define AW_FIG_BINS 16
#define AW_FIG_PLAY 60          /* play is from this run on: before it a game loads (P2_LS_WAITS_EARLY) */
#define AW_FIG_ECHO 32          /* bytes of our echo to the router */

typedef struct { uint16_t n[AW_FIG_BINS], most, lost; } aw_fig_ms_t;    /* how many up to each of the steps in aw_fig.c */

typedef struct {
    uint32_t game;              /* counts up; 0: none yet */
    uint32_t t0, t1;            /* ms at the first run of play, at the newest */
    int32_t run0, run;
    uint8_t mode, modes, seats, src, host, on;          /* modes: a bit for each it had */
    int16_t start[2], now[2], most[2];                  /* delay in runs: [0] our seat, [1] the partner's; -1: not known here */
    int16_t ask[2], ask_most[2];                        /* ms, with the margin */
    uint16_t n[2][AW_FIG_N];    /* seconds at each delay */
    uint32_t next;              /* when the next second is counted */
    uint32_t naks;              /* bundles sent to our console again because it had not got them */
    uint32_t late[2];           /* our helper's turns more than 50 and 100 ms after the one before, in play */
    uint32_t late_us;           /* the longest, and the run it fell on */
    int32_t late_run;
    aw_fig_ms_t peer, router;
} aw_fig_t;

typedef struct { int32_t run; uint8_t mode, seats, src, host; int16_t n[2], ask_ms[2]; uint32_t naks; } aw_fig_now_t;

void aw_fig_new(aw_fig_t *f);                                   /* another game begins */
void aw_fig_step(aw_fig_t *f, uint32_t ms, const aw_fig_now_t *x);
void aw_fig_late(aw_fig_t *f, uint32_t us);                     /* so long since the helper's last turn */
void aw_fig_ms(aw_fig_ms_t *m, uint32_t ms);
int  aw_fig_usual(const aw_fig_t *f, int k);                    /* the delay half of the seconds did not pass; -1: none */
int  aw_fig_quant(const aw_fig_ms_t *m, unsigned per_mille);    /* ms that so many did not pass (its step's upper end, at most the longest); -1: none */
uint32_t aw_fig_rate10(const aw_fig_t *f);                      /* runs a second in play, times 10 */
size_t aw_fig_text(const aw_fig_t *f, char *out, size_t cap);   /* JSON object; 0: cap is too small */
size_t aw_fig_line(const aw_fig_t *f, char *out, size_t cap);   /* for the log */

/* Our echo request to the router (ICMP type 8), and whether what came (an IPv4 packet) is the answer to it. */
void aw_fig_echo(uint8_t out[AW_FIG_ECHO], uint16_t seq);
int  aw_fig_echo_is(const uint8_t *ip, size_t n, uint16_t seq);
#endif
