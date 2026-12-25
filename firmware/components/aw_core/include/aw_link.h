/* The adapter's half of the wire protocol, wire version 0 (docs/PROTOCOL-DRAFT.md, owned by the Saturn
 * side; docs/vectors.json is the tie-breaker), for ONE pin set and with no hardware access: the caller
 * samples TH/TR, calls aw_link_on_inputs() when either changed and drives TL and the nibble from
 * link->out. Runs on the port core: no blocking, no heap, no stdio. */
#ifndef AW_LINK_H
#define AW_LINK_H
#include <stddef.h>
#include <stdint.h>

#define AW_WIRE_VERSION 0u

/* Knock (section 2a): 32 steps sent blind, most significant bit first: 0 = TH toggles, 1 = TR toggles.
 * Until it has been seen the adapter answers nothing and keeps TL and the data lines high. */
#define AW_KNOCK_WORD 0xA5E73C90u
#define AW_KNOCK_GAP_US 5000u      /* a pause this long clears a partial knock */
#define AW_SLEEP_US 500000u        /* awake and no step for this long: silent again */
#define AW_FRAME_GAP_US 2000u      /* a pause this long: the next step is step 0 of a frame */

#define AW_UP_MAX 64u
#define AW_DOWN_MAX 64u
#define AW_PREAMBLE_STEPS 8
#define AW_ACK 0xAu
#define AW_NAK 0x5u
#define AW_IDLE_NIBBLE 0xFu

#define AW_UP_DATA 0xA0u
#define AW_UP_HELLO 0xC0u
#define AW_DOWN_DATA 0x50u
#define AW_DOWN_HELLO 0x30u
#define AW_FLAG_HELPER 0x01u

#define AW_MODE_PIPE 0u
#define AW_MODE_ECHO 1u
#define AW_MODE_ECHO2 2u   /* each byte b comes back as b, b XOR FFh */
#define AW_MODE_FILL64 3u  /* each accepted payload of n bytes queues 64: up[i mod n] XOR ((i div n) * 55h) */

#define AW_FIFO 512u       /* bytes waiting to go down (power of two) */
#define AW_PIPE 1024u      /* pipe mode: bytes waiting each way between the port core and the network (power of two) */

typedef struct {
    uint32_t steps;        /* answered steps */
    uint32_t frames;       /* frames seen (a step 0 after a gap) */
    uint32_t hellos;       /* hellos accepted */
    uint32_t up_ok;        /* up payloads taken */
    uint32_t up_bytes;     /* their bytes */
    uint32_t up_refused;   /* up frames refused: CRC, header or length */
    uint32_t up_dup;       /* copies dropped (same number again) */
    uint32_t down_ok;      /* down payloads the console accepted */
    uint32_t down_bytes;   /* their bytes */
    uint32_t down_resent;  /* data frames that carried a payload the console did not accept */
    uint32_t fifo_drop;    /* bytes dropped because the down queue was full */
    uint32_t knocks;       /* knocks seen */
    uint32_t sleeps;       /* awake -> silent */
    uint32_t strays;       /* both lines changed at once while awake */
    uint32_t quiet_edges;  /* TH/TR changes seen while silent (console polling, knock steps) */
    uint32_t pipe_full;    /* pipe mode: up frames refused because the network side had not taken the last ones */
} aw_link_stats_t;

typedef struct {
    uint8_t tl; /* level to drive on TL */
    uint8_t d;  /* nibble to drive: bit3 = R, bit2 = L, bit1 = D, bit0 = U */
} aw_link_out_t;

typedef struct {
    aw_link_out_t out;
    uint8_t th, tr;
    uint8_t awake;         /* the knock was seen */
    uint8_t in_frame;      /* a step 0 was seen since the last gap */
    uint8_t gap;           /* a frame gap passed since the last step */
    uint8_t active;        /* set by any TH/TR change, cleared by aw_link_poll */
    uint8_t linked, mode;
    uint8_t flags;         /* AW_FLAG_HELPER when the helper connection is up */
    uint8_t tx_seq, rx_last;
    uint8_t up_bad, up_okf, t0bit;
    uint8_t cur_n;         /* payload in flight to the console */
    uint8_t ever_linked;
    uint8_t wire_version;  /* reported in the hello answer (tests change it) */
    uint8_t test_deaf;     /* tests only: refuse the next up frame as if its CRC were wrong */
    uint16_t lup, ldown;
    uint32_t i;            /* step in the frame */
    uint32_t knock_sr;
    uint32_t last_ticks, ticks_per_us;
    uint32_t fifo_head, fifo_tail;
    aw_link_stats_t stats;
    uint8_t ub[3 + AW_UP_MAX];
    uint8_t db[3 + AW_DOWN_MAX];
    uint8_t cur[AW_DOWN_MAX];
    uint8_t fifo[AW_FIFO];
    /* Pipe mode. Each ring has one writer and one reader on different cores: the writer moves only the
     * head, the reader only the tail, each after its bytes are in place. */
    volatile uint32_t pu_head, pu_tail; /* up: written by the port core, read by the network side */
    volatile uint32_t pd_head, pd_tail; /* down: written by the network side, read by the port core */
    uint8_t pu[AW_PIPE];
    uint8_t pd[AW_PIPE];
} aw_link_t;

void aw_link_init(aw_link_t *l, int th, int tr, uint32_t ticks_per_us);

/* Call when the sampled TH or TR level differs from the previous sample.
 * Returns non-zero when l->out changed: write the nibble first, then TL. */
int aw_link_on_inputs(aw_link_t *l, int th, int tr);

/* Pipe mode, for the network side (another core than the two calls above). */
size_t aw_link_pipe_take(aw_link_t *l, uint8_t *out, size_t cap);      /* bytes the console sent */
size_t aw_link_pipe_give(aw_link_t *l, const uint8_t *in, size_t n);   /* bytes for the console; returns how many fitted */
size_t aw_link_pipe_room(const aw_link_t *l);                          /* how many aw_link_pipe_give would take now */

/* Call often (at least every 100 us of idle time) with a free-running tick counter.
 * Returns non-zero when l->out changed. */
int aw_link_poll(aw_link_t *l, uint32_t now_ticks);

#endif
