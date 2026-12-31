"""Clear all on Puffs (29 Dec): one request, everything that was waiting when Puffs' list was made, as if each
were swiped away. Made-up alerts, a made-up folder."""
import http.server
import json
import tempfile
import threading
import time
import unittest
import urllib.error
import urllib.request
from pathlib import Path
from unittest import mock
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge  # noqa: E402
import puffs_watch  # noqa: E402

MADE_UP = "t" * 20


def item(i, ts, **more):
    return {"id": f"a{i}", "key": f"todo:{i}", "source": "To-do", "title": f"Made up {i}", "question": "Done?", "to_name": "",
            "to_addr": "", "subject": "", "context": "", "account": "", "ts": ts, **more}


class ClearAll(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name) / "watch.json"
        p = mock.patch.object(puffs_watch, "STATE_PATH", self.path)
        p.start()
        self.addCleanup(p.stop)
        self.w = puffs_watch.Watcher({})
        self.now = time.time()

    def ids(self):
        return [i["id"] for i in self.w.state["items"]]

    def test_all_fifteen_go_past_the_twelve_puffs_has(self):
        self.w.state["items"] = [item(i, self.now - i) for i in range(15)]
        s = self.w.summary()
        self.assertEqual((s["count"], len(s["items"])), (15, 12))
        self.assertEqual(self.w.clear_all(s["now_ms"] / 1000), 15)
        self.assertEqual(self.w.summary()["count"], 0)
        self.assertEqual(json.loads(self.path.read_text())["items"], [])
        self.assertEqual(self.w.clear_all(s["now_ms"] / 1000), 0)   # heard twice: nothing more

    def test_cameras_are_never_counted_nor_in_the_twelve(self):   # 30 Dec: they play on Puffs and go
        self.w.state["items"] = [item(i, self.now - 100 - i) for i in range(13)]
        for c in range(6):
            self.w.add_camera_alert(f"cam{c}", f"Place {c}", "Something", at=self.now - c)
        s = self.w.summary()
        self.assertEqual((s["count"], len(s["items"])), (13, 16))
        self.assertFalse([i for i in s["items"][:12] if i.get("camera")])
        self.assertEqual([i["camera"] for i in s["items"][12:]], ["cam0", "cam1", "cam2", "cam3"])   # the newest, for their words

    def test_newer_snoozed_and_drafts_stay_and_nothing_else_changes(self):
        at = self.now
        self.w.state["drafts"] = [{"id": "a1", "title": "x", "to_name": "y", "ts": at, "done": False}]
        self.w.state["watches"] = [{"id": "v1", "title": "x", "status": "active"}]
        self.w.state["seen"] = ["todo:1"]
        self.w.state["items"] = [
            item(1, at - 5), item(2, at + 5), item(3, at - 50, snooze_until=at + 600), item(4, at - 50, chat_draft="n.md"),
            item(5, at - 900, added=at + 1), item(6, at - 900, added=at - 1),   # an old mail that came just now; one it showed
            item(7, at - 900, snooze_until=at + 0.5)]                            # back from its snooze after that list
        rest = json.dumps([self.w.state[k] for k in ("drafts", "watches", "seen")])
        self.assertEqual(self.w.clear_all(at), 2)
        self.assertEqual(self.ids(), ["a2", "a3", "a4", "a5", "a7"])
        self.assertEqual(json.dumps([self.w.state[k] for k in ("drafts", "watches", "seen")]), rest)

    def test_a_camera_alert_goes_and_its_files_stay(self):
        with mock.patch.object(puffs_watch, "log"):
            self.w.add_camera_alert("cam-1", "Porch", "Made up", clip=True, at=self.now - 20)
        self.assertGreaterEqual(self.w.state["items"][0]["added"], self.now)
        self.w.rsvp = self.w.camera_mute = mock.Mock(side_effect=AssertionError)
        with mock.patch.object(Path, "unlink", side_effect=AssertionError), mock.patch("shutil.rmtree", side_effect=AssertionError):
            self.assertEqual(self.w.clear_all(self.now - 10), 0)          # came after the list it showed
            self.assertEqual(self.w.clear_all(time.time() + 1), 1)

    def test_the_request(self):
        self.w.state["items"] = [item(i, self.now - i) for i in range(3)]
        with mock.patch.object(puffs_bridge, "CONFIG_PATH", self.path.with_name("none.json"), create=True):
            cfg = dict(token=MADE_UP)
            srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), puffs_bridge.make_handler(cfg, puffs_bridge.Brain(cfg), watcher=self.w))
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        self.addCleanup(srv.server_close)
        self.addCleanup(srv.shutdown)

        def act(q):
            r = urllib.request.Request(f"http://127.0.0.1:{srv.server_port}/watch/act?{q}", method="POST",
                                       headers={"X-Puffs-Token": MADE_UP})
            try:
                with urllib.request.urlopen(r, timeout=5) as a:
                    return a.status, json.loads(a.read())
            except urllib.error.HTTPError as e:
                return e.code, None
        with mock.patch.object(puffs_bridge, "log"):
            self.assertEqual(act("a=clear_all")[0], 400)              # no time: nothing cleared
            self.assertEqual(len(self.ids()), 3)
            self.assertEqual(act("a=clear_everything")[0], 400)       # as an older bridge answers clear_all
            self.assertEqual(act(f"a=clear_all&at_ms={int(self.now * 1000) + 1}"), (200, {"ok": True, "cleared": 3, "count": 0}))


if __name__ == "__main__":
    unittest.main()
