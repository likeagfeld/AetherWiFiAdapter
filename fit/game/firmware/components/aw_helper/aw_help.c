/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: see aw_help.h. */
#include "aw_help.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

static void say(aw_help_t *h, const char *line)
{
    if (h->port.log) {
        h->port.log(h->port.ctx, line);
    }
}

/* The platform layer: given at init, or asked for until it is there (on the adapter it is made later). */
static aefw_t *layer(aw_help_t *h)
{
    if (!h->fw && h->port.layer) {
        h->fw = h->port.layer(h->port.ctx);
    }
    return h->fw;
}

/* ---- what the core asks of its surroundings */
static int is_pads(int kind) { return kind == P2_D_LS_IN || kind == P2_D_LS_BUNDLE || kind == P2_D_LS_EDGE; }

/* The counter of our datagram (p2_dgram.h: mark, type, sender's id[8], counter). */
static uint32_t pads_counter(const uint8_t *d) { return (uint32_t)d[13] << 24 | (uint32_t)d[14] << 16 | (uint32_t)d[15] << 8 | d[16]; }

/* How long the driver's word stayed away: from the first that waits, or its word before, to this one. */
static void word_waited(aw_help_t *h, uint32_t ms)
{
    uint32_t d = ms - h->word_ms;

    h->word_over[0] += d >= 40u;
    h->word_over[1] += d >= 90u;
    if (d > h->word_most) {
        h->word_most = d;
    }
    h->word_ms = ms;
}

/* The driver keeps their order, so the word of one says that those before it are gone too: a word that never came
 * leaves the count wrong only until the next. The one being handed over right now is not in pads_out yet. */
void aw_help_left(aw_help_t *h, const uint8_t *f, size_t n)
{
    h->pads_all++;
    for (size_t i = 0; i + 17 <= n && i <= 96; i += 2) {        /* what stands before it is the driver's: 42 to 70 bytes */
        if (f[i] == 'S' && f[i + 1] == 'B' && f[i + 2] == 'L' && f[i + 3] == '2') {
            uint32_t c = pads_counter(f + i), out = h->pads_out, k = h->pads_left;

            if (!is_pads(f[i + 4])) {
                return;
            }
            if ((int32_t)(out - k) >= (int32_t)AW_PADS_RING) {
                k = out - AW_PADS_RING + 1;
            }
            for (; (int32_t)(out - k) >= 0; k++) {
                if (h->pads_ctr[k % AW_PADS_RING] == c) {
                    word_waited(h, (uint32_t)aefw_now_ms(h->fw));
                    h->pads_none += k - h->pads_left;
                    h->pads_left = k + 1;
                    return;
                }
            }
            h->pads_odd++;
            return;
        }
    }
}

/* How many pads' datagrams wait in the driver. A driver that never says "sent" is asked nothing: 0, as before. When
 * its word stays away for PADS_WAIT_MS, one more round goes out beside those that wait; they stay counted, so that
 * a silent radio's queue does not grow for good. After PADS_DUMB rounds in a row it counts as one that never says. */
void aw_help_rssi(aw_help_t *h, int dbm)
{
    if (h->game && dbm < 0 && dbm > -128) {
        if (!h->rssi_n || dbm < h->rssi_low) {
            h->rssi_low = (int8_t)dbm;
        }
        h->rssi_sum += dbm;
        h->rssi_n++;
    }
}

#define PADS_WAIT_MS 100u
#define PADS_DUMB    20u
static int core_unsent(void *x)
{
    aw_help_t *h = (aw_help_t *)x;
    uint32_t left = h->pads_left, ms = (uint32_t)aefw_now_ms(h->fw), from = left;
    int32_t n;

    if (left != h->pads_seen) {
        h->pads_seen = left;
        h->pads_ms = ms;
        h->pads_known = 1;
        h->pads_dumb = 0;
    }
    if ((int32_t)(h->pads_pass - left) > 0) {
        from = h->pads_pass;
    }
    n = (int32_t)(h->pads_out - from);
    if (n <= 0 || !h->pads_known) {
        return 0;
    }
    if (ms - h->pads_ms > PADS_WAIT_MS) {
        h->pads_lost++;
        h->pads_pass = h->pads_out;
        h->pads_ms = ms;
        if (++h->pads_dumb >= PADS_DUMB) {
            h->pads_known = 0;
        }
        return 0;
    }
    if ((uint32_t)n > h->pads_most) {
        h->pads_most = (uint32_t)n;
    }
    h->pads_shut += n >= P2_LS_UNSENT_MOST;
    return n;
}

static void core_udp(void *x, const uint8_t ip[4], uint16_t port, const uint8_t *d, size_t n)
{
    aw_help_t *h = (aw_help_t *)x;
    uint32_t a = (uint32_t)ip[0] << 24 | (uint32_t)ip[1] << 16 | (uint32_t)ip[2] << 8 | ip[3];

    int kind = n > 16 ? d[4] : 0;

    if (is_pads(kind)) {
        h->pads_ctr[h->pads_out % AW_PADS_RING] = pads_counter(d);      /* before it is handed over: its word may come first */
        if (h->pads_out == h->pads_left) {
            h->word_ms = (uint32_t)aefw_now_ms(h->fw);
        }
    }
    if (aefw_udp_send(h->fw, a, port, d, n) < 0) {
        h->tx_errno = (uint32_t)errno;
        h->tx_fail++;
        h->tx_fail_by[kind == P2_D_ROOM ? 0 : (kind >= 11 && kind <= 13) || kind == 25 ? 1 : kind == 1 || kind == 2 ? 2 : 3]++;
    } else if (is_pads(kind)) {
        if (h->pads_out == h->pads_left) {
            h->pads_ms = (uint32_t)aefw_now_ms(h->fw);
        }
        h->pads_out++;
    } else if (kind == P2_D_ROOM) {
        uint32_t ms = (uint32_t)aefw_now_ms(h->fw);

        if (h->game && h->list_ms && ms - h->list_ms > h->list_gap_ms) {
            h->list_gap_ms = ms - h->list_ms;
        }
        h->list_ms = ms ? ms : 1;
    }
}

