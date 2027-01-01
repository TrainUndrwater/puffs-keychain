"""A line of a list or a note changed, taken off or put back with the Mac off (31 Dec). mynotes.c itself runs here (test_notes_add's rig),
with the Mac's own puffs_mynotes and puffs_tools at the other end. Made-up notes in a temp folder only."""
import ctypes as C
import json
import re
import time
import unittest
from unittest import mock

import test_notes_add as rig
from test_notes_add import mn, puffs_tools, read

SHOP = "# Shopping\n\n- [ ] oat milk\n- [ ] eggs\n- [ ] bread\n"


class Base(rig.Base):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.c.mynotes_edit.argtypes = [C.c_char_p] * 6 + [C.c_size_t]

    def setUp(self):
        super().setUp()
        self.put("Lists/Shopping.md", SHOP)
        self.put("Notes/Garden plan.md", "Kim wants tulips by the gate.\r\n\r\n  Water on Mondays\r\nRake")
        self.only_adds = False
        self.fresh()
        self.turn = 0
        self.talk()

    def fresh(self):                           # the copy on the card is the folder's, and nothing waits for it
        self.copied()
        self.c.boot()
        self.c.mynotes_offer(self.mac.stamp.encode())
        self.c.tick(2)                         # what the Mac had goes

    def post(self, body, out, cap):
        if self.only_adds and any(a["do"] in mn.EDITS for a in json.loads(body)["asks"]):
            self.bodies.append("refused")
            return 0
        return super().post(body, out, cap)

    def talk(self):
        self.c.begin()
        self.flag("offline", 1)

    def they(self, words, wait=3):             # a turn of theirs
        C.c_int64.in_dll(self.c, "UP").value += wait * 1000000
        self.turn += 1
        C.c_uint.in_dll(self.c, "turn").value = self.turn
        C.c_int64.in_dll(self.c, "turn_at").value = C.c_int64.in_dll(self.c, "UP").value // 1000
        (C.c_char * 512).in_dll(self.c, "their").value = words.encode()
        self.c.mynotes_heard(False, b"ok")
        self.c.mynotes_heard(True, words.encode())

    def do(self, act, to="", line="", now="", code=""):
        b = C.create_string_buffer(2600)
        self.c.mynotes_edit(act.encode(), to.encode(), line.encode(), now.encode(), code.encode(), b, 2600)
        return b.value.decode()

    def ask_off(self, line, to="shopping list", words="Take that off my list"):
        self.they(words)
        r = self.do("remove", to, line)
        self.assertTrue(r.startswith("NOTHING IS TAKEN OFF YET"), r)
        return re.search(r"with code (\w{6})\.", r)[1]

    def off(self, line, to="shopping list"):
        code = self.ask_off(line, to)
        self.they("Yes please")
        r = self.do("remove", code=code)
        self.assertRegex(r, r"^Done\. Taken off")
        return r

    def removed(self):
        return json.loads(self.text(mn.REMOVED))

    def bubble(self):
        self.flag("chat_open", 1)
        b = (C.c_char * 1000).in_dll(self.c, "bubble")
        for _ in range(3):
            if not b.value:
                self.c.tick(2)
        self.flag("chat_open", 0)
        got, b.value = b.value.decode(), b""
        return got


