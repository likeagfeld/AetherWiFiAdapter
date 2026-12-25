# The helper door's wire (version 1)

How the adapter hands an Aether disc's call (7926) to an Aether Online helper on a DreamPi or PC in the house.
The door itself (`aether_wifi_helper.py`, a wrapper around the helper) lives in
[Aether](https://github.com/likeagfeld/Aether), not here. The adapter's half is `saturnet/aether/ae_door.c`
and `aether_net.h` (and `firmware/main/net/aw_pipe.c` in the own firmware).

One TCP connection = one call. Default port 20031.

- Adapter, within 3 s of connecting: `AWA 1 <firmware> <adapter id> [<token>]\n`
- Door: `AWH 1 <helper VERSION> OK\n`, then the console's bytes both ways, untouched;
  or `AWH 1 <helper VERSION> NO <wire|token|hello>\n` and the connection is closed.
- Connect = the console dials. The adapter closing = it hung up. The door closing = the helper hung up; the
  adapter connects again for the next call. A new connection replaces the one before it: it is the same console.
- The door may be run with no hello lines at all (bytes only).

State: host-tested against the door's own check of the hello line and through SATURNET's real `modem.h`
(`saturnet/tests`). Not recorded as run on hardware.
