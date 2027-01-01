# inside the container: in.sh host|red|build|look|short|full ...    /t = fw (read only), /z = release zips (read only), /o = results
# SOURCE_DATE_EPOCH: one build time for all, so that the same source gives the same bytes
set -o pipefail; . $IDF_PATH/export.sh > /dev/null 2>&1; export SOURCE_DATE_EPOCH=1798675200; what=$1; shift; W=/work/bledoor; mkdir -p $W
host() { gcc -O1 -g -Wall -Wextra -fsanitize=address,undefined -I/t/components/aedoor -o /tmp/tc /t/test/host/test_core.c $1 && (time /tmp/tc /t/test/tables/v13.table /t/test/tables/v12.table /tmp/real/*.bin) 2>&1 | grep -v "^user\|^sys\|^$" | cut -c1-200; }
real() { mkdir -p /tmp/real; python3 -c '
import glob, zipfile
W = ("BlueRetro_hw1_saturn.bin", "BlueRetro_saturn.bin", "BlueRetro_saturn_external.bin", "BlueRetro_saturn_spiffs.bin")
for p in glob.glob("/z/*/*.zip"):
    z = zipfile.ZipFile(p); n = z.namelist(); open("/tmp/real/" + p.split("/")[2] + ".bin", "wb").write(z.read(next(x for w in W for x in n if x.split("/")[-1] == w)))'; }
case $what in
red) real; host /o/empty_core.c | tail -${1:-40};;
host) real; host /t/components/aedoor/dg_core.c;;
build) mkdir -p $W/fw; cp -r /t/components /t/testapp $W/fw/; cd $W/fw/testapp; mkdir -p $W/b
  for w in DOOR ONE; do n=$(echo $w | tr A-Z a-z)-test
    cp sdkconfig.defaults $W/b/$w.defaults; [ $w = DOOR ] && echo CONFIG_AEDOOR_IS_DOOR=y >> $W/b/$w.defaults
    idf.py -B $W/b/$w -DAEDOOR_WHO=$w -DDG_TEST=1 -DSDKCONFIG=$W/b/$w.cfg -DSDKCONFIG_DEFAULTS=$W/b/$w.defaults build > /o/$n.log 2>&1 || { grep -B2 -A14 "error\|undefined\|CMake Error" /o/$n.log | head -70; exit 1; }
    grep "warning:" /o/$n.log | sort -u | head; cp $W/b/$w/aether-wifi-adapter*.bin /o/$n.bin; cp $W/b/$w/aether-wifi-adapter*.map /o/$n.map; cp $W/b/$w/aether-wifi-adapter*.elf /o/$n.elf; done
  ls -l /o/*.bin;;
doorbuild) mkdir -p $W/fw $W/d $W/keys; cp -r /t/components /t/door $W/fw/; cd $W/keys
  [ -f first.pem ] || { for k in first spare other; do openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-256 -out $k.pem 2> /dev/null; done
    openssl req -x509 -newkey rsa:2048 -nodes -days 3650 -subj /CN=10.0.2.2 -addext subjectAltName=IP:10.0.2.2 -keyout srv.key -out srv.crt 2> /dev/null; cat srv.key srv.crt > srv.pem; }
  mkdir -p h; python3 /t/test/door/keys.py . h; cd $W/fw/door
  for w in ${ONLY:-real test}; do cp sdkconfig.defaults $W/d/$w.defaults; x=""; [ $w = test ] && { echo CONFIG_ETH_USE_OPENETH=y >> $W/d/$w.defaults; x="-DDG_TEST=1 -DDOOR_TEST=$W/keys/h"; }
    idf.py -B $W/d/$w -DAEDOOR_WHO=DOOR $x -DSDKCONFIG=$W/d/$w.cfg -DSDKCONFIG_DEFAULTS=$W/d/$w.defaults build > /o/door-$w.log 2>&1 || { grep -B2 -A14 "error\|undefined\|CMake Error\|overflow" /o/door-$w.log | head -80; exit 1; }
    grep -A4 "warning:" /o/door-$w.log | head -30; cp $W/d/$w/aether-wifi-adapter-door.bin /o/thedoor-$w.bin; cp $W/d/$w/aether-wifi-adapter-door.map /o/thedoor-$w.map; cp $W/d/$w/aether-wifi-adapter-door.elf /o/thedoor-$w.elf; done
  python3 -I /t/test/one_rev.py /o/thedoor-real.bin /o/thedoor-only1.bin || exit 1; ls -l /o/thedoor-*.bin; python3 /t/test/closure.py /o/thedoor-real.elf;;
rbuild) mkdir -p $W/fw $W/r $W/r/h /o/rh; cp -r /t/components /t/testapp /t/door /t/rehearse $W/fw/       # the rehearsal's addresses: Door (real, test) and the stand-in for the full firmware
  python3 -I -c '
import sys
open(sys.argv[1], "w").write("static const struct { char v[12]; unsigned char sha[32]; unsigned boot_n; unsigned char boot[32]; } br_known[] = {" + ", ".join("{ \"v25.04\", { " + ", ".join("0x%02x" % x for x in open(p, "rb").read()[-32:]) + " }, 0, { 0 } }" for p in ("/o/br-rehearse.bin", "/o/br-rehearse-test.bin")) + "};\n")' $W/fw/door/main/br_rehearse.h
  one() { n=$1; shift; idf.py -B $W/r/$n -DAEDOOR_REHEARSE=1 -DSDKCONFIG=$W/r/$n.cfg -DSDKCONFIG_DEFAULTS=$W/r/$n.defaults "$@" build > /o/rh/$n.log 2>&1 || { grep -B2 -A14 "error\|undefined\|CMake Error\|overflow" /o/rh/$n.log | head -60; exit 1; }; grep -A4 "warning:" /o/rh/$n.log | head -20; cp $W/r/$n/aether-wifi-adapter-*.bin /o/rh/$n.bin; cp $W/r/$n/aether-wifi-adapter-*.elf /o/rh/$n.elf; }
  cd $W/fw/testapp; cp sdkconfig.defaults $W/r/one-test.defaults; [ -n "${ONLY:-}" ] || one one-test -DAEDOOR_WHO=ONE -DDG_TEST=1
  cd $W/fw/door; cp sdkconfig.defaults $W/r/door-real.defaults; cp sdkconfig.defaults $W/r/door-test.defaults; echo CONFIG_ETH_USE_OPENETH=y >> $W/r/door-test.defaults
  [ -n "${ONLY:-}" ] || one door-test -DAEDOOR_WHO=DOOR -DDG_TEST=1 -DDOOR_TEST=$W/keys/h; one door-real -DAEDOOR_WHO=DOOR; ls -l /o/rh/*.bin;;
twobuild|twobefore) mkdir -p $W/fw $W/t /o/two; cp -r /t/components /t/testone /t/rehearse $W/fw/; [ $what = twobefore ] && cp /t/test/one/before/* $W/fw/components/aedoor/; cd $W/fw/testone      # stands in for the full firmware: one file for both layouts
  idf.py -B $W/t -DSDKCONFIG=$W/t.cfg build > /o/two.log 2>&1 || { grep -B2 -A14 "error\|undefined\|CMake Error" /o/two.log | head -70; exit 1; }; grep -A4 "warning:" /o/two.log | head -20
  cp $W/t/aether-wifi-adapter.bin /o/two/one.bin; cp $W/t/aether-wifi-adapter.elf /o/two/one.elf; cp $W/t/bootloader/bootloader.bin $W/t/partition_table/partition-table.bin /o/two/
  mkdir -p /o/rh; idf.py -B $W/trh -DAEDOOR_REHEARSE=1 -DSDKCONFIG=$W/trh.cfg build > /o/tworh.log 2>&1 || { grep -B2 -A14 "error\|undefined\|CMake Error" /o/tworh.log | head -70; exit 1; }; cp $W/trh/aether-wifi-adapter-one.bin /o/rh/two-rh.bin; ls -l /o/two /o/rh/two-rh.bin;;
starts) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; mkdir -p img; w=$1; shift; if [ $w = user ]; then cp /o/rh/door-test.bin /o/rh/one-test.bin img/; I=/tmp/img; else I=/o; fi; ZIPS=/z IMG=$I KEYS=$W/keys python3 -u /t/test/one/starts.py $w "$@";;
rev) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; ZIPS=/z IMG=/o python3 -u /t/test/qemu/rev.py "$@";;
two) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; ZIPS=/z IMG=/o KEYS=$W/keys python3 -u /t/test/one/two.py;;
satback) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; ZIPS=/z IMG=/o KEYS=$W/keys python3 -u /t/test/one/satback.py "$@";;
one) cd /tmp; ZIPS=/z IMG=/tmp/img KEYS=$W/keys python3 -u /t/test/rehearse/one.py;;
fullfw) for w in ${1:-${FULLS:-rh one}}; do D=$W/full-$w; mkdir -p $D $W/fw /o/rh; cp -r /t/components /t/rehearse $W/fw/; cp -r /src/fit/firmware/. $D/; mkdir -p $D/managed_components; cp -r /src/fit/mdns $D/managed_components/espressif__mdns; cd $D      # the full firmware from its public source, with the component
    python3 /src/fit/image/mkcfg.py /src/saturnet/upstream/saturnet_071/red.h main/net/aw_mchip_cfg.h; cp /src/door-test/home020/firmware/main/net/aw_self_keys.h main/net/; echo 0.1.2 > version.txt
    x=""; [ $w = rh ] && x="rehearse $W/fw/rehearse/rh_app"; python3 /t/test/one/full.py $D $W/fw/components $x || exit 1
    idf.py -B build -D SDKCONFIG=build/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.meas" reconfigure > cfg.log 2>&1 || { tail -30 cfg.log; exit 1; }
    ninja -C build -j4 app > ninja.log 2>&1 || { grep -B2 -A12 "error\|undefined" ninja.log | head -50; exit 1; }; grep -A4 "aedoor.*warning:\|main/.*warning:" ninja.log | head -20
    cp build/aether-wifi-adapter*.bin /o/rh/full-$w.bin; cp build/aether-wifi-adapter*.elf /o/rh/full-$w.elf; ls -l /o/rh/full-$w.bin
    # the calls the component has to get do get there
    xtensa-esp32-elf-objdump -d /o/rh/full-$w.elf > /tmp/full.dis; for f in aw_ota_confirm aw_ota_on_trial nvs_flash_init nvs_flash_erase httpd_start; do n=$(grep -c "call[x0-9]*.*<__wrap_$f>" /tmp/full.dis); m=$(grep "call[x0-9]*.*<$f>" /tmp/full.dis | wc -l); echo "$f: $n calls to the component, $m past it"; [ $n -gt 0 ] || exit 1; done
    # built without the component's header aw_upd.c has no way back to BlueRetro and says nothing about it
    for f in aedoor_here aedoor_back_check aedoor_back_state aedoor_back; do n=$(grep -c "call[x0-9]*.*<$f>" /tmp/full.dis); echo "$f: $n calls"; [ $n -gt 0 ] || { [ $w = rh ] && [ $f != aedoor_here ]; } || exit 1; done
    # what the build really used: every mDNS query that waits holds 1.7 KB
    echo "full-$w: $(grep MDNS_ACTION_QUEUE_LEN build/sdkconfig)"; grep -q "^CONFIG_MDNS_ACTION_QUEUE_LEN=8$" build/sdkconfig || exit 1
    idf.py -B build size 2>/dev/null | sed -n '/Memory Type/,$p'; done;;
quiet) export AE_QUIET=/t/test/quiet; for w in ${FULLS:-rh one}; do cd $W/full-$w      # after fullfw: the same source once more for the emulator, with a WiFi driver that does nothing. Never for an adapter
    idf.py -B quiet -D SDKCONFIG=quiet/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.meas" reconfigure > quiet.log 2>&1 || { tail -30 quiet.log; exit 1; }
    ninja -C quiet -j4 app > quiet.log 2>&1 || { grep -B2 -A12 "error\|undefined" quiet.log | head -50; exit 1; }; mkdir -p /o/quiet; cp quiet/aether-wifi-adapter*.bin /o/quiet/$w.bin; cp quiet/aether-wifi-adapter*.elf /o/quiet/$w.elf; ls -l /o/quiet/$w.bin; done;;
quietnet) export AE_QUIET=/t/test/quiet QUIET_NET=1; cd $W/full-rh; mkdir -p quietnet /o/quiet; printf 'CONFIG_ETH_USE_OPENETH=y\n' > quietnet.defaults      # as quiet, and the emulator's network card is the home network
    idf.py -B quietnet -D SDKCONFIG=quietnet/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.meas;quietnet.defaults" reconfigure > quietnet.log 2>&1 || { tail -30 quietnet.log; exit 1; }
    ninja -C quietnet -j3 app > quietnet.log 2>&1 || { grep -B2 -A12 "error\|undefined\|overflow" quietnet.log | head -50; tail -3 quietnet.log; exit 1; }; cp quietnet/aether-wifi-adapter-one.bin /o/quiet/rh-net.bin; ls -l /o/quiet/rh-net.bin;;
passkeys) [ -d $W/keys ] || cp -r /was/bledoor/keys $W/keys; ls $W/keys/h;;      # the test's own keys, as the other tests have them
pass) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; mkdir -p img; if [ "$1" = failed ]; then cp /o/thedoor-test.bin img/door-test.bin; cp /o/one-test.bin img/; else cp /o/rh/door-test.bin /o/rh/one-test.bin img/; fi; ZIPS=/z IMG=/tmp/img KEYS=$W/keys python3 -u /t/test/rehearse/pass.py "$@";;
home) D=/work/meas; mkdir -p $D/managed_components /o/rh; cp -r /src/door-test/home020/firmware/. $D/; cp -r /src/fit/mdns $D/managed_components/espressif__mdns; cd $D       # 0.2.0 as released: the same folder and the same build times as then, so that the bytes can be the same
    idf.py -B build -D SDKCONFIG=build/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.meas" reconfigure > cfg.log 2>&1 || { tail -30 cfg.log; exit 1; }
    SOURCE_DATE_EPOCH=1798358036 ninja -C build -j4 bootloader > ninja0.log 2>&1 && SOURCE_DATE_EPOCH=1798689507 ninja -C build -j4 all > ninja.log 2>&1 || { tail -40 ninja0.log ninja.log; exit 1; }
    python -m esptool --chip esp32 merge_bin -o /o/rh/home-0.2.0.bin --flash_mode dio --flash_freq 40m --flash_size 4MB --fill-flash-size 4MB 0x1000 build/bootloader/bootloader.bin 0x8000 build/partition_table/partition-table.bin 0xd000 build/ota_data_initial.bin 0x10000 build/aether-wifi-adapter.bin > /dev/null
    md5sum build/aether-wifi-adapter.bin build/bootloader/bootloader.bin build/partition_table/partition-table.bin /o/rh/home-0.2.0.bin; md5sum build/aether-wifi-adapter.bin | grep -q 3588016d500efe49900200764277a5ff && echo "0.2.0: byte for byte the released file" || echo "0.2.0: NOT the released file's bytes";;
chooser) F=$W/fw; mkdir -p $W/ch /o/rh; cp -r /t/components /t/rehearse $F/; cd $W/ch; C=$(python3 -c '
import json, sys
c = next(x["command"] for x in json.load(open("'$W'/b/DOOR/compile_commands.json")) if x["file"].endswith("dg_hw.c")); print(c[:c.index(" -o ")])'); rom=$IDF_PATH/components/esp_rom/esp32/ld; bad=0
  for t in real test; do x="-DAEDOOR_CHOOSER=1 -DAEDOOR_REHEARSE=1 -Wno-unused-function -I$F/rehearse/chooser -fdiagnostics-color=never"; c=$C; [ $t = real ] && c=${C//-DDG_TEST=1/}
    for f in components/aedoor/dg_hw components/aedoor/dg_restart rehearse/chooser/ch_core; do (cd $W/b/DOOR && eval "$c $x -o $W/ch/$t-${f##*/}.o -c $F/$f.c") 2>&1 | head -20; [ -f $t-${f##*/}.o ] || exit 1; done
    (cd $W/b/DOOR && eval "$c -Wno-error -o $W/ch/$t-rom_spiflash.o -c $IDF_PATH/components/esp_rom/patches/esp_rom_spiflash.c") 2>&1 | head -20     # ESP-IDF's version of the ROM's flash functions, as in every program of ours
    xtensa-esp32-elf-gcc -mlongcalls -nostdlib -nostartfiles -Wl,-T,/t/rehearse/chooser/ch.ld -Wl,-T,$rom/esp32.rom.ld -Wl,-T,$rom/esp32.rom.api.ld -Wl,-T,$rom/esp32.rom.libgcc.ld -Wl,-T,$rom/esp32.rom.libc-funcs.ld -Wl,-T,$IDF_PATH/components/soc/esp32/ld/esp32.peripherals.ld -o $t.elf $t-*.o -lgcc 2>&1 | head -20; [ -f $t.elf ] || exit 1
    python3 -I /t/rehearse/image.py $t.elf /o/br-rehearse$([ $t = test ] && echo -test).bin /o/one-test.bin /o/rh/chooser-$t.bin; cp $t.elf /o/rh/chooser-$t.elf; done;;
