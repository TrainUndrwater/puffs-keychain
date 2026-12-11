"""An email draft written in a reply is shown on the keychain's draft screen
and changed there in place (owner, 11 Dec). Made-up people, no network."""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_tools  # noqa: E402
import puffs_watch  # noqa: E402


class ChatDraftTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.real_state = puffs_watch.STATE_PATH
        puffs_watch.STATE_PATH = self.root / "watch.json"   # never the real Watching state
        self.tools = puffs_tools.Tools({"vault": str(self.root), "folder": ""}, lambda what, result: None)
        self.tools.seen_addrs = {"sam@example.com"}   # found earlier with mail_search
        self.watcher = puffs_watch.Watcher({}, self.tools)

    def tearDown(self):
        puffs_watch.STATE_PATH = self.real_state
        self.tmp.cleanup()

    def draft(self):
        out, err = self.tools.run("draft_email", {"name": "Reply to Sam", "to": ["sam@example.com"],
                                                  "subject": "Re: Book club", "body": "Hi Sam,\n\nThursday works."})
        self.assertFalse(err, out)
        return self.watcher.adopt_chat_draft(self.tools.last_draft)

    def test_shown_and_revised_in_place(self):
        iid = self.draft()
        self.assertTrue(iid.startswith("c"))   # the keychain skips "Here's a draft" for these
        self.assertEqual(self.watcher.summary()["count"], 0)   # not a Watching card
        d = self.watcher.make_draft(iid)   # what the draft screen loads: the text as written
        self.assertEqual(d["body"], "Hi Sam,\n\nThursday works.")
        self.watcher._claude = lambda system, user, n=0: "Hi Sam,\n\nThursday at 7 works. See you there."
        d = self.watcher.revise(iid, "say 7 and that I'll see her there")
        self.assertTrue(d["changed"])
        notes = list((self.root / "Drafts").glob("*.md"))
        self.assertEqual(len(notes), 1)   # one draft, changed in place
        saved = puffs_tools.parse_draft(notes[0].read_text())
        self.assertEqual(saved["body"], "Hi Sam,\n\nThursday at 7 works. See you there.")
        self.assertEqual(saved["to"], "sam@example.com")   # the recipient stays
        self.assertEqual(self.draft(), iid)   # the same draft again: the same screen item

    def test_no_markdown_in_the_email(self):
        self.tools.run("draft_email", {"name": "Reply to Sam", "to": ["sam@example.com"], "subject": "Re: Book club",
                                       "body": "Hi Sam,\n\n**Thursday** works, *see you* there."})
        self.assertEqual(self.tools.last_draft["body"], "Hi Sam,\n\nThursday works, see you there.")

    def test_i_dont_want_is_a_change(self):
        iid = self.draft()
        self.watcher._claude = lambda system, user, n=0: '{"intent": "no", "say": "Okay."}'
        out = self.watcher.understand(iid, "I don't want the bullet points", True)
        self.assertEqual(out["intent"], "edit")   # the keychain then revises the same draft
        self.assertIsNotNone(self.watcher._item(iid))

    def test_looks_good_finishes(self):
        iid = self.draft()
        self.watcher._claude = lambda system, user, n=0: '{"intent": "yes", "say": "Great."}'
        out = self.watcher.understand(iid, "This looks good. Save it to drafts.", True)
        self.assertEqual(out["intent"], "handled")
        self.assertEqual(out["say"], "Okay, it's in your drafts.")

    def test_done_never_deletes_it(self):
        iid = self.draft()
        self.watcher._claude = lambda system, user, n=0: '{"intent": "handled", "say": "Marked as handled."}'
        out = self.watcher.understand(iid, "never mind, that's fine", True)
        self.assertEqual(out["intent"], "handled")
        self.assertEqual(out["say"], "Okay, it's in your drafts.")
        self.assertTrue(list((self.root / "Drafts").glob("*.md")))
        self.assertIsNone(self.watcher._item(iid))


if __name__ == "__main__":
    unittest.main()


class DraftBubbleTest(unittest.TestCase):
    def test_bubble_is_the_email_itself(self):
        import puffs_bridge
        b = puffs_bridge.draft_bubble({"to": ["sam@example.com"], "subject": "Friday",
                                       "body": "Hi Sam,\n\nFriday works for me.\n\nThanks,\nAlex"})
        self.assertTrue(b.startswith("To: sam@example.com\nSubject: Friday\n\nHi Sam,"))
        self.assertIn("Friday works for me.", b)
