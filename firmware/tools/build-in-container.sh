#!/bin/bash
# Runs INSIDE the pinned espressif/idf container (see build.sh). Builds one variant off the bind mount
# and copies the results to /src/out/<variant>. Exits non-zero on any failure.
set -euo pipefail
V=${1:?variant: wiretest or net}
W=/work/$V
[ "${2:-}" = clean ] && rm -rf "$W"
mkdir -p "$W"
# fresh sources, kept build directory (rsync is not in the image: copy, keeping build/ and the fetched components)
find "$W" -mindepth 1 -maxdepth 1 ! -name build ! -name managed_components -exec rm -rf {} +
cp -r /src/firmware/. "$W/"
cd "$W"
# The configuration is made again from the defaults files each time: a kept build/sdkconfig would silently
# win over a changed sdkconfig.defaults (seen 2026-12-24: two new stack sizes did not arrive).
rm -f sdkconfig build/sdkconfig
J=4
build() {
  idf.py -B build -D SDKCONFIG=build/sdkconfig -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.$V" reconfigure > build.cfg.log 2>&1 \
    || { tail -60 build.cfg.log; return 1; }
  ninja -C build -j$J -k 0 all > build.ninja.log 2>&1 || { grep -v '^\[' build.ninja.log | grep -B2 -A12 -E 'error|Error|undefined|FAILED' | head -300; return 1; }
}
build
O=/src/out/$V
rm -rf "$O" && mkdir -p "$O"
cp build/aether-wifi-adapter.bin build/bootloader/bootloader.bin build/partition_table/partition-table.bin \
   build/ota_data_initial.bin build/flasher_args.json build/sdkconfig "$O/"
[ -f dependencies.lock ] && cp dependencies.lock /src/firmware/dependencies.lock
# A second app image that differs only in its version string: something to send through the adapter's
# own update page right after the USB flash, to prove the web update before relying on it.
# And a third whose version ends in "-crashtest": main.c stops such an image on purpose a few seconds
# after start, before it is confirmed, so the way back to the previous firmware can be proven too.
if [ "$V" = net ]; then
  BASE=$(cat version.txt)
  for S in b crashtest; do
    echo "$BASE-$S" > version.txt
    build
    cp build/aether-wifi-adapter.bin "$O/update-test-$S.bin"
  done
  echo "$BASE" > version.txt
  python3 - "$O/aether-wifi-adapter.bin" "$O/update-test-b.bin" "$O/update-test-crashtest.bin" <<'PY'
import sys
v = [open(p, "rb").read()[48:80].split(b"\0")[0].decode() for p in sys.argv[1:4]]
print("versions:", v)
assert v[0] and v[1] == v[0] + "-b" and v[2] == v[0] + "-crashtest", v
PY
fi
# One 4 MB image with everything at its real offset (for a single write-flash 0).
python -m esptool --chip esp32 merge_bin -o "$O/merged-4MB.bin" --flash_mode dio --flash_freq 40m --flash_size 4MB \
    --fill-flash-size 4MB 0x1000 "$O/bootloader.bin" 0x8000 "$O/partition-table.bin" \
    0xd000 "$O/ota_data_initial.bin" 0x10000 "$O/aether-wifi-adapter.bin" > "$O/merge.log" 2>&1 \
  || python -m esptool --chip esp32 merge-bin -o "$O/merged-4MB.bin" --flash-mode dio --flash-freq 40m --flash-size 4MB \
    --pad-to-size 4MB 0x1000 "$O/bootloader.bin" 0x8000 "$O/partition-table.bin" \
    0xd000 "$O/ota_data_initial.bin" 0x10000 "$O/aether-wifi-adapter.bin" >> "$O/merge.log" 2>&1
{
  echo "variant: $V"
  echo "idf: $(git -C "$IDF_PATH" describe --tags 2>/dev/null || echo unknown)"
  echo "--- file sizes (bytes)"
  stat -c '%s %n' "$O"/*.bin | sed "s#$O/##"
  echo "--- partition table"
  python "$IDF_PATH/components/partition_table/gen_esp32part.py" "$O/partition-table.bin"
  echo "--- checks in the generated sdkconfig"
  grep -E '^CONFIG_(ESP_SYSTEM_EVENT_TASK_STACK_SIZE|ESP_MAIN_TASK_STACK_SIZE|ESP32_REV_MIN|ESP32_REV_MIN_FULL|ESPTOOLPY_FLASHSIZE|ESPTOOLPY_FLASHMODE|ESPTOOLPY_FLASHFREQ|XTAL_FREQ|BOOTLOADER_APP_ROLLBACK_ENABLE|PARTITION_TABLE_FILENAME|AW_[A-Z0-9_]*|FREERTOS_UNICORE|ESP_TASK_WDT_CHECK_IDLE_TASK_CPU1|LWIP_IPV6)=' build/sdkconfig || true
  grep -E '^# CONFIG_(AW_NET|FREERTOS_UNICORE|ESP_TASK_WDT_CHECK_IDLE_TASK_CPU1|LWIP_IPV6) ' build/sdkconfig || true
  echo "--- idf.py size"
  idf.py -B build size 2>/dev/null | sed -n '/Memory Type/,$p'
  echo "--- largest archives"
  idf.py -B build size-components 2>/dev/null | sed -n '/Archive File/,$p' | sed -n '1,25p'   # not head: it would end the pipe early (exit 141)
  echo "--- sha256"
  (cd "$O" && sha256sum *.bin)
} > "$O/SIZES.txt" 2>&1
grep -q '^CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE=4096$' build/sdkconfig || [ "$V" != net ] || { echo "sdkconfig.net was not applied"; exit 1; }
cat "$O/SIZES.txt"
