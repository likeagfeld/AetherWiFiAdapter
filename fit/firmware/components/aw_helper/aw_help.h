/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: the built-in helper at the modem's door (the number 7926). It gives aw_shell the
 * helper it asks for: the helper library's core (p2_core) on the platform layer (aefw), made when the shell
 * wants it and freed when the shell lets it go. Portable C: the same file runs on the PC (tests/test_help.c,
 * the real core and the real aefw.c on a scripted port) and on the adapter.
 *
 * Made: the core, the card's game list, the peers' game table and the pick list are taken (as the measuring
 * image's "lobby" set). One refused: all are given back, no helper, and the shell's dial gets NO CARRIER.
 * Never both a helper and a classic call: that is aw_side's rule.
 * The tables: for cfg.titles titles (0: the wire's most, 278). With fewer, a card's list page that does not fit
 * is refused and a peer's title beyond them left out (the library's own rules for a short table).
 * A room's game: the session's block is taken ONLY for a game (p2_core_ls_shell): the core asks when a room's
 * START is set up here and gives the block back when the session is over, so the lobby keeps the heap for its
 * secure request. What the core is told it could have (the "cap", which answers the room before any console
 * loads) is the port's room(), looked at twice a second while no block is held. When the core asks:
 *   - a secure request is open (or with its task): "not yet"; the core asks again every step;
 *   - else the in-game rule is set FIRST (no new secure request can start), then the block is taken; refused:
 *     none, the rule is taken back, and the core ends the start with its no-memory line.
 *   A start that lapses while we said "not yet" stops asking: the rule is taken back a second later.
 * ONE save buffer is lent when the helper is made (p2_core.h: it may serve both uses): our Saturn's save can
 * arrive before any START, so it cannot wait for one. Refused: a helper without it (the core refuses the saves).
 * The player's name: the one stored (the settings page's aw_help_name_ask, or the console's own SET_NAME),
 * else cfg.name. It is written to the store only while no call is up (the platform layer's rule 2).
 *
 * Each turn (aw_help_step, from the task that steps the shell): the socket is read, one matchmaker question
 * is asked if the core has one, a waiting group power is given to the chip's unit, the core is stepped.
 * KNOWN LIMITS of this first join:
 *   - the matchmaker question waits in this task (as SATURNET's own does): the door's bytes stand still for
 *     its length. Never in a game: aefw refuses it there, and the core is told it failed.
 *   - the chip's unit makes a power in the turn too (41 ms measured); in a game it is not asked, the core's
 *     own steps make the power a bit at a time. Nor while a secure request is open or with its task.
 *   - the save buffer is held through the lobby (12,324 B): the core's call that takes the saves like the
 *     block is not in the library this is built on yet (QUESTIONS-HELPER item 76 b). */
#ifndef AW_HELP_H
#define AW_HELP_H
#include <stddef.h>
#include <stdint.h>
#include "aefw.h"
#include "p2_core.h"
#include "aw_fig.h"
#include "aw_live.h"
#include "aw_shell.h"

#define AW_PADS_RING 64u        /* a power of two, over the driver's 32 buffers */

#define AW_HELP_URL_MAX  160u   /* the matchmaker's URL without the question */
#define AW_HELP_BODY_MAX 1024u  /* its answer (the simulator's shell holds as much) */

#define AW_HELP_FIG_MS 20u      /* the figures are looked at so often in a game */

typedef struct {
    void *ctx;
    void *(*take)(void *ctx, size_t n);     /* n zeroed bytes aligned for a double, or NULL */
    void (*give)(void *ctx, void *p);
    int  (*net)(void *ctx, int on);         /* the helper's UDP socket opened (1) / closed (0); 1 done. May be NULL */
    void (*own_ip)(void *ctx, uint8_t ip[4]);
    /* base ^ exp mod the group-14 prime by the chip's unit; base NULL: 2. 0 done. May be NULL: the steps make it */
    int  (*pow_hw)(void *ctx, const uint8_t *base, const uint8_t exp[P2_DH_EXP_LEN], uint8_t out[P2_DH_LEN]);
    void (*log)(void *ctx, const char *line);   /* may be NULL */
    /* the platform layer, when it is made after aw_help_init (fw NULL there): asked until it is there. May be NULL */
    aefw_t *(*layer)(void *ctx);
    /* Bytes the shell could lend for ONE session block now: its heap above its floor, and no more than its
     * largest free piece (no secure request runs beside a game, so none is set aside). May be NULL: ls_bytes. */
    size_t (*room)(void *ctx);
#ifdef AEFW_KEEP
    /* A question waits for aw_help_mm_job: wake the task that calls it. NULL: there is no such task, the question
     * is put from inside aw_help_step (which then stands still for it, also in a game: for PC tests only). */
    void (*wake)(void *ctx);
#endif
} aw_help_port_t;

typedef struct {
    const char *mm_url;             /* https://host/path of the matchmaker, or NULL: every question fails */
    const char *mm_ca;              /* the root its chain must reach, or NULL: not checked */
    uint8_t stun_ip[4];
    uint16_t stun_port;             /* 0: none */
    uint16_t udp_port;              /* the helper's own (AEFW_UDP_PORT) */
    uint8_t live_ip[4];
    uint16_t live_port;             /* the Aether page's "who is playing" (aw_live.h); 0: nothing is reported */
    uint8_t lan_ip[4];              /* where the home network's announce goes (the helper: 255.255.255.255) */
    size_t ls_bytes;                /* a lockstep session's block, the most; 0: none, a room's game does not start here */
    size_t ls_min;                  /* the least block worth saying (the smallest session's): under it the core is told 0 */
    uint16_t titles;                /* the tables' size in titles; 0: the most (278) */
    int work_bits;                  /* of a group power per step when the steps make it (one bit: 1.5 ms on the chip) */
    char name[P2_NAME_MAX + 1];     /* the player's name while none is stored (may be empty, as a helper with no player file) */
} aw_help_cfg_t;

typedef struct {
    aefw_t *fw;
    aw_shell_t *sh;
    aw_help_port_t port;
    aw_help_cfg_t cfg;
    p2_core_t *core;
    void *links;                                /* its second piece from its taking until the core has asked for it */
    p2_game_t *games;
    p2_gl_game_t *lists;
    p2_pick_t *picks;
    void *ls;
    uint8_t *save;                              /* a place for a save, while none is held and no game runs */
    void *saves[2];                             /* the saves' buffers the core has taken, each of its save's bytes */
    size_t saves_n[2];
    uint8_t place_none;                         /* the last ask for the place was refused */
    uint64_t now_us;
    uint8_t game, call_up;
    uint8_t plays;                              /* a session runs now; `game` stands for as long as its block is held */
    uint64_t read_us;                           /* the socket's last reading */
    uint32_t away_us[2];                        /* the longest between two readings: in the lobby, in a game */
    aw_live_t live;
    uint32_t made, no_mem, no_net, freed;       /* counters */
    uint32_t mm_asked, mm_failed, mm_in_game;
    uint32_t pow_hw, pow_hw_failed;
    uint32_t tx_fail, con_lost;                 /* datagrams the socket refused; bytes the door did not take */
    uint32_t tx_fail_by[4], tx_errno;           /* the refused ones: room lists, pads and bundles, HELLO and INFO, the rest; the last one's reason */
    /* Datagrams with pads the driver took and has not sent yet: at most one or two, so a weak radio keeps no old ones
     * (the library's io.unsent). pads_left is the WiFi task's (aw_help_left), all others the helper's task's. */
    volatile uint32_t pads_left;
    volatile uint32_t pads_out;                 /* taken */
    volatile uint32_t pads_ctr[AW_PADS_RING];   /* their datagrams' counters: which of them has left */
    uint32_t pads_none, pads_odd, pads_all;     /* the WiFi task's figures: pads that left without a word of their own; words for a pad we do not know; words for any frame */
    uint32_t pads_seen, pads_ms, pads_pass;     /* pads_left as last looked at; when that moved, or the first was taken; those up to here are not waited for */
    uint32_t pads_most, pads_shut, pads_lost;   /* figures: the most at once; looks that found the radio full; counts given up */
    uint32_t word_ms, word_over[2], word_most;  /* this game: when the driver last gave its word, or the first was taken; waits for it of 40 and of 90 ms or more; the longest */
    int32_t rssi_sum;                           /* this game, one look a second (aw_help_rssi) */
    uint32_t rssi_n;
    int8_t rssi_low;
    uint8_t pads_known, pads_dumb;              /* the driver says when one has left; counts given up in a row */
    uint32_t list_ms, list_gap_ms;              /* a room list left; the longest between two while a game runs (2 s is the rule: a guest gives up at 10) */
    size_t ls_lent;                             /* the session block held now; 0: none */
    size_t ls_cap;                              /* what the core was last told it could have */
    uint32_t ls_taken, ls_given;                /* blocks taken for a game, given back */
    uint32_t ls_not_yet, ls_none;               /* asks answered "not yet" (a secure request was open); refused */
    uint32_t waits_told;                        /* the game whose waits the log has */
    aw_fig_t fig;                               /* the last game's figures, or of the one that runs */
    uint32_t fig_ms, fig_told;
    uint16_t fig_at;                            /* the partner's round trips taken so far */
    uint8_t fig_on;
    uint32_t disc[3], disc_fig[3];              /* what our console's disc said of itself: its match's number, its checksum, its build's (0: it said none); the last game's */
    p2_ls_waits_t waits;                        /* our console's waits in the last game or the one that runs */
    uint32_t save_none;                         /* no memory for a save, or for the place of one */
    uint32_t saves_taken, saves_given;
    uint8_t ls_rule;                            /* the in-game rule is set for a block asked for or held */
    uint64_t ls_ask_us, ls_room_us;             /* the core's last ask; the last look at the room */
    uint16_t rows_games, rows_lists, rows_picks;    /* the tables' lengths now */
    uint16_t titles_most;                       /* ... and what they may grow to, in titles */
    uint32_t pow_waited;                        /* turns a power was not given to the unit: a secure request was open */
    /* the name to store: from the page (name_ask 1, set by another task: taken on the next turn) or the console */
    char name_new[P2_NAME_MAX + 1], name_page[P2_NAME_MAX + 1], name_cur[P2_NAME_MAX + 1];   /* name_cur: the made core's */
    volatile uint8_t name_ask;
    uint8_t name_wait;                          /* name_new is not in the store yet */
    uint32_t name_saved, name_refused;
    uint64_t name_try_us;
    char body[AW_HELP_BODY_MAX];
#ifdef AEFW_KEEP
    /* the matchmaker's question, handed to its own task so that the task which carries the game's bytes never
     * waits for the network. mm_state: 0 none, 1 waits for the task, 2 the task has it, 3 answered. */
    volatile int mm_state;
    int mm_op, mm_r;
    uint8_t mm_ok;
    size_t mm_len;
    uint64_t mm_hold_us;                        /* since when a near start holds the questions, 0: not */
    uint32_t mm_held;                           /* times it did */
    uint32_t mm_renewed;                        /* standing connections given up in a room for a new one */
    uint8_t mm_fresh;                           /* the question begins with that */
    uint32_t mm_kept_game;                      /* questions answered while a game ran (on the kept connection) */
    char mm_url[AW_HELP_URL_MAX + P2_MM_QUERY_MAX + 2];
#endif
} aw_help_t;

void aw_help_init(aw_help_t *h, aefw_t *fw, aw_shell_t *sh, const aw_help_port_t *port, const aw_help_cfg_t *cfg);
/* aw_shell_port_t's helper side; ctx is the aw_help_t. core_leave and core_quiet are p2_core's own. */
struct p2_core *aw_help_make(void *ctx);
void aw_help_free(void *ctx);
int  aw_help_tls_active(void *ctx);
void aw_help_console(void *ctx, int up, uint64_t now_us);
void aw_help_console_bytes(void *ctx, uint64_t now_us, const uint8_t *d, size_t n);
void aw_help_game(void *ctx, int running);      /* the shell's: a classic game has the cable (aefw_game) */
/* The driver sent this frame (its headers and all): from its own task. A pad's datagram is known by our mark. */
void aw_help_left(aw_help_t *h, const uint8_t *frame, size_t n);
/* The signal's strength in dBm, 0: none; from any one task, about once a second. Counted while a game runs. */
void aw_help_rssi(aw_help_t *h, int dbm);
/* Every turn, before or after aw_shell_step. Does nothing while no helper is made. */
void aw_help_step(aw_help_t *h, uint64_t now_us);
#ifdef AEFW_KEEP
#define AW_HELP_START_MS 3500       /* a start nearer than this: no new connection to the matchmaker (1,875 ms read on the chip) */
#define AW_HELP_RENEW 10            /* in a room before its start: a connection with so many questions behind it is made anew (the server allows 75,
                                     * and in a game none can be made): 30 s apart, where a DreamPi makes one for every question */
#define AW_HELP_HOLD_US 12000000u   /* but no question waits longer for it */
/* From the question's own task, whenever woken (and it may look by itself): puts the waiting question and stays
 * in it until the answer or the time limit. 1: it put one. Touches nothing of the core. */
int aw_help_mm_job(aw_help_t *h);
#endif
/* The most a session's block can be when the shell could lend `room` bytes: room, no more than `most`, a
 * multiple of 8; 0 when that is under `least` or nothing is wanted. */
size_t aw_help_ls_plan(size_t room, size_t most, size_t least);
/* The helper's rule for a player's name (its player file): white space off both ends, capitals, then 1 to 12 of
 * A-Z 0-9 space . ! ? _ - and nothing else. The length, out zero-ended; 0: not a name. */
size_t aw_help_name_clean(const char *in, size_t n, char out[P2_NAME_MAX + 1]);
/* A name from the settings page (any task). 0 taken: stored at the next turn on which no call is up, used from
 * the next dial of the helper's number. -1: not a name. Never fails for a call: it waits. */
int aw_help_name_ask(aw_help_t *h, const char *text, size_t n);
/* The disc a game is played with: kept as the game begins, and its line for the log. */
void aw_help_disc_game(aw_help_t *h);
void aw_help_disc_line(const aw_help_t *h, char *out, size_t cap);
/* The name the next made helper gets (zero-ended): the one waiting, the stored one, or cfg.name. */
void aw_help_name_get(aw_help_t *h, char out[P2_NAME_MAX + 1]);
/* What a made helper holds, in bytes (for the status page and the RAM plan). */
size_t aw_help_bytes(const aw_help_t *h);

#endif
