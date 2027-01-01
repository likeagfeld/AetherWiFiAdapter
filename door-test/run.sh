#!/bin/bash
# run.sh get                 BlueRetro's releases from its own page, checked by hash
# run.sh blueretro           the rehearsal's BlueRetro from its public source, in its own build container
# run.sh build STEP...       our programs from the sources here, in ESP-IDF's container
# run.sh pack                size and SHA-256 of every program; only what the tests need stays
# run.sh test STEP...        one test with what was built. Red when it fails or made no check at all
# Every container runs without a network. Everything lies in ~/door
set -uo pipefail; cd "$(dirname "$0")"; what=$1; shift; H=$HOME/door; O=$H/out; Z=$H/zips; mkdir -p "$O/keys" "$O/rh" "$Z" "$H/ccache"
files() { echo "== the files"; (cd "$O" && find . -name '*.bin' -printf '%P\n' | sort | while read -r f; do printf '%9s  %s\n' "$(stat -c %s "$f")" "$(sha256sum "$f")"; done); }
mine() { sudo chown -R "$(id -u):$(id -g)" "$H"; }
idf() { docker run -d --rm --name door --network none -v "$PWD/..:/src:ro" -v "$PWD/fw:/t:ro" -v "$Z:/z:ro" -v "$O:/o" -v "$O/keys:/work/bledoor/keys" $([ ! -f "$H/hw2.zip" ] || echo "-v $H/hw2.zip:/hw2.zip:ro") -e FULLS -v "$H/ccache:/root/.cache/ccache" -e IDF_CCACHE_ENABLE=1 "$(cat idf.txt)" sleep 3000 > /dev/null; }
case $what in
get) while read -r v f sum; do
    mkdir -p "$Z/$v"; [ -f "$Z/$v/$f" ] || curl -fsSL --retry 3 -o "$Z/$v/$f" "https://github.com/darthcloud/BlueRetro/releases/download/$v/$f" || exit 1
    echo "$sum  $Z/$v/$f" | sha256sum -c --quiet - || exit 1
  done < releases.txt
  [ -f "$H/hw2.zip" ] || curl -fsSL --retry 3 -o "$H/hw2.zip" https://github.com/darthcloud/BlueRetro/releases/download/v25.04/v25.04_hw2.zip || exit 1       # for the other board: only the layouts use it
  echo "60d97dd40b27474cf151e85981cbff44fd7f8a0edbe9eebd5643db4c994e24e4  $H/hw2.zip" | sha256sum -c --quiet - || exit 1; echo "$(wc -l < releases.txt) releases, all hashes right";;
blueretro) git clone -q --depth 1 -b v25.04 https://github.com/darthcloud/BlueRetro "$H/br" && git -C "$H/br" log -1 --format='BlueRetro source: %H' || exit 1
  docker run --rm --user 0 --network none -v "$PWD/fw:/t:ro" -v "$H/br:/br:ro" -v "$O:/o" ghcr.io/darthcloud/idf-blueretro:v5.5.0_2024-12-02 bash /t/rehearse/br.sh || exit 1
  [ -s "$O/br-rehearse.bin" ] && [ -s "$O/br-rehearse-test.bin" ] || { echo "RED: no BlueRetro came out"; exit 1; };;
build) idf || exit 1
  for s in "$@"; do
    echo "::group::build: $s"; date -u +%T; docker exec door bash /t/test/in.sh "$s"; r=$?; echo "::endgroup::"
    # quiet is for one test only, which is red without it
    [ $r = 0 ] || [ "$s" = quiet ] || { echo "RED: build step $s failed"; exit 1; }
  done; date -u +%T; docker exec door ccache -s | head -8;;
pack) mine; files; find "$O" -type f \( -name '*.elf' -o -name '*.map' -o -name '*.log' \) -delete; du -sh "$O";;
test) for d in firmware full; do [ ! -d "$H/$d" ] || cp "$H/$d"/*.bin "$O/rh/"; done; idf || exit 1; files; echo "== the test: $*"; date -u +%T; docker exec door bash /t/test/in.sh "$@" 2>&1 | tee "$H/test.txt"; r=${PIPESTATUS[0]}
  # fw/test/least.txt: how many checks each test has to make at least. A test that leaves out a part must not end green
  least=$(sed -n "s/^ *\([0-9][0-9]*\) $*\$/\1/p" fw/test/least.txt); n=$(sed -n 's/^\([0-9][0-9]*\) checks, 0 failed.*/\1/p' "$H/test.txt" | tail -1)
  date -u +%T; [ -n "$least" ] || { echo "RED: no smallest number of checks is written down for: $*"; exit 1; }
  [ -n "$n" ] || { echo "RED: no line with checks and 0 failed"; exit 1; }; [ "$n" -ge "$least" ] || { echo "RED: $n checks, at least $least are due"; exit 1; }; echo "$n checks, at least $least were due"; exit "$r";;
esac
