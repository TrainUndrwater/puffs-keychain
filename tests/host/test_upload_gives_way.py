"""27 Dec 9:15: a face upload (PUT /api/sprites/<pal>/<file>) held the home face still for about a minute while the
owner used Puffs. Now an upload gives way: refused with 409 "in use: touched N s ago" within 3 min of a touch (or a
button, the dock, a call), stopped between receive blocks when a touch comes mid-file (the .part goes, the socket
closes), and the face is held only while a 64 KB stash is written to the card. tools/puffs_upload_pals.py waits
(asking every 30 s, up to 60 min, one line said) and resumes at that file; --retire waits the same way.
Compiled logic, source checks, and the uploader against a local mock server (a fake token in a temp HOME)."""
import ctypes
import http.server
import importlib
import json
import os
import subprocess
import sys
import tempfile
import threading
import unittest
import urllib.error
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
TOOLS = ROOT / "tools"
MIN = 60000


def fn(src, name):
    a = src.index(name)
    return src[a:src.index("\n}\n", a)]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ug.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "upload_guard_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.upload_in_use.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_int64, ctypes.c_int64, ctypes.c_char_p]
        cls.L.upload_in_use.restype = ctypes.c_char_p

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def why(self, now, last, what=b"touch"):
        b = ctypes.create_string_buffer(48)
        r = self.L.upload_in_use(b, 48, now, last, what)
        return r.decode() if r else None

    def test_three_minutes(self):
        self.assertEqual(self.why(10 * MIN, 10 * MIN - 40000), "in use: touched 40 s ago")
        self.assertEqual(self.why(10 * MIN, 10 * MIN - 3 * MIN + 1), "in use: touched 179 s ago")
        self.assertIsNone(self.why(10 * MIN, 10 * MIN - 3 * MIN))      # 3 min on: free
        self.assertIsNone(self.why(10 * MIN, 0))                       # never touched since boot
        self.assertEqual(self.why(10 * MIN, 10 * MIN - 5000, b"button"), "in use: button 5 s ago")


class Firmware(unittest.TestCase):
    sync = (FW / "sync.c").read_text()

    def test_owner_guard_gives_the_last_moment(self):
        g = (FW / "owner_guard.c").read_text()
        self.assertIn("int64_t owner_last_ms(const char **what)", g)
        self.assertIn("int64_t owner_last_ms(const char **what);", (FW / "owner_guard.h").read_text())
        self.assertIn('"upload_guard_logic.c"', (FW / "CMakeLists.txt").read_text())
        self.assertIn("return upload_in_use(buf, n, esp_timer_get_time() / 1000, last, what);", self.sync)

    def test_refused_before_anything_is_written(self):
        put = fn(self.sync, "static esp_err_t h_sprite_put(httpd_req_t *req)")
        self.assertLess(put.index("if (upload_busy(why, sizeof(why))) {"), put.index("int fd = open(part"))
        r = fn(self.sync, "static esp_err_t upload_refuse(")
        self.assertIn('httpd_resp_set_status(req, "409 Conflict");', r)
        self.assertIn("return ESP_FAIL;", r)   # the socket closes: 16 MB of body isn't drained

    def test_a_touch_mid_file_stops_between_blocks(self):
        put = fn(self.sync, "static esp_err_t h_sprite_put(httpd_req_t *req)")
        loop = put[put.index("while (ok && left > 0) {"):]
        self.assertLess(loop.index("if (upload_busy(why, sizeof(why))) { ok = false; busy = true; break; }"),
                        loop.index("body_recv("))
        tail = put[put.index("if (!ok) {"):]
        self.assertLess(tail.index("unlink(part);"), tail.index("if (busy) {"))
        self.assertIn("return upload_refuse(req, why);", tail)

    def test_the_face_is_held_only_for_card_writes(self):
        put = fn(self.sync, "static esp_err_t h_sprite_put(httpd_req_t *req)")
        self.assertNotIn("sprites_hold(", put)                 # not across the network receive any more
        w = fn(self.sync, "static bool stash_write(")
        self.assertLess(w.index("sprites_hold(HOLD_SYNC, true);"), w.index("write(fd, dma, k)"))
        self.assertLess(w.index("write(fd, dma, k)"), w.index("sprites_hold(HOLD_SYNC, false);"))
        self.assertIn("heap_caps_malloc(UP_STASH, MALLOC_CAP_SPIRAM)", put)   # the stash in PSRAM, not internal RAM
        self.assertIn("size_t cap = 4096;", put)                              # the internal DMA piece unchanged

    def test_retire_refused_while_in_use(self):
        r = fn(self.sync, "static esp_err_t h_sprite_retire(httpd_req_t *req)")
        self.assertLess(r.index("if (upload_busy(why, sizeof(why))) {"), r.index("rename(from, to)"))


