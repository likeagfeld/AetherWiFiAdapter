#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Aether WiFi Adapter: makes the build copies of SATURNET's sketch file and red.h (0.7 and 0.7.1) from the ones in
upstream/. Every addition is a whole line marked AETHER; every other byte stays as it is in upstream/.
usage: apply_lines.py ino|red|ino071|red071 <upstream file> <build copy>"""
import sys

NOTICE = ("// AETHER: changed 2026-12-24 for the Aether WiFi Adapter project: whole lines added, each marked AETHER.\n"
          "// AETHER: their code is in aether_shim.h / aether_shim.cpp / aether_net.h. Nothing of SATURNET's is removed.\n")
SPDX = "// SPDX-License-Identifier: GPL-3.0-only\n"
EDITS = {
    # file: [(text that must occur exactly once, what it becomes)], lines added
    "ino": ([
        (SPDX, SPDX + NOTICE),
        ('extern "C" {\n#include "qrcodegen.h"\n}\n',
         'extern "C" {\n#include "qrcodegen.h"\n}\n'
         '#include "aether_shim.h"                               // AETHER: Serial output also kept in memory, for reading over WiFi\n'),
        ('#include "enlace2.h"\n',
         '#include "enlace2.h"\n'
         '#include "aether_net.h"                                // AETHER: an Aether disc\'s call goes to the helper\'s door\n'),
        ('  p.begin("saturnet"); red = p.getString("red", ""); clave = p.getString("clave", ""); p.end();\n  WiFi.mode(WIFI_STA);\n',
         '  p.begin("saturnet"); red = p.getString("red", ""); clave = p.getString("clave", ""); p.end();\n'
         '  aetherRed(red, clave);                               // AETHER: no network of its own yet: use the one the Aether firmware has\n'
         '  WiFi.mode(WIFI_STA);\n'),
    ], 5),
    "red": ([
        (SPDX, SPDX + NOTICE),
        ('static const char* llamada() {\n',
         'static const char* aetherCall();                       // AETHER: in aether_net.h; nullptr when the number is not an Aether disc\'s\n'
         'static const char* llamada() {\n'
         '  if (const char* a = aetherCall()) return a;          // AETHER: 7926 goes to the helper; every other number, as before\n'),
        ('  while (true) {\n    vTaskDelay(pdMS_TO_TICKS(20));\n    if (mLlamada != hecha) {\n',
         '  while (true) {\n    vTaskDelay(pdMS_TO_TICKS(20));\n'
         '    aetherListTick(mLlamada != hecha || (mTramas && millis() - mVista < 30000));   // AETHER: the dial list is looked for between games only (nothing in builds without it)\n'
         '    if (mLlamada != hecha) {\n'),
    ], 5),
}
# SATURNET 0.7.1: he has his own log over WiFi (registro.h), so no tee; his setup() names the adapter before WiFi.mode.
EDITS["ino071"] = ([
    (SPDX, SPDX + NOTICE),
    ('extern "C" {\n#include "qrcodegen.h"\n}\n',
     'extern "C" {\n#include "qrcodegen.h"\n}\n'
     '#include "aether_shim.h"                               // AETHER: the way back, the stored network, the helper\'s address\n'),
    EDITS["ino"][0][2],
    ('  p.begin("saturnet"); red = p.getString("red", ""); clave = p.getString("clave", ""); p.end();\n  WiFi.setHostname("saturnet");',
     '  p.begin("saturnet"); red = p.getString("red", ""); clave = p.getString("clave", ""); p.end();\n'
     '  aetherRed(red, clave);                               // AETHER: no network of its own yet: use the one the Aether firmware has\n'
     '  WiFi.setHostname("saturnet");'),
], 5)
EDITS["red071"] = EDITS["red"]


def apply(kind, text):
    edits, added = EDITS[kind]
    if "AETHER" in text: raise SystemExit("apply_lines: the file already has the mark (applied twice, or not the upstream file)")
    for old, new in edits:
        if text.count(old) != 1:
            raise SystemExit("apply_lines: expected exactly one place for %r, found %d" % (old[:50], text.count(old)))
        text = text.replace(old, new)
    return text, added


def check(kind, src, out):
    """The build copy without its AETHER lines must be the upstream file, byte for byte."""
    added = EDITS[kind][1]
    lines = out.split("\n")
    ours = [l for l in lines if "AETHER" in l]
    rest = "\n".join(l for l in lines if "AETHER" not in l)
    if rest != src or len(ours) != added:
        raise SystemExit("apply_lines: the result differs from upstream by more than the %d marked lines" % added)
    return len(ours)


if __name__ == "__main__":
    kind = sys.argv[1]
    src = open(sys.argv[2], newline="").read()
    out, _ = apply(kind, src)
    n = check(kind, src, out)
    open(sys.argv[3], "w", newline="").write(out)
    print("%s: lines %d -> %d; added %d, all marked; without them identical to upstream" % (kind, src.count("\n"), out.count("\n"), n))
