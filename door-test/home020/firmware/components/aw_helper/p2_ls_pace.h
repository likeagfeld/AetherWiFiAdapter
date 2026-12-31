/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the step rate our own console may be at already, before two whole seconds have agreed
 * on it: Rudger's RunPace (sbhelper.py h:6415-6442 at d96183dc). A seat's own word on its delay has one (Per player),
 * and Adaptive's host one for the delay it lends. Pure. */
#ifndef P2_LS_PACE_H
#define P2_LS_PACE_H

#include <stdint.h>
#include <string.h>

#define P2_PACE_RUNS    12                  /* EDGE_FAST_RUNS, h:524 */
#define P2_PACE_PAUSE_S 0.25                /* EDGE_PAUSE_S, h:525 */

typedef struct {
    double  runs[P2_PACE_RUNS + 1];         /* the last runs' times, oldest first */
    double  pause_t, seen_fps, seen_until;  /* when the last pause ended; the faster screen last seen, and until when that holds */
    int32_t since;                          /* runs since the last pause */
    uint8_t nruns, has_pause, wrong;        /* wrong: Adaptive: after the last pause no faster screen came */
} p2_pace_t;


static inline void p2_pace_init(p2_pace_t *o)
{
    memset(o, 0, sizeof *o);
    o->seen_until = -1e9;
}

static inline void p2_pace_ran(p2_pace_t *o, double now)
{
    if (!o->nruns || now - o->runs[o->nruns - 1] > P2_PACE_PAUSE_S) {
        o->nruns = 0;
        o->since = 0; o->pause_t = now; o->has_pause = 1;
    }
    if (o->nruns == P2_PACE_RUNS + 1) {
        memmove(o->runs, o->runs + 1, P2_PACE_RUNS * sizeof o->runs[0]);
        o->nruns--;
    }
    o->runs[o->nruns++] = now;
    o->since++;
}

static inline int p2_pace_paused(const p2_pace_t *o, double now)
{
    return o->since <= P2_PACE_RUNS || now - o->runs[o->nruns - 1] > P2_PACE_PAUSE_S;
}

/* The runs a second its delay must do for: a screen just come up may be the fastest there is. cap: 0, none. */
static inline double p2_pace_fast(p2_pace_t *o, double now, double rate, double cap, double (*rate_up)(double))
{
    double top = cap > 0 || cap < 0 ? cap : 60.0, fps, span;
    if (p2_pace_paused(o, now)) return rate > top ? rate : top;
    span = o->runs[o->nruns - 1] - o->runs[0];
    fps = P2_PACE_RUNS / (span > 1e-3 ? span : 1e-3);
    if (fps > 1.4 * rate) {                 /* held: a speed between two screens goes back and forth */
        double up = rate_up(fps);
        o->seen_fps = top < up ? top : up; o->seen_until = now + 1.0;
    }
    if (now < o->seen_until && o->seen_fps > rate) return o->seen_fps;
    return rate;
}

#endif
