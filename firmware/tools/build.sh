#!/bin/bash
# Builds the firmware in Docker; nothing is installed on the PC. Usage: tools/build.sh net [clean] | tests | mutate
# ESP-IDF v5.5.7, image pinned by digest (pulled 2026-12-24).
set -euo pipefail
IMAGE=espressif/idf@sha256:aa17bee083eb2dddc80b9e42303da1b37c2339cec539fcb38ebf32c5c3e5cafe
cd "$(dirname "$0")/../.."
ROOT=$(pwd -W 2>/dev/null || pwd)   # a drive path under Git Bash, a plain path elsewhere
# The build directory lives in the Docker volume aw-fw-work, so a second build only compiles what changed.
# "clean" as a second word starts it from nothing.
case "${1:-}" in
  net) MSYS_NO_PATHCONV=1 docker run --rm --memory 2500m --cpuset-cpus 0-3 -v "$ROOT:/src" -v aw-fw-work:/work \
                  "$IMAGE" bash /src/firmware/tools/build-in-container.sh "$1" "${2:-}" ;;
  tests)  MSYS_NO_PATHCONV=1 docker run --rm --memory 1g --cpus 2 -v "$ROOT:/src:ro" "$IMAGE" sh /src/firmware/tests/run.sh ;;
  mutate) MSYS_NO_PATHCONV=1 docker run --rm --memory 1g --cpus 2 -v "$ROOT:/src:ro" "$IMAGE" python3 /src/firmware/tests/mutate.py ;;
  *) echo "usage: $0 net [clean] | tests | mutate"; exit 2 ;;
esac
