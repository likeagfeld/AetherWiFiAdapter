# Part 1 design: classic games in step with eaudunord's list (2026-12-24)

**State when this was written (2026-12-24): design and host-tested code; no build of it had run on the adapter.** "Today" below is that day. Base: shurBAYO's SATURNET
0.7.1 (GPL-3.0-only), his files in `saturnet/upstream` (code unchanged; wording edits in five files, each marked), ours in `saturnet/aether`, the few lines
added to the build copy of his files each marked `AETHER`. The adapter fetches eaudunord's `netlink_config.ini`,
keeps the last good copy in flash and dials by it; the player's own lines only add new codes; an Aether disc's
dial (7926) goes to the helper's door. Firmware self-update is designed and its checks are host-tested, but it
stays switched off until a release channel exists (section 8).

## 1. Modules

Ours, plain C11, no hardware calls, tested on a PC (`saturnet/tests`):

| Module | Job |
|---|---|
| `ae_ini` | Reads the file the way Python's `configparser` does for `netlink.py:369-375`: sections, `key = value` and `key: value`, keys lower-cased, full-line comments only (a `#` inside a value is data: his secrets contain one), the version line as `netlink.py:240-251` finds it |
| `ae_dial` | The table (code, name, host, port, secret, magic, wait, handler, fix, source), the merge rule, and "what does this dialled string mean", in the order of `netlink.py:549-640` |
| `ae_auth` | Sign-in bytes (magic, one length byte, secret) and the one-byte answer (`netlink.py:2186-2208`); `ppp_fix_delimiters` (`:1851-1885`) |
| `ae_store` | Last good copy and "My additions" in the `store` flash area: two alternating records each, checksum, written header-last, so a power cut leaves the older one |
| `ae_door` | The helper door's hello and answer (`AWA 1 ...` / `AWH 1 ... OK`), as `docs/DOOR-WIRE.md` |
| `ae_upd` | Channel file, version compare, "may I update now", failed-version memory |

On the chip only (compiles with his sketch, not testable on the PC): `aether_net.h` (fetch, the three kinds of
call: server with sign-in, transparent, helper door) and `aether_shim.cpp` (port 8080: log, keep, back, restart,
password guard as today, plus the Dial list page).

**Order when a number is dialled** (after the same clean-up as `netlink.py:1620-1631`: only `0-9 * # ,` kept, a
comma prefix split off; today's log shows the game dialling `011-898-3344`):
1. `0`, `00`: wait for a call (his rule, before any list).
2. `7926`: the helper's door at the address in the adapter's settings, port 20031. Built in. An Aether disc
   sends `ATS91=15S92=15DT7926`: `online/sb/sbc.h:10` (the code), `menu/lib/saturn-io/include/saturn_io/at.h:21`
   (the prefix), `online/sb/lobby/main.c:179` and `online/sb/main.c:497` (where it is dialled).
3. eaudunord's file. 4. My additions (a line with a code his file has is ignored, and the page says so).
5. Fixed entries of the firmware, used only for a code nothing above has: Dragon's Dream (shurBAYO's table) and
   Sega Rally 2 (`netlink.py:132`).
6. Everything else: shurBAYO's code as it is (`#0xx#` waits, `#` + 12 digits calls an address, the rest asks
   the matchmaking service with game id "-3", unchanged: `red.h:5` makes that id a condition of his permission).

**Page "Dial list" (port 8080):** his file's version, when it was fetched, where it came from (downloaded /
stored copy / none), every code with name, where it goes and its source, ignored lines with the reason, and the
"My additions" box. Saving needs the adapter password.

## 2. Flash and memory (measured from the 0.7 build's map and today's log unless marked)

- Flash: image 1,243,504 of 1,966,080 bytes per slot, 722,576 free. Secure requests, the HTTP client and the
  slot-update code are already inside (his matchmaking uses them). New code: estimated 20 to 30 KB, unmeasured
  until built.
- Stored data: `store` area, 192 KB, unused today. Planned: 2 x 32 KB for his file (3,903 bytes today), 2 x
  16 KB for My additions, 96 KB left for Part 2. The 16 KB settings area is not used for this (too small).
- Memory fixed at link time: 100,982 of 124,580 bytes; our log ring and pages are 34,551 of it, his sketch
  12,008. Free while running on the adapter today: 111 KB idle, 108 KB during the Dragon's Dream call.
- 0.7.1 brings its own 24 KB log ring. Two rings would cost 24 KB of free memory, so the plan is **one ring,
  his**: our port 8080 `/log` reads his ring, and our 32 KB ring goes. Expected free: about 140 KB (estimate).
- Parsed table: at most 48 entries, about 12 KB, allocated once.

## 3. Secure requests (TLS)

- Never two at once, never during a call: the fetch runs in his network task between calls, 12 s limit. A dial
  that arrives in those seconds waits for it (at most once every 6 hours, plus start-up).
