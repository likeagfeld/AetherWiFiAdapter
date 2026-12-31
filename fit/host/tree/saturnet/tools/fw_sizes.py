#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Aether WiFi Adapter, Part 2: what the linked firmware costs, read from the image file and the linker's map.
  fw_sizes.py sizes --bin APP.bin --map APP.map          app against the slot, static RAM against dram0, our objects
  fw_sizes.py gate  --bin APP.bin --map APP.map          exit 1 when the app passes 90 % of the slot or static RAM
                                                         passes the budget (t4's 102,110 B + 1,024 B: ARCHITECTURE 1.3)
  fw_sizes.py bt    --map APP.map [--sdkconfig FILE]     Bluetooth: compiled in? where is its RAM?
  fw_sizes.py tls-sites [--root saturnet]                every place in our sources that can open a secure connection
  fw_sizes.py heap [--free N] [--reass]                  ARCHITECTURE 1.5's rows with measured parts; exit 1 when a planned
                                                         row does not fit N (default: the assumed 135,576 B; on hardware:
                                                         heap_free from /aether/fw with the helper off)
"""
import argparse, collections, os, re, sys

SLOT = 1966080            # ota_0 / ota_1 on the adapter (1,920 KB)
PCT = 90
DRAM_START = 0x3FFB0000   # where the ESP32's data RAM begins; dram0_0_seg starts above what is kept for Bluetooth
STATIC_BASE = 102110      # t4: .dram0.data 26,638 + .dram0.bss 75,472
STATIC_ADD = 1024         # "Part 2 adds under 1 KB of static data"
RAM_SECTIONS = (".dram0.data", ".dram0.bss")
SECTIONS = RAM_SECTIONS + (".flash.text", ".flash.rodata", ".iram0.text")
OURS = (("platform layer (aether/fw)", re.compile(r"^aefw\w*\.(c|cpp)\.o$")),
        ("p2 library (helper/link, helper/p2)", re.compile(r"^(ael|p2)_\w+\.c\.o$")))


def parse_map(text):
    """-> (sections {name: size}, by_obj {section: Counter(object -> bytes)}, mem {segment: (origin, length)})"""
    sections, by, mem = {}, {s: collections.Counter() for s in SECTIONS}, {}
    lines = text.split("\n")
    i = 0
    while i < len(lines) and not lines[i].startswith("Memory Configuration"): i += 1
    while i < len(lines) and not lines[i].startswith("Linker script and memory map"):
        m = re.match(r"^(\w+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+\w*", lines[i])
        if m: mem[m.group(1)] = (int(m.group(2), 16), int(m.group(3), 16))
        i += 1
    cur, pend, want = None, None, None
    for line in lines[i:]:
        if line.startswith("Cross Reference Table"): break
        m = re.match(r"^(\.[\w.]+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)", line)
        if m:
            cur = m.group(1); sections[cur] = int(m.group(3), 16); want = None; continue
        m = re.match(r"^(\.[\w.]+)\s*$", line)
        if m: cur = None; want = m.group(1); continue
        if want:
            m = re.match(r"^\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)", line)
            if m: cur = want; sections[cur] = int(m.group(2), 16)
            want = None
            continue
        if re.match(r"^\S", line): cur = None; continue
        if cur not in by: continue
        m = re.match(r"^ (\S+)\s*$", line)
        if m: pend = m.group(1); continue
        m = re.match(r"^ (\S+)?\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*)$", line)
        if not m: continue
        name = m.group(1) or pend; pend = None
        size, obj = int(m.group(3), 16), m.group(4).strip()
        if name == "*fill*" or size == 0: continue
        a = re.search(r"([^/\\]+\.a)\(([^)]+)\)", obj)
        by[cur][a.group(1) if a else re.split(r"[/\\]", obj)[-1]] += size
    return sections, by, mem


def static_ram(sections): return sum(sections.get(s, 0) for s in RAM_SECTIONS)


def ours(by):
    """-> [(group, {section: bytes}, [objects])] for the objects this work adds"""
    out = []
    for label, rx in OURS:
        per, objs = {}, set()
        for s in SECTIONS:
            for o, n in by[s].items():
                if rx.match(o): per[s] = per.get(s, 0) + n; objs.add(o)
        out.append((label, per, sorted(objs)))
    return out


def gate(app_bytes, sections, mem, slot=SLOT, pct=PCT, static_max=STATIC_BASE + STATIC_ADD):
    """-> list of reasons the build fails the gate (empty: it passes)"""
    why = []
    limit = slot * pct // 100
    if app_bytes > limit: why.append("the app is %d B: over %d %% of the %d B slot (%d B)" % (app_bytes, pct, slot, limit))
    for s in RAM_SECTIONS:
        if s not in sections: why.append("the map has no %s section: not a map of this firmware" % s)
    st = static_ram(sections)
    if st > static_max: why.append("static RAM (.data + .bss) is %d B: over the budget of %d B" % (st, static_max))
    seg = mem.get("dram0_0_seg")
    if not seg: why.append("the map has no dram0_0_seg")
    elif st > seg[1]: why.append("static RAM %d B does not fit dram0_0_seg (%d B)" % (st, seg[1]))
    return why


# The heap budget (ARCHITECTURE 1.5, arch-probe/budget.txt "COMPACT SCENARIOS"), bytes the built-in helper holds.
HEAP_FREE_ASSUMED = 135576          # estimate: 111 KB relayed + the log ring cut; replaced by the chip's reading
PEER_PLANNED, PEER_MEASURED = 14000, 20536   # the peer table for 20 peers: planned / sizeof measured by part2-peer
P2_DGRAM = 2048                     # p2_dgram.h P2_DGRAM_MAX
REASS_WORST = 10 * 1600             # IP reassembly, if the core's libraries are rebuilt with it: lwIP's default of 10 buffers
HEAP_ROWS = (("Lobby, 20 peers, idle", 50357, True),
             ("Lobby, 20 peers, a secure request running", 110557, True),
             ("Lobby, 20 peers, a secure request running, a save held", 122881, True),
             ("HOST 10 seats, Adaptive/Fixed/Breaks", 76893, True),
             ("HOST 10 seats, Per player", 84301, True),
             ("HOST 10 seats, Adaptive, a save held", 89217, True),
             ("HOST 10 seats, Per player, a save held", 96625, True),
             ("HOST 2 seats, Per player, 4-byte pads, a save held", 93465, True),
             ("Seat, widest row, own save and a host's save arriving", 93821, True),
             ("HOST 10 seats AND a secure request (what the rule forbids)", 137093, False))


def heap_rows(free, reass=False):
    """-> [(row, bytes held, margin, planned)] with the measured peer table in place of the planned one"""
    more = PEER_MEASURED - PEER_PLANNED + (REASS_WORST if reass else 0)
    return [(name, holds + more, free - holds - more, planned) for name, holds, planned in HEAP_ROWS]


def heap_gate(free, reass=False):
    return ["%s: holds %d B, %d B short of %d B" % (n, h, -m, free) for n, h, m, planned in heap_rows(free, reass) if planned and m < 0]


# The joined helper as built (RAM-TALLY.md's rows), from sizes the chip's compiler gave (hold/join-in.sh).
TLS_REQUEST = 60200                 # a secure request, the PC's figure (arch-probe/budget.txt)
CARRIED = 18816                     # task stack, lwIP packets, identity, timers: the plan's figure, not built
GAME_ROWS, GAME_B = 556, 32         # the card's game list the caller lends (RAM-TALLY.md: p2_game_t 32 B)
LENT_ROWS, LENT_B = 278, 40         # the one table of peers' games the caller lends (p2_gl_game_t 40 B)
SAVE = 12324                        # the shared save (P2_LS_SAVE_MAX)
TALLY_ROWS = (("Lobby, 20 peers, idle", None, 0, False),
              ("Lobby, 20 peers, a secure request running", None, TLS_REQUEST, False),
              ("HOST 7 seats x 2 B pads", "host_7x2_s7", 0, False),
              ("HOST 7 seats x 2 B pads, a save held", "host_7x2_s7", 0, True),
              ("HOST 2 seats x 12 B pads", "host_2x12_s2", 0, False),
              ("HOST 2 seats x 12 B pads, a save held", "host_2x12_s2", 0, True),
              ("HOST 7 seats x 2 B, full room of 16 (9 watching)", "host_7x2_s16", 0, False),
              ("HOST 2 seats x 12 B, full room of 16 (14 watching)", "host_2x12_s16", 0, False),
              ("Seat of 7 x 2 B, own save and the host's arriving", "seat_7x2_s7", 0, 2),
              ("Seat of 2 x 12 B, full room of 16, both saves", "seat_2x12_s16", 0, 2))


def tally_sizes(folder):
    """sizeof.txt and ls-sizes.txt of a hold/join.sh run -> ({type: bytes}, {case: block bytes})"""
    types = {k: int(v) for k, v in re.findall(r"(\w+_t)=(\d+)", open(os.path.join(folder, "sizeof.txt")).read())}
    ls = open(os.path.join(folder, "ls-sizes.txt")).read()
    m = re.search(r"sizeof\(p2_ls_t\) = (\d+)", ls)
    if m: types["p2_ls_t"] = int(m.group(1))
    return types, {k: int(v) for k, v in re.findall(r"^(\w+)\s+seats.*?block (\d+)", ls, re.M)}


def tally_rows(folder, free, reass=False):
    types, blocks = tally_sizes(folder)
    base = types["p2_core_t"] + types["ael_con_t"] + GAME_ROWS * GAME_B + LENT_ROWS * LENT_B + P2_DGRAM + CARRIED + (REASS_WORST if reass else 0)
    out = []
    for name, case, more, save in TALLY_ROWS:
        holds = base + more + (types["p2_ls_t"] + blocks[case] if case else 0) + SAVE * int(save)
        out.append((name, holds, free - holds))
    return base, types, blocks, out


def cref(text, symbol):
    """Who refers to a symbol, from the map's cross reference table: [defining object, user, user, ...]"""
    i = text.find("Cross Reference Table")
    if i < 0: return None
    m = re.search(r"^%s\s+(\S+)\n((?:\s+\S+\n)*)" % re.escape(symbol), text[i:], re.M)
    if not m: return []
    return [m.group(1)] + m.group(2).split()


def kept(text, section):
    """Bytes an input section has in the linked image (0: the linker dropped it, or it was never there)."""
    i = text.find("Linker script and memory map")
    j = text.find("Cross Reference Table")
    total = 0
    for m in re.finditer(r"^ %s\s*\n?\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)" % re.escape(section), text[i:j if j > 0 else len(text)], re.M):
        if int(m.group(1), 16): total += int(m.group(2), 16)
    return total


def bt_report(text, sdk):
    sections, by, mem = parse_map(text)
    out = []
    seg = mem.get("dram0_0_seg", (0, 0))
    out.append("dram0_0_seg: origin 0x%08X, length %d B. Below it, from 0x%08X: %d B outside the link (kept for the Bluetooth controller)"
               % (seg[0], seg[1], DRAM_START, seg[0] - DRAM_START))
    for lib in ("libbt.a", "libbtdm_app.a"):
        out.append("%s in the linked image: %s" % (lib, ", ".join("%s %d" % (s, by[s].get(lib, 0)) for s in SECTIONS)))
    for sym in ("btMemRelease", "esp_bt_mem_release", "__wrap_esp_bt_mem_release", "esp_bt_controller_mem_release", "esp_bt_controller_init", "btStart", "esp_bluedroid_init"):
        r = cref(text, sym)
        out.append("%s: %s; its code in the image: %d B" % (sym, "no cross reference table in this map" if r is None else "not in the link" if not r else
                   "defined in %s; referred to by %s" % (os.path.basename(r[0]), ", ".join(os.path.basename(x) for x in r[1:]) or "nobody"), kept(text, ".text." + sym)))
    if sdk is not None:
        for line in sdk.split("\n"):
            if re.match(r"^(# )?CONFIG_(BT_ENABLED|BT_CONTROLLER_ENABLED|BT_BLUEDROID_ENABLED|BT_NIMBLE_ENABLED|BT_CLASSIC_ENABLED|BT_BLE_ENABLED|BTDM_RESERVE_DRAM|BTDM_CTRL_MODE_\w+|BLUEDROID_ENABLED)\b", line):
                out.append("sdkconfig: " + line.strip())
    return out


SECURE = re.compile(r"WiFiClientSecure|NetworkClientSecure|esp_tls_|mbedtls_ssl_|esp_http_client|setCACert|setInsecure")


def tls_sites(root):
    """-> ({relative file: [line numbers that name a secure connection]}, [(file, line) that call the port's https])"""
    sites, calls = {}, []
    for sub in ("aether", "helper"):
        for d, _, files in os.walk(os.path.join(root, sub)):
            for f in sorted(files):
                if not f.endswith((".c", ".cpp", ".h", ".ino")) or f == "aefw_host.c": continue
                p = os.path.join(d, f); rel = os.path.relpath(p, root).replace("\\", "/")
                for n, line in enumerate(open(p, encoding="utf-8", errors="replace"), 1):
                    code = line.split("//")[0] if "://" not in line else line
                    if code.lstrip().startswith("#include"): continue      # naming a header opens nothing
                    if SECURE.search(code): sites.setdefault(rel, []).append(n)
                    if re.search(r"(->|\.)https\s*\(", code): calls.append((rel, n))
    return sites, calls


def function_span(path, start_text):
    """Line numbers (first, last) of the function whose first line contains start_text and that ends at a '}' in column 0."""
    first = None
    for n, line in enumerate(open(path, encoding="utf-8", errors="replace"), 1):
        if first is None and start_text in line: first = n
        elif first is not None and line.startswith("}"): return first, n
    return None


def tls_problems(root):
    """What breaks "one place": -> (problems, notes)"""
    sites, calls = tls_sites(root)
    bad, notes = [], []
    if len(calls) != 1 or calls[0][0] != "aether/fw/aefw.c": bad.append("the port's https function must be called in exactly one place, aefw.c: found %r" % (calls,))
    else:
        span = function_span(os.path.join(root, "aether/fw/aefw.c"), "int aefw_https(")
        if not span or not span[0] <= calls[0][1] <= span[1]: bad.append("the call of the port's https is not inside aefw_https")
    for f, lines in sorted(sites.items()):
        if f == "aether/fw/aefw_esp.cpp":
            span = function_span(os.path.join(root, f), "static int portHttps(")
            out = [n for n in lines if not span or not span[0] <= n <= span[1]]
            if out: bad.append("%s names a secure connection outside portHttps: lines %s" % (f, out))
        elif f == "aether/aether_list.cpp":
            notes.append("%s opens its own secure connection (the dial list's look, lines %s): Part 1 code, NOT behind aefw_https" % (f, lines))
        else: bad.append("%s names a secure connection (lines %s): it must go through aefw_https" % (f, lines))
    return bad, notes


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=("sizes", "gate", "bt", "tls-sites", "heap", "tally"))
    ap.add_argument("--free", type=int, default=HEAP_FREE_ASSUMED); ap.add_argument("--reass", action="store_true")
    ap.add_argument("--sizes", help="tally: the folder of a hold/join.sh run"); ap.add_argument("--bin"); ap.add_argument("--map"); ap.add_argument("--sdkconfig"); ap.add_argument("--root", default="saturnet")
    ap.add_argument("--slot", type=int, default=SLOT); ap.add_argument("--pct", type=int, default=PCT)
    ap.add_argument("--static-max", type=int, default=STATIC_BASE + STATIC_ADD)
    a = ap.parse_args(argv)
    if a.cmd == "tls-sites":
        bad, notes = tls_problems(a.root)
        for n in notes: print("NOTE " + n)
        for b in bad: print("FAIL " + b)
        print("TLS SITES: %s" % ("FAIL" if bad else "one gate (aefw_https) for everything in aether/fw and helper"))
        return 1 if bad else 0
    if a.cmd == "tally":
        base, types, blocks, rows = tally_rows(a.sizes, a.free, a.reass)
        print("ESTIMATE, nothing read on a chip. Free heap taken as %d B%s%s." % (a.free, " (the assumed figure)" if a.free == HEAP_FREE_ASSUMED else "", "; IP reassembly's worst case %d B counted" % REASS_WORST if a.reass else ""))
        print("Every row holds: p2_core_t %d + the console link ael_con_t %d + the card's game list %d x %d + the peers' game table %d x %d (both sizes carried from RAM-TALLY.md) + one datagram buffer %d + carried %d (plan) = %d B"
              % (types["p2_core_t"], types["ael_con_t"], GAME_ROWS, GAME_B, LENT_ROWS, LENT_B, P2_DGRAM, CARRIED, base - (REASS_WORST if a.reass else 0)))
        print("A game adds p2_ls_t %d + the engine's block (p2_ls_size folded by the compiler through stand-ins for its two parts; not checked against a call); a secure request %d; a save %d. The Per player engine is in no row." % (types["p2_ls_t"], TLS_REQUEST, SAVE))
        for n, h, m in rows: print("  %-56s %7d   %s %7d" % (n, h, "margin   " if m >= 0 else "SHORT BY ", abs(m)))
        return 0
    if a.cmd == "heap":
        print("free heap taken as %d B%s; peer table %d B (measured) in place of %d B (planned)%s"
              % (a.free, " (the estimate)" if a.free == HEAP_FREE_ASSUMED else "", PEER_MEASURED, PEER_PLANNED, "; IP reassembly's worst case %d B" % REASS_WORST if a.reass else ""))
        for n, h, m, planned in heap_rows(a.free, a.reass): print("  %-62s %7d   margin %7d%s" % (n, h, m, "" if planned else "   (not gated)"))
        why = heap_gate(a.free, a.reass)
        for w in why: print("GATE FAIL: " + w)
        print("FW HEAP GATE: %s" % ("FAIL" if why else "PASS"))
        return 1 if why else 0
    text = open(a.map, encoding="utf-8", errors="replace").read()
    if a.cmd == "bt":
        print("\n".join(bt_report(text, open(a.sdkconfig, encoding="utf-8", errors="replace").read() if a.sdkconfig else None)))
        return 0
    sections, by, mem = parse_map(text)
    app = os.path.getsize(a.bin)
    st = static_ram(sections); seg = mem.get("dram0_0_seg", (0, 0))
    print("app image: %d B = %.1f %% of the %d B slot (gate at %d %% = %d B; %d B free in the slot)" % (app, 100.0 * app / a.slot, a.slot, a.pct, a.slot * a.pct // 100, a.slot - app))
    print("static RAM: .dram0.data %d + .dram0.bss %d = %d B of dram0_0_seg %d B (budget %d B; the rest of the segment, %d B, starts the heap)"
          % (sections.get(".dram0.data", 0), sections.get(".dram0.bss", 0), st, seg[1], a.static_max, seg[1] - st))
    for s in (".flash.text", ".flash.rodata", ".iram0.text"): print("%s: %d B" % (s, sections.get(s, 0)))
    for label, per, objs in ours(by):
        print("%s: %s  [%s]" % (label, ", ".join("%s %d" % (s, per.get(s, 0)) for s in SECTIONS) + ", all %d" % sum(per.values()), " ".join(objs) or "nothing linked"))
        for o in objs: print("    %-22s %s" % (o, ", ".join("%s %d" % (s, by[s].get(o, 0)) for s in SECTIONS if by[s].get(o, 0))))
    if a.cmd == "gate":
        why = gate(app, sections, mem, a.slot, a.pct, a.static_max)
        for w in why: print("GATE FAIL: " + w)
        print("FW SIZE GATE: %s" % ("FAIL" if why else "PASS"))
        return 1 if why else 0
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
