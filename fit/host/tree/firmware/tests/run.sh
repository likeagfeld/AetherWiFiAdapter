#!/bin/sh
# Host tests of the hardware-free code (framing, link layer, update checker, portal logic).
# Needs only a C compiler. Exits non-zero on any failure. CORE=<dir> tests another copy of aw_core.
set -u
cd "$(dirname "$0")"
CORE=${CORE:-../components/aw_core}
CC=${CC:-gcc}
OUT=${OUT:-/tmp/aw-tests}
CFLAGS="-I$OUT -std=gnu11 -O1 -g -Wall -Wextra -Werror -D_GNU_SOURCE -fsanitize=address,undefined -fno-sanitize-recover=all -I$CORE/include"
mkdir -p "$OUT"
TESTS="crc8 link update pieces portal"
python3 gen_vectors.py ../../docs/vectors.json "$OUT/vectors.h" || exit 1
rc=0
python3 test_wifi_choice.py || rc=1
python3 test_names.py || rc=1
for t in $TESTS; do
    if $CC $CFLAGS test_$t.c "$CORE"/*.c -o "$OUT/test_$t"; then
        "$OUT/test_$t" || rc=1
    else
        rc=1
    fi
done
# which slot is written, by the firmware's layout: the chip's own file with a stand-in for ESP-IDF (stubs-ota)
if $CC $CFLAGS -Istubs-ota -I../main/net test_ota.c "$CORE"/*.c -o "$OUT/test_ota"; then
    for p in aether-wifi-adapter aether-wifi-adapter-one aether-wifi-adapter-door aether-wifi-adapter-two other; do "$OUT/test_ota" $p || rc=1; done
else
    rc=1
fi
# from the form to the WiFi driver: the chip's own files again (stubs-join). NET=<dir> tests another copy of them
if $CC $CFLAGS -Istubs-join -I"${NET:-../main/net}" -I../main/net test_join.c "$CORE"/*.c -o "$OUT/test_join"; then
    "$OUT/test_join" || rc=1
else
    rc=1
fi
python3 test_channel.py || rc=1
[ $rc -eq 0 ] && echo "HOST TESTS: PASS" || echo "HOST TESTS: FAIL"
exit $rc
