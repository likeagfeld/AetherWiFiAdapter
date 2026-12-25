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
TESTS="crc8 link update portal"
python3 gen_vectors.py ../../docs/vectors.json "$OUT/vectors.h" || exit 1
rc=0
for t in $TESTS; do
    if $CC $CFLAGS test_$t.c "$CORE"/*.c -o "$OUT/test_$t"; then
        "$OUT/test_$t" || rc=1
    else
        rc=1
    fi
done
[ $rc -eq 0 ] && echo "HOST TESTS: PASS" || echo "HOST TESTS: FAIL"
exit $rc
