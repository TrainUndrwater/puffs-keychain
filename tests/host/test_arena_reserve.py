"""Apple-style memory, step 1 (27 Dec): the face's two 424 KB frame blocks are reserved for good. No path gives them
back to the heap (the 3 s trim, a mismatched ask clearing the pool, mem_rescue's trim), the face takes them for any
frame size, and anyone else only while the face lends them (or before it starts): after a lend nothing slips in
before the face is back. bigbuf.c built on the Mac with stand-ins for the heap."""
import ctypes
import os
import pathlib
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
STUBS = {
    "esp_heap_caps.h": "#pragma once\n#include <stdlib.h>\n#define MALLOC_CAP_SPIRAM 1\n"
                       "extern int t_allocs, t_frees; extern void *t_freed[64];\n"
                       "static inline void *heap_caps_aligned_alloc(size_t a, size_t n, int c) { (void)c; t_allocs++; return aligned_alloc(a, (n + a - 1) / a * a); }\n"
                       "static inline void heap_caps_free(void *p) { if (p && t_frees < 64) t_freed[t_frees++] = p; free(p); }\n"
                       "extern size_t t_free, t_largest;\n"
                       "static inline size_t heap_caps_get_free_size(int c) { (void)c; return t_free; }\n"
                       "static inline size_t heap_caps_get_largest_free_block(int c) { (void)c; return t_largest; }\n",
    "esp_timer.h": "#pragma once\n#include <stdint.h>\nextern int64_t t_us;\nstatic inline int64_t esp_timer_get_time(void) { return t_us; }\n",
    "sys/lock.h": "#pragma once\ntypedef int _lock_t;\nstatic inline void _lock_acquire(_lock_t *l) { (void)l; }\n"
                  "static inline void _lock_release(_lock_t *l) { (void)l; }\n",
}
GLUE = ("#include <stddef.h>\n#include <stdint.h>\nsize_t t_free = 4u << 20, t_largest = 4u << 20;\nint t_allocs, t_frees;\n"
        "void *t_freed[64];\nint64_t t_us;\nvoid use_log(const char *fmt, ...) { (void)fmt; }\n")
FACE = 466 * 466 * 2
WIDE = 466 * 320 * 2
SMALL = 300 * 300 * 2      # under BB_MIN: still the face's pair
CLIP = 464 * 464 * 2 + 16


def src(f):
    return (FW / f).read_text()


