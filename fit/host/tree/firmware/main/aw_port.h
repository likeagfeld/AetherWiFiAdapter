/* The Saturn port: GPIO access and the core-1 loop around aw_link. */
#ifndef AW_PORT_H
#define AW_PORT_H
#include <stdint.h>
#include "aw_link.h"

#define AW_PORT_MAX_SETS 2

typedef struct {
    uint8_t pinset_id;
    uint8_t linked;          /* a hello was accepted since the last knock */
    uint8_t awake;           /* the knock was seen and the console is still stepping */
    uint8_t mode;
    uint32_t worst_answer_us_x10; /* slowest TH/TR sample -> TL written, in 0.1 us (adapter's own share only) */
    int32_t last_contact_ms; /* since the console last stepped while awake; -1 = never linked */
    aw_link_stats_t stats;
} aw_port_snapshot_t;

/* Raw line capture for debugging the link: one record per TH/TR change on pin set 0. */
#define AW_CAP_MAX 1024
typedef struct {
    uint32_t ticks;  /* CPU cycle counter at the change (AW_CAP_TICKS_PER_US per microsecond, wraps) */
    uint8_t in;      /* bit 1 = TH, bit 0 = TR, as sampled */
    uint8_t out;     /* after the firmware answered: bit 4 = TL, bits 3..0 = nibble */
    uint8_t awake;
    uint8_t pad;
} aw_cap_t;
#define AW_CAP_TICKS_PER_US 240u

void aw_port_capture_arm(void);            /* clears the buffer and records until it is full */
int aw_port_capture_count(int *armed);
const aw_cap_t *aw_port_capture_data(void);
void aw_port_reset_stats(void);

int aw_port_count(void);
void aw_port_start(void);
void aw_port_set_helper_up(int up);
/* pipe mode, pin set 0, for the network side (core 0) */
size_t aw_port_pipe_take(uint8_t *out, size_t cap);
size_t aw_port_pipe_give(const uint8_t *in, size_t n);
size_t aw_port_pipe_room(void);
void aw_port_snapshot(int set, aw_port_snapshot_t *out);

#endif
