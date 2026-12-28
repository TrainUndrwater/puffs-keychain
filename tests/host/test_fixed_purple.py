"""Owner, 22 Dec 12:25 PM: "for both messages and alert, just the same purple 4-color gradient when the
purple monster is shown ... it doesn't change, even if you switch avatars". Messages and Alerts draw one
fixed gradient (PUFFS_PURPLE_* in ui_backdrop.h), the monster's own colours as the keychain worked them
out per pal until then (avatar_pal_colours at 65%), on one set of bands made at boot and kept."""
import re
import struct
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MAIN = ROOT / "firmware/main"
HDR = (MAIN / "ui_backdrop.h").read_text()
NAV = (MAIN / "nav.c").read_text()
WATCH = (MAIN / "watch.c").read_text()
MONSTER_IDLE = Path.home() / "Puffs/sd-staging-monster/puffs/sprites/monster/idle.bin"

# The monster's idle.bin, 60 frames, each through avatar_pal_colours(.., 65) (every other pixel, r+g+b < 24 in
# 5/6/5 bits left out, x65/100), averaged per channel
MONSTER = {"PUFFS_PURPLE_TL": 0x786474, "PUFFS_PURPLE_TR": 0x947D86, "PUFFS_PURPLE_B": 0x473A49}


def define(name):
    return int(re.search(r"#define %s\s+0x([0-9A-Fa-f]{6})" % name, HDR).group(1), 16)


def fn(src, head):
    b = src[src.index(head):]
    return b[:b.index("\n}\n")]


class FixedPurple(unittest.TestCase):
    def test_constants_are_the_monsters(self):
        for k, v in MONSTER.items():
            self.assertEqual(define(k), v, k)

    def test_purple_not_grey(self):
        tl, tr, b = (define(k) for k in MONSTER)
        for v in (tl, tr, b):   # red and blue over green: purple
            r, g, bl = v >> 16, (v >> 8) & 255, v & 255
            self.assertGreater(bl, g)
            self.assertGreater(r, g)

    def test_messages_never_reads_the_pal(self):
        cb = fn(NAV, "static void chat_backdrop(bool opening)\n{")
        self.assertNotIn("avatar_pal_colours", cb)
        self.assertIn("ok = nav_chat_bands_take();", cb)   # the purple bands, held while shown (27 Dec)
        self.assertIn("ui_backdrop_set((ui_backdrop_t *)c, PUFFS_PURPLE_TL, PUFFS_PURPLE_TR, PUFFS_PURPLE_B, floor)", NAV)
        for gone in ("s_chat_col", "col_near", "CHAT_BACK_PCT", "CHAT_BACK_DEF_", "avatar_pal_colours"):
            self.assertNotIn(gone, NAV, gone)

    def test_alerts_never_reads_the_pal(self):
        sb = fn(WATCH, "static void stack_backdrop(bool on)")
        self.assertIn("if (on && nav_chat_bands_take()) {", sb)   # Messages' purple bands (27 Dec: taken if freed)
        for gone in ("avatar_pal_colours", "s_bands_pal", "bands_reusable", "s_stack_bd", "STACK_BACK_PCT", "ui_backdrop_free("):
            self.assertNotIn(gone, WATCH, gone)

    def test_one_set_of_bands_held_while_shown(self):
        # 27 Dec: no longer made at boot and kept; one set, taken at an open, freed by nav's tick (test_mem_batch2)
        self.assertIn("ui_backdrop_t *nav_chat_bands(void);", (MAIN / "nav.h").read_text())
        i = NAV.index("s_chat_bg = ui_backdrop_create(&s_chat_bd, chat, 466);")
        self.assertIn("nav_chat_bands_view(s_chat_bg);", NAV[i:i + 400])
        self.assertEqual(NAV.count("ui_backdrop_free(&s_chat_bd)"), 1)
        self.assertIn("ui_backdrop_create(nav_chat_bands(), lv_layer_top(), 466)", WATCH)   # Alerts: a second view of them
        # the same colours again: nothing redrawn, nothing allocated
        lib = (MAIN / "ui_backdrop.c").read_text()
        self.assertIn("if (ui_backdrop_ready(b) && b->col[0] == tl && b->col[1] == tr && b->col[2] == bot) return true;", lib)

    def test_flat_fallback_is_the_middle_purple(self):
        cb = fn(NAV, "static void chat_backdrop(bool opening)\n{")
        self.assertIn("flat = !ok;", cb)
        self.assertIn("if (flat) lv_obj_set_style_bg_color(s_chat_sheet, lv_color_hex(music_mix3(PUFFS_PURPLE_TL, PUFFS_PURPLE_TR, PUFFS_PURPLE_B)), 0);", cb)
        mid = [sum((define(k) >> sh) & 255 for k in MONSTER) // 3 for sh in (16, 8, 0)]
        self.assertEqual(mid, [0x71, 0x5E, 0x6B])   # music_mix3: the plain mean (test_music)
        self.assertGreater(sum(mid), 90)            # a colour, never black

    def test_alerts_warm_picture_survives_a_pal_switch(self):
        self.assertNotIn("sprites_pal()", fn(WATCH, "static uint32_t warm_sig(void)"))

    @unittest.skipUnless(MONSTER_IDLE.exists(), "the monster's sprite is not on this Mac")
    def test_worked_out_as_the_device_does(self):
        # PSPR v2 (sprites.c): a 14-byte header, then per frame a u32 length and per row x0, n, n RGB565 pixels.
        # bottom_clean is left out here: its fade touches the last 16 rows only, well under one step of the mean.
        data = MONSTER_IDLE.read_bytes()
        magic, ver, fmt, w, h, n, _ = struct.unpack_from("<4sBBHHHH", data, 0)
        self.assertEqual((magic, ver), (b"PSPR", 2))
        o, sums, frames = 14, [[0, 0, 0] for _ in range(3)], 0
        for f in range(n):
            (ln,) = struct.unpack_from("<I", data, o)
            o += 4
            end, p, px = o + ln, o, {}
            for y in range(h):
                x0, m = struct.unpack_from("<HH", data, p)
                p += 4
                if y % 2 == 0 and m:
                    row = struct.unpack_from("<%dH" % m, data, p)
                    for x in range(x0 + (x0 & 1), x0 + m, 2):
                        px[(x, y)] = row[x - x0]
                p += 2 * m
            o = end
            if f % 10:   # every tenth frame keeps the test quick
                continue

            def avg(x0, x1, y0, y1):
                r = g = b = k = 0
                for (x, y), c in px.items():
                    if x0 <= x < x1 and y0 <= y < y1:
                        pr, pg, pb = c >> 11, (c >> 5) & 63, c & 31
                        if pr + pg + pb < 24:
                            continue
                        r, g, b, k = r + pr, g + pg, b + pb, k + 1
                return (r * 255 // (31 * k) * 65 // 100, g * 255 // (63 * k) * 65 // 100, b * 255 // (31 * k) * 65 // 100)

            for i, c in enumerate((avg(0, w // 2, 0, h // 2), avg(w // 2, w, 0, h // 2), avg(0, w, h // 2, h))):
                for ch in range(3):
                    sums[i][ch] += c[ch]
            frames += 1
        for i, k in enumerate(MONSTER):
            want = [(MONSTER[k] >> sh) & 255 for sh in (16, 8, 0)]
            got = [s // frames for s in sums[i]]
            for g_, w_ in zip(got, want):
                self.assertLessEqual(abs(g_ - w_), 4, (k, got, want))


if __name__ == "__main__":
    unittest.main()
