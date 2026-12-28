"""28 Dec: an install over Wi-Fi took the face's two 424 KB frame blocks, so home showed no face for ~30 s with ~2 MB
of PSRAM free. The download's two 256 KB pieces now come from free PSRAM first (the face keeps moving); else the face
holds the frame it shows (a still) and lends its other block; else smaller pieces; the frames are borrowed only as the
last resort, so an install never fails on memory. "Updating" shows in the status pill meanwhile."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
KB = 1024
BIG = 256 * KB + 1
FRAME = 466 * 466 * 2 + 16
MOVING, STILL, BORROWED = 0, 1, 2
GET = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_size_t)
DROP = ctypes.CFUNCTYPE(None, ctypes.c_void_p)
VOID = ctypes.CFUNCTYPE(None)
BOOL = ctypes.CFUNCTYPE(ctypes.c_bool)


class Ops(ctypes.Structure):
    _fields_ = [("room", GET), ("make_room", ctypes.c_void_p), ("still", BOOL), ("lent", GET), ("borrow", BOOL),
                ("any", GET), ("drop", DROP)]


def body(src, head):
    s = src[src.index(head):]
    return s[:s.index("\n}\n")]


class Puffs:
    """PSRAM as a list of free holes (largest first), a 256 KB spare kept by room asks, and the face's two frame
    blocks. The face is 'moving' (both blocks), 'still' (one lent, the shown frame kept) or 'empty' (both gone)."""

    def __init__(self, holes, can_still=True, can_borrow=True, room_after=None):
        self.holes = sorted(holes, reverse=True)
        self.can_still, self.can_borrow, self.room_after = can_still, can_borrow, room_after
        self.face = "moving"
        self.free_frames = 0
        self.live = {}
        self.made_room = 0
        self.worst = "moving"   # the emptiest the face area got while the pieces were taken

    def _alloc(self, n, spare):
        for i, h in enumerate(self.holes):
            if h >= n + spare:
                self.holes[i] -= n
                return self._keep(n, ("heap", (i, n)))
        return None

    def _keep(self, n, tag):
        b = ctypes.create_string_buffer(1)
        a = ctypes.addressof(b)
        self.live[a] = (b, tag)
        return a

    def _frame(self, n):
        if self.free_frames and n <= FRAME:
            self.free_frames -= 1
            return self._keep(n, ("frame", n))
        return None

    def ops(self):
        def room(n):
            return self._frame(n) or self._alloc(n, 256 * KB)

        def make_room():
            self.made_room += 1
            if self.room_after:
                self.holes = sorted(self.room_after, reverse=True)

        def still():
            if not self.can_still or self.face != "moving":
                return False
            self.face = "still"
            self.free_frames += 1
            self.worst = max(self.worst, "still", key=["moving", "still", "empty"].index)
            return True

        def lent(n):
            return self._frame(n)

        def borrow():
            if not self.can_borrow:
                return False
            self.free_frames += 2 if self.face == "moving" else 1
            self.face = "empty"
            self.worst = "empty"
            return True

        def any_(n):
            return self._frame(n) or self._alloc(n, 0)

        def drop(p):
            if p and p in self.live:
                _, (kind, n) = self.live.pop(p)
                if kind == "frame":
                    self.free_frames += 1
                else:
                    i, k = n
                    self.holes[i] += k   # back into the hole it came from

        self._cbs = [GET(room), VOID(make_room), BOOL(still), GET(lent), BOOL(borrow), GET(any_), DROP(drop)]
        o = Ops(self._cbs[0], ctypes.cast(self._cbs[1], ctypes.c_void_p), *self._cbs[2:])
        return o


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = Path(tempfile.mkdtemp()) / "face.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "ota_space_logic.c"),
                        str(FW / "ota_inuse_logic.c")], check=True)
        L = cls.L = ctypes.CDLL(str(so))
        L.ota_face_take.argtypes = [ctypes.POINTER(Ops)] + [ctypes.c_void_p] * 2 + [ctypes.POINTER(ctypes.c_int)] + \
            [ctypes.POINTER(ctypes.c_bool)] * 2
        L.ota_face_path_name.restype = ctypes.c_char_p

    def take(self, p):
        o = p.ops()
        a, b = ctypes.c_void_p(), ctypes.c_void_p()
        path, lent, bor = ctypes.c_int(-1), ctypes.c_bool(), ctypes.c_bool()
        n = self.L.ota_face_take(ctypes.byref(o), ctypes.byref(a), ctypes.byref(b), ctypes.byref(path),
                                 ctypes.byref(lent), ctypes.byref(bor))
        return n, bool(a.value), bool(b.value), path.value, lent.value, bor.value

    def test_after_boot_room_the_face_keeps_moving(self):
        for largest in (1900 * KB, 2300 * KB, 800 * KB):   # 2.1-2.5 MB free, 1.9-2.3 MB largest after boot
            p = Puffs([largest, 200 * KB])
            n, a, b, path, lent, bor = self.take(p)
            self.assertEqual((n, a, b, path, lent, bor), (256 * KB, True, True, MOVING, False, False))
            self.assertEqual(p.face, "moving")
            self.assertEqual(p.worst, "moving")
            self.assertEqual(p.made_room, 0)   # nothing closed when the room is already there

    def test_the_spare_is_left(self):
        p = Puffs([2 * BIG + 100 * KB])   # both fit, but not with 256 KB left: the face holds a still instead
        n, a, b, path, lent, bor = self.take(p)
        self.assertEqual((path, lent, bor, a), (STILL, True, False, True))
        self.assertEqual(p.face, "still")

    def test_room_made_then_tried_again(self):
        p = Puffs([300 * KB], room_after=[1500 * KB])
        n, a, b, path, lent, bor = self.take(p)
        self.assertEqual((n, path, b, p.made_room, p.face), (256 * KB, MOVING, True, 1, "moving"))

    def test_tight_the_face_holds_a_still(self):
        p = Puffs([600 * KB])   # one 256 KB with the spare: the lent block and this one, overlapped
        n, a, b, path, lent, bor = self.take(p)
        self.assertEqual((n, a, b, path, lent, bor), (256 * KB, True, True, STILL, True, False))
        self.assertEqual(p.face, "still")
        p = Puffs([100 * KB])   # nothing big: the lent block alone
        n, a, b, path, lent, bor = self.take(p)
        self.assertEqual((n, a, b, path, lent, bor), (256 * KB, True, False, STILL, True, False))

    def test_no_still_smaller_pieces_before_any_borrow(self):
        p = Puffs([400 * KB], can_still=False)
        n, a, b, path, lent, bor = self.take(p)
        self.assertEqual((path, lent, bor, a), (MOVING, False, False, True))
        self.assertLess(n, 256 * KB)
        self.assertEqual(p.face, "moving")

    def test_borrow_still_works_as_the_last_resort(self):
        p = Puffs([8 * KB], can_still=False)   # no still, no room even for 4 KB pieces with the spare
        n, a, b, path, lent, bor = self.take(p)
        self.assertEqual((path, bor, a, b), (BORROWED, True, True, True))
        self.assertEqual(n, 256 * KB)   # the frame blocks hold two big pieces
        p = Puffs([3 * KB], can_still=False, can_borrow=False)   # not allowed now: no pieces, the face left alone
        n, a, b, path, lent, bor = self.take(p)
        self.assertEqual((n, a, path, bor, p.face), (0, False, MOVING, False, "moving"))

    def test_the_face_area_is_never_empty_when_it_can_hold_a_still(self):
        for holes in ([2300 * KB], [700 * KB], [300 * KB], [100 * KB], [8 * KB], [0]):
            p = Puffs(holes)
            n, a, *_ = self.take(p)
            self.assertTrue(a, holes)                  # an install never fails on memory
            self.assertNotEqual(p.worst, "empty", holes)

    def test_nothing_leaks(self):
        for holes, still in (([2300 * KB], True), ([600 * KB], True), ([2 * BIG + 100 * KB], True),
                             ([400 * KB], False), ([8 * KB], False)):
            p = Puffs(holes, can_still=still)
            n, a, b, *_ = self.take(p)
            self.assertEqual(len(p.live), int(a) + int(b), holes)

    def test_names(self):
        self.assertEqual(self.L.ota_face_path_name(MOVING), b"face kept moving")
        self.assertEqual(self.L.ota_face_path_name(STILL), b"face still")
        self.assertEqual(self.L.ota_face_path_name(BORROWED), b"borrowed")


class WiredIn(unittest.TestCase):
    def setUp(self):
        self.o = (FW / "ota.c").read_text()
        self.pull = body(self.o, "static void pull_task(void *arg)")

    def test_pull_task_takes_the_face_path(self):
        p = self.pull
        self.assertIn("chunk = ota_face_take(&ops, &buf, &buf2, &path, &lent, &borrowed);", p)
        self.assertIn("{ room_get, make_room_if_all, hold_still, still_get, borrow_all, piece_get, bigbuf_drop }", p)
        self.assertNotIn("if (all) make_room();", p)   # the room is made only when free PSRAM didn't have it
        self.assertIn('"ota: buffers from %s, %s (%d x %d KB)"', p)
        self.assertIn("static void *room_get(size_t n) { return bigbuf_get_if_room(n, OTA_ROOM_SPARE); }", self.o)

    def test_given_back_on_every_end(self):
        p = self.pull
        give = p.index("give_frames_back(borrowed);")
        self.assertLess(p.index("bigbuf_drop(buf);"), p.index("if (lent) arena_lend_one(false, 0);"))
        self.assertLess(p.index("if (lent) arena_lend_one(false, 0);"), give)
        self.assertLess(p.index("ui_status_updating(true);"), p.index("ota_face_take("))
        self.assertGreater(p.index("ui_status_updating(false);"), give)
        self.assertNotIn("return;", p[:give])

    def test_still_ask_taken_back_if_unanswered(self):
        h = body(self.o, "static bool hold_still(void)")
        self.assertIn("if (sprites_one_state() == 1) return false;", h)   # a camera still's: not ours
        self.assertIn("arena_lend_one(true, (size_t)OTA_PIECE_BIG + 1);", h)
        self.assertIn("arena_lend_one(false, 0);", h)

    def test_updating_in_the_pill(self):
        u = (FW / "ui_status.c").read_text()
        self.assertIn('lv_label_set_text(l, drawing == 2 ? "Updating" : "Drawing");', u)
        self.assertIn("int dr = s_w_drawing ? 1 : s_w_updating ? 2 : 0;", u)
        self.assertIn("void ui_status_updating(bool on);", (FW / "ui_status.h").read_text())
        self.assertNotIn("haptic", body(self.o, "static void pull_task(void *arg)"))   # no buzz, no sound


if __name__ == "__main__":
    unittest.main()
