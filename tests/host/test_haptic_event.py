"""Haptics phase 2 (owner, 17 Dec 1:06 PM): the event engine (haptic_event.c), host-tested.
Each named haptic is valid and short, intensity / sharpness land in register range, and the old
presets (Haptics app and firmware patterns) are byte-identical to before phase 2."""
import ctypes, hashlib, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


class Seg(ctypes.Structure):
    _fields_ = [("level", ctypes.c_int16), ("us", ctypes.c_uint16), ("hz", ctypes.c_uint16), ("flags", ctypes.c_uint8)]


class HxPattern(ctypes.Structure):
    _fields_ = [("name", ctypes.c_char_p), ("sound", ctypes.c_uint8), ("n", ctypes.c_uint8), ("ev", ctypes.c_void_p)]


NAMES = ["selection", "light", "medium", "heavy", "soft", "rigid", "success", "warning", "error",
         "silent.on", "silent.off", "purr", "music.up", "music.down", "thinking", "text"]
RES = 158   # the frozen closed-case resonance


def build(*srcs):
    so = Path(tempfile.mkdtemp()) / "lib.so"
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so)] + [str(FW / s) for s in srcs], check=True)
    return ctypes.CDLL(str(so))


class Engine(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        L = cls.lib = build("haptic_event.c")
        L.hx_named.restype = ctypes.POINTER(HxPattern)
        L.hx_named_find.restype = ctypes.POINTER(HxPattern)
        L.hx_named_find.argtypes = [ctypes.c_char_p]
        L.hx_check.restype = ctypes.c_char_p
        L.hx_check.argtypes = [ctypes.POINTER(HxPattern)]
        L.hx_render.argtypes = [ctypes.POINTER(HxPattern), ctypes.c_int, ctypes.POINTER(Seg), ctypes.c_int]

    def render(self, name, res=RES):
        p = self.lib.hx_named_find(name.encode())
        out = (Seg * 96)()
        n = self.lib.hx_render(p, res, out, 96)
        return [(s.level, s.us, s.hz, s.flags) for s in out[:n]] if n > 0 else n

    def test_the_named_set(self):
        self.assertEqual(self.lib.hx_named_count(), len(NAMES))
        for i, name in enumerate(NAMES):
            p = self.lib.hx_named(i)
            self.assertEqual(p.contents.name.decode(), name)
            self.assertIsNone(self.lib.hx_check(p), name)

    def test_each_valid_and_short(self):
        for name in NAMES:
            segs = self.render(name)
            self.assertIsInstance(segs, list, name)
            self.assertLessEqual(len(segs), 96, name)
            total_ms = sum(us for _, us, _, _ in segs) / 1000
            self.assertLess(total_ms, 1000, name)
            self.assertTrue(any(lv > 0 for lv, *_ in segs), name)

    def test_registers_in_range(self):
        for i in range(0, 101):
            lv = self.lib.hx_level(i)
            self.assertTrue(0 <= lv <= 127)
            if i:
                self.assertGreaterEqual(lv, 1)
            hz = self.lib.hx_hz(i, RES)
            self.assertTrue(145 <= hz <= 172, (i, hz))     # the usable band around 158 Hz
            self.assertTrue(-127 <= self.lib.hx_brake_level(i) <= -60)
        self.assertEqual(self.lib.hx_level(100), 127)
        self.assertEqual(self.lib.hx_hz(50, RES), RES)
        for name in NAMES:
            for lv, us, hz, fl in self.render(name):
                self.assertTrue(-127 <= lv <= 127 and 0 < us <= 60000 and 145 <= hz <= 172, (name, lv, us, hz))

    def test_transient_recipe(self):
        segs = self.render("medium")   # kick, one cycle, the half-cycle brake
        (lv, us, hz, fl), (blv, bus, bhz, bfl) = segs
        self.assertEqual(fl, 1)                               # HX_SEG_KICK near resonance
        self.assertEqual(us, round(1e6 / hz))                 # one cycle
        self.assertEqual((bfl, bhz), (2, RES))                # the brake, at resonance
        self.assertEqual(bus, round(1e6 / RES) // 2)          # half a cycle
        self.assertEqual(len(self.render("soft")), 1)         # soft: no brake, it rings
        self.assertEqual(self.render("rigid")[0][3], 0)       # far from resonance: no kick (tracking off)

    def test_bad_patterns_refused(self):
        T = lambda i, s, at: (0, i, s, at)
        # an overlap and an over-range value, built by hand
        class Ev(ctypes.Structure):
            _fields_ = [("kind", ctypes.c_uint8), ("i", ctypes.c_uint8), ("s", ctypes.c_uint8),
                        ("at_ms", ctypes.c_uint16), ("dur_ms", ctypes.c_uint16), ("attack_ms", ctypes.c_uint8),
                        ("decay_ms", ctypes.c_uint8), ("icurve", ctypes.c_void_p), ("icurve_n", ctypes.c_uint8),
                        ("scurve", ctypes.c_void_p), ("scurve_n", ctypes.c_uint8)]
        evs = (Ev * 2)(Ev(0, 50, 50, 0), Ev(0, 50, 50, 5))
        p = HxPattern(b"x", 0, 2, ctypes.cast(evs, ctypes.c_void_p))
        self.assertIsNotNone(self.lib.hx_check(ctypes.byref(p)))
        evs[1].at_ms = 50
        self.assertIsNone(self.lib.hx_check(ctypes.byref(p)))
        evs[1].i = 101
        self.assertIsNotNone(self.lib.hx_check(ctypes.byref(p)))

    def test_player_wired(self):
        src = (FW / "haptic.c").read_text()
        self.assertIn("static void play_events(const hx_pattern_t *p)", src)
        self.assertIn("bool haptic_play_named(const char *name)", src)
        self.assertIn("if (cl) {   // the chip stops it, sensing the motor", src)
        self.assertIn('"haptic_event.c"', (FW / "CMakeLists.txt").read_text())
        h = (FW / "haptic.h").read_text()
        self.assertIn("HAPTIC_CHIP_CL_BRAKE = 64", h)
        self.assertNotIn("HAPTIC_CHIP_CL_BRAKE", h[h.index("#define HAPTIC_CHIP_DEFAULT"):].split("\n")[0])   # off by default


class ExperimentalSection(unittest.TestCase):
    """The mock-up (owner, 17 Dec 1:10 PM): an Experimental row on Haptics home, the list, the Feel pad,
    the editor; its Intensity / Sharpness sliders and the pad never give the standard 1 % slider clicks."""
    LAB = (FW / "haptic_lab.c").read_text()

    def test_row_and_pages(self):
        L = self.LAB
        self.assertIn('nav_card(pg, "Experimental", "Named haptics, like iOS", PG_EXP);', L)
        self.assertIn('"PHASE 2"', L)
        self.assertIn("PG_EXP, PG_PAD, PG_XEDIT, PG_ADV, PG_N", L)   # Advanced holds it (21 Dec 12:53 PM)
        self.assertIn("case PG_LIB: case PG_SET: case PG_EXP: return PG_ADV;", L)
        for f in ("case PG_EXP: build_exp(", "case PG_PAD: build_pad(", "case PG_XEDIT: build_xedit("):
            self.assertIn(f, L)
        self.assertIn('"TAP TO FEEL \\xC2\\xB7 HOLD TO EDIT"', L)
        for sec in ('"IMPACTS"', '"NOTIFICATIONS"', '"PUFFS"'):
            self.assertIn(sec, L)
        self.assertIn('nav_card(pg, "Feel pad"', L)

    def test_sliders_opted_out_of_standard_clicks(self):
        L = self.LAB
        self.assertIn("si->quiet = ss->quiet = true;", L)
        self.assertIn("if (!s->quiet) ui_detent_begin(", L)
        self.assertIn("&& !s->quiet) ui_detent_move(", L)
        self.assertIn("si->done = ss->done = x_done;", L)
        self.assertIn("lv_obj_add_flag(s_pad, LV_OBJ_FLAG_CLICKABLE | UI_PRESS_OWN_HAPTIC | UI_DRAG_OWN_VERTICAL);", L)
        self.assertNotIn("ui_detent", L[L.index("static void pad_cb"):L.index("static void pad_save_cb")])

    def test_pad_rate_limits(self):
        L = build("haptic_event.c")
        self.assertFalse(L.hx_pad_should_play(24, 500))   # not far enough
        self.assertFalse(L.hx_pad_should_play(200, 59))   # too soon
        self.assertTrue(L.hx_pad_should_play(25, 60))
        self.assertIn("if (hx_pad_should_play(travel, (int)((now - s_pad_at) / 1000))) {", self.LAB)


class SelectionIsTheClick(unittest.TestCase):
    """Owner, 17 Dec 2:01 PM: Experimental's Selection is the click everywhere: every tap, the slider
    detents, the prize-wheel ticks, the touch buzzes and the UI (every tap) row."""

    def test_call_sites(self):
        u = (FW / "ui_micro.c").read_text()
        self.assertIn('haptic_click("tap", true);', u)
        self.assertIn('haptic_click("detent", false);', u)
        self.assertIn("haptic_click(HL_CLICK, true);", u)
        self.assertIn('if (!strcmp(preset, HL_CLICK)) { haptic_click("micro", false); return; }', u)
        lab = (FW / "haptic_lab.c").read_text()
        self.assertIn("haptic_click(HL_CLICK, true);", lab)

    def test_click_plays_selection_with_its_edits(self):
        h = (FW / "haptic.c").read_text()
        body = h[h.index("bool haptic_click("):]
        body = body[:body.index("\n}\n")]
        self.assertIn('hx_named_index("selection")', body)
        self.assertIn("haptic_hx_edits(i, ed);", body)
        self.assertIn("sound ? hx_named(sel)->sound : HX_SOUND_NONE", body)   # Selection's click sound, either pattern
        self.assertIn('if (tap && !audio_click_ready()) audio_click_warm();', h)


class RealTime(unittest.TestCase):
    """Owner, 17 Dec 2:05 PM: feedback on touch-down, live sliders; the every-tap click on press outside
    lists that scroll, on release inside them."""

    def test_experimental_on_press(self):
        L = (FW / "haptic_lab.c").read_text()
        self.assertIn("lv_obj_add_event_cb(c, x_row_cb, LV_EVENT_PRESSED, (void *)(intptr_t)item);", L)
        self.assertIn("lv_obj_add_event_cb(c, x_row_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)item);", L)
        self.assertIn("lv_obj_add_event_cb(b, x_bar_cb, LV_EVENT_PRESSED, (void *)(intptr_t)k);", L)
        ch = L[L.index("static void x_changed(void)"):]
        ch = ch[:ch.index("\n}\n")]
        self.assertIn("hx_pad_should_play(HX_PAD_STEP_PX,", ch)   # live, at most every 60 ms
        self.assertIn("x_tap(", ch)

    def test_every_tap_on_press_outside_scrollers(self):
        u = (FW / "ui_micro.c").read_text()
        self.assertIn("lv_indev_add_event_cb(in, tap_press_cb, LV_EVENT_PRESSED, NULL);", u)
        self.assertIn("if (in_scroller(o)) return;", u)
        self.assertIn("if (s_tapped_on_press) return;", u)


class OldPresetsUntouched(unittest.TestCase):
    """The Haptics app's presets and the firmware's patterns, byte for byte as at phase 2's start (ffd6fa3)."""
    def test_digest(self):
        L = build("haptic_lab_logic.c", "haptic_logic.c")
        h = hashlib.sha256()
        L.hl_preset_count.restype = ctypes.c_int
        class LStep(ctypes.Structure):
            _fields_ = [("level", ctypes.c_int16), ("ms", ctypes.c_uint16)]
        class Preset(ctypes.Structure):
            _fields_ = [("name", ctypes.c_char_p), ("sub", ctypes.c_char_p), ("brake", ctypes.c_bool),
                        ("n", ctypes.c_uint8), ("s", LStep * 32)]
        class Step(ctypes.Structure):
            _fields_ = [("level", ctypes.c_uint8), ("ms", ctypes.c_uint16)]
        class Pattern(ctypes.Structure):
            _fields_ = [("name", ctypes.c_char_p), ("n", ctypes.c_uint8), ("steps", Step * 8)]
        L.hl_preset.restype = ctypes.POINTER(Preset)
        L.haptic_pattern.restype = ctypes.POINTER(Pattern)
        for i in range(L.hl_preset_count()):
            p = L.hl_preset(i).contents
            h.update(p.name + b"|" + bytes([p.brake, p.n]) + b"".join(
                p.s[k].level.to_bytes(2, "little", signed=True) + p.s[k].ms.to_bytes(2, "little") for k in range(p.n)))
        i = 0
        while L.haptic_pattern(i):
            p = L.haptic_pattern(i).contents
            h.update(p.name + bytes([p.n]) + b"".join(bytes([p.steps[k].level]) + p.steps[k].ms.to_bytes(2, "little")
                                                        for k in range(p.n)))
            i += 1
        self.assertEqual(h.hexdigest(), DIGEST)


DIGEST = "01ae530de57b0ccf80a1db13361d477a449b180b5ebe8935ec0bec29c7fffb7d"   # Long and Silent, three gone (18 Dec)

if __name__ == "__main__":
    unittest.main()
