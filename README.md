Test only. Do not install.

# Aether WiFi Adapter

Experimental firmware that turns a store-bought BlueRetro Sega Saturn controller adapter (an ESP32 on a pad plug)
into a network adapter in the Saturn's controller port 2, so that modem games and
[Aether Online](https://github.com/likeagfeld/Aether) discs can go online over WiFi with no modem.

Based on SATURNET by shurBAYO (Los SaturninoS): controller port 2 link, modem firmware and game patches.
SATURNET is built on SAROO Link by Hudson Brendon (99retro).

**This is not a release.** Nothing here is ready for players. It replaces BlueRetro on the adapter: read
"Back to BlueRetro" before flashing anything.

## What is in here

Only the firmware: what runs on the adapter's ESP32. The disc side (the Saturn's half of the link, lobby and
game changes, game patches), the helper's WiFi door for a DreamPi or PC, and the Card Manager part live in
[Aether](https://github.com/likeagfeld/Aether).

| Folder | What |
|---|---|
| `saturnet/upstream/` | shurBAYO's SATURNET 0.7 and 0.7.1 source. Code unchanged; five files carry wording edits and say so in a notice line (`saturnet/UPSTREAM*.md5` lists the files as stored here) |
| `saturnet/aether/`, `saturnet/tools/`, `saturnet/tests/` | **The firmware that is meant to ship**: our additions to SATURNET (log and controls over WiFi on port 8080, the route from an Aether disc's call to the Aether helper, eaudunord's dial list on the adapter), the build that adds marked lines to a copy of his files, host tests |
| `firmware/` | The base under it: bootloader, flash layout, WiFi set-up page and the web update with a way back (ESP-IDF). A SATURNET build is installed through its update page into the other flash slot, compiles two of its files (password check, SHA-256), and its image is checked with the base's upload checker. It also holds an experimental wire protocol of its own that SATURNET does not use |
| `docs/` | Pin map, the door's wire, design notes, credits. Dated working notes: each says what it was measured on |

## State (2026-12-24)

Tried on one adapter (ESP32-WROOM-32D, one plug, sold with BlueRetro v25.04) and one Saturn.

Has run on hardware:

- The base firmware, version 0.1.0: flashed once over USB, starts, joins a home network.
- Web update into the other flash slot, and the automatic way back from a firmware that does not come up.
  A cut file, another project's firmware and a wrong password were refused.
- SATURNET 0.7, built from shurBAYO's source plus our marked additions and installed over WiFi:
  a patched Dragon's Dream dialled through the adapter in controller port 2, reached its server and exchanged data.

Not recorded as run on hardware (project notes, 2026-12-24):

- An Aether disc's call through the adapter to a helper's door; the dial list on the chip; SATURNET 0.7.1 with
  our additions; the self-update (switched off).
- The base firmware's own wire protocol (`docs/PROTOCOL-DRAFT.md`): no byte of it has crossed a real plug.
- Base firmware 0.2.0 as in this source (0.1.0 is what was flashed).
- Going back to BlueRetro from a backup (see below).

Known weak points: firmware uploads over WiFi were slow and uneven on the test link (3 to 35 KB/s), and the web
server answers nothing else during an upload.

### Not protected

- The set-up network is open and the pages are plain HTTP: someone in radio range during set-up can read the
  WiFi password as it is typed, and can be first to set the adapter password.
- The adapter password travels as HTTP Basic. Status, log and capture pages need no password on the local network.
- Firmware is not signed and flash is not encrypted: the WiFi password is stored in clear on the chip.

## Build

Everything builds in Docker; nothing is installed on the PC. Outputs go to `out/` (not committed).

- Base firmware: `bash firmware/tools/build.sh net` (ESP-IDF v5.5.7, image pinned by digest in the script).
  Host tests: `bash firmware/tools/build.sh tests`, mutation check: `... mutate`.
- SATURNET-based firmware: `bash saturnet/tools/build.sh control` (his source alone) or
  `[BASE=07|071] [TAG=t2] [LIST=1] bash saturnet/tools/build.sh test` (with our additions). It expects a Docker
  volume `aw-ardu` holding arduino-cli 1.2.2 at `/a/bin` and Espressif's Arduino core `esp32:esp32` 4.0.0;
  setting that volume up is not scripted here.
- Host tests of our SATURNET additions:
  `CC=gcc NETLINK_PY=<netlink.py> NETLINK_INI=<netlink_config.ini> DOOR_PY=<aether_wifi_helper.py> sh saturnet/tests/run_host.sh`.
  The first two files are eaudunord's (the tests expect his list at version 202612210958); the third is the
  helper's WiFi door from Aether. None of them is in this repository.

## Back to BlueRetro

This firmware uses its own flash layout: BlueRetro is gone from the adapter once it is flashed.

1. **Before the first flash**, read the adapter's whole 4 MB flash over a USB-UART with esptool
   (`esptool read-flash 0 0x400000 backup.bin`) and keep that file. It is your adapter's BlueRetro, with its settings.
2. To go back: put the adapter in download mode (hold its button while it powers up) and write the file back:
   `esptool write-flash --flash-mode keep --flash-freq keep --flash-size keep 0 backup.bin`.

Writing a backup back is standard esptool use, but it has **not been exercised** on the test adapter yet.
While this firmware runs, the USB-UART's TX lead must be off the adapter (that pin drives a Saturn line), and
the USB-UART must never power an adapter that sits in a console.

Between the base firmware and a SATURNET build no cable is needed: each is installed into the other slot over
WiFi, and `POST /aether/back` on port 8080 (or the button held 12 s) is built to return from SATURNET to the base
firmware (`saturnet/aether/aether_shim.cpp`).

## Licence

The whole repository is licensed **GPL-3.0-only** (`LICENSE`). Files that came from others keep their own notices:

| Where | Notice |
|---|---|
| `saturnet/upstream/` | SATURNET, Copyright (C) 2026 shurBAYO, GPL-3.0-only; his `LICENSE`, `README.txt` and credits file are kept |
| `saturnet/upstream/*/textos_es.h` | from SAROO Link, Copyright (C) 2026 hudson brendon (99retro), GPL-3.0-only |
| `saturnet/upstream/*/qrcodegen.c`, `qrcodegen.h` | QR Code generator library, Copyright (c) Project Nayuki, MIT |
| `firmware/`, `saturnet/aether/`, `saturnet/tools/`, `saturnet/tests/` | written for this project, GPL-3.0-only |

Changes to his files, as GPL-3.0 section 5(a) asks: on 2026-12-24 five of them (`README.txt`, both `red.h`,
`saturnet_071_docs/README.md`, `saturnet_071_docs/CREDITOS.md`) had a few words of comments and text changed,
no code; each carries the line "Modified by the Aether project, 2026-12-24: wording only". Code changes are
never stored in his files: the build adds whole lines marked `AETHER` to a copy and writes a dated change
notice into it (`saturnet/tools/apply_lines.py`).

## Credits

- **shurBAYO** (Los SaturninoS): SATURNET, the base of this firmware.
- **Hudson Brendon** (99retro): SAROO Link, which SATURNET is built on.
- **Rudger**: Aether Online's helper, switchboard and game hooks (Aether Online is by FARKUS & RUDGER).
- **eaudunord**: the matchmaking server, the NetLink tunnel and the dialing list the adapter follows.
- **Jacques Gagnon** (darthcloud): BlueRetro, the adapter's hardware and original firmware.

Details: [docs/CREDITS.md](docs/CREDITS.md).
