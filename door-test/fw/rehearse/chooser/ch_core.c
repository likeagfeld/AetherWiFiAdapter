/* SPDX-License-Identifier: GPL-3.0-only
 * The chooser: slot 2 of an adapter with our two-slot firmware, for the rehearsal only. It plays the bootloader of the BlueRetro in
 * its own file, and it is the way home that needs no wire, no Bluetooth and no WiFi. No hardware in here.
 *
 * Our bootloader starts a new program once on trial: it marks the entry "on trial", and if the next restart still finds that mark it
 * takes the other slot, our firmware. The chooser puts the entry back to "new" only when everything it checks was good, just before
 * it starts something. So each start is a trial again, and leaving the mark alone is the way home. */
#include "../../components/aedoor/dg_core.c"
#include "ch_core.h"

#define REAL_OD 0xD000u         /* the start entries of the adapter's own table */
#define NEW     0u              /* ESP_OTA_IMG_NEW and _PENDING_VERIFY: from 1 to 0 needs no erase */
#define TRIAL   1u

typedef struct { uint32_t next; int unsure, odd; } homes;
static int homes_read(const dg_ops *f, homes *h)
{
    int seen = 0;
    h->next = 0; h->unsure = 0; h->odd = 0;
    if (f->rd(DG_HOME, buf, sizeof buf)) return 1;
    for (uint32_t i = 0; i < WORDS; i++) {
        uint32_t w = buf[i];
        if (w == FREE) { seen = 1; continue; }
        if (seen || ((w >> 16) != 0xFFFF && (w & 0xFFFF))) { h->odd = 1; h->next = 0; h->unsure = 0; return 0; }    /* not ours, or an erase cut short */
        h->next = i + 1; h->unsure = (w >> 16) == 0xFFFF ? h->unsure + 1 : 0;
    }
    if (!seen) h->odd = 1;
    return 0;
}
static int hput(const dg_ops *f, uint32_t at, uint32_t w) { uint32_t b; return f->wr(at, &w, 4) || f->rd(at, &b, 4) || b != w; }
static int hwipe(const dg_ops *f, uint32_t at) { return f->er(at) || !blank(f, at); }

ch_go ch_start(const dg_ops *f, int (*mark)(uint32_t at), ch_info *i)
{
    entry e[2], b[2]; homes h; dg_image m; int a, k; uint32_t st;
    i->why = CH_OK; i->starts = 0;
    if (entries(f, REAL_OD, e)) { i->why = CH_READ; return CH_HOME; }
    a = active(e);
    /* started without an entry of our own: our firmware is not there or damaged. There is no way home, so none is tried */
    if (a < 0 || (e[a].seq & 1)) { i->why = CH_NO_WAY; return dg_image_check(f, DG_FACTORY, DG_FACTORY_END, CH_BLUERETRO_NAME, &m) ? CH_HOME : CH_BLUERETRO; }
    st = REAL_OD + (uint32_t)a * DG_SECTOR + offsetof(entry, state);
    if (e[a].state != TRIAL) {                                      /* never seen: without the mark the bootloader would not go home */
        i->why = CH_NOT_ON_TRIAL;
        if (e[a].state != NEW) (void)mark(st);
        return CH_HOME;                                             /* the restart makes the mark */
    }
    if (dg_image_check(f, DG_SLOT1, DG_FLOOR, NULL, &m)) { i->why = CH_SLOT1; return CH_HOME; }     /* damaged, or it reaches into the Door's place */
    if (homes_read(f, &h)) { i->why = CH_READ; return CH_HOME; }
    i->starts = h.unsure;
    if (h.unsure >= 3) {
        i->why = CH_ASKED;                                          /* going home is settled: the mark is there. The rest is for the next visit */
        (void)hput(f, DG_HOME + (h.next - 1) * 4, 0); (void)hwipe(f, DG_OD); (void)hwipe(f, DG_OD + DG_SECTOR);
        return CH_HOME;
    }
    if (h.odd) {
        if (hwipe(f, DG_HOME)) { i->why = CH_WRITE; return CH_HOME; }
        h.next = 0;
    }
    if (hput(f, DG_HOME + h.next * 4, START)) { i->why = CH_WRITE; return CH_HOME; }
    k = 0;
    if (entries(f, DG_OD, b)) { i->why = CH_READ; return CH_HOME; }
    if ((a = active(b)) >= 0 && (b[a].seq & 1)) k = !dg_image_check(f, DG_DOOR, DG_DOOR_END, CH_DOOR_NAME, &m);
    if (!k && dg_image_check(f, DG_FACTORY, DG_FACTORY_END, CH_BLUERETRO_NAME, &m)) { i->why = CH_DAMAGED; return CH_HOME; }
    if (mark(st)) { i->why = CH_WRITE; return CH_HOME; }
    return k ? CH_DOOR : CH_BLUERETRO;
}
