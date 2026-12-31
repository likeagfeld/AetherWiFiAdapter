"""mkcfg.py RED.H OUT: the server lines, taken from SATURNET's own file at build time. Prints none of them."""
import re, sys
s = open(sys.argv[1], encoding="utf-8").read()
a = re.search(r'WiFi\.hostByName\("([^"]+)", stunIP\)', s)
b = re.search(r'h\.begin\(c, String\("([^"]+)"\) \+ accion \+ "&gameID=" JUEGO_ID "&client_ip=" \+ miIP \+ extra \+ "([^"]+)"\)', s)
c = re.search(r'setUserAgent\("([^"]+)"\)', s)
if not (a and b and c and b.group(1).endswith("action=")): sys.exit("the server lines were not found")
open(sys.argv[2], "w", newline="\n").write(
    "/* made by tools/build-meas.sh from SATURNET's red.h */\n#define AW_MCHIP_STUN_HOST \"%s\"\n#define AW_MCHIP_ASK_HEAD \"%s\"\n"
    "#define AW_MCHIP_ASK_TAIL \"%s\"\n#define AW_MCHIP_AGENT \"%s\"\n#define AW_MCHIP_MM_URL \"%s\"\n"
    % (a.group(1), b.group(1)[:-len("action=")], b.group(2), c.group(1), b.group(1)[:-len("?action=")]))
