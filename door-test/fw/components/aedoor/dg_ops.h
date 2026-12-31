/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "dg_core.h"
extern const dg_ops dg_flash;       /* the running program's way to the flash: the driver, through the gate */
extern dg_info dg_started;          /* the Door: how this start came about */
void dg_let_go(void);               /* dg_restart.c */
#ifdef DG_TEST
/* test builds only: orders from a place no real build looks at */
#ifdef DG_ORDERS_AT
#define DG_ORDERS DG_ORDERS_AT
#else
#define DG_ORDERS 0x3FF000u
#endif
typedef struct { uint32_t magic, cut_op, cut_how, stage, kind, todo; } dg_orders;     /* stage: 1.., kind: 1 crash 2 hang */
int dg_cut(const dg_orders *o, uint32_t *n);
#endif
