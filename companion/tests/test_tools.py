"""Tests for puffs_tools and the api brain's tool loop (no network, no Claude)."""
import json
import sys
import tempfile
import types
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge  # noqa: E402
import puffs_tools  # noqa: E402


class ToolsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.logged = []
        self.tools = puffs_tools.Tools({"vault": str(self.root), "folder": ""},
                                       lambda what, result: self.logged.append(what))

    def tearDown(self):
        self.tmp.cleanup()

    def test_vault_append_update_read_search(self):
        out, err = self.tools.run("vault_append", {"path": "People/Dana", "text": "Likes hiking."})
        self.assertFalse(err, out)
        self.tools.run("vault_append", {"path": "People/Dana.md", "text": "Birthday in May."})
        text, _ = self.tools.run("vault_read", {"path": "People/Dana.md"})
        self.assertEqual(text, "Likes hiking.\nBirthday in May.\n")
        hits = json.loads(self.tools.run("vault_search", {"query": "dana birthday"})[0])
        self.assertEqual(hits[0]["path"], "People/Dana.md")
        self.tools.run("vault_update", {"path": "People/Dana.md", "text": "Moved to Porto."})
        self.assertEqual((self.root / "People/Dana.md").read_text(), "Moved to Porto.\n")
        self.assertEqual(len(self.logged), 3)

    def test_paths_stay_inside_the_vault(self):
        for bad in ("../escape", "a/../../b", ".obsidian/app.json", "", "/"):
            out, err = self.tools.run("vault_update", {"path": bad, "text": "x"})
            self.assertTrue(err, bad)
        self.assertFalse((self.root.parent / "escape.md").exists())
        self.tools.run("vault_update", {"path": "/etc/passwd", "text": "x"})   # lands inside the vault
        self.assertTrue((self.root / "etc/passwd.md").exists())

    def test_bad_input_is_an_error_not_a_crash(self):
        out, err = self.tools.run("vault_read", {})
        self.assertTrue(err)
        out, err = self.tools.run("nope", {"x": 1})
        self.assertTrue(err)

    def test_lists(self):
        self.tools.run("list_add", {"list": "christmas", "items": ["Lego set", "Scarf"]})
        self.tools.run("list_add", {"list": "Christmas", "items": ["Socks"]})
        text = (self.root / "Lists/Christmas.md").read_text()
        self.assertEqual(text, "# Christmas\n\n- [ ] Lego set\n- [ ] Scarf\n- [ ] Socks\n")
        self.assertIn("Socks", self.tools.run("list_read", {"list": "christmas"})[0])

    def test_one_draft_revised_in_place(self):
        out, _ = self.tools.run("draft_email", {"name": "Reply to Dana", "to": ["dana@example.com", "not an address"],
                                                "subject": "Friday", "body": "Friday works."})
        self.assertIn("Saved", out)
        out, _ = self.tools.run("draft_email", {"name": "reply to dana", "subject": "Friday",
                                                "body": "Friday works, see you at 6."})
        self.assertIn("Updated", out)
        drafts = list((self.root / "Drafts").glob("*.md"))
        self.assertEqual(len(drafts), 1)
        d = puffs_tools.parse_draft(drafts[0].read_text())
        self.assertEqual(d["body"], "Friday works, see you at 6.")
        self.assertIn("reply-to-dana", self.tools.context())

    def test_fastmail_draft_replaces_the_old_one(self):
        saved = []

        class FakeMail:
            def save(self, to, subject, body, replace_id=""):
                saved.append(replace_id)
                return f"id{len(saved)}"
        self.tools.mail = FakeMail()
        self.tools.run("draft_email", {"name": "x", "subject": "s", "body": "one"})
        self.tools.run("draft_email", {"name": "x", "subject": "s", "body": "two"})
        self.assertEqual(saved, ["", "id1"])
        d = puffs_tools.parse_draft((self.root / "Drafts/x.md").read_text())
        self.assertEqual(d["mail_id"], "id2")

    def test_style_note_and_web_search(self):
        (self.root / "Style.md").write_text("Short sentences. No exclamation marks.\n")
        self.assertIn("No exclamation marks", self.tools.context())
        defs = {d["name"]: d for d in self.tools.definitions()}
        self.assertEqual(defs["web_search"]["max_uses"], 2)
        self.assertNotIn("user_location", defs["web_search"])
        t = puffs_tools.Tools({"vault": str(self.root), "web_searches": 0,
                               "location": {"city": "Lisbon", "country": "PT"}})
        self.assertNotIn("web_search", {d["name"] for d in t.definitions()})
        t.cfg["web_searches"] = 1
        ws = [d for d in t.definitions() if d["name"] == "web_search"][0]
        self.assertEqual(ws["user_location"], {"type": "approximate", "city": "Lisbon", "country": "PT"})

    def test_rest_vault_only_on_this_mac(self):
        with self.assertRaises(ValueError):
            puffs_tools.RestVault("https://example.com:27124", "k", self.root)


# ------------------------------------------------------------------ the tool loop, with a fake Claude

def ns(**kw):
    return types.SimpleNamespace(**kw)


class FakeStream:
    def __init__(self, content, stop, text=""):
        self.content, self.stop, self.text = content, stop, text

    def __enter__(self):
        return self

    def __exit__(self, *a):
        return False

    def __iter__(self):
        for b in self.content:
            yield ns(type="content_block_start", content_block=ns(type=b.type))
        if self.text:
            yield ns(type="content_block_delta", delta=ns(type="text_delta", text=self.text))

    def get_final_message(self):
        return ns(content=self.content, stop_reason=self.stop)


class LoopTest(unittest.TestCase):
    def test_tool_call_then_answer(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        answer = json.dumps({"state": "saved", "show": "Added to Christmas", "done": True,
                             "say": "Added the Lego set to your Christmas list."})
        script = [
            FakeStream([ns(type="tool_use", id="t1", name="list_add",
                           input={"list": "Christmas", "items": ["Lego set"]})], "tool_use"),
            FakeStream([ns(type="text", text=answer)], "end_turn", answer),
        ]
        calls = []

        class Messages:
            def stream(self, **kw):
                calls.append(kw)
                return script.pop(0)
        fake = types.ModuleType("anthropic")
        fake.Anthropic = lambda: ns(beta=ns(messages=Messages()))
        sys.modules["anthropic"] = fake
        self.addCleanup(sys.modules.pop, "anthropic")

        cfg = dict(puffs_bridge.BRIDGE_DEFAULTS, vault=tmp.name, folder="")
        brain = puffs_bridge.Brain(cfg, tools=puffs_tools.Tools(cfg))
        out = list(brain.ask_stream("add a lego set to my christmas list"))
        self.assertIn(("pose", "working"), out)
        self.assertIn(("result", {"state": "saved", "show": "Added to Christmas", "done": True}), out)
        self.assertEqual([v for k, v in out if k == "say"], ["Added the Lego set to your Christmas list."])
        self.assertIn("Lego set", (Path(tmp.name) / "Lists/Christmas.md").read_text())
        self.assertEqual(brain.history[-2]["content"][0]["tool_use_id"], "t1")
        self.assertEqual(len(calls), 2)
        self.assertIn("web_search", {t["name"] for t in calls[0]["tools"]})


if __name__ == "__main__":
    unittest.main()
