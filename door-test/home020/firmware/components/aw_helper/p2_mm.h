/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the lobby's matchmaker client, as Rudger's helper has it (sbhelper.py at d1e8b425a:
 * _lobby_tick's second half h:3776-3847, _mm_issue h:3593, _on_mm h:3639, _start_look h:3487, _end_look h:3710,
 * HttpMatchmaker h:997). It decides which request is made next and reads each answer; it makes none itself.
 *
 * One request at a time. p2_mm_tick may leave one in the object: p2_mm_take hands it to the caller, whose worker
 * makes it (the secure request on the chip, plain HTTP in the simulator, a STUN exchange on the link socket for
 * P2_MM_STUN) and gives the answer to p2_mm_done. Pure C99, no allocation, no clock. Times are microseconds. */
#ifndef P2_MM_H
#define P2_MM_H
#include <stddef.h>
#include <stdint.h>
#include "p2_links.h"                /* p2_addr_t, P2_MAX_PEERS */

enum { P2_MM_NONE = 0, P2_MM_WAIT, P2_MM_STATUS, P2_MM_MATCH, P2_MM_TIMEOUT, P2_MM_STUN };
enum { P2_MM_PH_NONE = 0, P2_MM_PH_LOOK, P2_MM_PH_LISTEN };          /* Links.phase */
enum { P2_MM_LOOK_NONE = 0, P2_MM_LOOK_JOIN, P2_MM_LOOK_HEAL, P2_MM_LOOK_REFRESH };

#define P2_MM_GAP_US        1000000u     /* MM_GAP_S */
#define P2_MM_POLL_US       3000000u     /* POLL_S */
#define P2_MM_RETRY_US      10000000u    /* after a failed request, a refused wait */
#define P2_MM_LOOK_RETRY_US 4500000u     /* LOOK_RETRY_S */
#define P2_MM_LOOK_TRIES    3            /* LOOK_TRIES */
#define P2_MM_ALONE_TRIES   3            /* ALONE_TRIES */
#define P2_MM_MERGE_STEPS   3            /* MERGE_STEPS */
#define P2_MM_QUERY_MAX     112          /* the longest query p2_mm_query writes, with its NUL */

typedef p2_addr_t p2_mm_addr_t;

/* HttpMatchmaker.KEY and .UA (h:1000): the matchmaker answers an unknown client with 406 */
#define P2_MM_KEY "mySuperSecretSaturnKey1234"
#define P2_MM_UA  "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/137.0.0.0 Safari/537.36"

typedef struct {
    uint8_t op;                          /* P2_MM_ */
    p2_mm_addr_t a;                      /* wait, match: our public address; status, timeout: its ip */
} p2_mm_req_t;

typedef struct {
    uint8_t ok;                          /* the request was answered (0: it failed; for STUN: no answer) */
    uint8_t yes;                         /* wait: "waiting for a match" */
    uint8_t has_addr;                    /* status: matched; match: found opponent; stun: our address */
    p2_mm_addr_t addr;
} p2_mm_res_t;

/* What the others know, at the time of the call. */
typedef struct {
    uint8_t in_lobby, present, full, door, house_ok, house_blocked, stun_host;
    uint8_t linked;                      /* peers that are linked now */
    uint8_t has_ext;
    p2_mm_addr_t ext;                    /* our public address, as STUN saw it */
} p2_mm_in_t;

typedef struct {
    void *ctx;
    /* the matchmaker named a helper (Links._lobby_cand, h:3726): 1 when it is new to us and is now called */
    int  (*cand)(void *ctx, const p2_mm_addr_t *addr);
    void (*ext)(void *ctx, const p2_mm_addr_t *addr);      /* STUN's answer: our public address (then INFO to all) */
    uint32_t (*rand32)(void *ctx);
} p2_mm_cb_t;

typedef struct {
    p2_mm_cb_t cb;
    char     room[4];                    /* "-1", or two digits */
    uint8_t  phase, look_kind, look_tries, look_nobody, look_out, look_own;
    uint8_t  has_look_cand, entry, entry_lost, has_entry_ip;
    uint8_t  need_heal;                  /* 0, 1 HEAL_S, 2 ALONE_S */
    uint8_t  merge_step, alone_n, busy, error;
    uint8_t  has_heal_at, has_merge_at, has_next_status, has_next_rewait, has_stun_next, has_retry_at, has_issued;
    uint8_t  n_plan, plan[4];
    uint8_t  entry_ip[4];
    p2_mm_addr_t look_cand;
    uint64_t look_next, heal_at, merge_at, next_status, next_rewait, stun_next, retry_at, issued;
    uint8_t  has_req;
    p2_mm_req_t req;
    uint32_t n_issued;                   /* the helper's stats["mm"] */
} p2_mm_t;

void p2_mm_init(p2_mm_t *m, const p2_mm_cb_t *cb, const char *room);
void p2_mm_join(p2_mm_t *m, uint64_t now);                  /* Links.join_lobby, h:3479 */
void p2_mm_leave(p2_mm_t *m);                               /* Links.leave_lobby, h:3498 */
/* After the lobby's own round and the door's (h:3747-3775). */
void p2_mm_tick(p2_mm_t *m, uint64_t now, const p2_mm_in_t *in);
int  p2_mm_take(p2_mm_t *m, p2_mm_req_t *out);              /* 1: a request to make, handed out once */
void p2_mm_done(p2_mm_t *m, uint64_t now, const p2_mm_in_t *in, int op, const p2_mm_res_t *r);
/* From the peers' side: a first contact through a candidate linked (h:2690); a peer introduced the helper at addr
 * (h:2814); a candidate did not answer (h:3257); we became the door or stopped being it (h:3585). */
void p2_mm_linked(p2_mm_t *m, uint64_t now);
void p2_mm_introduced(p2_mm_t *m, uint64_t now, const p2_mm_addr_t *addr);
void p2_mm_cand_dead(p2_mm_t *m, const p2_mm_addr_t *addr);
void p2_mm_door(p2_mm_t *m, int door, int in_lobby);
/* FIND from the console (Links.relook, h:3517): look again unless a look or a plan runs. */
void p2_mm_relook(p2_mm_t *m, uint64_t now, const p2_mm_in_t *in);
/* The links ask for our public address now (P2_LK_STUN, h:3394): 1 when the STUN request is left to take. The
 * links ask only while nothing is under way (p2_links_set_stun's busy = m->busy). */
int  p2_mm_ask_stun(p2_mm_t *m, uint64_t now);
/* Stopping while we wait (h:2149): 1 and the timeout request for our entry; 0 when we have none. */
int  p2_mm_shutdown(p2_mm_t *m, p2_mm_req_t *out);

/* The request as the query of match_service.php (HttpMatchmaker._get: action, gameID, client_ip, port, key), with
 * its NUL. Returns its length, 0 for P2_MM_STUN or when cap is short. */
size_t p2_mm_query(const p2_mm_t *m, const p2_mm_req_t *q, char *out, size_t cap);
/* The answer's body (JSON after an empty line or not). r->ok is set to 1; has_addr and yes as the helper reads
 * them (_opp, _mm_opp: a port outside 1..65535 is no opponent). Returns 0 when the body is not such an answer. */
int  p2_mm_parse(int op, const char *body, size_t n, p2_mm_res_t *r);
#endif
