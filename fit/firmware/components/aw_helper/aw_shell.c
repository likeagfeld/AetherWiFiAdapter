/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: see aw_shell.h. */
#include "aw_shell.h"
#include <stdio.h>
#include <string.h>

#define SH ((aw_shell_t *)ctx)

/* ---- aw_side's port */
static void rec_give(aw_shell_t *sh, uint8_t why)
{
    if (sh->calls != NULL) {
        sh->port.rec_free(sh->port.ctx, &sh->calls);
        sh->rec_why = why;
    }
}
static int s_helper_make(void *ctx)
{
    rec_give(SH, AW_SHELL_REC_HELPER);              /* first, so that no hole is left between the helper's blocks */
    SH->core = SH->port.helper_make(SH->port.ctx);
    return SH->core != NULL ? 0 : -1;
}
static void s_helper_leave(void *ctx) { SH->port.core_leave(SH->core, SH->now_us); }
static int s_helper_quiet(void *ctx) { return SH->port.core_quiet(SH->core) && !SH->port.tls_active(SH->port.ctx); }
static void s_helper_free(void *ctx)
{
    SH->port.helper_free(SH->port.ctx);
    SH->core = NULL;
}
static void s_tap(void *ctx, int what, const uint8_t *d, unsigned n)
{
    if (SH->calls != NULL) {
        aw_calls_tap(SH->calls, SH->call, SH->m, SH->now_ms, what, d, n);
    }
}
static int s_call_make(void *ctx)
{
    SH->call = SH->port.call_make(SH->port.ctx);
    if (SH->call == NULL) {
        return -1;
    }
    aw_call_init(SH->call, SH->port.call_port);     /* made = initialised, in the same place */
    SH->call->asked = SH->asked;                    /* the matchmaker's 3 seconds count from one call to the next */
    SH->call->asked_ms = SH->asked_ms;
    SH->call->tap = s_tap;
    SH->call->tap_ctx = ctx;
    SH->call_ends = SH->call->ends;
    if (SH->calls == NULL && SH->port.rec_make != NULL) {       /* after the call's own block: the call comes first */
        SH->calls = SH->port.rec_make(SH->port.ctx);
        SH->rec_why = SH->calls != NULL ? AW_SHELL_REC_KEPT : AW_SHELL_REC_NO_MEMORY;
        if (SH->calls != NULL && SH->side.dial) {
            aw_calls_dial(SH->calls, SH->m, SH->dial_at);       /* the dial this call is made for */
        }
    }
    return 0;
}
static void s_call_leave(void *ctx) { aw_call_leave(SH->call, SH->m); }
static int s_call_quiet(void *ctx) { return aw_call_quiet(SH->call); }
static void s_call_free(void *ctx)
{
    SH->asked = SH->call->asked;
    SH->asked_ms = SH->call->asked_ms;
    SH->port.call_free(SH->port.ctx, SH->call);
    SH->call = NULL;
}
#undef SH

void aw_shell_init(aw_shell_t *sh, aw_modem_t *m, const aw_shell_port_t *port, int keep_helper)
{
    aw_side_port_t sp = { sh, s_helper_make, s_helper_leave, s_helper_quiet, s_helper_free,
                          s_call_make, s_call_leave, s_call_quiet, s_call_free };

    memset(sh, 0, sizeof(*sh));
    sh->port = *port;
    sh->m = m;
    sh->seen_calls = m->calls;
    aw_door_init(&sh->door);
    aw_side_init(&sh->side, &sp, keep_helper);
}

void aw_shell_stay(aw_shell_t *sh, uint32_t ms) { aw_side_stay(&sh->side, ms); }

static void door_shut(aw_shell_t *sh)
{
    if (sh->door_up) {
        sh->door_up = 0;
        (void)aw_door_close(&sh->door, sh->m);
        sh->port.console(sh->port.ctx, 0, sh->now_us);
    }
}
static void game_flag(aw_shell_t *sh, int on)
{
    if (sh->game != (uint8_t)on) {
        sh->game = (uint8_t)on;
        sh->games += on ? 1u : 0u;
        sh->port.game(sh->port.ctx, on);
    }
}

