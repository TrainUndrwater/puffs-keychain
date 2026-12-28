"""27 Dec: the drawer's 8 icons and the sleep z's are kept deflated in the app image (icons_z.c, written by
tools/deflate_icons.py) and inflated by the ROM's tinfl only while they show: 311 KB of pixels no longer sit in PSRAM
from boot (CONFIG_SPIRAM_RODATA copies all of .rodata there). Checks: every stream inflates to its maker's pixels
(sha256), the generator's --check passes, the plain-tile fallback, the log lines, and the pixels going at close."""
import hashlib
import re
import subprocess
import sys
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "tools"))
import deflate_icons as D  # noqa: E402

NAV = (FW / "nav.c").read_text()
AV = (FW / "avatar.c").read_text()
RT = (FW / "icons_inflate.c").read_text()
CM = (FW / "CMakeLists.txt").read_text()


def func(text, head):
    i = re.search(re.escape(head) + r"[^\n;]*\n\{", text).start()   # the definition, not a declaration
    return text[i:text.index("\n}\n", i)]


class Generator(unittest.TestCase):
    def test_round_trip_sha(self):   # each stream in icons_z.c inflates to exactly its source's pixels
        src = D.sources()
        have = D.generated_streams((FW / "icons_z.c").read_text())
        self.assertEqual(set(have), {n for n, _, _ in D.ICONS} | set(D.ZZZ))
        for name, (z, sha) in have.items():
            raw = src[name][0]
            back = zlib.decompress(z, -15)   # raw deflate, as tinfl reads it (no zlib header)
            self.assertEqual(hashlib.sha256(back).hexdigest(), hashlib.sha256(raw).hexdigest(), name)
            self.assertEqual(sha, hashlib.sha256(raw).hexdigest(), name)

    def test_check_mode_passes(self):
        r = subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "deflate_icons.py"), "--check"], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("deflate_icons: ok", r.stdout)

    def test_deterministic(self):
        a, b = D.render(D.sources()), D.render(D.sources())
        self.assertEqual(a, b)

    def test_smaller_by_far(self):
        total = sum(len(z) for z, _ in D.generated_streams((FW / "icons_z.c").read_text()).values())
        self.assertLess(total, 80 * 1024)   # 311 KB of pixels before

    def test_sources_not_built_pack_is(self):
        for f in ("app_icons.c", "icon_music.c", "icon_cameras.c", "icon_guide.c", "icon_gallery.c", "icon_notes.c", "zzz.c"):
            self.assertNotIn(f'"{f}"', CM, f)
            self.assertTrue((FW / f).exists(), f)   # the makers' output stays: the generator's source
        self.assertIn('"icons_z.c" "icons_inflate.c"', CM)
        self.assertIn('"icon_haptics.c"', CM)   # (its thumb is used by the Haptics lab)


class Runtime(unittest.TestCase):
    def test_rom_tinfl_raw_stream_heap_tables(self):
        self.assertIn('#include "miniz.h"', RT)
        inf = func(RT, "bool iz_inflate(")
        self.assertIn("TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF", inf)
        self.assertNotIn("PARSE_ZLIB_HEADER", inf)
        self.assertIn("psram_malloc_if_room(sizeof(*r)", inf)   # ~11 KB of tables: never on the caller's stack
        self.assertNotIn("tinfl_decompress_mem_to_mem", RT)

    def test_buffer_borrowed_in_order_never_a_failed_ask(self):
        take = func(RT, "static uint8_t *take(int *from)")
        self.assertLess(take.index("bigbuf_fixed_free()"), take.index("psram_malloc_if_room(DI_BYTES"))
        self.assertIn("arena_lend(SPR_LEND_ICONS, true);", func(RT, "bool drawer_icons_begin(void)"))
        self.assertIn("#define SPR_LEND_ICONS   64u", (FW / "sprites.h").read_text())

    def test_log_lines(self):
        self.assertIn('"drawer icons: inflated %d in %d ms into %s%s (open %d ms)"', RT)
        self.assertIn('"zzz: inflated in %d ms"', RT)

    def test_release_at_close(self):
        end = func(RT, "void drawer_icons_end(void)")
        self.assertIn("s_dsc[i]->data = NULL;", end)
        self.assertIn("lv_image_cache_drop(s_dsc[i]);", end)
        self.assertLess(end.index("bigbuf_put(s_buf)"), end.index("arena_lend(SPR_LEND_ICONS, false);"))
        # every way the drawer goes hidden lets them go
        self.assertIn("if (a->var == s_apps) drawer_icons_off();", func(NAV, "static void panel_closed(lv_anim_t *a)"))
        self.assertIn("if (under == s_apps) drawer_icons_off();", func(NAV, "static void panel_opened(lv_anim_t *a)"))
        self.assertIn("drawer_icons_off();", func(NAV, "static void apply_sheet(int which, float v)"))
        self.assertIn("if (drawer_icons_held() && !panel_showing(s_apps)) drawer_icons_off();", func(NAV, "static void panels_tidy(void)"))

    def test_inflated_as_the_pull_begins(self):
        ap = func(NAV, "static void apply_sheet(int which, float v)")
        self.assertIn("drawer_icons_pump(shown);", ap)
        pump = func(NAV, "static void drawer_icons_pump(float v)")
        self.assertIn("drawer_icons_begin();", pump)
        self.assertIn("DI_AHEAD_PX", pump)   # rows about to show come in before their frame
        self.assertIn("drawer_icons_pump(1.0f);", func(NAV, "static void apps_became_panel(void)"))

    def test_plain_tile_fallback(self):
        show = func(NAV, "static void tile_icon_show(int i)")
        self.assertIn("lv_image_set_src(t, real ? img : NULL);", show)
        self.assertIn("drawer_icon_tint(img)", show)
        self.assertIn("real ? LV_OPA_TRANSP : LV_OPA_COVER", show)
        self.assertIn("lv_obj_set_size(t, APP_ICON, APP_ICON);", func(NAV, "static lv_obj_t *icon_tile("))
        self.assertIn("ic && ic->data && ic->header.cf", NAV)   # the wiggle's picture without pixels: its name alone
        tints = re.search(r"iz_icon_tint\[IZ_ICON_N\] = \{([^}]*)\}", (FW / "icons_z.c").read_text()).group(1)
        self.assertEqual(len(re.findall(r"0x[0-9A-F]{6}", tints)), 8)

    def test_zzz_inflated_while_they_play(self):
        self.assertIn("if (!zzz_on(true)) { hide(s_zz, false); break; }", AV)   # no room: the plain "z Z"
        self.assertIn("if (mood != MOOD_SLEEP || s_rest_stage >= 2) zzz_on(false);", AV)
        self.assertIn("zzz_on(false);", func(AV, "void avatar_rest(int stage)"))
        bz = func(AV, "static void big_z(bool on)")
        self.assertLess(bz.index("zzz_use(ZU_BIG, true)"), bz.index("big_z_scale(z0, zzz0_w, zzz0_h, s_big_z_px, BIG_Z_W, BIG_Z_H);"))
        self.assertIn("zzz_use(ZU_BIG, false);", bz)
        use = func(RT, "const uint8_t *zzz_use(unsigned who, bool on)")
        self.assertIn("heap_caps_free(s_zpx)", use)   # the last user gone: freed
        self.assertIn("psram_malloc_if_room(IZ_ZZZ_BYTES", use)


if __name__ == "__main__":
    unittest.main()