static void core_con(void *x, const uint8_t *d, size_t n, int pace)
{
    aw_help_t *h = (aw_help_t *)x;

    if (!aw_shell_con_send(h->sh, d, n, pace)) {
        h->con_lost += (uint32_t)n;
    }
}

static void core_random(void *x, uint8_t *out, size_t n)
{
    aefw_random(((aw_help_t *)x)->fw, out, n);
}

static void *core_take(void *x, size_t n)      /* its one ask: the links' piece, taken before the core's own */
{
    aw_help_t *h = (aw_help_t *)x;
    void *p = n == sizeof(p2_links_t) ? h->links : NULL;

    if (p) {
        h->links = NULL;
        return p;
    }
    return h->port.take(h->port.ctx, n);
}

static void core_give(void *x, void *p)
{
    aw_help_t *h = (aw_help_t *)x;

    h->port.give(h->port.ctx, p);
}

/* ---- the three tables: as long as what they hold needs, in steps of 8 rows (budget/BUDGET.md step 6) */
#define ROWS_STEP 8u
static uint16_t rows_for(size_t need, size_t most)
{
    size_t n = (need + ROWS_STEP - 1u) / ROWS_STEP * ROWS_STEP;

    n = n ? n : ROWS_STEP;
    return (uint16_t)(n < most ? n : most);
}

/* the piece for a table of `want` rows, or NULL: the one that stands does, the heap has none, or it would grow while a
 * session's block is held (a peer's title then stays out; the core asks for that list again when the block is back) */
static void *table_new(aw_help_t *h, uint16_t want, uint16_t have, size_t row)
{
    if (want == have || (want > have && h->ls)) {
        return NULL;
    }
    return h->port.take(h->port.ctx, (size_t)want * row);
}

static void core_tables(void *x, size_t card, size_t peers, size_t picks)
{
    aw_help_t *h = (aw_help_t *)x;
    size_t t = h->titles_most;
    uint16_t n;
    void *p, *old;

    n = rows_for(card, 2u * t);                 /* the card's list and the one arriving */
    if ((p = table_new(h, n, h->rows_games, sizeof(p2_game_t))) != NULL) {
        old = h->games;
        if (p2_core_games_lend(h->core, (p2_game_t *)p, n) == 0) {  /* what the old one holds is moved in there */
            h->games = (p2_game_t *)p; h->rows_games = n; p = old;
        }
        h->port.give(h->port.ctx, p);
    }
    n = rows_for(peers, t);
    if ((p = table_new(h, n, h->rows_lists, sizeof(p2_gl_game_t))) != NULL) {
        old = h->lists;
        if (p2_core_lists_lend(h->core, (p2_gl_game_t *)p, n) == 0) {
            h->lists = (p2_gl_game_t *)p; h->rows_lists = n; p = old;
        }
        h->port.give(h->port.ctx, p);
    }
    n = rows_for(picks, 2u * t + 1u > P2_PICKS_ROWS ? P2_PICKS_ROWS : 2u * t + 1u);
    if ((p = table_new(h, n, h->rows_picks, sizeof(p2_pick_t))) != NULL) {
        old = h->picks;
        h->picks = (p2_pick_t *)p; h->rows_picks = n;
        p2_core_picks_lend(h->core, h->picks, n);                   /* made anew when a menu asks for it */
        h->port.give(h->port.ctx, old);
    }
}

static void core_log(void *x, const char *line)
{
    say((aw_help_t *)x, line);
}

static void on_dgram(void *x, uint32_t ip, uint16_t port, const uint8_t *d, size_t n)
{
    aw_help_t *h = (aw_help_t *)x;
    uint8_t a[4];

    if (!h->core) {
        return;
    }
    a[0] = (uint8_t)(ip >> 24); a[1] = (uint8_t)(ip >> 16); a[2] = (uint8_t)(ip >> 8); a[3] = (uint8_t)ip;
    if (h->cfg.live_port != 0 && port == h->cfg.live_port && memcmp(a, h->cfg.live_ip, 4) == 0) {
        aw_live_answer(&h->live, d, n);         /* the page's server: none of the core's */
        return;
    }
    p2_core_dgram(h->core, h->now_us, a, port, d, n);
}

static void give_all(aw_help_t *h)
{
    void *p[9];

    p[7] = h->saves[0]; p[8] = h->saves[1];
    p[0] = h->save; p[1] = h->ls; p[2] = h->picks; p[3] = h->lists; p[4] = h->games; p[5] = h->core; p[6] = h->links;
    for (int k = 0; k < 9; k++) {       /* the other way round from the taking */
        if (p[k]) {
            h->port.give(h->port.ctx, p[k]);
        }
    }
    h->core = NULL; h->links = NULL; h->games = NULL; h->lists = NULL; h->picks = NULL; h->ls = NULL; h->save = NULL;
    h->saves[0] = h->saves[1] = NULL; h->saves_n[0] = h->saves_n[1] = 0;
    h->ls_lent = 0;
    h->ls_cap = 0;
    h->ls_rule = 0;
    h->ls_room_us = 0;
}

