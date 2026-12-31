#!/bin/bash
# in BlueRetro's own build container: its v25.04 source with nothing changed but where it looks for its table, and rh_app beside it
. $IDF_PATH/export.sh > /dev/null 2>&1; set -e; export SOURCE_DATE_EPOCH=1798675200; W=/work/br; rm -rf $W; mkdir -p $W; cp -r /br/. $W/; cp /t/rehearse/queue/liblfds711.h $W/components/queue_bss/; printf 'idf_component_register(SRCS queue_bss.c INCLUDE_DIRS "." LDFRAGMENTS linker.lf)\n' > $W/components/queue_bss/CMakeLists.txt; cd $W
echo "v25.04 hw1 saturn" > version.txt; cp configs/hw1/saturn sdkconfig; cp /t/rehearse/br.csv rehearse.csv
printf '\nCONFIG_PARTITION_TABLE_OFFSET=0x296000\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME="rehearse.csv"\n' >> sdkconfig
sed -i 's|^include(|set(EXTRA_COMPONENT_DIRS /t/rehearse/rh_app)\nset(REHEARSE_FOR BLUERETRO)\ninclude(|' CMakeLists.txt
export BR_HW=_hw1 BR_SYS=_saturn; idf.py reconfigure > cfg.log 2>&1 || { tail -30 cfg.log; exit 1; }
ninja -C build -j6 app > ninja.log 2>&1 || { grep -B2 -A12 "error\|undefined\|Error" ninja.log | head -60; exit 1; }
cp build/BlueRetro_hw1_saturn.bin /o/br-rehearse.bin
RH_OTA_TEST=1 idf.py -B build-test reconfigure > cfg2.log 2>&1 || { tail -30 cfg2.log; exit 1; }
RH_OTA_TEST=1 ninja -C build-test -j6 app > ninja2.log 2>&1 || { grep -B2 -A12 "error" ninja2.log | head -40; exit 1; }
cp build-test/BlueRetro_hw1_saturn.bin /o/br-rehearse-test.bin; cp build/BlueRetro_hw1_saturn.elf build/BlueRetro_hw1_saturn.map /o/; grep "PARTITION_TABLE_OFFSET\|CUSTOM_FILENAME" sdkconfig; ls -l /o/br-rehearse.bin
