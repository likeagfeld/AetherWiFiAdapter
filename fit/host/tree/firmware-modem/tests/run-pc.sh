#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# The modem module's PC tests: sh firmware-modem/tests/run-pc.sh <scratch dir>   (no container, no build lock)
# UPSTREAM=<dir holding saturnet_07 and saturnet_071>: only for a copy of this folder made elsewhere.
# AEL=<the integrator's helper/link folder> (ael_con, read only). P2=<its saturnet folder>: the helper library
# test_help links (default: two levels above AEL).
# DEFS="-DAW_MODEM_QUEUE_DOWN=1024 -DAW_MODEM_QUEUE_UP=256": other queue sizes (powers of two).
# NET_CALLS=<n>: how many made-up calls (default 300; a process each). Every test runs; the exit code says if all passed.
set -u
case $(uname -s) in MINGW*|MSYS*) echo "not with this PC's own compiler: run it in a container"; exit 2;; esac
T=$1
M=$(cd "$(dirname "$0")/.." && pwd)
U=${UPSTREAM:-../../saturnet/upstream}
AEL=${AEL:-$M/../../int-work/saturnet/helper/link}
DEFS=${DEFS:-}
mkdir -p "$T"
CC="gcc -std=c11 -O1 -g -c -Wall -Wextra -Werror -Wconversion -fstack-usage $DEFS"
CXX="g++ -std=gnu++17 -O1 -g -Wall -Wextra -Wno-unused-function -Wno-unused-variable -Wno-unused-but-set-variable -Wno-sign-compare $DEFS"
bad=0
CORE=${CORE:-$M/../firmware/components/aw_core}
P2=${P2:-$AEL/../..}                 # the helper library's saturnet folder (helper/p2, helper/link): read only
FWL=$M/../saturnet/aether/fw
for f in $(cd "$M" && ls aw_*.c); do $CC -I"$M/../saturnet/aether" -I"$AEL" -I"$CORE/include" -I"$P2/helper/p2" -I"$FWL" "$M/$f" -o "$T/${f%.c}.o" || exit 2; done
# the two-links rule against the link header of the installed firmware too (the images are built on that source,
# which has no pipe mode): BASE_REV, default 8fe2ab3
mkdir -p "$T/base" && for f in include/aw_link.h include/aw_crc8.h aw_link.c aw_crc8.c; do git -C "$M" show "${BASE_REV:-8fe2ab3}:firmware/components/aw_core/$f" > "$T/base/$(basename $f)" || exit 2; done
$CC -I"$T/base" "$M/aw_share.c" -o "$T/aw_share_base.o" || { echo "aw_share.c does not compile against the installed firmware's aw_link.h"; exit 2; }
# the frame layer, against upstream's modem.h driven by its own byte loop
$CXX "-DREF_MODEM_H=\"$U/saturnet_071/modem.h\"" "$M/tests/test_frame.cpp" "$T/aw_modem.o" "$T/aw_frame.o" -o "$T/test_frame.exe" || exit 2
"$T/test_frame.exe" || bad=1
# the two kinds of frame: SATURNET's games and Aether's discs on one plug
gcc -std=c11 -O2 -Wall -Wextra -Werror "$M/tests/test_head.c" "$T/aw_frame.o" "$T/aw_modem.o" "$T/aw_wire.o" -o "$T/test_head.exe" || exit 2
"$T/test_head.exe" || bad=1
gcc -std=c99 -O2 -Wall -Wextra -Werror -I"$M" "$M/tests/test_small.c" "$M/aw_frame.c" -o "$T/test_small.exe" || exit 2
"$T/test_small.exe" || bad=1
# the firmware's own update: every case with a model of the server, the flash and the boot loader; then each rule taken out once
AE=$M/../saturnet/aether
gcc -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-clobbered -I"$M" -I"$AE" -I"$CORE/include" -I"$M/../saturnet/tests" "$M/tests/test_self.c" "$M/aw_self.c" "$M/aw_offer.c" "$M/aw_modem.c" "$AE/ae_upd.c" "$CORE/aw_update.c" "$CORE/aw_sha256.c" -o "$T/test_self.exe" || exit 2
"$T/test_self.exe" || bad=1
# the bits on the cable, against upstream's enlace2.h; the two links on one plug; SHAPES="<emulator adapter reports>"
gcc -std=c11 -O1 -g -c -I"$CORE/include" "$CORE/aw_link.c" -o "$T/core_link.o" || exit 2
gcc -std=c11 -O1 -g -c -I"$CORE/include" "$CORE/aw_crc8.c" -o "$T/core_crc8.o" || exit 2
$CXX -I"$CORE/include" "-DREF_MODEM_H=\"$U/saturnet_071/modem.h\"" "-DREF_WIRE_H=\"$U/saturnet_071/enlace2.h\"" "$M/tests/test_wire.cpp" "$T/aw_modem.o" "$T/aw_frame.o" "$T/aw_wire.o" "$T/aw_share.o" "$T/core_link.o" "$T/core_crc8.o" -o "$T/test_wire.exe" || exit 2
"$T/test_wire.exe" ${SHAPES:-} > "$T/wire.txt"; [ $? = 0 ] || bad=1
# the same test with the installed firmware's own link layer (what the images carry)
gcc -std=c11 -O1 -g -c -I"$T/base" "$T/base/aw_link.c" -o "$T/base_link.o" && gcc -std=c11 -O1 -g -c -I"$T/base" "$T/base/aw_crc8.c" -o "$T/base_crc8.o" || exit 2
$CXX -I"$T/base" "-DREF_MODEM_H=\"$U/saturnet_071/modem.h\"" "-DREF_WIRE_H=\"$U/saturnet_071/enlace2.h\"" "$M/tests/test_wire.cpp" "$T/aw_modem.o" "$T/aw_frame.o" "$T/aw_wire.o" "$T/aw_share_base.o" "$T/base_link.o" "$T/base_crc8.o" -o "$T/test_wire_base.exe" || exit 2
"$T/test_wire_base.exe" > "$T/wire_base.txt"; [ $? = 0 ] || bad=1
grep "^FAIL" "$T/wire_base.txt" | head -10; echo "with the installed firmware's link: $(tail -1 "$T/wire_base.txt")"
cut -c1-240 "$T/wire.txt"
# the port core's loop as an image gets it: the base's source staged as build-meas.sh does, the chip's own headers taken off
mkdir -p "$T/port/main" && git -C "$M/.." archive "${BASE_REV:-8fe2ab3}" firmware | tar -x -C "$T/port" || exit 2
python -I "$M/../firmware-meas/tools/apply.py" "$T/port/firmware" && python -I "$M/../firmware/tools/apply_upload.py" "$M/../firmware" "$T/port/firmware" && python -I "$M/chip/apply_modem.py" "$T/port/firmware" || exit 2
mkdir -p "$T/port/now" "$T/port/old" && : > "$T/port/sdkconfig.h"
grep -v '^#include "\(driver\|esp_\|freertos\|soc\|net\)' "$T/port/firmware/main/aw_port.c" > "$T/port/now/port_staged.c"
# and with the two reads the other way round: the test must see it
python -I - "$T/port/now/port_staged.c" "$T/port/old/port_staged.c" <<'PY' || exit 2
import sys
s = open(sys.argv[1]).read()
a, b = [[x + "\n" for x in s.split("\n") if x.startswith("        uint32_t %s = REG_READ(" % r)] for r in ("in0", "in1")]
assert len(a) == len(b) == 1
a, b = a[0], b[0]
open(sys.argv[2], "w", newline="\n").write(s.replace(b, "").replace(a, a + b))
PY
for d in now old; do gcc -std=gnu11 -O2 -Wall -Wextra -Werror -I"$T/port/$d" -I"$T/port" -I"$T/port/firmware/main" -I"$T/base" -I"$M" "$M/tests/test_port.c" "$T/aw_wire.o" "$T/aw_frame.o" "$T/aw_share_base.o" "$T/base_link.o" "$T/base_crc8.o" -o "$T/test_port_$d.exe" || exit 2; done
python -I "$M/tests/test_stage.py" "$T/port/firmware" && python -I "$M/tests/test_stage.py" "$M/../firmware" || bad=1
"$T/test_port_now.exe" || bad=1
"$T/test_port_old.exe" data-first > "$T/port_old.txt" || bad=1
grep "FAIL\|failed" "$T/port_old.txt"
# the Saturn's own menu reading the port is not the Saturn speaking
gcc -std=c11 -O2 -Wall -Wextra -Werror -I"$M" -I"$CORE/include" "$M/tests/test_poll.c" "$T/aw_shell.o" "$T/aw_side.o" "$T/aw_door.o" "$T/aw_call.o" "$T/aw_modem.o" "$T/aw_wire.o" "$T/aw_frame.o" "$T/aw_share.o" "$T/core_link.o" "$T/core_crc8.o" "$AEL/ael_con.c" -I"$AEL" -o "$T/test_poll.exe" || exit 2
"$T/test_poll.exe" || bad=1
# the pace between a built-in helper and the modem
gcc -std=c11 -O1 -g -Wall -Wextra -Werror $DEFS -I"$AEL" "$M/tests/test_door.c" "$T/aw_door.o" "$T/aw_modem.o" "$AEL/ael_con.c" -o "$T/test_door.exe" || exit 2
"$T/test_door.exe" || bad=1
# the log's ring and the capture's records in word memory
gcc -std=c11 -O1 -g -Wall -Wextra -Werror -I"$M" -I"$M/../firmware-meas" "$M/tests/test_words.c" "$T/aw_words.o" -o "$T/test_words.exe" || exit 2
"$T/test_words.exe" || bad=1
# the free memory's true low point
gcc -std=c11 -O1 -g -Wall -Wextra -Werror "$M/tests/test_low.c" "$T/aw_low.o" -o "$T/test_low.exe" || exit 2
"$T/test_low.exe" || bad=1
# a game's figures
gcc -std=c11 -O1 -g -Wall -Wextra -Werror "$M/tests/test_fig.c" "$T/aw_fig.o" -o "$T/test_fig.exe" || exit 2
"$T/test_fig.exe" || bad=1
# the network side's turn (aw_shell) with a stand-in core that has p2_core_leave and p2_core_quiet
gcc -std=c11 -O1 -g -Wall -Wextra -Werror $DEFS -I"$AEL" -I"$CORE/include" "$M/tests/test_shell.c" "$T/aw_shell.o" "$T/aw_side.o" "$T/aw_door.o" "$T/aw_call.o" "$T/aw_modem.o" "$T/aw_wire.o" "$T/aw_frame.o" "$AEL/ael_con.c" -o "$T/test_shell.exe" || exit 2
"$T/test_shell.exe" || bad=1
# without the hold of a dial before the WiFi it must fail
gcc -std=c11 -O1 -g -w -DHOLD=0 $DEFS -I"$AEL" -I"$CORE/include" "$M/tests/test_shell.c" "$T/aw_shell.o" "$T/aw_side.o" "$T/aw_door.o" "$T/aw_call.o" "$T/aw_modem.o" "$T/aw_wire.o" "$T/aw_frame.o" "$AEL/ael_con.c" -o "$T/test_shell0.exe" || exit 2
"$T/test_shell0.exe" > "$T/shell0.txt" && { bad=1; echo "test_shell: a dial before the WiFi was NOT MISSED without its hold"; }
# with the modem's own 40 s for a held dial the console has given up before the word: it must fail
gcc -std=c11 -O1 -g -w -DAW_MODEM_HELD_MS=40000u $DEFS -I"$AEL" -I"$CORE/include" "$M/tests/test_shell.c" "$M/aw_modem.c" "$T/aw_shell.o" "$T/aw_side.o" "$T/aw_door.o" "$T/aw_call.o" "$T/aw_wire.o" "$T/aw_frame.o" "$AEL/ael_con.c" -o "$T/test_shell40.exe" || exit 2
"$T/test_shell40.exe" > "$T/shell40.txt" && { bad=1; echo "test_shell: a held dial's late word was NOT MISSED"; }
# the built-in helper at the door: aw_help with the real helper library and the real platform layer (aefw.c)
lib="$CORE/aw_sha256.c $AEL/ael_link.c $AEL/ael_msg.c $AEL/ael_con.c $FWL/aefw.c"
for f in "$P2"/helper/p2/p2_*.c; do lib="$lib $f"; done
mkdir -p "$T/p2lib"
(cd "$T/p2lib" && gcc -std=gnu11 -O1 -g -c -I"$P2/helper/p2" -I"$AEL" -I"$CORE/include" -I"$FWL" $lib) || exit 2
gcc -std=gnu11 -O1 -g -Wall -Wextra -Werror $DEFS -I"$P2/helper/p2" -I"$AEL" -I"$CORE/include" -I"$FWL" "$M/tests/test_help.c" "$T/aw_help.o" "$T/aw_live.o" "$T/aw_fig.o" "$T/aw_shell.o" "$T/aw_side.o" "$T/aw_door.o" "$T/aw_call.o" "$T/aw_modem.o" "$T"/p2lib/*.o -o "$T/test_help.exe" -lm || exit 2
"$T/test_help.exe" || bad=1
# the matchmaker's connection kept (AEFW_KEEP): the layer's rule against a scripted port, the layer's older test with
# the option on, and the helper at the door again with it (the questions of a game on the standing connection,
# the question's own task)
SAT="$M/../saturnet"
gcc -std=c11 -O1 -g -Wall -Wextra -Werror -Wshadow -Wconversion -Wno-sign-conversion -DAEFW_KEEP -I"$FWL" -I"$P2/helper/p2" -I"$SAT/tests" "$SAT/tests/fw/test_fw_keep.c" "$FWL/aefw.c" -o "$T/test_fw_keep.exe" || exit 2
"$T/test_fw_keep.exe" || bad=1
gcc -std=c11 -O1 -g -Wall -Werror -DAEFW_KEEP -I"$FWL" -I"$P2/helper/p2" -I"$SAT/tests" "$SAT/tests/fw/test_fw_core.c" "$FWL/aefw.c" -o "$T/test_fw_core_keep.exe" || exit 2
"$T/test_fw_core_keep.exe" > "$T/fw_core_keep.txt" || bad=1
sed 's/^/with the option on: /' "$T/fw_core_keep.txt"
mkdir -p "$T/keep"
gcc -std=c11 -O1 -g -c -DAEFW_KEEP -I"$P2/helper/p2" "$FWL/aefw.c" -o "$T/keep/aefw.o" || exit 2
gcc -std=c11 -O1 -g -c -Wall -Wextra -Werror -Wconversion -DAEFW_KEEP -I"$AEL" -I"$CORE/include" -I"$P2/helper/p2" -I"$FWL" "$M/aw_help.c" -o "$T/keep/aw_help.o" "$T/aw_live.o" "$T/aw_fig.o" || exit 2
gcc -std=gnu11 -O1 -g -Wall -Wextra -Werror -DAEFW_KEEP $DEFS -I"$P2/helper/p2" -I"$AEL" -I"$CORE/include" -I"$FWL" "$M/tests/test_help.c" "$T/keep/aw_help.o" "$T/aw_live.o" "$T/aw_fig.o" "$T/keep/aefw.o" "$T/aw_shell.o" "$T/aw_side.o" "$T/aw_door.o" "$T/aw_call.o" "$T/aw_modem.o" $(ls "$T"/p2lib/*.o | grep -v '/aefw.o$') -o "$T/test_help_keep.exe" -lm || exit 2
"$T/test_help_keep.exe" > "$T/help_keep.txt" || bad=1
sed 's/^/with the option on: /' "$T/help_keep.txt"
echo "not here, on our own PC: test_modem, test_side, test_net, test_ahead and the programs that talk to a real adapter; mutate_self has its own job"
exit $bad
