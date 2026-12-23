"""Lists in Puffs' bubbles (owner, 22 Dec 12:23 PM: a recipe "should be formatted. It's like here are the ingredients
and here are the steps ... If it's just back-and-forth narrative, we don't need any proper formatting").
chat_fmt_logic.c is compiled and run here; the presence tests check nav.c lays its lines out, live calls get show_text,
and every prompt that makes Messages text carries the rule."""
import ctypes
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "companion"))
read = lambda n: (FW / n).read_text()  # noqa: E731

PLAIN, HEAD, BULLET, NUM = range(4)
DOT = "\u2022"


class Line(ctypes.Structure):
    _fields_ = [("kind", ctypes.c_uint8), ("mark", ctypes.c_char * 5), ("at", ctypes.c_uint16), ("len", ctypes.c_uint16)]


class Parse(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "f.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Wextra", "-Werror", "-o", str(so), str(FW / "chat_fmt_logic.c")],
                       check=True)
        cls.c = ctypes.CDLL(str(so))
        cls.c.cf_parse.restype = ctypes.c_size_t
        cls.c.cf_parse.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.POINTER(Line), ctypes.c_size_t]
        cls.c.cf_structured.restype = ctypes.c_bool
        cls.c.cf_structured.argtypes = [ctypes.POINTER(Line), ctypes.c_size_t]
        cls.c.cf_strip.argtypes = [ctypes.c_char_p]

    def parse(self, text, maxl=24):
        raw = text.encode()
        buf = ctypes.create_string_buffer(len(raw) + maxl + 1)
        lines = (Line * maxl)()
        n = self.c.cf_parse(raw, buf, len(buf), lines, maxl)
        out = [(lines[i].kind, lines[i].mark.decode(), buf.raw[lines[i].at:lines[i].at + lines[i].len].decode()) for i in range(n)]
        return out, self.c.cf_structured(lines, n)

    def strip(self, text):
        b = ctypes.create_string_buffer(text.encode())
        self.c.cf_strip(b)
        return b.value.decode()

    def test_a_recipe(self):
        got, structured = self.parse("Here's a simple ginger cookie recipe.\nIngredients:\n- 2 cups flour\n- 1 egg\n"
                                     "## Steps\n1. Preheat the oven to 350F.\n2. Mix it all.\n10. Bake 10 minutes.")
        self.assertTrue(structured)
        self.assertEqual(got, [(PLAIN, "", "Here's a simple ginger cookie recipe."), (HEAD, "", "Ingredients"),
                               (BULLET, DOT, "2 cups flour"), (BULLET, DOT, "1 egg"), (HEAD, "", "Steps"),
                               (NUM, "1.", "Preheat the oven to 350F."), (NUM, "2.", "Mix it all."), (NUM, "10.", "Bake 10 minutes.")])

    def test_bullets_of_every_kind(self):
        got, _ = self.parse(f"* one\n{DOT} two\n- three")
        self.assertEqual([g[:2] for g in got], [(BULLET, DOT)] * 3)
        self.assertEqual([g[2] for g in got], ["one", "two", "three"])

    def test_a_heading_by_its_place_and_in_bold(self):
        got, _ = self.parse("What you need\n- milk\n**Then**\n1) stir")
        self.assertEqual([(k, t) for k, _, t in got], [(HEAD, "What you need"), (BULLET, "milk"), (HEAD, "Then"), (NUM, "stir")])

    def test_plain_talk_is_unchanged(self):
        text = "Sure! It's 58 degrees and sunny, so no umbrella today. Have fun at the park."
        got, structured = self.parse(text)
        self.assertFalse(structured)
        self.assertEqual(got, [(PLAIN, "", text)])
        self.assertEqual(self.strip(text), text)
        self.assertFalse(self.parse("I counted 3. Then 4.\nThe end.")[1])   # a number mid-line is no list

    def test_stray_markers_go(self):
        got, _ = self.parse("- **2 cups** flour, `sifted`")
        self.assertEqual(got[0][2], "2 cups flour, sifted")
        self.assertEqual(self.strip("## Hi\nThat is **really** good, #1 pick"), "Hi\nThat is really good, #1 pick")

    def test_too_many_lines_go_on_in_the_last(self):
        got, _ = self.parse("\n".join(f"- item {i}" for i in range(6)), maxl=4)
        self.assertEqual(len(got), 4)
        self.assertEqual(got[3][2], "item 3 item 4 item 5")