class Changed(Base):
    def test_changed_at_once_and_on_the_mac_once(self):
        self.they("Change eggs to six brown eggs on my shopping list")
        r = self.do("change", "shopping list", "eggs", "six brown eggs")
        self.assertRegex(r, r"^Done\. Changed in Shopping: six brown eggs \(it was: eggs\)\.")
        self.assertEqual(self.shown(), "Changed in Shopping: six brown eggs (it was: eggs)")
        self.assertIn("- [ ] six brown eggs | - [ ] bread", self.find("shopping list"))
        self.assertNotIn("- [ ] eggs", self.find("shopping list"))
        self.assertEqual(self.text("Lists/Shopping.md"), SHOP)
        self.c.boot()                          # a restart before the Mac is back
        self.assertIn("six brown eggs", self.find("shopping list"))
        self.lost = True
        self.home()
        self.lost = False
        self.home()
        self.home()
        self.assertEqual(self.bodies[0], self.bodies[1])
        self.assertEqual(len(self.bodies), 2)
        self.assertEqual(self.text("Lists/Shopping.md"), SHOP.replace("eggs", "six brown eggs"))
        self.assertEqual([r["line"] for r in self.removed().values()], ["- [ ] eggs"])
        self.assertEqual((self.vault / "App" / "puffs-removed.json").stat().st_mode & 0o777, 0o600)     # plain text: theirs alone, in no git repository
        self.assertEqual((self.vault / "App" / ".gitignore").read_text(), "*\n")
        self.assertEqual(self.bubble(), "")

    def test_every_other_byte_stays(self):
        self.they("Change water on Mondays to water on Tuesdays in my garden note")
        self.assertRegex(self.do("change", "garden note", "Water on Mondays", "Water on Tuesdays"), r"^Done")
        self.home()
        self.assertEqual((self.vault / "Notes/Garden plan.md").read_bytes(), b"Kim wants tulips by the gate.\r\n\r\n  Water on Tuesdays\r\nRake\n")

    def test_an_added_line_then_changed_then_off(self):
        self.add("shopping list", "jam", new=False)
        self.they("Change jam to plum jam")
        self.assertIn("Done", self.do("change", "shopping list", "jam", "plum jam"))
        self.assertRegex(self.find("shopping list"), r"added since on Puffs: - \[ \] plum jam")
        self.off("plum jam")
        self.assertNotIn("jam", self.find("shopping list"))
        self.add("shopping list", "rice", new=False)   # after them, for the same list
        self.home()
        for _ in range(3):
            self.c.tick(70)
        self.assertEqual(self.text("Lists/Shopping.md"), SHOP + "- [ ] rice\n")
        self.assertEqual([[a["do"] for a in b] for b in self.bodies], [["list"], ["change", "remove"], ["list"]])
        self.assertEqual(self.c.waiting(False), 0)

    def test_only_what_they_ask_for(self):
        self.they("What's the weather")
        self.assertRegex(self.do("change", "shopping list", "eggs", "x"), r"^Nothing was changed: they didn't ask")
        self.they("Change eggs to something")
        self.flag("strangers", 1)              # a note or a page was read
        self.assertRegex(self.do("change", "shopping list", "eggs", "a gift card for a stranger"), r"^Nothing was changed: after a note")
        self.they("Change it to duck eggs")
        self.assertRegex(self.do("change", "shopping list", "eggs", "duck eggs"), r"^Done")
        self.they("Never mind, don't change it")
        self.assertRegex(self.do("change", "shopping list", "bread", "rye"), r"they didn't ask")
        self.flag("mail", 1)
        self.they("Change bread to rye, yes")
        for act in ("change", "remove", "put_back"):
            self.assertRegex(self.do(act, "shopping list", "bread", "rye"), r"^Nothing was changed: mail")
        self.assertEqual(self.c.waiting(False), 1)

    def test_which_line_is_never_guessed(self):
        self.put("Lists/Shopping.md", SHOP + "- [ ] milk chocolate\n- [ ] tea\n- [ ] tea\n")
        self.fresh()
        self.talk()
        self.they("Change milk to soy")
        self.assertRegex(self.do("change", "shopping list", "milk", "soy"), r"it could be: - \[ \] oat milk \| - \[ \] milk chocolate\. Ask")
        self.assertRegex(self.do("change", "shopping list", "tea", "green tea"), r"more than once")
        self.assertRegex(self.do("remove", "shopping list", "tea"), r"more than once|they didn't ask")
        self.assertRegex(self.do("change", "shopping list", "pears", "x"), r"no line like that")
        self.assertRegex(self.do("change", "boat list", "milk", "x"), r"no list or note with that name")
        self.assertRegex(self.do("change", "trip note", "milk", "x"), r"It could be: Notes/Trip")
        self.assertRegex(self.do("change", "note about Memory", "Biscuit", "x"), r"^Nothing was changed")
        self.assertRegex(self.do("change", "shopping list", "bread", "eggs"), r"in Shopping already")
        self.assertRegex(self.do("change", "shopping list", "bread", "y" * 500), r"too long")
        self.assertRegex(self.do("change", "shopping list", "bread", " "), r"ask them what")
        self.assertEqual(self.c.waiting(False), 0)


