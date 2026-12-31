"""Every button tap plays the tap buzz, Experimental's named Warning (owner, 20 Dec 3:29 PM; 7:01 PM: "the
default vibration for all button taps including things like Tell Puffs", and the Click buzz switch gone).
Haptics home: Strength, Click volume, "0% = no click sound", Experimental, Taps, Settings."""
import ctypes
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


class ClickBuzzLogic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "hl.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "haptic_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.haptic_click_is_buzz.argtypes = [ctypes.c_char_p]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_only_taps(self):
        f = self.lib.haptic_click_is_buzz
        self.assertTrue(f(b"tap"))
        for other in (b"detent", b"text", b"micro", b"UI (every tap)"):
            self.assertFalse(f(other), other)            # slider detents, ticks, text ticks stay Selection
        self.assertFalse(f(None))


class QuickBuzzesNeverTouchTheCard(unittest.TestCase):
    """20 Dec: the player every tap uses wrote an events.log line to the SD card per buzz, the motor busy meanwhile."""

    def test_fifty_taps(self):   # both players' own logging lines, run 50 times
        h = (FW / "haptic.c").read_text()
        ends = []
        for var in ("name", "p->name"):
            i = h.index(f"    if (haptic_quick({var})) s_quick++;")
            j = h.index(f"(haptic_quick({var}) ? haptic_log_serial : storage_event)(", i)
            ends.append((h[i:h.index("\n", i)] + "\n    " + h[j:h.index("(", h.index("storage_event)", j)) ] + '("x");').replace("p->name", "name"))
        c = """#include <stdint.h>
extern int haptic_quick(const char *);
int s_quick, card, serial;
static void storage_event(const char *f, ...) { card++; }
static void haptic_log_serial(const char *f, ...) { serial++; }
int cards(void) { return card; }
int quick(void) { return s_quick; }
""" + "".join(f"void end{i}(const char *name) {{\n{e}\n}}\n" for i, e in enumerate(ends))
        with tempfile.TemporaryDirectory() as d:
            src, so = Path(d) / "q.c", Path(d) / "q.so"
            src.write_text(c)
            subprocess.run(["cc", "-w", "-shared", "-fPIC", "-o", str(so), str(src), str(FW / "haptic_logic.c")], check=True)
            L = ctypes.CDLL(str(so))
            click = re.search(r'#define HL_CLICK "([^"]+)"', (FW / "haptic_lab_logic.h").read_text()).group(1)
            for end in (L.end0, L.end1):
                for i in range(50):
                    end([b"tap", b"detent", b"text", b"micro", click.encode()][i % 5])
            self.assertEqual((L.cards(), L.quick()), (0, 100))
            for n in (b"warning", b"thinking", b"purr"):
                L.end1(n)
            self.assertEqual((L.cards(), L.quick()), (3, 100))   # the others keep their line
        self.assertEqual(h.count("storage_event(\"haptic: %s"), 0)   # none left that writes every time

    def test_every_quick_name_is_one(self):   # a new haptic_click() name must be listed too
        names = set(re.findall(r'haptic_click\("(\w+)"', (FW / "ui_micro.c").read_text() + (FW / "haptic_lab.c").read_text()))
        body = (FW / "haptic_logic.c").read_text()
        body = body[body.index("int haptic_quick("):][:300]
        for n in names:
            self.assertIn(f'"{n}"', body)

    def test_counted_in_the_minute_tick(self):
        m = (FW / "main.c").read_text()
        self.assertIn('nap %u taps %u mstk %u"', m)
        self.assertIn("uint32_t taps_now = haptic_quick_count();", m)


