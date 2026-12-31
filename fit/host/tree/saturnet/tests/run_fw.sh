#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Aether WiFi Adapter, Part 2: the platform layer's host tests (Linux: they use BSD sockets and threads).
#   CC=<c compiler> sh saturnet/tests/run_fw.sh          last line: FW HOST TESTS: PASS (n programs) | FAIL
# SAN: checker flags (default: the address and undefined checkers). The stack figure is taken from a run without them.
set -u
cd "$(dirname "$0")/.."
CC=${CC:-gcc}; PY=${PY:-python3}; OUT=${OUT:-../out/host/fw}
mkdir -p "$OUT"
CFLAGS="-std=c11 -O1 -g -Wall -Wextra -Werror -Wshadow -Wconversion -Wno-sign-conversion -I aether/fw -I helper/p2 -I tests"
SAN=${SAN--fsanitize=address,undefined -fno-sanitize-recover=undefined}
rc=0; ran=0
build_run() {   # name, extra flags, sources...
    name=$1; extra=$2; shift 2
    if $CC $CFLAGS $extra "$@" -o "$OUT/$name" -lpthread 2>"$OUT/$name.err"; then
        "$OUT/$name" || rc=1
        ran=$((ran + 1))
    else
        head -12 "$OUT/$name.err"; echo "$name: DID NOT BUILD"; rc=1
    fi
}
build_run test_fw_core "$SAN" tests/fw/test_fw_core.c aether/fw/aefw.c
build_run test_fw_core_pow "$SAN -DWITH_POW" tests/fw/test_fw_core.c aether/fw/aefw.c
build_run test_fw_keep "$SAN -DAEFW_KEEP" tests/fw/test_fw_keep.c aether/fw/aefw.c
build_run test_fw_core_keep "$SAN -DAEFW_KEEP -Wno-missing-field-initializers" tests/fw/test_fw_core.c aether/fw/aefw.c
build_run test_fw_host "$SAN -Wl,--wrap=setsockopt" tests/fw/test_fw_host.c aether/fw/aefw.c aether/fw/aefw_sock.c aether/fw/aefw_host.c
build_run test_fw_host_plain "-Wl,--wrap=setsockopt" tests/fw/test_fw_host.c aether/fw/aefw.c aether/fw/aefw_sock.c aether/fw/aefw_host.c
# the real portable power, once the library has it: the harness against the routine it will time on the chip
if [ -f helper/p2/p2_crypto.c ]; then
    build_run test_fw_core_realpow "$SAN -DREAL_POW -I ../firmware/components/aw_core/include" tests/fw/test_fw_core.c aether/fw/aefw.c helper/p2/p2_crypto.c ../firmware/components/aw_core/aw_sha256.c
fi
"$PY" -I tests/fw/test_fw_tools.py || rc=1
[ $rc -eq 0 ] && echo "FW HOST TESTS: PASS ($ran programs)" || echo "FW HOST TESTS: FAIL"
exit $rc
