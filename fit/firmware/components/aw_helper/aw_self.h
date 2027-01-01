/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: the firmware looks for its own next version. The parts that need no chip: asking for the
 * small signed file and the image over a connection handed in, dropping everything the moment the Saturn wants the
 * adapter, and when to look. What a file must be to count is ae_upd's (signature, board, higher version, not failed
 * before); what an image must be is aw_update's; here the whole file must also have the signed length, SHA-256 and
 * version. Only the slot that is not running is ever written. Plain C, tested on the PC (tests/test_self.c). */
#ifndef AW_SELF_H
#define AW_SELF_H
#include <stddef.h>
#include <stdint.h>
#include "ae_upd.h"
#include "aw_sha256.h"
#include "aw_update.h"

#define AW_SELF_FILE_MAX 1536           /* the signed file, whole */
#define AW_SELF_HEAD_MAX 4096u          /* a server's header lines, all together */
#define AW_SELF_CONNECT_MS 15000u
#define AW_SELF_SILENT_MS 15000u        /* no byte for this long: the connection is given up */
#define AW_SELF_WHOLE_MS 600000u

/* What a look came to: ae_upd's own answers (AE_UPD_NOT_NEWER and so on), or one of these. */
enum {
    AW_SELF_INSTALLED = 64,     /* it is in the other slot and starts at the next restart */
    AW_SELF_DROPPED,            /* the Saturn wants the adapter, or the owner sends a file by hand */
    AW_SELF_NO_ROOM,            /* not enough free memory now */
    AW_SELF_NO_NET,             /* the server was not reached */
    AW_SELF_NO_TRUST,           /* the server's certificate is not one we take */
    AW_SELF_ANSWER,             /* reached, but not the answer asked for (a missing file, another length) */
    AW_SELF_CUT,                /* the connection ended or went silent in the middle */
    AW_SELF_BAD_FILE,           /* the signed file cannot be read */
    AW_SELF_BAD_IMAGE,          /* the image is not the one that was signed */
    AW_SELF_FLASH,              /* the flash or the store refused */
    AW_SELF_THERE,              /* a new version is out; this layout does not install it by itself (aw_layout.h) */
    AW_SELF_NONE,               /* the server has no signed file: nothing was published yet */
    AW_SELF_READY               /* a new version is out; its image is fetched once the Saturn is quiet, or asks for it */
};

typedef struct {
    void *c;
    /* One secure connection at a time. connect and read come back within about 250 ms, so that a drop is quick. */
    int (*connect)(void *c, const char *host);              /* 1 up, 0 not yet (call again), -1 failed, -2 certificate refused */
    int (*send)(void *c, const char *d, size_t n);          /* 1: all of it went */
    int (*read)(void *c, uint8_t *d, size_t cap);           /* bytes; 0 none yet; -1 it ended */
    void (*close)(void *c);                                 /* also of one that never came up */
    int (*stop)(void *c);                                   /* 1: drop it now (a call, an upload by hand; while the image comes in unasked: any word of the Saturn) */
    int (*room)(void *c);                                   /* 1: enough memory for a connection */
    uint32_t (*now)(void *c);                               /* ms */
    ae_sig_fn sig;
    int (*save)(void *c, const ae_upd_state_t *s);          /* 0: kept */
    aw_update_ops_t flash;                                  /* the slot that is not running */
    int (*found)(void *c, const char *version);             /* 1: fetch it now. NULL: always */
    void (*part)(void *c, uint32_t got, uint32_t size);     /* of the image. NULL: nobody asks */
} aw_self_port_t;

typedef struct {
    const aw_self_port_t *p;
    ae_upd_state_t *st;
    ae_channel_t ch;
    aw_update_t up;
    aw_sha256_t sha;
    int why;                            /* the reason a flash step was refused for */
    uint32_t t0, heard;
    /* the answer being read */
    uint32_t head, length, got;
    uint8_t in_body, has_length, status_ok, line_n, line_long;
    char line[64];
    char req[384];
    uint8_t buf[1024];
    uint8_t missing;            /* the answer was a 404 */
    char *to;                   /* where a small text goes */
    char file[AW_SELF_FILE_MAX + 1];
} aw_self_t;                            /* taken from the heap for the look, given back after it */

/* One look, start to end, in the caller's own task. now->in_call is asked of p->stop. Returns what it came to; only
 * AW_SELF_INSTALLED changed what starts next. */
int aw_self_run(aw_self_t *w, const aw_self_port_t *p, const ae_upd_now_t *now, ae_upd_state_t *st);
/* The same connection for other signed files (aw_back.h): a fresh w, then one address at a time. 0, or why not. */
void aw_self_begin(aw_self_t *w, const aw_self_port_t *p);
int aw_self_get(aw_self_t *w, const char *url, uint32_t want, uint32_t most, int (*sink)(aw_self_t *, const uint8_t *, size_t));
int aw_self_get_text(aw_self_t *w, const char *url, char *to, uint32_t most);      /* w->got: its bytes */
const char *aw_self_text(int result);   /* for the page, a short plain line */
int aw_self_worked(int result);         /* the look itself was answered: the next one is hours away */

/* ---- when to look */
#define AW_SELF_QUIET_MS 60000u         /* no call and nothing heard from the Saturn for this long */
#define AW_SELF_JOINED_MS 15000u        /* on the WiFi for this long */
typedef struct {
    uint8_t on;                         /* the owner's switch */
    uint8_t joined, confirmed;          /* on the WiFi; this firmware is past its own trial */
    uint8_t busy;                       /* a call is up or dialled, the helper holds memory, an upload is open */
    uint32_t heard;                     /* when the Saturn was last heard (ms), valid while any */
    uint8_t any;
    uint8_t known;                      /* a new version is out and not installed: the next look fetches it */
    uint8_t asked;                      /* the Saturn wants it now */
} aw_self_in_t;
typedef struct {
    uint32_t due, busy_ms;
    uint8_t made, joined, want, running, installed;
} aw_self_when_t;
enum { AW_SELF_WAIT = 0, AW_SELF_LOOK };     /* an installed version starts at the next power-on, or when the Saturn asks (aw_offer.h) */
int aw_self_tick(aw_self_when_t *w, uint32_t now, const aw_self_in_t *in);  /* about once a second */
void aw_self_want(aw_self_when_t *w);                                       /* "Check now" */
void aw_self_done(aw_self_when_t *w, uint32_t now, int result);
int aw_self_quiet(const aw_self_when_t *w, uint32_t now, const aw_self_in_t *in);

#endif