doordiag) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; mkdir -p img; cp /o/thedoor-test.bin img/door-test.bin; cp /o/one-test.bin img/; ZIPS=/z IMG=/tmp/img KEYS=$W/keys python3 -u /t/test/door/diag.py "$@";;
wrong) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; mkdir -p img; cp /o/rh/door-test.bin /o/rh/one-test.bin img/; ZIPS=/z IMG=/tmp/img KEYS=$W/keys python3 -u /t/test/rehearse/wrong.py "$@";;
rh) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; mkdir -p img; cp /o/rh/door-test.bin img/door-test.bin; cp /o/rh/one-test.bin img/; ZIPS=/z IMG=/tmp/img KEYS=$W/keys python3 -u /t/test/rehearse/rh.py "$@";;
oldbr) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; mkdir -p img; cp /o/thedoor-test.bin img/door-test.bin; cp /o/one-test.bin img/; ZIPS=/z IMG=/tmp/img KEYS=$W/keys python3 -u /t/test/door/oldbr.py "$@";;
over) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; mkdir -p img; cp /o/thedoor-test.bin img/door-test.bin; cp /o/one-test.bin img/; ZIPS=/z IMG=/tmp/img KEYS=$W/keys python3 -u /t/test/door/over.py "$@";;
keep) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; mkdir -p img; cp /o/thedoor-test.bin img/door-test.bin; cp /o/one-test.bin img/; ZIPS=/z IMG=/tmp/img KEYS=$W/keys python3 -u /t/test/door/keep.py "$@";;
door) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; mkdir -p img; cp /o/thedoor-test.bin img/door-test.bin; cp /o/one-test.bin img/; ZIPS=/z IMG=/tmp/img KEYS=$W/keys python3 -u /t/test/door/drive.py "$@";;
odddoor) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; mkdir -p img; cp /o/thedoor-test.bin img/door-test.bin; ZIPS=/z IMG=/tmp/img python3 -u /t/test/qemu/run.py odd "$@";;      # the real first program on the unusual layouts
closure) python3 /t/test/closure.py /o/door-test.elf;;
*) cd /tmp; python3 /t/test/qemu/efuse.py; ZIPS=/z IMG=/o python3 -u /t/test/qemu/run.py $what "$@";;
esac