size_t aw_help_ls_plan(size_t room, size_t most, size_t least)
{
    size_t b = room < most ? room : most;

    b &= ~(size_t)7;
    return b && b >= least ? b : 0;
}

/* ---- the session's block, taken only for a game (p2_core_ls_shell) */
#define LS_ROOM_US 500000u      /* how often the room is looked at while no block is held */
#define LS_ASK_US 1000000u      /* no ask for this long after a "not yet": the start lapsed */

static void ls_rule(aw_help_t *h, int on)
{
    h->ls_rule = (uint8_t)(on ? 1 : 0);
}

/* A place for one save, held in the lobby so that the save, which comes while the first question may be open, does not lie behind that
 * question's memory and split the largest piece (budget/BUDGET.md section 5). A game gets it. */
static void save_place(aw_help_t *h)
{
    if (h->save || h->saves[0] || h->saves[1]) {
        return;
    }
    h->save = (uint8_t *)h->port.take(h->port.ctx, P2_LS_SAVE_MAX);
    if (!h->save && !h->place_none) {
        h->save_none++;
        say(h, "the helper has no place for a save: the memory was refused");
    }
    h->place_none = (uint8_t)!h->save;  /* said once, tried again with each look at the room */
}
static void save_place_give(aw_help_t *h)
{
    if (h->save) {
        h->port.give(h->port.ctx, h->save);
        h->save = NULL;
    }
}
/* a save's buffer, of its own bytes: at once, also beside a question ("not yet" would lose the save, p2_core.h) */
static void lent(aw_help_t *h, const char *what, size_t n)
{
    char line[48];

    snprintf(line, sizeof(line), n ? "%s: taken (%u B asked)" : "%s: given back", what, (unsigned)n);
    say(h, line);
}
/* a game's waits in one line, when its block has come back: nothing is written while it runs */
static void waits_said(aw_help_t *h)
{
    const p2_ls_waits_t *w = &h->waits;
    char line[352];

    if (w->game == h->waits_told) {
        return;
    }
    h->waits_told = w->game;
    snprintf(line, sizeof(line), "waits of game %lu: %lu, over 2 ms %lu, over 8 ms %lu, over 16.7 ms %lu, longest %lu us, together %lu us, pictures lost %lu; before run %d: %lu, longest %lu us; reserve in runs: lowest %d, usual %d",
             (unsigned long)w->game, (unsigned long)w->waits, (unsigned long)w->over[0], (unsigned long)w->over[1], (unsigned long)w->over[2],
             (unsigned long)w->most_us, (unsigned long)w->sum_us, (unsigned long)w->lost, P2_LS_WAITS_EARLY, (unsigned long)w->early, (unsigned long)w->early_us, p2_ls_waits_held(w, 0), p2_ls_waits_held(w, 50));
    say(h, line);    snprintf(line, sizeof(line), "own pads of game %lu: pauses from 40 ms %lu, from 90 ms %lu, longest %lu us; held for the radio %lu, longest %lu us, together %lu us; left with a newer one %lu; the driver's word late from 40 ms %lu, from 90 ms %lu, longest %lu ms",
             (unsigned long)w->game, (unsigned long)w->own_over[0], (unsigned long)w->own_over[1], (unsigned long)w->own_most_us, (unsigned long)w->shut_n,
             (unsigned long)w->shut_most_us, (unsigned long)w->shut_sum_us, (unsigned long)w->joined, (unsigned long)h->word_over[0], (unsigned long)h->word_over[1], (unsigned long)h->word_most);
    say(h, line);
}
/* Which disc our console plays, as that disc says it itself: told when it changes. The same two numbers go to the other helpers (p2_vers_send_disc). */
static void disc_said(aw_help_t *h)
{
    const p2_vers_t *v = &h->core->rooms.vers;
    char line[112];

    if (v->disc_game == h->disc[0] && v->disc.files == h->disc[1] && v->disc.whole == h->disc[2]) {
        return;
    }
    h->disc[0] = v->disc_game;
    h->disc[1] = v->disc.files;
    h->disc[2] = v->disc.whole;
    if (h->disc[0]) {                       /* a new call's helper knows of none yet */
        snprintf(line, sizeof(line), "the Saturn signed on: match %08lX, disc %08lX, build %08lX", (unsigned long)h->disc[0], (unsigned long)h->disc[1], (unsigned long)h->disc[2]);
        say(h, line);
    }
}
/* The game that begins is played with that disc; its record keeps it until the next game. */
void aw_help_disc_game(aw_help_t *h) { memcpy(h->disc_fig, h->disc, sizeof(h->disc_fig)); }
void aw_help_disc_line(const aw_help_t *h, char *out, size_t cap)
{
    snprintf(out, cap, "disc of game %lu: match %08lX, disc %08lX, build %08lX", (unsigned long)h->fig.game, (unsigned long)h->disc_fig[0], (unsigned long)h->disc_fig[1], (unsigned long)h->disc_fig[2]);
}
/* The figures of a game (aw_fig.h): what runs is asked a few times a second, and each new round trip to the partner's helper once. */
static void figs(aw_help_t *h, uint32_t ms)
{
    p2_core_t *c = h->core;
    int on = c->ls.on && c->ls.active, other = c->ls.c.src == 0;
    p2_ls_fig_t x;
    aw_fig_now_t f;
    uint16_t rtt;

    if (on && !h->fig_on) {
        aw_fig_new(&h->fig);
        aw_help_disc_game(h);
        h->fig_at = P2_LS_RTT_ALL;
        while (p2_core_ls_rtt(c, other, &h->fig_at, &rtt)) {    /* those of the lobby are not this game's */
        }
        h->fig_ms = ms - AW_HELP_FIG_MS;
    }
    h->fig_on = (uint8_t)on;
    if (!on || ms - h->fig_ms < AW_HELP_FIG_MS || !p2_ls_fig(&c->ls, &x)) {
        return;
    }
    h->fig_ms = ms;
    f.run = x.run;
    f.mode = x.mode;
    f.seats = x.seats;
    f.src = x.src;
    f.host = x.host;
    f.naks = x.naks;
    for (int k = 0; k < 2; k++) {
        f.n[k] = x.n[k];
        f.ask_ms[k] = x.ask_ms[k];
    }
    aw_fig_step(&h->fig, ms, &f);
    while (p2_core_ls_rtt(c, other, &h->fig_at, &rtt)) {
        aw_fig_ms(&h->fig.peer, rtt);
    }
}
static void figs_said(aw_help_t *h)
{
    char line[600];

    if (h->fig.game != h->fig_told && aw_fig_line(&h->fig, line, sizeof(line))) {
        h->fig_told = h->fig.game;
        say(h, line);
        aw_help_disc_line(h, line, sizeof(line));
        say(h, line);
    }
}
static void *save_take(aw_help_t *h, size_t need, size_t *got)
{
    int k = h->saves[0] ? 1 : 0;
    void *m = NULL;

    if (!h->saves[k]) {
        save_place_give(h);
        m = h->port.room && h->port.room(h->port.ctx) < need ? NULL : h->port.take(h->port.ctx, need);     /* the floor stands for a save too */
    }
    *got = m ? need : 0;
    if (!m) {
        h->save_none++;
        return NULL;
    }
    h->saves[k] = m;
    h->saves_n[k] = need;
    h->saves_taken++;
    lent(h, "save", need);
    return m;
}

