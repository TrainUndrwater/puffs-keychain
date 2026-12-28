"""26 Dec real use: 7 of 32 Alerts pulls ran under 20 fps, all "live (no room for its picture)" with the list
built at the pull (148-218 ms); warm pulls ran 27-39 fps. The list is now kept built ahead on an idle home,
whatever the picture, so a pull only draws. alerts_ahead_logic.c (with drag_logic.c) is compiled and run here."""
import ctypes, pathlib, subprocess, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
WATCH = (FW / "watch.c").read_text()


class Ahead(ctypes.Structure):
    _fields_ = [("home_free", ctypes.c_bool), ("busy", ctypes.c_bool), ("pulling", ctypes.c_bool),
                ("warm", ctypes.c_bool), ("ready", ctypes.c_bool), ("idle_ms", ctypes.c_longlong),
                ("since_ms", ctypes.c_longlong), ("psram_free", ctypes.c_longlong)]


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i)]


class Lib(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        so = d / "ahead.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-I", str(FW), "-o", str(so),
                        str(FW / "alerts_ahead_logic.c"), str(FW / "drag_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.alerts_list_ready.argtypes = [ctypes.c_bool, ctypes.c_int, ctypes.c_bool, ctypes.c_bool, ctypes.c_bool,
                                              ctypes.c_longlong]
        cls.lib.alerts_list_ready.restype = ctypes.c_bool
        cls.lib.alerts_ahead_fill.argtypes = [ctypes.POINTER(Ahead)]
        cls.lib.alerts_ahead_fill.restype = ctypes.c_bool


class Device:
    """watch.c's state as far as the decision goes: list_fill, list_open (page 3), a poll, the tick."""
    def __init__(self, lib):
        self.lib = lib
        self.t = 0
        self.sig = 1                      # alerts_sig() now
        self.filled_page, self.filled_sig, self.filled_grad, self.filled_ms = -1, 0, False, 0
        self.stale = True
        self.grad = True                  # the bands are made (Messages' at boot)
        self.home, self.busy, self.warm, self.pulling = True, False, False, False
        self.touch = 0
        self.ahead_ms = -1
        self.psram = 900 * 1024
        self.builds = []                  # "ahead" or "pull"

    def ready(self):
        same = self.filled_page == 3 and self.sig == self.filled_sig
        return self.lib.alerts_list_ready(self.stale, self.filled_page, same, self.filled_grad, self.grad,
                                          self.t - self.filled_ms)

    def fill(self, page, why):
        self.stale = False
        if page == 3:
            self.filled_sig = self.sig
        self.filled_page, self.filled_grad, self.filled_ms = page, self.grad, self.t
        self.builds.append(why)

    def alert(self):                      # a poll with something new, Alerts not open (watch_tick)
        self.sig += 1
        self.stale = True

    def tick(self, ms=100):               # warm_tick's last branch, list_ahead_tick
        self.t += ms
        a = Ahead(self.home, self.busy, self.pulling, self.warm, False, self.t - self.touch,
                  -1 if self.ahead_ms < 0 else self.t - self.ahead_ms, self.psram)
        if not self.lib.alerts_ahead_fill(ctypes.byref(a)):
            return
        a.ready = self.ready()
        if not self.lib.alerts_ahead_fill(ctypes.byref(a)):
            return
        self.ahead_ms = self.t
        if not self.ready():              # list_open(3) keeps a ready list
            self.fill(3, "ahead")

    def idle(self, ms):
        for _ in range(ms // 100):
            self.tick()

    def pull(self):                       # watch_pull_begin: list_open(3) -> built at the pull, or ready
        self.touch = self.t
        built = not self.ready()
        if built:
            self.fill(3, "pull")
        return "built" if built else "ready"


class Orders(Lib):
    def dev(self):
        return Device(self.lib)

    def test_first_stay_on_home_builds_it_once(self):
        d = self.dev()
        d.idle(3000)
        self.assertEqual(d.builds, ["ahead"])
        d.idle(30000)
        self.assertEqual(d.builds, ["ahead"])            # never again while nothing changes
        self.assertEqual(d.pull(), "ready")

    def test_alert_arrives_then_pull(self):
        d = self.dev()
        d.idle(3000)
        d.alert()
        d.idle(1500)                                       # home untouched a moment: built again, hidden
        self.assertEqual(d.builds, ["ahead", "ahead"])
        self.assertEqual(d.pull(), "ready")

    def test_alert_then_pull_at_once_still_builds(self):   # the one order it can't cover: no idle moment between
        d = self.dev()
        d.idle(3000)
        d.alert()
        d.touch = d.t
        d.tick()
        self.assertEqual(d.pull(), "built")

    def test_pull_while_list_stale(self):
        d = self.dev()
        d.idle(3000)
        d.stale = True                                     # a poll, nothing new for Alerts: the same sig
        self.assertEqual(d.pull(), "ready")
        d2 = self.dev()
        d2.idle(3000)
        d2.t += 61000                                      # the ages a minute old and a new alert
        d2.alert()
        d2.touch = d2.t
        self.assertEqual(d2.pull(), "built")               # touched right before: as today

    def test_call_in_between(self):
        d = self.dev()
        d.idle(3000)
        d.busy = True                                      # a call (live_busy): nothing built during it
        d.alert()
        d.idle(10000)
        self.assertEqual(d.builds, ["ahead"])
        d.busy = False                                     # hung up, home idle
        d.idle(1500)
        self.assertEqual(d.builds, ["ahead", "ahead"])
        self.assertEqual(d.pull(), "ready")

    def test_home_left_and_back(self):
        d = self.dev()
        d.idle(3000)
        d.home = False
        d.fill(0, "watching")                              # Watching opened: the same list, another page
        d.alert()
        d.idle(5000)
        self.assertEqual(d.builds, ["ahead", "watching"])  # nothing ahead off home
        d.home = True
        d.touch = d.t
        d.idle(1500)
        self.assertEqual(d.builds[-1], "ahead")
        self.assertEqual(d.pull(), "ready")

    def test_ages_a_minute_old(self):
        d = self.dev()
        d.idle(3000)
        d.sig += 1                                          # "now" became "1m": kept for a minute, as list_open
        d.idle(2000)
        self.assertEqual(d.builds, ["ahead"])
        d.idle(60000)
        self.assertEqual(d.builds, ["ahead", "ahead"])
        self.assertEqual(d.pull(), "ready")

    def test_the_gradient_came_back(self):
        d = self.dev()
        d.grad = False
        d.idle(3000)
        d.grad = True
        d.idle(6000)
        self.assertEqual(d.builds, ["ahead", "ahead"])
        self.assertEqual(d.pull(), "ready")


class Rule(Lib):
    def fill(self, **kw):
        a = dict(home_free=True, busy=False, pulling=False, warm=False, ready=False, idle_ms=5000, since_ms=-1,
                 psram_free=900 * 1024)
        a.update(kw)
        return self.lib.alerts_ahead_fill(ctypes.byref(Ahead(**a)))

    def test_when(self):
        self.assertTrue(self.fill())
        self.assertFalse(self.fill(home_free=False))       # off home
        self.assertFalse(self.fill(busy=True))             # an ask, a call, the camera player
        self.assertFalse(self.fill(pulling=True))          # a pull (or its picture) under way
        self.assertFalse(self.fill(warm=True))             # warm_fill fills it itself
        self.assertFalse(self.fill(ready=True))            # nothing to do
        self.assertFalse(self.fill(idle_ms=500))           # a finger on home a moment ago
        self.assertFalse(self.fill(since_ms=500))         # one try ahead a second at most
        self.assertTrue(self.fill(since_ms=1500))
        self.assertFalse(self.fill(psram_free=200 * 1024)) # LVGL's pieces would go to internal RAM

    def test_ready_is_list_opens_own_rule(self):
        r = self.lib.alerts_list_ready
        self.assertTrue(r(False, 3, True, True, True, 999999))     # same alerts: kept, however old
        self.assertTrue(r(True, 3, True, True, True, 0))           # a poll with nothing new
        self.assertFalse(r(True, 3, False, True, True, 0))         # a new alert
        self.assertFalse(r(False, 0, True, True, True, 0))         # Watching
        self.assertFalse(r(False, 3, True, False, True, 0))        # the gradient under it changed
        self.assertFalse(r(False, 3, False, True, True, 61000))    # the ages a minute old
        self.assertFalse(r(False, -1, False, False, True, 0))      # never filled


class InTheBuild(unittest.TestCase):
    def test_wired(self):
        self.assertIn('"alerts_ahead_logic.c"', (FW / "CMakeLists.txt").read_text())
        w = body(WATCH, "static void warm_tick(bool home_free)")
        self.assertNotIn("list_ahead_tick", w)   # 27 Dec: nothing built ahead on an idle home (ALERTS_AHEAD_IDLE 0)
        self.assertIn("#define ALERTS_AHEAD_IDLE 0\n", WATCH)
        i = WATCH.index("static void list_ahead_tick(bool home_free, bool busy)")
        self.assertLess(WATCH.rindex("#if ALERTS_AHEAD_IDLE\n", 0, i), i)
        self.assertGreater(WATCH.index("#endif\n", i), i)
        t = body(WATCH, "static void list_ahead_tick(bool home_free, bool busy)")
        self.assertIn("alerts_ahead_fill(&a)", t)
        self.assertIn("a.ready = list_ready_for_pull();", t)
        r = body(WATCH, "static bool list_ready_for_pull(void)")
        self.assertIn("alerts_list_ready(s_list_stale, s_filled_page, same, s_filled_grad,", r)
        self.assertIn("list_refill_needed(s_list_stale && !same, s_filled_page, page, s_filled_grad, over_gradient(),", WATCH)

    def test_hidden_and_unbaked(self):
        a = body(WATCH, "static void list_ahead(void)")
        self.assertIn("list_open(3);", a)
        self.assertIn("if (s_fill_n != n0) cards_unbake();", a)
        self.assertIn("hide(s_list, true);", a)
        self.assertIn("stack_backdrop_off();", a)
        self.assertIn("s_view = W_NONE;", a)
        self.assertIn('use_log("alerts list ahead:', a)

    def test_pull_says_ready_or_built(self):
        p = body(WATCH, "void watch_pull_begin(void)")
        self.assertIn("uint32_t n0 = s_fill_n;", p)
        self.assertIn('list %s %d ms', p)
        self.assertIn('s_fill_n == n0 ? "ready" : "built"', p)
        self.assertIn("s_fill_n++;", body(WATCH, "static void list_fill(void)\n{"))

    def test_calls_still_drop_the_picture(self):   # caee3694
        self.assertIn("talk_busy() || live_busy() || camplay_busy() || cam_alert_showing()", WATCH)
        self.assertIn("watch_warm_free();", (FW / "live.c").read_text())


if __name__ == "__main__":
    unittest.main()