class BuzzesThatGoWrongAreSaid(unittest.TestCase):
    """Owner, 20 Dec 1:49 PM: inconsistent vibration, and the Mac's log had nothing about buzzes. battery.log now has a
    minute's count (cut, slow, fault, skipped, dropped, how long taps took) and a line for one that went wrong."""

    def test_which_are_odd(self):
        with tempfile.TemporaryDirectory() as d:
            so = Path(d) / "h.so"
            subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "haptic_logic.c")], check=True)
            f = ctypes.CDLL(str(so)).haptic_buzz_odd
            self.assertEqual(f(3, 3, 40, 45, 0), 0)
            self.assertEqual(f(3, 3, 40, 61, 0), ord("s"))
            self.assertEqual(f(2, 3, 40, 20, 0), ord("c"))
            self.assertEqual(f(2, 3, 40, 90, 8), ord("f"))   # the chip's fault says most

    def test_bus_drops_are_counted_as_dropped(self):
        # 27 Dec 20:04: 8 "buzz dropped ... stop failed" lines, and the minute's summary said 10 cut, 0 dropped
        with tempfile.TemporaryDirectory() as d:
            so = Path(d) / "h.so"
            subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "haptic_logic.c")], check=True)
            f = ctypes.CDLL(str(so)).haptic_buzz_kind
            self.assertEqual(f(0, 3, 40, 40, 0, 1), ord("d"))   # cut at step 0 by the timeout: dropped, not cut
            self.assertEqual(f(3, 3, 40, 90, 8, 1), ord("d"))
            self.assertEqual(f(2, 3, 40, 20, 0, 0), ord("c"))   # otherwise as before
            self.assertEqual(f(3, 3, 40, 45, 0, 0), 0)
        h = (FW / "haptic.c").read_text()
        t = h[h.index("static void tally("):]
        t = t[:t.index("\n}\n")]
        self.assertIn("haptic_buzz_kind(done, n, want, took, ev & DA_BROKEN_MASK, dropped)", t)
        self.assertIn("if (odd == 'd') s_tally.dropped++;", t)
        g = h[h.index("static bool buzz_guard_end("):]
        g = g[:g.index("\n}\n")]
        self.assertLess(g.index("if (e != ESP_OK) {"), g.index("TALLY(stuck);"))
        self.assertIn('%u dropped (%u stuck)', (FW / "main.c").read_text())
        self.assertIn("|| out->stuck;", h)

    def test_the_rated_ceiling_is_no_fault(self):   # 0x20 on 5 of 6 good taps at strength 100, 20 Dec 9:07 PM
        with tempfile.TemporaryDirectory() as d:
            src, so = Path(d) / "m.c", Path(d) / "m.so"
            src.write_text('#include "haptic_logic.h"\nint broken(int ev) { return (ev & DA_BROKEN_MASK) != 0; }\n')
            subprocess.run(["cc", "-w", "-shared", "-fPIC", "-I", str(FW), "-o", str(so), str(src)], check=True)
            f = ctypes.CDLL(str(so)).broken
            self.assertEqual([f(e) for e in (0x00, 0x20, 0x10, 0x40, 0x80, 0xA0)], [0, 0, 1, 1, 1, 1])
        h = (FW / "haptic.c").read_text()
        self.assertIn("haptic_buzz_kind(done, n, want, took, ev & DA_BROKEN_MASK, dropped)", h)
        self.assertIn("if (ev & DA_BROKEN_MASK) s_faults++;", h)

    def test_every_player_drop_and_skip_is_counted(self):
        h = (FW / "haptic.c").read_text()
        self.assertEqual(len(re.findall(r"^    tally\(", h, re.M)), 2)   # both players
        self.assertEqual(h.count("TALLY(dropped)"), 3)
        self.assertIn("haptic_skipped();", (FW / "ui_micro.c").read_text())
        body = h[h.index("static void tally("):h.index("static void play_seq(")]
        self.assertNotIn("storage_event", body)   # never the SD card from the motor's task
        self.assertIn("now - said_at < 1000000", body)

    def test_in_the_minute(self):
        m = (FW / "main.c").read_text()
        self.assertIn("if (haptic_tally_take(&b)) {", m)
        self.assertIn('"buzz: %u named, %u cut, %u slow, %u fault, %u skipped, %u dropped (%u stuck), tap %u-%u ms, str %d, supply %d mV"', m)


