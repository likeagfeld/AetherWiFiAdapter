#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Aether WiFi Adapter: test vectors taken from the behaviour of eaudunord's netlink.py and of Python's
configparser (which netlink.py uses to read netlink_config.ini). Nothing of netlink.py is copied into this
project: the chosen methods are compiled from the tester's own copy and run here, as a reference.

No network: `requests` is replaced by a stand-in that hands back the bytes given here, and the sign-in runs
against a listener on 127.0.0.1. The class is never constructed (its constructor would download the list and
could rewrite the file beside it); every file it touches is in a temporary folder.

usage: python -I gen_oracle.py <netlink.py> <netlink_config.ini> <out.h> <aether_wifi_helper.py>"""
import ast, configparser, hashlib, os, queue, re, shutil, socket, struct, sys, tempfile, threading, time

KEEP = {"read_config", "check_number", "ppp_fix_frame_delimiters", "netlink_server", "netlink_standard_server",
        "netlink_transparent_server"}


class Log:
    def __init__(self): self.lines = []
    def _add(self, fmt, *a):
        try: self.lines.append(fmt % a if a else str(fmt))
        except Exception: self.lines.append(str(fmt))
    info = debug = warning = error = _add


class FakeRequests:
    """What read_config needs of `requests`: get(), and the two exception names."""
    class exceptions:
        class RequestException(Exception): pass
        class SSLError(RequestException): pass

    def __init__(self): self.body = None; self.calls = 0

    def get(self, url, timeout=None):
        self.calls += 1
        if self.body is None: raise self.exceptions.RequestException("offline (test)")
        body = self.body

        class R:
            content = body
            def raise_for_status(self): pass
        return R()


def load(path, fake_requests, fake_file):
    src = open(path, encoding="utf-8").read()
    tree = ast.parse(src)
    cls = [n for n in tree.body if isinstance(n, ast.ClassDef) and any(getattr(m, "name", "") == "check_number" for m in n.body)][0]
    cls.body = [m for m in cls.body if isinstance(m, ast.FunctionDef) and m.name in KEEP]
    assert {m.name for m in cls.body} == KEEP, "netlink.py no longer has: %s" % (KEEP - {m.name for m in cls.body})
    ns = {"os": os, "time": time, "socket": socket, "threading": threading, "queue": queue, "configparser": configparser,
          "requests": fake_requests, "__file__": fake_file, "__name__": "netlink_oracle"}
    exec(compile(ast.Module([cls], []), path, "exec"), ns)
    return ns[cls.name], src


def fresh(cls):
    o = object.__new__(cls)
    o.logger = Log(); o.servers = {}; o.osName = "windows"; o.mode = "idle"; o.ms = None; o.dial_string = ""
    o.vpn = False; o.dcnet = False; o.dial_modifier = {"modifier": None, "modified": 0}
    o.usb_serial_port = None; o.usb = None; o.modem = None
    return o


# ---------------------------------------------------------------- C output
def cbytes(b):
    out = []
    for c in b:
        if c in (0x22, 0x5C, 0x3F) or c < 0x20 or c > 0x7E: out.append("\\%03o" % c)
        else: out.append(chr(c))
    return '"' + "".join(out) + '"'


def esc(s):
    return s.replace("\\", "\\\\").replace("\n", "\\n").replace("\t", "\\t").replace("\r", "\\r")


def dump(servers):
    """One line per key: code TAB key=value, sorted by code then key. The C tests build the same text."""
    return "".join("%s\t%s=%s\n" % (esc(code), esc(k), esc(v)) for code in sorted(servers) for k, v in sorted(servers[code].items()))


# ---------------------------------------------------------------- 1. the reader (configparser as netlink.py uses it)
INI_CASES = [
    ("plain", "[server:1]\nhost = a.example\nport = 5\n"),
    ("hash and semicolon inside a value are data", "[server:1]\nhost=h\nport=1\nshared_secret = Abc!Net#Key;x ; y # z\n"),
    ("colon delimiter and equals inside the value", "[server:2]\nhost: h.example\nport : 7\nname: a=b:c\n"),
    ("first delimiter wins", "[server:2]\nhost=h\nport=1\nname = a:b=c\n"),
    ("keys are lower-cased, values and codes are not", "[server:AbC]\nHOST = Mixed.Example\nPort = 9\nNaMe = Xy\n"),
    ("crlf line ends", "[server:3]\r\nhost = h\r\nport = 1\r\n\r\n[server:4]\r\nhost = i\r\nport = 2\r\n"),
    ("bare cr line ends", "[server:3]\rhost = h\rport = 1\r"),
    ("no final newline", "[server:3]\nhost = h\nport = 1"),
    ("comment lines, also indented", "# c\n; d\n[server:5]\n  # indented\n\t; tab\nhost = h\nport = 1\n"),
    ("continuation lines join with a newline", "[server:6]\nhost = h\nport = 1\nname = one\n  two\n   three\n"),
    ("a comment inside a continuation is dropped", "[server:6]\nhost = h\nport = 1\nname = one\n  # no\n  two\n"),
    ("an empty line inside a continuation is kept", "[server:6]\nhost = h\nport = 1\nname = one\n\n  two\n"),
    ("an empty line then a key ends the value", "[server:6]\nhost = h\nname = one\n\nport = 1\n"),
    ("indented key after a section is still a key", "[server:6]\n  host = h\n  port = 1\n"),
    ("deeper indent after an indented key continues it", "[server:6]\n  host = h\n    more\n  port = 1\n"),
    ("empty value", "[server:7]\nhost = h\nport = 1\nshared_secret =\nname=\n"),
    ("spaces around everything", "  [server:8]  \n   host   =   h   \n   port=  1\n"),
    ("section name kept as written between the brackets", "[ server:9 ]\nhost = h\nport = 1\n[server: 10]\nhost = i\nport = 2\n"),
    ("text after the closing bracket is ignored", "[server:11] trailing\nhost = h\nport = 1\n"),
    ("other sections are not servers", "[Metadata]\nversion = 5\n[Serial Port]\nport = x\n[server:12]\nhost = h\nport = 1\n[Server:13]\nhost = no\n"),
    ("code may contain a colon", "[server:1:2]\nhost = h\nport = 1\n"),
    ("empty code", "[server:]\nhost = h\nport = 1\n"),
    ("unknown keys are carried", "[server:14]\nhost = h\nport = 1\nhandler = transparent\nppp_fix_delimiters = Yes\ndcnow = true\nzzz = 1\n"),
    ("DEFAULT keys reach every section", "[DEFAULT]\nauth_magic = DFLT\nport = 99\n[server:15]\nhost = h\n[server:16]\nhost = i\nport = 3\n"),
    ("percent doubled is one percent", "[server:17]\nhost = h\nport = 1\nshared_secret = 100%%sure\n"),
    ("value with tabs", "[server:18]\nhost\t=\th\nport\t=\t1\nname = a\tb\n"),
    ("key with inner spaces", "[server:19]\nhost = h\nport = 1\nmy key = v\n"),
    ("bytes above ascii pass through", "[server:20]\nhost = h\nport = 1\nname = Caf\u00e9 \u30b5\u30bf\u30fc\u30f3\n"),
    ("same section twice in two files is not this case; once here", "[server:21]\nhost = h\nport = 1\n"),
    # the whole file is refused
    ("ERR duplicate key", "[server:30]\nhost = h\nhost = i\nport = 1\n"),
    ("ERR duplicate key differing in case", "[server:30]\nhost = h\nHost = i\nport = 1\n"),
    ("ERR duplicate section", "[server:31]\nhost = h\nport = 1\n[server:31]\nname = again\n"),
    ("ERR line without a delimiter", "[server:32]\nhost = h\nport = 1\njust words\n"),
    ("ERR key before any section", "host = h\n[server:33]\nport = 1\n"),
    ("ERR empty key", "[server:34]\n= v\nhost = h\n"),
    ("ERR lone percent", "[server:35]\nhost = h\nport = 1\nshared_secret = 50%off\n"),
    ("ERR percent at the end", "[server:35]\nhost = h\nport = 1\nshared_secret = half%\n"),
    ("ERR unclosed section header", "[server:36\nhost = h\n"),
    ("ERR lone percent in DEFAULT reaches a server", "[DEFAULT]\nx = 5%\n[server:51]\nhost = h\nport = 1\n"),
    ("ERR byte order mark", "\ufeff[server:52]\nhost = h\nport = 1\n"),
    ("percent in a section that is not a server is not looked at", "[DCNet]\nurl = a%20b\n[server:50]\nhost = h\nport = 1\n"),
    ("percent in DEFAULT with no server section", "[DEFAULT]\nx = 5%\n[Other]\ny = 1\n"),
    ("a header runs to the last closing bracket on its line", "[server:53]x]\nhost = h\nport = 1\n"),
    ("an unclosed header after a section is a key", "[server:54]\nhost = h\nport = 1\n[server:55\n"),
    ("empty file", ""),
    ("only comments", "; nothing\n# here\n"),
]
# refused by this firmware although Python would substitute: kept out of the oracle comparison, checked by hand in test_ini.c
INI_C_REJECTS = [("percent reference", "[server:40]\nhost = h\nport = 1\nname = %(host)s\n")]


def ini_expect(cls, text, tmp):
    """netlink.py:369-375 on a file: the servers table, or None when Python raises."""
    p = os.path.join(tmp, "case.ini")
    with open(p, "wb") as f: f.write(text if isinstance(text, bytes) else text.encode("utf-8"))
    try:
        cfg = configparser.ConfigParser()
        with open(p, encoding="utf-8") as f: cfg.read_file(f)
        servers = {}
        for section in cfg.sections():
            if section.startswith("server:"):
                servers[section.split(":", 1)[1]] = dict(cfg.items(section))
        return servers
    except (configparser.Error, UnicodeDecodeError):
        return None


# ---------------------------------------------------------------- 2. the version line (netlink.py:240-251, run from the real read_config)
VERSION_CASES = [
    b"[Metadata]\nversion = 202612210958\n", b"[Metadata]\nversion=7\n", b"[Metadata]\nversion   =   0042  \n",
    b"; no such line\n[server:1]\nhost=h\n", b"[Metadata]\nversion = abc\n", b"[Metadata]\nversion = \n",
    b"[Metadata]\nversion = 12 34\n", b"; version = 3 in a comment comes first\n[Metadata]\nversion = 9\n",
    b"[Metadata]\nVersion = 5\nversion = 6\n", b"[Metadata]\r\nversion = 77\r\n", b"[Metadata]\nversion = -4\n",
    b"[Metadata]\nversion = 99999999999999999999\n", b"[Metadata]\nmyversion = 8\n", b"x version=1 version=2\n",
    b"[Metadata]\nversion = 1.5\n", b"[Metadata]\nversion = 18446744073709551615\n", b"[Metadata]\nversion = 18446744073709551616\n",
    b"[Metadata]\nversion = 0\n",
]


def versions_seen(cls, tmp, upstream, local):
    """Runs the real read_config with `upstream` as the download and `local` (or no file) beside the script.
    Returns (servers, log lines, the file as it is afterwards) or None when it raised."""
    d = tempfile.mkdtemp(dir=tmp)
    cfgp = os.path.join(d, "netlink_config.ini")
    if local is not None:
        with open(cfgp, "wb") as f: f.write(local)
    REQ.body = upstream
    NS_FILE[0] = os.path.join(d, "netlink.py")
    o = fresh(cls)
    try:
        cls.read_config.__globals__["__file__"] = NS_FILE[0]
        o.read_config()
    except Exception as e:
        return None, o.logger.lines + ["raised %s" % type(e).__name__], None
    after = open(cfgp, "rb").read() if os.path.isfile(cfgp) else None
    return o.servers, o.logger.lines, after


def version_expect(cls, tmp, data):
    """The version read_config sees in `data`: fed as the download over a local file of version 1 with a marker
    server; the log line names the upstream version when it is taken. 0 = not usable (None, or it raised)."""
    servers, lines, _ = versions_seen(cls, tmp, data, b"[Metadata]\nversion = 1\n")
    for l in lines:
        if l.startswith("config updated (v1 to v"): return int(l.split("to v", 1)[1].split(")")[0])
        if l.startswith("config is up to date"): return -1          # upstream version <= 1: told apart below
    return 0


# ---------------------------------------------------------------- 3. the merge (netlink.py:290-375 on real files)
UP = ("[Metadata]\nversion = 10\n\n[server:100]\nname = Up100\nhost = up.example\nport = 1\nshared_secret = S#1\n\n"
      "[server:200]\nname = Up200\nhost = up2.example\nport = 2\nhandler = transparent\n")
MERGE_CASES = [
    ("local adds a new code", UP, "[Metadata]\nversion = 1\n[server:300]\nname = Mine\nhost = mine.example\nport = 3\n"),
    ("same code: the downloaded one wins", UP, "[Metadata]\nversion = 1\n[server:100]\nname = MineWins?\nhost = evil.example\nport = 666\n"),
    ("same code and a new one", UP, "[Metadata]\nversion = 1\n[server:200]\nhost = x\nport = 9\n[server:201]\nhost = y.example\nport = 8\nshared_secret = k\n"),
    ("local has no version line", UP, "[server:301]\nhost = z.example\nport = 4\n"),
    ("no local file", UP, None),
    ("local with other sections only", UP, "[Metadata]\nversion = 2\n[Serial Port]\nport = /dev/x\n"),
    ("codes differing in case are different codes", UP.replace("server:100", "server:Ab"), "[Metadata]\nversion = 1\n[server:aB]\nhost = low.example\nport = 5\n"),
    ("two local additions keep their own keys", UP, "[Metadata]\nversion = 1\n[server:400]\nhost = a.example\nport = 1\nhandler = transparent\nppp_fix_delimiters = true\n[server:401]\nhost = b.example\nport = 2\nauth_magic = MAGI\nauth_timeout = 2.5\nshared_secret = q\n"),
]


# ---------------------------------------------------------------- 4. dialled numbers (netlink.py:1620-1631 then check_number)
DIAL_TEXTS = ["0118983344", "011-898-3344", "199401", "199412", "1994 07", "9,199401", "*70,199402", "*70,,199404", "9", "0", "00", "000",
              "#0118983344#", "#199401#", "#010#", "#01#", "#192168001050#", "#192*168*1*50#", "1994011", "19940", "", "7926", "#7926#",
              "0352002700", "035-200-2700", "18002071194", "0642542154", "*69", "*70", "5551234", "199401,", ",199401", "199401;", "W199401",
              "199401#", "#", "##", "1,2,3", "9,0", "9,00", "0,199401", "00,199401", "199408", "199409", "199410", "199411", "199405", "199406"]
FILTER_LINE = "if c in b'0123456789*#,'"


def dial_split(text):
    """netlink.py:1620-1631, written out here (it sits in the middle of serial_poll and cannot be run alone);
    main() checks that the source still has the same filter and the same comma rule."""
    raw = bytes(bytearray(c for c in text.encode("ascii") if c in b'0123456789*#,')).decode("ascii")
    if "," in raw:
        prefix, dial = raw.split(",", 1)
        dial = dial.replace(",", "")
    else:
        prefix, dial = None, raw
    return prefix, dial


def dial_expect(cls, servers, text):
    o = fresh(cls); o.servers = dict(servers); o.dial_modifier = {"modifier": None, "modified": 0}
    prefix, dial = dial_split(text)
    if prefix: o.check_number(prefix)
    got = o.check_number(dial)
    return dial, got["client"], (o.dial_string if got["client"] == "netlink_server" else "")


# ---------------------------------------------------------------- 5. sign-in (netlink_server on a loopback listener)
class FakeSer:
    """The serial side: hands `feed` to the script once the relay runs, collects what the script writes."""
    def __init__(self, feed=b""): self.timeout = 0; self.feed = feed; self.out = b""; self.lock = threading.Lock(); self.relay = False
    @property
    def in_waiting(self): return len(self.feed) if self.relay else 0
    def read(self, n=1):
        if not self.relay or not self.feed:
            if self.timeout: time.sleep(0.01)
            return b""
        with self.lock: d, self.feed = self.feed[:n], self.feed[n:]
        return d
    def write(self, d):
        with self.lock: self.out += d


def auth_run(cls, cfg, answer, feed=b"sat->srv", down=b"srv->sat", expect_len=None):
    """Runs netlink_server for one config. Returns (bytes the server got before answering, relay ran, bytes after, to the console)."""
    srv = socket.socket(); srv.bind(("127.0.0.1", 0)); srv.listen(1); srv.settimeout(5)
    port = srv.getsockname()[1]
    cfg = dict(cfg); cfg["host"] = "127.0.0.1"; cfg["port"] = str(port)
    o = fresh(cls); o.servers = {"x": cfg}; o.dial_string = "x"
    ser = FakeSer(feed)
    got = {"first": b"", "after": b"", "err": None}

    def server():
        try:
            c, _ = srv.accept(); c.settimeout(1.0)
            want = expect_len
            buf = b""
            try:
                while want is None or len(buf) < want:
                    d = c.recv(4096)
                    if not d: break
                    buf += d
                    if want is None: break
            except OSError: pass
            got["first"] = buf
            try:
                if answer is not None: c.sendall(answer)
            except OSError: pass
            if answer == b"\x01" or (want == 0 and answer is None):
                ser.relay = True
                try:
                    if down: c.sendall(down)
                except OSError: pass                 # the script already gave up (the 256-byte secret)
                end = time.time() + 1.5; more = b""
                try:
                    while time.time() < end and len(more) < len(feed):
                        d = c.recv(4096)
                        if not d: break
                        more += d
                except OSError: pass
                got["after"] = more
                time.sleep(0.15)
            else:
                time.sleep(0.2)
            c.close()
        except Exception as e: got["err"] = repr(e)
        finally: srv.close()

    t = threading.Thread(target=server); t.start()
    raised = None
    try: o.netlink_server(ser=ser)
    except Exception as e: raised = type(e).__name__
    t.join()
    relay = any("relay active" in l or "Tunnel Established" in l for l in o.logger.lines) and raised is None
    if cfg.get("handler") != "transparent" and not cfg.get("shared_secret"): relay = raised is None
    return got["first"], relay, got["after"], ser.out, raised, got["err"]


# ---------------------------------------------------------------- 6. ppp_fix_delimiters (the static method)
PPP_CASES = [[b""], [b"\x7e"], [b"\x7e\x7e"], [b"\x7e\x7e\x7e\x7e"], [b"abc"], [b"\x7eabc\x7e"], [b"\x7eabc\x7edef\x7e"], [b"\x7eabc\x7e\x7edef\x7e"],
             [b"\x7eabc\x7e", b"def\x7e"], [b"\x7eabc", b"\x7e", b"def"], [b"abc\x7e", b"\x7edef"], [b"\x7e", b"\x7e", b"\x7e"], [b"a\x7e", b"", b"b"],
             [b"\x7e\x7e\x7ea\x7e\x7e\x7e\x7e\x7eb"], [b"\x7e", b"x"], [b"x\x7e", b"\x7e\x7e", b"y"], [bytes(range(0x78, 0x80)) * 3, b"\x7d\x5e\x7e"]]


REQ = FakeRequests()
NS_FILE = [""]


def main():
    npy, ini, out = sys.argv[1:4]
    tmp = tempfile.mkdtemp(prefix="ae-oracle-")
    try:
        cls, src = load(npy, REQ, os.path.join(tmp, "netlink.py"))
        lines = src.split("\n")
        assert sum(FILTER_LINE in l and not l.lstrip().startswith('#') for l in lines) == 1, "netlink.py's dial filter changed: look at dial_split()"
        assert "prefix, dial = raw_dial.split(',', 1)" in src and "dial = dial.replace(',', '')" in src, "netlink.py's comma rule changed"
        real = open(ini, "rb").read()
        H = ["/* Generated by saturnet/tools/gen_oracle.py: expectations taken from running eaudunord's netlink.py",
             "   (md5 %s) and Python %d.%d's configparser on the test machine. Not committed. */" % (hashlib.md5(open(npy, "rb").read()).hexdigest(), sys.version_info[0], sys.version_info[1]),
             "#include <stddef.h>", ""]

        # 1
        rows = []
        cases = [(n, t.encode("utf-8")) for n, t in INI_CASES] + [("the real netlink_config.ini", real), ("the real file with CRLF", real.replace(b"\n", b"\r\n"))]
        for name, text in cases:
            exp = ini_expect(cls, text, tmp)
            assert (exp is None) == name.startswith("ERR"), "configparser surprised us on %r: %r" % (name, exp)
            rows.append("  {%s, %s, %d, %d, %s}," % (cbytes(name.encode()), cbytes(text), len(text), exp is not None, cbytes(dump(exp or {}).encode("utf-8"))))
        H += ["static const struct { const char *name, *text; size_t n; int ok; const char* dump; } O_INI[] = {"] + rows + ["};", ""]
        H += ["static const struct { const char *name, *text; } O_INI_C_REJECTS[] = {"] + ["  {%s, %s}," % (cbytes(n.encode()), cbytes(t.encode())) for n, t in INI_C_REJECTS] + ["};", ""]
        real_servers = ini_expect(cls, real, tmp)

        # 2
        rows = []
        for data in VERSION_CASES + [real]:
            v = version_expect(cls, tmp, data)
            if v == -1:                                             # "up to date": upstream version is 0 or 1 (or negative): ask again over nothing
                servers, lines2, _ = versions_seen(cls, tmp, data, None)
                v = 0
                for l in lines2:
                    if l.startswith("config updated (vNone to v"): v = int(l.split("to v", 1)[1].split(")")[0])
            rows.append("  {%s, %d, %sULL}," % (cbytes(data), len(data), max(v, 0) if v < 2 ** 64 else 0))
            rows[-1] += "   /* python: %s */" % v
        H += ["/* 0: no usable version (None, a negative number, or the script raised) */",
              "static const struct { const char* text; size_t n; unsigned long long version; } O_VER[] = {"] + rows + ["};", ""]

        # 3
        rows = []
        for name, up, loc in MERGE_CASES:
            servers, lg, after = versions_seen(cls, tmp, up.encode(), None if loc is None else loc.encode())
            assert servers is not None, (name, lg)
            rows.append("  {%s, %s, %s, %s}," % (cbytes(name.encode()), cbytes(up.encode()), cbytes((loc or "").encode()), cbytes(dump(servers).encode())))
        H += ["static const struct { const char *name, *up, *local, *dump; } O_MERGE[] = {"] + rows + ["};", ""]

        # 4
        servers = dict(real_servers); servers["0352002700"] = {"host": "shumania.ddns.net", "port": "21330", "handler": "transparent", "name": "SegaRally2", "dcnow": "true"}
        assert '"0352002700"' in src and '"21330"' in src, "netlink.py's fixed Sega Rally 2 entry changed"
        rows = []
        for text in DIAL_TEXTS:
            dial, client, code = dial_expect(cls, servers, text)
            rows.append("  {%s, %s, %s, %s}," % (cbytes(text.encode()), cbytes(dial.encode()), cbytes(client.encode()), cbytes(code.encode())))
        H += ["/* text after ATDT; the number netlink.py looks up; its mode; the server code when the mode is netlink_server */",
              "static const struct { const char *text, *dial, *client, *code; } O_DIAL[] = {"] + rows + ["};", ""]

        # 5
        rows = []
        auth = []
        for code in sorted(real_servers):
            c = real_servers[code]
            if c.get("handler", "server") != "transparent" and c.get("shared_secret"): auth.append(("real " + code, c, b"\x01"))
        some = real_servers["199401"]
        auth += [("answer 00", some, b"\x00"), ("answer 02", some, b"\x02"), ("no answer, closed", some, b""), ("no answer in time", dict(some, auth_timeout="0.3"), None),
                 ("magic other than AUTH", dict(some, auth_magic="HELLO2"), b"\x01"), ("no magic key", {k: v for k, v in some.items() if k != "auth_magic"}, b"\x01"),
                 ("secret of 255 bytes", dict(some, shared_secret="k" * 255), b"\x01"), ("secret of 256 bytes", dict(some, shared_secret="k" * 256), b"\x01"),
                 ("secret above ascii", dict(some, shared_secret="cl\u00e9"), b"\x01"), ("empty magic", dict(some, auth_magic=""), b"\x01"),
                 ("answer 01 and more bytes at once", some, b"\x01"), ]
        for name, c, answer in auth:
            sec = c.get("shared_secret", "").encode(); magic = c.get("auth_magic", "AUTH").encode()
            want = len(magic) + 1 + len(sec) if len(sec) < 256 else 0
            first, relay, after, to_sat, raised, err = auth_run(cls, c, answer, expect_len=want)
            assert err is None, (name, err)
            rows.append("  {%s, %s, %d, %s, %d, %s, %d, %s, %d, %d, %d}," % (
                cbytes(name.encode()), cbytes(magic), len(magic), cbytes(sec), len(sec), cbytes(first), len(first),
                cbytes(answer or b""), len(answer or b""), relay, raised is not None))
            if relay: assert after == b"sat->srv" and to_sat == b"srv->sat", (name, after, to_sat)
        H += ["/* name; magic; secret; what the server received before it answered; its answer; did the relay start; did the script raise */",
              "static const struct { const char *name, *magic; size_t nmagic; const char* secret; size_t nsecret; const char* sent; size_t nsent; const char* answer; size_t nanswer; int relay, raised; } O_AUTH[] = {"] + rows + ["};", ""]
        # servers that take no sign-in: nothing is sent first, the console's bytes are the first bytes
        rows = []
        for name, c in [("transparent", {"handler": "transparent"}), ("server without a secret", {"handler": "server"}), ("no handler key, no secret", {}),
                        ("transparent with a secret set", {"handler": "transparent", "shared_secret": "ignored"}), ("empty secret", {"shared_secret": ""}),
                        ("handler in capitals is not transparent", {"handler": "Transparent", "shared_secret": "s3"})]:
            first, relay, after, to_sat, raised, err = auth_run(cls, c, b"\x01" if c.get("handler") == "Transparent" else None, expect_len=6 if c.get("handler") == "Transparent" else 0)
            assert err is None and raised is None, (name, err, raised)
            rows.append("  {%s, %s, %s, %s, %d, %d}," % (cbytes(name.encode()), "1" if "handler" in c else "0", cbytes(c.get("handler", "").encode()), cbytes(c.get("shared_secret", "").encode()), len(first), relay))
        H += ["/* name; has a handler key; handler; secret; bytes sent before the console's own; relay ran */",
              "static const struct { const char* name; int has_handler; const char *handler, *secret; size_t nfirst; int relay; } O_KIND[] = {"] + rows + ["};", ""]

        # 6
        rows = []; flat = []
        for chunks in PPP_CASES:
            flag = False; outs = []
            for ch in chunks:
                o, flag = cls.ppp_fix_frame_delimiters(ch, flag)
                outs.append((ch, o, flag))
            first = len(flat)
            for ch, o, fl in outs: flat.append("  {%s, %d, %s, %d, %d}," % (cbytes(ch), len(ch), cbytes(o), len(o), fl))
            rows.append("  {%d, %d}," % (first, len(outs)))
        H += ["static const struct { const char* in; size_t nin; const char* out; size_t nout; int ended; } O_PPP_CHUNK[] = {"] + flat + ["};",
              "static const struct { int first, n; } O_PPP[] = {"] + rows + ["};", ""]
        # truth values of the two yes/no keys (netlink.py:1891)
        rows = ["  {%s, %d}," % (cbytes(v.encode()), v.lower() in ("true", "1", "yes")) for v in ["true", "True", "TRUE", "1", "yes", "YES", "on", "false", "0", "", "no", " true", "y", "2"]]
        H += ["static const struct { const char* text; int on; } O_BOOL[] = {"] + rows + ["};", ""]
        # 7. the hello line, judged by the door itself (aether_wifi_helper.py, the helper's WiFi door, kept in Aether)
        import importlib.util
        spec = importlib.util.spec_from_file_location("aether_wifi_helper", sys.argv[4]); door = importlib.util.module_from_spec(spec); spec.loader.exec_module(door)
        rows = []
        for fw, ident, token in [("saturnet-0.7.1+aether.1", "a1b2c3", None), ("saturnet-0.7.1+aether.1", "a1b2c3", "word"), ("x", "0", ""),
                                 ("v" * 31, "ffffff", "t" * 40), ("saturnet-0.7.1+aether.12", "00ff00", "Tok-en_9")]:
            line = "AWA 1 %s %s%s" % (fw, ident, " " + token if token else "")
            ok, what = door.check_hello(line.encode(), token or None)
            assert ok and len(line) + 1 <= door.HELLO_MAX, (line, what)
            assert not door.check_hello(line.encode(), "another")[0]
            rows.append("  {%s, %s, %s, %s}," % (cbytes(fw.encode()), cbytes(ident.encode()), cbytes((token or "").encode()), cbytes((line + "\n").encode())))
        H += ["#define O_HELLO_MAX %d" % door.HELLO_MAX, "static const struct { const char *fw, *id, *token, *line; } O_HELLO[] = {"] + rows + ["};", ""]
        urls = set(re.findall(r'^\s*"(https://raw\.githubusercontent\.com/[^"]+netlink_config\.ini)"', src, re.M))
        assert len(urls) == 1, "netlink.py's address for the list changed: %r" % urls
        H += ["#define O_LIST_URL %s" % cbytes(urls.pop().encode()), ""]
        H += ["static const char O_REAL_INI[] = %s;" % cbytes(real), "static const size_t O_REAL_INI_N = %d;" % len(real), ""]
        with open(out, "w", newline="\n") as f: f.write("\n".join(H))
        print("oracle: %d reader cases, %d versions, %d merges, %d dials, %d sign-ins, %d kinds, %d ppp" % (
            len(cases), len(VERSION_CASES) + 1, len(MERGE_CASES), len(DIAL_TEXTS), len(auth), 6, len(PPP_CASES)))
        assert REQ.calls > 0
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main()
