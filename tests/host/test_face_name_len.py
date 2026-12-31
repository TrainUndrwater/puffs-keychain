"""29 Dec: "mango-skateboard" is 16 letters, and Puffs kept the chosen face's name in 16 bytes (15 and an end): it would
have been cut short and never found on the card. Every place that keeps a face's folder name holds what Faces lists (23)."""
import pathlib
import re
import unittest

M = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class Names(unittest.TestCase):
    def test_every_copy_holds_a_listed_name(self):
        listed = int(re.search(r"char PAL_DIR\[PALS_MAX\]\[(\d+)\]", (M / "nav.c").read_text())[1])
        self.assertGreater(listed, len("mango-skateboard"))
        seen = 0
        for f in [M / n for n in ("sprites.c", "voicechat_pal.c", "voicechat_face.c", "voicechat.c", "home_watch.c", "sync.c", "nav.c")]:
            for name, size in re.findall(r"\bchar (?:[^;\n]*, )?(\w*pal\w*|s_placed|saved)\[(\d+)\]", f.read_text()):
                seen += 1
                self.assertGreaterEqual(int(size), listed, f"{f.name}: {name}[{size}]")
        self.assertGreater(seen, 6)


if __name__ == "__main__":
    unittest.main()
