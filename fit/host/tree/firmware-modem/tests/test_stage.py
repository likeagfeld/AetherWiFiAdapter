#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The settings pages, of an image as it is staged and of the product (run-pc.sh): what writes to the flash or restarts the adapter asks first
whether the Saturn is in a call, for a write stops the port loop and a restart ends the call.
python -I test_stage.py <staged firmware folder>"""
import re
import sys

t = open(sys.argv[1] + "/main/net/aw_httpd.c", encoding="utf-8").read()
bad, seen = 0, 0
for m in re.finditer(r"^static esp_err_t (h_\w+)\(httpd_req_t \*req\)\n\{\n(.*?)^\}\n", t, re.M | re.S):
    w = re.search(r"aw_portal_set_\w+\(aw_store\(\)|aw_store_forget_wifi\(|aw_restart_soon\(", m[2])
    if w:
        seen += 1
        c = m[2].find("in_call(req)")
        if not 0 <= c < w.start():
            bad += 1
            print("  FAIL %s saves or restarts during a call" % m[1])
m = open(sys.argv[1] + "/main/main.c", encoding="utf-8").read()
n = [i.start() for i in re.finditer(r"aw_ota_confirm\(\)", m)]
if not n or any("!aw_upload_hold()" not in m[m.rfind("if (!confirmed", 0, i):i] for i in n):
    bad += 1
    print("  FAIL main.c notes a new version as good in the middle of a call")
u = open(sys.argv[1] + "/components/aw_core/aw_update.c", encoding="utf-8").read()
if "not a firmware for this adapter and the way it was installed" not in u:
    bad += 1
    print("  FAIL a file for another layout is refused with the wrong words")
print("test_stage: %d pages that save or restart, %d failed" % (seen, bad))
sys.exit(bool(bad or seen < 5))
