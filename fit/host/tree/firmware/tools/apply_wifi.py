# SPDX-License-Identifier: GPL-3.0-only
"""The choice of the access point of this tree (every channel heard, the strongest taken, the page shows which one) put into
a copy of an older firmware source. Usage: apply_wifi.py <this tree's firmware dir> <the copy's firmware dir>
Every change is one exact place, and what goes in is read from this tree: a place not found exactly once stops the build."""
import sys

src, dst = sys.argv[1:3]


def get(d, p):
    return open(d + "/" + p, encoding="utf-8", newline="").read()


def part(p, start, end):
    """this tree's own text from `start` up to `end`"""
    s = get(src, p)
    if s.count(start) != 1 or end not in s[s.index(start):]:
        sys.exit("apply_wifi.py: this tree's %s: no %r .. %r" % (p, start[:50], end[:50]))
    s = s[s.index(start):]
    return s[:s.index(end)]


def edit(p, pairs):
    s = get(dst, p)
    for old, new in pairs:
        if s.count(old) != 1 or old == new:
            sys.exit("apply_wifi.py: %s: %d places for %r" % (p, s.count(old), old[:70]))
        s = s.replace(old, new)
    open(dst + "/" + p, "w", encoding="utf-8", newline="").write(s)


MODE = "        esp_wifi_set_mode(WIFI_MODE_STA);\n        esp_wifi_set_config(WIFI_IF_STA, &sta);\n"
RSSI = "int aw_wifi_rssi(void)\n{\n    wifi_ap_record_t ap;\n\n    return (mode == M_HOME && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) ? ap.rssi : 0;\n}\n"
edit("main/net/aw_wifi.c", [
    (MODE, part("main/net/aw_wifi.c", "        /* a home may have several", "        esp_wifi_set_mode(WIFI_MODE_STA);") + MODE),
    (RSSI, part("main/net/aw_wifi.c", "int aw_wifi_ap(char bssid[18]", "\nstatic bool on_netif"))])
R = "int aw_wifi_rssi(void);                /* 0 = not connected */\n"
edit("main/net/aw_net.h", [(R, R + part("main/net/aw_net.h", "int aw_wifi_ap(char bssid[18]", "\n") + "\n")])
edit("main/net/aw_httpd.c", [
    ("    char ssid[33], ip[16], helper[80], host[64], port[8];\n", "    char ssid[33], ip[16], helper[80], host[64], port[8], bssid[18];\n"),
    ("    s.rssi = aw_wifi_rssi();\n", "    s.rssi = aw_wifi_ap(bssid, &s.channel);\n    s.bssid = bssid;\n")])
I = "    int rssi;            /* dBm; 0 = not connected */\n"
edit("components/aw_core/include/aw_portal.h", [(I, I + part("components/aw_core/include/aw_portal.h", "    const char *bssid;", "    int pass_set"))])
edit("components/aw_core/aw_portal.c", [
    ('\\"rssi\\":%d,\\"ap\\"', '\\"rssi\\":%d,\\"bssid\\":\\"%s\\",\\"channel\\":%d,\\"ap\\"'),
    ("s->rssi, ap, helper,", 's->rssi, s->bssid ? s->bssid : "", s->channel, ap, helper,')])
edit("main/web/index.html", [('" (fair)":" (weak)"):"-");', '" (fair)":" (weak)")+(s.bssid?", access point "+s.bssid+", channel "+s.channel:""):"-");')])
print("apply_wifi.py: the access point's choice of this tree joined")
