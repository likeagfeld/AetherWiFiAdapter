/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the console's call, kept across a launch and a return. What the server of
 * Rudger's helper (sbhelper.py, class Server) does with a call when run with --keep-line 60, as every installed
 * helper is, and so what WELCOME's KEEP_LINE cap promises the console: after LOADING the call waits for the
 * booted disc's HELLO; after BYE_KEEP, or a console reset out of a game that is over, the call ends for the
 * helper and a new one waits on the same line for the menu's HELLO.
 *
 * One difference from the helper, which is the adapter's nature: there is no modem line, so nothing here ever
 * hangs up, and a call ends only by the helper's own rules below or when the adapter loses the console
 * (p2_call_down). Where the helper closes its socket (a plain BYE, a wait that ran out) the call here is "not
 * held": the console's bytes are dropped until it calls again (p2_call_up).
 *
 * Pure: no clock (times are passed in, microseconds), no allocation, no globals. */
#ifndef P2_LOBBY_CALL_H
#define P2_LOBBY_CALL_H

#include <stdint.h>

#include "ael_con.h"

/* --keep-line 60: how long a kept call waits for its HELLO (service/aether_service.py:103,
 * dreampi/install.sh:166; Server.keep_line_s, h:14889). */
#define P2_KEEP_LINE_US   60000000u
/* A console in the menu that sends no frame for this long is not in the switchboard (PRESENT_S, h:291). */
#define P2_PRESENT_US     4000000u
/* A console in a game that is over, silent this long, was reset: a return (LS_QUIET_S h:365, Server.drop_due
 * h:15123). The one number of the console link, AEL_CON_QUIET_US. While a session runs, silence is judged by
 * ael_con_quiet (1.5 s, or 6 s when the console's last packet said it waits) and is the lockstep side's to act
 * on; once it is over, by p2_call_step here. */
#define P2_CALL_QUIET_US  AEL_CON_QUIET_US

/* What a call did, as bits: the caller acts on each. */
#define P2_CALL_NEW       0x01      /* a new call began: p2_lobby_call() (Helper.new_call) */
#define P2_CALL_ENDED     0x02      /* the call ended for the helper (Helper.call_ended): before NEW when both */
#define P2_CALL_REATTACH  0x04      /* the HELLO a kept call waited for came: the session's call no longer loads */
#define P2_CALL_CLOSED    0x08      /* with ENDED: here the helper hangs up (a plain BYE, a wait that ran out) */
#define P2_CALL_DROP      0x10      /* p2_call_admit: no call is held and this frame begins none: drop it */

typedef struct {
    uint8_t  up;                    /* a call is held */
    uint8_t  hello;                 /* it has said HELLO */
    uint8_t  game;                  /* its bytes are a game's, not the menu's frames (the helper's lockstep mode) */
    uint8_t  kept, returning;       /* a keep-line wait runs since kept_t; it is a return's, else LOADING's */
    uint8_t  loading;               /* the session's call says LOADING */
    uint8_t  has_reset;
    uint64_t kept_t, last_rx, last_frame, reset_t;
} p2_call_t;

void p2_call_init(p2_call_t *c);
/* The console called (the adapter's link to it came up). A call still held is ended first. */
unsigned p2_call_up(p2_call_t *c, uint64_t now);
/* The adapter lost the console. */
unsigned p2_call_down(p2_call_t *c, uint64_t now);
/* A frame came whole from the console, before the session sees it. Returns 0 on a held call. With none held (the
 * helper would have hung up and waited for a redial; this line was never dropped) a HELLO begins a call
 * (P2_CALL_NEW, as p2_call_up) and any other frame is to be dropped (P2_CALL_DROP). So the console's bytes are
 * decoded also while no call is held. */
unsigned p2_call_admit(p2_call_t *c, uint64_t now, int is_hello);
/* Bytes came from the console. Returns 1 when they should also be shown to the lockstep side as a leaver's
 * (a return waits for its HELLO: a console counted as gone may be in its game still, h:15188). */
int p2_call_bytes(p2_call_t *c, uint64_t now);
/* A frame was handled by the lobby session. is_hello: its type was HELLO (taken or refused). call_hello: the
 * session's call has said HELLO. loading: the session's call says LOADING. bye: it was a BYE that was taken;
 * keep: a BYE_KEEP. */
unsigned p2_call_frame(p2_call_t *c, uint64_t now, int is_hello, int call_hello, int loading, int bye, int keep);
/* The console's bytes are a game's from now (GO taken), or the menu's again. */
void p2_call_game(p2_call_t *c, int on);
/* A RESET was sent to the console (the silence counts from it; a return's wait starts again, h:15128-15134). */
void p2_call_reset_sent(p2_call_t *c, uint64_t now);
/* What is due. ls_active: the lockstep session runs. */
unsigned p2_call_step(p2_call_t *c, uint64_t now, int ls_active);
/* Whether the console is in the switchboard (Server.step, h:15384). */
int p2_call_present(const p2_call_t *c, uint64_t now);
/* Microseconds until p2_call_step has something to do; UINT64_MAX: nothing waits. */
uint64_t p2_call_due(const p2_call_t *c, uint64_t now, int ls_active);

#endif