class OneTapOneBuzz(unittest.TestCase):
    """Owner, 20 Dec 1:49 PM: tapping in Messages gave a hard long buzz, then a short one. A tap's Silent on is
    the only buzz for 300 ms: the equalizer's Thinking (the mic tap) and text ticks wait it out. A model of
    the paths, on the real gate functions: a tap at t=0, then everything that can ask for a buzz after it."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "hl.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "haptic_logic.c")], check=True)
        L = cls.lib = ctypes.CDLL(str(so))
        L.haptic_quiet_after_tap.argtypes = [ctypes.c_longlong, ctypes.c_longlong]
        L.haptic_tap_ok.argtypes = [ctypes.c_int, ctypes.c_longlong, ctypes.c_longlong]
        L.haptic_click_is_buzz.argtypes = [ctypes.c_char_p]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_tap(self, extra):
        """A tap at 0 (touch-down) with its CLICKED re-tap at 60 ms, plus extra (t_us, kind) asks.
        Returns what plays: the tap buzz for each allowed tap, else the extra's own pattern."""
        L, played, tap_at, busy_until = self.lib, [], 0, 0
        asks = [(0, "tap"), (60000, "tap")] + extra
        for t, kind in sorted(asks):
            busy = t < busy_until
            if kind == "tap":
                if L.haptic_tap_ok(busy, t, tap_at if tap_at else -10**9):
                    tap_at = t or 1
                    played.append((t, "tap buzz" if L.haptic_click_is_buzz(b"tap") else "Selection"))
                    busy_until = t + 132000   # about as long as the buzz
            elif not busy and not L.haptic_quiet_after_tap(t, tap_at):
                played.append((t, kind))
        return played

    def test_messages_mic_tap(self):
        # the mic tap opens listening: the equalizer's Thinking ~40-200 ms later, your words' text ticks after
        got = self.run_tap([(40000, "thinking"), (150000, "thinking"), (200000, "text"), (290000, "text")])
        self.assertEqual(got, [(0, "tap buzz")])
        self.assertEqual([k for t, k in got if t < 300000], ["tap buzz"])

    def test_after_the_quiet_window_text_ticks_again(self):
        got = self.run_tap([(450000, "text")])
        self.assertEqual(got, [(0, "tap buzz"), (450000, "text")])

    def test_equalizer_without_a_tap_still_plays_thinking(self):
        self.assertFalse(self.lib.haptic_quiet_after_tap(5_000_000, 0))   # never tapped (the talk button)
        self.assertFalse(self.lib.haptic_quiet_after_tap(5_000_000, 1_000_000))

    def test_wired_in(self):
        s = (FW / "sprites.c").read_text()
        self.assertIn("!ui_micro_tap_quiet()) haptic_play_named(\"thinking\");", s)
        u = (FW / "ui_micro.c").read_text()
        self.assertIn("bool ui_micro_tap_quiet(void) { return haptic_quiet_after_tap(esp_timer_get_time(), s_tap_at); }", u)
        self.assertIn("tw_tick_ok(now, at, TEXT_GAP_MS, cam_quiet_now(), haptic_strength() == 0, finger, haptic_busy() || ui_micro_tap_quiet())", u)


