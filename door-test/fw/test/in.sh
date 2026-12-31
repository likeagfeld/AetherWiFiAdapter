# inside the container: in.sh host|red|build|look|short|full ...    /t = fw (read only), /z = release zips (read only), /o = results
# SOURCE_DATE_EPOCH: one build time for all, so that the same source gives the same bytes
set -o pipefail; . $IDF_PATH/export.sh > /dev/null 2>&1; export SOURCE_DATE_EPOCH=1798675200; what=$1; shift; W=/work/bledoor; mkdir -p $W
host() { gcc -O1 -g -Wall -Wextra -fsanitize=address,undefined -I/t/components/aedoor -o /tmp/tc /t/test/host/test_core.c $1 && (time /tmp/tc /t/test/tables/v13.bin /t/test/tables/v12.bin /tmp/real/*.bin) 2>&1 | grep -v "^user\|^sys\|^$" | cut -c1-200; }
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
    grep "warning:" /o/$n.log | sort -u | head; cp $W/b/$w/aether-wifi-adapter-*.bin /o/$n.bin; cp $W/b/$w/aether-wifi-adapter-*.map /o/$n.map; cp $W/b/$w/aether-wifi-adapter-*.elf /o/$n.elf; done
  ls -l /o/*.bin;;
doorbuild) mkdir -p $W/fw $W/d $W/keys; cp -r /t/components /t/door $W/fw/; cd $W/keys
  [ -f first.pem ] || { for k in first spare other; do openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-256 -out $k.pem 2> /dev/null; done
    openssl req -x509 -newkey rsa:2048 -nodes -days 3650 -subj /CN=10.0.2.2 -addext subjectAltName=IP:10.0.2.2 -keyout srv.key -out srv.crt 2> /dev/null; cat srv.key srv.crt > srv.pem; }
  mkdir -p h; python3 /t/test/door/keys.py . h; cd $W/fw/door
  for w in real test; do cp sdkconfig.defaults $W/d/$w.defaults; x=""; [ $w = test ] && { echo CONFIG_ETH_USE_OPENETH=y >> $W/d/$w.defaults; x="-DDG_TEST=1 -DDOOR_TEST=$W/keys/h"; }
    idf.py -B $W/d/$w -DAEDOOR_WHO=DOOR $x -DSDKCONFIG=$W/d/$w.cfg -DSDKCONFIG_DEFAULTS=$W/d/$w.defaults build > /o/door-$w.log 2>&1 || { grep -B2 -A14 "error\|undefined\|CMake Error\|overflow" /o/door-$w.log | head -80; exit 1; }
    grep -A4 "warning:" /o/door-$w.log | head -30; cp $W/d/$w/aether-wifi-adapter-door.bin /o/thedoor-$w.bin; cp $W/d/$w/aether-wifi-adapter-door.map /o/thedoor-$w.map; cp $W/d/$w/aether-wifi-adapter-door.elf /o/thedoor-$w.elf; done
  ls -l /o/thedoor-*.bin; python3 /t/test/closure.py /o/thedoor-real.elf;;
rbuild) mkdir -p $W/fw $W/r $W/r/h /o/rh; cp -r /t/components /t/testapp /t/door /t/rehearse $W/fw/       # the rehearsal's addresses: Door (real, test) and the stand-in for the full firmware
  python3 -I -c '
import sys
open(sys.argv[1], "w").write("static const struct { char v[12]; unsigned char sha[32]; } br_known[] = {" + ", ".join("{ \"v25.04\", { " + ", ".join("0x%02x" % x for x in open(p, "rb").read()[-32:]) + " } }" for p in ("/o/br-rehearse.bin", "/o/br-rehearse-test.bin")) + "};\n")' $W/fw/door/main/br_rehearse.h
  one() { n=$1; shift; idf.py -B $W/r/$n -DAEDOOR_REHEARSE=1 -DSDKCONFIG=$W/r/$n.cfg -DSDKCONFIG_DEFAULTS=$W/r/$n.defaults "$@" build > /o/rh/$n.log 2>&1 || { grep -B2 -A14 "error\|undefined\|CMake Error\|overflow" /o/rh/$n.log | head -60; exit 1; }; grep -A4 "warning:" /o/rh/$n.log | head -20; cp $W/r/$n/aether-wifi-adapter-*.bin /o/rh/$n.bin; cp $W/r/$n/aether-wifi-adapter-*.elf /o/rh/$n.elf; }
  cd $W/fw/testapp; cp sdkconfig.defaults $W/r/one-test.defaults; one one-test -DAEDOOR_WHO=ONE -DDG_TEST=1
  cd $W/fw/door; cp sdkconfig.defaults $W/r/door-real.defaults; cp sdkconfig.defaults $W/r/door-test.defaults; echo CONFIG_ETH_USE_OPENETH=y >> $W/r/door-test.defaults
  one door-test -DAEDOOR_WHO=DOOR -DDG_TEST=1 -DDOOR_TEST=$W/keys/h; one door-real -DAEDOOR_WHO=DOOR; ls -l /o/rh/*.bin;;
one) cd /tmp; ZIPS=/z IMG=/tmp/img KEYS=$W/keys python3 -u /t/test/rehearse/one.py;;
full1) for w in ${1:-rh st}; do D=$W/full-$w; mkdir -p $D $W/fw; cp -r /f010/firmware/. $D/; cp -r /t/components /t/rehearse $W/fw/; cd $D       # the full firmware (0.1.0's source as it is, another project name) with dg_one.c beside it
    x=""; e="$W/fw/components"; [ $w = rh ] && { x="set(AEDOOR_REHEARSE 1)\\n"; e="$e $W/fw/rehearse/rh_app"; }
    sed -i "s|^project(aether-wifi-adapter)|project(aether-wifi-adapter-one)|; s|^include(|set(EXTRA_COMPONENT_DIRS $e)\\nset(AEDOOR_WHO ONE)\\nset(AEDOOR_FULL 1)\\n${x}include(|" CMakeLists.txt
    idf.py -B build -D SDKCONFIG=build/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.meas" reconfigure > cfg.log 2>&1 || { tail -30 cfg.log; exit 1; }
    nice ninja -C build -j6 app > ninja.log 2>&1 || { grep -B2 -A12 "error\|undefined" ninja.log | head -50; exit 1; }
    cp build/aether-wifi-adapter-one.bin /o/rh/full-$w.bin; cp build/aether-wifi-adapter-one.elf /o/rh/full-$w.elf; ls -l /o/rh/full-$w.bin; done;;
chooser) F=$W/fw; mkdir -p $W/ch /o/rh; cp -r /t/components /t/rehearse $F/; cd $W/ch; C=$(python3 -c '
import json, sys
c = next(x["command"] for x in json.load(open("'$W'/b/DOOR/compile_commands.json")) if x["file"].endswith("dg_hw.c")); print(c[:c.index(" -o ")])'); rom=$IDF_PATH/components/esp_rom/esp32/ld; bad=0
  for t in real test; do x="-DAEDOOR_CHOOSER=1 -DAEDOOR_REHEARSE=1 -Wno-unused-function -I$F/rehearse/chooser -fdiagnostics-color=never"; c=$C; [ $t = real ] && c=${C//-DDG_TEST=1/}
    for f in components/aedoor/dg_hw components/aedoor/dg_restart rehearse/chooser/ch_core; do (cd $W/b/DOOR && eval "$c $x -o $W/ch/$t-${f##*/}.o -c $F/$f.c") 2>&1 | head -20; [ -f $t-${f##*/}.o ] || exit 1; done
    (cd $W/b/DOOR && eval "$c -Wno-error -o $W/ch/$t-rom_spiflash.o -c $IDF_PATH/components/esp_rom/patches/esp_rom_spiflash.c") 2>&1 | head -20     # ESP-IDF's version of the ROM's flash functions, as in every program of ours
    xtensa-esp32-elf-gcc -mlongcalls -nostdlib -nostartfiles -Wl,-T,/t/rehearse/chooser/ch.ld -Wl,-T,$rom/esp32.rom.ld -Wl,-T,$rom/esp32.rom.api.ld -Wl,-T,$rom/esp32.rom.libgcc.ld -Wl,-T,$rom/esp32.rom.libc-funcs.ld -Wl,-T,$IDF_PATH/components/soc/esp32/ld/esp32.peripherals.ld -o $t.elf $t-*.o -lgcc 2>&1 | head -20; [ -f $t.elf ] || exit 1
    python3 -I /t/rehearse/image.py $t.elf /o/br-rehearse$([ $t = test ] && echo -test).bin /o/one-test.bin /o/rh/chooser-$t.bin; cp $t.elf /o/rh/chooser-$t.elf; done;;
doordiag) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; mkdir -p img; cp /o/thedoor-test.bin img/door-test.bin; cp /o/one-test.bin img/; ZIPS=/z IMG=/tmp/img KEYS=$W/keys python3 -u /t/test/door/diag.py "$@";;
rh) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; mkdir -p img; cp /o/rh/door-test.bin img/door-test.bin; cp /o/rh/one-test.bin img/; ZIPS=/z IMG=/tmp/img KEYS=$W/keys python3 -u /t/test/rehearse/rh.py "$@";;
oldbr) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; mkdir -p img; cp /o/thedoor-test.bin img/door-test.bin; cp /o/one-test.bin img/; ZIPS=/z IMG=/tmp/img KEYS=$W/keys python3 -u /t/test/door/oldbr.py;;
keep) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; mkdir -p img; cp /o/thedoor-test.bin img/door-test.bin; cp /o/one-test.bin img/; ZIPS=/z IMG=/tmp/img KEYS=$W/keys python3 -u /t/test/door/keep.py "$@";;
door) cd /tmp; python3 /t/test/qemu/efuse.py > /dev/null; mkdir -p img; cp /o/thedoor-test.bin img/door-test.bin; cp /o/one-test.bin img/; ZIPS=/z IMG=/tmp/img KEYS=$W/keys python3 -u /t/test/door/drive.py "$@";;
closure) python3 /t/test/closure.py /o/door-test.elf;;
*) cd /tmp; python3 /t/test/qemu/efuse.py; ZIPS=/z IMG=/o python3 -u /t/test/qemu/run.py $what "$@";;
esac
