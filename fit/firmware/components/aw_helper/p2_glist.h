/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the peers' game lists (Rudger's sbhelper.py at d1e8b425a: Links._on_games_q h:2923,
 * _on_games h:2935, the request in _on_info h:2912, peer_games h:1847, _no_list h:1855, _note_lists h:1862,
 * sends_list h:1875, list_due h:1880, end_wait h:1885, no_games h:1890, out_why h:1901).
 *
 * A helper says the generation of its console's game list in INFO; a peer that has another asks for the list
 * (D_GAMES_Q 9, one byte: the generation) and gets it in pages of 40 rows (D_GAMES 10). Pure C99, no malloc, no
 * socket: the caller sends what these functions say and hands in what arrives. Times in microseconds.
 *
 * Where the helper keeps a dictionary a peer, this keeps ONE table of games for all peers, lent by the caller,
 * with a bit a peer for "in its list" and one for "in the list that is arriving". Differences that follow:
 *   - a game's title is the first one a peer said for that id, for every peer (the helper: each peer's own);
 *   - a page that comes twice for one start with other rows leaves the first rows in the arriving list;
 *   - a list is taken in at most P2_GL_PARTS pages with different starts (the helper: any number);
 *   - when the table is full a game is left out of that peer's list and counted in `left_out`.
 *
 * The table need not be the wire's longest from the start: the caller asks p2_glist_need before
 * it hands a D_GAMES in and lends a longer array with p2_glist_lend when that says more than it lent. While it
 * does, nothing is left out under P2_GL_GAMES rows and every answer is the one a table of P2_GL_GAMES gives. */
#ifndef P2_GLIST_H
#define P2_GLIST_H

#include <stddef.h>
#include <stdint.h>
#include "p2_links.h"

#define P2_GL_ROWS      40          /* GAMES_ROWS: rows a D_GAMES datagram */
#define P2_GL_TITLE     24          /* TITLE_MAX */
#define P2_GL_PARTS     16
/* The table to lend. The helper has no ceiling: Links._on_games (h:2935-2955) keeps every row a peer sends, the
 * wire's total is 16 bits, and a helper's folder list (Shelf.listing, h:11757) is as long as its folder. 278 is the
 * longest list a card can say (P2_GAMES_LIST_MAX), so all peers together may list that many different games;
 * one more is left out of that peer's list and counted in `left_out`. 278 x 40 B = 11,120 B. */
#define P2_GL_GAMES     278
#define P2_GL_ASK_US    3000000u    /* GAMES_ASK_S */
#define P2_GL_ANSWER_US 1000000u    /* GAMES_ANSWER_S */
#define P2_GL_WAIT_US   10000000u   /* LIST_WAIT_S */
#define P2_GL_PAGE_MAX  (6 + P2_GL_ROWS * (5 + P2_GL_TITLE))
#define P2_GL_SELF      P2_MAX_PEERS /* "who" of ourselves in the calls about a list that is waited for */

#define P2_GL_X_SENDS_LIST 0x10     /* INFO's X_SENDS_LIST: a menu that says its list, an empty one too */
#define P2_GL_X_NO_CARD    0x20     /* X_NO_CARD: that menu's card did not answer */
enum { P2_GL_OUT_NONE = 1, P2_GL_OUT_CARD, P2_GL_OUT_UNREAD };     /* OUT_* (h:575) */

typedef struct {
    uint32_t id;
    uint32_t has;                   /* a bit a peer row: in its list */
    uint32_t part;                  /* ... in the list of it that is arriving */
    uint8_t  title_len, title[P2_GL_TITLE];
} p2_gl_game_t;

typedef struct {
    uint8_t  listed;                /* Peer.games is not None */
    uint8_t  has_have, have;        /* Peer.games_have */
    uint8_t  has_part, part_gen;    /* Peer.games_part["gen"] */
    uint8_t  n_parts;
    uint8_t  has_asked, has_answered;
    uint8_t  part_short;            /* a row of the list that is arriving found no room */
    uint8_t  lacks, again;          /* its list stands without such rows; it is to be asked again (p2_glist_again) */
    uint16_t n;                     /* len(Peer.games) */
    struct { uint16_t start; uint8_t n; } parts[P2_GL_PARTS];
    uint64_t asked, answered;       /* Peer.games_asked, games_answered */
} p2_gl_peer_t;

/* What the calls about a waited-for list need to know of a helper, ours or a peer's. */
typedef struct {
    uint8_t known;                  /* a peer: there is one (Links.peers has it); ours: 1 */
    uint8_t here;                   /* its console is on its call (L_PRESENT; ours: Links.present) */
    uint8_t game;                   /* a disc is in (Peer.game, local["game"] not 0) */
    uint8_t plain;                  /* a peer: INFO's L_PLAIN; ours: games_source() says plain */
    uint8_t own;                    /* ours: games_source()'s list has an entry */
    uint8_t xflags;                 /* a peer: INFO's last byte; ours: Links._menu_flags() */
} p2_gl_who_t;

