/* SPDX-License-Identifier: GPL-3.0-only
 * Based on SATURNET by shurBAYO (Los SaturninoS): controller port 2 link, modem firmware and game patches.
 * SATURNET - Copyright (C) 2026 shurBAYO. This file: Aether WiFi Adapter, 2026.
 *
 * The telephone modem the NetLink games talk to: the command side of SATURNET 0.7.1's modem.h (mOrden, mRecibe,
 * mFin, mResultado and the result lines at the head of mPrepara), carried over to plain C rule for rule. Each
 * rule's line in modem.h is named in aw_modem.c. NOT here: the cable's frame (turns, lengths, check words),
 * which belongs to whichever port driver carries the bytes, and the network side (the matchmaker, the tunnel,
 * the helper's door), which sees this file only through the "network side" calls below.
 *
 * No allocation, no clock, no lock: times are the caller's, in milliseconds. One thread calls the console side
 * and the tick; another may call the network side. The two byte queues are filled by one side and emptied by
 * the other (as SATURNET's), and the flags the network side reads or writes are single bytes or words. A caller
 * with two threads gives the memory barrier (AW_MODEM_BARRIER) its compiler's meaning; the default is none.
 *
 * WHAT THE FRAME LAYER OWES THIS FILE (modem.h:92-141; none of it is checked here, the tests' harness does it
 * through upstream's own frame code):
 *   - aw_modem_take hands bytes out once. The frame layer keeps the chunk until the console's turn bit says it
 *     arrived, sends the same chunk again after a "call carried on" frame (04H), and drops it on a "just
 *     started" frame (02H), which it reports with aw_modem_fresh.
 *   - The data bytes of a 02H or a 04H frame are not given to aw_modem_rx; nor are bytes of a turn already seen.
 *   - A frame of 16 bytes whose first is 'B', 'X' or 'P', sent with the console's carrier bit down, is the
 *     disc's own report, not command bytes: never to aw_modem_rx. The one starting 'P' is also not a hang-up:
 *     no aw_modem_console_dropped for it (modem.h:134, :137-141).
 *   - aw_modem_console_dropped: on any other accepted frame whose carrier bit is down while ours is up. */
#ifndef AW_MODEM_H
#define AW_MODEM_H

#include <stdint.h>

#define AW_MODEM_LINE 80        /* a command line's most (modem.h:82) */
#define AW_MODEM_NUMBER 32      /* the dialled number's room, its end mark included (modem.h:18) */
#define AW_MODEM_REPLY 1024     /* result words and echo waiting for the console (modem.h:12) */
/* Call bytes, a queue each way (modem.h:25 has 4,096 for both). A power of two each. What sizes them:
 * DOWN, toward the console: filled by the network side in bursts, emptied 16 bytes a visit of the console. A
 *   NetLink game's tunnel (aw_call.c) drops what does not fit, as upstream does, so this is the longest burst
 *   of the other player's bytes that may arrive faster than the console takes them. A built-in helper's bytes
 *   (aw_door.c) are only handed over when there is room: nothing is lost there at any size.
 * UP, from the console: filled 16 bytes a visit, emptied whole at every step of the network side (64 a packet,
 *   as many packets as it takes). AS_TUNNEL holds here what the console sends between the dial and the match.
 * `high` in each queue is the most it ever held. */
#if defined(ESP_PLATFORM) && !defined(AW_MODEM_QUEUE_DOWN)
#include "sdkconfig.h"         /* the firmware's build option (Kconfig: AW_MODEM_QUEUE_DOWN, _UP) */
#ifdef CONFIG_AW_MODEM_QUEUE_DOWN
#define AW_MODEM_QUEUE_DOWN CONFIG_AW_MODEM_QUEUE_DOWN
#define AW_MODEM_QUEUE_UP CONFIG_AW_MODEM_QUEUE_UP
#endif
#endif
#ifndef AW_MODEM_QUEUE_DOWN
#define AW_MODEM_QUEUE_DOWN 2048
#endif
#ifndef AW_MODEM_QUEUE_UP
#define AW_MODEM_QUEUE_UP 512
#endif
#define AW_MODEM_QUEUE AW_MODEM_QUEUE_DOWN
#define AW_MODEM_NO_PEER_MS 40000u  /* a dial with no connection after this long: NO CARRIER; twice this for a
                                       number that waits (modem.h:5-7, :91) */
