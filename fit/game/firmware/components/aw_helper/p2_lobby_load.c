/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the disc our console is told to load. See p2_lobby_load.h. Written from the Helper
 * object of Rudger's helper (sbhelper.py at 369c47ca); the line of each rule is given. */
#include <string.h>

#include "p2_lobby_load.h"

#define CAP_LOADS_DISCS 0x00000100u     /* AEL_CAP_LOADS_DISCS */
#define CAP_ROOMS       0x00000200u     /* AEL_CAP_ROOMS */
#define CAP_MENU_RETURN 0x00002000u     /* AEL_CAP_MENU_RETURN */
#define E_LAUNCH        12              /* AEL_E_LAUNCH */
#define E_NOT_PLAYABLE  14              /* AEL_E_NOT_PLAYABLE */
#define LOBBY_VER       5               /* LOBBY_SATURN_VERSION, h:50 */

void p2_load_init(p2_load_t *l) { memset(l, 0, sizeof(*l)); }

void p2_load_call(p2_load_t *l)
{
    l->c_loading = l->c_returning = l->c_bye = l->c_keep = l->c_stated = 0;
    l->c_caps = l->c_hello_game = l->c_room_first = 0;
    l->c_hello = l->c_was_reset = 0;
}

void p2_load_call_ended(p2_load_t *l)
{
    /* (the helper: of a call that said HELLO. One that did not has no caps and no load to lose.) */
    l->caps = 0;
    l->has = 0;
}

static void set_load(p2_load_t *l, uint32_t game, uint8_t why)
{
    l->has = 1;
    l->game = game;
    l->why = why;
}

static void set_pick(p2_load_t *l, uint32_t game, uint64_t until)   /* Helper._set_pick, h:12546 */
{
    l->pick = game;
    l->pick_runs = game != 0;
    l->pick_until = until;
}

unsigned p2_load_hello(p2_load_t *l, const p2_play_t *f, uint8_t ver, uint32_t caps, uint32_t game)
{
    unsigned acts = P2_LD_LOADED | P2_LD_LAUNCH_OFF;        /* h:12953 */
    int      same_line = l->c_hello || f->kept_line;
    l->c_caps = l->caps = caps;
    l->c_hello_game = l->con_game = game;
    l->c_stated = 0;
    l->c_room_first = 0;
    l->ver = ver;
    if (!game) l->sat_menu = (caps & CAP_LOADS_DISCS) != 0;
    l->c_hello = 1;
    /* Helper._was_reset: a disc a menu launched has its way back in memory; one that says HELLO again without
     * it was RESET. A power switch cuts the line, so on another line only a quick redial counts. */
    if (game && (caps & CAP_MENU_RETURN) && (l->sat_menu || (caps & CAP_LOADS_DISCS))) {
        l->menu_has = 1;
        l->menu_game = game;
        l->menu_loads = P2_RESET_LOADS;
        l->c_was_reset = 0;
    } else {
        if (!(l->menu_game == game && (same_line || f->away_us <= P2_RESET_REDIAL_US))) l->menu_has = 0;
        l->c_was_reset = l->menu_has;
    }
    l->has = l->loading_runs = 0;
    set_pick(l, 0, 0);
    if (caps & CAP_LOADS_DISCS) {
        /* a start waits for another disc than this: load it, unless it said LOADING for it and came back */
        if (f->want && f->want != game && (f->in_start || f->has_partner) && !(l->has_loaded && l->loaded_t == f->want_t))
            set_load(l, f->want, P2_LOAD_PARTNER);
        /* the boot retry: the game is booted again, once */
        if (f->reloading && f->reloading != game && !f->reload_sent) {
            set_load(l, f->reloading, P2_LOAD_PARTNER);
            acts |= P2_LD_RELOAD_SENT;
        }
    }
    /* back to the room from a game's switchboard: to the menu that launched it */
    if (f->returning && game && (caps & CAP_MENU_RETURN) && !l->return_sent && (l->sat_menu || (caps & CAP_LOADS_DISCS)))
        set_load(l, P2_LOBBY_PICK, P2_LOAD_RETURN);
    return acts;
}

/* Helper._load_body, h:12719: the load while its reason stands. */
static int load_stands(p2_load_t *l, const p2_play_t *f)
{
    int again, wanted;
    if (!l->has) return 0;
    if (l->why == P2_LOAD_RETURN) return 1;
    again = f->has_ls && f->reloading == l->game;
    wanted = f->has_partner || l->why == P2_LOAD_PARTNER ? f->want == l->game : l->pick == l->game;
    if (!again && !wanted) l->has = 0;
    return l->has;
}

/* Helper._reset_back: a POLL of a disc that was RESET gets LOAD of the menu, as after a game, unless a start
 * waits for this disc; after P2_RESET_LOADS of them it keeps its own lobby. */
static unsigned reset_back(p2_load_t *l, const p2_play_t *f)
{
    uint32_t pend = f->has_partner && f->want ? f->want : f->ls_start;      /* Helper._pending */
    if (pend && pend == l->con_game) return 0;
    if (!l->menu_loads) {
        l->menu_has = l->has = l->c_was_reset = 0;
        return 0;
    }
    l->menu_loads--;
    if (l->has) return 0;
    set_load(l, P2_LOBBY_PICK, P2_LOAD_RETURN);
    return P2_LD_RETURNING_ON | P2_LD_RESET_NEWS;
}