static void *ls_take(void *x, int what, size_t need, size_t *got)
{
    aw_help_t *h = (aw_help_t *)x;
    void *m;

    if (what == P2_TAKE_SAVE) {
        return save_take(h, need, got);
    }
    h->ls_ask_us = h->now_us;
    if (aw_help_tls_active(h)) {        /* its memory comes back when it ends: asked again next step */
        ls_rule(h, 1);                  /* and no new one starts meanwhile */
        h->ls_not_yet++;
        *got = 1;
        return NULL;
    }
    ls_rule(h, 1);                      /* first: from here no secure request starts (aw_help_step tells the layer) */
    if (!h->game) {
        h->game = 1;
        (void)aefw_game(h->fw, 1);
    }
    m = h->ls ? NULL : h->port.take(h->port.ctx, need);
    if (!m) {
        ls_rule(h, 0);
        h->ls_none++;
        *got = 0;
        return NULL;
    }
    h->ls = m;
    h->ls_lent = need;
    h->ls_taken++;
    lent(h, "ls block", need);
    save_place_give(h);
    *got = need;
    return m;
}

static void ls_give(void *x, void *mem)
{
    aw_help_t *h = (aw_help_t *)x;

    for (int k = 0; k < 2; k++) {
        if (mem && mem == h->saves[k]) {
            h->port.give(h->port.ctx, mem);
            h->saves[k] = NULL;
            h->saves_n[k] = 0;
            h->saves_given++;
            lent(h, "save", 0);
            return;
        }
    }
    if (mem && mem == h->ls) {
        h->port.give(h->port.ctx, mem);
        h->ls = NULL;
        h->ls_lent = 0;
        h->ls_given++;                  /* the rule goes with the next turn: the last ask is long ago (aw_help_step) */
        lent(h, "ls block", 0);
        waits_said(h);
        figs_said(h);
    }
}

/* what the core may count on for a block: said again whenever it changed */
static size_t room_of(aw_help_t *h)
{
    return h->port.room ? aw_help_ls_plan(h->port.room(h->port.ctx), h->cfg.ls_bytes, h->cfg.ls_min) : h->cfg.ls_bytes;
}
static void ls_room(aw_help_t *h)
{
    size_t cap, without;

    if (!h->cfg.ls_bytes || h->ls || (h->ls_room_us && h->now_us - h->ls_room_us < LS_ROOM_US)) {
        return;
    }
    if (h->ls_room_us && aw_help_tls_active(h)) {
        return;                         /* a request's own memory is not a smaller room: the last figure stands */
    }
    h->ls_room_us = h->now_us ? h->now_us : 1;
    without = h->save ? 0 : room_of(h);
    save_place(h);                      /* the room is what is there beside it: what a save needs is not promised to a block */
    cap = room_of(h);
    if (h->save && cap < without) {     /* taken now it would come out of the piece a game needs (something lies where it was): not now, tried again at the next look */
        save_place_give(h);
        cap = without;
    }
    if (cap != h->ls_cap) {
        h->ls_cap = cap;
        p2_core_ls_shell(h->core, ls_take, ls_give, h, cap, NULL, P2_LS_SAVE_MAX);
        h->core->ls_waits = &h->waits;
    }
}

