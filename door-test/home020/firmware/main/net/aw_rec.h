/* SPDX-License-Identifier: GPL-3.0-only
 * The record a run leaves for the next one in memory a restart does not clear: its logic, in plain C with nothing
 * of the chip in it, so that tests/test_rec.c runs every line on a PC. Nothing here allocates, prints or takes a
 * lock; every function is inline so that the crash's part sits inside the handler that calls it. */
#ifndef AW_REC_H
#define AW_REC_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define AW_REC_MAGIC 0xAE7C0DE7u
#define AW_REC_ON 0x0A7C0DE1u /* the switch's value for "keep a record"; anything else: the kept memory is not touched */
#define AW_REC_LOG 2048u
#define AW_REC_BT 24u
#define AW_REC_TASKS 13u /* the measuring file names 13 tasks; it checks this number when it is built */
#define AW_REC_GUARD 64u

typedef struct {
    uint8_t guard[AW_REC_GUARD]; /* another image's own kept variables start at the same address: 40 B on the trial images */
    uint32_t magic, marks;
    uint32_t uptime_ms, heap_free, heap_largest, heap_min, helper;
    int32_t stacks[AW_REC_TASKS];
    uint32_t crashed, core, pc, bt_len, bt_flags, bt[AW_REC_BT];
    char why[48];
    char set[16];
    uint32_t reset_reason; /* of the start that found the record */
    uint32_t log_len;
    char log[AW_REC_LOG];
} aw_rec_t;

/* Is this block a record and not what a power-up left there? */
static inline int aw_rec_whole(const aw_rec_t *r)
{
    return r->magic == AW_REC_MAGIC && r->log_len <= AW_REC_LOG && r->bt_len <= AW_REC_BT;
}

/* At start. now: this run's block as the run before left it; kept: where the run before's record is shown from.
 * Switch not on: returns 0 and writes NOTHING (the kept memory may hold another image's record that is still to be
 * read). On: returns 1 when the run before left a record (copied to kept, with this start's reset reason), 2 when
 * kept still holds an older one, 0 for none; now is cleared and armed. */
static inline int aw_rec_start(aw_rec_t *now, aw_rec_t *kept, uint32_t sw, uint32_t reset_reason)
{
    int got = 0;

    if (sw != AW_REC_ON) {
        return 0;
    }
    if (aw_rec_whole(now) && now->marks) {
        memcpy(kept, now, sizeof(*kept));
        kept->reset_reason = reset_reason;
        got = 1;
    } else if (aw_rec_whole(kept) && kept->marks) {
        got = 2;
    }
    if (got) {
        kept->why[sizeof(kept->why) - 1] = 0;
        kept->set[sizeof(kept->set) - 1] = 0;
    }
    memset(now, 0, sizeof(*now));
    now->magic = AW_REC_MAGIC;
    return got;
}

/* In the crash. armed: this run's own word (not kept memory: a stale magic there must not arm it). Returns 1 when
 * this crash is to be recorded (armed, and no crash recorded yet). */
static inline int aw_rec_crash_begin(aw_rec_t *now, int armed, const char *why, uint32_t core, uint32_t pc)
{
    size_t i = 0;

    if (!armed || now->magic != AW_REC_MAGIC || now->crashed) {
        return 0;
    }
    for (; why && why[i] && i < sizeof(now->why) - 1; i++) {
        now->why[i] = why[i];
    }
    now->why[i] = 0;
    now->core = core;
    now->pc = pc;
    now->bt_len = 0;
    now->bt_flags = 0;
    return 1;
}
/* One more place of the call chain; 0 when the record is full. */
static inline int aw_rec_crash_pc(aw_rec_t *now, uint32_t pc)
{
    if (now->bt_len >= AW_REC_BT) {
        return 0;
    }
    now->bt[now->bt_len++] = pc;
    return 1;
}
static inline void aw_rec_crash_end(aw_rec_t *now, uint32_t flags)
{
    now->bt_flags = flags;
    now->crashed = 1;
}

/* The log's newest bytes, straight into the record. copy(out, cap, skip) gives the log from its skip'th byte on and
 * returns the bytes written; total: how many bytes the log holds. A crash during the copy finds no log. */
typedef size_t (*aw_rec_copy_fn)(char *out, size_t cap, size_t skip);
static inline void aw_rec_log(aw_rec_t *now, aw_rec_copy_fn copy, size_t total)
{
    size_t n;

    now->log_len = 0;
    n = copy(now->log, AW_REC_LOG, total > AW_REC_LOG ? total - AW_REC_LOG : 0);
    now->log_len = n <= AW_REC_LOG ? (uint32_t)n : 0;
}
#endif