typedef struct {
    p2_gl_game_t *games;
    uint16_t cap;
    p2_gl_peer_t peer[P2_MAX_PEERS];
    uint8_t  has_since[P2_MAX_PEERS + 1];   /* Links.listless: since when that console is on a menu with no list */
    uint64_t since[P2_MAX_PEERS + 1];
    uint32_t left_out;              /* rows that found no room in the table */
    uint32_t parts_over;            /* pages dropped for a seventeenth start */
} p2_glist_t;

void p2_glist_init(p2_glist_t *g, p2_gl_game_t *games, size_t cap);
#define P2_GLIST_GROWS 1
/* Other room for the table, more or less: the rows move to it and keep their places, so every list reads as
 * before. 0, or -1 and nothing changed when cap is under the highest row in use. The two arrays may be one array
 * with another length; rows past the old length need not be cleared by the caller. */
int p2_glist_lend(p2_glist_t *g, p2_gl_game_t *games, size_t cap);
/* The rows the table must have for this D_GAMES of slot to leave nothing out: the highest row in use, or the row
 * its last new game would take. More than the room lent: lend that much first (P2_GL_GAMES at most; past that
 * rows are left out as before). A body p2_glist_games would not take asks for nothing more. */
size_t p2_glist_need(const p2_glist_t *g, unsigned slot, const uint8_t *body, size_t n);
size_t p2_glist_rows(const p2_glist_t *g);     /* rows in use: different games listed or arriving */
/* Memory is back (a session ended): every peer whose list stands without rows that found no room is asked for
 * its list again at its next INFO, though its generation has not moved; the list stands until the answer is
 * whole. The number of peers newly marked. The helper has no such case: it leaves nothing out. */
unsigned p2_glist_again(p2_glist_t *g);
/* A row holds a new peer (the helper makes a Peer): nothing is known of its list. */
void p2_glist_peer_new(p2_glist_t *g, unsigned slot);

/* Its INFO was read (h:2912-2917). members: it has the lobby fields. Returns 1 when D_GAMES_Q is to be sent to
 * it now, with the one byte games_gen. */
int p2_glist_info(p2_glist_t *g, uint64_t now, unsigned slot, int members, uint8_t lflags, uint8_t games_gen);
/* Its D_GAMES_Q came. plain: we have no list now. Returns 1 when our list is to be sent to it now: p2_glist_page
 * for start 0, 40, ... while start < total (once for an empty list). */
int p2_glist_asked(p2_glist_t *g, uint64_t now, unsigned slot, int plain);
/* One D_GAMES body of a list of total rows: id(i) and title(i) give row i (title returns its length, 24 at
 * most, and bytes of 80 hex or more are sent as '?'). Returns the body's length. */
typedef struct {
    void *ctx;
    uint32_t (*id)(void *ctx, unsigned i);
    size_t (*title)(void *ctx, unsigned i, uint8_t title[P2_GL_TITLE]);
} p2_gl_src_t;
size_t p2_glist_page(const p2_gl_src_t *src, unsigned total, uint8_t gen, unsigned start, uint8_t out[P2_GL_PAGE_MAX]);
/* Its D_GAMES came. Returns 1 when that completed its list. */
int p2_glist_games(p2_glist_t *g, unsigned slot, const uint8_t *body, size_t n);

/* Links.peer_games: whether its list stands for what it can load (else only its disc does). */
int p2_glist_use(const p2_glist_t *g, unsigned slot, int members, uint8_t lflags, uint8_t games_gen, int game);
int p2_glist_has(const p2_glist_t *g, unsigned slot, uint32_t game);            /* game in Peer.games */
/* The games of its list, in the table's order: *it starts at 0; NULL at the end. */
const p2_gl_game_t *p2_glist_next(const p2_glist_t *g, unsigned slot, unsigned *it);
/* A title for game from the lists of the peers of mask (a bit a row), the lowest row first; 0: none. */
size_t p2_glist_title(const p2_glist_t *g, uint32_t mask, uint32_t game, uint8_t title[P2_GL_TITLE]);

/* Links._note_lists for one helper (who: its row, or P2_GL_SELF); call it for every row, known or not. */
void p2_glist_note(p2_glist_t *g, uint64_t now, unsigned who, const p2_gl_who_t *w);
int  p2_glist_no_list(const p2_glist_t *g, unsigned who, const p2_gl_who_t *w);                 /* _no_list */
int  p2_glist_sends_list(const p2_gl_who_t *w, unsigned who);                                   /* sends_list */
int  p2_glist_list_due(const p2_glist_t *g, uint64_t now, unsigned who, const p2_gl_who_t *w);  /* list_due */
void p2_glist_end_wait(p2_glist_t *g, uint64_t now, unsigned who, const p2_gl_who_t *w);        /* end_wait */
int  p2_glist_no_games(const p2_glist_t *g, uint64_t now, unsigned who, const p2_gl_who_t *w);  /* no_games */
int  p2_glist_out_why(const p2_glist_t *g, uint64_t now, unsigned who, const p2_gl_who_t *w);   /* out_why */

#endif
