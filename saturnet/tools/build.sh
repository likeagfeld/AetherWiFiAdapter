#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Aether WiFi Adapter: SATURNET test build in Docker. usage: [BASE=07|071] [TAG=t2] [LIST=1] bash saturnet/tools/build.sh control|test
# Needs the Docker volume aw-ardu with arduino-cli 1.2.2 and the esp32 core 4.0.0 (see README.md, "Build").
set -e
cd "$(dirname "$0")/../.."; ROOT=$(pwd -W 2>/dev/null || pwd)
IMAGE=espressif/idf@sha256:aa17bee083eb2dddc80b9e42303da1b37c2339cec539fcb38ebf32c5c3e5cafe
mkdir -p out/saturnet/.upd
# The upload checker as flashed with 0.1.0: these four files have not changed since that build (a comment line in aw_sha256.c apart).
for f in aw_update.c aw_sha256.c include/aw_update.h include/aw_sha256.h; do cp firmware/components/aw_core/$f out/saturnet/.upd/$(basename $f); done
MSYS_NO_PATHCONV=1 docker run --rm --memory 2500m --cpuset-cpus 0-1 -e JOBS=2 -e FQBN -e BASE -e TAG -e LIST -v "$ROOT:/src" -v aw-ardu:/a "$IMAGE" bash /src/saturnet/tools/in-container.sh "$1"
