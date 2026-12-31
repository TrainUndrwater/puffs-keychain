"""Tests for puffs_tools and the api brain's tool loop (no network, no Claude)."""
import json
import os
import sys
import tempfile
import types
import unittest
from pathlib import Path
from unittest.mock import patch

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

    def test_email_style_in_context(self):
        guide = self.root / "elsewhere" / "Email style.md"
        guide.parent.mkdir()
        guide.write_text("Sign off with just my first name.")
        t = puffs_tools.Tools({"vault": str(self.root), "email_style_file": str(guide)})
        self.assertIn("Sign off with just my first name.", t.context())
        self.assertIn("email style guide", t.context())
        guide.unlink()                       # missing file: no error, no guide
        self.assertNotIn("email style guide", t.context())

    def test_acted_now_marks_real_actions(self):
        """The keychain's "Added!" tick (17 Dec): only tools that really wrote something count."""
        self.tools.acted_now = []
        self.tools.run("list_read", {"list": "groceries"})
        self.tools.run("vault_search", {"query": "x"})
        self.assertEqual(self.tools.acted_now, [])
        self.tools.run("list_add", {"list": "groceries", "items": []})   # an error: nothing added
        self.assertEqual(self.tools.acted_now, [])
        self.tools.run("list_add", {"list": "groceries", "items": ["Milk"]})
        self.assertEqual(self.tools.acted_now, ["list_add"])
        self.tools.acted_now = []
        self.tools.run("remember", {"fact": "Dog is named Biscuit."})
        self.tools.run("remember", {"fact": "dog is named biscuit"})   # "Already remembered."
        self.assertEqual(self.tools.acted_now, ["remember"])

    def test_added_flag_in_the_r_frame(self):
        src = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
        self.assertIn("brain.tools.acted_now = []", src)   # every turn starts with nothing done
        self.assertIn('result["added"] = True', src)

    def test_remember_and_forget(self):
        self.assertEqual(self.tools.run("remember", {"fact": "Dog is named Biscuit."})[0], "Remembered.")
        self.tools.run("remember", {"fact": "Prefers short answers"})
        self.assertEqual(self.tools.run("remember", {"fact": "dog is named biscuit"})[0], "Already remembered.")
        self.assertEqual(self.tools.memories(), ["Dog is named Biscuit", "Prefers short answers"])
        self.assertIn("Dog is named Biscuit", self.tools.context())
        self.assertEqual(self.tools.run("forget", {"what": "that"})[0], "Forgot: Prefers short answers")
        self.assertEqual(self.tools.run("forget", {"what": "the dog's name"})[0], "Forgot: Dog is named Biscuit")
        self.tools._save_memories(["- Kim's bike is blue", "- Sam's bike is red"])   # two match as well: neither goes
        self.assertIn("More than one", self.tools.run("forget", {"what": "the bike"})[0])
        self.assertEqual(len(self.tools._memory_lines()), 2)
        self.tools._save_memories([])
        self.assertEqual(self.tools.memories(), [])
        self.assertEqual(self.tools.run("forget", {"what": ""})[0], "There was nothing remembered.")
        self.assertIn("Memory", (self.root / "Memory.md").read_text())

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

    def test_lists_in_context(self):
        # owner, 16 Dec 8:43 AM: "presents for my kids" spent a round on list_read before answering
        self.assertIn("no lists yet", self.tools.context())
        self.tools.run("list_add", {"list": "christmas", "items": ["Lego set", "Scarf"]})
        self.tools.run("list_add", {"list": "groceries", "items": ["Milk"]})
        c = self.tools.context()
        self.assertIn("The user's lists, already read", c)
        self.assertIn("[Christmas]", c); self.assertIn("Lego set", c); self.assertIn("Milk", c)
        self.tools.LISTS_MAX = 60   # past the cap: named, not shown
        self.assertIn("(not shown: use list_read)", self.tools.context())
        d = next(t for t in puffs_tools.TOOL_DEFS if t["name"] == "list_read")
        self.assertIn("already in the context", d["description"])

    def test_notes_say_answer_in_this_round(self):
        (self.root / "Kids.md").write_text("John Doe likes dinosaurs and trains.")
        n = self.tools.notes_for("what presents for the kids dinosaurs")
        if n.startswith("Notes that match"):
            self.assertIn("in this round", n)
            self.assertIn("don't search again", n)
        self.assertIn("don't search again", self.tools.notes_for("zzqx nothing matches this"))

    def test_one_draft_revised_in_place(self):
        self.tools.seen_addrs = {"dana@example.com"}   # found earlier in the user's mail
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

    def test_draft_recipient_must_be_found(self):
        # a made-up address is refused; one found by mail_search is kept
        out, err = self.tools.run("draft_email", {"name": "Hello Alex", "to": ["alex@example.org"],
                                                  "subject": "Hi", "body": "Hi Alex."})
        self.assertTrue(err)
        # 16 Dec: no search to fill the address: save it without 'to' (the user adds it when sending)
        self.assertIn("without 'to'", out)
        self.assertNotIn("mail_search", out)
        self.tools.mail = True
        import puffs_mailread
        real = puffs_mailread.search
        puffs_mailread.search = lambda *a, **k: ([{"id": "1", "from": "Alex Example <alex@example.org>",
                                                   "subject": "Lunch"}], [])
        try:
            self.tools.run("mail_search", {"query": "Alex"})
        finally:
            puffs_mailread.search = real
        self.tools.mail = None
        out, err = self.tools.run("draft_email", {"name": "Hello Alex", "to": ["alex@example.org"],
                                                  "subject": "Hi", "body": "Hi Alex."})
        self.assertFalse(err, out)
        d = puffs_tools.parse_draft((self.root / "Drafts" / "hello-alex.md").read_text())
        self.assertIn("alex@example.org", str(d.get("to")))
        # a brand-new email with no address yet is still saved, to fill in later
        out, err = self.tools.run("draft_email", {"name": "Note to the team", "subject": "Update",
                                                  "body": "Quick update."})
        self.assertFalse(err, out)

    def _fake_accounts(self):
        calls = []

        class FakeBox:
            def __init__(self, label):
                self.label, self.n = label, 0

            def save(self, to, subject, body, replace_id=""):
                calls.append(("save", self.label, replace_id))
                if replace_id:
                    return replace_id if self.label == "home" else f"{self.label}-new"
                self.n += 1
                return f"{self.label}{self.n}"

            def delete(self, draft_id):
                calls.append(("delete", self.label, draft_id))
        boxes = puffs_tools.Mailboxes({"mail_accounts": [
            {"name": "home", "provider": "gmail", "address": "me@example.com"},
            {"name": "work", "provider": "fastmail", "address": "me@example.org", "token": "x" * 20}],
            "mail_default": "home"})
        boxes.backends = {"home": FakeBox("home"), "work": FakeBox("work")}
        self.tools.mail = boxes
        return calls

    def test_mail_draft_revised_in_place_in_one_account(self):
        calls = self._fake_accounts()
        self.tools.run("draft_email", {"name": "x", "subject": "s", "body": "one"})
        out, err = self.tools.run("draft_email", {"name": "x", "subject": "s", "body": "two"})
        self.assertFalse(err, out)
        self.assertIn("home drafts", out)
        self.assertEqual(calls, [("save", "home", ""), ("save", "home", "home1")])
        d = puffs_tools.parse_draft((self.root / "Drafts/x.md").read_text())
        self.assertEqual((d["account"], d["mail_id"]), ("home", "home1"))
        self.assertIn("work (me@example.org)", self.tools.context())

    def test_moving_a_draft_to_another_account_deletes_the_old_one(self):
        calls = self._fake_accounts()
        self.tools.run("draft_email", {"name": "x", "subject": "s", "body": "one"})
        out, err = self.tools.run("draft_email", {"name": "x", "subject": "s", "body": "two",
                                                  "account": "example.org"})
        self.assertFalse(err, out)
        self.assertEqual(calls[1:], [("save", "work", ""), ("delete", "home", "home1")])
        d = puffs_tools.parse_draft((self.root / "Drafts/x.md").read_text())
        self.assertEqual((d["account"], d["mail_id"]), ("work", "work1"))
        # a later revision without naming an account stays in work
        self.tools.run("draft_email", {"name": "x", "subject": "s", "body": "three"})
        self.assertEqual(calls[-1], ("save", "work", "work1"))

    def test_unknown_or_ambiguous_account_is_an_error(self):
        self._fake_accounts()
        out, err = self.tools.run("draft_email", {"name": "x", "subject": "s", "body": "hello there", "account": "school"})
        self.assertTrue(err)
        self.assertIn("home, work", out)
        out, err = self.tools.run("draft_email", {"name": "x", "subject": "s", "body": "hello there", "account": "example"})
        self.assertTrue(err)

    def test_mail_failure_keeps_the_vault_copy(self):
        self._fake_accounts()

        def boom(*a, **k):
            raise puffs_tools.MailError("Gmail sign-in expired. Run puffs_mail.py login again")
        self.tools.mail.backends["home"].save = boom
        out, err = self.tools.run("draft_email", {"name": "x", "subject": "s", "body": "one"})
        self.assertFalse(err, out)
        self.assertIn("only in the vault", out)
        self.assertIn("sign-in expired", out)
        self.assertTrue((self.root / "Drafts/x.md").exists())

    def test_old_single_fastmail_setting_still_works(self):
        t = puffs_tools.Tools({"vault": str(self.root), "mail_drafts": "fastmail", "fastmail_token": "t" * 20})
        self.assertEqual(list(t.mail.backends), ["fastmail"])
        self.assertIsInstance(t.mail.get("fastmail"), puffs_tools.Fastmail)
        self.assertFalse(self.tools.mail)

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
        fake.Anthropic = lambda **kw: ns(beta=ns(messages=Messages()))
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