#ifndef AW_MODEM_HELD_MS
#define AW_MODEM_HELD_MS 25000u     /* a dial of the helper that waits for the WiFi: the lobby's programs give up 30 s after they dialled
                                       (dial_timeout_secs, OM_GLUE_DIAL_S), so the word is there before */
#endif
#define AW_MODEM_PLUS_QUIET_MS 800u /* +++ and this much silence: back to commands (modem.h:90) */

enum { AW_MODEM_HANG_COMMAND = 1, AW_MODEM_HANG_FRESH, AW_MODEM_HANG_DROPPED };    /* ATH; its program started anew; its carrier bit went down */
enum { AW_MODEM_DOWN = 0, AW_MODEM_UP = 1, AW_MODEM_CUT = 2 }; /* the network side's link (modem.h:32-33) */

/* How a dial is answered. Both ways have worked in an emulator.
 * AW_MODEM_AS_SATURNET (the default): modem.h:51-60, :86-91. Nothing at the dial; the asking side gets
 *   "CONNECT 14400" at the match; the waiting side gets "RING" and nothing more until the game sends ATA, then
 *   "CONNECT 14400". A byte typed during the dial ends it.
 * AW_MODEM_AS_TUNNEL: as Rudger's daemon in front of eaudunord's tunnel does. "CONNECT" at once at the dial and the
 *   carrier up; the match comes later. The waiting side then gets `RING\r\nCONNECT\r\n` as call bytes with no answer
 *   needed; the asking side gets nothing more. What the console sends before the match is held: kept for the asking
 *   side, dropped for the waiting side. An escape before the match withdraws the dial with "OK" and no other word.
 *   No match: "NO CARRIER". An "ata" sent after the RING goes to the other console as call bytes. */
enum { AW_MODEM_U_NONE = 0, AW_MODEM_U_READY, AW_MODEM_U_RUNS, AW_MODEM_U_DONE, AW_MODEM_U_FAILED };
enum { AW_MODEM_AS_SATURNET = 0, AW_MODEM_AS_TUNNEL = 1 };
struct aw_back;

/* Smaller places where Rudger's daemon (at_modem.py) and SATURNET answer a line differently. Off is SATURNET.
 * Kept over aw_modem_fresh; set after aw_modem_init. On after init: AW_MODEM_Q_PREFIX and AW_MODEM_Q_DIAL_SPACE
 * (without it a dial written with a blank before the number is answered OK and no call is made). */
#define AW_MODEM_Q_E0_WITH_DIAL  1u  /* E0/E1 in a line that also dials take effect (the daemon: left to right) */
#define AW_MODEM_Q_PLAIN_CONNECT 2u  /* "CONNECT" without the speed */
#define AW_MODEM_Q_DIAL_SPACE    4u  /* blanks between D, DT or DP and the number are skipped: it is a dial */
#define AW_MODEM_Q_PREFIX        8u  /* what the menu's Phone Setup puts in front ("0,,#014#") is not part of the number */

typedef struct {
    volatile uint32_t in, out;  /* free-running: in - out bytes are held */
    uint32_t high;              /* the most ever held */
} aw_modem_q_t;

