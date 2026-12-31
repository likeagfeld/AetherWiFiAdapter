#!/bin/bash
# inside python:3.12 (gcc is in it), the repository at /src. in.sh tests|self|help|core|layer: the host tests, or one group of planted faults
set -uo pipefail
R=/work/tree; mkdir -p /work; cp -r /src/fit/host/tree $R; cd $R; M=$R/firmware-modem; AEL=$R/saturnet/helper/link; T=/tmp/t; mkdir -p $T; export AEL PYTHONDONTWRITEBYTECODE=1
# the images are built on an older firmware's source: run-pc.sh takes it out of git
mkdir /work/b; cp -r /src/fit/host/base/firmware /work/b/; git config --global user.name test; git config --global user.email ""; git config --global init.defaultBranch t
(cd $R; git init -q; cp -r . /work/keep; rm -rf firmware; cp -r /work/b/firmware .; git add -A; git commit -q -m base; git rev-parse HEAD > /tmp/base; rm -rf firmware; cp -r /work/keep/firmware .; git add -A; git commit -q -m tree)
bad=0; objects() { L=$R/saturnet; CORE=$R/firmware/components/aw_core; FW=$R/saturnet/aether/fw; mkdir -p $T/p2lib $T/keep
  I="-I$M -I$R/saturnet/aether -I$AEL -I$CORE/include -I$L/helper/p2 -I$FW"
  for f in aw_help aw_live aw_fig aw_shell aw_side aw_door aw_call aw_modem; do gcc -std=gnu11 -O1 -g -w $I -c $M/$f.c -o $T/$f.o || exit 2; done
  (cd $T/p2lib; gcc -std=gnu11 -O1 -c $I $CORE/aw_sha256.c $AEL/ael_link.c $AEL/ael_msg.c $AEL/ael_con.c $FW/aefw.c $L/helper/p2/p2_*.c) || exit 2
  gcc -std=gnu11 -O1 -c -DAEFW_KEEP $I $FW/aefw.c -o $T/keep/aefw.o || exit 2; }
case $1 in
tests) BASE_REV=$(cat /tmp/base) UPSTREAM=/src/saturnet/upstream sh $M/tests/run-pc.sh $T 2>&1 | tee /tmp/pc.txt | cut -c1-220; [ ${PIPESTATUS[0]} = 0 ] || bad=1
  sh $R/firmware/tests/run.sh 2>&1 | tee /tmp/ft.txt | tail -40; [ ${PIPESTATUS[0]} = 0 ] || bad=1
  cat /tmp/pc.txt /tmp/ft.txt > /tmp/all.txt; k=0
  while read -r times name; do n=$(grep -c "^\(with [^:]*: \)\?$name\b.*[ :]0 failed" /tmp/all.txt); k=$((k + n)); [ $n = $times ] || { echo "NOT RUN AS NAMED: $name $n times with 0 failed, $times expected"; bad=1; }; done < /src/fit/host/suites.txt
  echo "HOST: $k suites with 0 failed, exit $bad";;
self) python3 -I $M/tests/mutate_self.py $T | tee /tmp/m.txt; [ ${PIPESTATUS[0]} = 0 ] || bad=1; n=$(sed -n "s/^mutate_self: \([0-9]*\),.*/\1/p" /tmp/m.txt); [ "${n:-0}" -ge 63 ] || bad=1;;
help) objects; python3 -I $M/tests/mutate_help.py $T | tee /tmp/m.txt; [ ${PIPESTATUS[0]} = 0 ] || bad=1; set -- $(sed -n "s/^ *\([0-9]*\) faults planted, 0 not caught$/\1/p" /tmp/m.txt); [ $# = 2 ] && [ "$1" -ge 40 ] && [ "$2" -ge 36 ] || bad=1; set -- help;;
core) python3 $R/firmware/tests/mutate.py | tee /tmp/m.txt; [ ${PIPESTATUS[0]} = 0 ] || bad=1; n=$(sed -n "s/^mutants: \([0-9]*\) tried.*/\1/p" /tmp/m.txt); [ "${n:-0}" -ge 59 ] || bad=1;;
layer) cd $R/saturnet; sh tests/run_fw.sh 2>&1 | tee /tmp/l.txt; [ ${PIPESTATUS[0]} = 0 ] || bad=1; grep -q "^FW HOST TESTS: PASS" /tmp/l.txt || bad=1
  python3 tests/fw/mutate_fw.py | tee /tmp/m.txt; [ ${PIPESTATUS[0]} = 0 ] || bad=1; n=$(sed -n "s/^FW MUTATIONS: \([0-9]*\) of.*/\1/p" /tmp/m.txt); [ "${n:-0}" -ge 31 ] || bad=1;;
*) echo "no such part: $1"; bad=1;;
esac
echo "$1: exit $bad"; exit $bad
