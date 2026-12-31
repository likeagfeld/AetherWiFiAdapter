/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: the firmware's own update, the parts that need no chip: reading the channel file,
 * comparing versions, deciding whether to fetch now, and remembering a version that did not come up.
 * The signature check itself is the chip's (handed in as a function). Plain C, tested on the PC.
 * The updater is OFF while AE_CHANNEL_URL is empty (docs/PART1-DESIGN.md, open point 1). */
#ifndef AE_UPD_H
#define AE_UPD_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#ifndef AE_CHANNEL_URL
#define AE_CHANNEL_URL "" /* NOT DECIDED: where the channel file lives. Empty = no self-update. */
#endif
#define AE_UPD_PROJECT "aether-wifi-adapter"
#define AE_UPD_BOARD "hw1-4mb"      /* the pin map and flash size this firmware is for; another board's file is refused */
/* The project name stands for the flash layout. A firmware for another layout (one slot of ours beside a factory one, say) is
 * built with another name: then every firmware refuses the other kind, by hand as well (aw_update looks at the name in the
 * image), those given out before this rule included. */
#define AE_UPD_CHECK_S (6u * 3600u)
#define AE_UPD_RETRY_S (30u * 60u)
#define AE_UPD_CONFIRM_S 60u
#define AE_UPD_FAILED_MAX 4

/* The channel file (text, LF or CRLF):
 *   aether-adapter-channel 1
 *   version = saturnet-0.7.1+aether.3
 *   board = hw1-4mb
 *   project = aether-wifi-adapter
 *   size = 1250000
 *   sha256 = <64 hex digits>
 *   url = https://.../file.bin
 *   sig = <hex: signature over every byte before the line "sig = ">
 * Unknown keys are ignored (room to grow); a key twice, a missing key or anything malformed refuses the file. */
typedef struct {
    char version[32];
    char board[16];
    char project[32];
    uint32_t size;
    uint8_t sha256[32];
    char url[200];
    const char *signed_text; /* start of the text the signature covers (= the file) */
    size_t signed_len;       /* up to the start of the sig line */
    uint8_t sig[80];
    size_t sig_len;
} ae_channel_t;

/* 0 = read; otherwise a short reason. The text must stay valid while *c is used. */
const char *ae_channel_parse(ae_channel_t *c, const char *text, size_t n);

/* Versions look like "saturnet-0.7.1+aether.3": the number after the last "+aether." is ours and decides
 * (a missing one counts as 0), then the numbers before it, left to right. <0, 0, >0 like strcmp.
 * Two texts with no number at all compare equal. */
int ae_version_cmp(const char *a, const char *b);

/* What the adapter remembers between starts (kept in the store, kind AE_ST_UPD). */
typedef struct {
    uint32_t magic;                              /* AE_UPD_MAGIC */
    char failed[AE_UPD_FAILED_MAX][32];          /* versions that did not confirm, twice: not tried again */
    char once[32];                               /* the one that crashed once before it confirmed */
    char trying[32];                             /* set before the restart into a new version, cleared when it confirms */
} ae_upd_state_t;
#define AE_UPD_MAGIC 0x32445541u /* "AUD2" */

void ae_upd_state_init(ae_upd_state_t *s);
/* At every start, with the version now running. crashed: the chip restarted by itself (a crash, a watchdog), not by its
 * power. If a trial was noted and another version runs, the new one did not stay: after a crash it failed (noted the
 * first time, on the failed list the second time in a row); after a power-off it is simply offered again.
 * Returns 1 when the state changed (save it). */
int ae_upd_on_boot(ae_upd_state_t *s, const char *running, int crashed);
/* The running version is the one on trial and has stayed up: clears the note. Returns 1 when the state changed. */
int ae_upd_confirm(ae_upd_state_t *s, const char *running);
void ae_upd_note_trial(ae_upd_state_t *s, const char *version);

enum {
    AE_UPD_GO = 0,      /* fetch and install */
    AE_UPD_OFF,         /* no channel address in this firmware */
    AE_UPD_BUSY,        /* a call is up or was up in the last 30 s, or the modem is in use */
    AE_UPD_NOT_NEWER,
    AE_UPD_FAILED_BEFORE,
    AE_UPD_TOO_BIG,     /* does not fit the slot */
    AE_UPD_BAD_SIG,
    AE_UPD_BAD_URL,     /* not https, or blanks in it */
    AE_UPD_ON_TRIAL,    /* this firmware has not confirmed itself yet */
    AE_UPD_OTHER_BOARD,
    AE_UPD_OTHER_LAYOUT
};
typedef int (*ae_sig_fn)(void *ctx, const uint8_t *text, size_t n, const uint8_t *sig, size_t nsig); /* 1 = good */

typedef struct {
    const char *channel_url; /* AE_CHANNEL_URL */
    const char *running;     /* version now running */
    uint32_t slot_size;      /* 0: no slot this firmware may write; then a new version is only reported (aw_self.c) */
    int in_call;             /* a call is up, a number is being dialled, or the game talked to the modem in the last 30 s */
    int confirmed;           /* this firmware is past its own trial */
    const char *project;     /* the running firmware's own project name: its flash layout */
} ae_upd_now_t;

/* May the channel file be fetched at all right now? AE_UPD_GO, OFF, BUSY or ON_TRIAL. */
int ae_upd_may_check(const ae_upd_now_t *now);
/* With the channel file read: install it? verify may be NULL only in tests of the other rules. */
int ae_upd_decide(const ae_upd_now_t *now, const ae_channel_t *c, const ae_upd_state_t *s, ae_sig_fn verify, void *ctx);
const char *ae_upd_text(int why);

/* When to look next: seconds after the last try. */
uint32_t ae_upd_next_s(int last_try_worked);

#ifdef __cplusplus
}
#endif
#endif
