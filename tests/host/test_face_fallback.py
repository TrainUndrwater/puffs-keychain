"""Home's face at boot when the saved face isn't on the card (27 Dec: faces are hidden and replaced
often, and the built-in default "tansy" has been hidden since 13 Dec): Ollie if it's there, else the
first face by name; the drawn critter only when the card has no face at all."""
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
SP = (FW / "sprites.c").read_text()
ROOT = FW.parents[1]

HARNESS = r'''
#include <stdio.h>
#include "pals_logic.h"
int main(int argc, char **argv)
{
    printf("%d\n", pal_fallback_pick((const char *const *)(argv + 1), argc - 1));
    return 0;
}
'''


def pick(*names):
    with tempfile.TemporaryDirectory() as d:
        c = Path(d) / "t.c"
        c.write_text(HARNESS)
        exe = Path(d) / "t"
        subprocess.run(["cc", "-O1", "-w", "-I", str(FW), str(c), str(FW / "pals_logic.c"), "-lm", "-o", str(exe)], check=True)
        return int(subprocess.run([str(exe), *names], capture_output=True, text=True, check=True).stdout)


class Pick(unittest.TestCase):

    def test_ollie_when_on_the_card(self):
        self.assertEqual(pick("christmas", "dog", "ollie", "pip"), 2)

    def test_first_by_name_without_ollie(self):
        self.assertEqual(pick("pip", "dog", "monster", "christmas"), 3)

    def test_uploader_leftovers_and_hidden_folders_never_count(self):
        self.assertEqual(pick("ollie.old-1", ".trash", "myface.new", "pip"), 3)
        self.assertEqual(pick("ollie.old-1", "a.new"), -1)

    def test_no_face_on_the_card(self):
        self.assertEqual(pick(), -1)


class Boot(unittest.TestCase):

    def body(self):
        a = SP.index("bool sprites_start(lv_obj_t *img)")
        return SP[a:SP.index("\n}\n", a)]

    def test_fallback_before_the_drawn_critter(self):
        b = self.body()
        fb = b.index("pal_fallback_open(&f, path, sizeof(path))")
        self.assertLess(b.index('nvs_get_str(n, "pal", saved, &len)'), fb)   # the saved face first
        self.assertLess(fb, b.index("using the drawn critter"))
        self.assertIn('use_log("pal: %s isn\'t on the card: %s instead", want, s_pal);', b)

    def test_two_freezes_still_skip_the_card(self):
        b = self.body()
        self.assertLess(b.index("if (s_safe_mode >= 2)"), b.index("pal_fallback_open"))

    def test_scan_reads_only_working_faces(self):
        a = SP.index("bool sprites_fallback_pal(char *out, size_t n)")
        f = SP[a:SP.index("\n}\n", a)]
        self.assertIn('opendir("/sdcard/puffs/sprites")', f)
        self.assertIn("!read_hdr(e->d_name, &hd)", f)
        self.assertIn("strchr(e->d_name, '.')", f)
        self.assertIn("closedir(d)", f)


class HidingTheFaceShowing(unittest.TestCase):
    """27 Dec: hiding the face on screen switched home to Moss, hidden itself since: the same pick as boot now."""

    def body(self):
        s = (FW / "sync.c").read_text()
        a = s.index('bool current = !strcmp(name, sprites_pal()) || ')
        return s[a:s.index("\n}\n", a)]

    def test_uses_the_boot_fallback(self):
        b = self.body()
        self.assertIn("if (ok && current && sprites_fallback_pal(next, sizeof(next))) sprites_set_pal(next);", b)
        self.assertNotIn('"moss"', b.lower())
        self.assertIn('use_log("pal: %s hidden while showing: now %s"', b)

    def test_one_scan_shared(self):
        self.assertIn("bool sprites_fallback_pal(char *out, size_t n);", (FW / "sprites.h").read_text())
        a = SP.index("static bool pal_fallback_open(")
        f = SP[a:SP.index("\n}\n", a)]
        self.assertIn("sprites_fallback_pal(s_pal, sizeof(s_pal))", f)
        self.assertEqual(SP.count('opendir("/sdcard/puffs/sprites")'), 1)

    def test_ollie_after_hiding_pip(self):   # the card after the hide: Ollie stays the pick
        self.assertEqual(pick("juniper", "finn", "ollie", "family"), 2)


class Leftovers(unittest.TestCase):
    """27 Dec: hidden faces' special cases went (Moss, Fox, Tansy); nothing visible depended on them."""

    def test_no_moss_or_fox_nudges(self):
        for fn in ("pal_dx", "pal_dy_base"):
            a = SP.index(f"static int {fn}(void)")
            line = SP[a:SP.index("\n", a)]
            self.assertNotIn('"moss"', line)
            self.assertNotIn('"fox"', line)

    def test_built_in_face_empty_boot_uses_fallback(self):
        k = (FW / "Kconfig.projbuild").read_text()
        a = k.index("config PUFFS_SPRITE_SET")
        self.assertIn('default ""', k[a:a + 200])
        b = SP[SP.index("bool sprites_start(lv_obj_t *img)"):]
        # empty: s_pal "" opens no idle.bin, so the saved face, else pal_fallback_open
        self.assertLess(b.index("strlcpy(s_pal, CONFIG_PUFFS_SPRITE_SET"), b.index("pal_fallback_open(&f"))
        self.assertNotIn("PUFFS_SPRITE_SET", (ROOT / "firmware" / "sdkconfig.defaults").read_text())

    def test_word_hints_name_the_faces(self):
        src = (ROOT / "companion" / "puffs_sync.py").read_text()
        a = src.index("WORD_HINTS = (")
        hints = src[a:src.index("HINTS_FILE", a)]
        for w in ("Ollie", "Juniper", "Finn", "Pip"):
            self.assertIn(w, hints)
        for w in ("Moss", "Tansy", "Fox", "Santa", "Flurry", "Zip"):
            self.assertNotIn(w, hints)


if __name__ == "__main__":
    unittest.main()
