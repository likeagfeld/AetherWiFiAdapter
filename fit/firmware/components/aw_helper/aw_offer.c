/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: see aw_offer.h. */
#include "aw_offer.h"
#include <string.h>

static void name(aw_offer_t *o, const char *version)
{
    size_t n = strlen(version);

    o->ver[0] = 0;
    if (n < sizeof(o->ver) && strspn(version, "0123456789.") == n) {
        memcpy(o->ver, version, n + 1);
    }
}

int aw_offer_found(aw_offer_t *o, const char *version, int quiet)
{
    name(o, version);
    o->known = 1;
    o->percent = 0;
    return o->asked || quiet;
}

void aw_offer_there(aw_offer_t *o, const char *version)
{
    name(o, version);
    o->only = 1;
}

const char *aw_offer_newer(const aw_offer_t *o) { return o->only || (o->known && !o->installed) ? o->ver : ""; }

void aw_offer_part(aw_offer_t *o, uint32_t got, uint32_t size)
{
    uint32_t p = size ? (uint32_t)((uint64_t)got * 100u / size) : 0;

    o->percent = (uint8_t)(p > 99 ? 99 : p);
}

void aw_offer_done(aw_offer_t *o, int r)
{
    uint8_t asked = o->asked;

    if (asked && r == AW_SELF_DROPPED) {
        return;                         /* what ran unasked made way for the wish itself (a dial has ended the wish: aw_offer_turn) */
    }
    if (r == AW_SELF_INSTALLED) {
        o->installed = 1;
    } else if (aw_self_worked(r) && r != AW_SELF_READY) {
        o->known = 0;                   /* nothing (more) to install from there */
        o->only = o->only && r == AW_SELF_THERE;
    }
    if (asked) {
        o->failed = (uint8_t)(r == AW_SELF_INSTALLED ? 0 : r);
    }
    o->asked = 0;
}

int aw_offer_turn(aw_offer_t *o, aw_modem_t *m, int on, int call)
{
    uint8_t is, ask = m->upd_ask;

    if (call) {                         /* a dial takes the wish back: that is no failure, it is offered again */
        o->asked = 0;
    }
    if (ask == 1 && !call && o->known && !o->installed) {
        o->asked = 1;
        o->failed = 0;
        o->percent = 0;
    }
    is = !on && !o->asked ? AW_MODEM_U_NONE : o->installed ? AW_MODEM_U_DONE : o->asked ? AW_MODEM_U_RUNS :
         o->failed ? AW_MODEM_U_FAILED : o->known ? AW_MODEM_U_READY : AW_MODEM_U_NONE;
    if (is != AW_MODEM_U_NONE && !o->ver[0]) {
        is = AW_MODEM_U_NONE;
    }
    if (strcmp(m->upd_ver, o->ver)) {
        m->upd = AW_MODEM_U_NONE;
        __sync_synchronize();
        memcpy(m->upd_ver, o->ver, sizeof(m->upd_ver));
        __sync_synchronize();
    }
    m->upd_n = is == AW_MODEM_U_FAILED ? o->failed : o->percent;
    m->upd = is;
    if (ask) {
        __sync_synchronize();
        m->upd_ask = 0;                 /* after the state that answers it is there */
    }
    return ask == 2 && o->installed && !call;
}

int aw_trial_second(aw_trial_t *t, int up, int call)
{
    if (!t->on || !up) {
        return 0;
    }
    t->good_s += t->good_s < AW_TRIAL_GOOD_S;
    return t->good_s >= AW_TRIAL_GOOD_S && !call;
}

int aw_trial_dial(aw_trial_t *t, int home, int page, uint32_t frames, int stands, int32_t since_ms)
{
    if (!t->on || t->tried || !home || !page || frames == 0 || !stands) {
        return 0;
    }
    if (since_ms < AW_TRIAL_QUIET_MS) {
        return -1;
    }
    t->tried = 1;
    return 1;
}