/* ---- the player's name */
#define NAME_KEY "name"
#define NAME_REC (1u + P2_NAME_MAX)     /* the stored record: the length, then twelve bytes */
#define NAME_RETRY_US 2000000u

size_t aw_help_name_clean(const char *in, size_t n, char out[P2_NAME_MAX + 1])
{
    size_t a = 0, k;

#define SP(c) (((c) >= 0x09 && (c) <= 0x0D) || ((c) >= 0x1C && (c) <= 0x20))   /* Python's str.strip() for ASCII */
    while (a < n && SP((unsigned char)in[a])) {
        a++;
    }
    while (n > a && SP((unsigned char)in[n - 1])) {
        n--;
    }
#undef SP
    out[0] = 0;
    if (n == a || n - a > P2_NAME_MAX) {
        return 0;
    }
    for (k = 0; k < n - a; k++) {
        char c = in[a + k];

        if (c >= 'a' && c <= 'z') {
            c = (char)(c - 'a' + 'A');
        }
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '.' || c == '!' || c == '?' || c == '_' || c == '-')) {
            out[0] = 0;
            return 0;
        }
        out[k] = c;
    }
    out[k] = 0;
    return k;
}

int aw_help_name_ask(aw_help_t *h, const char *text, size_t n)
{
    char o[P2_NAME_MAX + 1];

    if (!aw_help_name_clean(text, n, o)) {
        return -1;
    }
    __atomic_store_n(&h->name_ask, 0, __ATOMIC_SEQ_CST);
    memcpy(h->name_page, o, sizeof(o));
    __atomic_store_n(&h->name_ask, 1, __ATOMIC_SEQ_CST);
    return 0;
}

/* the page's name, if one came: from here on it is the one to store */
static void name_take(aw_help_t *h)
{
    if (__atomic_load_n(&h->name_ask, __ATOMIC_SEQ_CST)) {
        char o[P2_NAME_MAX + 1];

        memcpy(o, h->name_page, sizeof(o));
        o[P2_NAME_MAX] = 0;
        if (__atomic_exchange_n(&h->name_ask, 0, __ATOMIC_SEQ_CST) && aw_help_name_clean(o, strlen(o), h->name_new)) {
            h->name_wait = 1;
            h->name_try_us = 0;
        }
    }
}

void aw_help_name_get(aw_help_t *h, char out[P2_NAME_MAX + 1])
{
    uint8_t rec[NAME_REC];

    name_take(h);
    if (h->name_wait) {
        memcpy(out, h->name_new, P2_NAME_MAX + 1);
        return;
    }
    if (layer(h) && aefw_nv_load(h->fw, NAME_KEY, rec, NAME_REC) == (int)NAME_REC && rec[0] >= 1 && rec[0] <= P2_NAME_MAX &&
        aw_help_name_clean((const char *)rec + 1, rec[0], out) == rec[0]) {
        return;
    }
    (void)aw_help_name_clean(h->cfg.name, strlen(h->cfg.name), out);
}

/* The waiting name into the store: never while the console is on a call (ours or a classic one). */
static void name_store(aw_help_t *h)
{
    uint8_t rec[NAME_REC];

    if (!h->name_wait || h->call_up || h->sh->side.have == AW_SIDE_CALL || h->now_us < h->name_try_us || !layer(h)) {
        return;
    }
    memset(rec, 0, sizeof(rec));
    rec[0] = (uint8_t)strlen(h->name_new);
    memcpy(rec + 1, h->name_new, rec[0]);
    if (aefw_nv_save(h->fw, NAME_KEY, rec, NAME_REC) == AEFW_OK) {
        h->name_wait = 0;
        h->name_saved++;
    } else {
        h->name_refused++;
        h->name_try_us = h->now_us + NAME_RETRY_US;
    }
}

void aw_help_init(aw_help_t *h, aefw_t *fw, aw_shell_t *sh, const aw_help_port_t *port, const aw_help_cfg_t *cfg)
{
    memset(h, 0, sizeof(*h));
    h->fw = fw;
    h->sh = sh;
    h->port = *port;
    h->cfg = *cfg;
    h->cfg.name[P2_NAME_MAX] = 0;
}

size_t aw_help_bytes(const aw_help_t *h)
{
    return sizeof(p2_core_t) + sizeof(p2_links_t) + (size_t)h->rows_games * sizeof(p2_game_t) + (size_t)h->rows_lists * sizeof(p2_gl_game_t) +
           (size_t)h->rows_picks * sizeof(p2_pick_t) + (h->save ? P2_LS_SAVE_MAX : 0) + h->saves_n[0] + h->saves_n[1] + h->ls_lent;
}

/* no memory for it: all given back, and the caller answers its console */
static struct p2_core *not_made(aw_help_t *h)
{
    if (h->core) {
        p2_core_end(h->core);
    }
    give_all(h);
    if (h->port.net) {
        (void)h->port.net(h->port.ctx, 0);
    }
    h->no_mem++;
    say(h, "the helper was not made: no memory");
    return NULL;
}

struct p2_core *aw_help_make(void *x)
{
    static const uint16_t lan_ports[9] = { 20011, 20012, 20013, 20014, 20015, 20016, 20017, 20018, 20019 };
    aw_help_t *h = (aw_help_t *)x;
    p2_core_port_t cp;
    aefw_ident_t id;
    uint8_t dh_x[32], own[4] = { 0, 0, 0, 0 };
    int k;