#define AW_MODEM_WAITS 13u      /* 0, 1, 2-3, 4-7, ... 1024-2047, 2048 bytes */
typedef struct {
    /* console side and tick only */
    uint8_t reply[AW_MODEM_REPLY];
    uint16_t reply_in, reply_out;
    char line[AW_MODEM_LINE + 1];
    uint8_t line_n;
    uint8_t echo, carrier, ringing, data, plus;
    uint8_t placing;            /* AS_TUNNEL: CONNECT was said at the dial, the match is not there yet */
    uint8_t quirks;             /* AW_MODEM_Q_* */
    uint8_t settle;             /* us between data and acknowledge for Aether's discs (aw_wire_settle); AT%W0 to AT%W4 answer "W0" to "W4";
                                 * kept until the power goes. For a console's program that tries the wire. */
    char kept[17];              /* AT%K=<1 to 16 characters>, AT%K?: both answer K and the text. The console's own, never read here */
    volatile uint8_t kept_new;  /* the network side stores it when no call is up, and clears this first */
    /* AT%U: the update offer (aw_offer.h fills it). Lives over aw_modem_fresh: the disc's programs come and go. */
    volatile uint8_t upd;       /* AW_MODEM_U_* */
    volatile uint8_t upd_n;     /* the percent, or why it failed */
    char upd_ver[16];           /* changed only while upd is 0 */
    volatile uint8_t upd_ask;   /* the console's: 1 install, 2 restart; the network side clears it */
    uint8_t upd_later;          /* AT%U=L: nothing is offered until the power goes */
    /* AT%I?, AT%B: the way back to BlueRetro: aw_back_line and its aw_back_t. NULL: they are lines like any other */
    int (*back_line)(struct aw_back *b, const char *line, int call, void (*say)(void *o, const char *s), void *o);
    struct aw_back *back;
    uint8_t mode;               /* AW_MODEM_AS_*: kept over aw_modem_fresh; set after aw_modem_init */
    uint32_t last_rx_ms, dial_ms;
    /* shared with the network side */
    volatile uint8_t dialled;   /* a dial waits for its result (mMarcado) */
    volatile uint8_t held;      /* network side: the dial is the helper's and waits for the WiFi (aw_shell_waits) */
    volatile uint8_t done;      /* network side: nothing more will come of this dial (mCorta) */
    volatile uint8_t link;      /* network side: AW_MODEM_DOWN, _UP, _CUT (mEnlace) */
    volatile uint8_t hang;      /* the console wants the call ended (mCuelga) */
    volatile uint8_t hang_by;   /* why: AW_MODEM_HANG_*; set before `hang` */
    volatile uint32_t calls;    /* one more with every dial (mLlamada) */
    char number[AW_MODEM_NUMBER];
    aw_modem_q_t to_console, to_net;
    uint8_t down_buf[AW_MODEM_QUEUE_DOWN], up_buf[AW_MODEM_QUEUE_UP];
    /* counters, for a status page */
    uint32_t lines, dials, connects, rings, no_carriers, to_net_dropped, to_console_dropped;
    uint32_t waits[2][AW_MODEM_WAITS];  /* visits that found so many bytes waiting: [0] for the console, [1] for the network; only counted up */
} aw_modem_t;

void aw_modem_init(aw_modem_t *m);

/* ---- console side (the port driver's thread) */
/* One byte the game sent. */
void aw_modem_rx(aw_modem_t *m, uint32_t now_ms, uint8_t c);
/* Before each exchange with the console: result words that are due (RING, CONNECT, NO CARRIER, OK after +++). */
void aw_modem_tick(aw_modem_t *m, uint32_t now_ms);
/* Bytes for the console, cap at most: waiting result words and echo first; with none of those and a call up,
 * call bytes. Never both in one take (modem.h:92-98). */
unsigned aw_modem_take(aw_modem_t *m, uint8_t *out, unsigned cap);
/* The game's program has just started (the frame's "just started" bit, modem.h:121-126): everything forgotten,
 * a call ended. */
void aw_modem_fresh(aw_modem_t *m);
/* The console's own carrier bit went down while ours is up (modem.h:134): the call is ended. */
void aw_modem_console_dropped(aw_modem_t *m);
/* The carrier bit to show the console. */
int aw_modem_carrier(const aw_modem_t *m);

/* ---- network side */
/* 1: the dialled number is one that waits for a call (0, 00, 000 or #0nn#), red.h:156. */
int aw_modem_waits(const aw_modem_t *m);
/* The call is up: both queues emptied, the console's wish to hang up forgotten (red.h:123-125, :171-173). */
void aw_modem_net_up(aw_modem_t *m);
/* The call is over. Returns 1 when the console ended it (red.h:148-150). */
int aw_modem_net_cut(aw_modem_t *m);
/* The attempt is over and nothing will come of it (red.h:292). */
void aw_modem_net_done(aw_modem_t *m);
unsigned aw_modem_net_room(const aw_modem_t *m);                         /* room toward the console */
unsigned aw_modem_net_put(aw_modem_t *m, const uint8_t *d, unsigned n);  /* bytes for the console; taken */
unsigned aw_modem_net_get(aw_modem_t *m, uint8_t *out, unsigned cap);    /* bytes the game sent in the call */

#endif
