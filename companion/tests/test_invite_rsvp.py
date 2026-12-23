"""Accept / Decline on a calendar invite answer the real event, never a draft (owner, 22 Dec 5:44 PM)."""
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_watch  # noqa: E402


class InviteRsvp(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        p = mock.patch.object(puffs_watch, "STATE_PATH", Path(self.tmp.name) / "watch.json")
        p.start()
        self.addCleanup(p.stop)
        self.addCleanup(self.tmp.cleanup)
        self.w = puffs_watch.Watcher({})
        self.w.state["items"] = [{"id": "i1", "key": "k", "source": "Mail", "title": "Dinner", "ts": time.time(),
                                  "question": "Alex invited you to dinner. Should I accept on your behalf?",
                                  "to_name": "Alex", "to_addr": "alex@example.com", "subject": "", "context": ""}]
        self.drafts = []
        self.w.tools = mock.Mock(t_draft_email=lambda *a, **k: self.drafts.append(a))

    def test_accept_rsvps_once_and_drafts_nothing(self):
        calls = []
        self.w.rsvp = lambda it, st: calls.append((it["id"], st)) or True
        line = self.w.tap("i1", "Accept")
        self.assertEqual(calls, [("i1", "accepted")])
        self.assertEqual(self.drafts, [])
        self.assertEqual(self.w.tick, "Accepted")
        self.assertTrue(line.startswith("Accepted."))
        self.assertEqual(self.w.state["items"], [])

    def test_decline(self):
        calls = []
        self.w.rsvp = lambda it, st: calls.append(st) or True
        self.w.tap("i1", "Decline")
        self.assertEqual(calls, ["declined"])
        self.assertEqual(self.w.tick, "Declined")

    def test_no_calendar_is_said_never_drafted(self):
        line = self.w.tap("i1", "Accept")   # no rsvp hook: handled here, not by the brain (which used to draft)
        self.assertIsNotNone(line)
        self.assertIn("Nothing was drafted", line)
        self.assertEqual(self.w.tick, "")
        self.assertEqual(len(self.w.state["items"]), 1)   # left for them

    def test_failure_keeps_the_invite(self):
        def boom(it, st):
            raise OSError("down")
        self.w.rsvp = boom
        self.assertIn("didn't take", self.w.tap("i1", "Accept"))
        self.assertEqual(len(self.w.state["items"]), 1)

    def test_brain_told_never_to_draft_invites(self):
        src = (Path(puffs_watch.__file__)).read_text()
        self.assertIn("invitation, never draft anything", src)
        self.assertNotIn("a yes drafts a reply accepting it", src)
        b = (Path(puffs_watch.__file__).parent / "puffs_bridge.py").read_text()
        self.assertIn('self._frame(b"K", tick.encode()[:40])', b)



class StrangersHeld(unittest.TestCase):
    def test_calendar_reads_strangers(self):
        import puffs_tools
        self.assertIn("calendar", puffs_tools.READS_STRANGERS)

    def test_flag_lasts_the_call(self):
        import puffs_live
        call = {}
        t1 = puffs_live._Turn({}, None, lambda: "", "x", call)
        self.assertFalse(t1.strangers)
        t1.strangers = t1.call["strangers"] = True
        t2 = puffs_live._Turn({}, None, lambda: "", "y", call)
        self.assertTrue(t2.strangers)   # the next lookup in the same call still can't save
        self.assertFalse(puffs_live._Turn({}, None, lambda: "", "z", {}).strangers)   # a new call starts clean


if __name__ == "__main__":
    unittest.main()
