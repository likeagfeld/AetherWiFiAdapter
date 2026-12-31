/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: Per player, the host's per-seat delay decisions: Rudger's EdgeSeats (sbhelper.py
 * h:5491-5620 at ebb1038cb) as Per player uses it (its `v2`, h:6712: a room whose delay mode is Per player). No
 * socket, no clock, no malloc: the caller lends one block (p2_es_size) and gives the time in seconds as the helper
 * does. Once a second each playing seat's delay goes to what its own path's budget asks, at most EDGE_V2's cap: a
 * raise at once, a lowering one field once the ask has sat 2 or more under for the hold; a change of the step rate
 * keeps each delay the time it was; a second that read faster lends a raise and takes it back.
 *
 * The arithmetic is the helper's own, operation for operation, on doubles (tests/p2/oracle_es.py puts the two side
 * by side step by step). Not built: the helper's older branch without v2 (--sync edge outside a room: the median
 * seat's ask + 2, EDGE_LOWER_QUIET), which no room uses. */
#ifndef P2_LS_EDGE_SEATS_H
#define P2_LS_EDGE_SEATS_H

#include <stddef.h>
#include <stdint.h>

#define P2_ES_SEATS_MAX    32               /* a session's sources (P2_EDGE_SRC_MAX) */
#define P2_ES_FIELD_S      (1 / 59.825)     /* EDGE_FIELD_S, h:485 */
#define P2_ES_RATE_STEP    1.25             /* EDGE_RATE_STEP, h:488 */
#define P2_ES_LEND_REST_S0 30.0             /* EDGE_LEND_REST_S, h:489 */
#define P2_ES_LEND_REST_S1 240.0
#define P2_ES_FIRST_S      0.5              /* EDGE_FIRST_S, h:508 */
#define P2_ES_STEP_S       1.0              /* EDGE_V2_STEP_S, h:509 */
#define P2_ES_CAP          20               /* EDGE_V2's edge_cap, h:526 (fields) */
#define P2_ES_HOLD_S       10.0             /* EDGE_V2's edge_hold, h:526 */
#define P2_ES_DELAY_MIN    2                /* LS_DELAY_MIN, h:448 */
#define P2_ES_DELAY_MAX    60               /* EDGE_DELAY_MAX, h:498 */

#define P2_ES_NONE         (-1)             /* a delay: no such seat (the helper's None) */
#define P2_ES_DROP         0xFF             /* a delay: EDGE_DROP, h:499 (the seat plays an idle pad) */
#define P2_ES_UNKNOWN      (-1.0)           /* a budget: not known (the helper's None); any value under 0 */

typedef struct p2_es p2_es_t;

/* The block for `seats` seats (1..P2_ES_SEATS_MAX); 0: no such count. */
size_t p2_es_size(int seats);
/* mem: p2_es_size() bytes aligned for a double. now: the helper's clock, seconds. */
p2_es_t *p2_es_init(void *mem, int seats, double now);
/* EdgeDelay.fields, h:5478: the delay a budget asks for at a run of field_s seconds. */
int p2_es_fields(double budget, double field_s);
/* ls_hold_runs, h:434: the runs that keep secs at a new step rate; ask < 0: none. */
int p2_es_hold_runs(double secs, double rate, double rate0, int ask, int cap);
/* EdgeSeats.capped, h:5507: each seat's ask in out[], P2_ES_NONE where unknown or not playing. run_s 0: a field. */
void p2_es_capped(const p2_es_t *e, const double *budgets, const int16_t *delays, double run_s, int16_t *out);
/* EdgeSeats.evaluate, h:5571: the changes, in seat order: seat_out[i] goes to delay_out[i]; returns how many
 * (each array holds `seats`). budgets, delays: one a seat. run_s 0: a field; up_s 0: no faster second. The caller
 * applies each change before the next call, as the helper's does. */
int p2_es_evaluate(p2_es_t *e, double now, const double *budgets, const int16_t *delays, double run_s, int loading,
                   double up_s, uint8_t *seat_out, uint8_t *delay_out);

#endif
