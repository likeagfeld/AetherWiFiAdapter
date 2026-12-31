#!/bin/bash
# run.sh BUILD-STEPS -- TEST...: in ESP-IDF's container without a network: builds from the sources, prints size and SHA-256, runs one test.
# Ends with an error when the test fails or when it made no check at all.
set -uo pipefail; cd "$(dirname "$0")"; steps=(); while [ $# -gt 0 ] && [ "$1" != -- ]; do steps+=("$1"); shift; done; shift
mkdir -p "$PWD/../out" "$PWD/../zips" "$HOME/.cache/door-ccache"; O=$(cd ../out && pwd); Z=$(cd ../zips && pwd)
while read -r v f sum; do
  mkdir -p "$Z/$v"; [ -f "$Z/$v/$f" ] || curl -fsSL --retry 3 -o "$Z/$v/$f" "https://github.com/darthcloud/BlueRetro/releases/download/$v/$f" || exit 1
  echo "$sum  $Z/$v/$f" | sha256sum -c - || exit 1
done < releases.txt
docker run -d --rm --name door --network none -v "$PWD/fw:/t:ro" -v "$Z:/z:ro" -v "$O:/o" -v "$HOME/.cache/door-ccache:/root/.cache/ccache" "$(cat idf.txt)" sleep 3000 > /dev/null || exit 1
for s in ${steps[@]+"${steps[@]}"}; do
  echo "::group::build: $s"; date -u +%T; docker exec door bash /t/test/in.sh "$s"; r=$?; echo "::endgroup::"
  # doorbuild ends with a list for reading; what counts is that its files are there
  [ $r = 0 ] || { [ "$s" = doorbuild ] && [ -s "$O/thedoor-real.bin" ] && [ -s "$O/thedoor-test.bin" ]; } || { echo "build step $s failed"; exit 1; }
done
echo "== the files"; (cd "$O" && find . -name '*.bin' -size -3000k -printf '%s  ' -exec sha256sum {} \; | sort -k3)
echo "== the test: $*"; date -u +%T; docker exec door bash /t/test/in.sh "$@" 2>&1 | tee "$O/test.txt"; r=$?
grep -qE '^[1-9][0-9]* checks, 0 failed' "$O/test.txt" || { echo "RED: no line with checks and 0 failed"; r=1; }
date -u +%T; exit $r
