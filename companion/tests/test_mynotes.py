"""The notes' copy for the keychain (puffs_mynotes, 29 Dec). A temp folder; made-up notes only."""
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_mynotes as mn  # noqa: E402

MADE_UP = "a-made-up-word-for-tests"


def opened(key, i, name, data):
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM
    return AESGCM(key).decrypt(bytes.fromhex(name), data, b"%02d" % i).decode()


class Folder(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.dir = Path(t.name) / "Puffs"
        self.dir.mkdir()
        self.outside = Path(t.name) / "Main vault"
        self.outside.mkdir()
        self.said = []
        self.cfg = {"vault": str(self.dir), "folder": "", "token": MADE_UP, "voice_personal": True}
        self.copy = mn.Copy(self.cfg, self.said.append)
        self.put("Lists/Shopping.md", "- [ ] oat milk\n- [ ] marbles\n")
        self.put("Notes/Garden plan.md", "Kim wants tulips by the gate.")

    def put(self, rel, text, when=1_800_000_000):
        p = self.dir / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text)
        os.utime(p, (when, when))
        return p

    def all(self):
        return "".join(opened(self.copy.key, i, *p) for i, p in self.copy.packs.items())

    def look(self):
        self.copy.look()
        return self.copy.stamp


class Notes(Folder):
    def test_what_goes_and_what_stays(self):
        for f in ("Logs/log.md", "App/app.md", "Dev/Build log.md", "drafts/to-kim.md", "Conversations/2027-01-15.md", ".obsidian/x.md", "Notes/.hidden.md"):
            self.put(f, "STAYS")
        self.put("Notes/Conversations/kept.md", "a folder deeper down")
        (self.dir / "Notes/pic.png").write_bytes(b"STAYS")
        self.look()
        self.assertIn("oat milk", self.all())
        self.assertIn("a folder deeper down", self.all())
        self.assertNotIn("STAYS", self.all())

    def test_a_link_out_of_the_folder_is_refused(self):
        (self.outside / "secret.md").write_text("OUTSIDE")
        (self.dir / "Notes/link.md").symlink_to(self.outside / "secret.md")
        (self.dir / "Linked").symlink_to(self.outside)
        self.look()
        self.assertNotIn("OUTSIDE", self.all())

    def test_only_a_changed_notes_pack_is_new(self):
        first = self.look()
        before = dict(self.copy.packs)
        self.assertEqual(self.look(), first)                     # nothing changed: nothing to send
        self.put("Lists/Shopping.md", "- [ ] oat milk\n", when=1_800_000_100)
        self.assertNotEqual(self.look(), first)
        changed = [i for i in before if before[i] != self.copy.packs.get(i)]
        self.assertEqual(changed, [mn.number("Lists/Shopping.md")])
        self.assertNotIn("marbles", self.all())

    def test_a_deleted_or_renamed_note_goes(self):
        self.look()
        (self.dir / "Notes/Garden plan.md").rename(self.dir / "Notes/Yard.md")
        self.look()
        self.assertNotIn("Garden plan", self.all())
        self.assertIn("Notes/Yard.md", self.all())
        (self.dir / "Notes/Yard.md").unlink()
        self.look()
        self.assertNotIn("tulips", self.all())

    def test_a_folder_that_cannot_be_read_never_empties_the_copy(self):
        stamp = self.look()
        with mock.patch.object(mn.os, "walk", side_effect=PermissionError):
            self.copy._look()
        self.assertEqual(self.copy.stamp, stamp)
        self.dir.rename(self.dir.with_name("gone"))
        self.copy._look()
        self.assertEqual(self.copy.stamp, stamp)
        self.assertTrue(self.copy.packs)

    def test_icloud_only_notes_are_waited_for(self):
        with mock.patch.object(mn.puffs_tools, "is_dataless", return_value=True), \
                mock.patch.object(mn.puffs_tools, "fetch_in_background") as fetch:
            self.assertEqual(self.look(), "")
            fetch.assert_called_once()
        self.assertTrue(self.look())

    def test_limits_the_newest_stay(self):
        with mock.patch.object(mn, "TOTAL_MAX", 3000):
            for k in range(10):
                self.put(f"Notes/n{k}.md", f"number{k} " + "x" * 700, when=1_800_001_000 + k)
            self.look()
        self.assertIn("number9", self.all())
        self.assertNotIn("number0", self.all())
        self.assertTrue(all(len(p[1]) <= mn.PACK_MAX + 16 for p in self.copy.packs.values()))
        self.assertIn("didn't fit", self.said[-1])

    def test_erase_and_the_consent(self):
        self.look()
        for more in ({"notes_on_puffs": False}, {"voice_personal": False}):
            self.copy.cfg = {**self.cfg, **more}
            self.assertEqual(self.copy.offer(), "off")
            self.assertEqual(self.copy.get({})[0], 410)
        self.copy.cfg, self.copy.live = self.cfg, False
        self.assertEqual(self.copy.offer(), "off")

    def test_the_answers(self):
        self.assertEqual(self.copy.get({})[0], 503)              # not read yet: "off" or an empty list would erase it
        self.look()
        i = mn.number("Lists/Shopping.md")
        name, data = self.copy.packs[i]
        self.assertEqual(self.copy.get({"pack": [str(i)], "v": [name]})[:2], (200, data))
        for bad in ({"pack": [str(i)], "v": ["0" * 24]}, {"pack": ["x"]}, {"pack": ["99"], "v": [name]}, {"pack": [str(i)]}):
            self.assertEqual(self.copy.get(bad)[0], 404)

    def test_nothing_readable_leaves_and_nothing_is_logged(self):
        self.look()
        blob = b"".join(d for _, d in self.copy.packs.values())
        for w in ("oat milk", "tulips", "Garden", "Shopping", "Kim"):
            self.assertNotIn(w.encode(), blob)
            self.assertNotIn(w, " ".join(self.said))
        self.assertNotEqual(self.copy.key, mn.pack_key(MADE_UP + "2"))


