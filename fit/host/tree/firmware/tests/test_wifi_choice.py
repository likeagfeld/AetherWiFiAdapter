#!/usr/bin/env python3
"""The adapter looks at every channel and takes the strongest access point of the home network: read from aw_wifi.c, which
needs the chip to run. A home with several access points of one name is the case (2026-12-30: -75 dBm beside one of -39)."""
import os
import re
import sys

p = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "main", "net", "aw_wifi.c")
s = open(p, encoding="utf-8").read()
s = re.sub(r"/\*.*?\*/|//[^\n]*", "", s, flags=re.S)
bad = [w for w, r in (("all channels", r"sta\.sta\.scan_method\s*=\s*WIFI_ALL_CHANNEL_SCAN\s*;"),
                      ("strongest first", r"sta\.sta\.sort_method\s*=\s*WIFI_CONNECT_AP_BY_SIGNAL\s*;"))
       if not (m := re.search(r, s)) or not 0 < m.end() < s.find("esp_wifi_set_config(WIFI_IF_STA")]
print("wifi choice: " + ("FAIL: " + ", ".join(bad) if bad else "ok"))
sys.exit(bool(bad))
