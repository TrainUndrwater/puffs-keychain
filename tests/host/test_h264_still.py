"""Camera alerts with the Mac off (owner, 22 Dec 1:09 PM): Puffs makes its own still from the Nest live view, whose
video is Main or High profile 1080p. h264_still.c is compiled and run here on small keyframes made with x264; the sums are of
ffmpeg's own picture (-skip_loop_filter all), so a match is every pixel right."""
import ctypes, hashlib, pathlib, subprocess, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW, FIX = ROOT / "firmware" / "main", pathlib.Path(__file__).resolve().parent / "fixtures" / "still"
OK, NO_KEY, UNSUPPORTED, BROKEN, NO_MEMORY, STOPPED = range(6)
SUMS = {
    "plain": "7b635e1ead47bfde42a42b023e6131e6bfbedbd9c0b872bd3519efe9724c5885",
    "slices": "53f9aaefbaea666f51437af40716d71a01cb5c71a607d091ed58a340b2c32e93",   # 3 slices, and cropped edges
    "rough": "98c8daab45102c69a6dd960dd896e31f8d06626e5bce69421a3403c593b9b285",    # noise: raw blocks, long levels
    "fine": "02c04eeb25fa317340985fbc8844bab2b0b1464bbf16c20538c06dda09dac385",
    "t8x8": "72975d44bc1f433b9f1b403e4180206fdded9ee197c7f2084fad5af2a8654dd1",     # High profile: three of the four Nests
    "lists": "54cb9a11ae3508087bf507d4d51eff804ff5cd40eda8d536f1854a568eaf2ad9",    # ...with scaling lists
}
ALLOC, FREE = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_size_t), ctypes.CFUNCTYPE(None, ctypes.c_void_p)
ROW = ctypes.CFUNCTYPE(ctypes.c_bool, ctypes.c_void_p)


class Cfg(ctypes.Structure):
    _fields_ = [("alloc", ALLOC), ("release", FREE), ("row", ROW), ("ctx", ctypes.c_void_p), ("max_w", ctypes.c_int)]


class Pic(ctypes.Structure):
    _fields_ = [("w", ctypes.c_int), ("h", ctypes.c_int), ("i420", ctypes.c_void_p)]


class Still(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "still.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O2", "-Wall", "-Werror", "-o", str(so), str(FW / "h264_still.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.h264_still.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.POINTER(Cfg), ctypes.POINTER(Pic)]
        cls.lib.h264_still_is_key.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
        cls.lib.h264_still_is_key.restype = ctypes.c_bool
        cls.lib.still_why.restype = ctypes.c_char_p

    def run_(self, data, max_w=4000, row=None, room=1 << 30):
        held, took = {}, [0]

        def alloc(n):
            took[0] += n
            if took[0] > room:
                return None
            b = ctypes.create_string_buffer(n)
            held[ctypes.addressof(b)] = b
            return ctypes.addressof(b)
        cfg = Cfg(ALLOC(alloc), FREE(lambda p: held.pop(p) and None), ROW(row) if row else ROW(), None, max_w)
        pic, buf = Pic(), ctypes.create_string_buffer(data, len(data))
        e = self.lib.h264_still(ctypes.cast(buf, ctypes.c_char_p), len(data), ctypes.byref(cfg), ctypes.byref(pic))
        out = ctypes.string_at(pic.i420, pic.w * pic.h * 3 // 2) if pic.i420 else None
        self.assertEqual(len(held), 1 if e == OK else 0)   # all given back but the picture
        return e, (pic.w, pic.h), out, took[0]

    def clip(self, name):
        return (FIX / f"{name}.h264").read_bytes()

    def test_every_pixel(self):
        for name, want in SUMS.items():
            e, _, out, _ = self.run_(self.clip(name))
            self.assertEqual((name, e), (name, OK))
            self.assertEqual((name, hashlib.sha256(out).hexdigest()), (name, want))

    def test_made_small(self):
        _, (w, h), full, _ = self.run_(self.clip("plain"))
        e, size, small, _ = self.run_(self.clip("plain"), max_w=160)
        self.assertEqual((w, h, e, size), (320, 240, OK, (160, 120)))
        for y in (0, 57, 119):
            for x in (0, 80, 159):
                four = [full[(2 * y + j) * w + 2 * x + i] for j in (0, 1) for i in (0, 1)]
                self.assertAlmostEqual(small[y * 160 + x], sum(four) / 4, delta=0.51)

    def test_other_kinds_are_refused_by_name(self):
        self.assertEqual((self.run_(self.clip("cavlc"))[0], self.lib.still_why()), (UNSUPPORTED, b"CAVLC"))

    def test_cut_short_stopped_or_no_room(self):
        d = self.clip("plain")
        self.assertEqual(self.run_(d[:len(d) // 2])[0], BROKEN)
        self.assertEqual(self.run_(b"")[0], NO_KEY)
        self.assertEqual(self.run_(d, row=lambda _: False)[0], STOPPED)
        self.assertEqual(self.run_(d, room=1000)[0], NO_MEMORY)

    def test_is_key(self):
        d = self.clip("plain")
        self.assertTrue(self.lib.h264_still_is_key(d, len(d)))
        self.assertFalse(self.lib.h264_still_is_key(d[:20], 20))

    def test_in_the_build(self):
        self.assertIn('"h264_still.c"', (FW / "CMakeLists.txt").read_text())


if __name__ == "__main__":
    unittest.main()