def load_wait():
    sys.path.insert(0, str(TOOLS))
    import upload_wait
    return importlib.reload(upload_wait)


def http_error(code, body):
    import io
    return urllib.error.HTTPError("http://x", code, "x", {}, io.BytesIO(body.encode()))


class Waits(unittest.TestCase):
    def run_send(self, results):
        w = load_wait()
        slept, said, it = [], [], iter(results)

        def do():
            r = next(it)
            if isinstance(r, Exception):
                raise r
            return r
        return w, w.send(do, "idle.bin", sleep=slept.append, say=said.append), slept, said

    def test_in_use_waits_then_goes_on(self):
        w, r, slept, said = self.run_send([http_error(409, "in use: touched 5 s ago"), http_error(409, "in use: touched 35 s ago"), b"ok"])
        self.assertEqual(r, b"ok")
        self.assertEqual(slept, [w.WAIT_EVERY_S] * 2)
        self.assertEqual(len(said), 2)                  # one line waiting, one going on
        self.assertIn("in use: touched 5 s ago", said[0])

    def test_a_dropped_connection_waits_too(self):
        _, r, slept, _ = self.run_send([ConnectionResetError(), BrokenPipeError(), b"ok"])
        self.assertEqual((r, len(slept)), (b"ok", 2))

    def test_other_errors_are_not_waited_on(self):
        w = load_wait()
        with self.assertRaises(urllib.error.HTTPError) as c:
            w.send(lambda: (_ for _ in ()).throw(http_error(409, "it's the face showing: pick another first")), "x",
                   sleep=lambda s: self.fail("waited"), say=lambda s: None)
        self.assertEqual(c.exception.body, "it's the face showing: pick another first")   # kept for the message

    def test_gives_up_after_an_hour(self):
        w = load_wait()
        slept = []
        with self.assertRaises(w.StillInUse):
            w.send(lambda: (_ for _ in ()).throw(http_error(409, "in use: touched 1 s ago")), "x", sleep=slept.append,
                   say=lambda s: None)
        self.assertEqual(sum(slept), w.WAIT_MOST_S)


class Uploader(unittest.TestCase):
    """The real script against a local mock: the second file is refused once; the first isn't sent again."""

    def test_resumes_at_the_refused_file(self):
        seen, refused = [], set()

        class H(http.server.BaseHTTPRequestHandler):
            def log_message(self, *a):
                pass

            def handle_one(self, method):
                n = int(self.headers.get("Content-Length") or 0)
                self.rfile.read(n)
                seen.append((method, self.path))
                if self.path.endswith("/b.bin") and "b" not in refused:
                    refused.add("b")
                    code, body = 409, b"in use: touched 3 s ago"
                else:
                    code, body = 200, b"ok"
                self.send_response(code)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def do_PUT(self):
                self.handle_one("PUT")

            def do_POST(self):
                self.handle_one("POST")

        srv = http.server.HTTPServer(("127.0.0.1", 0), H)
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        try:
            with tempfile.TemporaryDirectory() as t:
                home = Path(t) / "home"
                (home / ".config" / "puffs").mkdir(parents=True)
                (home / ".config" / "puffs" / "config.json").write_text(json.dumps({"token": "test-not-a-secret"}))   # a made-up value: puffs-allow-secret
                pal = Path(t) / "src" / "puffs" / "sprites" / "zz"
                pal.mkdir(parents=True)
                (pal / "a.bin").write_bytes(b"A" * 100)
                (pal / "b.bin").write_bytes(b"B" * 100)
                env = dict(os.environ, HOME=str(home), PUFFS_UPLOAD_WAIT_S="0")
                r = subprocess.run([sys.executable, str(TOOLS / "puffs_upload_pals.py"), "--host",
                                    f"127.0.0.1:{srv.server_address[1]}", "--src", str(Path(t) / "src"), "zz"],
                                   env=env, capture_output=True, text=True, timeout=60)
        finally:
            srv.shutdown()
            srv.server_close()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(seen, [("PUT", "/api/sprites/zz/a.bin"), ("PUT", "/api/sprites/zz/b.bin"),
                                ("PUT", "/api/sprites/zz/b.bin"), ("POST", "/api/sprites/zz/commit")])
        self.assertIn("Puffs is in use (in use: touched 3 s ago); waiting", r.stdout)


if __name__ == "__main__":
    unittest.main()
