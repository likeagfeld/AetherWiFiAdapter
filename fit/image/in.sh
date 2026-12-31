#!/bin/bash
# inside the ESP-IDF container, the repository at /src: builds the firmware as its source zip's build.sh does, then checks it. No image leaves the run.
set -euo pipefail
. "$IDF_PATH/export.sh" > /dev/null 2>&1
W=/work/meas; O=/work/o; I=/src/fit/image; mkdir -p $W $O; cp -r /src/fit/firmware/. $W/; mkdir -p $W/managed_components; cp -r /src/fit/mdns $W/managed_components/espressif__mdns; cd $W
python $I/mkcfg.py /src/saturnet/upstream/saturnet_071/red.h main/net/aw_mchip_cfg.h; python $I/mkkeys.py main/net/aw_self_keys.h
idf.py -B build -D SDKCONFIG=build/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.meas" reconfigure > cfg.log 2>&1 || { tail -40 cfg.log; exit 1; }
ninja -C build -j4 all > ninja.log 2>&1 || { grep -B2 -A12 -E "error|undefined" ninja.log | grep -v "aw_mchip_cfg" | head -60; exit 1; }
V=$(cat version.txt); cp build/aether-wifi-adapter.bin $O/aether-wifi-adapter-$V.bin; cp build/sdkconfig build/bootloader/bootloader.bin build/partition_table/partition-table.bin build/ota_data_initial.bin $O/
python -m esptool --chip esp32 merge_bin -o $O/first-install-$V-4MB.bin --flash_mode dio --flash_freq 40m --flash_size 4MB --fill-flash-size 4MB \
  0x1000 $O/bootloader.bin 0x8000 $O/partition-table.bin 0xd000 $O/ota_data_initial.bin 0x10000 $O/aether-wifi-adapter-$V.bin > /dev/null
echo "== files"; (cd $O; stat -c '%s %n' *.bin; sha256sum *.bin)
echo "== memory"; idf.py -B build size 2>/dev/null | sed -n '/Memory Type/,$p'
echo "== the part every build shares"; python $I/same.py $O/aether-wifi-adapter-$V.bin main/net/aw_self_keys.h
echo "== checks"; python $I/checks.py $O $V main/net/aw_self_keys.h | tee /tmp/checks.txt; grep -qE "^IMAGE CHECKS: (3[4-9]|[4-9][0-9]), 0 failed" /tmp/checks.txt
echo "== names, in the finished image"; python $I/test_names.py $O/aether-wifi-adapter-$V.bin build/aether-wifi-adapter.map
echo "== names, in the source"; python $I/test_names.py main/net/aw_wifi.c
