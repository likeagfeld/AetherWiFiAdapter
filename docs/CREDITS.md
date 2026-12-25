# Credits

Based on SATURNET by shurBAYO (Los SaturninoS): controller port 2 link, modem firmware and game patches.
SATURNET is built on SAROO Link by Hudson Brendon (99retro).

Facts only: who, what project, its licence, and what this repository took from it.

| Who | Project | Licence | What was learned or reused here |
|---|---|---|---|
| shurBAYO (Los SaturninoS) | SATURNET 0.7 and 0.7.1 | GPL-3.0-only, Copyright (C) 2026 shurBAYO | The base of the SATURNET-based firmware. His source files are in `saturnet/upstream` with his licence, README and credits file. Code unchanged; five files had a few words of comments and text changed on 2026-12-24 and carry a notice line saying so (`saturnet/UPSTREAM.md5`, `saturnet/UPSTREAM-071.md5` list the files as stored). The build compiles them and adds whole lines marked `AETHER` to a copy of two of them. |
| Hudson Brendon (99retro) | SAROO Link, https://github.com/99retro/saroo-link | GPL-3.0-only (as stated in the file taken from it) | Reached this repository only through SATURNET: `saturnet/upstream/*/textos_es.h` (menu texts, his copyright line kept). SATURNET is built on SAROO Link: the WiFi menu and the idea of an ESP32 for the Saturn. |
| Project Nayuki | QR Code generator library, https://www.nayuki.io/page/qr-code-generator-library | MIT | `saturnet/upstream/*/qrcodegen.c` and `qrcodegen.h`, part of SATURNET's package, notice kept. |
| Rudger | Aether Online's helper, switchboard and game hooks (https://github.com/likeagfeld/Aether, `online/`) | BSD-3-Clause | The helper is what the adapter connects an Aether disc to (`docs/DOOR-WIRE.md`). No code of his is in this repository. |
| eaudunord | The matchmaking server, the NetLink tunnel (`netlink.py`) and its dialing list (https://github.com/eaudunord/Netlink) | see his repository | The adapter fetches his `netlink_config.ini` at run time and dials by it; `saturnet/aether/ae_*.c` follow how `netlink.py` reads that file, signs in and treats dialled numbers. No file of his is in this repository: the tests take `netlink.py` and the list from the tester's own copy. SATURNET itself uses his matchmaking server with his permission (shurBAYO's note in `red.h`). |
| Jacques Gagnon (darthcloud) | BlueRetro firmware, https://github.com/darthcloud/BlueRetro (tag v25.04) | Apache-2.0 | Facts read from the source, no code copied: which ESP32 pin carries which Saturn line (`main/wired/sega_io.c`), which lines are inputs and which outputs, the button and LED pins, the idea of answering the console from a polling loop on the second core. `firmware/partitions_blueretro.csv` is laid out like its partition table. BlueRetro is also what the adapter runs before this firmware and what a backup restores. |
| Jacques Gagnon (darthcloud) | BlueRetro hardware documents (Saturn cable schematic, wiki pin tables) | CC-BY-4.0 on the schematic sheet; CERN-OHL-P-2.0 for hardware per its README | The wiring facts: one-way buffers, TH and TR towards the adapter, TL and the four data lines towards the console, connector pin order. |
| Espressif Systems | ESP-IDF v5.5.7 and its mDNS component | Apache-2.0 | The framework the base firmware (`firmware/`) is built on (fetched at build, unmodified). |
| Espressif Systems | arduino-esp32 4.0.0 | LGPL-2.1 | The core SATURNET is built with (fetched at build, linked, unmodified). |
| Sega | SMPC User's Manual ST-169-R1 | Sega developer documentation | The port registers and the bit order of the seven lines (Table 3.22). No Sega file is in this repository. |

The base firmware's code in `firmware/` (link layer, update checker, portal, port driver, SHA-256) and the
additions in `saturnet/aether` were written for this project.

Shown on the base firmware's page: "With thanks to BlueRetro (darthcloud), SATURNET by shurBAYO (Los SaturninoS)
and SAROO Link by Hudson Brendon (99retro)."

## The SATURNET-based firmware (`saturnet/`, the builds named saturnet-*-aether-*)

The two sentences at the top of this file are shurBAYO's own wording (2026-12-24). They are to be used unchanged
wherever this firmware is credited (the adapter's page, release notes). The pages built from this source do
not show them yet.

Licence: GPL-3.0-only. Whoever receives this firmware receives its complete source under the same licence.

This firmware does not contain a helper. It connects an Aether disc's call to an Aether Online helper running
on a DreamPi or PC in the house; that helper is by Rudger (Aether Online, FARKUS & RUDGER).