class Reserved(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.TemporaryDirectory()
        for name, text in STUBS.items():
            p = pathlib.Path(self.d.name, "inc", name)
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text(text)
        glue = pathlib.Path(self.d.name, "glue.c")
        glue.write_text(GLUE)
        so = os.path.join(self.d.name, "bb.so")
        subprocess.run(["cc", "-shared", "-fPIC", "-O0", "-I", os.path.join(self.d.name, "inc"), "-I", str(FW),
                        str(FW / "bigbuf.c"), str(FW / "bigbuf_logic.c"), str(glue), "-o", so], check=True)
        bb = self.bb = ctypes.CDLL(so)
        for f, r, a in (("bigbuf_get", ctypes.c_void_p, [ctypes.c_size_t, ctypes.c_bool]),
                        ("bigbuf_face_get", ctypes.c_void_p, [ctypes.c_size_t, ctypes.c_bool, ctypes.c_bool]),
                        ("bigbuf_get_if_room", ctypes.c_void_p, [ctypes.c_size_t, ctypes.c_size_t]),
                        ("bigbuf_put", None, [ctypes.c_void_p]), ("bigbuf_drop", None, [ctypes.c_void_p]),
                        ("bigbuf_trim", None, []), ("bigbuf_trim_all", None, []),
                        ("bigbuf_fixed_free", ctypes.c_int, []), ("bigbuf_fixed_init", None, []),
                        ("bigbuf_fixed_lend", None, [ctypes.c_bool])):
            getattr(bb, f).restype = r
            getattr(bb, f).argtypes = a
        bb.bigbuf_fixed_init()

    def tearDown(self):
        self.d.cleanup()

    def freed(self):
        n = ctypes.c_int.in_dll(self.bb, "t_frees").value
        arr = (ctypes.c_void_p * 64).in_dll(self.bb, "t_freed")
        return set(arr[:n])

    def face(self, n=FACE, pool_ok=True):
        return [self.bb.bigbuf_face_get(n, False, pool_ok) for _ in range(2)]

    def test_no_path_frees_the_pair(self):
        pair = self.face()
        us = ctypes.c_int64.in_dll(self.bb, "t_us")
        for _ in range(3):
            self.bb.bigbuf_fixed_lend(True)
            for p in pair:
                self.bb.bigbuf_put(p)
            a = self.bb.bigbuf_get(CLIP, False)          # a clip borrows them
            b = self.bb.bigbuf_get(200 * 1024 + BB_MIN_PAD, False)  # a mismatched ask: clears pool spares only
            self.bb.bigbuf_drop(a)
            self.bb.bigbuf_put(b)
            us.value += 10_000_000                       # past the 3 s hold
            self.bb.bigbuf_trim()
            self.bb.bigbuf_trim_all()                    # mem_rescue / frames_compact
            self.bb.bigbuf_fixed_lend(False)
            pair = self.face(pool_ok=False)
            self.assertTrue(all(pair))
        self.assertFalse(self.freed() & set(pair))

    def test_others_only_while_lent(self):
        pair = self.face()
        for p in pair:
            self.bb.bigbuf_put(p)                        # put back without a lend (a re-size between)
        self.assertEqual(self.bb.bigbuf_fixed_free(), 0)
        c = self.bb.bigbuf_get(CLIP, False)
        self.assertNotIn(c, pair)                        # the pool's, not the face's
        self.bb.bigbuf_drop(c)
        self.assertEqual(sorted(self.face(WIDE, pool_ok=False)), sorted(pair))   # the face finds both
        for p in pair:
            self.bb.bigbuf_put(p)
        self.bb.bigbuf_fixed_lend(True)
        self.assertEqual(self.bb.bigbuf_fixed_free(), 2)
        c = self.bb.bigbuf_get_if_room(CLIP, 0)
        self.assertIn(c, pair)
        self.bb.bigbuf_put(c)

    def test_any_face_size_takes_the_pair(self):
        pair = self.face(SMALL)
        a = self.bb.bigbuf_face_get(SMALL, False, False)
        self.assertIsNone(a)                             # both out: without pool_ok it waits
        for p in pair:
            self.bb.bigbuf_put(p)
        self.assertEqual(sorted(self.face(FACE, pool_ok=False)), sorted(pair))

    def test_borrower_still_holding_one_the_face_waits_then_the_pool(self):
        pair = self.face()
        self.bb.bigbuf_fixed_lend(True)
        for p in pair:
            self.bb.bigbuf_put(p)
        held = self.bb.bigbuf_get(CLIP, False)
        self.bb.bigbuf_fixed_lend(False)
        one = self.bb.bigbuf_face_get(FACE, True, False)
        self.assertIn(one, pair)
        self.assertIsNone(self.bb.bigbuf_face_get(FACE, True, False))   # waits (no fresh block beside the pair)
        late = self.bb.bigbuf_face_get(FACE, True, True)                # past the wait: the pool
        self.assertTrue(late and late not in pair)
        self.bb.bigbuf_put(held)


BB_MIN_PAD = 64 * 1024   # an ask the pool's spare doesn't serve


class Wired(unittest.TestCase):
    def test_face_asks_its_own_pair(self):
        s = src("sprites.c")
        self.assertEqual(s.count("bigbuf_face_get("), 4)
        self.assertNotIn("bigbuf_get((size_t)s_w * s_h * 2", s)
        self.assertNotIn("bigbuf_get((size_t)nw * nh * 2", s)
        reb = s[s.index("static bool frames_rebuild(void)"):][:1200]
        self.assertIn("bool pool_ok = s_rel_failed && esp_timer_get_time() - s_rel_fail_since > 2000000;", reb)

    def test_lend_flag_follows_the_holders(self):
        s = src("sprites.c")
        self.assertIn("bigbuf_fixed_lend(now != 0 || s_one_req);", s)
        self.assertIn("bigbuf_fixed_lend(s_rel_who != 0);", s)

    def test_trims_touch_only_the_pool(self):
        b = src("bigbuf.c")
        for f in ("bigbuf_trim(void)", "bigbuf_trim_all(void)"):
            line = b[b.index("void " + f):].split("\n")[0]
            self.assertNotIn("s_fx", line)
        self.assertNotIn("fr(s_fx", b)
        self.assertNotIn("heap_caps_free(s_fx", b)


if __name__ == "__main__":
    unittest.main()
