"""29 Dec 1:32 PM: the test command that takes the made-up music card away deleted Messages' whole screen, and the next
command read it (nav_home -> apply_sheet, freed). What /api/show's commands (nav.c nav_show) may touch, and how."""
import pathlib
import re
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
N = (FW / "nav.c").read_text()
SHOW = N[N.index("static bool show_do(const char *what)\n{"):]
SHOW = SHOW[:SHOW.index("\n}\n")]


class ShowCommands(unittest.TestCase):
    def test_the_card_takes_only_its_row(self):
        self.assertNotIn("row_delete(", SHOW)                     # that is for a bubble's label, two levels down
        self.assertIn("lv_obj_delete(lv_obj_get_parent(c)); regroup();", SHOW)
        self.assertIn("lv_obj_is_valid(s_test_wave_row)", SHOW)   # the made-up voice message: only while it is there
        self.assertEqual(SHOW.count("lv_obj_delete("), 2)         # nothing else is deleted by a test command

    def test_row_delete_gets_labels_only(self):
        args = set(re.findall(r"(?<!void )row_delete\((\w+)", N)) - {"lv_obj_t"}
        self.assertEqual(args, {"s_live", "s_you"})

    def test_every_command_holds_the_display(self):
        own = SHOW[:SHOW.index("    bsp_display_lock(-1);\n    if (!strcmp(what, \"home\"))")]   # after this, one lock covers all
        blocks = re.split(r"\n    (?=if \()", re.sub(r"//[^\n]*", "", own))
        self.assertGreater(len(blocks), 20)
        for b in blocks:
            calls = [m.start() for m in re.finditer(r"\blv_(?!result_t|obj_t|area_t|point_t|indev_t|color_t)\w+\(", b)]
            if calls:
                self.assertIn("bsp_display_lock(-1)", b[:calls[0]], b[:120])


class GivesTheLockBack(unittest.TestCase):
    """29 Dec 2:14 PM: one made-up command returned with the display lock held; the screen hung and Puffs restarted"""
    @staticmethod
    def leaks(src):
        i = src.index("\nstatic bool show_do(const char *what)\n{")
        f = src[i:src.index("\n}\n", i)]
        f = f[f.index("\n    bsp_display_lock(-1);"):]
        out = []
        for m in re.finditer(r"^    if \(.*?\{.*?^    \}$|^    if \([^\n]*return[^\n]*$", f, re.M | re.S):
            for r in re.finditer(r"\breturn\b", m[0]):
                if "bsp_display_unlock()" not in m[0][:r.start()]:
                    out.append(m[0].split("\n")[0].strip())
        return out

    def test_every_command_gives_it_back(self):
        src = (pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()
        self.assertEqual(self.leaks(src), [])
        bad = src.replace("        bsp_display_unlock();\n        int i = atoi(what + 7);\n", "        int i = atoi(what + 7);\n")
        self.assertEqual(len(set(self.leaks(bad))), 1)   # it finds the one that did

    def test_one_exit_puts_it_right(self):
        w = N[N.index("\nbool nav_show(const char *what)\n{"):]
        w = w[:w.index("\n}\n")]
        self.assertLess(w.index("int held = lockwatch_mine();"), w.index("show_do(what)"))
        self.assertLess(w.index("lockwatch_mine() - held"), w.index("while (left-- > 0) bsp_display_unlock();"))


if __name__ == "__main__":
    unittest.main()
