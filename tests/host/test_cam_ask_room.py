"""A camera clip's frame blocks are asked for only when they fit (27 Dec 19:07:57: "psram rescue: 4 failed allocs
(last 434328 B)" right after "camera clip saved": each failed ask woke mem_rescue and gave its reserve away). On no
room the clip takes its existing 352 px / one-buffer / still path."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
CLIP = 464 * 464 * 2 + 16
BB_SIZE = 466 * 466 * 2 + 16
SPARE = 16 * 1024   # PSRAM_ROOM_SPARE


class CamAsk(unittest.TestCase):
    def test_every_frame_ask_goes_through_the_room_check(self):
        src = (FW / "camplay.c").read_text()
        self.assertIn("static uint16_t *cam_ask(size_t n) { return bigbuf_get_if_room(n, CAM_ASK_SPARE); }", src)
        self.assertIn("#define CAM_ASK_SPARE PSRAM_ROOM_SPARE", src)
        self.assertIn("#define PSRAM_ROOM_SPARE (16 * 1024)", (FW / "psram_top.h").read_text())
        self.assertEqual(re.findall(r"bigbuf_get(?:_pic)?\(bytes \+ 16", src), [])   # no unchecked frame ask left
        self.assertEqual(src.count("cam_ask(bytes + 16)"), 5)

    def test_spare_covers_the_round_up(self):
        # bigpool_get rounds a clip's ask up to a whole frame: with 16 KB spare the rounded ask fits, no failed first try
        so = pathlib.Path(tempfile.mkdtemp()) / "bb.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), "-o", str(so), str(FW / "bigbuf_logic.c")], check=True)
        lib = ctypes.CDLL(str(so))
        lib.bigpool_fits.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_size_t, ctypes.c_size_t]
        pool = ctypes.create_string_buffer(1024)
        AL = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_size_t); FR = ctypes.CFUNCTYPE(None, ctypes.c_void_p)
        al, fr = AL(lambda n: 0x1000), FR(lambda p: None)
        lib.bigpool_init(pool, al, fr)
        self.assertGreaterEqual(CLIP + SPARE, BB_SIZE + 4096)   # the round-up and the heap's bytes inside the spare
        self.assertFalse(lib.bigpool_fits(pool, CLIP, 300 * 1024, SPARE))   # 19:07 shape: PSRAM in pieces: no ask, no failure
        self.assertFalse(lib.bigpool_fits(pool, CLIP, BB_SIZE, SPARE))
        self.assertTrue(lib.bigpool_fits(pool, CLIP, CLIP + SPARE, SPARE))


if __name__ == "__main__":
    unittest.main()
