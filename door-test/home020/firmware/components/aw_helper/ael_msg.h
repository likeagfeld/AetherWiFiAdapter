/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the lobby messages inside the frames of ael_link.h, as Rudger's helper (sbhelper.py,
 * VERSION 8) reads and writes them. Bodies only: the frame's type and seq are the caller's.
 *   console -> helper: HELLO, SET_NAME, MY_GAMES, ROOMS?, ROOM?, ROOM_DO
 *   helper -> console: WELCOME, OK, ERROR, ROOMS, ROOM
 * Each has a reader and a writer, so either end can be built or simulated. A reader of a console's message returns
 * 0 or the AEL_E_ code the helper answers with; a reader of a helper's answer returns 0 or -1. A writer returns the
 * body's length, 0 when it does not fit (cap, or a field over its limit). Numbers are big-endian on the wire.
 * Not here (later slices): POLL/STATE, TITLE, GAMES/PICK, LOAD/LOADING, START/GO, SAVE, BYE, the lockstep stream. */
#ifndef AEL_MSG_H
#define AEL_MSG_H

#include <stddef.h>
#include <stdint.h>

#define AEL_HELPER_VERSION     8
#define AEL_MIN_SATURN_VERSION 1
#define AEL_LOBBY_SATURN_VERSION  5     /* WELCOME may carry a pending start */
#define AEL_STATUS_SATURN_VERSION 6     /* ROOM rows carry the status byte */

enum { AEL_T_HELLO = 0x01, AEL_T_WELCOME = 0x02, AEL_T_BYE = 0x03, AEL_T_SET_NAME = 0x10, AEL_T_MY_GAME = 0x11,
       AEL_T_POLL = 0x12, AEL_T_STATE = 0x13, AEL_T_TITLE_Q = 0x14, AEL_T_TITLE = 0x15, AEL_T_GAMES_Q = 0x16,
       AEL_T_GAMES = 0x17, AEL_T_PICK = 0x18, AEL_T_MY_GAMES = 0x19, AEL_T_LOADING = 0x1A, AEL_T_FIND = 0x20,
       AEL_T_CANCEL_FIND = 0x21, AEL_T_DROP = 0x22, AEL_T_READY = 0x30, AEL_T_UNREADY = 0x31, AEL_T_START = 0x32,
       AEL_T_GO = 0x33, AEL_T_GO_ACK = 0x34, AEL_T_ASK = 0x35, AEL_T_ANSWER = 0x36, AEL_T_ONLINE = 0x37,
       AEL_T_LOAD = 0x38, AEL_T_ROOMS_Q = 0x40, AEL_T_ROOMS = 0x41, AEL_T_ROOM_Q = 0x42, AEL_T_ROOM = 0x43,
       AEL_T_ROOM_DO = 0x44, AEL_T_SAVE_PUT = 0x45, AEL_T_SAVE_Q = 0x46, AEL_T_SAVE = 0x47, AEL_T_LT_GO = 0x50,
       AEL_T_PAD = 0x60, AEL_T_OK = 0x7E, AEL_T_ERROR = 0x7F };

enum { AEL_E_VERSION = 1, AEL_E_BAD_NAME = 2, AEL_E_NEED_HELLO = 3, AEL_E_BAD_BODY = 4, AEL_E_STORE = 5,
       AEL_E_NO_PEER = 6, AEL_E_NO_LINKS = 7, AEL_E_FULL = 8, AEL_E_OTHER_GAME = 9, AEL_E_BUSY = 10,
       AEL_E_NO_MATCH = 11, AEL_E_LAUNCH = 12, AEL_E_NOT_PARTNER = 13, AEL_E_NOT_PLAYABLE = 14, AEL_E_NOT_HOST = 15,
       AEL_E_NO_ROOM = 16, AEL_E_PRIVATE = 17, AEL_E_PLAYING = 18, AEL_E_NO_GAME = 19, AEL_E_NOBODY = 20,
       AEL_E_SEAT = 21, AEL_E_STARTING = 22, AEL_E_NOT_IN_GAME = 23, AEL_E_PORT_OFF = 24, AEL_E_RESTARTED = 27,
       AEL_E_DISC = 28, AEL_E_OLD_HELPER = 29,
       AEL_E_NOT_LINKED = 30, AEL_E_NOT_READY = 31, AEL_E_TOO_MANY = 32 };

