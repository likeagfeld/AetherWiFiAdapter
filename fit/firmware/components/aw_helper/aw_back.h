/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: the way back to BlueRetro as the console's disc asks for it (AT%I?, AT%B: aw_modem.c has the lines). Which
 * BlueRetro there is to go back to, one version made ready, and only then the restart. No chip, no clock, and no word here about
 * what starts next: that is the Door's alone, asked for by the caller when aw_back_turn says AW_BACK_GO.
 * An adapter without a Door has no way back that a power cut could not spoil: AW_BACK_LOCKED, and nothing is ever begun. */
#ifndef AW_BACK_H
#define AW_BACK_H
#include <stddef.h>
#include <stdint.h>
#include "aw_self.h"

#define AW_BACK_ROWS 11                 /* the disc's page has 12 rows: the original and these, in the list's order, newest first */
#define AW_BACK_LIST_MAX 1536u          /* the signed list, whole: 11 rows and its head */
#define AW_BACK_SIZE_MAX 0x100000u      /* the slot BlueRetro's own table gives a version */

/* The signed list (text, every line ends with LF):
 *   aether-blueretro-list 1
 *   board = hw1-4mb
 *   url = https://.../                 a version's file is there under <version>.bin
 *   row = v25.04 596672 <64 hex digits: SHA-256>
 *   sig = <hex: signature over every byte before this line, one of the update's two keys>
 * Its first line is not the update list's, so neither can stand in for the other. Unknown keys are left alone. */
typedef struct { char version[16]; uint32_t size; uint8_t sha256[32]; } aw_back_row_t;
typedef struct {
    char url[128];
    aw_back_row_t row[AW_BACK_ROWS];
    uint8_t n;
    size_t signed_len, sig_len;
    uint8_t sig[80];
} aw_back_list_t;
const char *aw_back_list_parse(aw_back_list_t *l, const char *text, size_t n);     /* NULL: read; else a short reason */

enum { AW_BACK_IDLE = 0, AW_BACK_UNSEEN, AW_BACK_LOCKED, AW_BACK_NO_LIST };         /* AT%B?'s state */
enum { AW_BACK_NONE = 0, AW_BACK_RUNS, AW_BACK_READY, AW_BACK_FAILED };             /* the version that was asked for */
enum { AW_BACK_NOTHING = 0, AW_BACK_LOOK, AW_BACK_FETCH, AW_BACK_CHECK, AW_BACK_GO };              /* aw_back_turn: what to do now */

typedef struct aw_back {
    const char *version;                /* this firmware's */
    char layout;                        /* 'B' beside BlueRetro, 'C' two slots, '?' */
    char orig[16];                      /* the original's version, still inside; "": none that can be started */
    volatile uint8_t wifi;              /* 0 not set up, 1 joining, 2 joined, 3 failed */
    aw_back_list_t *volatile list;      /* NULL: not read. Given and taken by the network side only */
    volatile uint8_t state;             /* AW_BACK_IDLE and so on */
    volatile uint8_t is, percent, why;  /* AW_BACK_NONE and so on */
    volatile uint8_t pick;              /* the number it is about, from 1 */
    volatile uint8_t ask_list, ask_pick;                /* the console's; the network side clears them */
    volatile uint8_t ask_go;            /* AT%B=R was taken: 1, and 2 a turn later, when its OK is out. Until it is over none of these lines is
                                         * answered: the disc takes any answer after the OK for "it did not work" (tool.h, TA_CHECK) */
    volatile uint8_t busy, drop;        /* network side: a look or a fetch was given out and is not over; and is not wanted any more */
} aw_back_t;

void aw_back_init(aw_back_t *b, const char *version, char layout, const char *orig);
/* ---- console side: one line, upper case. The answer, AW_BACK_SAY bytes at most, piece by piece to say; 0: not one of these lines */
#define AW_BACK_SAY 360u
typedef void (*aw_back_say_t)(void *o, const char *s);
int aw_back_line(aw_back_t *b, const char *line, int call, aw_back_say_t say, void *o);
/* ---- network side, one thread, about once a second. call: a call is up or dialled: what was asked for is forgotten.
 * free_: the caller may take a list back that was handed in and is no longer shown (NULL: nothing to free). */
int  aw_back_turn(aw_back_t *b, int call, aw_back_list_t **free_);
int  aw_back_wanted(const aw_back_t *b);                                /* 0: a look or a fetch that runs shall end */
int  aw_back_listed(aw_back_t *b, aw_back_list_t *l, int result);      /* the look is over. 1: l is kept from now on; 0: the caller frees it */
void aw_back_part(aw_back_t *b, uint32_t got, uint32_t size);
void aw_back_done(aw_back_t *b, int result);                           /* a fetch or a check is over, 0: whole; or a go that did not work */
const aw_back_row_t *aw_back_row(const aw_back_t *b);                  /* the row to fetch */

/* The two fetches, in the caller's own task, over the look's own port. w: as for aw_self_run. */
int aw_back_look(aw_self_t *w, const aw_self_port_t *p, const char *url, char *text, aw_back_list_t *l);   /* text: AW_BACK_LIST_MAX bytes. 0, or why */
int aw_back_fetch(aw_self_t *w, const aw_self_port_t *p, const char *base, const aw_back_row_t *row);      /* 0, or why; p->flash: its place, set_boot is never called */
#endif
