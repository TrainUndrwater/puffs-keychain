"""Owner, 13 Dec 11:11: a mail alert showed a circle with a question mark. Two causes: the bridge
gives a yes/no question from mail the type "question" (companion/puffs_watch.py alert_type), which
the icon drew as "?", and the perf run's made-up alerts used the type "mail", which is no type."""
import ctypes
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WATCH = (ROOT / "firmware/main/watch.c").read_text()


class AlertIcon(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        fn = WATCH[WATCH.index("static const char *alert_icon_kind("):]
        fn = fn[:fn.index("\n}\n") + 3].replace("static ", "", 1)
        cls.tmp = tempfile.TemporaryDirectory()
        src = Path(cls.tmp.name) / "k.c"
        src.write_text("#include <string.h>\n#include <strings.h>\n" + fn)
        lib = Path(cls.tmp.name) / "k.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(lib), str(src)], check=True)
        cls.lib = ctypes.CDLL(str(lib))
        cls.lib.alert_icon_kind.restype = ctypes.c_char_p

    def kind(self, t, s):
        return self.lib.alert_icon_kind(t.encode(), s.encode()).decode()

    def test_mail_questions_are_mail(self):
        for source in ("Mail", "mail", "", "Fastmail", "Gmail"):
            self.assertEqual(self.kind("question", source), "reply", source)   # the envelope
        self.assertEqual(self.kind("reply", "Mail"), "reply")

    def test_other_types_unchanged(self):
        for t in ("invite", "todo", "watch"):
            self.assertEqual(self.kind(t, "Mail"), t)
        self.assertEqual(self.kind("question", "Calendar"), "question")       # a "?" only away from mail

    def test_types_are_the_bridges(self):
        bridge = (ROOT / "companion/puffs_watch.py").read_text()
        body = bridge[bridge.index("def alert_type("):][:900]
        self.assertEqual(set(re.findall(r'return "(\w+)"', body)), {"invite", "watch", "todo", "reply", "question"})
        self.assertIn('static const char *type[] = { "reply", "todo", "invite" };', WATCH)   # the perf seed uses real ones
        self.assertIn("type = alert_icon_kind(type, source);", WATCH)