#define AEL_CAP_NAME        0x00000001u
#define AEL_CAP_GAME        0x00000002u
#define AEL_CAP_PEERS       0x00000004u
#define AEL_CAP_PLAY        0x00000008u
#define AEL_CAP_GAMES       0x00000010u
#define AEL_CAP_LAUNCH      0x00000020u
#define AEL_CAP_LOBBY       0x00000040u
#define AEL_CAP_MENU        0x00000080u
#define AEL_CAP_LOADS_DISCS 0x00000100u
#define AEL_CAP_ROOMS       0x00000200u
#define AEL_CAP_LOBBY_DISC  0x00000400u
#define AEL_CAP_SAVE        0x00000800u
#define AEL_CAP_LINKTEST    0x00001000u
#define AEL_CAP_MENU_RETURN 0x00002000u
#define AEL_CAP_PINGS       0x00004000u
#define AEL_CAP_DEBUG       0x00010000u
#define AEL_CAP_KEEP_LINE   0x00020000u
#define AEL_CAP_UNATTENDED  0x00040000u
#define AEL_CAP_ROSTER      0x00080000u
#define AEL_CAP_ROOM_STATUS 0x00200000u
#define AEL_CAP_DISC_REPORT 0x00400000u

#define AEL_NAME_MAX  12
#define AEL_TITLE_MAX 24
#define AEL_NEWS_MAX  40

/* A console's text as the helper keeps it (its _ascii, not its _shown for peers' text): a byte of 80 hex or more
 * becomes '?' (its ASCII decode with "replace", then its ASCII encode). upper: a-z to A-Z as well (MY_GAMES
 * titles). In place. */
void ael_text_ascii(uint8_t *s, size_t n, int upper);

/* ---- HELLO: ver u8, caps u32, game u32, title len+bytes (24 at most), then disc id u32 and build id u32 when the
 * disc sends them (fewer than 8 bytes there: none). The helper checks: 5 bytes, then the version, then the rest. */
typedef struct {
    uint8_t  ver;
    uint32_t caps, game;
    uint8_t  title_len, title[AEL_TITLE_MAX];   /* as sent; ael_text_ascii() gives the helper's copy */
    uint8_t  has_disc;
    uint32_t disc, build;                       /* 0, 0 without has_disc */
} ael_hello_t;

int    ael_hello_parse(const uint8_t *body, size_t n, ael_hello_t *h);  /* 0, AEL_E_BAD_BODY, AEL_E_VERSION (its
                                                                           ERROR's arg is AEL_HELPER_VERSION) */
size_t ael_hello_build(const ael_hello_t *h, uint8_t *out, size_t cap);

/* ---- WELCOME: ver u8, caps u32, name len+bytes, was u32 (the game relayed when the console re-attached), then,
 * only to a version 5+ console with a start pending, game u32 and the partner's name len+bytes. */
typedef struct {
    uint8_t  ver;
    uint32_t caps;
    uint8_t  name_len, name[AEL_NAME_MAX];
    uint32_t was;
    uint8_t  has_pending;
    uint32_t pend_game;
    uint8_t  pend_len, pend_name[AEL_NAME_MAX];
} ael_welcome_t;

size_t ael_welcome_build(const ael_welcome_t *w, uint8_t *out, size_t cap);
int    ael_welcome_parse(const uint8_t *body, size_t n, ael_welcome_t *w);

/* ---- SET_NAME: name len+bytes. The helper strips white space at both ends (Python's: 09-0D, 1C-1F, 20), then
 * wants 1 to 12 of A-Z 0-9 space . ! ? _ -. name gets the stripped name. 0 or AEL_E_BAD_NAME. */
int    ael_name_parse(const uint8_t *body, size_t n, uint8_t name[AEL_NAME_MAX], uint8_t *len);
size_t ael_name_build(const uint8_t *name, size_t len, uint8_t *out, size_t cap);