class ClickBuzzPresence(unittest.TestCase):
    def test_home_order(self):
        src = (FW / "haptic_lab.c").read_text()
        home = src[src.index("static void build_home(lv_obj_t *pg)"):]
        home = home[:home.index("\n}\n")]
        # Strength and Click volume first, then one Advanced row (owner, 21 Dec 12:53 PM)
        order = ['"Strength"', "click_vol_slider(pg);", '"0% = no click sound"', 'nav_card(pg, "Advanced"']
        at = [home.index(k) for k in order]
        self.assertEqual(at, sorted(at))
        self.assertNotIn('nav_card(pg, "Taps"', home)
        adv = src[src.index("static void build_adv(lv_obj_t *pg)"):]
        adv = adv[:adv.index("\n}\n")]
        at = [adv.index(k) for k in ('nav_card(pg, "Experimental"', 'nav_card(pg, "Taps"', 'nav_card(pg, "Settings"')]
        self.assertEqual(at, sorted(at))

    def test_no_switch_left(self):
        for f in FW.glob("*.[ch]"):
            t = f.read_text()
            for gone in ('"Click buzz"', '"click_buzz"', "cbuzz_m1", "haptic_set_click_buzz", "haptic_click_buzz("):
                self.assertNotIn(gone, t, f.name)

    def test_the_tap_is_warning(self):
        h = (FW / "haptic.c").read_text()
        click = h[h.index("bool haptic_click(const char *as, bool sound)"):]
        click = click[:click.index("\n}\n")]
        # the tap is Experimental's named Warning (owner, 20 Dec 3:29 PM; Silent on before), with its saved edits
        self.assertIn('int i = haptic_click_is_buzz(as) ? hx_named_index("warning") : sel;', click)
        self.assertNotIn('hx_named_index("silent.on")', click)
        self.assertIn("haptic_hx_edits(i, ed);", click)
        self.assertIn("hx_apply(d, ed, ev)", click)
        self.assertNotIn("HL_SILENT", click)                             # not the Taps preset / Silent pill
        self.assertNotIn("HAPTIC_SILENT_ON", click)
        self.assertIn("sound ? hx_named(sel)->sound : HX_SOUND_NONE", click)   # the tap's click sound
        ev = (FW / "haptic_event.c").read_text()
        self.assertIn('P("warning", HX_SOUND_NONE, E_WARNING),', ev)  # the named row it plays
        task = h[h.index("} else if (id == HAPTIC_SILENT_ON) {"):][:300]
        self.assertIn("haptic_lab_seq(HL_SILENT, &q);", task)           # the Silent pill: unchanged

    def test_quick_taps_never_queue(self):
        u = (FW / "ui_micro.c").read_text()
        self.assertIn("if (!haptic_tap_ok(haptic_busy(), now, s_tap_at)) return false;", u)

    def test_blocked_on_press_tries_again_on_release(self):
        u = (FW / "ui_micro.c").read_text()
        self.assertIn("    s_tapped_on_press = tap_now();", u)   # a text tick in the way: no lost buzz

    def test_pills_buzz(self):   # (Add context over the video, owner 22 Dec 9:11 AM; the pills in Messages buzz the same way)
        c = (FW / "cam_alert.c").read_text()
        hint = c[c.index("lv_obj_set_ext_click_area(s_hint, 16);"):][:400]
        self.assertIn("ui_press_add(s_hint);", hint)              # on the player: the shared press, so the shared tap
        self.assertNotIn("OWN_HAPTIC", hint)
        n = (FW / "nav.c").read_text()
        self.assertIn("ui_micro_answer_play(lv_event_get_target(e));", n)   # in Messages: its buzz comes from here...
        u = (FW / "ui_micro.c").read_text()
        play = u[u.index("void ui_micro_answer_play(lv_obj_t *btn)"):]
        self.assertLess(play.index("ui_micro_tap();"), play.index("return;"))   # ...whatever the pill is

    def test_the_buzz_comes_before_the_buttons_action(self):
        """The drawer's Messages tile buzzed late and stretched (20 Dec 7:16 PM): its opening ran first, and the
        screen's drawing held the motor's task up. Every tile now gets the one tap buzz, at once, and no other."""
        p, n, h = ((FW / f).read_text() for f in ("ui_press.c", "nav.c", "haptic.c"))
        self.assertIn("lv_obj_add_event_cb(o, press_cb, LV_EVENT_CLICKED | LV_EVENT_PREPROCESS, NULL);", p)
        self.assertIn("    ui_press_click(o);", p[p.index("void ui_press_add(lv_obj_t *o)"):][:400])
        self.assertIn('"haptic", 10240, NULL, 11, &s_task, 1, MALLOC_CAP_SPIRAM)', h)
        for f in ("static lv_obj_t *icon_tile(", "static void tile_cb(lv_event_t *e)", "static void tile_open(int which)\n{"):
            b = n[n.index(f):]
            b = b[:b.index("\n}\n")]
            self.assertNotRegex(b, r"haptic|ui_micro|OWN_HAPTIC")
        self.assertIn("ui_press_add(t);", n[n.index("static lv_obj_t *icon_tile("):][:1400])

    def test_taps_the_hook_skips(self):
        """As wide as the screen, so the touch-wide hook leaves them alone: each asks for the buzz itself."""
        c, n, w = ((FW / f).read_text() for f in ("cam_alert.c", "nav.c", "watch.c"))
        tap = c[c.index("static void tap_cb(lv_event_t *e)"):]
        self.assertLess(tap.index("ui_micro_tap();"), tap.index("leave(false);"))
        self.assertIn("pals_choose_cb(NULL);", n[n.index("ui_micro_tap();   // a whole-screen panel"):][:140])
        self.assertIn("{ s_pal_go = tap; ui_micro_tap(); }", n)
        for cb in ("list_page_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1", "every_cycle_cb, LV_EVENT_CLICKED, NULL"):
            self.assertIn("ui_press_click(r);", w[:w.index("lv_obj_add_event_cb(r, " + cb)][-130:])

    def test_haptics_rows_keep_their_own(self):
        """The Haptics app's buttons buzz too now, but nothing that plays a pattern gets the tap buzz over it."""
        s = (FW / "haptic_lab.c").read_text()
        for line in ("ui_press_own_haptic(c);   // the row plays its own pattern", "ui_press_own_haptic(s_res_card);",
                     "ui_press_own_haptic(b);   // Feel it"):
            self.assertEqual(s.count(line), 1, line)
        self.assertEqual(s.count("ui_press_own_haptic(fb);"), 2)
        self.assertIn("ui_press_own_haptic(s_incog_pill);", (FW / "nav.c").read_text())   # Silent on / off

    def test_volume_zero_no_sound(self):
        a = (FW / "audio.c").read_text()
        at = a[a.index("bool audio_click_at(bool tap)"):]
        self.assertIn("if (audio_click_volume() == 0) return false;", at[:at.index("\n}\n")])
        self.assertIn("if (IS_TICK(v) && audio_click_volume() == 0) continue;", a)


if __name__ == "__main__":
    unittest.main()
