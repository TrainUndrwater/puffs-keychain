"""A request to the Mac lost in a Wi-Fi drop goes out once more, if twice does no harm; and an alert marked done or cleared stays so."""
import ctypes
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
NO, UNSENT, SAFE = range(3)
KEPT, HAS_IT, GIVEN_UP = range(3)
I64 = ctypes.c_int64


class Mark(ctypes.Structure):
    _fields_ = [("id", ctypes.c_char * 24), ("a", ctypes.c_char * 8), ("since", I64), ("at", I64), ("tries", ctypes.c_int), ("refused", ctypes.c_int)]


class Marks(ctypes.Structure):
    _fields_ = [("m", Mark * 16)]


def setup():
    so = Path(tempfile.mkdtemp()) / "a.so"
    subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Werror", "-o", str(so), str(FW / "again_logic.c")], check=True)
    c = ctypes.CDLL(str(so))
    c.again_kind.argtypes = [ctypes.c_bool, ctypes.c_char_p, ctypes.POINTER(ctypes.c_char_p)]
    c.again_may.argtypes = [ctypes.c_int, ctypes.c_bool, ctypes.c_int, ctypes.c_bool]
    c.again_may.restype = ctypes.c_bool
    c.marks_add.argtypes = [ctypes.POINTER(Marks), ctypes.c_char_p, ctypes.c_char_p, I64]
    c.marks_due.argtypes = [ctypes.POINTER(Marks), I64]
    c.marks_due.restype = ctypes.POINTER(Mark)
    c.marks_answer.argtypes = [ctypes.POINTER(Marks), ctypes.c_char_p, ctypes.c_int, I64]
    c.marks_has.argtypes = [ctypes.POINTER(Marks), ctypes.c_char_p]
    c.marks_has.restype = ctypes.c_bool
    return c


C = setup()


def kind(path, post=True):
    return C.again_kind(post, path.encode(), None)


class Lists(unittest.TestCase):
    NEVER = ("/music/act?a=next&v=", "/music/act?a=prev&v=", "/watch/act?id=w1&a=yes", "/live/call?voice=x", "/ask",
             "/music/room?everywhere=1", "/music/room?toggle=1&name=Den", "/music/act?a=toggle&v=", "/music/act?a=volup&v=5",
             "/music/act?a=voldown&v=5", "/music/act?a=louder&v=")
    IF_UNSENT = ("/music/act?a=play&v=", "/music/play?id=3&room=Den", "/watch/act?id=v1&a=confirm")
    TWICE_IS_ONCE = ("/music/act?a=pause&v=", "/music/act?a=vol&v=20&g=3&from=18", "/music/act?a=svol&v=9&room=Den",
                     "/music/act?a=shuffle&v=1", "/music/act?a=repeat&v=all", "/music/room?join=1&name=Den",
                     "/music/room?leave=1&name=Den", "/music/room?name=Den", "/watch/act?id=v1&a=stop", "/watch/act?id=v1&a=cancel",
                     "/watch/act?id=v1&a=pause", "/watch/act?id=v1&a=resume", "/watch/settings", "/camera/settings?k=night&on=1")

    def test_the_lists(self):
        for paths, want in ((self.NEVER, NO), (self.IF_UNSENT, UNSENT), (self.TWICE_IS_ONCE, SAFE)):
            for p in paths:
                self.assertEqual(kind(p), want, p)
        for p in ("/music/recents", "/music/rooms", "/music/limits", "/music/art?u=x&s=176", "/camera/app", "/camera/frame?id=c1&f=still"):
            self.assertEqual(kind(p, post=False), SAFE, p)
            self.assertEqual(kind(p), NO, p)                       # the same words as a POST: on no list

    def test_on_no_list_is_never_sent_again(self):
        for p in ("", "/", "/music/act", "/music/act?a=", "/music/act?a=nextish", "/music/act?a=playlist", "/music/act?v=a=pause",
                  "/music/action?a=pause", "/watch/act?a=clear_all&at_ms=1", "/watch/act?id=x&a=done", "/watch/draft", "/batlog",
                  "/mynotes/asks", "/household", "/live/found", "/music/first", "/music/test", "/draw", "/mail/send"):
            self.assertEqual(kind(p), NO, p)
        for p in ("/music", "/watch", "/camera/pending", "/camera/frame?id=c1&i=4&f=jpg", "/ota/image", "/watch/say?id=x"):
            self.assertEqual(kind(p, post=False), NO, p)

    def test_a_rooms_name_changes_nothing(self):
        """what a room is called comes encoded: no & of its own"""
        self.assertEqual(kind("/music/act?a=svol&v=9&room=a%3Dnext"), SAFE)
        self.assertEqual(kind("/music/play?id=3&room=a%3Dpause"), UNSENT)

    def test_when(self):
        may = C.again_may
        for k in (NO, UNSENT, SAFE):
            for left in (False, True):
                for st in (0, 200, 401, 404, 500):
                    self.assertFalse(may(k, left, st, False))      # Wi-Fi was fine: the Mac didn't answer
                    want = st in (0, 200) and (k == SAFE or (k == UNSENT and not left))
                    self.assertEqual(may(k, left, st, True), want)

    def test_log_names_hold_no_room_or_id(self):
        n = ctypes.c_char_p()
        C.again_kind(True, b"/music/act?a=svol&v=9&room=Den", ctypes.byref(n))
        self.assertEqual(n.value, b"a speaker's volume")


