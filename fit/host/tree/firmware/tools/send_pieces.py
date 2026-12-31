#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Sends a firmware image to the adapter in pieces that are sent again when the link stalls.
  send_pieces.py http://<adapter> <adapter password> <image.bin> [piece bytes, 65536]
  send_pieces.py --selftest      (a stand-in adapter on this PC that stalls, loses answers and says "not now")
Exit 0: the adapter said the image is installed. The adapter's rule (aw_pieces.h): a piece is taken at the count
of bytes it has, or below it; its answer always says that count. This sender only follows the count."""
import base64, json, sys, time, urllib.error, urllib.request

PAUSE = 2.0     # after an answer that says "go on from here, later"
ASK = 3.0       # after no answer at all
TRIES = 40      # answers in a row that took nothing


def call(url, pw, data=None, timeout=90):
    req = urllib.request.Request(url, data=data, method="POST" if data is not None else "GET")
    req.add_header("X-Aether", "1")
    req.add_header("Authorization", "Basic " + base64.b64encode(("x:" + pw).encode()).decode())
    if data is not None:
        req.add_header("Content-Type", "application/octet-stream")
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.loads(r.read().decode("utf-8", "replace"))


def send(base, pw, image, piece=65536, say=print, pause=PAUSE, ask=ASK):
    total, at, tries, sent = len(image), 0, 0, 0
    while True:
        try:
            j = call("%s/api/update?off=%d&total=%d" % (base, at, total), pw, image[at:at + piece])
            sent += 1
        except urllib.error.HTTPError as e:
            if e.code == 401:
                say("wrong adapter password")
                return 2
            j = None
        except (OSError, ValueError):
            j = None
        if j is None:                               # no answer: ask where the adapter is
            tries += 1
            if tries > TRIES:
                say("the upload stopped: no answer %d times" % TRIES)
                return 1
            time.sleep(ask)
            try:
                j = call(base + "/api/update", pw, timeout=15)
                at = j["have"] if j.get("total") == total else 0
                say("no answer; the adapter has %d of %d" % (at, total))
            except (OSError, ValueError):
                pass
            continue
        if j.get("done"):
            say("%s (%d requests)" % (j.get("msg", "installed"), sent))
            return 0
        if not (j.get("ok") or j.get("again")):
            say(j.get("msg", "refused"))
            return 1
        if j.get("ok"):
            tries = 0
        else:
            tries += 1
            if tries > TRIES:
                say(j.get("msg", "refused"))
                return 1
            say("%s" % j.get("msg", "again"))
            time.sleep(pause)
        at = j["have"] if j.get("total") == total else 0
        say("%d of %d" % (at, total))


def selftest():
    import http.server, random, threading

    image = bytes(random.Random(5).randrange(256) for _ in range(300000))
    st = {"have": 0, "total": 0, "data": bytearray(), "n": 0, "cut": 0, "lost": 0, "hold": 0, "at": 0, "done": 0}

    class H(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.0"

        def log_message(self, *a):
            pass

        def answer(self, **j):
            j.update(have=st["have"] if not st["done"] else 0, total=st["total"] if not st["done"] else 0)
            b = json.dumps(j).encode()
            self.send_response(200); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)

        def do_GET(self):
            self.answer(ok=True, done=False, again=False, msg="status")

        def do_POST(self):
            q = dict(p.split("=") for p in self.path.split("?")[1].split("&"))
            off, total, n = int(q["off"]), int(q["total"]), int(self.headers["Content-Length"])
            st["n"] += 1
            k = st["n"]
            body = self.rfile.read(n)
            if k % 7 == 3:                          # "not now" (a call is up)
                st["hold"] += 1
                return self.answer(ok=False, done=False, again=True, msg="not during a call")
            if st["total"] != total:
                if off:
                    st["at"] += 1
                    return self.answer(ok=False, done=False, again=True, msg="not from there")
                st.update(total=total, have=0, data=bytearray())
            if off > st["have"]:
                st["at"] += 1
                return self.answer(ok=False, done=False, again=True, msg="not from there")
            if k % 5 == 2:                          # the link stalls inside the piece: part of it is kept, no answer
                body = body[:len(body) // 3]
                st["cut"] += 1
            fresh = body[st["have"] - off:]
            st["data"] += fresh
            st["have"] += len(fresh)
            if k % 5 == 2:
                self.connection.close()
                return
            if k % 4 == 1 and st["have"] < total:   # the piece is taken but its answer is lost
                st["lost"] += 1
                self.connection.close()
                return
            if st["have"] == total:
                st["done"] = 1
                return self.answer(ok=True, done=True, again=False, msg="Version test is installed. Restarting.")
            self.answer(ok=True, done=False, again=False, msg="Piece kept.")

    srv = http.server.HTTPServer(("127.0.0.1", 0), H)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    rc = send("http://127.0.0.1:%d" % srv.server_port, "pw", image, 16384, say=lambda s: None, pause=0.01, ask=0.01)
    srv.shutdown()
    ok = rc == 0 and bytes(st["data"]) == image and st["cut"] > 0 and st["lost"] > 0 and st["hold"] > 0
    print("selftest: exit %d, %d requests, %d pieces cut, %d answers lost, %d held, %d refused by place; the image arrived %s"
          % (rc, st["n"], st["cut"], st["lost"], st["hold"], st["at"], "whole and equal" if bytes(st["data"]) == image else "DIFFERENT"))
    print("SEND PIECES SELFTEST: %s" % ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    if len(sys.argv) == 2 and sys.argv[1] == "--selftest":
        sys.exit(selftest())
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    sys.exit(send(sys.argv[1].rstrip("/"), sys.argv[2], open(sys.argv[3], "rb").read(), int(sys.argv[4]) if len(sys.argv) > 4 else 65536))
