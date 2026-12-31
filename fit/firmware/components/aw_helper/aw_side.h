/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, 2026.
 *
 * Who holds the memory: the built-in helper (an Aether disc's lobby) or a classic NetLink game's call
 * (aw_call.h). Never both. The number the disc dials decides (the helper's door number, or any other).
 *
 * One slot, one function that changes it (settle, in aw_side.c), and that function frees before it makes:
 *   - a side is made only while the slot is empty;
 *   - the helper is freed only after it was asked to leave AND says nothing of it runs or is awaited any more
 *     (a secure request, a big-number job, its goodbye): until then a classic dial waits, and after
 *     AW_SIDE_LEAVE_MS it is refused (the modem then says NO CARRIER); the helper is still freed when quiet;
 *   - a helper that was asked to leave is never used again: it is freed and, when wanted, made new.
 * This is the ONLY place either side may be made or freed, and every call here comes from one task.
 * "The helper" is whatever helper_make takes: the lobby core and the blocks lent to it, the door (aw_door.h),
 * its UDP socket and its task. The platform layer both sides ask the matchmaker through is not part of it.
 *   - a call is freed only after it was asked to leave and is quiet (a waiting call tells the matchmaker that
 *     it left, aw_call_leave), or AW_SIDE_CALL_LEAVE_MS after the asking; a call that was asked to leave is
 *     never used again. Until then nothing is made and a door dial waits.
 * No allocation here. */
#ifndef AW_SIDE_H
#define AW_SIDE_H

#include <stdint.h>

#define AW_SIDE_DOOR "7926"          /* an Aether disc's dial (ae_dial.h: AE_HELPER_CODE) */
#define AW_SIDE_LEAVE_MS 12000u      /* a classic dial waits this long for the helper to be quiet; the helper's
                                        longest request is 10,000 ms (aefw.h: timeout_ms) */
#define AW_SIDE_CALL_LEAVE_MS 15000u /* a call that does not get quiet (its last question has no answer) is freed
                                        after this long: 3 s to the question, 10 s for it, and a margin */
#define AW_SIDE_AGAIN_MS 1000u       /* after a make that failed with no dial behind it: the next try */

enum { AW_SIDE_NONE = 0, AW_SIDE_HELPER = 1, AW_SIDE_CALL = 2 };
enum { AW_SIDE_EV_NONE = 0,
       AW_SIDE_EV_READY = 1,         /* the side the dial asked for is there: go on with the dial */
       AW_SIDE_EV_REFUSED = 2 };     /* it could not be had: end the dial (aw_modem_net_done) */

typedef struct {
    void *ctx;
    int  (*helper_make)(void *ctx);  /* 0: made. Anything else: nothing was taken */
    void (*helper_leave)(void *ctx); /* once per helper: leave the room, start nothing new */
    int  (*helper_quiet)(void *ctx); /* 1: freeing it now is safe */
    void (*helper_free)(void *ctx);
    int  (*call_make)(void *ctx);    /* 0: made */
    void (*call_leave)(void *ctx);   /* once per call, before it is freed: aw_call_leave */
    int  (*call_quiet)(void *ctx);   /* 1: aw_call_quiet; the shell keeps stepping the call until then */
    void (*call_free)(void *ctx);    /* closes its socket */
} aw_side_port_t;

typedef struct {
    aw_side_port_t port;
    uint8_t have, want;              /* AW_SIDE_* */
    uint8_t asked;                   /* the helper was asked to leave */
    uint8_t dial;                    /* a dial waits for AW_SIDE_EV_READY or _REFUSED */
    uint8_t keep;                    /* 1: with no call up the helper is wanted (it stays in the lobby) */
    uint8_t failed;                  /* the last make failed */
    uint32_t dial_ms, again_ms;
    uint32_t stay_ms, stay_from;     /* aw_side_stay */
    uint8_t staying;                 /* the console hung up on the helper, and it stays until stay_from + stay_ms */
    uint8_t call_asked;              /* the call was asked to leave */
    uint32_t call_asked_ms;
    uint32_t made[3], freed[3], refused, overrun, call_overrun;   /* counters, by AW_SIDE_* */
} aw_side_t;

void aw_side_init(aw_side_t *s, const aw_side_port_t *port, int keep_helper);
/* After the console's hang-up the helper stays this long, in its room, before it leaves (0, the default: it leaves at
 * once). A program that a disc loads starts with a new call: the game after the lobby, the lobby after the game. Rudger's
 * helper outlives every call; without this the room and its waiting start were gone with each. A classic dial
 * still gets the memory at once. */
void aw_side_rest(aw_side_t *s);    /* a helper that only stays for the next dial goes now */
void aw_side_stay(aw_side_t *s, uint32_t ms);
/* AW_SIDE_HELPER for the door's number, AW_SIDE_CALL for every other (aw_call.h's own rules sort those). */
int aw_side_route(const char *number);
/* The disc dialled (aw_modem_t.calls went up). The answer comes from aw_side_step. */
void aw_side_dial(aw_side_t *s, uint32_t now_ms, const char *number);
/* The dial or call is over, whoever ended it. */
void aw_side_hangup(aw_side_t *s, uint32_t now_ms);
/* Every turn of the task. Returns AW_SIDE_EV_*. */
int aw_side_step(aw_side_t *s, uint32_t now_ms);

#endif
