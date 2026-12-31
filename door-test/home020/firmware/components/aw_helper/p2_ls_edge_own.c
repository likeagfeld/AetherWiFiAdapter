/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: Per player, a seat's own word on its delay (p2_ls_edge_own.h says what). Each
 * function names the helper's lines it follows (sbhelper.py at ebb1038cb), in the helper's order of operations. */
#include "p2_ls_edge_own.h"

#include <math.h>
#include <string.h>

#define FIELD_S     (1 / 59.825)        /* EDGE_FIELD_S, h:485 */
#define RUN_FPS_MIN 10.0                /* EDGE_RUN_FPS_MIN, h:5340 */
#define DELAY_MIN   2                   /* LS_DELAY_MIN, h:448 */
#define DELAY_MAX   60                  /* EDGE_DELAY_MAX, h:498 */

void p2_eo_init(p2_eo_t *o, double last)                                /* h:6235-6245 */
{
    memset(o, 0, sizeof *o);
    if (last > 0) { o->last = last; o->has_last = 1; }      /* `self.last or ...`: 0.0 is none too */
    p2_pace_init(&o->pace);
    o->up_t = -1e9;
    o->back_s = P2_EO_BACK_HOLD_S0; o->more_s = P2_EO_MORE_HOLD_S0;
    o->more_t = -1e9;
}

void p2_eo_ran(p2_eo_t *o, double now) { p2_pace_ran(&o->pace, now); }

static void waits_clear(p2_eo_t *o) { o->nwaits = 0; o->nlong = 0; o->has_long = 0; }

void p2_eo_waited(p2_eo_t *o, double now, double secs)                  /* h:6254-6269 */
{
    int since_low = 0;
    double sum = 0.0, thr;
    if (secs >= P2_PACE_PAUSE_S || !o->pace.has_pause || now - o->pace.pause_t < 2.0) return;
    if (o->nwaits == P2_EO_WAITS) { memmove(o->wait_t, o->wait_t + 1, (P2_EO_WAITS - 1) * sizeof o->wait_t[0]); o->nwaits--; }
    o->wait_t[o->nwaits++] = now;
    if (secs >= P2_EO_PICTURE_S) {
        if (o->nlong == P2_EO_LONG) {
            memmove(o->long_t, o->long_t + 1, (P2_EO_LONG - 1) * sizeof o->long_t[0]);
            memmove(o->long_s, o->long_s + 1, (P2_EO_LONG - 1) * sizeof o->long_s[0]);
            o->nlong--;
        }
        o->long_t[o->nlong] = now; o->long_s[o->nlong] = secs; o->nlong++;
        o->last_long_t = now; o->has_long = 1;
    } else if (o->has_long && o->last_long_t < now - P2_EO_BACK_S) {
        o->has_long = 0;                /* the helper's deque has dropped it: older than EDGE_BACK_S at this wait */
    }
    if (o->has_low)
        for (int i = 0; i < o->nwaits; i++) since_low += o->wait_t[i] >= o->low_t;
    thr = now - 10.0 > o->more_t ? now - 10.0 : o->more_t;
    for (int i = 0; i < o->nlong; i++)
        if (o->long_t[i] > thr) sum += o->long_s[i];
    if (o->has_low && now - o->low_t < P2_EO_BACK_S && since_low >= P2_EO_BACK_WAITS) {
        o->back_d = o->now_d + 1; o->back_until = now + o->back_s; o->has_back = 1;
        o->back_s = 2 * o->back_s < P2_EO_BACK_HOLD_S1 ? 2 * o->back_s : P2_EO_BACK_HOLD_S1;
        o->has_low = 0;
    } else if (sum >= P2_EO_MORE_WAITED_S && o->more < P2_EO_MORE) {
        if (now - o->more_t < 2 * o->more_s && o->more_t > 0 && !o->more)
            o->more_s = 2 * o->more_s < P2_EO_MORE_HOLD_S1 ? 2 * o->more_s : P2_EO_MORE_HOLD_S1;
        o->more++; o->more_t = now;
    }
}

int p2_eo_filling(const p2_eo_t *o, double now)                         /* h:6271-6273 */
{
    return o->pace.since <= P2_PACE_RUNS || now - o->up_t < 1.0;
}

static double rate_up(double fps)                                       /* ls_rate_up, h:419-421 */
{
    return fps > 30.0 * (1 + P2_EO_RATE_SNAP) ? 60.0 : fps > 20.0 * (1 + P2_EO_RATE_SNAP) ? 30.0 : 20.0;
}

static double run_s_of(double fps)                                      /* edge_run_s, h:5343-5348 */
{
    double f;
    if (!(fps > 0)) return FIELD_S;
    f = fps > RUN_FPS_MIN ? fps : RUN_FPS_MIN;
    if (f > 1.0 / FIELD_S) f = 1.0 / FIELD_S;
    return 1.0 / f;
}

static int fields(double budget, double field_s)                        /* EdgeDelay.fields, h:5478-5480 */
{
    double c = ceil((budget + 0.5 * field_s) / field_s - 1e-9);
    int w = !(c > DELAY_MIN) ? DELAY_MIN : c > DELAY_MAX ? DELAY_MAX : (int)c;
    return w;
}

int p2_eo_delay(p2_eo_t *o, double now, double path, int known, double rate, double cap, int sched)    /* h:6284-6312 */
{
    int has_path = !(path < 0), d, was = o->now_d, had = o->has_now, other;
    double f, latest;
    if (o->has_back && now >= o->back_until) o->has_back = 0;
    latest = o->has_long && o->last_long_t > o->more_t ? o->last_long_t : o->more_t;
    if (o->more && now - latest >= o->more_s) { o->more--; o->more_t = now; }
    if (!known) {
        double p = has_path ? path : 0.0, q = o->has_last ? o->last : P2_EO_START_S + P2_EO_MARGIN_S;
        if (!(p > 0) && !(p < 0)) p = 0.0;          /* `path or 0.0` */
        path = p > q ? p : q; has_path = 1;
    }
    f = p2_pace_fast(&o->pace, now, rate, cap, rate_up);
    other = !o->has_rate || o->rate != f;
    if (other) {        /* another screen: what was found on the last one, and the waits before we saw it */
        o->has_back = 0; o->has_low = 0;
        if (now - o->more_t < 2.0) o->more = 0;
        waits_clear(o);
        o->pace.pause_t = now; o->pace.has_pause = 1;
    }
    d = !has_path ? 0 : fields(path, run_s_of(f)) + o->more;
    if (o->has_back && d < o->back_d) d = o->back_d;
    if (d > P2_EO_CAP) d = P2_EO_CAP;
    o->now_d = d > sched ? d : sched; o->has_now = 1;
    if (had && o->now_d > was) o->up_t = now;
    if (other) { o->rate = f; o->has_rate = 1; }    /* the delay came down with the runs a second */
    else if (had && o->now_d < was) { o->low_t = now; o->has_low = 1; }
    return d;
}
