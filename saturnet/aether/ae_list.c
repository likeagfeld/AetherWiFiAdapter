/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: see ae_list.h. */
#include "ae_list.h"
#include "ae_dial.h"
#include <string.h>

static void note(ae_list_t *l, const char *why)
{
    size_t n = strlen(why);
    if (n > sizeof l->note - 1) n = sizeof l->note - 1;
    memcpy(l->note, why, n);
    l->note[n] = 0;
}

void ae_list_init(ae_list_t *l, const ae_st_info_t *stored)
{
    memset(l, 0, sizeof *l);
    if (stored) { l->version = stored->version; l->stored_when = stored->when; }
}

int ae_list_due(ae_list_t *l, uint32_t up_s, int network, int in_call)
{
    if (!network) return 0;
    if (!l->next_s) { l->next_s = up_s + AE_LIST_FIRST_S; if (!l->next_s) l->next_s = 1; }
    return !in_call && (int32_t)(up_s - l->next_s) >= 0;
}

static int done(ae_list_t *l, int last, uint32_t up_s, uint32_t wait_s, const char *why)
{
    l->last = (uint8_t)last;
    l->next_s = up_s + wait_s;
    if (!l->next_s) l->next_s = 1;
    note(l, why);
    return last;
}

int ae_list_take(ae_list_t *l, const ae_flash_t *f, const char *text, size_t n, uint32_t when, uint32_t up_s, char *scratch, size_t cap)
{
    int line;
    const char *why = ae_dial_check_file(text, n, scratch, cap, &line);
    uint64_t v;
    if (why) return done(l, AE_LIST_BAD, up_s, AE_LIST_RETRY_S, why);
    l->looked_s = up_s ? up_s : 1;
    v = ae_ini_version(text, n);
    if (l->version && l->version >= v) return done(l, AE_LIST_SAME, up_s, AE_LIST_EVERY_S, "");
    if (ae_store_save(f, AE_ST_LIST, text, (uint32_t)n, v, when)) return done(l, AE_LIST_NOT_SAVED, up_s, AE_LIST_RETRY_S, "the adapter's flash refused the new list");
    l->version = v;
    l->stored_when = when;
    return done(l, AE_LIST_NEW, up_s, AE_LIST_EVERY_S, "");
}

void ae_list_failed(ae_list_t *l, uint32_t up_s, const char *why)
{
    done(l, AE_LIST_NO_ANSWER, up_s, AE_LIST_RETRY_S, why);
}

const char *ae_list_text(int last)
{
    static const char *const t[] = {"not asked yet since the adapter started", "asked: nothing newer", "asked: a newer list was stored",
                                    "asked: the answer was not his list", "asked: no answer", "asked: the new list could not be stored"};
    return last >= 0 && last <= AE_LIST_NOT_SAVED ? t[last] : "unknown";
}