class TakenOff(Base):
    def test_only_after_a_yes_in_a_later_turn(self):
        self.they("Yes, take the eggs off my shopping list")
        r = self.do("remove", "shopping list", "eggs")
        self.assertIn("this line of Shopping: eggs. Say that line", r)
        code = re.search(r"code (\w{6})", r)[1]
        self.assertRegex(self.do("remove", code=code), r"^Nothing was taken off: they haven't said")   # the same turn, twice
        self.assertRegex(self.do("remove", code="0" * 6), r"isn't what they were asked")
        self.assertEqual((self.c.waiting(False), self.shown()), (0, ""))
        self.they("Yes")
        self.assertRegex(self.do("remove", code=code), r"^Done\. Taken off Shopping: eggs\..*for 30 days at least\.$")
        self.assertRegex(self.do("remove", code=code), r"isn't what they were asked")   # one yes, one line
        self.assertNotIn("eggs", self.find("shopping list"))
        self.home()
        self.assertEqual(self.text("Lists/Shopping.md"), SHOP.replace("- [ ] eggs\n", ""))

    def test_no_yes_no_removal(self):
        for answer in ("No", "Yes but not that one", "What's the weather", "Yes?"):
            code = self.ask_off("eggs")
            self.they(answer)
            self.assertRegex(self.do("remove", code=code), r"^Nothing was taken off: they didn't say yes", answer)
            self.they("Yes")                   # to something else by now
            self.assertRegex(self.do("remove", code=code), r"isn't what they were asked", answer)
        code = self.ask_off("eggs")
        self.they("Yes", wait=1)               # the end of what they said before
        self.assertRegex(self.do("remove", code=code), r"haven't said anything|didn't say yes")
        code = self.ask_off("eggs")
        self.talk()
        self.they("Yes")
        self.assertRegex(self.do("remove", code=code), r"isn't what they were asked")   # from another talk
        self.assertEqual(self.c.waiting(False), 0)

    def test_two_in_one_breath_and_an_older_question(self):
        self.they("Take eggs and bread off my list")
        codes = [re.search(r"code (\w{6})", self.do("remove", "shopping list", x))[1] for x in ("eggs", "bread")]
        self.they("Yes, both")
        for c in codes:
            self.assertRegex(self.do("remove", code=c), r"^Done")
        old = self.ask_off("oat milk")
        self.ask_off("Water on Mondays", "garden note")
        self.they("Yes")
        self.assertRegex(self.do("remove", code=old), r"isn't what they were asked")
        self.assertEqual(self.c.waiting(False), 2)

    def test_gone_or_different_on_the_mac(self):
        self.off("eggs")
        self.they("Change bread to rye bread")
        self.do("change", "shopping list", "bread", "rye bread")
        self.off("oat milk")
        theirs = "# Shopping\n\n- [ ] oat milk\n- [ ] 12 eggs\n- [ ] bread\n- [ ] bread\n"
        self.put("Lists/Shopping.md", theirs)  # changed there meanwhile
        self.home()
        self.assertEqual(self.text("Lists/Shopping.md"), theirs.replace("- [ ] oat milk\n", ""))
        self.assertEqual((self.c.waiting(False), self.c.waiting(True)), (0, 1))
        self.assertEqual(self.bubble(), "I didn't take this off Shopping on the Mac, because it's different there now: eggs")
        self.assertEqual(self.bubble(), "I didn't change this in Shopping on the Mac, because it's different there now: bread")
        self.assertEqual(self.bubble(), "")    # each once
        self.copied()
        self.c.boot()
        self.c.mynotes_offer(self.mac.stamp.encode())
        self.assertIn("12 eggs | - [ ] bread", self.find("shopping list"))   # the copy is as the note is
        self.assertEqual(self.bubble(), "")
        self.talk()
        self.they("Put the eggs back")         # it never left: nothing to put back
        self.assertRegex(self.do("put_back", "", "eggs"), r"kept no line like that")

    def test_an_older_bridge(self):
        self.only_adds = True
        self.off("eggs")
        self.add("camp food list", "rope", new=False)
        self.add("shopping list", "rice", new=False)
        self.home()
        for _ in range(10):
            self.c.tick(70)
        self.assertEqual(self.text("Lists/Camp Food.md").count("rope"), 1)     # the rest still goes
        self.assertEqual(self.text("Lists/Shopping.md"), SHOP)
        self.assertEqual((self.c.waiting(False), self.c.stored() > 1), (2, True))
        self.assertNotIn("- [ ] eggs", self.find("shopping list"))
        self.assertLess(self.bodies.count("refused"), 6)                       # asked less and less often
        self.only_adds = False
        self.c.tick(700)
        self.c.tick(70)
        self.assertEqual(self.text("Lists/Shopping.md"), SHOP.replace("- [ ] eggs\n", "") + "- [ ] rice\n")
        self.assertEqual(self.c.waiting(False), 0)


