"""Every app leaves on the one pull down, and home's buttons only ever show on home (owner, 22 Dec 10:23-10:24 AM: Cameras'
Settings page stayed on screen with home's music and mic buttons over it, and no pull took it out; "The music and
microphone icons should only exist on the home page").

The cause: nav.c kept the open app and the one under it by hand. An app that slid in over another and was pulled away
(or taken over by the drawer) before it landed left the one under it showing, owned by nothing: home's books said
"home", so home's buttons came up over it, and the pull down (which only moves the open app) never saw it.

Logic: panel_logic.c (the books) is compiled and run here, the exact sequences included. Source: every panel nav.c
makes is in the books' list, opens through go(), and leaves on the shared pull; their pages pass the pull on."""
import ctypes
import pathlib
import re
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
NAV = (FW / "nav.c").read_text()


def fn(src, head):
    i = src.index(head)
    j = src.index("\n}\n", i)
    return src[i:j + 2]


class PL(ctypes.Structure):
    _fields_ = [("open", ctypes.c_void_p), ("under", ctypes.c_void_p)]


class Books(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        so = d / "pl.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "panel_logic.c")], check=True)
        lib = cls.lib = ctypes.CDLL(str(so))
        P = ctypes.POINTER(PL)
        for name in ("pl_go",):
            getattr(lib, name).argtypes = [P, ctypes.c_void_p]
            getattr(lib, name).restype = ctypes.c_void_p
        lib.pl_leave.argtypes = lib.pl_landed.argtypes = [P]
        lib.pl_leave.restype = lib.pl_landed.restype = ctypes.c_void_p
        lib.pl_take.argtypes = [P, ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(ctypes.c_void_p)]
        lib.pl_swap.argtypes = [P, ctypes.c_void_p]
        lib.pl_may_show.argtypes = [P, ctypes.c_void_p, ctypes.c_bool, ctypes.c_bool]
        lib.pl_may_show.restype = ctypes.c_bool
        lib.pl_home_settled.argtypes = [P] + [ctypes.c_bool] * 5
        lib.pl_home_settled.restype = ctypes.c_bool

    CAMS, MUSIC, SETTINGS, HLAB, APPS = 0x100, 0x200, 0x300, 0x400, 0x500

    def test_regression_app_pulled_away_before_it_landed(self):
        # Cameras open; Music comes up over it (Sonos playing: music_doze or its card, "over any other app"); a pull
        # takes Music before it has landed (music_pull_home stops its slide). The old books kept Cameras as the one
        # under, never hid it, and the next open forgot it: Cameras up, home's books saying "home"
        L, s = self.lib, PL()
        L.pl_go(ctypes.byref(s), self.CAMS)
        self.assertIsNone(L.pl_landed(ctypes.byref(s)))
        L.pl_go(ctypes.byref(s), self.MUSIC)
        self.assertEqual(s.under, self.CAMS)
        self.assertTrue(L.pl_may_show(ctypes.byref(s), self.CAMS, True, False))     # Music still sliding in: Cameras under it
        self.assertEqual(L.pl_leave(ctypes.byref(s)), self.CAMS)                    # Music pulled home: Cameras goes too
        self.assertIsNone(s.open)
        self.assertIsNone(s.under)
        self.assertFalse(L.pl_may_show(ctypes.byref(s), self.CAMS, False, False))   # and the sweep would hide it anyway
        self.assertTrue(L.pl_may_show(ctypes.byref(s), self.MUSIC, False, True))    # Music itself slides away
        self.assertTrue(L.pl_home_settled(ctypes.byref(s), False, False, False, True, False))

    def test_sprang_back_lands_and_hides_the_one_under(self):
        L, s = self.lib, PL()
        L.pl_go(ctypes.byref(s), self.CAMS)
        L.pl_landed(ctypes.byref(s))
        L.pl_go(ctypes.byref(s), self.MUSIC)
        self.assertEqual(L.pl_landed(ctypes.byref(s)), self.CAMS)   # the spring back lands (panel_opened)
        self.assertFalse(L.pl_may_show(ctypes.byref(s), self.CAMS, False, False))

    def test_a_third_app_before_the_second_landed(self):
        L, s = self.lib, PL()
        L.pl_go(ctypes.byref(s), self.CAMS)
        L.pl_go(ctypes.byref(s), self.MUSIC)                         # Cameras under Music, Music still moving
        self.assertEqual(L.pl_go(ctypes.byref(s), self.SETTINGS), self.CAMS)   # under two: hidden now, not lost
        self.assertEqual(s.under, self.MUSIC)

    def test_drawer_over_an_app(self):
        L, s = self.lib, PL()
        L.pl_go(ctypes.byref(s), self.CAMS)
        L.pl_go(ctypes.byref(s), self.MUSIC)
        a, b = ctypes.c_void_p(), ctypes.c_void_p()
        L.pl_take(ctypes.byref(s), self.APPS, ctypes.byref(a), ctypes.byref(b))
        self.assertEqual({a.value, b.value}, {self.MUSIC, self.CAMS})   # both close: nothing left under the drawer
        self.assertEqual(s.open, self.APPS)
        self.assertIsNone(s.under)

    def test_haptics_over_settings_and_back(self):
        L, s = self.lib, PL()
        L.pl_go(ctypes.byref(s), self.SETTINGS)
        L.pl_landed(ctypes.byref(s))
        L.pl_swap(ctypes.byref(s), self.HLAB)
        self.assertTrue(L.pl_may_show(ctypes.byref(s), self.SETTINGS, True, False))   # under it while it slides
        self.assertEqual(L.pl_landed(ctypes.byref(s)), self.SETTINGS)
        L.pl_swap(ctypes.byref(s), self.SETTINGS)
        self.assertEqual(L.pl_landed(ctypes.byref(s)), self.HLAB)

    def test_home_settled_only_on_home_itself(self):
        L, s = self.lib, PL()
        ok = lambda *a: L.pl_home_settled(ctypes.byref(s), *a)
        self.assertTrue(ok(False, False, False, True, False))
        self.assertFalse(ok(True, False, False, True, False))    # a panel still showing, whatever the books say
        self.assertFalse(ok(False, True, False, True, False))    # the drawer or Messages open
        self.assertFalse(ok(False, False, True, True, False))    # a sheet or a pull on the move
        self.assertFalse(ok(False, False, False, False, False))  # another screen active
        self.assertFalse(ok(False, False, False, True, True))    # the camera player over it
        L.pl_go(ctypes.byref(s), self.CAMS)
        self.assertFalse(ok(False, False, False, True, False))   # an app open


class Source(unittest.TestCase):
    def panels(self):
        made = set(re.findall(r"(s_\w+) = new_screen\(\);", NAV))
        return made - {"s_apps"}   # the drawer is a sheet till it lands, then a panel (apps_became_panel)

    def test_every_panel_is_in_the_books(self):
        lst = re.search(r"s_all_panels\[\] = \{([^}]*)\}", NAV).group(1)
        listed = set(re.findall(r"&(s_\w+)", lst))
        self.assertTrue(self.panels())
        self.assertEqual(self.panels() - listed, set())

    def test_every_panel_opens_through_go(self):
        for p in self.panels():
            self.assertTrue(f"go({p}, LV_SCR_LOAD_ANIM_NONE)" in NAV or p == "s_hlab" and "go(s_hlab," in NAV
                            or p == "s_pick" and "pl_go(&s_pl, s_pick)" in NAV, p)   # the picker opens in place, no slide (29 Dec)

    def test_books_never_written_by_hand(self):
        self.assertIsNone(re.search(r"\bs_(prev_)?panel\s*=[^=]", NAV))
        self.assertIn("panel_drop(pl_leave(&s_pl)", fn(NAV, "static void panel_leave(int32_t to)"))
        self.assertIn("panel_drop(pl_go(&s_pl, target)", fn(NAV, "static void go(lv_obj_t *target"))
        a = fn(NAV, "static void apps_became_panel(void)\n{")
        self.assertIn("pl_take(&s_pl, s_apps", a)
        self.assertEqual(a.count("panel_drop("), 2)
        self.assertIn("pl_landed(&s_pl)", fn(NAV, "static void panel_opened(lv_anim_t *a)"))

    def test_sweep_every_tick(self):
        self.assertIn("panels_tidy();", fn(NAV, "void nav_tick(void)"))
        t = fn(NAV, "static void panels_tidy(void)")
        self.assertIn("pl_may_show(&s_pl, o, open_moving, panel_moving(o))", t)
        self.assertIn("panel_drop(o,", t)

    def test_one_standard_pull_for_every_panel(self):
        # the shared pull (pull_down_tick) takes every panel but the drawer (its own pull, it's the sheet's other end)
        # and Music (music_pull_home: the same past-half rule, from music.c's own finger timer)
        ok = fn(NAV, "static bool pd_panel_ok(void)")
        self.assertEqual(set(re.findall(r"s_panel != (s_\w+)", ok)), {"s_apps", "s_music"})
        tick = fn(NAV, "static void pull_down_tick(lv_timer_t *t)")
        self.assertIn("lv_indev_get_state(in)", tick)     # read from the pointer: nothing under the finger can eat it
        self.assertIn("go(s_home, LV_SCR_LOAD_ANIM_NONE);", fn(NAV, "static void pd_release(void)"))
        self.assertIn("ui_drag_past_half(dy > 0 ? dy : 0, v, 466)", fn(NAV, "static void music_pull_home("))

    def test_only_the_feel_pad_and_an_open_drawing_keep_their_own_vertical_drag(self):
        own = [f.name for f in FW.glob("*.c") if "UI_DRAG_OWN_VERTICAL" in f.read_text() and f.name != "nav.c"]
        self.assertEqual(sorted(own), ["gallery.c", "haptic_lab.c"])   # a drawing goes back to its tile

    def test_pager_pages_yield_a_vertical_pull(self):
        pg = (FW / "ui_pager.c").read_text()
        self.assertIn("lv_obj_set_scroll_dir(o, LV_DIR_VER)", pg)   # a page only scrolls up and down: at its top a pull closes
        self.assertIn("if (dx <= dy || nav_pull_down_on() || s_held)", pg)
        self.assertIn("ui_pager_dragging()", fn(NAV, "static void pull_down_tick(lv_timer_t *t)"))

    def test_cameras_cards_pass_the_pull_on(self):
        cam = (FW / "cameras_app.c").read_text()
        for name in ("static void fill_today(", "static void fill_set(", "static void note_card("):
            body = fn(cam, name)
            for v in re.findall(r"lv_obj_t \*(\w+) = ui_card_create\(", body):
                self.assertIn(f"lv_obj_add_flag({v}, LV_OBJ_FLAG_GESTURE_BUBBLE)", body, (name, v))
        self.assertIn("ui_pager_create(&s_pager, panel, PG_N, NULL)", cam)   # Today, Settings, Notes: one pager


class HomeButtons(unittest.TestCase):
    def test_shown_only_on_home_settled(self):
        hm = (FW / "home_mic.c").read_text()
        tick = fn(hm, "void home_mic_tick(void)")
        self.assertIn("bool home = nav_home_settled();", tick)
        self.assertIn("hm_place(home, drawing != 0,", tick)
        self.assertNotIn("nav_on_home()", tick)
        s = fn(NAV, "bool nav_home_settled(void)")
        for k in ("s_all_panels", "panel_showing(s_apps)", "SHEET_TRAY", "SHEET_CHAT", "lv_screen_active()", "cam_alert_showing()"):
            self.assertIn(k, s)

    def test_gone_the_frame_an_app_or_sheet_comes_up(self):
        self.assertIn("home_mic_hide_now();", fn(NAV, "static void go(lv_obj_t *target"))
        self.assertIn("if (shown > 0) home_mic_hide_now();", NAV)
        self.assertIn('"panel_logic.c"', (FW / "CMakeLists.txt").read_text())


if __name__ == "__main__":
    unittest.main()
