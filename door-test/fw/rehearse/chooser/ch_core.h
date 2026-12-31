/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "dg_core.h"
#define CH_BLUERETRO_NAME "BlueRetro_hw1_saturn"
#define CH_DOOR_NAME "aether-wifi-adapter-door"
typedef enum { CH_HOME, CH_BLUERETRO, CH_DOOR } ch_go;      /* HOME: restart, and the bootloader takes slot 1 */
typedef enum { CH_OK, CH_ASKED, CH_READ, CH_WRITE, CH_NO_WAY, CH_NOT_ON_TRIAL, CH_SLOT1, CH_DAMAGED } ch_why;
typedef struct { ch_why why; int starts; } ch_info;
/* mark: sets the four bytes at `at` to 0; the only write below DG_FLOOR */
ch_go ch_start(const dg_ops *f, int (*mark)(uint32_t at), ch_info *i);