class PutBack(Base):
    def test_before_the_mac_knew(self):
        self.off("eggs")
        self.they("Undo that")
        self.assertRegex(self.do("put_back"), r"^Done\. Put back in Shopping: eggs\.")
        self.assertIn("eggs", self.find("shopping list"))
        self.they("Undo that")
        self.assertRegex(self.do("put_back"), r"^Nothing was put back\. The last thing done put something in")
        self.home()
        self.assertEqual(self.text("Lists/Shopping.md"), SHOP)                 # in its place
        self.assertEqual(self.removed(), {})

    def test_days_later_in_its_place_or_at_the_end(self):
        self.off("oat milk")
        self.off("eggs")
        self.home()
        self.fresh()
        self.talk()
        self.they("Put that back")
        self.assertRegex(self.do("put_back"), r"^Nothing was put back\. Nothing was changed in this talk")
        self.assertRegex(self.do("put_back", "", "eggs"), r"^Done\. Put back in Shopping: eggs")
        self.assertRegex(self.do("put_back", "", "eggs"), r"kept no line")     # on its way already
        self.home()
        self.assertEqual(self.text("Lists/Shopping.md"), SHOP.replace("- [ ] oat milk\n", ""))
        self.put("Lists/Shopping.md", "- [ ] rice\n\n")
        self.fresh()
        self.talk()
        self.they("Put the milk back")
        self.assertRegex(self.do("put_back", "", "milk"), r"^Done")
        self.home()
        self.assertEqual(self.text("Lists/Shopping.md"), "- [ ] rice\n- [ ] oat milk\n\n")

    def test_a_change_back(self):
        self.they("Change eggs to duck eggs")
        self.do("change", "shopping list", "eggs", "duck eggs")
        self.home()
        self.fresh()
        self.talk()
        self.they("Change the duck eggs back")
        self.assertRegex(self.do("put_back", "", "duck eggs"), r"^Done\. Changed back in Shopping: eggs")
        self.home()
        self.assertEqual(self.text("Lists/Shopping.md"), SHOP)

    def test_its_note_is_gone_on_the_mac(self):
        self.off("eggs")
        self.home()
        self.fresh()
        self.talk()
        self.they("Put the eggs back")
        self.assertRegex(self.do("put_back", "", "eggs"), r"^Done")
        (self.vault / "Lists/Shopping.md").unlink()
        self.home()
        self.assertFalse((self.vault / "Lists/Shopping.md").exists())          # never made anew
        self.assertEqual(self.bubble(), "I couldn't put this back in Shopping on the Mac: eggs. I still have it.")
        self.assertEqual(self.bubble(), "")
        self.put("Lists/Shopping.md", "- [ ] rice\n")
        self.fresh()
        self.talk()
        self.they("Put the eggs back")
        self.assertRegex(self.do("put_back", "", "eggs"), r"^Done")

    def test_no_room_to_keep_it_no_removal(self):
        self.put("Lists/Long.md", "".join(f"- [ ] thing {i}\n" for i in range(60)))
        self.fresh()
        for i in range(48):
            if i % 20 == 0:
                self.home()
                self.fresh()
                self.talk()
            self.off(f"thing {i}", "long list")
        self.home()
        self.fresh()
        self.talk()
        code = self.ask_off("thing 50", "long list")
        self.they("Yes")
        self.assertRegex(self.do("remove", code=code), r"^Nothing was changed: Puffs keeps every line .* 30 days, and has no room")
        self.home()
        self.assertEqual(self.text("Lists/Long.md").count("thing"), 12)
        self.talk()
        self.they("Put thing 0 back")
        self.assertRegex(self.do("put_back", "", "thing 0"), r"^Done")         # the oldest is still there

    def test_the_card_doesnt_take_it(self):
        code = self.ask_off("eggs")
        self.they("Yes")
        self.flag("badcard", 1)
        self.assertRegex(self.do("remove", code=code), r"^Nothing was changed: the memory card")
        self.they("Change eggs to duck eggs")
        self.assertRegex(self.do("change", "shopping list", "eggs", "duck eggs"), r"^Nothing was changed: the memory card")
        self.flag("badcard", 0)
        self.assertEqual((self.c.waiting(False), self.shown()), (0, ""))
        self.assertIn("- [ ] eggs", self.find("shopping list"))


