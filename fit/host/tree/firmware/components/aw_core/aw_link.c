#include "aw_link.h"
#include <string.h>
#include "aw_crc8.h"

static void go_silent(aw_link_t *l)
{
    l->awake = 0;
    l->in_frame = 0;
    l->linked = 0;
    l->knock_sr = 0;
    l->out.tl = 1;
    l->out.d = AW_IDLE_NIBBLE;
}

void aw_link_init(aw_link_t *l, int th, int tr, uint32_t ticks_per_us)
{
    memset(l, 0, sizeof(*l));
    l->th = (uint8_t)(th != 0);
    l->tr = (uint8_t)(tr != 0);
    l->ticks_per_us = ticks_per_us;
    l->wire_version = AW_WIRE_VERSION;
    go_silent(l);
}

static void fifo_put(aw_link_t *l, uint8_t b)
{
    if (l->fifo_head - l->fifo_tail >= AW_FIFO) {
        l->stats.fifo_drop++;
        return;
    }
    l->fifo[l->fifo_head++ & (AW_FIFO - 1)] = b;
}

/* Step 7: the up header is in; choose what goes down in this frame. */
static void build_down(aw_link_t *l)
{
    uint8_t type = l->ub[0] & 0xF0u;

    l->ldown = 0;
    if (type == AW_UP_HELLO) {
        l->db[0] = (uint8_t)(AW_DOWN_HELLO | l->flags);
        l->db[1] = 2;
        l->db[2] = l->wire_version;
        l->db[3] = 0;
        l->ldown = 5;
    } else if (type == AW_UP_DATA && l->linked) {
        if (!l->cur_n && l->mode == AW_MODE_PIPE) {
            uint32_t tail = l->pd_tail, head = l->pd_head;
            while (l->cur_n < AW_DOWN_MAX && tail != head) {
                l->cur[l->cur_n++] = l->pd[tail++ & (AW_PIPE - 1)];
            }
            l->pd_tail = tail;
        } else if (!l->cur_n) {
            while (l->cur_n < AW_DOWN_MAX && l->fifo_tail != l->fifo_head) {
                l->cur[l->cur_n++] = l->fifo[l->fifo_tail++ & (AW_FIFO - 1)];
            }
        }
        l->db[0] = (uint8_t)(AW_DOWN_DATA | (l->tx_seq << 2) | l->flags);
        l->db[1] = l->cur_n;
        memcpy(l->db + 2, l->cur, l->cur_n);
        l->ldown = (uint16_t)(3u + l->cur_n);
    }
    if (l->ldown) {
        l->db[l->ldown - 1] = aw_crc8(0, l->db, (size_t)l->ldown - 1);
    }
}

/* Step S+1: both verdicts are in. */
static void commit(aw_link_t *l, int down_ok)
{
    uint8_t type = l->ub[0] & 0xF0u;

    if (l->up_okf) {
        if (type == AW_UP_HELLO) {
            l->linked = 1;
            l->ever_linked = 1;
            l->tx_seq = 0;
            l->rx_last = 3;
            l->mode = l->ub[3];
            l->cur_n = 0;
            l->fifo_head = l->fifo_tail = 0;
            l->pd_tail = l->pd_head; /* a new session: what was waiting for the old one is dropped */
            l->stats.hellos++;
        } else if (l->linked && l->lup > 3) {
            uint8_t seq = (l->ub[0] >> 2) & 3u;
            unsigned n = l->lup - 3u;
            if (seq == l->rx_last) {
                l->stats.up_dup++;
            } else {
                l->rx_last = seq;
                l->stats.up_ok++;
                l->stats.up_bytes += n;
                if (l->mode == AW_MODE_FILL64) {
                    for (unsigned k = 0; k < 64; k++) {
                        fifo_put(l, (uint8_t)(l->ub[2 + k % n] ^ ((k / n) * 0x55u)));
                    }
                } else if (l->mode == AW_MODE_ECHO || l->mode == AW_MODE_ECHO2) {
                    for (unsigned k = 0; k < n; k++) {
                        fifo_put(l, l->ub[2 + k]);
                        if (l->mode == AW_MODE_ECHO2) {
                            fifo_put(l, (uint8_t)(l->ub[2 + k] ^ 0xFFu));
                        }
                    }
                }
                else if (l->mode == AW_MODE_PIPE) {
                    uint32_t head = l->pu_head; /* room was checked before the frame was accepted */
                    for (unsigned k = 0; k < n; k++) {
                        l->pu[head++ & (AW_PIPE - 1)] = l->ub[2 + k];
                    }
                    l->pu_head = head;
                }
            }
        }
    } else {
        l->stats.up_refused++;
    }
    if ((l->db[0] & 0xF0u) == AW_DOWN_DATA && l->ldown && l->cur_n) {
        if (down_ok) {
            l->stats.down_ok++;
            l->stats.down_bytes += l->cur_n;
            l->cur_n = 0;
            l->tx_seq = (uint8_t)((l->tx_seq + 1u) & 3u);
        } else {
            l->stats.down_resent++;
        }
    }
}

