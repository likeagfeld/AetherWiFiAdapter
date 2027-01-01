/* SPDX-License-Identifier: GPL-3.0-only
 * Start guard for the Bluetooth-installed layout. No hardware in here: the host tests run this same file. */
#pragma once
#include <stdint.h>

#ifndef AEDOOR_REHEARSE
#define DG_TABLE    0x8000u
#define DG_OD       0xD000u     /* the start entries: both of BlueRetro's tables have them here */
#define DG_FACTORY  0x10000u    /* BlueRetro */
#define DG_FACTORY_END 0x110000u
#define DG_DOOR     0x110000u
#define DG_SLOT2    0x210000u
#define DG_FULL     0x1D0000u
#define DG_NVS      0x308000u
#define DG_COUNT    0x30E000u   /* start counter, one sector */
#define DG_OWN_END  0x310000u   /* BlueRetro's settings start here */
#else
/* The rehearsal on an adapter that already has our two-slot firmware: everything lies in its second slot, in the unused
 * end of the first (from 0x130000 on) and in the unused "store". The chooser (rehearse/) plays BlueRetro's bootloader. */
#define DG_SLOT1    0x10000u    /* our firmware, the way home: never written */
#define DG_FLOOR    0x130000u   /* nothing below this is ever written, but one word of the chooser's own start entry */
#define DG_DOOR     0x130000u
#define DG_DOOR_END 0x1F0000u
#define DG_FACTORY  0x200000u   /* the BlueRetro inside the chooser's file */
#define DG_FACTORY_END 0x296000u
#define DG_TABLE    0x296000u   /* its partition table, in the same file */
#define DG_SLOT2    0x2A0000u   /* only named in the table */
#define DG_FULL     0x2A0000u
#define DG_NVS      0x3C8000u
#define DG_COUNT    0x3CE000u
#define DG_OWN_END  0x3D0000u
#define DG_OD       0x3D0000u   /* its start entries */
#define DG_BRNVS    0x3D2000u
#define DG_HOME     0x3D6000u   /* the chooser's own count of starts */
#define DG_ORDERS_AT 0x3D7000u
#define DG_STORE    0x3D8000u
#endif
#define DG_SECTOR   0x1000u
#ifdef AEDOOR_REHEARSE
#define DG_NAME_ONE "aether-wifi-adapter-one"
#else
#define DG_NAME_ONE "aether-wifi-adapter"       /* the one file for everybody. Those before 0.1.2 have the same name and would write into BlueRetro's places: */
#endif
#define DG_MARK     "AEDOOR 1"                  /* so this has to stand behind the program's description: only a program with this component has it (dg_mark.c) */

typedef struct {                /* each returns 0 when done */
    int (*rd)(uint32_t at, void *to, uint32_t n);
    int (*wr)(uint32_t at, const void *from, uint32_t n);
    int (*er)(uint32_t at);
} dg_ops;

typedef enum { DG_GO_BLUERETRO, DG_GO_DOOR, DG_GO_FULL } dg_go;   /* BLUERETRO: restart, the bootloader picks it */
typedef enum { DG_OK, DG_TABLE_ODD, DG_SLOT_ODD, DG_NOT_FACTORY, DG_NO_ENTRY, DG_FAILED_STARTS, DG_ASKED, DG_NO_FULL,
               DG_WRITE_ERROR, DG_GAVE_UP, DG_TABLES_TWO } dg_why;
typedef struct { dg_why why; int once; int starts; } dg_info;     /* once: BlueRetro returns at the next power-on */

typedef struct { uint32_t at, to, n; } dg_seg;
typedef struct { uint32_t entry; int nram; dg_seg ram[16], drom, irom; uint32_t end; } dg_image;

#define DG_FAR_NONE 0xFFFFFFFFu
extern uint32_t dg_far;             /* dg_start: the sector of the one start entry that started us, when it isn't where BlueRetro's table has it: its state may be
                                       written and, with nothing else in the sector, the sector erased, wherever it lies */
dg_go dg_start(const dg_ops *f, uint32_t own, dg_info *info);
int dg_image_check(const dg_ops *f, uint32_t at, uint32_t limit, const char *name, dg_image *out);
int dg_keep(const dg_ops *f);       /* from now on the Door starts at power-on */
int dg_back(const dg_ops *f);       /* BlueRetro from the next start on */
int dg_confirm(const dg_ops *f);    /* this start went well */
int dg_ask_door(const dg_ops *f);   /* next start: the Door, not the full firmware */

int dg_layout(const dg_ops *f);     /* 1: the partition table is BlueRetro's, as we know it. Not readable: 0 */
void dg_lend(uint32_t *b);          /* AEDOOR_FULL: DG_SECTOR bytes for the calls above, NULL afterwards */

typedef enum { DG_WHO_DOOR, DG_WHO_ONE } dg_who;
int dg_gate(dg_who who, uint32_t at, uint32_t n);   /* 1: may be written or erased */
extern uint32_t dg_wifi_at;         /* the one sector behind the Door's own image that it may erase: where its WiFi came in; 0: none */
