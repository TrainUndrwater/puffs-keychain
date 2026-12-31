"""Live voice on the keychain, set up through the bridge: signed, sealed, one at a time, off by default."""
import json
import socket
import sys
import threading
import time
import unittest
import http.client
import http.server
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_away  # noqa: E402
import puffs_bridge  # noqa: E402
import puffs_live  # noqa: E402
import puffs_live_link as link  # noqa: E402
import puffs_sync  # noqa: E402

TOKEN = "test-token-1234567890"   # puffs-allow-secret (a dummy)
QUIET = lambda *a: None  # noqa: E731


class Talker:
    """Stands in for puffs_live.DirectSession."""
    made: list = []

    def __init__(self, t, s, voice, about=""):
        self.about = about
        self.t, self.s, self.voice, self.offer, self.ended = t, s, voice, None, False
        Talker.made.append(self)

    def start(self, offer):
        self.offer = offer
        if self.voice == "broken":
            raise puffs_live.LiveError("There's no live voice key on the Mac yet.")
        self.s("live")
        return "v=0 answer"

    def stop(self, reason=""):
        if not self.ended:
            self.ended = True
            self.s("ended", reason)


def until(fn, seconds=5):
    end = time.monotonic() + seconds
    while not fn():
        if time.monotonic() > end:
            raise AssertionError("it never happened")
        time.sleep(0.01)


