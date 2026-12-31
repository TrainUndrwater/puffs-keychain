"""The Mac's side of the silent test: what it keeps, when it takes over, and the tool that asks for a run. No speaker, no Puffs."""
import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "companion"), str(ROOT / "tools")]
import puffs_sonos as ps  # noqa: E402
import puffs_sonos_test as pt  # noqa: E402
import sonos_silent_test as tool  # noqa: E402

REC = ("sonostest 2 t1 M 00000000 - 0 0 0 00000000 0 00000000 0\npick Loft\nbegan 900 00000000 00000000\nask quiet piano\nroom RINCON_A 10.0.0.1 RINCON_A 12 0 1 0000002a 5 Loft\n"
       "load STOPPED NORMAL 1 0:00:00 3 0000002a SQ:7\nuri x-rincon-queue:RINCON_A#0\nmeta \nend\n").encode()


class Speakers:                                        # never asked in here
    def __getattr__(self, name):
        raise AssertionError(name)


class Mac(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir, self.t, self.said = Path(self.tmp.name), 1000.0, []

    def keeper(self, s=None):
        return pt.Keeper(s or Speakers(), self.said.append, path=self.dir / "rec.txt", results=self.dir / "res.jsonl", clock=lambda: self.t, sleep=lambda s: None)

    def test_it_keeps_the_whole_record_and_says_how_much(self):
        k = self.keeper()
        self.assertEqual(k.take(REC), {"kept": len(REC)})
        self.assertEqual((self.dir / "rec.txt").read_bytes(), REC)
        self.assertTrue(k.busy())
        again = self.keeper()                          # the bridge was started again
        self.assertEqual(again.rec["rooms"][0]["load"]["list"], "SQ:7")

    def test_half_a_record_is_never_kept(self):
        for bad in (REC[:-4], REC[:90], b"sonostest 3" + REC[11:], b"\xff\xfe", b"", REC.replace(b"room RINCON_A 10.0.0.1", b"room")):
            self.assertNotEqual(self.keeper().take(bad).get("kept"), len(REC))   # (Puffs goes on only with exactly that)
            self.assertFalse((self.dir / "rec.txt").exists())

    def test_a_folder_that_cant_be_written(self):
        k = pt.Keeper(Speakers(), self.said.append, path=self.dir / "no" / "rec.txt", results=self.dir / "r", clock=lambda: self.t)
        self.assertEqual(k.take(REC), {"why": "couldn't be kept"})
        self.assertFalse(k.busy())

    def test_a_restart_of_the_mac_after_puffs_said_more(self):
        k = self.keeper()
        k.take(REC)
        k.take(b"sonostest 2 t1 P 0000002b RINCON_A 0 1 0 00000000 0 0000002c 0\n")
        again = self.keeper()                          # (it once wrote its own first line in the old form, and couldn't read it back)
        self.assertEqual((again.rec["phase"], again.rec["own_first"], again.rec["own_lead"]), ("P", 0x2B, "RINCON_A"))
        self.assertEqual(again.rec["rooms"], k.rec["rooms"])

    def test_it_says_kept_only_for_what_is_on_its_disk(self):
        head = b"sonostest 2 t1 O 00000000 RINCON_A 0 0 0 00000000 0 00000000 1\n"
        k = self.keeper()
        self.assertEqual(k.take(head)["kept"], 0)      # it has no record of that run
        k.take(REC)
        self.assertEqual(k.take(head)["kept"], len(head))
        self.assertEqual(self.keeper().rec["phase"], "O")
        self.dir.chmod(0o500)
        try:
            self.assertEqual(k.take(head.replace(b" O ", b" P "))["kept"], 0)
        finally:
            self.dir.chmod(0o700)

    def test_a_record_that_cant_be_read_is_said_and_the_rooms_are_looked_at(self):
        told, asked = [], []
        class Home:
            def topology(self, fresh=False): return [{"uuid": "A", "ip": "1", "name": "Loft", "coord": "A"}, {"uuid": "B", "ip": "2", "name": "Den", "coord": "B"}]
            def soap(self, ip, service, action, args): asked.append(action); return {"CurrentMute": "1" if ip == "2" else "0"}
        (self.dir / "rec.txt").write_text("sonostest 2 half")
        k = pt.Keeper(Home(), self.said.append, notice=lambda *a: told.append(a), path=self.dir / "rec.txt", results=self.dir / "r", clock=lambda: self.t, sleep=lambda s: None)
        self.assertIn("can't be read", self.said[0])
        self.t += 200
        k.tick()
        self.assertEqual(set(asked), {"GetMute"})      # nothing is changed: whose mute it is isn't known
        self.assertIn("Den", told[0][1])
        self.assertNotIn("Loft", told[0][1])
        self.assertTrue((self.dir / "rec.bad").exists())

    def test_no_token_no_record(self):
        import http.client
        import http.server
        import threading

        import puffs_bridge as pb
        k = self.keeper()                              # (any question to a speaker would raise)
        sonos = type("S", (), {"silent_test": k})()
        h = pb.make_handler({"token": "a made up token, long"}, None, sonos=sonos)
        srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), h)
        srv.handle_error = lambda *a: None             # (a refused one hangs up before its record is read)
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        self.addCleanup(srv.server_close)
        self.addCleanup(srv.shutdown)
        was = pb.remember_board_ip
        pb.remember_board_ip = lambda ip: None
        self.addCleanup(setattr, pb, "remember_board_ip", was)
        for tok, want in ((None, 401), ("", 401), ("a wrong token, as long", 401), ("a made up token, long", 200)):
            c = http.client.HTTPConnection("127.0.0.1", srv.server_port, timeout=5)
            c.request("POST", "/music/test", REC, {} if tok is None else {"X-Puffs-Token": tok})
            self.assertEqual(c.getresponse().status, want, tok)
            self.assertEqual((self.dir / "rec.txt").exists(), want == 200, tok)
            c.close()

    def test_another_run_waits_till_the_first_is_back(self):
        k = self.keeper()
        k.take(REC)
        self.assertNotIn("kept", k.take(REC.replace(b" t1 ", b" t2 ")))

    def test_it_asks_no_speaker_while_puffs_is_there(self):
        k = self.keeper()
        k.take(REC)
        for _ in range(20):                            # (any question would raise)
            self.t += 60
            k.take(b"sonostest 2 t1 O 00000000 - 0 0 0 00000000 0 00000000 0\n")
            k.tick()

    def test_the_end_is_written_down_and_the_record_goes(self):
        k = self.keeper()
        k.take(REC)
        k.take(b'sonostest 2 t1 D 00000000 - 0 0 0 00000000 0 00000000 0\nresult {"id":"t1","ok":true}\n')
        self.assertFalse((self.dir / "rec.txt").exists() or k.busy())
        self.assertEqual(json.loads((self.dir / "res.jsonl").read_text()), {"id": "t1", "ok": True})

    def test_what_plays_for_the_test_is_nobodys_music(self):
        s = object.__new__(ps.Sonos)
        s.live, s.clock = {"A": {"state": "playing", "at": 5}}, lambda: 6
        s.plays_music = lambda v: True
        self.assertTrue(s.any_playing())
        s.silent_test = self.keeper()
        self.assertTrue(s.any_playing())
        s.silent_test.take(REC)
        self.assertFalse(s.any_playing())

    def test_the_bridge_takes_it_only_from_puffs(self):
        t = (ROOT / "companion/puffs_bridge.py").read_text()
        self.assertIn('"/music/test"', t)
        self.assertIn("silent_test.start()", t)