static void frame_step(aw_link_t *l, uint8_t bit)
{
    uint32_t i = l->i++;
    uint8_t nib = 0xF;

    if (i < 16 || (l->lup && i < 8u * l->lup)) {
        if (bit) {
            l->ub[i >> 3] |= (uint8_t)(0x80u >> (i & 7u));
        }
    }
    if (i == 7) {
        build_down(l);
    }
    if (i == 15) {
        uint8_t type = l->ub[0] & 0xF0u;
        if ((type != AW_UP_DATA && type != AW_UP_HELLO) || l->ub[1] > AW_UP_MAX) {
            l->up_bad = 1;
            l->lup = 3;
        } else {
            l->lup = (uint16_t)(3u + l->ub[1]);
        }
    }
    if (i < AW_PREAMBLE_STEPS) {
        nib = (i & 1u) ? AW_NAK : AW_ACK;
    } else if (i - 8u < 2u * l->ldown) {
        uint32_t k = i - 8u;
        nib = (k & 1u) ? (l->db[k >> 1] & 0xFu) : (uint8_t)(l->db[k >> 1] >> 4);
    }
    if (i >= 16) {
        uint32_t sa = 8u * l->lup > 8u + 2u * l->ldown ? 8u * l->lup : 8u + 2u * l->ldown;
        if (i == sa) {
            l->t0bit = bit;
            l->up_okf = (uint8_t)(!l->up_bad && aw_crc8(0, l->ub, (size_t)l->lup - 1) == l->ub[l->lup - 1]);
            if (l->up_okf && l->linked && l->mode == AW_MODE_PIPE && (l->ub[0] & 0xF0u) == AW_UP_DATA &&
                ((l->ub[0] >> 2) & 3u) != l->rx_last && AW_PIPE - (l->pu_head - l->pu_tail) < (uint32_t)l->lup - 3u) {
                /* the network side is behind: refuse, the console sends the frame again */
                l->up_okf = 0;
                l->stats.pipe_full++;
            }
            if (l->test_deaf) {
                l->test_deaf = 0;
                l->up_okf = 0;
            }
            nib = l->up_okf ? AW_ACK : AW_NAK;
        } else if (i == sa + 1u) {
            nib = l->up_okf ? AW_NAK : AW_ACK;
            commit(l, l->t0bit == 1 && bit == 0);
        }
    }
    l->out.d = nib;
    l->out.tl ^= 1u;
    l->stats.steps++;
}

int aw_link_on_inputs(aw_link_t *l, int th, int tr)
{
    uint8_t dth = (uint8_t)((th != 0) != l->th);
    uint8_t dtr = (uint8_t)((tr != 0) != l->tr);

    l->th = (uint8_t)(th != 0);
    l->tr = (uint8_t)(tr != 0);
    if (!dth && !dtr) {
        return 0;
    }
    if (dth && dtr) {
        /* Both lines in one sample: not a step (section 2). It does not count as activity either. */
        if (l->awake) {
            l->stats.strays++;
        } else {
            l->stats.quiet_edges += 2;
            l->knock_sr = 0;
        }
        return 0;
    }
    l->active = 1;

    if (!l->awake) {
        l->stats.quiet_edges++;
        l->knock_sr = (l->knock_sr << 1) | dtr;
        if (l->knock_sr == AW_KNOCK_WORD) {
            l->awake = 1;
            l->in_frame = 0; /* the knock is a frame of its own: the next frame starts after a gap */
            l->gap = 0;
            l->knock_sr = 0;
            l->stats.knocks++;
        }
        return 0;
    }
    if (l->gap || !l->in_frame) {
        if (!l->gap) {
            return 0; /* still inside the knock's own frame */
        }
        l->gap = 0;
        l->in_frame = 1;
        l->i = 0;
        l->lup = 0;
        l->ldown = 0;
        l->up_bad = 0;
        l->up_okf = 0;
        memset(l->ub, 0, sizeof(l->ub));
        l->stats.frames++;
    }
    frame_step(l, dtr);
    return 1;
}

size_t aw_link_pipe_take(aw_link_t *l, uint8_t *out, size_t cap)
{
    uint32_t tail = l->pu_tail, head = l->pu_head;
    size_t n = 0;

    while (n < cap && tail != head) {
        out[n++] = l->pu[tail++ & (AW_PIPE - 1)];
    }
    l->pu_tail = tail;
    return n;
}

size_t aw_link_pipe_room(const aw_link_t *l)
{
    return AW_PIPE - (l->pd_head - l->pd_tail);
}

size_t aw_link_pipe_give(aw_link_t *l, const uint8_t *in, size_t n)
{
    uint32_t head = l->pd_head;
    size_t room = AW_PIPE - (head - l->pd_tail), k;

    if (n > room) {
        n = room;
    }
    for (k = 0; k < n; k++) {
        l->pd[head++ & (AW_PIPE - 1)] = in[k];
    }
    l->pd_head = head;
    return n;
}

int aw_link_poll(aw_link_t *l, uint32_t now)
{
    uint32_t quiet;

    if (l->active) {
        l->active = 0;
        l->last_ticks = now;
        return 0;
    }
    quiet = now - l->last_ticks;
    if (l->awake) {
        if (quiet > AW_FRAME_GAP_US * l->ticks_per_us) {
            l->gap = 1;
        }
        if (quiet > AW_SLEEP_US * l->ticks_per_us) {
            l->stats.sleeps++;
            go_silent(l);
            return 1;
        }
        /* keep last_ticks from wrapping far behind while idle but awake */
    } else {
        if (l->knock_sr && quiet > AW_KNOCK_GAP_US * l->ticks_per_us) {
            l->knock_sr = 0;
        }
        if (quiet > 0x40000000u) {
            l->last_ticks = now - 0x20000000u; /* silent for long: stop the counter difference wrapping */
        }
    }
    return 0;
}
