/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: Per player, the host: whose pads do not reach whom, so the host passes them on:
 * Rudger's EdgeVia (sbhelper.py h:6315-6405 at ebb1038cb). A helper p that lacks for P2_EV_CUT_S what the host holds
 * of seat s has a broken link to it. No socket, no clock, no malloc: the caller lends one block (p2_ev_size) and
 * gives the time in seconds, as the helper does.
 *
 * The helper keeps a pair's history for ever in dictionaries. Here each pair (p, s) has its last word in a table of
 * nh x nsrc, and a pair whose pads were ever passed on has an entry in a pool of `pairs`. When the pool is full, the
 * entry that has been over the longest goes (stats.forgotten: a link that breaks again then starts at the first,
 * short time); with every entry in use the pair is not passed on (stats.none). p2_ev_pairs_all(): never either.
 *
 * Difference: the helper keeps each round trip to a helper for the way through us; here the caller is asked for the
 * longest of them (way), which it reads from what the links hold (p2_ls_pp.c). */
#ifndef P2_LS_EDGE_VIA_H
#define P2_LS_EDGE_VIA_H

#include <stddef.h>
#include <stdint.h>
#include "p2_ls_edge.h"

#define P2_EV_CUT_S    0.15         /* EDGE_CUT_S, h:521 */
#define P2_EV_FIRST_S  1            /* EDGE_VIA_S, h:522 */
#define P2_EV_LEAST_S  8
#define P2_EV_MOST_S   120
#define P2_EV_RAISE_S  60.0         /* EDGE_VIA_RAISE_S, h:523 */
#define P2_EV_PADS     64           /* EDGE_VIA_PADS, h:524 */

typedef struct p2_ev p2_ev_t;
typedef struct {
    void *ctx;
    int (*linked)(void *ctx, int p, int s);     /* both helpers name the other as linked (h:7710) */
    int (*takes)(void *ctx, int p);             /* helper p plays pads passed on (X_VIA, h:7719) */
    /* the longest way (s) from us to helper p by the round trips of the last 60 s, the odd one left out: 1 *x is it,
     * 0 none in that time, -1 never one in this game */
    int (*way)(void *ctx, int p, double now, double *x);
} p2_ev_ask_t;
typedef struct { uint32_t begun, forgotten, none; } p2_ev_stats_t;

int    p2_ev_pairs_all(int nh, int nsrc);       /* a pool that holds every pair */
size_t p2_ev_size(int nh, int nsrc, int pairs);
p2_ev_t *p2_ev_init(void *mem, int nh, int nsrc, int pairs);
/* A look is due (h:7856: only after a word came). */
int    p2_ev_due(const p2_ev_t *v, double now);
int    p2_ev_any(const p2_ev_t *v);             /* pads are passed on now */
int    p2_ev_raised(const p2_ev_t *v);          /* some seat's delay was ever raised for a way through us */
/* EdgeVia.look, h:6332; e->words is cleared. fresh[p], stuck[p] (P2_EDGE_SRC_MAX each): a bit per seat: newly without
 * a link for longer than a moment; those a helper that takes no passed-on pads has waited 3 s for. */
void   p2_ev_look(p2_ev_t *v, p2_edge_t *e, double now, const p2_ev_ask_t *ask, uint32_t *fresh, uint32_t *stuck);
/* EdgeVia.passed, h:6372: what goes to helper p, as p2_edge_send_via takes it (the pads are read from e). out holds
 * P2_EDGE_SRC_MAX. alone: they would be a datagram of their own. */
int    p2_ev_passed(p2_ev_t *v, const p2_edge_t *e, int p, double now, int alone, p2_edge_pass_t *out);
/* EdgeVia.extra, h:6394: how much longer (s) seat s's pads take to those they reach through us. */
double p2_ev_extra(p2_ev_t *v, const p2_edge_t *e, int s, double now, const p2_ev_ask_t *ask);
const p2_ev_stats_t *p2_ev_stats(const p2_ev_t *v);

#endif
