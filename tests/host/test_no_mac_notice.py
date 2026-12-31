"""No standing "can't reach your Mac" notice in Messages; an ask that needs the Mac says so, and only then.

29 Dec 2026, 7:20 AM: remove the Mac disconnected message from Messages, since it's no longer required."""
import ctypes
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
NEEDS_MAC = ("reminders", "notes", "lists", "mail", "calendar", "camera")


def read(n):
    return (FW / n).read_text()


def macro(h, name):
    m = re.search(r"#define " + name + r" \\\n((?:\s*\".*\"\s*\\?\n)+)", h).group(1)
    return "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', m))


class NoNotice(unittest.TestCase):
    def test_messages_says_nothing_by_itself(self):
        for f in ("live_chat.c", "nav.c"):
            s = read(f)
            self.assertNotIn("SOLO_LINE", s)
            self.assertNotIn("Can't reach your Mac", s)
        c = read("live_chat.c")
        self.assertNotIn("s_solo_said", c)      # its state went with it
        self.assertNotIn("live_solo()", c)      # nothing in the call's screen asks whether the Mac is there

    def test_each_no_mac_text_names_them(self):
        h = read("live_tools_logic.h")
        for name in ("LT_HINT", "LT_NO_MAC_TEXT", "LT_CARRY_HINT"):
            t = macro(h, name)
            for w in NEEDS_MAC:
                self.assertIn(w, t.lower(), (name, w))
        self.assertIn("never say it was saved, added, set or sent", macro(h, "LT_HINT"))
        self.assertIn("Only if they ask", macro(h, "LT_HINT"))
        limit = int(re.search(r"#define LT_TEXT_MAX\s+(\d+)", h + read("live_tools.c")).group(1))
        self.assertLess(len(macro(h, "LT_NO_MAC_TEXT")), limit)

    def test_the_voice_is_told_too(self):
        sys.path.insert(0, str(ROOT / "companion"))
        import puffs_live
        t = puffs_live.solo_session()["instructions"]
        for w in NEEDS_MAC:
            self.assertIn(w, puffs_live.SOLO.lower())
        self.assertIn("never say it was saved, added, set or sent", t)

    def test_each_mac_only_ask_is_answered_in_words(self):
        so = pathlib.Path(tempfile.mkdtemp()) / "lt.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-DLIVE_LOGIC_TEST", "-I", str(FW), "-o", str(so)] +
                       [str(FW / f) for f in ("live_tools_logic.c", "vnotes_logic.c")] + ["-lm"], check=True)
        c = ctypes.CDLL(str(so))
        kinds = re.search(r"typedef enum \{([^}]*)\} lt_kind_t;", read("live_tools_logic.h")).group(1)
        names = [re.sub(r"\s*//.*|\s*=.*", "", k).strip() for k in kinds.split(",")]
        only = names.index("LT_MAC_ONLY")
        c.lt_route.argtypes = [ctypes.c_char_p, ctypes.c_bool, ctypes.c_char_p]
        r = ctypes.create_string_buffer(256)
        for w in ("Remind me to water the plants at five", "Set a reminder", "Add milk to the shopping list", "Check my mail",
                  "What's on my calendar?", "What did the cameras see?", "Find my note about the trip"):
            self.assertEqual(c.lt_route(w.encode(), False, r), only, w)

    def test_an_ask_that_never_left_says_not_sent(self):
        t = read("talk.c")
        self.assertIn('#define MAC_UNSENT_MSG  "Not sent: your Mac is asleep or offline."', t)
        self.assertEqual(t.count("MAC_OFFLINE_MSG"), 2)     # its own line, and a Mac that took it all and then went (fail_slow)
        self.assertEqual(t.count("MAC_UNSENT_MSG"), 4)
        self.assertLess(len("Not sent: your Mac is asleep or offline."), 64)   # s_err


if __name__ == "__main__":
    unittest.main()
