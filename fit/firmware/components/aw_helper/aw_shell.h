/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: the network side's turn. It reads what the console's modem (aw_modem.h) was told to
 * dial and gives the adapter's one slot of memory (aw_side.h) to the built-in helper (the helper's own
 * number, through aw_door.h) or to a classic call (aw_call.h), never both. Portable: the helper, the sockets
 * and the memory come through the port below. One task calls aw_shell_step, every few milliseconds; the
 * console side of the modem (aw_wire.h, aw_frame.h) runs elsewhere.
 *
 * The helper leaves as its core says (p2_core.h): p2_core_leave(core, now_us) once, then the port keeps
 * stepping it, and it is freed when p2_core_quiet(core) is 1 and no secure request is open. Those two calls
 * are reached through pointers of exactly their types, so that a test can stand in for the core. */
#ifndef AW_SHELL_H
#define AW_SHELL_H

#include <stddef.h>
#include <stdint.h>
#include "aw_call.h"
#include "aw_calls.h"
#include "aw_door.h"
#include "aw_side.h"
#include "aw_wire.h"

struct p2_core;

typedef struct {
    void *ctx;
    /* the helper */
    struct p2_core *(*helper_make)(void *ctx);                      /* the core, made and stepping; NULL: no memory */
    void (*core_leave)(struct p2_core *c, uint64_t now_us);         /* p2_core_leave */
    int  (*core_quiet)(const struct p2_core *c);                    /* p2_core_quiet */
    int  (*tls_active)(void *ctx);                                  /* aefw_tls_active: a secure request is open */
    void (*helper_free)(void *ctx);
    void (*console)(void *ctx, int up, uint64_t now_us);            /* the console's call to the helper is up / down */
    void (*console_bytes)(void *ctx, uint64_t now_us, const uint8_t *d, size_t n);
    /* a classic call */
    aw_call_t *(*call_make)(void *ctx);                             /* room for one aw_call_t; NULL: none */
    void (*call_free)(void *ctx, aw_call_t *c);
    void (*game)(void *ctx, int running);                           /* aefw_game: a classic game has the cable */
    const aw_call_port_t *call_port;
    /* The calls' record: memory for it, all 0, or NULL: too little is free, the call goes on without one. Given back before the helper is
     * made: the pointer is taken out under the page's lock, then freed. NULL, NULL: no record is kept. */
    aw_calls_t *(*rec_make)(void *ctx);
    void (*rec_free)(void *ctx, aw_calls_t **at);
} aw_shell_port_t;

enum { AW_SHELL_REC_NO_CALL = 0, AW_SHELL_REC_KEPT, AW_SHELL_REC_NO_MEMORY, AW_SHELL_REC_HELPER };    /* what became of the record */

typedef struct {
    aw_shell_port_t port;
    aw_modem_t *m;
    aw_door_t door;
    aw_side_t side;
    aw_call_t *call;
    struct p2_core *core;
    uint64_t now_us;
    uint32_t seen_calls, call_ends, asked_ms;
    uint8_t door_up, game, waited, asked;
    volatile uint8_t end_game;              /* the page asked for it */
    uint32_t now_ms;
    aw_calls_t *calls;                      /* the last two classic calls; NULL: none is kept, rec_why says why */
    uint32_t dial_at;
    uint8_t rec_why;
    uint32_t doors, games, taken_back;      /* counters */
} aw_shell_t;

void aw_shell_init(aw_shell_t *sh, aw_modem_t *m, const aw_shell_port_t *port, int keep_helper);
/* The helper stays this long after the console's hang-up, for the disc's next program (aw_side_stay); 0: not at all. */
void aw_shell_stay(aw_shell_t *sh, uint32_t ms);
/* A dial that comes before the network does (after a start): 1: do not step yet, it stands. Made without the network a helper
 * would have no address for as long as it lives. The modem's own time and a typed byte end it as ever. */
int aw_shell_waits(aw_shell_t *sh, int net_up);
/* The dial has to wait for something else: one that is taken back meanwhile is over, aw_shell_waits ends it. */
void aw_shell_hold(aw_shell_t *sh);
/* The page's words for rec_why; NULL: there is a record. */
const char *aw_shell_no_record(uint8_t why);
void aw_shell_step(aw_shell_t *sh, uint32_t now_ms, uint64_t now_us);
/* The helper core's con_send: bytes for the console (game: paced). 1 taken, 0 not held. */
int aw_shell_con_send(aw_shell_t *sh, const uint8_t *d, size_t n, int game);
/* For the status page: the queues' sizes, the most each held and what each lost since the last reset, the
 * frames and the opens. Writes `"modem":{...}` (no braces around it); returns the length, 0 when it does not fit.
 * w and f may be NULL. */
int aw_shell_status(const aw_shell_t *sh, const aw_wire_t *w, const aw_frame_t *f, char *out, size_t cap);
/* The page's: the classic game that is up ends as if the other player had gone, so the disc is told NO CARRIER. From any task; done at
 * the next step. 0: no classic game is up, nothing is done. */
int aw_shell_end_game(aw_shell_t *sh);
/* The marks start again (before a call that is to be measured). */
void aw_shell_marks_reset(aw_shell_t *sh);

/* Milliseconds since the console's last good frame; -1: none since the start. */
int32_t aw_shell_console_ms(const aw_frame_t *f, uint32_t now_ms);

#endif
