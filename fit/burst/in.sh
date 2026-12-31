#!/bin/bash
# inside the ESP-IDF container, the repository at /src: the burst with the old queue (16) and the new one (8), two runs each, on the emulated chip
set -euo pipefail
. "$IDF_PATH/export.sh" > /dev/null 2>&1; export IDF_COMPONENT_MANAGER=0
W=/work/burst; mkdir -p $W/components /t; cp -r /src/fit/burst/. $W/; cp -r /src/fit/mdns $W/components/mdns; cd $W; mkdir -p /t/out
for q in 16 8; do { cat sdkconfig.defaults; echo CONFIG_MDNS_ACTION_QUEUE_LEN=$q; } > d$q
  idf.py -B b$q -DIDF_TARGET=esp32 -DSDKCONFIG=$W/s$q -DSDKCONFIG_DEFAULTS=$W/d$q reconfigure > c$q.log 2>&1 || { tail -40 c$q.log; exit 1; }
  grep -x "CONFIG_MDNS_ACTION_QUEUE_LEN=$q" s$q; ninja -C b$q all > n$q.log 2>&1 || { grep -B2 -A12 "error\|undefined" n$q.log | head -60; exit 1; }
  (cd b$q && python -m esptool --chip esp32 merge_bin --fill-flash-size 4MB -o /tmp/q$q.bin @flash_args > /dev/null); done
cd /tmp; python3 $W/efuse.py
for r in 1 2; do for q in 16 8; do echo "== queue $q, run $r"; timeout 150 python3 $W/drive.py q$q-$r /tmp/q$q.bin | tee /t/out/q$q-$r.txt || true; done; done
python3 $W/judge.py /t/out