    if (h->core) {
        return h->core;
    }
    if (!layer(h) || (h->port.net && !h->port.net(h->port.ctx, 1))) {
        h->no_net++;
        return NULL;
    }
    {   unsigned t = h->cfg.titles && h->cfg.titles < P2_GL_GAMES ? h->cfg.titles : P2_GL_GAMES;

        h->titles_most = (uint16_t)t;
        h->rows_games = h->rows_lists = h->rows_picks = ROWS_STEP;      /* longer when the core says so: core_tables */
    }
    /* the core's two pieces first, they are the largest, and the links' before the core's own: so the heap keeps the largest
     * piece for a session's block in every start modelled (budget/order.py). p2_core_init asks for it: core_take */
    h->links = h->port.take(h->port.ctx, sizeof(p2_links_t));
    h->core = h->links ? (p2_core_t *)h->port.take(h->port.ctx, sizeof(p2_core_t)) : NULL;
    if (!h->core) {
        return not_made(h);
    }
    if (aefw_ident_load(h->fw, &id) != AEFW_OK) {       /* a new adapter: an id of its own, kept if the store takes it */
        aefw_random(h->fw, id.hid, sizeof(id.hid));
        id.hid[0] |= 0xF0u;
        (void)aefw_ident_save(h->fw, &id);
    }
    aw_help_name_get(h, h->name_cur);
    aefw_random(h->fw, dh_x, sizeof(dh_x));
    if (h->port.own_ip) {
        h->port.own_ip(h->port.ctx, own);
    }
    memset(&cp, 0, sizeof(cp));         /* what the library adds later (port.tables) reads as not there */
    cp.ctx = h; cp.udp_send = core_udp; cp.con_send = core_con; cp.random = core_random; cp.log = core_log;
    cp.udp_unsent = core_unsent;
    cp.take = core_take; cp.give = core_give; cp.tables = core_tables;
    h->now_us = h->sh->now_us;
    /* the tables are lent after it */
    k = p2_core_init(h->core, &cp, id.hid, dh_x, (const uint8_t *)h->name_cur, strlen(h->name_cur), NULL, 0,
                     own, h->cfg.udp_port, h->now_us);
    memset(dh_x, 0, sizeof(dh_x));
    if (k == 0) {
        h->games = (p2_game_t *)h->port.take(h->port.ctx, (size_t)h->rows_games * sizeof(p2_game_t));
        h->lists = h->games ? (p2_gl_game_t *)h->port.take(h->port.ctx, (size_t)h->rows_lists * sizeof(p2_gl_game_t)) : NULL;
        h->picks = h->lists ? (p2_pick_t *)h->port.take(h->port.ctx, (size_t)h->rows_picks * sizeof(p2_pick_t)) : NULL;
    }
    if (!h->picks) {
        return not_made(h);
    }
    p2_core_games_lend(h->core, h->games, h->rows_games);
    p2_core_lists_lend(h->core, h->lists, h->rows_lists);
    p2_core_picks_lend(h->core, h->picks, h->rows_picks);
    ls_room(h);                         /* the block itself only for a game: what the core may count on; and a save's place */
    p2_core_lan(h->core, h->cfg.lan_ip, lan_ports, 9);
    if (h->cfg.stun_port) {
        p2_core_stun_server(h->core, h->cfg.stun_ip, h->cfg.stun_port);
    }
    aefw_on_dgram(h->fw, on_dgram, h);
    h->game = 0;
    h->read_us = 0;
    h->call_up = 0;
    h->made++;
    return h->core;
}

/* One try; what the driver refuses is not kept. */
static void live_out(aw_help_t *h, const char *t, size_t n)
{
    const uint8_t *a = h->cfg.live_ip;

    if (n != 0) {
        (void)aefw_udp_send(h->fw, (uint32_t)a[0] << 24 | (uint32_t)a[1] << 16 | (uint32_t)a[2] << 8 | a[3], h->cfg.live_port, (const uint8_t *)t, n);
    }
}

void aw_help_free(void *x)
{
    aw_help_t *h = (aw_help_t *)x;

    if (!h->core) {
        return;
    }
    if (h->cfg.live_port != 0) {                /* the page hears it now, while there is a socket */
        char t[AW_LIVE_MAX];

        live_out(h, t, aw_live_end(&h->live, t, sizeof(t)));
    }
    aefw_on_dgram(h->fw, NULL, NULL);
    if (h->call_up) {
        aefw_call(h->fw, 0);
        h->call_up = 0;
    }
    if (h->game) {
        (void)aefw_game(h->fw, 0);
        h->game = 0;
    }
#ifdef AEFW_KEEP
    __atomic_store_n(&h->mm_state, 0, __ATOMIC_SEQ_CST);    /* the shell waited (aw_help_tls_active): no task is in it */
    (void)aefw_keep_drop(h->fw);                /* whoever takes the memory next finds the kept connection's too */
#endif
    p2_core_end(h->core);                       /* its secrets do not stay in freed memory; its second piece comes back */
    give_all(h);
    if (h->port.net) {
        (void)h->port.net(h->port.ctx, 0);
    }
    h->freed++;
}

int aw_help_tls_active(void *x)
{
    aefw_t *fw = layer((aw_help_t *)x);

#ifdef AEFW_KEEP
    {   int st = __atomic_load_n(&((aw_help_t *)x)->mm_state, __ATOMIC_SEQ_CST);

        if (st == 1 || st == 2) {
            return 1;                           /* a question is with its task, or about to be */
        }
    }
#endif
    return fw ? aefw_tls_active(fw) : 0;        /* no layer yet: nobody can have a secure request open */
}

