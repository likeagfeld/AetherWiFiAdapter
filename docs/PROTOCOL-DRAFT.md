# Wire protocol between the Saturn and the adapter (draft, wire version 0)

This is the wire of the project's own firmware (`firmware/`). Its Saturn side (`aw_port.c`, the reference
model `sim.c`, the vector writer `mkvectors.c`, a wire test disc) is not in this repository: it goes to Aether. The SATURNET-based
builds (`saturnet/`) do not use it: they use shurBAYO's link.

Status: a draft both sides build against. Nothing here is measured on hardware. The console's half is implemented in
`aw_port.c`; the adapter's half has a reference model in `sim.c` (`adapter_step`). The frames
in `docs/vectors.json` are written from those two by `mkvectors.c` and are the tie-breaker: where this
text and the vectors differ, the vectors are what the console does. Changes go through this file first.

## 1. Lines

| Port bit | Line | Driven by | Role |
|---|---|---|---|
| 6 | TH | console | a toggle = one step carrying up bit 0 |
| 5 | TR | console | a toggle = one step carrying up bit 1 |
| 4 | TL | adapter | toggles once to answer each step |
| 3..0 | R, L, D, U | adapter | the answer's nibble: R is bit 3, U is bit 0 |

- Bit numbers and names: ST-169-R1 Table 3.22. Directions: the adapter's buffers are one-way (from BlueRetro's cable schematic;
  the first board: one 74AHCT125 plus three gates, two lines in, five out).
- The console never drives TL or the data lines: DDR2 is 60H while the port is open, 00H otherwise.
- Idle: TH = TR = 1 (driven by the console from the moment it opens the port). The adapter powers up with TL = 1 and
  the data lines 1111, and between steps keeps its last answer on the lines.

## 2. A step

1. The console inverts exactly one of TH, TR. TH = up bit 0, TR = up bit 1.
2. The adapter puts its nibble on R, L, D, U, **then** inverts TL. The data must be valid no later than the TL edge.
3. The console polls PDR2 until TL differs from the level it last saw, reads PDR2 once more and takes the nibble
   from that second read.

Every step is acknowledged, so neither side can lose count without the other noticing. A write that changes both
lines or neither is not a step: the adapter ignores it (no answer, no count). The console's line probe
(`aw_probe`) makes such writes between frames.

## 2a. The knock (agreed with the firmware side, 2026-12-24)

The adapter powers up **asleep**: TL = 1, data 1111, and it answers nothing, so the SMPC's own polling of the port
(BIOS, a menu, a game) never sees something that looks like a pad. It wakes on the knock:

- 32 blind steps: the bits of A5E73C90H, most significant first (0 = TH toggle, 1 = TR toggle). No answer is given or
  expected. The console holds each level 100 microseconds or more (the wire test: 120).
- A pause over 5 ms inside the knock, or a write that changes both lines, clears a partial knock.
- Awake, the adapter speaks section 3 exactly. The knock is a frame of its own: the console sends its hello in the
  next video frame, so the 2 ms gap makes the hello's first step step 0.
- After 500 ms without a step the adapter is asleep again.
- The console knocks in its first poll after opening the port and in every 32nd frame while it has no link.

## 3. A frame

One frame per video frame at most. A frame is a run of steps with no pause longer than 1 ms between two of them.
**Frame boundary: 2 ms or more without a step. The adapter then treats the next step as step 0**, whatever state the
last frame was left in. The console starts a frame only after such a pause (its frames are a video frame apart) and
abandons a frame in which it was itself held up for more than its step time-out (1 ms by default).

Steps are numbered from 0. Up bits travel most significant bit first; down nibbles high nibble first.

| Steps | Up (1 bit a step) | Down (1 nibble a step) |
|---|---|---|
| 0 .. 7 | up frame, byte 0 | preamble: A, 5, A, 5, A, 5, A, 5 |
| 8 .. | up frame continues; 0 bits once it has ended | down frame from step 8 on; F nibbles once it has ended |
| S, S+1 | trailer: the console's verdict on the down frame | trailer: the adapter's verdict on the up frame |

- Up frame = `header, length, payload[length], crc`: `Lup = 3 + length` bytes, `8 * Lup` steps.
- Down frame = the same shape, `Ldown = 3 + length` bytes, `2 * Ldown` steps, starting at step 8.
- `S = max(8 * Lup, 8 + 2 * Ldown)`. The console knows `Ldown` after step 11, the adapter knows `Lup` after step 15;
  the shortest frame has S = 24, so both know S in time.
- The adapter chooses its down frame at step 8, when it has the up header (hello or data).
- `length`: 0..64 each way. More is a header error.
- `crc`: CRC-8, polynomial 07H (x^8 + x^2 + x + 1), start value 00H, no reflection, no final XOR, over header, length
  and payload. Check value: the CRC of the ASCII text `123456789` is F4H.

### Headers