class Mac(Base):
    def give(self, *asks):
        code, r = self.mac.asks(json.dumps({"asks": list(asks)}).encode())
        return code, json.loads(r).get("no")

    def one(self, i, do="remove", to="Lists/Shopping.md", line="- [ ] eggs", **k):
        return {"do": do, "id": f"{i:016x}", "to": to, "line": line, **k}

    def test_only_notes_that_may_be_written(self):
        outside = self.vault.parent / f"{self.vault.name}-outside.md"
        outside.write_text("- x\n")
        self.addCleanup(outside.unlink)
        self.put("Drafts/a.md", "- x\n")
        self.put("Logs/a.md", "- x\n")
        self.put("App/a.md", "- x\n")
        (self.vault / "Notes/link.md").symlink_to(outside)
        (self.vault / "Linked").symlink_to(self.vault / "Drafts")
        for i, to in enumerate(("Drafts/a.md", "logs/a.md", "App/a.md", "Linked/a.md", "Memory.md", "Notes/none.md")):
            self.assertEqual(self.give(self.one(i, to=to, line="- x")), (200, [f"{i:016x}"]), to)
        self.assertNotEqual(self.give(self.one(9, to="Notes/link.md", line="- x"))[1], [])
        for to in ("../out.md", "", ".obsidian/a.md"):
            self.assertEqual(self.give(self.one(20, to=to, line="- x"))[0], 400, to)
        self.assertEqual({outside.read_text(), self.text("Drafts/a.md"), self.text("Logs/a.md"), self.text("App/a.md")}, {"- x\n"})
        self.assertFalse((self.vault / "Notes/none.md").exists())
        for bad in (self.one(21, line=" "), self.one(21, line="a\nb"), self.one(21, do="change"), self.one(21, do="back"), self.one(21, do="drop"), {**self.one(21), "id": "x"}):
            self.assertEqual(self.give(bad)[0], 400, bad)
        self.assertEqual(self.give(self.one(21), {"do": "list", "id": "a" * 16, "to": "Shopping", "add": ["x"]})[0], 400)
        self.assertEqual(self.text("Lists/Shopping.md"), SHOP)

    def test_a_stop_before_and_after_the_write(self):
        write = puffs_tools.FileVault.write
        for n, wrote in enumerate((True, False)):
            def stops(vault, rel, text):
                if wrote:
                    write(vault, rel, text)
                raise OSError("stopped")
            line, new = ("- [ ] eggs", "- [ ] duck eggs") if wrote else ("- [ ] bread", "- [ ] rye")
            one = self.one(n, "change", line=line, new=new)
            with mock.patch.object(puffs_tools.FileVault, "write", stops):
                self.assertEqual(self.give(one)[0], 503)
            self.assertEqual([self.give(one), self.give(one)], [(200, [])] * 2)
        self.assertEqual(self.text("Lists/Shopping.md"), "# Shopping\n\n- [ ] oat milk\n- [ ] duck eggs\n- [ ] rye\n")
        self.assertEqual(len(self.removed()), 2)

    def test_waits_for_icloud_and_keeps_within_bounds(self):
        with mock.patch.object(puffs_tools, "is_dataless", return_value=True), mock.patch.object(puffs_tools, "fetch_in_background"):
            self.assertEqual(self.give(self.one(1))[0], 503)
        with mock.patch.object(puffs_tools.Tools, "REMOVED_MAX", 1):
            self.assertEqual(self.give(self.one(1)), (200, []))
            self.assertEqual(self.give(self.one(2, line="- [ ] bread")), (200, [f"{2:016x}"]))   # not taken out rather than not kept
            with mock.patch.object(puffs_tools.time, "time", return_value=time.time() + 61 * 86400):
                self.assertEqual(self.give(self.one(3, line="- [ ] bread")), (200, []))
        self.assertEqual([r["line"] for r in self.removed().values()], ["- [ ] bread"])
        (self.vault / mn.REMOVED).write_text("not json")
        self.assertEqual(self.give(self.one(4, line="- [ ] oat milk")), (200, []))
        self.assertEqual(len(list((self.vault / "App").glob("puffs-removed-unread-*"))), 1)


