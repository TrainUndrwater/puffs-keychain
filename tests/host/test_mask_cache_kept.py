"""a face picked in Faces reset Puffs in swdraw (lv_draw_mask_radius -> get_next_line, read at 0x1c):
a circle cache entry in use had been zeroed. LVGL 9.4 zeroes entries only in lv_draw_sw_mask_cleanup, called at every
refresh's end without the cache's mutex or used_cnt. It's wrapped to do nothing (lv_mask_keep.c)."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware"
MASK = FW / "managed_components" / "lvgl__lvgl" / "src" / "draw" / "sw" / "lv_draw_sw_mask.c"


class MaskCacheKept(unittest.TestCase):
    def test_wrapped_to_nothing(self):
        cm = (FW / "main" / "CMakeLists.txt").read_text()
        self.assertIn('"-Wl,--wrap=lv_draw_sw_mask_cleanup" "-Wl,-u,__wrap_lv_draw_sw_mask_cleanup"', cm)   # -u: linked though unreferenced
        self.assertIn('"lv_mask_keep.c"', cm)
        src = (FW / "main" / "lv_mask_keep.c").read_text()
        self.assertIn("void __wrap_lv_draw_sw_mask_cleanup(void) {}", src)
        self.assertNotIn("__real_lv_draw_sw_mask_cleanup", src)

    @unittest.skipUnless(MASK.exists(), "LVGL sources not here")
    def test_why_it_is_safe_in_this_lvgl(self):
        s = MASK.read_text()
        # the wipe takes no lock and ignores used_cnt
        body = s[s.index("void lv_draw_sw_mask_cleanup(void)"):]
        body = body[:body.index("\n}\n")]
        self.assertNotIn("lv_mutex_lock", body)
        self.assertIn("lv_memzero(&(_circle_cache[i])", body)
        # an entry is rebuilt only when unused, under the mutex
        init = s[s.index("void lv_draw_sw_mask_radius_init("):]
        init = init[:init.index("\n}\n")]
        self.assertIn("if(_circle_cache[i].used_cnt == 0)", init)
        self.assertIn("lv_mutex_lock(&circle_cache_mutex);", init)
        # nothing else zeroes the cache
        self.assertEqual(len(re.findall(r"lv_memzero\(&\(_circle_cache", s)), 1)


if __name__ == "__main__":
    unittest.main()
