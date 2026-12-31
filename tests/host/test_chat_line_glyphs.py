"""Every grey line in a chat is drawn in CHAT_FONT_TIME (inter_semibold_20), which has ASCII and the bullet only
. Each string sent to those lines, literal or macro,
must be made of glyphs that font has."""
import pathlib
import re
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
SRC = {p.name: p.read_text(errors="replace") for p in FW.glob("*.[ch]")}


def font_ranges(name):
    opts = re.search(r"Opts:.*", (FW / f"{name}.c").read_text()).group(0)
    out = []
    for part in ",".join(re.findall(r"-r (\S+)", opts)).split(","):
        a, _, b = part.partition("-")
        out.append((int(a, 16), int(b or a, 16)))
    return out


def c_string(lit):
    return bytes(lit, "utf-8").decode("unicode_escape").encode("latin-1").decode("utf-8")


class ChatLines(unittest.TestCase):
    def test_the_font_is_the_one_checked(self):
        self.assertIn("#define CHAT_FONT_TIME  (&inter_semibold_20)", SRC["nav.c"])

    def test_every_line_has_its_glyphs(self):
        ranges = font_ranges("inter_semibold_20")
        defines = {m.group(1): c_string(m.group(2)) for s in SRC.values()
                   for m in re.finditer(r'#define\s+([A-Z_]+)\s+"((?:[^"\\]|\\.)*)"', s)}
        texts = []
        for name, s in SRC.items():
            for m in re.finditer(r'nav_chat_(?:live_line(?:_locked)?|call_over)\(\s*("(?:[^"\\]|\\.)*"|[A-Z_]+)\s*\)', s):
                a = m.group(1)
                texts.append((name, c_string(a[1:-1]) if a.startswith('"') else defines.get(a, "")))
            texts += [(name, t) for d, t in defines.items() if d.startswith("SOLO_LINE") and f"#define {d} " in s]   # solo_line() picks one
            for m in re.finditer(r'strlcpy\(s_why, "((?:[^"\\]|\\.)*)"', s):   # lines that end a call
                texts.append((name, c_string(m.group(1))))
            for m in re.finditer(r'"%sCall ended (.) %d:%02d"', s):
                texts.append((name, m.group(1)))
        self.assertGreaterEqual(len(texts), 3)   # (27 Dec: the "not saved" line went; 29 Dec: the Mac one)
        for where, t in texts:
            for ch in t:
                self.assertTrue(ch in "\n" or any(a <= ord(ch) <= b for a, b in ranges),
                                f"{where}: {t!r} has {ch!r} (U+{ord(ch):04X}), not in inter_semibold_20")


if __name__ == "__main__":
    unittest.main()