int aw_shell_waits(aw_shell_t *sh, int net_up)
{
    aw_modem_t *m = sh->m;

    m->held = (uint8_t)(!net_up && m->calls != sh->seen_calls && !strcmp(m->number, AW_SIDE_DOOR));
    if (m->calls == sh->seen_calls) {
        sh->waited = 0;
        return 0;
    }
    if (sh->waited && !m->dialled) {            /* over before the network came: NO CARRIER or a typed byte has ended it */
        sh->waited = 0;
        sh->taken_back++;
        sh->seen_calls = m->calls;
        return 0;
    }
    if (net_up) {
        return 0;
    }
    sh->waited = 1;
    return 1;
}

void aw_shell_hold(aw_shell_t *sh) { sh->waited = 1; }

const char *aw_shell_no_record(uint8_t why)
{
    return why == AW_SHELL_REC_KEPT ? NULL :
           why == AW_SHELL_REC_NO_MEMORY ? "too little memory was free when the call began; the call went on without it" :
           why == AW_SHELL_REC_HELPER ? "its memory was given back when an Aether disc signed on" : "no classic call since the adapter was switched on";
}

void aw_shell_step(aw_shell_t *sh, uint32_t now_ms, uint64_t now_us)
{
    aw_modem_t *m = sh->m;
    int ev;

    sh->now_us = now_us;
    sh->now_ms = now_ms;
    if (m->calls != sh->seen_calls) {               /* a dial */
        sh->dial_at = now_ms;
        if (sh->calls != NULL) {
            aw_calls_dial(sh->calls, m, now_ms);
        }
    }
    if (sh->calls != NULL) {
        aw_calls_look(sh->calls, m, now_ms);
    }
    if (m->calls != sh->seen_calls) {
        sh->seen_calls = m->calls;
        door_shut(sh);                              /* a dial inside a call to the helper ends that call */
        aw_side_dial(&sh->side, now_ms, m->number);
    } else if (sh->side.dial && !m->dialled && !m->done && m->link != AW_MODEM_UP) {
        /* The console took the dial back (a byte typed) while it still waited for the slot. Once a classic
         * call is made this does not end it: SATURNET's search goes on by itself, the game dials again once,
         * and only the other kind of number ends it (red.h:157-159); aw_call keeps that rule. */
        sh->taken_back++;
        aw_side_hangup(&sh->side, now_ms);
    }
    if (sh->door_up && m->hang) {                   /* the disc hung up on the helper */
        door_shut(sh);
        aw_side_hangup(&sh->side, now_ms);
    }
    ev = aw_side_step(&sh->side, now_ms);
    if (sh->door_up && sh->side.have != AW_SIDE_HELPER) {
        door_shut(sh);                              /* cannot happen: the helper goes only after a hang-up or a dial */
    }
    if (ev == AW_SIDE_EV_REFUSED) {
        aw_modem_net_done(m);
    } else if (ev == AW_SIDE_EV_READY && sh->side.have == AW_SIDE_HELPER) {
        (void)aw_door_open(&sh->door, m, now_us);
        sh->door_up = 1;
        sh->doors++;
        sh->port.console(sh->port.ctx, 1, now_us);
    }
    if (sh->side.have == AW_SIDE_CALL && sh->call != NULL) {
        int st;

        if (sh->end_game && sh->game) {
            aw_call_leave(sh->call, m);
        }
        sh->end_game = 0;
        st = aw_call_step(sh->call, m);

        game_flag(sh, st == AW_CALL_GAME);
        if (sh->call->ends != sh->call_ends) {      /* the call module finished it */
            sh->call_ends = sh->call->ends;
            if (sh->side.want == AW_SIDE_CALL && m->calls == sh->seen_calls && m->calls == sh->call->calls_done) {     /* no new dial stands: the next step takes that one */
                aw_side_hangup(&sh->side, now_ms);  /* not when it was asked to leave: that end is not the console's */
            }
        }
    } else {
        game_flag(sh, 0);
    }
    if (sh->door_up) {
        uint8_t b[64];
        size_t n;

        while ((n = aw_door_recv(&sh->door, m, now_us, b, sizeof(b))) > 0) {
            sh->port.console_bytes(sh->port.ctx, now_us, b, n);
        }
        (void)aw_door_pump(&sh->door, m, now_us);
    }
}