class LinkTest(unittest.TestCase):
    def setUp(self):
        Talker.made = []
        self.cfg = dict(puffs_sync.DEFAULTS, **puffs_bridge.BRIDGE_DEFAULTS)
        self.cfg.update(token=TOKEN, brain="command", brain_cmd="true", home_link="sealed")
        self.link = link.Link(Talker, QUIET)
        self.srv = self.serve(self.link)

    def serve(self, live_link):
        plain = puffs_bridge.make_handler(self.cfg, puffs_bridge.Brain(self.cfg), live_link=live_link)
        guard = puffs_away.Guard(puffs_away.home_key(TOKEN), forgive_clock=True)
        guard._started = 0
        srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), puffs_away.home_handler(plain, guard, "mac", log=QUIET))
        srv.daemon_threads = True
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        self.addCleanup(srv.server_close)
        self.addCleanup(srv.shutdown)
        return srv

    def call(self, voice="gleam", offer=b"v=0 offer", srv=None):
        """Places a call as the keychain does; returns (status, frames so far, done, connection)."""
        path = f"/live/call?voice={voice}"
        cl = puffs_away.Client(puffs_away.home_key(TOKEN), "POST", path, True)
        c = http.client.HTTPConnection("127.0.0.1", (srv or self.srv).server_port, timeout=8)
        self.addCleanup(c.close)
        sealed = cl.sealer.all(offer)
        self.assertNotIn(offer, sealed)
        c.request("POST", path, body=sealed, headers={"X-Puffs-Auth": cl.header})
        sock = c.sock
        r = c.getresponse()
        frames, done = [], threading.Event()
        opener = puffs_away.Opener(puffs_away.key_s2c(cl.key, cl.ts, cl.nonce, r.read(puffs_away.NS)),
                                   r.status.to_bytes(2, "big"))

        def read():
            buf = bytearray()
            try:
                while data := r.read1(4096):
                    buf += opener.feed(data)
                    while len(buf) >= 4 and len(buf) >= 4 + (n := int.from_bytes(buf[1:4], "little")):
                        frames.append((bytes(buf[:1]), bytes(buf[4:4 + n])))
                        del buf[:4 + n]
            except (OSError, ValueError):
                pass
            done.set()
        threading.Thread(target=read, daemon=True).start()
        return r.status, frames, done, sock

    def test_a_call_from_start_to_end(self):
        code, got, done, _ = self.call()
        until(lambda: len(got) >= 2)
        t = Talker.made[0]
        self.assertEqual((code, t.voice, t.offer), (200, "gleam", "v=0 offer"))
        self.assertEqual(got[:2], [(b"S", b"v=0 answer"), (b"L", b'{"s": "live", "why": ""}')])
        t.t("you", "Hi")
        t.t("puffs", "Hello there")
        until(lambda: (b"W", b"Hello there") in got)
        self.assertIn((b"U", b"Hi"), got)
        until(lambda: (b"L", b"{}") in got, link.BEAT_S * 3)       # the beat the keychain listens for
        t.stop("It went quiet, so I stopped.")
        self.assertTrue(done.wait(5))
        self.assertEqual(json.loads(got[-1][1]), {"s": "ended", "why": "It went quiet, so I stopped."})
        self.assertIsNone(self.link.now)

    def test_a_drawing_asked_as_the_call_closed_goes_out_with_the_next_call(self):
        """asked to draw, hung up while it was looked up; the draw went out on a closed line, never
        drawn, and the next call was told it had been sent to their screen."""
        drew = []
        self.link.drew = lambda subject, animated, late: drew.append((subject, animated, late))
        _, got, done, _ = self.call()
        until(lambda: got)
        t = Talker.made[0]
        t.stop()                                   # hung up: the line closes
        self.assertTrue(done.wait(5))
        until(lambda: self.link.now is None)
        t.s("looking", draw="a red fox by a fire")  # the lookup's draw lands after that
        self.assertEqual(self.link.pending_draw[1:3], ("a red fox by a fire", False))
        self.assertEqual(drew, [("a red fox by a fire", False, True)])   # the carried talk: not on their screen yet
        _, got2, _, _ = self.call()
        until(lambda: (b"L", b'{"draw": "a red fox by a fire"}') in got2)
        self.assertIsNone(self.link.pending_draw)
        # the bridge notes it as drawn only once send() returns, a moment after the frame reaches us (flaked 27 Dec)
        until(lambda: drew[-1] == ("a red fox by a fire", False, False))
        self.assertEqual(len(drew), 2)
        Talker.made[1].stop()

    def test_the_check_in_hands_it_over_once(self):
        """drawn as they hang up, not at the next call: the keychain's check-in carries it, each seq once."""
        drew = []
        self.link.drew = lambda subject, animated, late: drew.append((subject, animated, late))
        self.assertIsNone(self.link.status_draw())                 # hung up after the draw went out: nothing kept
        self.link._keep_draw({"draw": "a crimson rabbit", "animated": True})   # hung up during the lookup
        d = self.link.status_draw()
        self.assertEqual((d["subject"], d["animated"]), ("a crimson rabbit", True))
        self.link.status_sent("v1", True)
        self.link.status_sent("v2", True)                           # a later answer carried it too
        self.link.status_seen("v0")                                 # an older answer echoed: still kept
        self.assertEqual(self.link.status_draw()["seq"], d["seq"])  # the same seq: the keychain draws it once
        self.link.status_seen("v2")
        self.assertIsNone(self.link.status_draw())
        self.assertEqual(drew[-1], ("a crimson rabbit", True, False))
        _, got, _, _ = self.call()                                  # and the next call doesn't send it again
        until(lambda: (b"L", b"{}") in got, link.BEAT_S * 3)
        self.assertFalse([f for f in got if b"draw" in f[1]])
        Talker.made[0].stop()

    def test_offered_but_not_echoed_is_not_sent_again_by_a_call(self):
        self.link._keep_draw({"draw": "a crimson rabbit"})
        self.link.status_sent("v1", True)
        self.assertIsNone(self.link._take_draw())                   # never two paid drawings

    def test_the_status_answer_carries_it(self):
        self.link._keep_draw({"draw": "a crimson rabbit"})
        import puffs_away as pa
        cl = pa.Client(pa.home_key(TOKEN), "GET", "/status", False)
        c = http.client.HTTPConnection("127.0.0.1", self.srv.server_port, timeout=8)
        self.addCleanup(c.close)
        c.request("GET", "/status", headers={"X-Puffs-Auth": cl.header})
        r = c.getresponse()
        body = pa.Opener(pa.key_s2c(cl.key, cl.ts, cl.nonce, r.read(pa.NS)), r.status.to_bytes(2, "big")).feed(r.read())
        got = json.loads(body)
        self.assertEqual(got["draw"]["subject"], "a crimson rabbit")
        self.assertIn(got["v"], self.link.draw_vs)

    def test_a_kept_drawing_goes_stale(self):
        self.link.pending_draw = (time.monotonic() - link.PENDING_DRAW_S - 1, "a red fox", True)
        _, got, _, _ = self.call()
        until(lambda: (b"L", b"{}") in got, link.BEAT_S * 3)
        self.assertFalse([f for f in got if b"draw" in f[1]])
        Talker.made[0].stop()

    def test_the_next_call_is_told_the_drawing_is_late(self):
        import puffs_live_memory as mem
        class T: pass
        tools = T()
        mem.note_drawn(tools, "a red fox", False, late=True)
        line = mem.drawn_line(tools, 10)
        self.assertIn("is being drawn now", line)
        self.assertNotIn("sent to their screen", line)
        mem.note_drawn(tools, "a red fox", False)
        self.assertIn("sent to their screen", mem.drawn_line(tools, 10))
        mem.note_drawn(tools, "crimson rabbit", False, late=True)
        self.assertTrue(mem.drawn_again(tools.drawn, "crimson rabbit", False))   # the guard still sees a late one

    def test_a_keychain_that_goes_away_ends_the_paid_call(self):
        _, got, _, sock = self.call()
        until(lambda: got)
        sock.shutdown(socket.SHUT_RDWR)
        until(lambda: Talker.made[0].ended, link.BEAT_S * 4)

    def test_a_new_call_ends_the_old_one(self):
        _, first, _, _ = self.call()
        until(lambda: first)
        _, got, _, _ = self.call()
        until(lambda: got)
        until(lambda: Talker.made[0].ended)
        time.sleep(0.2)
        self.assertFalse(Talker.made[1].ended)
        self.assertIs(self.link.now, Talker.made[1])

    def test_the_reason_reaches_the_keychain(self):
        _, got, done, _ = self.call(voice="broken")
        self.assertTrue(done.wait(5))
        self.assertEqual(json.loads(got[-1][1]), {"s": "ended", "why": "There's no live voice key on the Mac yet."})

    def test_strangers_and_nonsense_are_refused(self):
        c = http.client.HTTPConnection("127.0.0.1", self.srv.server_port, timeout=5)
        self.addCleanup(c.close)
        c.request("POST", "/live/call?voice=gleam", body=b"v=0")
        self.assertEqual(c.getresponse().status, 401)
        self.assertEqual(self.call(offer=b"hello")[0], 400)
        self.assertEqual(Talker.made, [])

    def status(self, live_link):
        cl = puffs_away.Client(puffs_away.home_key(TOKEN), "GET", "/status", False)
        c = http.client.HTTPConnection("127.0.0.1", self.serve(live_link).server_port, timeout=8)
        self.addCleanup(c.close)
        c.request("GET", "/status", headers={"X-Puffs-Auth": cl.header})
        r = c.getresponse()
        opener = puffs_away.Opener(puffs_away.key_s2c(cl.key, cl.ts, cl.nonce, r.read(puffs_away.NS)), r.status.to_bytes(2, "big"))
        return json.loads(opener.feed(r.read()))

    def test_status_says_what_a_call_may_be_about(self):
        self.assertEqual(self.status(self.link)["live"], {"video": False, "alerts": False})
        self.link.can = {"video": True, "alerts": False}
        self.assertEqual(self.status(self.link)["live"], {"video": True, "alerts": False})
        self.assertIsNone(self.status(None)["live"])

    def test_off_unless_switched_on(self):
        self.assertFalse(puffs_bridge.BRIDGE_DEFAULTS["live_voice"])
        self.assertIsNone(link.start(self.cfg, None, None, QUIET))
        self.assertEqual(self.call(srv=self.serve(None))[0], 404)



