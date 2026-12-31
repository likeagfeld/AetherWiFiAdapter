#!/bin/bash
# inside the ESP-IDF container, the repository at /src: in.sh up | self | offer a|b|c | names. The keys and certificates are made here and thrown away.
#   up     0.1.1 sent by hand, as the page sends it, to 0.1.0's slot code
#   self   0.1.0's own update code fetches 0.1.1; the power goes halfway
#   offer  0.1.1's own update code through every case
#   names  aether.local and the first firmware's name, before and after a change of address
set -euo pipefail
. "$IDF_PATH/export.sh" > /dev/null 2>&1; K=$1; P=${2:-}; mkdir -p /t; cp -r /src/fit/emu/$K/. /t/; W=/work/$K
app() { mkdir -p $W; rm -rf $W/main $W/components; cp -r /t/main /t/components /t/CMakeLists.txt /t/sdkconfig.defaults $W/; [ -e /t/partitions.csv ] && cp /t/partitions.csv $W/; cd $W; echo $1 > ver.txt
  [ -d build ] || idf.py set-target esp32 > cfg.log 2>&1 || { tail -40 cfg.log; exit 1; }
  idf.py reconfigure > cfg.log 2>&1 || { tail -40 cfg.log; exit 1; }
  ninja -C build all > n.log 2>&1 || { grep -B2 -A12 "error\|undefined" n.log | head -60; exit 1; }; }
flash() { (cd $W/build && python -m esptool --chip esp32 merge_bin --fill-flash-size 4MB -o $1 @flash_args | tail -1); }
if [ $K = names ]; then export IDF_COMPONENT_MANAGER=0; mkdir -p /t/out /t/components; cp -r /src/fit/mdns /t/components/mdns; cp /src/fit/burst/main/block.h /t/main/block.h
  app 0.1.1; flash /tmp/names.bin; cd /tmp; python3 /t/efuse.py; timeout 170 python3 /t/drive.py names /tmp/names.bin | tee /tmp/names.txt; exec python3 /src/fit/emu/judge_names.py /tmp/names.txt; fi
if [ $K != up ]; then bash /src/fit/emu/certs.sh /t; fi
if [ $K != offer ]; then bash /src/fit/image/in.sh > /tmp/image.txt 2>&1 || { tail -40 /tmp/image.txt; exit 1; }; mkdir /i; cp /work/o/aether-wifi-adapter-0.1.1.bin /i/; ls -l /i; app 0.1.0; flash /tmp/flash.bin; cp build/aether-wifi-adapter.bin /tmp/old.bin
else mkdir -p /t/img; for v in 0.1.1 0.1.2 0.1.3-crashtest 0.1.4-hangtest; do app $v; cp build/aether-wifi-adapter.bin /t/img/$v.bin; [ $v = 0.1.1 ] && flash /t/img/flash.bin; done; ls -l /t/img; fi
cd /tmp; python3 /t/efuse.py; r=0; python3 /t/drive.py run $([ $K = offer ] && echo $P || echo 0.1.1) | tee /tmp/run.txt || r=1
n=$(grep -c " ok  " /tmp/run.txt || true); echo "$K $P: $n checks passed, $(grep -c ' FAIL' /tmp/run.txt || true) failed, exit $r"
# red as well when a part ended early or another one ran in its place
case "$K $P" in "up ") m=15;; "self ") m=8;; "offer a") m=30;; "offer b") m=35;; "offer c") m=8;; *) echo "no such part"; exit 1;; esac
[ $r = 0 ] && [ $n -ge $m ] && grep -q " DONE *${P:+$P, }.*0 failed" /tmp/run.txt
