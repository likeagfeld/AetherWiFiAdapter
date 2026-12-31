# SPDX-License-Identifier: GPL-3.0-only
"""The adapter's names on the home network as this tree has them (aether.local, aether-adapter.local as a second name, "aether"
at the router) put into a copy of an older firmware source. Usage: apply_names.py <this tree's firmware dir> <the copy's firmware dir>
One file, exact places, and what goes in is read from this tree: a place not found exactly once stops the build."""
import sys

P = "/main/net/aw_wifi.c"
src, dst = (open(d + P, encoding="utf-8", newline="").read() for d in sys.argv[1:3])


def cut(s, start, end):
    if s.count(start) != 1 or end not in s[s.index(start):]:
        sys.exit("apply_names.py: no single %r .. %r" % (start[:50], end))
    s = s[s.index(start):]
    return s[:s.index(end)]


END = '        ESP_LOGI(TAG, "on the home network");'
HOST = "    esp_netif_set_hostname(sta_if, "
for old, new in (("    (void)data;\n", ""),
                 (cut(dst, "        if (!mdns_started && mdns_init() == ESP_OK) {", END), cut(src, "        {\n            /* Two names:", END)),
                 (cut(dst, HOST, "\n"), cut(src, HOST, "\n"))):
    if dst.count(old) != 1 or old == new:
        sys.exit("apply_names.py: %d places for %r" % (dst.count(old), old[:70]))
    dst = dst.replace(old, new)
open(sys.argv[2] + P, "w", encoding="utf-8", newline="").write(dst)
print("apply_names.py: the names of this tree joined")
