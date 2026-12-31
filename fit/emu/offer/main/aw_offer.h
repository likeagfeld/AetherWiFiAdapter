/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: the update as the Saturn is offered it (AT%U, aw_modem.h), and when a new version counts as good.
 * Joins the look (aw_self.h) with the modem's lines. No chip, no clock. */
#ifndef AW_OFFER_H
#define AW_OFFER_H
#include "aw_modem.h"
#include "aw_self.h"

typedef struct {
    char ver[16];               /* the version that is out; digits and dots, else it is never offered */
    uint8_t known, installed;
    volatile uint8_t asked;     /* the Saturn asked for this install */
    volatile uint8_t percent;
    uint8_t failed;             /* what the asked install came to; 0: it did not fail */
} aw_offer_t;

int  aw_offer_found(aw_offer_t *o, const char *version, int quiet); /* the look read it; 1: fetch it now */
void aw_offer_part(aw_offer_t *o, uint32_t got, uint32_t size);
void aw_offer_done(aw_offer_t *o, int result);                      /* aw_self_run's */
/* About once a second: the Saturn's wish is taken, the state is shown to it. on: the owner's switch. 1: restart now. */
int  aw_offer_turn(aw_offer_t *o, aw_modem_t *m, int on, int call);

/* ---- a new version's trial: until it counts as good, the boot loader goes back to the one before at the next start */
#define AW_TRIAL_GOOD_S 20u
typedef struct {
    uint8_t on, tried;
    uint32_t good_s;
} aw_trial_t;
int aw_trial_second(aw_trial_t *t, int up, int call);               /* up: page and WiFi. 1: write the note now */
int aw_trial_dial(aw_trial_t *t, int home, int page, uint32_t frames);  /* before a call is placed. 1: write it now; once only */
#endif
