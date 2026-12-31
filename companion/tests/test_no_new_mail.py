"""New mail isn't checked on the Mac (30 Dec).
To-dos, web watches and what other alerts put in the queue carry on."""
import json
import sys
import tempfile
import types
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import puffs_tools  # noqa: E402
import puffs_watch  # noqa: E402


class Mail:
    """Any touch of a mailbox fails the test."""
    def __getattr__(self, name):
        raise AssertionError(f"mail was touched: {name}")


class NoNewMail(unittest.TestCase):
    def setUp(self):
        self.path = Path(tempfile.mkdtemp()) / "watch.json"
        for p in (mock.patch.object(puffs_watch, "STATE_PATH", self.path), mock.patch.object(puffs_watch, "log"),
                  mock.patch.object(puffs_watch.puffs_ble, "nudge")):
            p.start()
            self.addCleanup(p.stop)

    def watcher(self, saved=None):
        if saved:
            self.path.write_text(json.dumps(saved))
        files = types.SimpleNamespace(read=lambda p: "- [ ] Call the plumber\n")
        return puffs_watch.Watcher({}, types.SimpleNamespace(mail=Mail(), files=files))

    def test_a_check_reads_todos_and_never_mail(self):
        w = self.watcher({"settings": {"mail": True, "todo": True, "drafts": True, "every": 15},
                          "items": [{"id": "c1", "key": "camera:1", "source": "Camera"}]})
        w._claude = lambda *a, **k: '{"items": [{"key": "todo:call the plumber", "question": "Call the plumber?"}]}'
        w.check()
        self.assertEqual([(i["key"], i["source"]) for i in w.state["items"]],
                         [("camera:1", "Camera"), ("todo:call the plumber", "To-do")])
        self.assertGreater(w.state["last_check"], 0)

    def test_the_switch_on_puffs_stays_off(self):
        w = self.watcher({"settings": {"mail": True, "todo": True, "drafts": True, "every": 60}})
        self.assertFalse(w.summary()["settings"]["mail"])
        s = w.set_settings({"mail": True, "todo": False})
        self.assertEqual((s["mail"], s["todo"], s["every"]), (False, False, 60))

    def test_a_mail_watch_rests_and_says_why_and_the_others_run_on(self):
        ws = [{"id": s, "title": s, "source": s, "status": "active", "every": "daily", "until": ""} for s in ("mail", "web", "todo")]
        w = self.watcher({"watches": ws})
        self.assertEqual([x["status"] for x in w.state["watches"]], ["paused", "active", "active"])
        self.assertIn("isn't checked anymore", w.summary()["watches"][0]["line"])

    def test_no_new_mail_watch(self):
        w = self.watcher()
        with self.assertRaises(ValueError):
            w.propose("Sam", "mail", "a reply from Sam")
        w._claude = lambda *a, **k: '{"title": "Sam", "source": "mail", "what": "a reply"}'
        self.assertEqual(w.plan_new("tell me when Sam replies")["intent"], "unclear")
        self.assertEqual(w.state["watches"], [])
        d = next(t for t in puffs_tools.TOOL_DEFS if t["name"] == "create_watch")
        self.assertNotIn("mail", json.dumps(d["input_schema"]["properties"]["source"]))


if __name__ == "__main__":
    unittest.main()