int p2_load_poll(p2_load_t *l, const p2_play_t *f, int has_start, uint32_t start_game, p2_load_out_t *out, unsigned *acts)
{
    int load;
    memset(out, 0, sizeof(*out));
    *acts = 0;
    if (l->c_was_reset) *acts = reset_back(l, f);
    if (f->returning && !l->c_returning && !(l->has && l->game == P2_LOBBY_PICK)) *acts |= P2_LD_RETURNING_OFF;
    if (has_start && start_game == l->con_game) return P2_POLL_START;
    load = load_stands(l, f);
    if (load) {
        /* a menu that has just booted ignores the room's LOAD until it has read its room, which it does after
         * a STATE: of every three POLLs the first gets STATE (Helper._room_first, h:12737) */
        int first = 0;
        if (!l->c_stated && !l->con_game && (l->caps & CAP_ROOMS) && f->in_start)
            first = ++l->c_room_first % P2_ROOM_FIRST_POLLS == 1;
        if (!first) {
            out->game = l->game;
            out->why = l->why;
            out->named = l->why != P2_LOAD_RETURN;
            return P2_POLL_LOAD;
        }
    }
    l->c_stated = !load;                    /* it reads its room now; no more STATEs once a LOAD stands */
    return P2_POLL_STATE;
}

unsigned p2_load_loading(p2_load_t *l, const p2_play_t *f, uint32_t game, uint8_t status, uint64_t now)
{
    unsigned acts = 0;
    if (l->has && l->game == game) l->has = 0;
    if (game == P2_LOBBY_PICK) {
        l->menu_has = l->c_was_reset = 0;      /* sent back once: if it comes back, it stays */
        l->return_sent = l->c_returning = 1;
        return P2_LD_HOLD_NEWS;
    }
    if (status == P2_LD_FAILED) {
        if (f->want == game) acts |= P2_LD_DROP_WANT;
        if (l->pick == game) set_pick(l, 0, 0);
        return acts;
    }
    if (f->want == game) {
        l->has_loaded = 1;
        l->loaded_t = f->want_t;
    }
    l->c_loading = 1;
    l->loading_runs = 1;
    l->loading_until = now + P2_LOAD_PICK_US;
    acts = P2_LD_LOADING | P2_LD_INFO | (game && f->want == game ? P2_LD_LAUNCH_ON : P2_LD_LAUNCH_OFF);
    if (game) set_pick(l, game, now + P2_LOAD_PICK_US);
    return acts;
}

int p2_load_pick(p2_load_t *l, const p2_play_t *f, uint32_t game, int row, int (*pick_want)(void *, uint32_t), void *ctx,
                 uint64_t now, uint8_t *arg)
{
    *arg = 0;
    if (game == P2_LOBBY_PICK) return E_LAUNCH;     /* the lobby disc: only a helper that loads discs has one */
    if (f->has_partner && l->ver >= LOBBY_VER) {
        int err;
        if (row >= 0 && !(row & P2_GAME_PLAYABLE)) {
            *arg = (uint8_t)row;
            return E_NOT_PLAYABLE;
        }
        err = pick_want(ctx, game);
        if (err) return err;
        if (game == l->con_game) {
            set_pick(l, 0, 0);
            *arg = P2_PICK_THIS_DISC;
            return 0;
        }
    } else if (game == l->con_game) {
        set_pick(l, 0, 0);
        return 0;
    }
    set_pick(l, game, now + P2_PICK_US);
    if (l->caps & CAP_LOADS_DISCS) {
        set_load(l, game, P2_LOAD_OWN);
        *arg = P2_PICK_LOAD_IT;
    }
    return 0;                               /* else PICK_PUT_IN: the player swaps the disc */
}

unsigned p2_load_bye(p2_load_t *l, const p2_play_t *f, int keep_line, int reason)
{
    unsigned acts = P2_LD_BYE;
    l->menu_has = l->c_was_reset = 0;
    /* a BYE nobody calls back from, the menu's plain one: the rooms are left (Helper._hung_up, h:12786) */
    if (keep_line && reason != P2_BYE_KEEP && l->c_hello_game == 0 && (l->c_caps & CAP_LOADS_DISCS) &&
        !(l->c_loading || l->c_returning || f->loading || f->returning))
        acts |= P2_LD_LEAVE_ALL;
    l->c_bye = 1;
    l->c_keep = reason == P2_BYE_KEEP;
    return acts;
}

unsigned p2_load_partner_pick(p2_load_t *l, const p2_play_t *f, uint32_t game, int has_list, int listed)
{
    if (game == l->con_game && f->present && f->switchboard) return 0;      /* this disc, and it is here */
    if (!(l->caps & CAP_LOADS_DISCS)) return 0;     /* our player puts it in */
    if (has_list && !listed) return 0;
    set_load(l, game, P2_LOAD_PARTNER);
    return 0;
}

unsigned p2_load_unstart(p2_load_t *l, uint32_t game)
{
    if (l->has && l->game == game) l->has = 0;
    return P2_LD_LAUNCH_OFF;
}

unsigned p2_load_start_cancelled(p2_load_t *l, const p2_play_t *f, uint32_t game)
{
    if (!(game && game == l->con_game && f->switchboard)) return 0;
    l->return_sent = 0;                     /* Helper._leave_to_room, h:12449 */
    if (!((l->caps & CAP_MENU_RETURN) && (l->sat_menu || (l->caps & CAP_LOADS_DISCS)))) return 0;
    set_load(l, P2_LOBBY_PICK, P2_LOAD_RETURN);
    return P2_LD_RETURNING_ON;
}

unsigned p2_load_tick(p2_load_t *l, uint64_t now)
{
    unsigned acts = 0;
    if (l->pick_runs && now >= l->pick_until) {
        set_pick(l, 0, 0);
        acts |= P2_LD_PICK_ENDED;
    }
    if (l->loading_runs && now >= l->loading_until) {       /* LOADING lapsed: no HELLO from that disc */
        l->loading_runs = 0;
        acts |= P2_LD_LOADED | P2_LD_LAUNCH_OFF | P2_LD_INFO;
    }
    return acts;
}