int aw_shell_con_send(aw_shell_t *sh, const uint8_t *d, size_t n, int game)
{
    return sh->door_up ? aw_door_send(&sh->door, d, n, game) : 0;
}

int aw_shell_end_game(aw_shell_t *sh)
{
    sh->end_game = sh->game;
    return sh->game;
}

void aw_shell_marks_reset(aw_shell_t *sh)
{
    aw_modem_t *m = sh->m;

    m->to_console.high = m->to_net.high = 0;        /* a look by another task may put one mark back: a mark, no more */
    m->to_console_dropped = m->to_net_dropped = 0;
    sh->door.refused = sh->door.refused_bytes = 0;
}

int aw_shell_status(const aw_shell_t *sh, const aw_wire_t *w, const aw_frame_t *f, char *out, size_t cap)
{
    const aw_modem_t *m = sh->m;
    int n = snprintf(out, cap,
                     "\"modem\":{\"q_down\":%d,\"q_up\":%d,\"down_high\":%lu,\"up_high\":%lu,\"down_lost\":%lu,\"up_lost\":%lu,"
                     "\"door_refused\":%lu,\"dials\":%lu,\"connects\":%lu,\"no_carriers\":%lu,\"slot\":%d,\"door\":%d,\"game\":%d,"
                     "\"helpers\":%lu,\"calls\":%lu,\"refused\":%lu,\"overrun\":%lu,\"call_overrun\":%lu,\"call_end\":%d,"
                     "\"opens\":%lu,\"empty\":%lu,\"wrong_mark\":%lu,\"frames\":%lu,\"bad\":%lu,\"not_got\":[%lu,%lu]}",
                     AW_MODEM_QUEUE_DOWN, AW_MODEM_QUEUE_UP, (unsigned long)m->to_console.high, (unsigned long)m->to_net.high,
                     (unsigned long)m->to_console_dropped, (unsigned long)m->to_net_dropped, (unsigned long)sh->door.refused,
                     (unsigned long)m->dials, (unsigned long)m->connects, (unsigned long)m->no_carriers, (int)sh->side.have,
                     (int)sh->door_up, (int)sh->game, (unsigned long)sh->side.made[AW_SIDE_HELPER],
                     (unsigned long)sh->side.made[AW_SIDE_CALL], (unsigned long)sh->side.refused, (unsigned long)sh->side.overrun,
                     (unsigned long)sh->side.call_overrun, sh->call != NULL ? (int)sh->call->end : -1,
                     (unsigned long)(w ? w->starts : 0), (unsigned long)(w ? w->empty : 0), (unsigned long)(w ? w->marks : 0),
                     (unsigned long)(f ? f->frames : 0), (unsigned long)(f ? f->bad : 0),
                     (unsigned long)(f ? f->not_got : 0), (unsigned long)(f ? f->asked : 0));

    if (n <= 0 || (size_t)n >= cap) {
        if (cap) {
            out[0] = 0;
        }
        return 0;
    }
    return n;
}

int32_t aw_shell_console_ms(const aw_frame_t *f, uint32_t now_ms)
{
    uint32_t ago = now_ms - f->last_good_ms;

    return f->frames == 0 ? -1 : ago > INT32_MAX ? INT32_MAX : (int32_t)ago;
}
