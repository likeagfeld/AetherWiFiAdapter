/* SPDX-License-Identifier: GPL-3.0-only
 * BlueRetro uses one part of liblfds 7.1.1, whose source is no longer to be had: a queue with one writer and one reader. This is that part
 * written anew for the rehearsal, with the names BlueRetro calls. n is a power of two; n - 1 entries fit. */
#pragma once
#include <stddef.h>
#include <stdint.h>
struct lfds711_queue_bss_element { void *key, *value; };
struct lfds711_queue_bss_state { struct lfds711_queue_bss_element *e; uint32_t mask; volatile uint32_t rd, wr; };
#define LFDS711_MISC_MAKE_VALID_ON_CURRENT_LOGICAL_CORE_INITS_COMPLETED_BEFORE_NOW_ON_ANY_OTHER_LOGICAL_CORE __sync_synchronize()
static inline void lfds711_queue_bss_init_valid_on_current_logical_core(struct lfds711_queue_bss_state *s, struct lfds711_queue_bss_element *e, uint32_t n, void *user)
{
    (void)user; s->e = e; s->mask = n - 1; s->rd = s->wr = 0; __sync_synchronize();
}
static inline __attribute__((always_inline)) int lfds711_queue_bss_enqueue(struct lfds711_queue_bss_state *s, void *key, void *value)
{
    uint32_t w = s->wr, next = (w + 1) & s->mask;
    if (next == s->rd) return 0;
    s->e[w].key = key; s->e[w].value = value; __sync_synchronize(); s->wr = next;
    return 1;
}
static inline __attribute__((always_inline)) int lfds711_queue_bss_dequeue(struct lfds711_queue_bss_state *s, void **key, void **value)
{
    uint32_t r = s->rd;
    if (r == s->wr) return 0;
    __sync_synchronize(); *key = s->e[r].key; *value = s->e[r].value; __sync_synchronize(); s->rd = (r + 1) & s->mask;
    return 1;
}
static inline void lfds711_queue_bss_cleanup(struct lfds711_queue_bss_state *s, void *f) { (void)s; (void)f; }
