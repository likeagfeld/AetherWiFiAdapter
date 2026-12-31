/* THE pin map and the direction rules. Nothing else in the firmware names a GPIO for the Saturn plug.
 * docs/PINMAP.md explains every line and how sure it is.
 *
 * Source of the GPIO numbers: BlueRetro main/wired/sega_io.c lines 21-35 (P1_*_PIN / P2_*_PIN), the same
 * at tag v25.04 (d05e6ad) and master (e1a9831); Apache-2.0, (c) Jacques Gagnon. Numbers only: no code copied.
 * Tags: [SRC] = confirmed from BlueRetro source at v25.04. [IMG] = the same 14-pin table was found, once, in the
 * firmware read from the user's adapter (docs/PINMAP.md). [BOARD?] = not yet checked on the user's board.
 *
 * Direction rules (as BlueRetro uses the lines for Saturn, sega_io.c:1070-1120, and as its reference
 * cable's one-way buffers force them):
 *   TH, TR        console -> adapter   inputs here, never driven
 *   TL, R, L, D, U adapter -> console  outputs here, always driven, never read back
 * The firmware must not depend on reading R/L/D/U or on releasing its outputs. */
#ifndef AW_PINS_H
#define AW_PINS_H
#include "sdkconfig.h"

typedef struct {
    unsigned char id;        /* shown in the log and on the status page */
    unsigned char th, tr;    /* inputs */
    unsigned char tl;        /* output */
    unsigned char d3, d2, d1, d0; /* outputs: R, L, D, U = nibble bits 3, 2, 1, 0 */
} aw_pinset_t;

/* BlueRetro HW1 "port 1" set. A one-plug adapter uses this set whichever console port it sits in.
 *   TH 35 [SRC][IMG]  input-only pad, no internal pull resistors
 *   TR 27 [SRC][IMG]
 *   TL 26 [SRC][IMG]
 *   R  23 [SRC][IMG]  D3
 *   L  18 [SRC][IMG]  D2
 *   D   5 [SRC][IMG]  D1  (a boot strapping pin of the ESP32: must not be held low at power-on)
 *   U   3 [SRC][IMG]  D0  (also UART0 RX: the USB-UART's TX wire must be off while this set is driven) */
#define AW_PINSET_P1 {1, 35, 27, 26, 23, 18, 5, 3}

/* BlueRetro HW1 "port 2" set: only wired on two-plug boards.
 *   TH 36, TR 16, TL 33, R 25, L 22, D 21, U 19   all [SRC][IMG] */
#define AW_PINSET_P2 {2, 36, 16, 33, 25, 22, 21, 19}

/* Idle levels: all five outputs high, as BlueRetro leaves them before a device type is set (sega_io.c:1118). */
#define AW_IDLE_LEVEL 1

/* Board extras. [SRC] BlueRetro HW1: BOOT button on IO0 (manager.c:32), status LED on IO17 (led.c:18).
 * [BOARD?] that the user's one button and one LED are these two. */
#define AW_LED_GPIO CONFIG_AW_LED_GPIO
#define AW_BUTTON_GPIO CONFIG_AW_BUTTON_GPIO

#endif
