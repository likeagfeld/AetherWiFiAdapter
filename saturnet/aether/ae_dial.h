/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: the dial list. Built from eaudunord's netlink_config.ini (the stored or the
 * downloaded copy), the player's own lines in the same format, and the firmware's fixed entries; then
 * asked "what is this dialled number". Order and meaning follow netlink.py (read_config, check_number,
 * netlink_server); differences are named in docs/PART1-DESIGN.md. Plain C, tested on the PC. */
#ifndef AE_DIAL_H
#define AE_DIAL_H
#include <stddef.h>
#include <stdint.h>
#include "ae_ini.h"
#ifdef __cplusplus
extern "C" {
#endif

#define AE_DIAL_MAX 48
#define AE_DIAL_NOTES 24
#define AE_DIAL_POOL 6144
#define AE_HELPER_CODE "7926"   /* an Aether disc's dial: online/sb/sbc.h:10 in Aether */
#define AE_INI_MAX_BYTES 24576  /* a larger list is refused whole */

enum { AE_SRC_FILE = 1, AE_SRC_MINE = 2, AE_SRC_FIXED = 3 };
enum {
    AE_WHY_OK = 0,
    AE_WHY_LOOPBACK,   /* a service on a DreamPi itself (127.x, localhost): not for the adapter, quiet */
    AE_WHY_SAME_CODE,  /* one of the player's lines: eaudunord's file has that code, his wins */
    AE_WHY_HELPER_CODE,/* 7926 is the built-in helper route */
    AE_WHY_NO_HOST, AE_WHY_BAD_HOST, AE_WHY_BAD_PORT, AE_WHY_BAD_WAIT, AE_WHY_SECRET_LONG, AE_WHY_BAD_VALUE,
    AE_WHY_BAD_CODE,   /* a code that cannot be dialled (only 0-9 * # can) */
    AE_WHY_FULL
};

typedef struct {
    const char *code, *name, *host; /* name: the host when the file has no name key (netlink.py:1890) */
    const uint8_t *secret, *magic;  /* sign-in: sent only when secret_len > 0 and not transparent */
    uint16_t port, secret_len, magic_len;
    uint32_t wait_ms;               /* how long to wait for the sign-in answer */
    uint8_t src, transparent, fix_ppp, why; /* why != 0: listed, never dialled */
} ae_route_t;

typedef struct { const char *code; uint8_t src, why; } ae_note_t;

typedef struct {
    ae_route_t r[AE_DIAL_MAX];
    int n;
    ae_note_t note[AE_DIAL_NOTES]; /* lines that were left out, with the reason */
    int nnote;
    uint64_t version;              /* of eaudunord's file; 0 = no file */
    const char *mine_err;          /* the player's lines could not be read at all: why (they add nothing) */
    int mine_err_line;
    char pool[AE_DIAL_POOL];
    size_t used;
} ae_dial_t;

/* Working room every call below needs: AE_DIAL_SCRATCH(n) bytes for a text of n bytes (the longer of the two). */
#define AE_DIAL_SCRATCH(n) (sizeof(ae_ini_t) + (n) + 8)

/* May this text become the stored copy of eaudunord's file? NULL = yes. Otherwise a short reason (static text):
 * too long, not readable (*line says where), no version line, no usable server entry. */
const char *ae_dial_check_file(const char *text, size_t n, char *scratch, size_t cap, int *line);
/* The player's lines: NULL = can be stored. An entry that could never be dialled is said here, at once. Entries
 * his file overrides are no fault (the list page names them). */
const char *ae_dial_check_mine(const char *text, size_t n, char *scratch, size_t cap, int *line);

/* Fills *d. file may be NULL (nothing stored yet); mine may be NULL. Never fails: what cannot be used is listed
 * with its reason or noted; a text that cannot be read at all adds nothing. */
void ae_dial_build(ae_dial_t *d, const char *file, size_t nfile, const char *mine, size_t nmine, char *scratch, size_t cap);

/* The number netlink.py looks up for the text after ATD[T|P]: only 0-9 * # , are kept; with a comma, what follows
 * the first one, commas removed (netlink.py:1620-1631). Returns out. */
char *ae_dial_number(const char *dialled, char *out, size_t cap);

typedef enum {
    AE_R_NONE = 0, /* not in the list: SATURNET's own rules decide (waiting, address, matchmaking) */
    AE_R_SERVER,   /* *r: connect, sign in if it has a secret, then pass bytes */
    AE_R_HELPER,   /* the helper's door */
    AE_R_REFUSED   /* in the list but not usable here (*r says why): end the call at once */
} ae_kind_t;
ae_kind_t ae_dial_route(const ae_dial_t *d, const char *dialled, const ae_route_t **r);

const char *ae_dial_why_text(int why);
const char *ae_dial_src_text(int src);

#ifdef __cplusplus
}
#endif
#endif
