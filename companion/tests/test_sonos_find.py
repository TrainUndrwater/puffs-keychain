"""Any music by name, the Mac's part: the keychain does it; the Mac hands over the sign-in once, and in a
call through the Mac passes the request on. Everything of Sonos' is made up here."""
import contextlib
import io
import json
import sys
import tempfile
import threading
import time
import types
import unittest
import urllib.parse
import urllib.request
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import puffs_live_link  # noqa: E402
import puffs_live_memory as mem  # noqa: E402
import puffs_secrets  # noqa: E402
import puffs_sonos_signin as signin  # noqa: E402
from test_live_link import TOKEN  # noqa: E402

QUIET = lambda *a: None  # noqa: E731
ITEM = {"id": "a1", "client_id": "c", "refresh_token": "dummy"}


class InACall(unittest.TestCase):
    def setUp(self):
        self.ran, self.told = [], []
        self.tools = types.SimpleNamespace(run=lambda n, a: (self.ran.append((n, a)), ("Old way.", False))[1], music_card=None,
                                           ACTION_TOOLS=(), definitions=lambda: [{"name": "music", "description": "old"}])

    def calls(self, on, reply=None):
        f = mem.Finder()
        f.on = on

        def tell(**k):
            self.told.append(k)
            if reply is not None:
                f.answer(json.dumps({"id": k["find"]["id"], "text": reply}).encode())
        return f, mem.CallTools(self.tools, mem.About({}, ""), {}, tell, finder=f)

    ASK = {"action": "play_recent", "query": " relaxing Christmas music ", "room": "Office"}

    def test_off_is_as_before(self):
        for finder in (None, mem.Finder()):
            t = mem.CallTools(self.tools, mem.About({}, ""), {}, lambda **k: self.told.append(k), finder=finder)
            self.assertEqual(t.run("music", self.ASK), ("Old way.", False))
            self.assertEqual(next(d for d in t.definitions() if d["name"] == "music")["description"], "old")
        self.assertEqual((self.told, len(self.ran)), ([], 2))

    def test_on_the_keychain_is_asked_and_its_words_come_back(self):
        _, t = self.calls(True, "Playing now in Office.")
        self.assertEqual(t.run("music", self.ASK), ("Playing now in Office.", False))
        asked = self.told[0]["find"]
        self.assertEqual({k: asked[k] for k in ("query", "room")}, {"query": "relaxing Christmas music", "room": "Office"})
        self.assertEqual((set(asked), self.ran), ({"id", "query", "room"}, []))   # nothing else of the talk goes along
        self.assertIn("by name", next(d for d in t.definitions() if d["name"] == "music")["description"])

    def test_the_rest_of_music_stays_on_the_mac(self):
        _, t = self.calls(True, "never")
        for a in ({"action": "pause"}, {"action": "resume"}, {"action": "play_recent"}, {"action": "play_recent", "query": " "}):
            t.run("music", a)
        self.assertEqual((len(self.ran), self.told), (4, []))

    def test_no_answer_is_never_said_to_play(self):
        with mock.patch.object(mem.Finder, "WAIT_S", 0.05):
            f, t = self.calls(True)
            out, bad = t.run("music", self.ASK)
        self.assertIn("don't say that it plays", out)
        self.assertEqual(f.waiting, {})
        self.assertEqual(f.answer(b'{"id": "zz", "text": "late"}')[0], 404)
        self.assertEqual(f.answer(b"nonsense")[0], 400)

    def test_long_words_are_cut_between_letters(self):
        self.assertEqual(mem.Finder.cut("é" * 60, 79), "é" * 39)


class OverTheLink(unittest.TestCase):
    """The real routes, sealed as the keychain does it."""

    def setUp(self):
        import test_live_link
        self.t = test_live_link.LinkTest("test_a_call_from_start_to_end")
        self.t.setUp()
        self.addCleanup(self.t.doCleanups)
        srv = self.t.srv                     # as from the keychain: the Mac itself is refused
        srv.finish_request = lambda req, addr: srv.RequestHandlerClass(req, ("10.9.9.9", addr[1]), srv)

    def ask(self, method, path, body=b""):
        import http.client
        import puffs_away
        cl = puffs_away.Client(puffs_away.home_key(TOKEN), method, path, bool(body))
        c = http.client.HTTPConnection("127.0.0.1", self.t.srv.server_port, timeout=8)
        self.addCleanup(c.close)
        c.request(method, path, body=cl.sealer.all(body) if body else None, headers={"X-Puffs-Auth": cl.header})
        r = c.getresponse()
        got = r.read()
        if not got:
            return r.status, b""
        op = puffs_away.Opener(puffs_away.key_s2c(cl.key, cl.ts, cl.nonce, got[:puffs_away.NS]), r.status.to_bytes(2, "big"))
        return r.status, op.feed(got[puffs_away.NS:])

    def test_the_answer_reaches_the_call(self):
        f, out = self.t.link.finder, []
        sent = threading.Event()
        ids = []
        th = threading.Thread(target=lambda: out.append(f.ask("jazz", "", lambda find: (ids.append(find["id"]), sent.set()))))
        th.start()
        sent.wait(5)
        code, _ = self.ask("POST", "/live/found", json.dumps({"id": ids[0], "text": "Playing."}).encode())
        th.join(5)
        self.assertEqual((code, out), (200, ["Playing."]))

    def test_the_sign_in_only_over_the_sealed_link(self):
        with mock.patch.object(signin, "kit", return_value=(200, b'{"id": "a1"}')) as kit:
            self.assertEqual(self.ask("GET", "/sonos/kit?have=b2"), (200, b'{"id": "a1"}'))
            kit.assert_called_once_with("b2")
            with self.assertRaises(urllib.error.HTTPError) as e:
                urllib.request.urlopen(f"http://127.0.0.1:{self.t.srv.server_port}/sonos/kit", timeout=5)
            self.assertIn(e.exception.code, (401, 403))

    def test_a_call_says_whether_puffs_finds_music(self):
        for more, want in (("&find=1", True), ("", False)):
            self.t.call(voice="gleam" + more)
            self.assertEqual(self.t.link.finder.on, want)


