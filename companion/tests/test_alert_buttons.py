"""Alerts as a stack with three buttons each (owner, 11 Dec 8:13): the type picks
the buttons, and the ones that need no writing are done by the bridge itself."""
import json
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_watch  # noqa: E402


def item(iid, **k):
    base = {"id": iid, "key": f"k:{iid}", "source": "Mail", "title": "t", "question": "", "to_name": "",
            "to_addr": "", "subject": "", "context": "", "ts": time.time()}
    base.update(k)
    return base


class AlertButtonsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        p = mock.patch.object(puffs_watch, "STATE_PATH", Path(self.tmp.name) / "watch.json")
        p.start()
        self.addCleanup(p.stop)
        self.addCleanup(self.tmp.cleanup)
        self.w = puffs_watch.Watcher({})
        self.w.state["items"] = [
            item("i1", question="Alex invited you to dinner. Should I accept on your behalf?", to_addr="alex@example.com"),
            item("i2", question="Sam asked about Friday. Want me to draft a reply?", to_addr="sam@example.com"),
            item("i3", question="Your plan renews tomorrow. Should I add a reminder?"),
            item("i4", source="To-do", question="Light bulbs are still on your list."),
            item("i5", question="It shipped.", watch="v1"),
        ]
        self.w.state["watches"] = [{"id": "v1", "title": "Package", "status": "active", "source": "mail", "every": "15min"}]

    def test_types(self):
        got = {i["id"]: i["type"] for i in self.w.summary()["items"]}
        self.assertEqual(got, {"i1": "invite", "i2": "reply", "i3": "question", "i4": "todo", "i5": "watch"})

    def test_quick_buttons(self):
        self.assertEqual(self.w.tap("i2", "Skip"), "Okay, cleared.")
        self.assertEqual(self.w.tap("i4", "Done"), "Okay, marked done.")
        self.assertEqual(self.w.tap("i3", "Snooze"), "Okay, I'll bring it back in an hour.")
        self.assertNotIn("i3", [i["id"] for i in self.w.summary()["items"]])   # hidden for the hour
        self.assertEqual(self.w.tap("i5", "Stop watching"), "Okay, I've stopped watching it.")
        self.assertEqual(self.w.state["watches"], [])
        left = [i["id"] for i in self.w.state["items"]]
        self.assertEqual(left, ["i1", "i3"])

    def test_writing_buttons_go_to_the_brain(self):
        for word in ("Draft reply", "Yes", "No"):
            self.assertIsNone(self.w.tap("i1", word), word)
        text, _ = self.w.alerts_for_brain()
        self.assertIn("invitation, never draft anything", text)   # Accept / Decline: the RSVP (test_invite_rsvp.py)

    def test_bridge_uses_quick_answer(self):
        src = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
        self.assertIn("quick = watcher.tap(about, question)", src)
        self.assertIn('parts = iter([("say", quick)])', src)


if __name__ == "__main__":
    unittest.main()