class Alerts(unittest.TestCase):
    def setUp(self):
        self.q = Marks()

    def due(self, now):
        d = C.marks_due(self.q, now)
        return (d.contents.id.decode(), d.contents.a.decode()) if d else None

    def test_lost_then_heard(self):
        C.marks_add(self.q, b"c1", b"done", 1000)
        self.assertEqual(self.due(1000), ("c1", "done"))           # at once
        self.assertEqual(C.marks_answer(self.q, b"c1", 0, 1500), KEPT)
        self.assertTrue(C.marks_has(self.q, b"c1"))                # the list that still has it doesn't bring it back
        self.assertIsNone(self.due(3000))
        self.assertEqual(self.due(3500), ("c1", "done"))           # soon once, then every 30 s
        self.assertEqual(C.marks_answer(self.q, b"c1", 0, 3500), KEPT)
        self.assertIsNone(self.due(33000))
        self.assertEqual(C.marks_answer(self.q, b"c1", 200, 33600), HAS_IT)
        self.assertFalse(C.marks_has(self.q, b"c1"))
        self.assertIsNone(self.due(10**9))

    def test_a_mac_off_for_long_loses_none(self):
        for i in range(12):
            C.marks_add(self.q, b"a%d" % i, b"no", i)
        now = 10000
        for _ in range(3000):
            d = self.due(now)
            if d:
                C.marks_answer(self.q, d[0].encode(), 0, now)
            now += 1000
        got = set()
        for _ in range(100):
            d = self.due(now)
            if d:
                got.add(d[0])
                C.marks_answer(self.q, d[0].encode(), 200, now)
            now += 1000
        self.assertEqual(len(got), 12)

    def test_refused_is_given_up(self):
        C.marks_add(self.q, b"x", b"done", 0)
        r = [C.marks_answer(self.q, b"x", 401, i) for i in range(5)]
        self.assertEqual(r, [KEPT] * 4 + [GIVEN_UP])
        self.assertFalse(C.marks_has(self.q, b"x"))
        C.marks_add(self.q, b"y", b"done", 0)                      # never an answer: a day
        self.assertEqual(C.marks_answer(self.q, b"y", 0, 86399999), KEPT)
        self.assertEqual(C.marks_answer(self.q, b"y", 0, 86400000), GIVEN_UP)

    def test_full_and_twice(self):
        for i in range(20):
            C.marks_add(self.q, b"a%d" % i, b"no", i)
        self.assertEqual([C.marks_has(self.q, b"a%d" % i) for i in range(20)], [False] * 4 + [True] * 16)
        C.marks_add(self.q, b"a19", b"done", 50)
        self.assertEqual(sum(1 for m in self.q.m if m.id == b"a19"), 1)

    def test_the_bridge_hears_it_twice_unharmed(self):
        import sys
        import threading
        sys.path.insert(0, str(ROOT / "companion"))
        import puffs_watch
        w = puffs_watch.Watcher.__new__(puffs_watch.Watcher)
        w.lock, w._save = threading.RLock(), lambda: None
        w.state = {"items": [{"id": i} for i in ("a", "b", "c")], "drafts": [{"id": "a", "done": False}]}
        for _ in range(2):
            w.done("a")
            w.answer_no("b")
        self.assertEqual(w.state["items"], [{"id": "c"}])