- Cost per request: 30 to 50 KB for a few seconds (the library's figure, **not measured on this chip**; today's
  Dragon's Dream call used none, so no secure request has run on the adapter yet).
- Today his requests check no certificate. For the list that would let anyone on the path redirect dials, so
  the list fetch checks GitHub's certificate against roots stored in the firmware (section 8).
- The list is written to flash only between calls (a flash write stalls the cable core for milliseconds).

## 4. What `netlink.py` does that the file does not describe (a change there needs new firmware)

Sign-in framing and the answer byte (`:2186-2215`); connect and sign-in time limits (`:1911`, `:2162`);
hang-up detection `+++` / `ATH0` / `NO CARRIER` (`:1958-1997`); the `ppp_fix_delimiters` rewrite itself
(`:1851`); the order and meaning of dial forms (`:549-640`), with the fixed numbers for waiting, VPN, DCNet,
its other fixed services (`:550-587`); the hard-coded Sega Rally 2 entry (`:132`); matchmaking requests and the game
packets (`:777-860`, `:896-1130`); `dcnow` (Dreamcast only, ignored here). Not counted: how often these change.

## 5. When things fail

| Case | What the adapter does |
|---|---|
| No network, GitHub down, certificate refused | Keeps the stored copy; next try in 30 minutes, then every 6 hours |
| File cut short, too long (over 24 KB), no version line, no server block, a bad host or port | Refused whole; stored copy stays; the page shows why |
| Same or older version than stored | Nothing written (his rule, `netlink.py:286`) |
| Power cut while storing | The other record is still whole |
| Nothing stored and no download yet | The fixed entries only; the page says "no list yet" |
| A server on `127.0.0.1` (two entries today) | Left out: not routed, not shown as a fault; one quiet line ("for a DreamPi's own programs") in the list of where each code came from. Dialling it is like dialling an unknown number (decided 2026-12-24) |
| Sign-in refused or no answer in time | NO CARRIER, reason in the log |
| Helper address not set, door closed or answers `NO` | NO CARRIER, reason on the page and in the log |
| New firmware does not come up | The bootloader returns to the previous slot (proven today with the crash-test image); that version is remembered and not fetched again |

## 6. Self-update (designed; off while `AE_CHANNEL_URL` is empty)

Check at start-up and every 6 hours, never during a call. Channel file: version, size, SHA-256, address, and a
signature over those lines. The image goes to the spare slot, is hashed while written, must match size and hash
and carry our project name and chip, then starts on trial; it confirms itself only after WiFi, the list and the
page have been up for a minute. A version that failed once is not tried again.

## 7. Not verified

Everything on the chip (fetch, certificate check, time needed, memory, the pages); which root certificates
GitHub's file host uses today; whether 0.7.1 itself runs on the adapter (0.7 did today); all estimates above.

## 8. Decided 2026-12-24 (after the first draft), and what changed since

- Self-update is written and host-tested but stays off until a public release channel is chosen.
- Once this firmware is the product, "back" means its previous version (self-update writes the spare slot).
- An update is trusted by a signed channel file, the public half of the key in the firmware.
- If the certificate check of the list download fails, the stored list is kept.
- Entries on `127.0.0.1` are left out quietly (above).
- The built-in 7926 route wins over an entry for 7926 in the list.
- The old Aether code 199469 is not routed.
- One log ring (shurBAYO's, from 0.7.1 on).

Build order (2026-12-24):

1. **Target 1: the 7926 route on the proven 0.7 base** (the build that ran on the adapter, our log ring and
   keep/back as they were). Written and host-tested; not built when this was written. `saturnet/aether/aether_net.h`, one
   marked line in `red.h`, counters on the port-8080 state page.
2. **Target 2: the same on 0.7.1**, reading his log ring. By arithmetic 0.7.1 cannot link with our 32 KB ring
   as well (100,982 B used in 0.7 + his new 24,576 B ring is more than the 124,580 B there are).
3. **Target 3: the list** (`LIST=1 BASE=071 TAG=t4 bash saturnet/tools/build.sh test`). The rules are
   host-tested (`ae_list.c`, `ae_dial.c`, `ae_store.c`, the server call in `aether_net.h`). The chip's side
   (`saturnet/aether/aether_list.cpp`: the download with the certificate check, the flash area, the pages
   `/aether/dial`, `/aether/list`, `/aether/mine` on port 8080) is written but has NEVER been compiled or run.
   The first look is 2 s after the network is up, then every 4 hours (10 minutes after a failure), never with
   a call waiting or within 30 s of a game's last frame. A call that comes in during a download waits for it
   (limits in the code: 6 s to connect, 8 s for the secure hello, 12 s to read; none measured on the chip). Then self-update, when a channel exists (its chip side is not written).

Changed in the code against sections 1 to 5:

- One bad entry no longer refuses his whole file. Each entry is judged alone and listed with its reason (no
  host, bad port, a code that cannot be dialled, a secret over 255 bytes); the file as a whole is refused only
  if it cannot be read, is over 24,576 bytes, has no version line or has no usable entry at all.
- Dialling a listed but unusable code ends the call at once (NO CARRIER); it does not fall through to
  shurBAYO's matchmaking.
- "My additions" are checked when saved: a line that could never be dialled is refused there, with the reason.
  A line whose code is also in eaudunord's file is accepted and shown as "his entry is used".
- The reader follows Python's `configparser` as measured with Python 3.10, including that a section
  name runs to the LAST `]` on its line.

What the Aether disc gets from the 7926 route (host test `saturnet/tests/test_route.cpp`, through his real
`modem.h`): OK to every set-up line; CONNECT only after the door's `AWH 1 .. OK`; every failure ends in under
9 s (no address set: at once; connect limit 4 s; 8 s in all); 60 s without frames and "continue" frames keep
the call and the queued bytes; `+++`, silence, `ATH0` ends it. Not capped: the time a name lookup takes when
the helper is given by name and not by number (an address in numbers needs no lookup).
The helper's address is the one stored by the Aether firmware's set-up page; this build can show it
(`/aether` on port 8080) but not change it.
