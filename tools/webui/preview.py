#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The settings page on this computer, in any state, with no board.

Serves the page as mkheader.py builds it (rebuilt on every load, so an edit
shows on reload) and answers its API from states.json: a base that is board
1's own answers, and one patch per state (no printer, setup mode, a failing
relay, an update error...). Nothing is sent to a board.

    python3 tools/webui/preview.py            # then open http://localhost:8079/_states
    python3 tools/webui/preview.py --port 9000

/?state=NAME opens the page in that state, and /printers/1?state=NAME that
printer's detail, without the query so that the page's own reloads keep it. In states.json a response can be {"_status": 404, "_body":
"..."} for a refusal, {"_drop": true} for no answer at all, "_headers": [[name, value]] to add
headers, {"_delay": s} to
answer late, and "_first": n to apply only to the first n asks. A state's
"_down_after": s stops answering s seconds after the page loads, as a board
unplugged mid-poll. A POST's "_then" is the state the board comes back in
after "_down" seconds of restarting.

/api/panel plays the panel's own frames (tools/lights' scenes, the firmware's
renderer built for this computer) for the status's "ps": ready, printing,
offline... ("asleep" plays the sleep); with "lc" true, the LC's one light as
the frame's first LED. Without a C compiler it answers 404 and the sidebar's
dots show unlit.
"""
import argparse, copy, hashlib, hmac, http.server, json, os, pathlib, re, struct, subprocess, sys, time, urllib.parse

HERE = pathlib.Path(__file__).parent
sys.path.insert(0, str(HERE))
import mkheader  # noqa: E402

STATES = HERE / "states.json"
PAGES = re.compile(r"/|/printers(/\d+)?|/sharing|/airprint|/appletalk|/wifi|/about(/log)?|/setup")  # as webui_paths.h
LIGHTS = HERE / "../lights"
clock = {"loaded": 0.0, "down_until": 0.0, "override": None, "seen": {}}
SCENE = {"booting": "boot-wave", "setup": "setup", "joining": "joining", "ready": "ready", "offline": "offline",
         "printing": "printing", "attention": "attention", "failed": "failed"}
STEP = 0.04                                 # scenes.c's STEP_MS

# W-1156: a state with "_signin": {"label": true|false} answers every /api/
# ask but the sign-in's own with 401 until the page signs in, with this
# password, checked as the board checks it (so the page's script is held to
# Python's hashlib). Signing in sets aw=preview; /?state= starts signed out.
PREVIEW_PASSWORD = "k7m2x9qp"
SALT = bytes(range(16))
ITER = 10000
AUTH = {"nonces": set(), "key": None, "password": PREVIEW_PASSWORD}
DEFAULT = {"state": "normal"}                # --state: for asks with no state cookie (signin.py's test)


def load_scenes(which="frames"):
    """{scene: [frame, ...]}, each frame 111 drives at 8.8 (3 for "one", the
    LC's light), looped as the wiki's GIFs are: the last frames fade into the
    first."""
    try:
        subprocess.run(["make", "-s", "-C", str(LIGHTS), "build/%s.txt" % which], check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        lines = (LIGHTS / ("build/%s.txt" % which)).read_text().splitlines()
    except (OSError, subprocess.CalledProcessError):
        print("no C compiler for tools/lights: the panel shows unlit")
        return {}
    scenes, cur = {}, None
    for ln in lines:
        if ln.startswith("M "):
            continue
        if ln.startswith("P "):
            name, loop = ln[2:].split()
            cur = scenes[name] = {"xfade": 0 if loop == "cut" else int(loop), "frames": []}
        else:
            cur["frames"].append([int(v) for v in ln.split()])
    out = {}
    for name, sc in scenes.items():
        f, n = sc["frames"], int(sc["xfade"] / 1000 / STEP)
        if n:
            keep = len(f) - n
            f = f[:keep]
            for i in range(n):
                k = (i + 0.5) / n
                f[i] = [round(a * (1 - k) + b * k) for a, b in zip(sc["frames"][keep + i], f[i])]
        out[name] = f
    return out


SCENES = {}
ONE = {}


def merge(base, patch):
    out = copy.deepcopy(base)
    for k, v in patch.items():
        out[k] = merge(out[k], v) if isinstance(v, dict) and isinstance(out.get(k), dict) \
            and not any(x.startswith("_") for x in v) else copy.deepcopy(v)
    return out


def state(name):
    doc = json.loads(STATES.read_text())
    s = doc["states"].get(name) or {}
    return merge(doc["base"], s.get("patch", {})), s


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, fmt, *a):
        pass

    def current(self):
        if clock["override"]:
            return clock["override"]
        c = self.headers.get("Cookie") or ""
        for part in c.split(";"):
            k, _, v = part.strip().partition("=")
            if k == "state":
                return urllib.parse.unquote(v)
        return DEFAULT["state"]

    def send(self, code, body, ctype="application/json", cookie=None, headers=()):
        data = body if isinstance(body, bytes) else body.encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        for k, v in headers:
            self.send_header(k, v)
        if cookie is not None:
            self.send_header("Set-Cookie", "state=%s; Path=/" % urllib.parse.quote(cookie))
        self.end_headers()
        self.wfile.write(data)

    def signed_in(self):
        c = self.headers.get("Cookie") or ""
        return any(part.strip() == "aw=preview" for part in c.split(";"))

    def auth(self, method, path, body):
        """The board's sign-in (webui_auth.c), with PREVIEW_PASSWORD."""
        if AUTH["key"] is None or AUTH["key"][0] != AUTH["password"]:
            AUTH["key"] = (AUTH["password"],
                           hashlib.pbkdf2_hmac("sha256", AUTH["password"].encode(), SALT, ITER, 32))
        key = AUTH["key"][1]
        text = "text/plain; charset=utf-8"
        signin = [("Set-Cookie", "aw=preview; Max-Age=15552000; Path=/; HttpOnly; SameSite=Strict")]
        if method == "GET" and path == "/api/auth/nonce":
            n = os.urandom(16).hex()
            AUTH["nonces"].add(n)
            return self.send(200, json.dumps({"nonce": n, "salt": SALT.hex(), "iter": ITER}))
        try:
            b = json.loads(body or "{}")
        except ValueError:
            b = {}
        if path == "/api/auth/signout":
            return self.send(200, '{"ok":true}', headers=[("Set-Cookie", "aw=; Max-Age=0; Path=/")])
        if path == "/api/auth/password" and "new" in b:
            AUTH["password"] = b["new"]
            print("preview: password set to %r" % b["new"])
            return self.send(200, '{"ok":true}', headers=signin)
        what = {"/api/auth/signin": b"signin", "/api/auth/password": b"change"}.get(path)
        if not what:
            return self.send(404, "no such page", "text/plain")
        n = b.get("nonce", "")
        if n not in AUTH["nonces"]:
            return self.send(400, "Try again.", text)
        AUTH["nonces"].discard(n)
        want = hmac.new(key, what + bytes.fromhex(n), "sha256").hexdigest()
        if not hmac.compare_digest(want, b.get("proof", "")):
            return self.send(403, "Wrong password.", text)
        if what == b"signin":
            return self.send(200, '{"ok":true}', headers=signin)
        stream = b"".join(hmac.new(key, b"change" + bytes.fromhex(n) + bytes([i]), "sha256").digest()
                          for i in (1, 2))
        new = bytes(x ^ y for x, y in zip(bytes.fromhex(b.get("enc", "")), stream)).decode("latin-1")
        AUTH["password"] = new
        print("preview: password changed to %r" % new)
        return self.send(200, '{"ok":true}')

    def drop(self):
        self.close_connection = True       # no status line: the browser sees no answer

    def answer(self, method):
        url = urllib.parse.urlparse(self.path)
        if method == "GET" and url.path == "/_states":
            doc = json.loads(STATES.read_text())
            rows = "".join('<li><a href="/?state=%s">%s</a> %s</li>' % (n, n, s.get("about", ""))
                           for n, s in doc["states"].items())
            return self.send(200, "<!doctype html><meta charset=utf-8><title>States</title>"
                             "<ul style='font:14px/1.6 system-ui'>%s</ul>" % rows, "text/html; charset=utf-8")
        if method == "GET" and PAGES.fullmatch(url.path):
            q = urllib.parse.parse_qs(url.query)
            name = q.get("state", [None])[0]
            if name is not None:            # a fresh start in that state, at the same page
                clock["override"] = None    # so the page's own reloads keep it
                clock["down_until"] = 0.0
                self.send_response(302)
                self.send_header("Location", url.path)
                self.send_header("Set-Cookie", "state=%s; Path=/" % urllib.parse.quote(name))
                self.send_header("Set-Cookie", "aw=; Max-Age=0; Path=/")
                AUTH["password"] = PREVIEW_PASSWORD
                self.send_header("Content-Length", "0")
                return self.end_headers()
            clock["loaded"] = time.time()
            clock["seen"] = {}
            return self.send(200, mkheader.build_page(), "text/html; charset=utf-8")
        if not url.path.startswith(("/api/", "/update")):
            return self.send(404, "no such page", "text/plain")

        now = time.time()
        if now < clock["down_until"]:
            return self.drop()
        name = self.current()
        resp, meta = state(name)
        if meta.get("_down_after") is not None and now - clock["loaded"] > meta["_down_after"]:
            return self.drop()

        signin = meta.get("_signin")
        if signin and not url.path.startswith("/api/auth/") and not self.signed_in():
            return self.send(401, json.dumps({"signin": True, "label": signin.get("label", True)}))
        if method == "GET" and url.path == "/api/panel":
            st = resp.get("GET /api/status")
            st = st if isinstance(st, dict) else {}
            scene = "asleep" if st.get("asleep") else SCENE.get(st.get("ps"), "ready")
            frames = (ONE if st.get("lc") else SCENES).get(scene)
            if not frames:
                return self.send(404, "no panel", "text/plain")
            f = frames[int((now - clock["loaded"]) / STEP) % len(frames)]
            f = f + [0] * (111 - len(f))
            return self.send(200, struct.pack("<%dH" % len(f), *f), "application/octet-stream")
        body = ""
        if method == "POST":
            n = int(self.headers.get("Content-Length") or 0)
            body = self.rfile.read(n).decode("utf-8", "replace")
            print("POST %s %s" % (url.path, body))
        key = "%s %s" % (method, url.path)
        if url.path.startswith("/api/auth/") and key not in resp:
            return self.auth(method, url.path, body if method == "POST" else "")
        r = resp.get(key)
        seen = clock["seen"][key] = clock["seen"].get(key, 0) + 1
        if isinstance(r, dict) and r.get("_first") and seen > r["_first"]:
            r = json.loads(STATES.read_text())["base"].get(key)
            if r is None and url.path.startswith("/api/auth/"):
                return self.auth(method, url.path, body if method == "POST" else "")
        if r is None and method == "POST":
            r = {"ok": True}
        if r is None:
            return self.send(404, "no such page", "text/plain")
        if isinstance(r, dict) and any(k.startswith("_") for k in r):
            if r.get("_delay"):
                time.sleep(r["_delay"])
            if r.get("_drop"):
                return self.drop()
            if "_then" in r:
                clock["down_until"] = time.time() + r.get("_down", 10)
                clock["override"] = r["_then"]     # back from the restart in this state
            body = r.get("_body", {"ok": True})
            code = r.get("_status", 200)
            hdrs = [tuple(h) for h in r.get("_headers", [])]
            if isinstance(body, str):
                return self.send(code, body, "application/json" if r.get("_json") else "text/plain",
                                 headers=hdrs)
            return self.send(code, json.dumps(body, ensure_ascii=False), headers=hdrs)
        return self.send(200, json.dumps(r, ensure_ascii=False))

    def do_GET(self):
        self.answer("GET")

    def do_POST(self):
        self.answer("POST")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--port", type=int, default=8079)
    ap.add_argument("--host", default="127.0.0.1",
                    help="0.0.0.0 to try the page on a phone on this network")
    ap.add_argument("--state", default="normal", help="the state for asks that carry no state cookie")
    a = ap.parse_args()
    DEFAULT["state"] = a.state
    SCENES.update(load_scenes())
    ONE.update(load_scenes("one"))
    srv = http.server.ThreadingHTTPServer((a.host, a.port), Handler)
    print("http://%s:%d/_states" % ("localhost" if a.host == "127.0.0.1" else a.host, a.port))
    srv.serve_forever()


if __name__ == "__main__":
    main()