class Waits(unittest.TestCase):
    """again.c's own wait, its clock and Wi-Fi made up."""
    H = {"esp_timer.h": "#include <stdint.h>\nextern int64_t T; static inline int64_t esp_timer_get_time(void) { return T * 1000; }",
         "freertos/FreeRTOS.h": "#define pdMS_TO_TICKS(x) (x)", "freertos/task.h": "#include <stddef.h>\nvoid vTaskDelay(int);",
         "sync.h": "#include <stdbool.h>\n#include <stdint.h>\nint64_t sync_lost_at(void); bool sync_connected(void), sync_moving(void), sync_enabled(void);",
         "use_log.h": "void use_log(const char *, ...);"}
    MAIN = r'''
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include "sync.h"
#include "again.h"
int64_t T = 10000; static int64_t back, tap;
void vTaskDelay(int ms) { T += ms; }
int64_t sync_lost_at(void) { return 9900; }
bool sync_connected(void) { return T >= back; }
bool sync_moving(void) { return false; }
bool sync_enabled(void) { return true; }
void use_log(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); putchar('|'); }
static bool newer(void) { return T >= tap; }
int main(int c, char **v) { back = atoi(v[2]); tap = atoi(v[3]); bool r = again_due(true, v[1], 9000, true, 0, newer); printf("%d %lld", r, (long long)T - 10000); }
'''

    def setUp(self):
        d = Path(tempfile.mkdtemp())
        (d / "freertos").mkdir()
        for n, s in self.H.items():
            (d / n).write_text(s + "\n")
        (d / "m.c").write_text(self.MAIN)
        self.exe = d / "m"
        for n in ("again.c", "again_logic.c", "again.h", "again_logic.h"):
            (d / n).write_text((FW / n).read_text())
        subprocess.run(["cc", "-I", str(d), "-o", str(self.exe), *(str(d / n) for n in ("m.c", "again.c", "again_logic.c"))], check=True)

    def run_(self, path, back, tap):
        out = subprocess.check_output([str(self.exe), path, str(back), str(tap)], text=True)
        r, ms = out.split("|")[-1].split()
        return r == "1", int(ms)

    def test_back_in_time_or_not(self):
        self.assertEqual(self.run_("/music/act?a=vol&v=20", 12000, 99999), (True, 2050))
        ok, ms = self.run_("/music/act?a=vol&v=20", 99999, 99999)
        self.assertFalse(ok)
        self.assertLessEqual(ms, 5200)

    def test_a_newer_tap_ends_it_and_wins(self):
        ok, ms = self.run_("/music/act?a=vol&v=20", 12000, 11000)
        self.assertFalse(ok)
        self.assertLessEqual(ms, 1200)
        self.assertEqual(self.run_("/music/act?a=pause&v=", 10000, 10000), (False, 50))   # Wi-Fi back already: still out of date

    def test_what_may_not_go_again_waits_for_nothing(self):
        self.assertEqual(self.run_("/music/act?a=next&v=", 12000, 99999), (False, 0))
        self.assertEqual(self.run_("/music/act?a=play&v=", 12000, 99999), (False, 0))     # it had left


class Wired(unittest.TestCase):
    def test_one_place(self):
        for f in ("watch.c", "music.c"):
            s = (FW / f).read_text()
            self.assertEqual(s.count("again_due("), 1, f)
            self.assertEqual(len(re.findall(r"got = request_once\(", s)), 2, f)     # the first, and one more: never a third
            i = s.index("again_due(")
            self.assertLess(i, s.index("again_said(", i))
        a = (FW / "again.c").read_text()
        self.assertLess(a.index("return false;   // (most of them: no wait at all)"), a.index("vTaskDelay"))
        self.assertIn('"again_logic.c"', (FW / "CMakeLists.txt").read_text())

    def test_marks_wait_while_the_mac_is_off_or_at_night(self):
        self.assertIn("if (sync_connected() && !s_night && !mac_known_offline()) marks_send(buf, WBUF);", (FW / "watch.c").read_text())

    def test_the_practice_taps_an_alert_nobody_has(self):
        self.assertIn('post_job(J_ACT, "test-none", "done")', (FW / "watch.c").read_text())
        self.assertIn('if (!strncmp(what, "donetest ", 9)) return watch_done_practice(', (FW / "nav.c").read_text())

    def test_alerts(self):
        w = (FW / "watch.c").read_text()
        act = w[w.index("        case J_ACT:\n"):]
        self.assertLess(act.index("if (mark_is(j.arg)) {"), act.index("request(path,"))
        p = w[w.index("static void parse_summary("):]
        self.assertLess(p.index("local_cam_gone(w->id);"), p.index("marks_has(&s_marks, w->id)"))   # cameras' are in no count


if __name__ == "__main__":
    unittest.main()