class Presence(unittest.TestCase):
    def test_nav_lays_the_lines_out(self):
        n = read("nav.c")
        self.assertIn('#include "chat_fmt_logic.h"', n)
        self.assertIn("static void pal_text(lv_obj_t *l, const char *text)", n)
        self.assertIn("pal_text(s_live, buf);", n)                    # Puffs' words as they type out
        self.assertIn("pal_text(bubble(\"\", false), claude);", n)    # and back from the history
        self.assertIn("&inter_semibold_26", n)                         # a heading in semibold
        self.assertIn('"chat_fmt_logic.c"', read("CMakeLists.txt"))

    def test_live_calls_show_lists_with_show_text(self):
        self.assertIn("void nav_chat_live_text(const char *md)", read("nav.c"))
        self.assertIn("live_text()", read("live_chat.c"))
        lt = read("live_tools_logic.h")
        self.assertIn('\\"name\\":\\"show_text\\"', lt)
        self.assertIn("show_text", read("live_tools_logic.c"))
        self.assertIn("LT_SHOW_TEXT_JSON", read("live.c"))
        self.assertIn("type == 'T'", read("live.c"))
        import puffs_live
        import puffs_live_link
        import puffs_live_memory
        self.assertIn("show_text", puffs_live.OPEN_TOOLS)
        self.assertIn("show_text", puffs_live.NOTE_TOOLS)
        self.assertEqual(puffs_live_memory.CallTools.SHOW["name"], "show_text")
        self.assertIn('b"T"', pathlib.Path(puffs_live_link.__file__).read_text())

    def test_puffs_own_tool_is_valid_json(self):
        import json
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "t.c").write_text('#include <stdio.h>\n#include "live_tools_logic.h"\nint main(void) { puts(LT_SHOW_TEXT_JSON); }')
        subprocess.run(["cc", "-I", str(FW), "-o", str(d / "t"), str(d / "t.c")], check=True)
        tool = json.loads(subprocess.run([str(d / "t")], capture_output=True, text=True, check=True).stdout)
        self.assertEqual((tool["name"], tool["parameters"]["required"]), ("show_text", ["markdown"]))

    def test_every_prompt_has_the_rule(self):
        import puffs_bridge
        import puffs_live
        rule = "only when the answer is naturally a list or steps"
        self.assertIn(rule, puffs_bridge.VOICE_STYLE)                  # every push-to-talk brain
        self.assertIn("ordinary back-and-forth", puffs_bridge.VOICE_STYLE)
        self.assertNotIn("No markdown, lists", puffs_bridge.VOICE_STYLE)
        self.assertIn("show_text", puffs_live.LOOKUP)                  # a live call's backend (the Mac on)
        self.assertIn(rule, puffs_live.LOOKUP)
        self.assertIn(rule.replace(" ", " "), read("live_tools_logic.h"))   # and Puffs' own, the Mac off


class NothingReadAloud(unittest.TestCase):
    """What Puffs says never reads out a bullet, a dash, a # or a **; the bubble keeps the list."""

    def test_talk_path(self):
        import puffs_bridge
        say = ("Here's an easy one.\nIngredients:\n- 2 cups flour\n- **1** egg\n## Steps\n1. Preheat the oven.\n"
               "2. Mix it all")
        spoken = puffs_bridge.speakable(say)
        for bad in ("- ", DOT, "#", "*", "dash"):
            self.assertNotIn(bad, spoken)
        self.assertIn("Ingredients: 2 cups flour. 1 egg.", spoken)      # a pause between items
        self.assertIn("Steps. 1. Preheat the oven. 2. Mix it all", spoken)
        shown = puffs_bridge.screen_text(say)
        self.assertIn(f"Ingredients:\n{DOT} 2 cups flour\n{DOT} 1 egg\nSteps\n1. Preheat the oven.\n2. Mix it all", shown)

    def test_a_step_number_never_ends_a_spoken_piece(self):
        import puffs_bridge
        done, rest = puffs_bridge.take_sentences("Mix the dry things first, then the wet ones.\n1. Preheat the oven. "
                                                 "2. Mix. ", min_len=2)
        self.assertTrue(all(not re.search(r"(^|\n)\d+\.$", d) for d in done), done)

    def test_live_calls_speak_a_short_version(self):
        import puffs_live
        self.assertIn("never read the list out", puffs_live.LOOKUP)
        self.assertIn("never read the list out", read("live_tools_logic.h"))


if __name__ == "__main__":
    unittest.main()
