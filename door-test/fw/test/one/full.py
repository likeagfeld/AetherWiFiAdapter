# SPDX-License-Identifier: GPL-3.0-only
"""full.py DIR COMPONENTS [rehearse RH_APP]: the lines the full firmware needs for the component aedoor, put into a copy of its source"""
import sys
d, comps, *rh = sys.argv[1:]
def ed(p, *rs):
    s = open(f"{d}/{p}", encoding="utf-8", newline="").read()
    for a, b in rs: assert s.count(a) == 1, (p, a, s.count(a)); s = s.replace(a, b)
    open(f"{d}/{p}", "w", encoding="utf-8", newline="").write(s)
ed("CMakeLists.txt", ("include($ENV{IDF_PATH}", f"set(EXTRA_COMPONENT_DIRS {' '.join([comps] + rh[1:])})\nset(AEDOOR_WHO ONE)\nset(AEDOOR_FULL 1)\n" + ("set(AEDOOR_REHEARSE 1)\n" if rh else "") + "if(DEFINED ENV{AE_QUIET})\n    list(APPEND EXTRA_COMPONENT_DIRS $ENV{AE_QUIET})\nendif()\ninclude($ENV{IDF_PATH}"),
   *([("project(aether-wifi-adapter)", "project(aether-wifi-adapter-one)")] if rh else []))       # the rehearsal's file: another name, so that no ordinary adapter takes it
ed("main/CMakeLists.txt", ("${more}\n", "${more} aedoor\n"))
ed("main/net/aw_ota.c", ('#include "aw_net.h"\n', '#include "aw_net.h"\n#include "aedoor.h"\n'), ("== AW_LAY_TWO ?", "== AW_LAY_TWO && !aedoor_here() ?"))
ed("main/main.c", ('#include "esp_log.h"\n', '#include "esp_log.h"\n#include "aedoor.h"\n'), ("""            held = gpio_get_level(AW_BUTTON_GPIO) == 0 ? held + 1 : 0;
            if (held == BUTTON_SETUP_S) {""", """            int down = gpio_get_level(AW_BUTTON_GPIO) == 0;

            held = down ? held + 1 : 0;
            if (aedoor_here() ? aedoor_button(down, aw_upload_hold()) : held == BUTTON_SETUP_S) {"""))