class MacOff(unittest.TestCase):
    """GPT calls while the Mac is off: the keychain keeps a copy of the Mac's key (owner, 21 Dec 6:59 and 7:00 PM)."""

    def start(self, key="sk-test-not-real"):   # puffs-allow-secret (a dummy)
        from unittest import mock
        self.spent = []
        ledger = mock.Mock(monthly_usd=15.0, **{"spent.return_value": 0.0})
        ledger.spend.side_effect = self.spent.append
        self.lines = []
        for p in (mock.patch.object(puffs_live, "ledger", lambda *_: ledger), mock.patch.object(puffs_live, "key", lambda: key),
                  mock.patch.object(puffs_live, "voice", lambda *_: "gleam"),
                  mock.patch.object(link.puffs_live_memory, "record", self.lines.append)):
            p.start()
            self.addCleanup(p.stop)
        return link.start({"live_voice": True}, None, None, log=QUIET)

    def test_the_kit_and_when_it_changes(self):
        one = self.start()
        code, body = one.kit()
        got = json.loads(body)
        self.assertEqual((code, got["key"], got["most_seconds"]), (200, "sk-test-not-real", 600))   # puffs-allow-secret
        s = got["session"]
        self.assertNotIn("transport", s)
        self.assertEqual((s["store"], s["delegation"]["type"], s["audio"]["output"]["voice"]), (False, "responses", "gleam"))
        self.assertEqual(s["delegation"]["responses"]["tools"], [{"type": "web_search"}])
        self.assertIn("the Mac is off", s["instructions"])
        self.assertEqual(one.kit(got["v"]), (204, b""))
        self.assertEqual(one.kit("old")[0], 200)
        self.assertEqual(self.start(key=None).kit(got["v"]), (410, b"{}"))       # no key on the Mac: forget the copy

    def test_calls_made_while_the_mac_was_off_are_counted_once(self):
        one = self.start()
        body = json.dumps({"calls": [{"id": "live_a1", "seconds": 60, "end": "hung up"},
                                     {"id": "live_b2", "seconds": 5}, {"id": "bad id!", "seconds": 9},
                                     {"id": "live_c3", "seconds": -1}]}).encode()
        self.assertEqual(one.used(body), (200, b'{"counted": 2}'))
        self.assertEqual(one.used(body), (200, b'{"counted": 0}'))             # sent again: not counted twice
        self.assertEqual([round(x, 4) for x in self.spent], [round(60 * puffs_live.USD_PER_SECOND, 4),
                                                             round(15 * puffs_live.USD_PER_SECOND, 4)])   # at least the start
        self.assertEqual([(x["id"], x["mac"], x["end"]) for x in self.lines], [("live_a1", "off", "hung_up"), ("live_b2", "off", "?")])
        self.assertEqual(one.used(b"nonsense")[0], 400)


