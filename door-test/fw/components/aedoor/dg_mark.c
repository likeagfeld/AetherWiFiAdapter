/* SPDX-License-Identifier: GPL-3.0-only
 * "This program knows how to live beside BlueRetro": ESP-IDF puts this section right behind the program's description, 256 bytes after its start. */
#include "dg_core.h"
const char dg_mark[8] __attribute__((section(".rodata_custom_desc"), used, aligned(4))) = DG_MARK;
