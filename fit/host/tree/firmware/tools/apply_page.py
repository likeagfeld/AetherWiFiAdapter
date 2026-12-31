# SPDX-License-Identifier: GPL-3.0-only
"""This tree's settings page, whole, and what "back to set-up" forgets, put into a copy of an older firmware source.
Runs after apply_upload.py and apply_wifi.py. Usage: apply_page.py <this tree's firmware dir> <the copy's firmware dir>
Every change is one exact place: a place not found exactly once stops the build."""
import shutil, sys

src, dst = sys.argv[1:3]


def get(d, p):
    return open(d + "/" + p, encoding="utf-8", newline="").read()


def part(p, start, end):
    s = get(src, p)
    if s.count(start) != 1 or end not in s[s.index(start):]:
        sys.exit("apply_page.py: this tree's %s: no %r .. %r" % (p, start[:50], end[:50]))
    s = s[s.index(start):]
    return s[:s.index(end)]


def edit(p, old, new):
    s = get(dst, p)
    if s.count(old) != 1:
        sys.exit("apply_page.py: %s: %d places for %r" % (p, s.count(old), old[:70]))
    open(dst + "/" + p, "w", encoding="utf-8", newline="").write(s.replace(old, new))


shutil.copyfile(src + "/main/web/index.html", dst + "/main/web/index.html")
C = "components/aw_core/"
H = "aw_p_err_t aw_portal_set_helper(const aw_store_t *st, const char *body, size_t len);\n"
edit(C + "include/aw_portal.h", H, H + part(C + "include/aw_portal.h", "/* Back to set-up:", "/* salt: 16"))
edit(C + "aw_portal.c", "static void admin_hash(", part(C + "aw_portal.c", "int aw_portal_forget_net(", "static void admin_hash(") + "static void admin_hash(")
edit(C + "aw_portal.c", "The admin password must", "The adapter password must")
edit("main/net/aw_store.c", "    erase(NULL, AW_K_SSID);\n    erase(NULL, AW_K_PASS);\n", "    aw_portal_forget_net(&store);\n")
print("apply_page.py: the settings page of this tree joined")