/* ---- MY_GAMES: gen, flags, total, start, n, then n of: id u32, title len+bytes. One page of the card's list.
 * With AEL_MYG_UNREAD or AEL_MYG_CLEAR set the helper reads nothing more (has_list 0). The helper's OK arg is the
 * count it holds of this gen so far (255 at most): that sum, and the list itself, are the caller's. */
#define AEL_MYG_CLEAR  0x01
#define AEL_MYG_UNREAD 0x02

typedef struct {
    uint8_t        gen, flags, total, start, n;
    uint8_t        has_list;
    const uint8_t *at, *end;            /* ael_mygames_next()'s place in the body */
    uint8_t        left;
} ael_mygames_t;

typedef struct {
    uint32_t id;
    uint8_t  title_len, title[AEL_TITLE_MAX];   /* as sent; the helper keeps ael_text_ascii(.., upper) */
} ael_game_t;

int    ael_mygames_parse(const uint8_t *body, size_t n, ael_mygames_t *m);     /* 0 or AEL_E_BAD_BODY */
int    ael_mygames_next(ael_mygames_t *m, ael_game_t *g);                      /* 1: *g is the next entry; 0: done */
size_t ael_mygames_build(const ael_mygames_t *hdr, const ael_game_t *g, uint8_t *out, size_t cap);   /* hdr->n entries */

/* ---- ROOMS? and ROOM?: the first row wanted (no body: 0). */
uint8_t ael_ask_parse(const uint8_t *body, size_t n);
size_t  ael_ask_build(uint8_t start, uint8_t *out, size_t cap);

/* ---- ROOM_DO: op u8, a u8, b u32, then for JOIN, GAME, ANSWER, SWITCH and DISC the card's disc report (69 bytes:
 * status u8, game u32, the 64-byte stamp) when 69 or more bytes follow. AEL_E_BAD_BODY: under 6 bytes, an op the
 * helper does not know, or DISC without its report. What an op may do in the room is not judged here. */
enum { AEL_RO_CREATE = 1, AEL_RO_JOIN = 2, AEL_RO_LEAVE = 3, AEL_RO_INVITE = 4, AEL_RO_ANSWER = 5, AEL_RO_GAME = 6,
       AEL_RO_PRIVATE = 7, AEL_RO_SEAT = 8, AEL_RO_REQUEST = 9, AEL_RO_GRANT = 10, AEL_RO_START = 11,
       AEL_RO_DECIDE = 12, AEL_RO_END = 13, AEL_RO_KICK = 14, AEL_RO_SWITCH = 15, AEL_RO_DELAY = 16,
       AEL_RO_WAIT = 17, AEL_RO_UNWAIT = 18, AEL_RO_READY = 19, AEL_RO_UNREADY = 20, AEL_RO_DISC = 22,
       AEL_RO_PINGS = 23 };
#define AEL_DISC_REPORT 69
#define AEL_SEAT_NONE    0xFF
#define AEL_SEAT_INVITED 0xFE

typedef struct {
    uint8_t        op, a;
    uint32_t       b;
    const uint8_t *report;              /* AEL_DISC_REPORT bytes inside the body, or NULL */
} ael_roomdo_t;

int    ael_roomdo_parse(const uint8_t *body, size_t n, ael_roomdo_t *d);
size_t ael_roomdo_build(const ael_roomdo_t *d, uint8_t *out, size_t cap);

/* ---- OK: 0, arg.  ERROR: code, arg. */
size_t ael_reply_build(uint8_t a, uint8_t b, uint8_t *out, size_t cap);
int    ael_reply_parse(const uint8_t *body, size_t n, uint8_t *a, uint8_t *b);

/* ---- ROOMS: gen, rooms in all (255 at most), start, n, then n rows: handle, flags, game u32, seats, taken,
 * members, host (peer idx, FF unknown), the members' peer idx count+bytes, the host's name len+bytes.
 * A page takes rows from start while the body stays within AEL_MAX_BODY. */
#define AEL_RF_PRIVATE 0x01
#define AEL_RF_PLAYING 0x02
#define AEL_RF_MINE    0x04
#define AEL_RF_HOST    0x08
#define AEL_RF_INVITED 0x10
#define AEL_ROOM_MEMBERS 16

