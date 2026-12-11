"""[TEST] watches and alerts (owner, 11 Dec 7:46): seeded and cleared in one
step, never touching real ones, never run, and a Yes never reaches a mailbox."""
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "companion"))
import puffs_tools  # noqa: E402

SCRIPT = ROOT / "tools/seed_test_watches.py"


class SeedTest(unittest.TestCase):
    def run_it(self, state, flag):
        r = subprocess.run([sys.executable, str(SCRIPT), flag, "--state", str(state)], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        return json.loads(state.read_text())

    def test_seed_and_clear_keep_real_ones(self):
        with tempfile.TemporaryDirectory() as d:
            state = Path(d) / "watch.json"
            real = {"items": [{"id": "w1", "title": "real"}], "watches": [{"id": "v1", "title": "real"}],
                    "settings": {"every": 15}}
            state.write_text(json.dumps(real))
            st = self.run_it(state, "--seed")
            self.assertEqual(sum(i["id"].startswith("test") for i in st["items"]), 6)
            self.assertEqual(sum(w["id"].startswith("test") for w in st["watches"]), 3)
            self.assertTrue(all(i["title"].startswith("[TEST]") for i in st["items"] if i["id"].startswith("test")))
            self.assertTrue(all(i["to_addr"].endswith("@example.com") for i in st["items"] if i.get("to_addr")))
            self.assertTrue(any("Should I accept on your behalf?" in i["question"] for i in st["items"]))
            self.assertGreater(len(st["items"][0]["question"]), 250)   # the long one
            import puffs_watch
            types = {puffs_watch.Watcher.alert_type(i) for i in st["items"] if i["id"].startswith("test")}
            self.assertEqual(types, {"invite", "reply", "question", "todo", "watch"})   # one of each (8:13)
            st = self.run_it(state, "--seed")   # twice: still one set
            self.assertEqual(sum(i["id"].startswith("test") for i in st["items"]), 6)
            st = self.run_it(state, "--clear")
            self.assertEqual(st["items"], real["items"])
            self.assertEqual(st["watches"], real["watches"])
            self.assertEqual(st["settings"], real["settings"])

    def test_test_watches_never_run(self):
        src = (ROOT / "companion/puffs_watch.py").read_text()
        self.assertEqual(src.count('not w["id"].startswith("test")'), 2)


class TestDraftsStayLocal(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.tools = puffs_tools.Tools({"vault": str(self.root), "folder": ""}, lambda what, result: None)
        self.saved = []
        saved = self.saved

        class Box:
            def save(self, to, subject, body, replace_id=""):
                saved.append(to)
                return "id1"
        boxes = puffs_tools.Mailboxes({"mail_accounts": [{"name": "home", "provider": "gmail", "address": "me@home.invalid"}],   # puffs-allow-secret
                                       "mail_default": "home"})
        boxes.backends = {"home": Box()}
        self.tools.mail = boxes

    def tearDown(self):
        self.tmp.cleanup()

    def test_yes_on_a_test_alert_never_reaches_the_mailbox(self):
        self.tools.seen_addrs = {"sam@example.com", "pat@realmail.test"}   # made up: puffs-allow-secret
        out, err = self.tools.run("draft_email", {"name": "meetup", "subject": "Re: [TEST] venue", "body": "See you there.",
                                                  "to": ["sam@example.com"]})   # puffs-allow-secret
        self.assertFalse(err, out)
        self.assertEqual(self.saved, [])                               # no mailbox draft
        self.assertTrue((self.root / "Drafts/meetup.md").exists())     # the vault note only
        out, err = self.tools.run("draft_email", {"name": "real", "subject": "hi", "body": "Hello.",
                                                  "to": ["pat@realmail.test"]})   # puffs-allow-secret
        self.assertEqual(self.saved, [["pat@realmail.test"]])   # puffs-allow-secret          # a real address still does

    def test_placeholder_draft_is_refused(self):
        # 11 Dec 7:44: a weather question "updated" a draft named noop whose text was "x"
        out, err = self.tools.run("draft_email", {"name": "noop", "subject": "x", "body": "x"})
        self.assertTrue(err)
        self.assertEqual(self.saved, [])
        self.assertFalse((self.root / "Drafts/noop.md").exists())


if __name__ == "__main__":
    unittest.main()
