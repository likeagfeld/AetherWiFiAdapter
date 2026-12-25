# Modem mode: notes from reading SATURNET 0.7 (test package 1)

Read only, 2026-12-24. Source: shurBAYO's package for this adapter (`README.txt`, `source/saturnet_07/enlace2.h`,
`modem.h`, the board section of `saturnet_07.ino`, the first lines of `red.h`, `source/dragons_dream/dd.c`).
When these notes were written nothing from it had been run, built or copied; the sections below are as of then.
Since then his source sits in `saturnet/upstream` (code unchanged), and SATURNET 0.7 built from it has run on the
adapter (README.md, "State"). Licence: GPL-3.0-only, Copyright (C) 2026 shurBAYO (Los SaturninoS).
By its README it has only run in an emulator, never on a real BlueRetro adapter. `portal.h`, `textos_es.h`, the
rest of `red.h` and of the `.ino`, the QR code library and the patch tools were not read.

"Modem mode" = his method: the adapter pretends to be a telephone modem, and a game's own serial-port routines
are replaced by routines that talk to port 2. Wanted here as a second mode after the basics work.

## His link on this board (`enlace2.h`, `PLACA_BLUERETRO`)

| | SATURNET 0.7 | Ours (wire version 0) |
|---|---|---|
| Lines from the console | TH = clock, TR = data: 1 bit per TH change (both edges) | each change of TH = a 0, of TR = a 1: 1 bit per step |
| Lines to the console | D (GPIO 5) = data, 1 bit per clock change; U (GPIO 3) = acknowledge, set to the clock's level. TL, R, L held high always | R, L, D, U = 4 bits per step; TL toggles as acknowledge |
| Up : down per step | 1 : 1 | 1 : 4 |
| Data before acknowledge | 4 microsecond wait in the adapter | data lines written first, TL after (no wait) |
| Start of a frame | TR falls 3 times in a row while TH stays high (the console does 4); inside a frame TR changes at most once per clock change, so data cannot look like it. The adapter then raises data and acknowledge; the console waits for acknowledge high | once per session a 32-step knock (A5E73C90H); after it, any step after 2 ms of quiet is step 0, and the adapter answers a fixed preamble A,5,A,5,A,5,A,5 |
| End of a frame | by the lengths in the two headers | by the lengths, then a 2-step accept/refuse trailer |
| Idle | all five outputs high ("like an empty port"); 5 ms after a frame the two used lines are put back high | asleep: all five high. Awake between frames: the lines stay as the last step left them |
| Giving up | 300 ms without a byte inside a frame: closed, counted as bad; the console repeats the whole visit | 2 ms gap = new frame; 500 ms without a step = asleep again |
| Frame | mark (C3 up, 5A down), control, n (0..16), NOT(control XOR n), max(n, n') data bytes, CRC-16 (1021H, start FFFFH) over the sender's own mark..data | header, length (0..64), payload, CRC-8 |
| Numbering | one bit each way (80H = my turn, 40H = the last of yours I took) | two bits (0..3), acknowledged by the trailer |
| Other control bits | console: 01 DTR, 02 "program just loaded", 04 "another program of the disc carries the call on". Adapter: 01 carrier, 02 "fresh" | adapter: bit 0 = helper connection up. Hello frame carries version and mode |

Both use the same two console lines and nothing else, for the same reason: the board's one-way buffers.

## The modem in the adapter (`modem.h`)

- A Hayes command reader on the console's bytes: `ATD`/`ATDT`/`ATDP` + number starts a call (the network side
  picks it up), `ATA` answers a ring, `ATH`/`ATZ` hang up, `E0`/`E1` echo, anything else `OK`. Results as text:
  `CONNECT 14400`, `RING`, `NO CARRIER`, `OK`. `+++` followed by 800 ms of silence returns to commands.
- Carrier travels as a bit in every down header, DTR as a bit in every up header; a cleared DTR hangs up.
- Queues: 1 KB of modem text and a 4 KB ring each way to the server; at most 16 bytes per visit.
- No answer for 40 s after dialling (80 s when waiting for a caller): `NO CARRIER`.

## The game side (`dd.c`, Dragon's Dream)

- Sits in the space of the game's own serial library and offers the same calls: open, close, room, send, how
  many, read, flush, present, carrier, DTR up/down. Each call makes a "visit": set IOSEL/DDR/PDR for port 2,
  send the start pattern, exchange one frame, put the lines back high.
- Per-bit wait of at most 1,500 loop turns; a visit that fails is simply repeated; with no adapter the game
  carries on instead of hanging.
- **Stuck-game reporter**: three kinds of 16-byte reports sent with DTR low: `B` who hangs up (stack words),
  `X` where it crashed (the game's saved cause and stack), `P` where it stands still (called every frame from
  the interrupt; a call is up and the modem was not visited for 120 frames: 16 x 3 stack words, again 7 s
  later). Each report also carries the SMPC status byte and the low byte of the CD block's HIRQ. The adapter
  prints them to its log.

## Ideas worth adopting at once (in our own code; none is in yet)

1. **Idle lines like an empty port, also between frames.** We do it asleep only. Awake, our lines keep the last
   nibble and TL level, so a console that stops talking for under 500 ms sees an odd, frozen "peripheral".
   Putting data high after the 2 ms gap is free; TL is harder for us because our acknowledge is a toggle. For
   the Saturn side to decide.
2. **A frame start the console's own polling cannot fake.** Our knock protects only the first frame. Once awake,
   every TH/TR change after 2 ms of quiet is taken as step 0 and answered, and it keeps the adapter awake. If a
   game puts port 2 back under the SMPC while the adapter is awake, the SMPC's polling is then answered with our
   preamble for as long as it goes on. Two cures: a short start pattern before every frame, as he does; or stay
   awake only while good frames arrive (no accepted frame for 500 ms = asleep), which changes nothing on the wire
   for a healthy link. The second is a small firmware change; it needs the Saturn side's agreement (section 2a).
3. **The stuck-game reporter.** Fits our planned debug side channel: a report frame type that the adapter writes
   to its log (readable at `/api/log`), sent by the hook from the frame interrupt when the game stops stepping.
4. **A header that checks itself** (his NOT(control XOR n)): the length can be trusted before the payload is
   clocked. Ours trusts the length byte until the CRC at the end; a damaged length makes both sides wait for the
   wrong step count, which our 2 ms gap then repairs one frame later. Worth a byte if the link proves noisy.
5. **His rule for the serial leads in the console**: no power lead from the USB-UART; only GND and the adapter's
   TX may stay. Kept as a flashing rule (README.md).

## What modem mode would need from this firmware

- A second personality behind the hello (a new mode number): Hayes reader, result texts, carrier/DTR bits, the
  dial event handed to the network side. His `modem.h` is the model (GPL-3.0-only; this project has adopted
  that licence so it can be reused, with his copyright kept).
- Either his link beside ours (selected by which start pattern arrives: his start cannot be mistaken for our
  knock, and ours not for his), or his frames carried over our link. The first keeps his game patches unchanged.
- Network side: where a dialled number leads (his: eaudunord's matchmaking and a game server). Not read yet.

## Not known

- Whether his link works on this adapter at all: untested on hardware by his own README; his board pins are
  marked "not checked on the board" (they equal ours: TH 35, TR 27, D 5, U 3).
- His timing figures on a real console: none in what was read.
