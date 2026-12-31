"""31 Dec: a line that wrapped right after a comma left the space to begin the next one."""
import unittest

import lvgl_host as H

PROG = r"""
#include "lvgl.h"
#include "src/misc/lv_text_private.h"
#include <stdio.h>
int main(void)
{
    lv_init();
    const char *s = "Six minutes for a soft yolk, nine for a firm one. Start timing, then wait: a well-known rule";
    int lines = 0, bad = 0;
    for (int w = 200; w < 420; w++) {
        uint32_t at = 0;
        while (s[at]) {
            lv_text_attributes_t a = { 0 };
            a.max_width = w;
            uint32_t n = lv_text_get_next_line(s + at, 1000, &lv_font_montserrat_28, NULL, &a);
            if (!n) break;
            lines++; bad += s[at] == ' '; at += n;
        }
    }
    printf("%d %d\n", lines > 500, bad);
    return 0;
}
"""


class Wrap(unittest.TestCase):
    @unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
    def test_no_line_begins_with_a_space(self):
        self.assertEqual(H.run(PROG).split(), ["1", "0"])

    def test_the_build_says_the_same(self):
        c = (H.FW.parent / "CMakeLists.txt").read_text()
        self.assertIn(r'''target_compile_definitions(${puffs_lvgl_lib} PRIVATE "LV_TXT_BREAK_CHARS=\" -\"")''', c)
        self.assertIn('#define LV_TXT_BREAK_CHARS " -"', H.CONF)


if __name__ == "__main__":
    unittest.main()
