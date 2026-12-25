#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Aether WiFi Adapter: the Part 1 host tests. One process at a time, a few seconds, no container.
#   CC=<c compiler> NETLINK_PY=<eaudunord's netlink.py> NETLINK_INI=<his netlink_config.ini> DOOR_PY=<aether_wifi_helper.py> sh saturnet/tests/run_host.sh
# DOOR_PY: the helper's WiFi door, which lives in Aether; it judges the hello lines.
# SAN: checker flags; the default (undefined-behaviour traps) needs no library. The address checker is not in
# every Windows gcc: where it is, run once with SAN="-fsanitize=address,undefined".
# The oracle (expectations taken from running netlink.py and Python's configparser) is made first; without the
# three files the tests that need it cannot run and the script says so and fails.
set -u
cd "$(dirname "$0")/.."
CC=${CC:-gcc}
PY=${PY:-python}
OUT=${OUT:-../out/host}
CORE=../firmware/components/aw_core
mkdir -p "$OUT"
if [ -z "${NETLINK_PY:-}" ] || [ -z "${NETLINK_INI:-}" ] || [ -z "${DOOR_PY:-}" ]; then echo "HOST TESTS: NOT RUN (set NETLINK_PY, NETLINK_INI and DOOR_PY)"; exit 2; fi
"$PY" -I tools/gen_oracle.py "$NETLINK_PY" "$NETLINK_INI" "$OUT/oracle.h" "$DOOR_PY" || { echo "HOST TESTS: FAIL (oracle)"; exit 1; }
CFLAGS="-std=c11 -O1 -g -Wall -Wextra -Werror -Wshadow -Wconversion -Wno-sign-conversion -I aether -I tests -I $OUT -I $CORE/include ${SAN--fsanitize=undefined -fsanitize-undefined-trap-on-error}"
rc=0; ran=0
for t in ini dial auth store door upd list; do
    src="aether/ae_ini.c aether/ae_dial.c aether/ae_auth.c aether/ae_store.c aether/ae_door.c aether/ae_upd.c aether/ae_list.c aether/ae_ring.c $CORE/aw_sha256.c $CORE/aw_portal.c"
    if $CC $CFLAGS tests/test_$t.c $src -o "$OUT/test_$t"; then
        "$OUT/test_$t" || rc=1
        ran=$((ran + 1))
    else
        echo "test_$t: DID NOT COMPILE"; rc=1
    fi
done
# The 0.7 build's own log ring (test written before Part 1; it does not pass -Wconversion on a 64-bit PC, so without it).
if $CC -std=c11 -O1 -g -Wall -Wextra -Werror -I aether -I $CORE/include tests/test_ring.c aether/ae_ring.c $CORE/aw_portal.c $CORE/aw_sha256.c -o "$OUT/test_ring"; then
    "$OUT/test_ring" || rc=1
    ran=$((ran + 1))
else
    echo "test_ring: DID NOT COMPILE"; rc=1
fi
# The Aether disc's call through SATURNET's real modem.h (upstream file, code unchanged) and aether_net.h.
CXX=${CXX:-g++}
for c in ae_dial ae_door ae_ini ae_auth; do $CC $CFLAGS -c aether/$c.c -o "$OUT/$c.o" || rc=1; done
for base in "saturnet_07" "saturnet_071 -DAETHER_HIS_LOG" "saturnet_071 -DAETHER_HIS_LOG -DAETHER_LIST"; do
    if $CXX -std=gnu++17 -O1 -g -Wall -Wextra -Werror -Wno-unused-function -Wno-unused-variable -I tests/fake -I tests -I aether -I upstream/$base ${SAN--fsanitize=undefined -fsanitize-undefined-trap-on-error} \
        tests/test_route.cpp "$OUT/ae_dial.o" "$OUT/ae_door.o" "$OUT/ae_ini.o" "$OUT/ae_auth.o" -o "$OUT/test_route" 2>"$OUT/route.err"; then
        echo "his $base:"; "$OUT/test_route" || rc=1
        ran=$((ran + 1))
    else
        head -30 "$OUT/route.err"; echo "test_route ($base): DID NOT COMPILE"; rc=1
    fi
done
"$PY" -I tests/test_apply.py || rc=1
"$PY" -I tests/test_relabel.py || rc=1
[ $rc -eq 0 ] && echo "HOST TESTS: PASS ($ran programs)" || echo "HOST TESTS: FAIL"
exit $rc
