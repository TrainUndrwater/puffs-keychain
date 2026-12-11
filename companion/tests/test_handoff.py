"""Hand-off to Claude Desktop: the deep link is built right and `open` is never really called."""
import sys
import tempfile
import unittest
from pathlib import Path
from urllib.parse import unquote, urlsplit, parse_qs

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_tools  # noqa: E402


class HandoffTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.logged, self.opened = [], []

    def tearDown(self):
        self.tmp.cleanup()

    def tools(self, mode="prefill"):
        t = puffs_tools.Tools({"vault": str(self.root), "folder": "", "desktop_handoff": mode},
                              lambda what, result: self.logged.append(what))
        t._open = self.opened.append
        return t

    def test_prefill_link(self):
        task = "Plan a weekend trip: lake & bring #snacks\nthanks"
        out, err = self.tools().run("handoff_to_desktop", {"task": task})
        self.assertFalse(err, out)
        self.assertEqual(len(self.opened), 1)
        url = self.opened[0]
        self.assertTrue(url.startswith("claude://claude.ai/new?q="))
        self.assertNotIn(" ", url); self.assertNotIn("#", url); self.assertNotIn("\n", url)
        q = parse_qs(urlsplit(url).query)["q"][0]
        self.assertTrue(q.startswith("From Puffs (voice): Plan a weekend trip: lake & bring #snacks"))
        self.assertIn("Draft only. Do not send any email or message.", q)
        self.assertEqual(len(self.logged), 1)

    def test_email_never_goes_to_desktop(self):
        for task in ("Draft an email to Sam about Friday", "Reply to Sam saying yes", "write an e-mail to the team"):
            out, err = self.tools().run("handoff_to_desktop", {"task": task})
            self.assertTrue(err, task)
            self.assertIn("draft_email", out)
        self.assertEqual(self.opened, [])

    def test_long_task_truncated(self):
        self.tools().run("handoff_to_desktop", {"task": "word " * 5000})
        q = unquote(self.opened[0].split("q=", 1)[1])
        self.assertLessEqual(len(q), puffs_tools.Tools.HANDOFF_MAX)
        self.assertTrue(q.endswith("Do not send any email or message."))

    def test_tasklist_mode(self):
        out, err = self.tools("tasklist").run("handoff_to_desktop", {"task": "Plan the party"})
        self.assertFalse(err)
        self.assertEqual(self.opened, [])
        self.assertIn("Plan the party", (self.root / "Desktop tasks.md").read_text())

    def test_off_mode(self):
        t = self.tools("off")
        self.assertNotIn("handoff_to_desktop", [d["name"] for d in t.definitions()])
        out, err = t.run("handoff_to_desktop", {"task": "x"})
        self.assertTrue(err)
        self.assertEqual(self.opened, [])


if __name__ == "__main__":
    unittest.main()