| Byte | Meaning |
|---|---|
| up `A0H or (seq << 2)` | data; `seq` (0..3) numbers the payload; bits 1-0 are 0 |
| up `C0H` | hello; payload = `wire version, mode` |
| down `50H or (seq << 2) or flags` | data; flags bit 0 = the adapter's WiFi side has its helper connection; bit 1 is 0 |
| down `30H or flags` | the answer to a hello; payload = `wire version, ...` (2 bytes or more; the firmware sends version, firmware major, minor) |

Modes in the hello: 0 = pipe (bytes go to the helper and come from it), 1 = echo (the adapter sends back every
payload byte it accepted), 2 = echo x2 (each accepted byte b comes back as b, b XOR FFH). 1 and 2 exist for the wire
test, and so does 3 = fill 64: for every accepted up payload of n bytes (n of 1 or more) the adapter queues exactly
64 bytes, `down[i] = up[i mod n] XOR ((i div n) * 55H and FFH)` for i = 0..63. Mode 3 with 24 bytes up is the gate's
run (24 up and 64 down in the same frame).

### Trailer

- Console, steps S and S+1: bits `1, 0` = I accept your frame; `0, 1` = I refuse it (wrong CRC, or no room).
- Adapter, the same two steps: nibbles `A, 5` = I accept your frame; `5, A` = I refuse it. Anything else is no verdict.
- The adapter's verdict at step S covers the up frame, whose last bit arrived at step `8 * Lup - 1` or earlier.

## 4. Delivery rules (both directions alike)

- A payload is sent again, unchanged and under the same `seq`, in every following frame until the other side accepts
  it. Then `seq` goes up by one (modulo 4) and the next payload may travel. A frame with `length` 0 carries nothing
  and does not use up a number.
- The receiver takes a payload when the CRC is right and `seq` differs from the last one it took; the same `seq`
  again is a copy (its accept was lost): accept it in the trailer, do not deliver it twice.
- A side counts its own frame as accepted when it has seen the other's accept. The receiver counts the payload as
  taken as soon as it has given its accept, heard or not: the console once it has driven both trailer steps, the
  adapter when it answers step S+1.
- A hello sets both sides to: next `seq` to send 0, last `seq` taken 3 (so 0 is new), nothing in flight, echo store
  empty. The adapter applies this when the hello's CRC is right; the console when the answer's CRC is right, the
  adapter accepted and the versions are equal. Until then the console sends only hellos.
- The console drops the link after 8 failed frames in a row (a refusal by the adapter does not count as a failure),
  empties its queues and starts again with a hello. An adapter that gets a data frame while it has no link answers
  the preamble and then F nibbles (a header error at the console), which leads to the same hello.

## 5. Time-outs

| What | Value | Who |
|---|---|---|
| Answer to a step | expected within a few microseconds; the console gives up after 1 ms (0.2 ms on the first step of a hello) | console, settable |
| Pause between two steps of a frame | at most 1 ms | console |
| Frame boundary | 2 ms without a step | adapter |
| One frame's whole time | the console's budget (4 ms in the wire test); the target is 2 ms for 24 up / 64 down | console |

The adapter never times out a step: it answers when the step comes. If it answers late, the console has already
given the frame up; the late TL edge is harmless because the console reads TL afresh at the start of every frame.

## 6. Error cases

| Case | Console | Adapter |
|---|---|---|
| Nothing answers step 0 | "no adapter"; one 0.2 ms probe a frame | - |
| Preamble wrong | frame abandoned at once (something else is on the plug) | - |
| Down header or length wrong | frame abandoned at once | - |
| Down CRC wrong | finishes the frame, trailer `0, 1` | sends the frame again |
| Up CRC wrong, or up header/length wrong | sees `5, A`, sends again | trailer `5, A`; delivers nothing |
| Trailer answer garbled or missing | sends the payload again under the same number | drops the copy, accepts it |
| No answer inside a frame | frame abandoned; next frame after the gap | starts at step 0 after the gap |
| Wire versions differ | stays down, shows both versions | answers hellos as usual |
| Console receive queue full | trailer `0, 1` (not an error) | sends again |

## 7. Step counts

`S + 2` steps a frame: 24 bytes up with up to 64 down: 218 steps. 64 up: 538. 0 up with 64 down: 144. For 218 steps
inside 2 ms a step may take 9 microseconds on average (not measured).

## 8. Open points to settle between the two sides

- Settled: no sync word; the knock (2a), then the 2 ms gap plus the fixed preamble. Data is valid before the TL edge
  (the firmware writes the nibble, then TL).
- CRC-8 lets about 1 damaged frame in 256 through: enough for the wire test (content is compared), to be widened
  before the real pipe.
- The 2 ms gap against the worst stall of the adapter's polling core once WiFi is running.
- The U line is GPIO3, which the USB-UART's TX wire also reaches: that wire must be off the board while the link
  runs (the firmware's own log leaves on GPIO1 and is not affected).