typedef struct {
    uint8_t  handle, flags;
    uint32_t game;
    uint8_t  seats, taken, members, host;
    uint8_t  n_idx, idx[AEL_ROOM_MEMBERS];
    uint8_t  name_len, name[AEL_NAME_MAX];
} ael_rooms_row_t;

typedef struct {
    uint8_t        gen, total, start, n;
    const uint8_t *at, *end;
    uint8_t        left;
} ael_rooms_page_t;

size_t ael_rooms_row_build(const ael_rooms_row_t *row, uint8_t *out, size_t cap);     /* one row's bytes */
size_t ael_rooms_build(uint8_t gen, const ael_rooms_row_t *rows, size_t n_rows, uint8_t start, uint8_t *out, size_t cap);
int    ael_rooms_parse(const uint8_t *body, size_t n, ael_rooms_page_t *p);
int    ael_rooms_next(ael_rooms_page_t *p, ael_rooms_row_t *row);       /* 1: a row; 0: done */

/* ---- ROOM: gen, the head (handle, flags, game u32, seats, my seat, host idx, note), rows in all, start, n, the
 * rows (idx, seat, flags, seat asked for, [status: only to a version 6+ console], name len+bytes), then the tail.
 * The tail on a page after the first is phase, used. On the first page it goes on: news seq, news len+bytes, next
 * host idx, delay mode; then, when the room has a wait line or a Ready or the console reads pings, the member
 * rows' places in the line (count+bytes); then, for a console that reads pings, the pings (count + u16 each), the
 * Ready count, its u16 mask and the ms left of the start's countdown (u16).
 * A page holds 6 rows at most, fewer when the tail leaves less room (never none). */
enum { AEL_TAIL_SHORT = 0, AEL_TAIL_NEWS = 1, AEL_TAIL_LINE = 2, AEL_TAIL_PINGS = 3 };
#define AEL_ROOM_PAGE  6
#define AEL_ROOM_PINGS 12

typedef struct {
    uint8_t idx, seat, flags, req;
    uint8_t status;                     /* 0 when the rows carry none */
    uint8_t name_len, name[AEL_NAME_MAX];
} ael_member_t;

typedef struct {
    uint8_t  gen, handle, flags;
    uint32_t game;
    uint8_t  seats, my_seat, host, note;
    uint8_t  tail;                      /* AEL_TAIL_*: how far the tail goes (a writer: on the first page) */
    uint8_t  phase, used;
    uint8_t  news_seq, news_len, news[AEL_NEWS_MAX];
    uint8_t  next, dmode;
    uint8_t  n_line, line[AEL_ROOM_MEMBERS];
    uint8_t  n_ping;
    uint16_t ping[AEL_ROOM_PINGS];
    uint8_t  n_ready;
    uint16_t ready_mask, start_ms;
} ael_room_t;

typedef struct {
    uint8_t        total, start, n;
    uint8_t        has_status;
    const uint8_t *at, *end;
    uint8_t        left;
} ael_room_page_t;

size_t ael_room_head_build(const ael_room_t *r, uint8_t *out, size_t cap);            /* the 10 bytes after gen */
size_t ael_member_build(const ael_member_t *m, int has_status, uint8_t *out, size_t cap);   /* one row's bytes */
size_t ael_room_tail_build(const ael_room_t *r, int level, uint8_t *out, size_t cap);       /* level: AEL_TAIL_* */
#define AEL_ROOM_TAIL_MAX (2 + 2 + AEL_NEWS_MAX + 2 + 1 + AEL_ROOM_MEMBERS + 1 + 2 * AEL_ROOM_PINGS + 5)
size_t ael_room_build(const ael_room_t *r, const ael_member_t *rows, size_t n_rows, int has_status, uint8_t start,
                      uint8_t *out, size_t cap);
int    ael_room_parse(const uint8_t *body, size_t n, int has_status, ael_room_t *r, ael_room_page_t *p);
int    ael_room_next(ael_room_page_t *p, ael_member_t *m);              /* 1: a row; 0: done */

#endif