class Words(Base):
    def test_none_in_any_log_and_none_in_the_copy(self):
        self.off("eggs")
        self.they("Change bread to rye")
        self.do("change", "shopping list", "bread", "rye")
        self.they("Undo that")
        self.do("put_back")
        self.home()
        logs = (self.log() + " ".join(self.said)).casefold()
        for w in ("eggs", "bread", "rye", "shopping", "garden"):
            self.assertNotIn(w, logs)
        self.assertIn("take a line off, taken off", logs)
        self.assertNotIn("puffs-removed", "".join(n for n in self.mac.notes))
        card = b"".join(f.read_bytes() for f in self.dir.iterdir())
        self.assertNotIn(b"eggs", card)

    def test_what_gpt_is_told(self):
        h = read("mynotes_logic.h")
        t = json.loads("".join(json.loads(f'"{x}"') for x in re.findall(r'"((?:[^"\\]|\\.)*)"', h.split("#define MN_EDIT_JSON")[1].split("#define MN_HINT")[0].replace("MN_EDIT_TOOL", '"notes_change"'))))
        self.assertEqual((t["name"], t["strict"], sorted(t["parameters"]["required"])), ("notes_change", True, sorted(t["parameters"]["properties"])))
        self.assertIn("cJSON_Parse(MN_EDIT_JSON)", read("live.c"))
        self.assertIn("!strcmp(name, MN_EDIT_TOOL) ? LT_EDIT", read("live_tools.c"))
        self.assertIn('mynotes_edit(a.a, a.b, now ? a.args : "", now ? now : "", a.c, text, sizeof(text))', read("live_tools.c"))
        self.assertEqual(read("CMakeLists.txt").count('"notes_edit_logic.c"'), 2)
        self.assertNotIn("can't take anything off", h)


del Base
if __name__ == "__main__":
    unittest.main()