class Asks(Folder):
    """Asked to remember with the Mac off (29 Dec): into Memory.md, and back in the copy at once."""
    def setUp(self):
        super().setUp()
        import puffs_tools
        t = puffs_tools.Tools.__new__(puffs_tools.Tools)
        t.files, t.log_activity = puffs_tools.FileVault(self.dir), lambda *a, **k: None
        self.copy.tools = t

    def give(self, *asks):
        import json
        code, body = self.copy.asks(json.dumps({"asks": [{"do": d, "text": t, "day": y} for d, t, y in asks]}).encode())
        return code, json.loads(body)

    def memory(self):
        return [x for x in (self.dir / "Memory.md").read_text().splitlines() if x.startswith("- ")]

    def test_kept_once_and_in_the_copy_at_once(self):
        self.look()
        code, r = self.give(("remember", "The spare key is with Kim", "2026-12-29"))
        self.assertEqual((code, r["stamp"]), (200, self.copy.stamp))
        self.assertEqual(self.memory(), ["- The spare key is with Kim (2026-12-29)"])
        self.assertIn("spare key", opened(self.copy.key, mn.number("Memory.md"), *self.copy.packs[mn.number("Memory.md")]))
        self.assertEqual(self.give(("remember", "the spare key is with kim", "2026-12-30"))[0], 200)
        self.assertEqual(len(self.memory()), 1)

    def test_forget_takes_the_whole_line_only(self):
        self.put("Memory.md", "# Memory\n\n- Dog is named Biscuit. (2026-12-01)\n- Dog is old (2026-12-02)\n")
        self.give(("forget", "dog is named biscuit", ""), ("forget", "Dog", ""), ("remember", "Cat is named Pip", "nonsense"))
        self.assertEqual(self.memory()[0], "- Dog is old (2026-12-02)")
        self.assertRegex(self.memory()[1], r"^- Cat is named Pip \(\d{4}-\d\d-\d\d\)$")

    def test_no_secrets_and_no_nonsense(self):
        self.assertEqual(self.give(("remember", "The wifi password is hello", ""))[0], 200)
        self.assertFalse((self.dir / "Memory.md").exists())
        for bad in (b"", b"[]", b'{"asks": 3}', b'{"asks": [{"do": "erase", "text": "x"}]}', b'{"asks": [{"do": "forget", "text": 3}]}'):
            self.assertEqual(self.copy.asks(bad)[0], 400)
        self.assertEqual(self.give(*[("remember", str(i), "") for i in range(25)])[0], 400)

    def test_lines_written_in_by_hand_stay(self):
        (self.dir / "Memory.md").write_text("# Memory\n\nMy own words\n\n## Bikes\n- Kim's bike is blue\n* and a star line\n" + "".join(f"- n{i}\n" for i in range(250)))
        before = (self.dir / "Memory.md").read_text().splitlines()
        self.give(("remember", "The spare key is with Kim", "2026-12-29"), ("forget", "Kim's bike is blue", ""))
        after = (self.dir / "Memory.md").read_text().splitlines()
        self.assertEqual(after, [x for x in before if x != "- Kim's bike is blue"] + ["- The spare key is with Kim (2026-12-29)"])
        self.assertFalse([p for p in self.dir.iterdir() if p.name.endswith(".part")])

    def test_a_file_that_cannot_be_read_is_never_written_over(self):
        self.put("Memory.md", "- Dog is named Biscuit\n")
        with mock.patch.object(Path, "read_text", side_effect=PermissionError):
            self.assertEqual(self.give(("remember", "Cat is named Pip", ""))[0], 503)
        self.assertEqual(self.memory(), ["- Dog is named Biscuit"])

    def test_taken_with_the_copy_off_and_first_in_a_full_one(self):
        self.cfg["notes_on_puffs"] = False
        self.assertEqual(self.give(("remember", "Cat is named Pip", "")), (200, {"stamp": "off"}))
        self.assertEqual(len(self.memory()), 1)
        self.cfg["notes_on_puffs"] = True
        os.utime(self.dir / "Memory.md", (1, 1))
        with mock.patch.object(mn, "NOTES_MAX", 1):
            self.look()
        self.assertIn("Pip", self.all())
        self.assertNotIn("oat milk", self.all())

    def test_only_the_keychain_at_home_may_ask(self):
        src = (Path(mn.__file__).parent / "puffs_bridge.py").read_text()
        part = src[src.index('if self.path == "/mynotes/asks":'):]
        self.assertLess(part.index("if not self._sealed_home():"), part.index("mynotes.asks("))

    def test_through_the_mac_the_words_show_when_they_asked(self):
        import puffs_live_memory as lm
        for t, want in (("Please remember that the key is with Kim", True), ("Don\u2019t forget the bins go out Monday", True), ("What a day", False)):
            self.assertEqual(bool(lm.KEEP.search(t)), want, t)
        tools = mock.Mock(ACTION_TOOLS=("remember",), last_draft=None, music_card=None)
        for asked in (True, False):
            told = []
            tools.run.return_value = ("Remembered.", False)
            call = lm.CallTools(tools, mock.Mock(cameras=None, eid=""), {}, tell=lambda **k: told.append(k))
            call.keep_asked = asked
            call.run("remember", {"fact": "The key is with Kim"})
            self.assertEqual({"saved": "Remembered: The key is with Kim"} in told, asked)
            self.assertIn({"added": True}, told)

    def test_no_words_logged(self):
        self.give(("remember", "Zanzibar in May", ""))
        self.assertNotIn("Zanzibar", " ".join(self.said))

    # ---- onto a list or a note (31 Dec)
    def add(self, *adds):
        import json
        code, body = self.copy.asks(json.dumps({"asks": [{"do": d, "id": f"{i:016x}", "to": t, "add": a} for d, i, t, a in adds]}).encode())
        return code, json.loads(body)

    def with_lists(self):
        self.copy.tools.vault, self.copy.tools.actions = self.copy.tools.files, None
        self.read = lambda rel: (self.dir / rel).read_text()

    def test_added_once_through_the_macs_own_way(self):
        self.with_lists()
        self.look()
        adds = (("list", 1, "Shopping", ["milk", "eggs"]), ("list", 2, "Camp Food", ["beans"]), ("note", 3, "Notes/Garden plan.md", ["Water it", "on Mondays"]))
        for _ in range(3):                                       # its answer lost, and sent again
            code, r = self.add(*adds)
            self.assertEqual((code, r["stamp"]), (200, self.copy.stamp))
        self.assertEqual(self.read("Lists/Shopping.md"), "- [ ] oat milk\n- [ ] marbles\n- [ ] milk\n- [ ] eggs\n")
        self.assertEqual(self.read("Lists/Camp Food.md"), "# Camp Food\n\n- [ ] beans\n")
        self.assertEqual(self.read("Notes/Garden plan.md"), "Kim wants tulips by the gate.\nWater it\non Mondays\n")
        self.assertIn("beans", self.all())                       # in the copy at once
        self.assertNotIn("puffs-added", self.all())
        self.add(("list", 4, "Shopping", ["milk"]))              # asked for again is another one
        self.assertEqual(self.read("Lists/Shopping.md").count("- [ ] milk"), 2)
        fresh = mn.Copy(self.cfg, self.said.append, tools=self.copy.tools)   # the bridge was restarted
        self.copy = fresh
        self.assertEqual(self.add(*adds)[0], 200)
        self.assertEqual(self.read("Lists/Shopping.md").count("- [ ] eggs"), 1)
        self.assertNotIn("milk", self.read(mn.TAKEN) + " ".join(self.said))
        self.assertIsNone(getattr(self.copy.tools, "saved_where", None))     # no tick in the next talk

    def test_a_stop_between_the_write_and_its_id(self):
        self.with_lists()
        import puffs_tools
        write = puffs_tools.FileVault.append
        for wrote in (True, False):
            def stops(vault, rel, text):
                if wrote:
                    write(vault, rel, text)
                raise puffs_tools.ToolError("Obsidian isn't answering")
            one = ("list", 10 + wrote, "Shopping", [f"jam {wrote}"])
            with mock.patch.object(puffs_tools.FileVault, "append", stops):
                self.assertEqual(self.add(one)[0], 503)
            self.assertEqual(self.add(one)[0], 200)
            self.assertEqual(self.read("Lists/Shopping.md").count(f"jam {wrote}"), 1)

    def test_what_cannot_be_read_waits(self):
        self.with_lists()
        with mock.patch.object(mn.puffs_tools, "is_dataless", return_value=True), mock.patch.object(mn.puffs_tools, "fetch_in_background"):
            self.assertEqual(self.add(("list", 1, "Shopping", ["milk"]))[0], 503)
        self.assertNotIn("- [ ] milk", self.read("Lists/Shopping.md"))
        for bad in (("list", 1, "Shopping", []), ("list", 1, "Shopping", [3]), ("note", 1, "../out.md", ["x"]), ("note", 1, "", ["x"]), ("drop", 1, "Shopping", ["x"])):
            self.assertEqual(self.add(bad)[0], 400, bad)
        self.assertFalse((self.dir.parent / "out.md").exists())

    def test_the_ids_kept_are_bounded(self):
        self.with_lists()
        import json
        with mock.patch.object(mn.puffs_tools.Tools, "TAKEN_MAX", 30):
            for i in range(40):
                self.add(("list", i, "Shopping", [f"n{i}"]))
        self.assertEqual(len(json.loads(self.read(mn.TAKEN))), 30)
        self.assertEqual(self.read("Lists/Shopping.md").count("n39"), 1)


if __name__ == "__main__":
    unittest.main()
