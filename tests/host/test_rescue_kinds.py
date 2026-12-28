"""mem_rescue says what kind of memory failed (28 Dec 19:40:48: 103 failed 8192 B asks, all internal, as a call
started; the line read as a PSRAM rescue): the last failed ask's kind and a count per kind since the last line."""
import ctypes, pathlib, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class Kinds(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        so = d / "mr.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), "-o", str(so), str(FW / "mem_rescue_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.mem_fail_kind.argtypes = [ctypes.c_bool] * 3
        cls.lib.mem_fail_name.restype = ctypes.c_char_p

    def name(self, dma, spiram, internal):
        return self.lib.mem_fail_name(self.lib.mem_fail_kind(dma, spiram, internal)).decode()

    def test_kinds(self):
        self.assertEqual(self.name(True, False, True), "dma")        # the face's card buffer: DMA | INTERNAL
        self.assertEqual(self.name(False, False, True), "internal")  # the call's 8192 B asks
        self.assertEqual(self.name(False, True, False), "psram")
        self.assertEqual(self.name(False, False, False), "any")      # a plain malloc's default caps
        self.assertEqual(self.lib.mem_fail_name(9).decode(), "?")

    def test_wired(self):
        c = (FW / "mem_rescue.c").read_text()
        cb = c[c.index("static void failed_cb("):c.index("\n}\n", c.index("static void failed_cb("))]
        self.assertIn("mem_fail_kind(caps & MALLOC_CAP_DMA, caps & MALLOC_CAP_SPIRAM, caps & MALLOC_CAP_INTERNAL)", cb)
        self.assertIn("atomic_fetch_add(&s_kind_n[k], 1);", cb)
        self.assertNotIn("use_log", cb)   # still only counts, the free and the wake inside the failing allocation
        self.assertIn('use_log("psram rescue: last failed ask %s; since last line internal %u psram %u dma %u any %u;', c)
        self.assertIn("kn[i] = atomic_exchange(&s_kind_n[i], 0);", c)   # per kind since the last line


if __name__ == "__main__":
    unittest.main()
