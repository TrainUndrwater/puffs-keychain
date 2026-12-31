"""28 Dec 19:40:48: Music closed, the face came back (taking its 8 KB internal card-read buffer), and a call started
within seconds with internal RAM's largest piece at 8 KB: 103 failed 8192 B asks, connect took 10 s. Now, while a call
connects, the face gives back what it holds internally and takes nothing internal again in the call, so the call's
asks come first. The guard stays: a call from home keeps the face moving, and the face's frame return is held only
under a sheet (back within ~300 ms of home in sight or the call ending)."""
import ctypes, pathlib, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
rd = lambda n: (FW / n).read_text()
OFF, CONNECTING, LISTENING = 0, 1, 2
KB = 1024
BOUNCE, JPEG_TABLES, CALL_ASK = 8 * KB, 9 * KB, 8192
BOUNCE_FLOOR, JPEG_FLOOR = 24 * KB, 32 * KB   # iram_logic.h


class Model(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "cc.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), "-o", str(so), str(FW / "calm_call_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        for f in ("calm_call_live", "calm_connecting", "calm_iram_take_ok", "calm_face_back_held"):
            getattr(cls.lib, f).restype = ctypes.c_bool
        cls.lib.calm_iram_take_ok.argtypes = [ctypes.c_bool]
        cls.lib.calm_face_back_held.argtypes = [ctypes.c_bool] * 4

    def run_model(self, fixed=True):
        """Ticks of 100 ms: Music closes at 0, the face is back at 0.3 s, a call starts at 2 s and connects for 3 s,
        asking for three 8 KB internal pieces; the face's card reads and a still's decode go on throughout. Each tick the
        face's task runs before the call's ask (the worst order for the call). Returns the lowest internal free while
        connecting, and how many of the call's asks failed."""
        L = self.lib
        free, bounce, tables, asks, failed, low = 32 * KB, False, False, 0, 0, None
        for tick in range(60):
            t = tick * 100
            state = OFF if t < 2000 else CONNECTING if t < 5000 else LISTENING
            live = L.calm_call_live(state) if fixed else False
            # the face's task: give back on connect, take only when allowed and with the floor kept
            if fixed and bounce and L.calm_connecting(state):
                bounce, free = False, free + BOUNCE
            if t >= 300 and not bounce and L.calm_iram_take_ok(live) and free - BOUNCE >= BOUNCE_FLOOR:
                bounce, free = True, free - BOUNCE
            if fixed and tables and L.calm_connecting(state):
                tables, free = False, free + JPEG_TABLES
            if t >= 300 and not tables and L.calm_iram_take_ok(live) and free - JPEG_TABLES >= JPEG_FLOOR:
                tables, free = True, free - JPEG_TABLES
            # the call's asks while it connects
            if state == CONNECTING and asks < 3 and t % 1000 == 0:
                asks += 1
                if free >= CALL_ASK: free -= CALL_ASK
                else: failed += 1
            if state == CONNECTING: low = free if low is None else min(low, free)
        return low, failed

    def test_call_gets_internal_first(self):
        low, failed = self.run_model()
        self.assertEqual(failed, 0)
        self.assertGreaterEqual(low, 8 * KB)

    def test_without_it_the_call_starves(self):   # the model reproduces 19:40:48
        low, _ = self.run_model(fixed=False)
        self.assertLess(low, 8 * KB)

    def test_guard_call_from_home_and_back_quickly(self):
        h = self.lib.calm_face_back_held
        self.assertFalse(h(True, True, False, False))   # a call from home: the face's frames never wait
        self.assertFalse(h(False, True, True, False))   # the call over: back at once
        self.assertFalse(h(True, True, False, False))   # home in sight: back at once
        s = rd("sprites.c")
        self.assertIn("if (face_back_held()) { vTaskDelay(pdMS_TO_TICKS(30)); continue; }", s)   # rechecked every 30 ms


class Wired(unittest.TestCase):
    def test_face_gives_back_on_connect(self):
        s = rd("sprites.c")
        i = s.index("        bigbuf_trim();   // big blocks nobody took in 3 s go back\n")
        loop = s[i:i + 700]
        self.assertIn("if (bounce && calm_connecting(live_state())) {", loop)
        self.assertIn("heap_caps_free(bounce);", loop)
        self.assertEqual(s.count("if (!bounce && calm_iram_take_ok(calm_call_live(live_mem_state())) && iram_room("), 2)

    def test_decoder_tables_go_on_connect(self):
        c = rd("camplay.c")
        self.assertIn("if (!s_dec_drop && calm_connecting(live_state()) && jpeg_mem_internal()) s_dec_drop = true;", c)
        self.assertIn("if (!calm_iram_take_ok(calm_call_live(live_mem_state()))) return false;", rd("jpeg_mem.c"))


if __name__ == "__main__":
    unittest.main()
