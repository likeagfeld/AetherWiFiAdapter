#!/bin/bash
# inside the ESP-IDF container, the repository at /src: in.sh image | home. A measuring build of 0.1.1: the pads' mark on and off by command, no self-update. Not for players.
#   image  builds it and looks into the finished file
#   home   its switches, and every way back to the firmware in the first place, on the emulated chip; from the very files the image is built from
set -euo pipefail
. "$IDF_PATH/export.sh" > /dev/null 2>&1; S=/src/fit/game/firmware; N=$S/main/net
if [ $1 = image ]; then
  W=/work/meas; O=/work/o; mkdir -p $W $O; cp -r $S/. $W/; mkdir -p $W/managed_components; cp -r /src/fit/mdns $W/managed_components/espressif__mdns; cd $W; V=$(cat version.txt)
  python /src/fit/image/mkcfg.py /src/saturnet/upstream/saturnet_071/red.h main/net/aw_mchip_cfg.h
  idf.py -B build -D SDKCONFIG=build/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.meas" reconfigure > cfg.log 2>&1 || { tail -40 cfg.log; exit 1; }
  ninja -C build -j4 all > ninja.log 2>&1 || { grep -B2 -A12 -E "error|undefined" ninja.log | grep -v "aw_mchip_cfg" | head -60; exit 1; }
  cp build/aether-wifi-adapter.bin $O/m.bin; (cd $O; stat -c '%s %n' m.bin; sha256sum m.bin); idf.py -B build size 2>/dev/null | sed -n '/Memory Type/,$p'
  exec python /src/fit/game/look.py $O/m.bin $V
fi
W=/work/way; mkdir -p $W /t/img /t/main /t/components; cp -r /src/fit/game/emu/. /t/; cp -r $S/components/aw_core /t/components/; mv /t/aw_core.CMakeLists.txt /t/components/aw_core/CMakeLists.txt
for f in aw_store.c aw_ota.c aw_way.c aw_way.h aw_net.h aw_upload.h; do cp $N/$f /t/main/; done; for f in aefw_sock.c aefw.h aw_fig.c aw_fig.h; do cp $S/components/aw_helper/$f /t/main/; done
cp -r /t/main /t/components /t/CMakeLists.txt /t/sdkconfig.defaults /t/partitions.csv $W/; cd $W; echo 0.2.0 > ver.txt; idf.py set-target esp32 > cfg.log 2>&1 || { tail -40 cfg.log; exit 1; }
for v in 0.2.0 0.2.0-measuring; do echo $v > ver.txt; idf.py reconfigure > cfg.log 2>&1 || { tail -40 cfg.log; exit 1; }; ninja -C build all > n.log 2>&1 || { grep -B2 -A12 "error\|undefined" n.log | head -90; exit 1; }; cp build/aether-wifi-adapter.bin /t/img/$v.bin
  if [ $v = 0.2.0 ]; then (cd build && python -m esptool --chip esp32 merge_bin --fill-flash-size 4MB -o /t/img/flash.bin @flash_args | tail -1); fi; done
python3 -c '
b = bytearray(open("/t/img/flash.bin", "rb").read()); m = open("/t/img/0.2.0-measuring.bin", "rb").read(); b[0x1F0000:0x1F0000 + len(m)] = m
for f in ("/t/img/flash.bin", "/tmp/f1.bin", "/tmp/f2.bin", "/tmp/f3.bin"): open(f, "wb").write(b)'
cd /tmp; python3 /t/efuse.py; for i in 1 2 3; do cp efuse.bin efuse$i.bin; (for t in 1 2 3; do cp /t/img/flash.bin f$i.bin; e=0; python3 /t/drive.py $i > d$i.txt 2>&1 || e=$?; [ $e = 77 ] || break; cp ser$i.txt stuck$i-$t.txt; echo "part $i, try $t: the emulator stuck"; done) & done; wait
r=0; for i in 1 2 3; do echo "== part $i"; cat d$i.txt; ok=$(grep -c " ok  " d$i.txt || true); m=$(echo "x 40 10 14" | cut -d' ' -f$((i + 1))); echo "part $i: $ok checks passed, at least $m wanted"
  [ $ok -ge $m ] && grep -q "DONE, 0 failed" d$i.txt || r=1; done
grep -aE "Guru|assert" ser1.txt ser2.txt ser3.txt | tail -10 || true; echo "home: exit $r"; exit $r
