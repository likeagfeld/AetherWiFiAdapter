#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# PC check, no compiler: what build-meas.sh stages for each kind of image holds this tree's upload (the 60 s
# allowance and the pieces), once, and nothing of the base's own 10 s reading is left on the upload's path.
# firmware-meas/tools/test_staging.sh     exit 0 = all kinds pass
cd "$(dirname "$0")/../.."
rc=0; mkdir -p out
check() { # <label> <want> <got>
  if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: want $2, got $3"; rc=1; fi
}
for kind in "meas" "modem MODEM=1" "modem-keep MODEM=1 TLS=dynnk KEEP=1" "modem-nohelper MODEM=1 HELPER=0"; do
  set -- $kind; name=$1; shift
  if ! env "$@" STAGE_ONLY=1 VERSION=0.1.0-stage bash firmware-meas/tools/build-meas.sh > out/stage-$name.log 2>&1; then
    echo "FAIL $name: staging stopped: $(tail -1 out/stage-$name.log)"; rc=1; continue
  fi
  F=out/meas-src/firmware
  check "$name: the body's wait comes from the tested rule" 1 "$(grep -c 'body_wait(req, aw_body_wait_s(len));' $F/main/net/aw_upload.c)"
  check "$name: the rule says 60 s for a long body" 1 "$(grep -c '#define AW_BODY_WAIT_LONG_S 60u' $F/components/aw_core/include/aw_pieces.h)"
  check "$name: the web handler hands the body to it" 1 "$(grep -c 'e = (int)aw_upload_post(req);' $F/main/net/aw_httpd.c)"
  check "$name: the base's own reading is gone" 0 "$(grep -c 'aw_ota_receive(' $F/main/net/aw_httpd.c $F/main/net/aw_ota.c | awk -F: '{s+=$2} END{print s}')"
  check "$name: GET and POST on the one route" 2 "$(grep -c '{.uri = "/api/update"' $F/main/net/aw_httpd.c)"
  check "$name: both files are built" 2 "$(cat $F/main/CMakeLists.txt $F/components/aw_core/CMakeLists.txt | grep -c 'aw_upload.c\|aw_pieces.c')"
  check "$name: the page sends pieces" 1 "$(grep -c 'api/update?off=' $F/main/web/index.html)"
  check "$name: the page is this tree's" "$(md5sum < firmware/main/web/index.html)" "$(md5sum < $F/main/web/index.html)"
  check "$name: back to set-up forgets the helper's address" 1 "$(grep -c 'aw_portal_forget_net(&store);' $F/main/net/aw_store.c)"
  check "$name: the page's old whole-file send is gone" 0 "$(grep -c 'x.open("POST","/api/update")' $F/main/web/index.html)"
  check "$name: the staged pieces code is this tree's" "$(md5sum < firmware/components/aw_core/aw_pieces.c)" "$(md5sum < $F/components/aw_core/aw_pieces.c)"
  case $kind in *MODEM=1*) check "$name: the page's Saturn comes from the modem's frames" 1 "$(grep -c 'aw_mchip_console_ms(&s.frames)' $F/main/net/aw_httpd.c)";; esac
done
[ $rc = 0 ] && echo "STAGING: PASS" || echo "STAGING: FAIL"
exit $rc
