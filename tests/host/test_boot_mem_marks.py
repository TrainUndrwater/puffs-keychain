"""28 Dec (boot-lean 6): a mem mark after each piece nav_init builds, so the next boot's battery.log itemizes what each
one holds (mem_mark writes battery.log lines while booting)."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
NAV = (FW / "nav.c").read_text()
MAIN = (FW / "main.c").read_text()


def func(text, head):
    i = re.search(re.escape(head) + r"[^\n;]*\n\{", text).start()
    return text[i:text.index("\n}\n", i)]


class Marks(unittest.TestCase):
    def test_each_piece_marked(self):
        init = func(NAV, "void nav_init(lv_obj_t *home)")
        order = ["build_apps();", 'mem_mark("nav: drawer");', "build_chat();", 'mem_mark("nav: messages");',
                 "home_watch_init();", 'mem_mark("nav: watch face");', "voicechat_init();", 'mem_mark("nav: voice chat");',
                 'mem_mark("nav: sheets, theme, gestures");', "bsp_display_unlock();"]
        at = [init.index(x) for x in order]
        self.assertEqual(at, sorted(at))
        self.assertLess(init.index('mem_mark("nav: before");'), init.index("build_apps();"))

    def test_main_marks_around(self):
        self.assertLess(MAIN.index("nav_init(lv_screen_active());"), MAIN.index('mem_mark("nav: status strip");'))
        self.assertLess(MAIN.index("watch_init();"), MAIN.index('mem_mark("alerts");'))
        self.assertIn('use_log("mem mark: %.40s PSRAM %+d KB largest %u KB int %u KB"', MAIN)


if __name__ == "__main__":
    unittest.main()
