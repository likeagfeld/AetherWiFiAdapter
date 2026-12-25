# Pin map: Saturn controller plug to ESP32

One-plug adapter (the first board this was tried on): the plug is wired to BlueRetro HW1's **port-1 GPIO set**, whichever console
port it sits in. The firmware takes every number from `firmware/main/aw_pins.h` and nowhere else.

Tags: **source** = read this session in BlueRetro `main/wired/sega_io.c` at tag v25.04 (commit d05e6ad; the pin
lines are identical at master e1a9831). **image** = found this session in the adapter's own flash backup.
**picture** = photographs of the board and a pinout drawing (not in this repository). **unverified** = not checked against a primary source or hardware.

## The seven lines

| Plug pin | Line | SMPC port bit | Nibble bit | ESP32 GPIO | Direction | Source of the GPIO | Status |
|---|---|---|---|---|---|---|---|
| 1 | +5 V | | | | console powers the adapter | picture (pinout) | picture only |
| 2 | D (down) | bit 1 | D1 | 5 | adapter -> console | sega_io.c:26 `P1_D_PIN 5` | confirmed from source at v25.04 + image |
| 3 | U (up) | bit 0 | D0 | 3 | adapter -> console | sega_io.c:27 `P1_U_PIN 3` | confirmed from source at v25.04 + image |
| 4 | TH | bit 6 | | 35 | console -> adapter | sega_io.c:21 `P1_TH_PIN 35` | confirmed from source at v25.04 + image |
| 5 | TR | bit 5 | | 27 | console -> adapter | sega_io.c:22 `P1_TR_PIN 27` | confirmed from source at v25.04 + image |
| 6 | TL | bit 4 | | 26 | adapter -> console | sega_io.c:23 `P1_TL_PIN 26` | confirmed from source at v25.04 + image |
| 7 | R (right) | bit 3 | D3 | 23 | adapter -> console | sega_io.c:24 `P1_R_PIN 23` | confirmed from source at v25.04 + image |
| 8 | L (left) | bit 2 | D2 | 18 | adapter -> console | sega_io.c:25 `P1_L_PIN 18` | confirmed from source at v25.04 + image |
| 9 | GND | | | | | picture (pinout) | picture only |

Port-2 set of the same source (two-plug boards only; not wired on this adapter, off by default in the build):
TH 36, TR 16, TL 33, R 25, L 22, D 21, U 19 (sega_io.c:29-35).

### Why the GPIO column counts as confirmed without opening the adapter
- The adapter runs BlueRetro's stock "v25.04 hw1 saturn" build and works as a Saturn pad adapter (a
  verified flash backup: unverified here beyond the next point; I did not re-read the app descriptor's
  build date). A stock build can only work if the board is wired as that source drives it.
- **image:** the source's table `gpio_pin[2][7] = {35,27,26,23,18,5,3},{36,16,33,25,22,21,19}` (sega_io.c:117-119)
  is present exactly once in the running application of the backup, at flash offset 0x2AFFC (application offset
  0x1AFFC). Measured this session: a byte search for those 14 bytes over the 596,672-byte application and over
  the whole 4,194,304-byte backup gives 1 hit each. The two port mask constants of the three-wire handshake
  (`0xFF79FFDD`, `0xFD9DFFFD`, sega_io.c:60-61) are each present once as well.
- What this does not prove: that the plug's pin *numbers* are as in the picture (they only matter for a
  multimeter, not for the firmware), and the electrical details below.

### Which line carries which data bit
- Console side: PDR bit 6 TH, bit 5 TR, bit 4 TL, bit 3 R, bit 2 L, bit 1 D, bit 0 U
  (per ST-169-R1 Table 3.22, read in the text extraction `SMPC_Manual.txt` line 3333; the PDF page was not opened).
- Adapter side: BlueRetro's `tx_nibble` (sega_io.c:183-191) puts nibble bit 3 on R, bit 2 on L, bit 1 on D,
  bit 0 on U. Both agree: **the nibble the Saturn reads in PDR bits 3..0 is the nibble the adapter wrote.**