class KitRoute(unittest.TestCase):
    setUp, serve = LinkTest.setUp, LinkTest.serve

    def test_never_with_the_plain_token_or_from_this_mac(self):
        for method, path in (("GET", "/live/kit"), ("POST", "/live/kit/used")):
            c = http.client.HTTPConnection("127.0.0.1", self.srv.server_port, timeout=10)
            c.request(method, path, body=b"{}" if method == "POST" else None, headers={"X-Puffs-Token": TOKEN})
            r = c.getresponse()
            self.assertEqual((path, r.status), (path, 403))
            self.assertNotIn(b"sk-", r.read())


class Samples(unittest.TestCase):
    def test_the_other_voices_are_made_while_you_hear_the_first(self):
        """21 Dec 11:57 AM: each took 8 to 11 s, so the owner had moved on before any played."""
        from unittest import mock
        made, bad = [], []

        def hello(v, ledger, log=print):
            made.append(v)
            if v in bad:
                raise puffs_live.LiveError("no")
            return v.encode()
        ledger = mock.Mock(monthly_usd=15.0, **{"spent.return_value": 0.0})
        with mock.patch.object(puffs_live, "ledger", lambda *_: ledger), mock.patch.object(puffs_live, "hello", hello):
            one = link.start({"live_voice": True}, None, None, log=lambda *_: None)
            bad.append("marin")
            with self.assertRaises(puffs_live.LiveError):
                one.hello("marin")
            time.sleep(0.05)
            self.assertEqual(made, ["marin"])          # one that fails starts no more paid ones
            bad.clear()
            self.assertEqual(one.hello("marin"), b"marin")
            until = time.monotonic() + 2
            while len(made) < 6 and time.monotonic() < until:
                time.sleep(0.01)
            self.assertEqual(sorted(made[2:]), ["cedar", "gleam", "meridian", "pearl"])
            one.hello("gleam")
            time.sleep(0.05)
            self.assertEqual(len(made), 7)             # each is made ahead once

if __name__ == "__main__":
    unittest.main()