class HandOver(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.taken = Path(t.name) / "x" / "taken"
        p = mock.patch.object(signin, "TAKEN", self.taken)
        p.start()
        self.addCleanup(p.stop)

    def kit(self, text, have=""):
        with mock.patch.object(puffs_secrets, "get", return_value=text):
            return signin.kit(have)

    def test_given_until_puffs_has_it(self):
        self.assertEqual(self.kit(None), (204, b""))
        code, body = self.kit(json.dumps({**ITEM, "other": "x"}))
        self.assertEqual((code, json.loads(body)), (200, ITEM))
        self.assertEqual(self.kit(json.dumps(ITEM), "older")[0], 200)
        self.assertFalse(self.taken.exists())
        self.assertEqual(self.kit(json.dumps(ITEM), "a1"), (204, b""))
        self.assertEqual(self.taken.read_text(), "a1")
        with mock.patch.object(puffs_secrets, "get", side_effect=OSError):
            self.assertEqual(signin.kit("a1")[0], 503)

    def test_deleted_here_only_once_puffs_has_this_one(self):
        with mock.patch.object(signin, "forget") as forget:
            self.assertFalse(signin.tidy("a1"))
            self.taken.parent.mkdir(parents=True)
            self.taken.write_text("older")
            self.assertFalse(signin.tidy("a1"))
            forget.assert_not_called()
            self.taken.write_text("a1")
            self.assertTrue(signin.tidy("a1"))
            forget.assert_called_once()


class SignIn(unittest.TestCase):
    META = {"authorization_endpoint": signin.ORIGIN + "/authorize", "token_endpoint": signin.ORIGIN + "/token",
            "registration_endpoint": signin.ORIGIN + "/register"}

    def test_the_whole_of_it_with_nothing_secret_shown(self):
        asked, kept = [], {}

        def fake(url, data=None, headers=None):
            if url.endswith("authorization-server"):
                return self.META
            if url.endswith("protected-resource"):
                return {"scopes_supported": ["a", "b"]}
            if url.endswith("/register"):
                return {"client_id": "client"}
            f = dict(urllib.parse.parse_qsl(data.decode()))
            asked.append(f)
            n = len(asked)
            return {"access_token": f"ACCESS{n}", "refresh_token": f"REFRESH{n}", "expires_in": 3600}

        def browser(url):
            q = dict(urllib.parse.parse_qsl(urllib.parse.urlsplit(url).query))
            self.assertEqual((q["code_challenge_method"], q["scope"]), ("S256", "a b"))

            def back():
                for state, want in (("wrong", 404), (q["state"], 200)):
                    try:
                        code = urllib.request.urlopen(f"{q['redirect_uri']}?code=CODE&state={state}", timeout=5).status
                    except urllib.error.HTTPError as e:
                        code = e.code
                    asked_ok.append(code == want)
            going.append(threading.Thread(target=back))
            going[0].start()
        going, asked_ok, out = [], [], io.StringIO()
        with mock.patch.multiple(signin, _json=fake, measure=lambda a: ["timed"], tidy=lambda i: True, TAKEN=Path("/nonexistent/x")), \
                mock.patch.object(puffs_secrets, "put", lambda n, t: kept.update({n: json.loads(t)})), contextlib.redirect_stdout(out):
            self.assertEqual(signin.sign_in(browser), 0)
        going[0].join(5)
        self.assertEqual(asked_ok, [True, True])
        self.assertEqual([f["grant_type"] for f in asked], ["authorization_code", "refresh_token"])
        self.assertEqual(kept[signin.ITEM]["refresh_token"], "REFRESH2")         # the newest: the first is used up
        self.assertIn("changes at each use", out.getvalue())
        for secret in ("ACCESS", "REFRESH", "CODE", "client"):
            self.assertNotIn(secret, out.getvalue())

    def test_only_sonos_own_addresses(self):
        with self.assertRaises(signin.SigninError):
            signin._open("https://mcp.ws.sonos.com.example.com/x")

    def test_measuring_only_reads(self):
        asked = []

        class M:
            def __init__(self, a): pass
            def hello(self): pass

            def ask(self, method, params=None):
                asked.append((method, (params or {}).get("name")))
                return {"tools": [{"name": "zz", "description": "Lists households and groups.", "annotations": {"readOnlyHint": True}},
                                  {"name": "yy", "description": "Play on a group in a household."}]}
        with mock.patch.object(signin, "Mcp", M):
            self.assertEqual(len(signin.measure("x", 2)), 3)
        self.assertEqual(set(asked), {("tools/list", None), ("tools/call", "zz")})


if __name__ == "__main__":
    unittest.main()
