#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Aether WiFi Adapter: builds SATURNET 0.7 for the adapter inside the container. Run by tools/build.sh.
#   control : his source alone (only -DPLACA_BLUERETRO), to compare with the image he shipped
#   test    : his source + the marked additions, renamed for the adapter's web update
set -e
MODE=$1; JOBS=${JOBS:-2}; TAG=${TAG:-t2}
# BASE: 07 = SATURNET 0.7 (the build that ran on the adapter; our log ring), 071 = SATURNET 0.7.1 (his log ring)
BASE=${BASE:-07}
case $BASE in
  07)  SKN=saturnet_07;  VER=0.7;   SUMS=UPSTREAM.md5;     KI=ino;    KR=red;    EXTRA="" ;;
  071) SKN=saturnet_071; VER=0.7.1; SUMS=UPSTREAM-071.md5; KI=ino071; KR=red071; EXTRA="-DAETHER_HIS_LOG" ;;
  *) echo "BASE must be 07 or 071"; exit 2 ;;
esac
export ARDUINO_DIRECTORIES_DATA=/a/data ARDUINO_DIRECTORIES_DOWNLOADS=/a/dl ARDUINO_DIRECTORIES_USER=/a/user
CLI=/a/bin/arduino-cli
S=/src/saturnet; W=/a/work/$MODE; [ "$BASE" = 07 ] || W=/a/work/$MODE-$BASE; SK=$W/$SKN; OUT=/src/out/saturnet
rm -rf "$SK" "$W/out"; mkdir -p "$SK" "$W/out" "$OUT"

echo "== host tests"
mkdir -p $W/t
if [ "$MODE" = test ]; then
  gcc -std=c11 -Wall -Wextra -Werror -O1 -I$S/aether -I/src/firmware/components/aw_core/include -o $W/t/test_ring \
      $S/tests/test_ring.c $S/aether/ae_ring.c /src/firmware/components/aw_core/aw_portal.c /src/firmware/components/aw_core/aw_sha256.c
  $W/t/test_ring
  python3 -I $S/tests/test_relabel.py
  python3 -I $S/tests/test_apply.py
fi

cp $S/upstream/$SKN/* "$SK"/
( cd $S/upstream && md5sum -c ../$SUMS --quiet ) && echo "upstream files match $SUMS"
FLAGS="-DPLACA_BLUERETRO"
if [ "$MODE" = test ]; then
  FLAGS="$FLAGS $EXTRA"
  # LIST=1: eaudunord's dial list on the adapter (aether_list.cpp). Not built before 2026-12-24.
  if [ "${LIST:-0}" = 1 ]; then FLAGS="$FLAGS -DAETHER_LIST"; fi
  python3 -I $S/tools/apply_lines.py $KI $S/upstream/$SKN/$SKN.ino "$SK/$SKN.ino"
  python3 -I $S/tools/apply_lines.py $KR $S/upstream/$SKN/red.h "$SK/red.h"
  cp $S/aether/aether_shim.h $S/aether/aether_shim.cpp $S/aether/aether_priv.h $S/aether/aether_list.cpp $S/aether/aether_net.h $S/aether/ae_ring.h $S/aether/ae_ring.c "$SK"/
  for m in ae_dial ae_door ae_ini ae_auth ae_list ae_store; do cp $S/aether/$m.h $S/aether/$m.c "$SK"/; done
  cp /src/firmware/components/aw_core/aw_portal.c /src/firmware/components/aw_core/aw_sha256.c \
     /src/firmware/components/aw_core/include/aw_portal.h /src/firmware/components/aw_core/include/aw_sha256.h "$SK"/
fi
echo "== compile ($MODE)"
$CLI compile --fqbn "${FQBN:-esp32:esp32:esp32}" --jobs $JOBS --warnings default \
  --build-property "compiler.cpp.extra_flags=$FLAGS" --build-property "compiler.c.extra_flags=$FLAGS" \
  --build-path $W/build --output-dir $W/out "$SK"
ls -l $W/out
APP=$W/out/$SKN.ino.bin
python3 -I /src/saturnet/tools/relabel.py $APP $W/out/relabel-probe.bin probe probe >/dev/null && echo "image is whole (checksum + SHA-256)"
python3 -m esptool --chip esp32 image_info $APP 2>/dev/null | grep -i "project\|app version\|esp-idf\|segments\|checksum\|validation\|Minimal\|Maximal\|Flash" || true
if [ "$MODE" = control ]; then
  cp $APP $OUT/control-his-source-only-$VER.bin
else
  python3 -I $S/tools/relabel.py $APP $W/out/saturnet-$VER-aether-$TAG.bin aether-wifi-adapter saturnet-$VER-$TAG+aether
  python3 -I $S/tests/test_relabel.py $APP
  echo "== the adapter's own upload checker (as flashed with 0.1.0) on the PC"
  gcc -std=c11 -O1 -I/src/out/saturnet/.upd -o $W/t/upd_check $S/tests/upd_check.c /src/out/saturnet/.upd/aw_update.c /src/out/saturnet/.upd/aw_sha256.c
  $W/t/upd_check $W/out/saturnet-$VER-aether-$TAG.bin 0x1E0000
  $W/t/upd_check $APP 0x1E0000 && { echo "the unrenamed image must be refused"; exit 1; } || echo "(refusal of the unrenamed image: as intended)"
  cp $W/out/saturnet-$VER-aether-$TAG.bin $OUT/
  cp $W/build/$SKN.ino.map $OUT/saturnet-$VER-aether-$TAG.map 2>/dev/null || true
  NM=$(find /a/data/packages/esp32/tools -name "xtensa-esp32-elf-nm" | head -1)
  $NM $W/build/$SKN.ino.elf | grep -i " verifyRollbackLater\| initVariant\| aetherSerial\| aetherCable\| aeDoor\| esp_ota_mark_app_valid_cancel_rollback" || true
fi
( cd $OUT && md5sum *.bin && sha256sum *.bin && ls -l *.bin ) | tee $OUT/SUMS-$MODE-$BASE.txt