class NewEmailNoSearch(unittest.TestCase):
    """Owner, 16 Dec 9:33: "draft an email to my dad..." searched mail for 25 s first, said the draft
    was ready before draft_email ran, and the keychain gave up. A new email goes straight to a draft."""

    def test_prompt(self):
        import puffs_bridge
        p = puffs_bridge.TOOLS_STYLE
        self.assertIn("goes straight to draft_email in this round, with no mail_search first", p)
        self.assertIn("otherwise leave 'to' out and say who it's for", p)
        self.assertIn("Search mail only for a reply or when they refer to an email", p)
        self.assertIn("never say a draft is ready or saved before draft_email has returned", p)
        self.assertNotIn("find the person with mail_search by name", p)

    def test_to_description(self):
        d = next(t for t in puffs_tools.TOOL_DEFS if t["name"] == "draft_email")
        self.assertIn("Never search just to fill this", d["input_schema"]["properties"]["to"]["description"])


class Contacts(unittest.TestCase):
    """Read only, through Puffs Contacts (owner's yes, 21 Dec 2:08 PM). Made-up people only."""

    def run_with(self, answer, query="Robin's address"):
        import puffs_helpers
        seen = []

        def open_contacts(app, q, out):
            seen.append(q)
            Path(out).write_text(answer)
        with patch.object(puffs_helpers, "open_contacts", open_contacts), \
                patch.object(puffs_tools, "CONTACTS_APP", Path(__file__)):
            return puffs_tools.contacts_find(query, wait=1), seen

    def test_a_person_and_their_details(self):
        got, seen = self.run_with("Robin Example\t\t555 0100\tr@example.com\t12 Elm Road, Town\t--04-02\n#end\n")
        self.assertEqual(got, ["Robin Example; phone 555 0100; email r@example.com; address 12 Elm Road, Town; birthday --04-02"])
        self.assertEqual(seen, ["Robin's address"])

    def test_no_permission_no_answer_and_no_query(self):
        with self.assertRaises(puffs_tools.ToolError):
            self.run_with("#denied\n")
        with self.assertRaises(puffs_tools.ToolError):
            self.run_with("")
        self.assertEqual(puffs_tools.contacts_find("   "), [])

    def test_the_launcher_opens_only_its_own_answer_file_with_a_plain_name(self):
        import tempfile
        import puffs_launch
        srv = puffs_launch.Server.__new__(puffs_launch.Server)
        fd, out = tempfile.mkstemp(prefix="puffs-con-", suffix=".txt")
        os.close(fd)
        try:
            ran = []
            with patch.object(puffs_launch, "CONTACTS_APP", Path(__file__)), \
                    patch("subprocess.run", lambda argv, **k: ran.append(argv)):
                for bad in ({"query": "-x", "out": out}, {"query": "a\nb", "out": out}, {"query": "Robin", "out": "/etc/hosts"}):
                    with self.assertRaises(ValueError):
                        srv.open({"what": "contacts", **bad})
                srv.open({"what": "contacts", "query": "Robin", "out": out})
            self.assertEqual(ran[0][-2:], ["--args", "Robin"])
        finally:
            os.unlink(out)


if __name__ == "__main__":
    unittest.main()