class Tool(unittest.TestCase):
    def run_it(self, *a):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = tool.main(list(a))
        return code, out.getvalue()

    def test_it_sends_nothing_unless_told_to(self):
        def no(*a, **k): raise AssertionError("sent")
        was, tool.urllib.request.urlopen = tool.urllib.request.urlopen, no
        try:
            code, out = self.run_it("--rooms", "loft", "--names", "Loft", "--query", "quiet piano")
        finally:
            tool.urllib.request.urlopen = was
        self.assertEqual(code, 0)
        self.assertIn("Nothing was sent", out)
        self.assertIn("rooms=loft\nnames=Loft\nsaid=play quiet piano in loft\nquery=quiet piano\nlate=0\nprobe=0\n", out)

    def test_one_line_each(self):
        with self.assertRaises(ValueError):
            self.run_it("--rooms", "loft\nnames=Den", "--names", "Loft", "--query", "x")

    def test_skips_are_counted_apart(self):
        rs = [{"id": "1", "ok": True, "how": "it played", "restored": {"groups_and_queues": True, "rooms_left": 0}},
              {"id": "2", "ok": False, "how": "not run: a TV is on"}, {"id": "3", "ok": False, "skipped": True, "how": "not run: a TV is on"},
              {"id": "4", "ok": False, "how": "it didn't play", "restored": {"groups_and_queues": False, "rooms_left": 0}}]
        t = tool.summary(rs)
        self.assertIn("2 runs, 1 played; 2 skipped", t)
        self.assertIn("2 x not run: a TV is on", t)
        self.assertIn("not all put back: 4", t)


if __name__ == "__main__":
    unittest.main()
