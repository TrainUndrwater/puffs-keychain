"""No standing "can't reach your Mac" notice in Messages; an ask that needs the Mac says so, and only then.

29 Dec 2026: remove the Mac disconnected message from Messages, since it's no longer required."""
import ctypes
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
NEEDS_MAC = ("notes", "lists", "mail", "calendar", "camera")


def read(n):
    return (FW / n).read_text()


def macro(h, name):
    m = re.search(r"#define " + name + r" (?:\\\n)?((?:.*\\\n)*.*)\n", h).group(1)
    m = re.sub(r"\bLT_\w+", lambda k: '"' + macro(h, k.group()) + '"', m)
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

    def test_a_reminder_is_puffs_own(self):   # 31 Dec: remind.c, with the Mac or without (test_reminders.py)
        h = read("live_tools_logic.h")
        sys.path.insert(0, str(ROOT / "companion"))
        import puffs_live
        for t in [macro(h, n) for n in ("LT_HINT", "LT_CARRY_HINT")]:
            self.assertEqual(t.count("call reminder, and say one is set or cancelled only if its result says so."), 1, t)
        for t in [macro(h, n) for n in ("LT_HINT", "LT_CARRY_HINT")] + [puffs_live.SOLO]:
            self.assertNotIn("can't set reminders", t)
        self.assertEqual(puffs_live.SOLO.count("set reminders and timers"), 1)
        for n in ("LT_NO_MAC_TEXT", "LT_NO_LOOKUP_TEXT"):
            self.assertNotIn("reminder", macro(h, n).lower())
        so = pathlib.Path(tempfile.mkdtemp()) / "r.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Werror", "-DLIVE_LOGIC_TEST", "-I", str(FW), "-o", str(so)] +
                       [str(FW / f) for f in ("live_tools_logic.c", "vnotes_logic.c", "mynotes_logic.c")] + ["-lm"], check=True)
        c = ctypes.CDLL(str(so))
        c.lt_reminder.restype = ctypes.c_bool
        for w in ("Remind me to water the plants at five", "Set a reminder", "What are my reminders?", "Set a timer for ten minutes",
                  "Set an alarm for seven", "Can you remind us about the bins tomorrow?",
                  "How long is left on the timer?", "Do I have any timers running?"):
            self.assertTrue(c.lt_reminder(w.encode()), w)
        for w in ("Remind me what I said about the boat trip", "Remind me who called", "Check my mail", "Any email reminders from the school?",
                  "What's a kitchen timer?", "Add milk to the shopping list", ""):
            self.assertFalse(c.lt_reminder(w.encode()), w)
        b = ctypes.create_string_buffer(b"so you can't reach their reminders, notes, lists, mail, calendar, contacts or")   # a kit from before
        c.mn_unsay(b)
        self.assertEqual(b.value, b"so you can't reach their mail, calendar, contacts or")
        t = read("live_tools.c")
        self.assertLess(t.index("if (!draw && remind_asks(words)) {"), t.index("mn_wants(words);"))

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
