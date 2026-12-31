"""The pal's frames lent with one count (26 Dec): each holder its own bit, back only when none holds, in any order
of Gallery, a Gallery picture, the camera player (a clip or an alert), the Apps drawer and Music; asked twice or given
back twice changes nothing. Gallery's hold ends as the pal comes into view (a drag, a leave), never after."""
import ctypes
import itertools
import random
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
CAMERA, GALLERY, GVIEW, DRAWER, MUSIC = 1, 2, 4, 8, 16


class PalLend(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "lend.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "sprites_lend.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.spr_lend_next.restype = ctypes.c_uint
        cls.lib.spr_lend_next.argtypes = [ctypes.c_uint, ctypes.c_uint, ctypes.c_bool, ctypes.c_bool]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def nxt(self, was, who, on, active=True):
        return self.lib.spr_lend_next(was, who, on, active)

    def test_back_only_when_none_holds_any_order(self):
        holders = [CAMERA, GALLERY, GVIEW, DRAWER, MUSIC]
        for ons in itertools.permutations(holders):
            for offs in itertools.permutations(holders):
                w = 0
                for h in ons:
                    w = self.nxt(w, h, True)
                    self.assertTrue(w)
                for i, h in enumerate(offs):
                    w = self.nxt(w, h, False)
                    self.assertEqual(w != 0, i < len(offs) - 1)   # still lent until the last one gives back

    def test_interleaved_random_never_lost_or_freed_twice(self):
        rnd = random.Random(26)
        for _ in range(3000):
            w, held = 0, set()
            for _ in range(12):
                h = rnd.choice([CAMERA, GALLERY, GVIEW, DRAWER, MUSIC])
                on = rnd.random() < 0.5
                w = self.nxt(w, h, on)
                held = held | {h} if on else held - {h}
                self.assertEqual(w, sum(held))

    def test_twice_changes_nothing(self):
        self.assertEqual(self.nxt(self.nxt(0, GALLERY, True), GALLERY, True), GALLERY)
        self.assertEqual(self.nxt(self.nxt(CAMERA, GALLERY, False), GALLERY, False), CAMERA)

    def test_inactive_pal_lends_nothing_but_gives_back(self):
        self.assertEqual(self.nxt(0, CAMERA, True, False), 0)
        self.assertEqual(self.nxt(GALLERY, GALLERY, False, False), 0)

    # Music's hold (26 Dec), stepped as nav.c does it: panel_opened lends, pal_uncover / Music closing gives back
    def run_steps(self, steps):
        w = 0
        for who, on, lent_after in steps:
            w = self.nxt(w, who, on)
            self.assertEqual(w != 0, lent_after, (who, on, w))
        return w

    def test_music_then_drawer_over_it_then_close(self):
        self.run_steps([
            (MUSIC, True, True),     # Music landed over home
            (DRAWER, True, True),    # the drawer's wiggle (its own hold)
            (MUSIC, False, True),    # "Music hidden (the drawer came up over it)": the drawer still holds
            (DRAWER, False, False),  # Done
            (GALLERY, False, False), (MUSIC, False, False),   # the drawer leaves: pal_uncover, nothing changes
        ])
        # the drawer without its wiggle: Music's hold ends under it (the pal rebuilds, still covered)
        self.run_steps([(MUSIC, True, True), (MUSIC, False, False), (GALLERY, False, False), (MUSIC, False, False)])

    def test_music_then_camera_player(self):
        self.run_steps([(MUSIC, True, True), (CAMERA, True, True), (CAMERA, False, True),   # the clip ends over Music
                        (GALLERY, False, True), (MUSIC, False, False)])                       # Music leaves: pal_uncover
        self.run_steps([(MUSIC, True, True), (CAMERA, True, True), (GALLERY, False, True), (MUSIC, False, True),
                        (CAMERA, False, False)])   # Music closed under the player: back only as the player goes

    def test_music_then_call_screen(self):
        # a call screen lends nothing: Music's hold stays till Music leaves
        self.run_steps([(MUSIC, True, True), (GALLERY, False, True), (MUSIC, False, False)])

    def test_close_music_during_gallery_lend(self):
        # Gallery over Music: both hold; Gallery leaving uncovers the pal: both given back
        self.run_steps([(MUSIC, True, True), (GALLERY, True, True), (GALLERY, False, True), (MUSIC, False, False)])
        # Music over Gallery: gallery_hidden ends Gallery's, Music's still holds; Music leaves: back
        self.run_steps([(GALLERY, True, True), (MUSIC, True, True), (GALLERY, False, True),
                        (GALLERY, False, True), (MUSIC, False, False)])
        # Music closed (pulled down) while a Gallery picture holds: still lent till the picture closes
        self.run_steps([(MUSIC, True, True), (GVIEW, True, True), (MUSIC, False, True), (GVIEW, False, False)])

    def test_music_wiring(self):
        self.assertIn("#define SPR_LEND_MUSIC   16u", (FW / "sprites.h").read_text())
        sp = (FW / "sprites.c").read_text()
        self.assertIn('"Apps drawer", "Music", "install", "drawer icons" };', sp)
        self.assertIn("while (b < 6 && !((who >> b) & 1u)) b++;", sp)   # bit 4 names "Music", bit 5 the install, bit 6 the drawer's icons
        nav = (FW / "nav.c").read_text()
        po = nav[nav.index("static void panel_opened(lv_anim_t *a)"):][:1200]
        self.assertRegex(nav, r'\{ &s_music, "Music",.*\.lend = SPR_LEND_MUSIC')
        self.assertIn("if (up && up->lend) arena_lend(up->lend, true);", po)
        pu = nav[nav.index("static void pal_uncover(void)"):][:300]
        self.assertLess(pu.index("if (APPS[i].lend) arena_lend(APPS[i].lend, false);"), pu.index("avatar_cover(false);"))
        pc = nav[nav.index("static void panel_closed(lv_anim_t *a)\n{"):][:1200]
        self.assertIn("if (app && app->lend) arena_lend(app->lend, false);", pc)
        self.assertEqual(nav.count("lend, true);"), 1)   # only once it covers

    def test_wiring(self):
        sp = (FW / "sprites.c").read_text()
        self.assertIn("now = spr_lend_next(was, who, on, s_active);", sp)
        self.assertIn("s_rel_req = now != 0;", sp)
        self.assertIn("void sprites_release_frames(bool on) { sprites_release_frames_for(SPR_LEND_CAMERA, on); }", sp)
        nav = (FW / "nav.c").read_text()
        self.assertRegex(nav, r'\{ &s_gallery, "Gallery",.*\.lend = SPR_LEND_GALLERY')
        pu = nav[nav.index("static void pal_uncover(void)"):][:200]
        self.assertLess(pu.index("if (APPS[i].lend) arena_lend(APPS[i].lend, false);"), pu.index("avatar_cover(false);"))
        self.assertEqual(nav.count("avatar_cover(false);"), 1)   # only inside pal_uncover: every drag and leave ends the hold
        self.assertIn("arena_lend(SPR_LEND_DRAWER, true);", nav)
        self.assertIn("arena_lend(SPR_LEND_DRAWER, false);", nav)
        g = (FW / "gallery.c").read_text()
        gh = g[g.index("void gallery_hidden(void)"):][:300]
        self.assertIn("arena_lend(SPR_LEND_GALLERY, false);", gh)
        self.assertIn("arena_lend(SPR_LEND_GVIEW, true);", g)
        self.assertIn("arena_lend(SPR_LEND_GVIEW, false);", g)
        self.assertNotIn("sprites_release_frames(", g)   # Gallery never uses the camera player's bit
        self.assertIn('"sprites_lend.c"', (FW / "CMakeLists.txt").read_text())


if __name__ == "__main__":
    unittest.main()
