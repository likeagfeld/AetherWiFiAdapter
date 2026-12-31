/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: Per player, a seat's path budget: Rudger's EdgeDelay (sbhelper.py h:5352-5475 at
 * ebb1038cb) in a fixed block. No socket, no clock, no malloc: the caller lends one block (p2_ed_size) and gives
 * the time in whole milliseconds and each sample in microseconds.
 *
 * The helper keeps every sample with its own time (two windows of them: about 29 KB in a full room). This keeps,
 * for each second of a grid, (bin, count) pairs shared by the four legs, and each leg's two largest samples as they
 * came. The window's seconds share one store of `pairs` a second on average; one second takes up to twice that. What that changes, each counted in stats, never silent:
 *   the window's far edge  is a grid second's. The grid is anchored at the first ask; the caller asks at the first
 *                    step at or after each grid second and BEFORE it adds that step's samples. An ask on time
 *                    counts exactly the helper's samples. One that comes L ms late also counts the first L ms of
 *                    the oldest second, which the helper has dropped (stats.late, when that second held any).
 *   the odd sample   (one sample more than 1.5 times the next longest and EDGE_ODD_S over it is left out) is found
 *                    from the samples themselves, as the helper does: no difference.
 *   merging          a second that would hold more than twice `pairs`, or with the store full the second that holds
 *                    the most (the oldest of equals), merges, in its leg with the most pairs, the two nearest bins
 *                    into one at their weighted mean, rounded up (stats.merged). With none merged the budget is the
 *                    helper's own; how often it differs is measured on line shapes (tests/p2/oracle_ed.py). A console
 *                    on this form beside consoles on the helper's cannot desync: the budget only asks its own seat's
 *                    delay of the host.
 *   a count          of one bin in one second stops at 255 (stats.sat). */
#ifndef P2_LS_EDGE_DELAY_H
#define P2_LS_EDGE_DELAY_H

#include <stddef.h>
#include <stdint.h>

enum { P2_ED_MODEM, P2_ED_LEAD, P2_ED_INTERNET, P2_ED_FIFO, P2_ED_LEGS };

#define P2_ED_Q            0.995            /* EDGE_Q, h:484 */
#define P2_ED_FIELD_S      (1 / 59.825)     /* EDGE_FIELD_S, h:485 */
#define P2_ED_ODD_S        0.05             /* EDGE_ODD_S, h:491 */
#define P2_ED_BIN_S        0.001            /* EDGE_BIN_S, h:494 */
#define P2_ED_MIN_SAMPLES  30               /* EDGE_MIN_SAMPLES, h:496 */
#define P2_ED_LOWER_SAMPLES 200             /* EDGE_LOWER_SAMPLES, h:497 */
#define P2_ED_DROP         0xFF             /* EDGE_DROP, h:499 */
#define P2_ED_WINDOW_S     20               /* EDGE_V2's edge_window, h:526: a Per player room's */
#define P2_ED_BIN_MAX      0x3FFF           /* a longer sample (16.4 s) counts as this bin */
#define P2_ED_PAIRS_MIN    8
#define P2_ED_PAIRS_MAX    127

typedef struct {
    uint32_t samples, merged, sat, clamped;     /* taken; merges; counts stopped at 255; samples past P2_ED_BIN_MAX */
    uint32_t asks, late;                        /* budgets asked; of them late with samples in the cut second */
    uint32_t wide;                              /* budgets whose sums did not fit 64 bits: none given (never seen) */
} p2_ed_stats_t;

typedef struct p2_ed p2_ed_t;

/* The block for `pairs` pairs a second (P2_ED_PAIRS_MIN..P2_ED_PAIRS_MAX) over a window of window_s seconds. */
size_t p2_ed_size(unsigned pairs, unsigned window_s);
/* The most pairs a second, of 64 and 32, whose block fits `room` bytes; 0: none does, and then this shape has
 * no Per player here ("not enough memory"), never a form with fewer pairs: measured beside the helper, 16 and 8
 * pairs can ask for LESS delay than it does, 32 and more only for one run more. This is the form a status line
 * shows ("budget form 64"): p2_ed_pairs() gives it back. */
unsigned p2_ed_pairs_for(size_t room, unsigned window_s);
/* mem: p2_ed_size() bytes aligned for a double. reads: the hook's reads a field (1 or 2); width: a pad's bytes. */
p2_ed_t *p2_ed_init(void *mem, unsigned pairs, unsigned window_s, int reads, int width, int bps);     /* bps 0: 14400 */
/* The hook's reads a field, once it is known (EdgeDelay.reads, set at each look: h:7769). */
void p2_ed_reads(p2_ed_t *e, int reads);
/* A sample of a leg (one from before the first ask goes in its own second when it is added after that ask): x_us is the round trip or the wait, as the helper's modem / lead / internet / fifo take it. */
void p2_ed_add(p2_ed_t *e, int leg, uint32_t now_ms, uint32_t x_us);
/* The seat's path budget in seconds (EdgeDelay.budget). delay: the seat's delay now, -1 for none (the helper's
 * None), P2_ED_DROP as the helper's; run_s: a run's length, 0 for a field's. 1: *out is the budget; 0: unknown
 * (fewer than P2_ED_MIN_SAMPLES modem round trips in the window). */
int p2_ed_budget(p2_ed_t *e, uint32_t now_ms, int delay, double run_s, double *out);
int p2_ed_full(const p2_ed_t *e);                   /* a full window's budget was had (EdgeDelay.full) */
int p2_ed_floor(const p2_ed_t *e, double *floor_s); /* 1: a thin window asks no less than *floor_s */
unsigned p2_ed_pairs(const p2_ed_t *e);
const p2_ed_stats_t *p2_ed_stats(const p2_ed_t *e);

#endif