void aw_help_console(void *x, int up, uint64_t now_us)
{
    aw_help_t *h = (aw_help_t *)x;

    if (!h->core) {
        return;
    }
    h->call_up = (uint8_t)(up != 0);
    aefw_call(h->fw, up);
    if (up) {
        p2_core_console_up(h->core, now_us);
    } else {
        p2_core_console_down(h->core, now_us);
    }
}

void aw_help_console_bytes(void *x, uint64_t now_us, const uint8_t *d, size_t n)
{
    aw_help_t *h = (aw_help_t *)x;

    if (h->core) {
        p2_core_console_bytes(h->core, now_us, d, n);
    }
}

void aw_help_game(void *x, int running)
{
    aefw_t *fw = layer((aw_help_t *)x);

    if (fw) {
        (void)aefw_game(fw, running);
    }
}

#ifdef AEFW_KEEP
int aw_help_mm_job(aw_help_t *h)
{
    aefw_req_t q;
    aefw_resp_t a;
    int want = 1;

    if (!__atomic_compare_exchange_n(&h->mm_state, &want, 2, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
        return 0;
    }
    memset(&q, 0, sizeof(q)); memset(&a, 0, sizeof(a));
    q.method = "GET"; q.url = h->mm_url; q.agent = P2_MM_UA; q.ca_pem = h->cfg.mm_ca;
    a.buf = (uint8_t *)h->body; a.cap = sizeof(h->body);
    if (h->mm_fresh) {
        (void)aefw_keep_drop(h->fw);
    }
    h->mm_r = aefw_https_keep(h->fw, &q, &a);
    h->mm_ok = (uint8_t)(h->mm_r == AEFW_OK && a.status == 200 && !a.truncated);
    h->mm_len = h->mm_ok ? a.len : 0;
    __atomic_store_n(&h->mm_state, 3, __ATOMIC_SEQ_CST);
    return 1;
}

/* A room's countdown is nearly over and a question would have to make its connection first: the game's memory would wait for it. */
static int start_near(aw_help_t *h)
{
    unsigned ms = h->core->rooms.has_mine ? p2_room_count_ms(&h->core->rooms.room, h->now_us) : 0;

    if (!ms) {
        h->mm_hold_us = 0;
        return 0;
    }
    if (ms > AW_HELP_START_MS || aefw_keep_ready(h->fw)) {
        return 0;
    }
    if (!h->mm_hold_us) {
        h->mm_hold_us = h->now_us;
        h->mm_held++;
    }
    return h->now_us - h->mm_hold_us < AW_HELP_HOLD_US;
}

/* In a room whose start is not near: a connection with many questions behind it is given up now, it could not be made again in the game. */
static int renew(aw_help_t *h)
{
    const p2_room_t *r = &h->core->rooms.room;
    unsigned ms = p2_room_count_ms(r, h->now_us);
    aefw_keep_t k;

    if (h->game || !h->core->rooms.has_mine || r->phase != P2_PH_IDLE || (r->has_count && ms <= AW_HELP_START_MS)) {
        return 0;
    }
    aefw_keep_get(h->fw, &k);
    if (!k.alive || k.asked < AW_HELP_RENEW) {
        return 0;
    }
    h->mm_renewed++;
    return 1;
}

/* The same questions as below, by the kept connection (aefw_https_keep: in a game only on the one that stands)
 * and through the question's task when there is one. The core gets its answer on a later turn. */
static void matchmaker(aw_help_t *h)
{
    char query[P2_MM_QUERY_MAX];
    int op = 0;

    if (__atomic_load_n(&h->mm_state, __ATOMIC_SEQ_CST) == 3) {
        if (!h->mm_ok) {
            h->mm_failed++;
        }
        if (h->mm_r == AEFW_E_GAME) {
            h->mm_in_game++;                    /* a game ran and no connection stood: not put, as without the option */
        } else if (h->mm_ok && h->game) {
            h->mm_kept_game++;
        }
        p2_core_mm_done(h->core, h->now_us, h->mm_op, h->mm_ok, h->body, h->mm_len);
        __atomic_store_n(&h->mm_state, 0, __ATOMIC_SEQ_CST);
    }
    if (__atomic_load_n(&h->mm_state, __ATOMIC_SEQ_CST) != 0 || start_near(h) || !p2_core_mm_take(h->core, &op, query, sizeof(query))) {
        return;
    }
    h->mm_asked++;
    if (!h->cfg.mm_url || strlen(h->cfg.mm_url) > AW_HELP_URL_MAX) {
        h->mm_failed++;
        p2_core_mm_done(h->core, h->now_us, op, 0, h->body, 0);
        return;
    }
    snprintf(h->mm_url, sizeof(h->mm_url), "%s?%s", h->cfg.mm_url, query);
    h->mm_op = op;
    h->mm_fresh = (uint8_t)renew(h);
    __atomic_store_n(&h->mm_state, 1, __ATOMIC_SEQ_CST);
    if (h->port.wake) {
        h->port.wake(h->port.ctx);
    } else {
        uint64_t t;

        (void)aw_help_mm_job(h);
        t = aefw_now_ms(h->fw) * 1000u;         /* the request took its time */
        if (t > h->now_us) {
            h->now_us = t;
        }
    }
}
#else
static void matchmaker(aw_help_t *h)
{
    char query[P2_MM_QUERY_MAX], url[AW_HELP_URL_MAX + P2_MM_QUERY_MAX + 2];
    aefw_req_t q;
    aefw_resp_t a;
    int op = 0, ok = 0;

    if (!p2_core_mm_take(h->core, &op, query, sizeof(query))) {
        return;
    }
    h->mm_asked++;
    memset(&a, 0, sizeof(a));
    if (h->game) {
        h->mm_in_game++;                        /* aefw would refuse it (its rule 1); not even tried */
    } else if (h->cfg.mm_url && strlen(h->cfg.mm_url) <= AW_HELP_URL_MAX) {
        uint64_t t;

        snprintf(url, sizeof(url), "%s?%s", h->cfg.mm_url, query);
        memset(&q, 0, sizeof(q));
        q.method = "GET"; q.url = url; q.agent = P2_MM_UA; q.ca_pem = h->cfg.mm_ca;
        a.buf = (uint8_t *)h->body; a.cap = sizeof(h->body);
        ok = aefw_https(h->fw, &q, &a) == AEFW_OK && a.status == 200 && !a.truncated;
        t = aefw_now_ms(h->fw) * 1000u;         /* the request took its time */
        if (t > h->now_us) {
            h->now_us = t;
        }
    }
    if (!ok) {
        h->mm_failed++;
    }
    p2_core_mm_done(h->core, h->now_us, op, ok, h->body, ok ? a.len : 0);
}
#endif

/* Our player on the page, never while a pad waits in the driver. */
static void live_step(aw_help_t *h)
{
    static const char hex[] = "0123456789abcdef";
    char t[AW_LIVE_MAX];
    size_t n;

    if (h->cfg.live_port == 0 || core_unsent(h) != 0) {
        return;
    }
    if (h->live.key[0] == 0) {
        uint8_t r[16];

        aefw_random(h->fw, r, sizeof(r));
        for (unsigned i = 0; i < 32; i++) {
            h->live.key[i] = hex[i & 1 ? r[i / 2] & 15 : r[i / 2] >> 4];
        }
    }
    n = aw_live_due(&h->live, h->core, (uint32_t)(h->now_us / 1000u), t, sizeof(t));
    live_out(h, t, n);
}

void aw_help_step(aw_help_t *h, uint64_t now_us)
{
    int game;

    if (now_us > h->now_us) {
        h->now_us = now_us;
    }
    name_take(h);
    name_store(h);
    if (!h->core) {
        if (!h->name_cur[0] && layer(h)) {      /* once after the start: what the settings page shows until the first dial */
            aw_help_name_get(h, h->name_cur);
        }
        return;
    }
    if (h->read_us && h->now_us - h->read_us > h->away_us[h->game]) {
        h->away_us[h->game] = (uint32_t)(h->now_us - h->read_us);
    }
    if (h->read_us && h->fig_on) {
        aw_fig_late(&h->fig, (uint32_t)(h->now_us - h->read_us));
    }
    h->read_us = h->now_us;
    (void)aefw_step(h->fw);                     /* the datagrams go to on_dgram */
    if (h->ls_rule && !h->ls && h->now_us - h->ls_ask_us > LS_ASK_US) {
        ls_rule(h, 0);                          /* "not yet" was said and the core stopped asking: the start lapsed */
    }
    ls_room(h);
    h->plays = (h->core->ls.on && h->core->ls.active) || h->core->relay_mode;
    disc_said(h);
    figs(h, (uint32_t)(h->now_us / 1000u));
    game = h->plays || h->ls_rule;
    if (game != h->game) {
        if (game) {                             /* figures of the last game, or the one that runs */
            h->word_over[0] = h->word_over[1] = h->word_most = h->rssi_n = 0;
            h->rssi_sum = 0;
            h->rssi_low = 0;
        }
        h->game = (uint8_t)game;
        (void)aefw_game(h->fw, game);
    }
    matchmaker(h);
    if (h->port.pow_hw && !game && aw_help_tls_active(h)) {
        h->pow_waited++;                        /* a secure request is open: the unit's numbers do not join it on the heap */
    } else if (h->port.pow_hw && !game) {
        uint8_t base[P2_DH_LEN], ex[P2_DH_EXP_LEN], out[P2_DH_LEN];
        int k = p2_core_pow_take(h->core, base, ex);

        if (k) {
            int r = h->port.pow_hw(h->port.ctx, k == 1 ? base : NULL, ex, out);

            h->pow_hw++;
            if (r != 0) {
                h->pow_hw_failed++;
            }
            p2_core_pow_done(h->core, h->now_us, r == 0 ? out : NULL);
            memset(ex, 0, sizeof(ex));
            memset(out, 0, sizeof(out));
        }
    }
    p2_core_step(h->core, h->now_us, h->cfg.work_bits);
    live_step(h);
    /* the console's menu gave a name (SET_NAME): the helper keeps it in its player file */
    if (h->core->lobby.name_len <= P2_NAME_MAX &&
        (h->core->lobby.name_len != strlen(h->name_cur) || memcmp(h->core->lobby.name, h->name_cur, h->core->lobby.name_len))) {
        memcpy(h->name_cur, h->core->lobby.name, h->core->lobby.name_len);
        h->name_cur[h->core->lobby.name_len] = 0;
        memcpy(h->name_new, h->name_cur, sizeof(h->name_new));
        h->name_wait = 1;
        h->name_try_us = 0;
    }
}
