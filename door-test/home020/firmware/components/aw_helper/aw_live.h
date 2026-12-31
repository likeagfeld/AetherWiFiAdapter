



#ifndef AW_LIVE_H
#define AW_LIVE_H
#include <stddef.h>
#include <stdint.h>
#include "p2_core.h"

#define AW_LIVE_MIN_MS  5000u       /* no two are closer together, whatever changes (LIVE_MIN_S) */
#define AW_LIVE_KEEP_MS 30000u      
#define AW_LIVE_LOOK_MS 1000u
#define AW_LIVE_MAX     320u

typedef struct {
    char key[33];                   /* this start's, at random; empty: none yet. Never our helper id */
    uint8_t said;                   /* one was sent */
    uint32_t ms, sum, sent, look;   /* when the last one was, and of what; how many; when it was last looked for a change */
} aw_live_t;


size_t aw_live_text(const p2_core_t *c, const char *key, char *out, size_t cap);

size_t aw_live_due(aw_live_t *l, const p2_core_t *c, uint32_t now_ms, char *out, size_t cap);
#endif