- The pinout picture ("facing console", left to right: 1 = 5V, 2 = D, 3 = U, 4 = TH, 5 = TR, 6 = TL, 7 = R,
  8 = L, 9 = GND) agrees with the pin numbers in BlueRetro's cable table as relayed in the project's research notes
  (unverified: the wiki page was not opened). The SMPC manual text has no connector pin-number
  table (grep for "pin number" / "Pin No" over its 4,378 lines: 0 hits), so Sega's own numbering is not
  cross-checked here.

### Directions
- Source: for Saturn devices TH and TR are configured as inputs, TL/R/L/D/U as outputs
  (sega_io.c:1068-1118 at v25.04). BlueRetro never reads R/L/D/U and never releases them.
- GPIO 35 is one of the ESP32's input-only pads (34-39) with no internal pull resistors
  (unverified, relayed from the ESP-IDF GPIO page): the adapter could not drive TH even by mistake.
- The firmware keeps the same directions and never depends on reading the data lines or releasing its outputs.

## What the board pictures show (agreeing evidence, not proof)
- Back: silkscreen "BlueRetro SEGA Saturn Adapter"; one 14-lead TSSOP (7 leads a side, counted in the close-up)
  whose marking reads "AHCT125" in the close-up; three 5-lead parts marked "B25J"; "AMS1117 3.3" regulator;
  "SS34" diode; a 9-pad row for the plug; a 6-pad header.
- Front: module marked "ESP32-WROOM-32D" (lot text ending "XXN4"); one push button; one clear LED with three leads.
- Reading: a 74AHCT125 holds four one-way buffers; with three single-gate buffers that makes seven buffered lines,
  the count of the plug's signal lines and the arrangement of BlueRetro's reference cable (five lines
  out at 5 V, two in at 3.3 V). That "B25J" is a single 74AHCT1G125 buffer is **unverified** (marking code from
  memory, no datasheet opened). Which gate serves which line, and whether the output-enable pins are tied to
  ground, cannot be read from these pictures.
- Confidence: high that every line is buffered one way; the firmware is written for exactly that.

## Voltage notes
| Line group | Note | Status |
|---|---|---|
| TH, TR (in) | 5 V from the console reaches the ESP32 through a buffer on 3.3 V in the reference design | unverified on this board |
| TL, R, L, D, U (out) | 3.3 V from the ESP32, raised to 5 V by an AHCT buffer in the reference design | unverified on this board |
| GPIO 5 (D line) | boot strapping pin: must not be pulled low from outside at power-on. An output buffer's input does not pull | unverified |
| GPIO 3 (U line) | also UART0 RX, the pin the USB-UART's TX wire is on. The firmware drives it as an output: **that wire must be disconnected whenever this firmware runs**, or two outputs fight | source (sega_io.c:27) + the project's flashing notes |
| GPIO 1 | UART0 TX: the firmware's log. Not a plug line in the Saturn build | source: not in the Saturn pin set |

## Button and LED
| Part | GPIO | Source | Status |
|---|---|---|---|
| Button | 0 (BOOT), pressed = low | BlueRetro `main/system/manager.c:31` `BOOT_BTN_PIN 0` at v25.04; the same button puts the chip in download mode (the project's flashing notes) | confirmed from source; that the board's one button is this one: by its use for flashing |
| LED | 17 | BlueRetro `main/system/led.c:18` `ERR_LED_PIN 17` (HW1) | from source; which of the LED's three leads, its colour and polarity: unverified. BlueRetro also defines a port LED on GPIO 2 (`manager.c:49`) |

In the firmware: `CONFIG_AW_BUTTON_GPIO` (default 0; 5 s = back to set-up mode) and `CONFIG_AW_LED_GPIO`
(default 17; -1 switches it off).

## ESP32-WROOM-32D limits that matter here
- GPIO 6-11 belong to the module's flash: never used (unverified, Espressif module documentation from memory).
- GPIO 34-39 are input only: TH on 35 fits.
- The antenna is the board-edge end of the module, away from the plug (picture).

## Still unknown (none of it blocks the first test)
- Whether the buffers' enables are tied on (outputs can never be released). The firmware assumes they are.
- The LED's wiring. A wrong guess only means a dark or inverted LED.
- What the Saturn's 5 V pin can supply during WiFi transmit bursts (not found in the documents).
