"""The router and a PC on the emulated wire (raw frames over QEMU's socket link): DHCP and ARP, then multicast questions for both names."""
import socket, struct, subprocess, sys, time
name, img = sys.argv[1:3]; ME = bytes.fromhex("020000000001"); MYIP = bytes([10, 9, 8, 1]); IPS = [bytes([10, 9, 8, 50]), bytes([10, 9, 8, 77])]
L = socket.socket(); L.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); L.bind(("127.0.0.1", 7777)); L.listen(1)
q = subprocess.Popen("exec qemu-system-xtensa -drive file=/tmp/efuse.bin,if=none,format=raw,id=efuse -global driver=nvram.esp32.efuse,property=drive,value=efuse -global driver=timer.esp32.timg,property=wdt_disable,value=true -nographic -machine esp32 -m 4M -drive file=%s,if=mtd,format=raw -nic socket,model=open_eth,connect=127.0.0.1:7777 > /t/out/%s.ser 2>&1 < /dev/null" % (img, name), shell=True)
L.settimeout(20); c, _ = L.accept(); c.settimeout(0.2); buf = b""; phase = 0; hostname = set()
def csum(b):
    b += b"\0" * (len(b) % 2); s = sum(struct.unpack(">%dH" % (len(b) // 2), b))
    while s >> 16: s = (s & 65535) + (s >> 16)
    return ~s & 65535
def eth(dst, typ, p): f = dst + ME + struct.pack(">H", typ) + p; f += b"\0" * (60 - len(f)); c.sendall(struct.pack(">I", len(f)) + f)
def udp(dmac, dip, sp, dp, p):
    u = struct.pack(">HHHH", sp, dp, 8 + len(p), 0) + p; h = struct.pack(">BBHHHBBH4s4s", 0x45, 0, 20 + len(u), 1, 0, 255, 17, 0, MYIP, dip)
    h = h[:10] + struct.pack(">H", csum(h)) + h[12:]; eth(dmac, 0x800, h + u)
def qname(b, i):
    out = []; hop = 0; end = None
    while b[i]:
        if b[i] >= 192: end = end or i + 2; i = (b[i] & 63) << 8 | b[i + 1]; hop += 1; assert hop < 20; continue
        out.append(b[i + 1:i + 1 + b[i]].decode()); i += 1 + b[i]
    return ".".join(out), end or i + 1
def frame(f, seen):
    global phase
    t = f[12:14]
    if t == b"\x08\x06" and f[20:22] == b"\0\1" and f[38:42] == MYIP:
        eth(f[6:12], 0x806, struct.pack(">HHBBH", 1, 0x800, 6, 4, 2) + ME + MYIP + f[22:32])
    if t != b"\x08\x00" or f[23] != 17: return
    ih = (f[14] & 15) * 4; sp, dp = struct.unpack(">HH", f[14 + ih:18 + ih]); p = f[22 + ih:14 + struct.unpack(">H", f[16:18])[0]]
    if dp == 67:
        o = {}; i = 240
        while i < len(p) and p[i] != 255:
            if p[i]: o[p[i]] = p[i + 2:i + 2 + p[i + 1]]; i += 2 + p[i + 1]
            else: i += 1
        kind = o[53][0]; ip = IPS[phase]
        if kind == 3 and o.get(50, p[12:16]) not in (ip, b"\0" * 4): typ = 6
        else: typ = {1: 2, 3: 5}.get(kind)
        if typ:
            opt = b"\x63\x82\x53\x63" + bytes([53, 1, typ, 54, 4]) + MYIP + (bytes([51, 4, 0, 0, 14, 16, 1, 4, 255, 255, 255, 0, 3, 4]) + MYIP if typ != 6 else b"") + b"\xff"
            r = b"\x02\x01\x06\0" + p[4:8] + b"\0" * 4 + b"\0" * 4 + (ip if typ != 6 else b"\0" * 4) + MYIP + b"\0" * 4 + p[28:44] + b"\0" * 192 + opt
            udp(b"\xff" * 6, b"\xff" * 4, 67, 68, r + b"\0" * 60)
    if sp == 5353 and p[2] & 128:
        i = 12; n = struct.unpack(">4H", p[4:12])
        for _ in range(n[0]): _, i = qname(p, i); i += 4
        for _ in range(sum(n[1:])):
            who, i = qname(p, i); ty, cl, ttl, ln = struct.unpack(">HHIH", p[i:i + 10]); i += 10
            if ty == 1: seen.setdefault(who, set()).add((".".join(map(str, p[i:i + 4])), "gone" if ttl == 0 else "here"))
            i += ln
def pump(secs, seen):
    global buf; e = time.time() + secs
    while time.time() < e:
        try: buf += c.recv(65536)
        except socket.timeout: continue
        while len(buf) >= 4 and len(buf) >= 4 + struct.unpack(">I", buf[:4])[0]:
            n = struct.unpack(">I", buf[:4])[0]; f = buf[4:4 + n]; buf = buf[4 + n:]; frame(f, seen)
def ask(host, tries=4):
    seen = {}
    for _ in range(tries):
        d = b"\0\0\0\0\0\1\0\0\0\0\0\0" + b"".join(bytes([len(x)]) + x.encode() for x in host.split(".")) + b"\0\0\1\0\1"
        udp(bytes.fromhex("01005e0000fb"), bytes([224, 0, 0, 251]), 5353, 5353, d); pump(1.5, seen)
        if host in seen: break
    return sorted(seen.get(host, ()))
ser = lambda: open("/t/out/%s.ser" % name, errors="replace").read()
def wait(text, secs):
    e = time.time() + secs
    while text not in ser() and time.time() < e: pump(0.2, {})
    return text in ser()
NAMES = ("aether.local", "aether-adapter.local")
wait("GOT IP", 60); pump(4, {})
for h in NAMES: print("  before: %-22s" % h, ask(h) or "no answer", flush=True)
nm = lambda s: b"".join(bytes([len(x)]) + x.encode() for x in s.split(".")) + b"\0"
def packet(i):          # what a home's devices say: a service's PTR, SRV and TXT, about 300 B
    sv, me = "_googlecast._tcp.local", "device-%02d._googlecast._tcp.local" % i
    txt = b"".join(bytes([40]) + (b"key%d=" % k).ljust(40, b"x") for k in range(4))
    return b"\0\0\x84\0\0\0\0\3\0\0\0\0" + nm(sv) + struct.pack(">HHIH", 12, 1, 120, len(nm(me))) + nm(me) \
        + nm(me) + struct.pack(">HHIH", 33, 0x8001, 120, 6 + len(nm("d%02d.local" % i))) + struct.pack(">HHH", 0, 0, 8009) + nm("d%02d.local" % i) \
        + nm(me) + struct.pack(">HHIH", 16, 0x8001, 4500, len(txt)) + txt
for k in (0, 1, 2):
    if not wait("ARMED %d" % k, 60): print("NOT ARMED", k); break
    for i in range(40):     # one every 4 ms: the emulated Ethernet has room for only a few frames at once and drops the rest
        udp(bytes.fromhex("01005e0000fb"), bytes([224, 0, 0, 251]), 5353, 5353, packet(i)); time.sleep(0.004)
    t0 = time.time(); seen = {}; at = {}
    while len(at) < 2 and time.time() - t0 < 12:
        for h in NAMES:
            if h not in at: udp(bytes.fromhex("01005e0000fb"), bytes([224, 0, 0, 251]), 5353, 5353, b"\0\0\0\0\0\1\0\0\0\0\0\0" + nm(h) + b"\0\1\0\1")
        e = time.time() + 0.5
        while time.time() < e:
            pump(0.02, seen)
            for h in NAMES:
                if h in seen and h not in at: at[h] = time.time() - t0
    print("  burst %d: answered after its last packet:" % k, {h: "%.2f s" % at[h] if h in at else "NOT in 12 s" for h in NAMES}, flush=True)
    wait("BURST %d" % k, 40)
wait("DONE", 5)
for l in ser().splitlines():
    if l.startswith(("QUEUE", "ARMED", "BURST", "DONE")) or "abort" in l or "Guru" in l: print("  adapter:", l)
q.kill()
