"""Pool spares (the camera's blocks handed back) say which path gave them to the heap, and how much (28 Dec):
"bigbuf: spare freed by <trim|mismatch|rescue> N KB". The two fixed frame blocks are never freed by any of them."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
FRAME = 466 * 466 * 2 + 16


class FreedBy(unittest.TestCase):
    def test_mismatch_bytes_counted(self):
        so = pathlib.Path(tempfile.mkdtemp()) / "bb.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), "-o", str(so), str(FW / "bigbuf_logic.c")], check=True)
        lib = ctypes.CDLL(str(so))
        lib.bigpool_get.restype = ctypes.c_void_p
        lib.bigpool_get.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_int64]
        lib.bigpool_put.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int64]
        lib.bigpool_take_mismatch.restype = ctypes.c_size_t
        lib.bigpool_take_mismatch.argtypes = [ctypes.c_void_p]
        nxt = [0x1000]
        def al(n):
            a = nxt[0]; nxt[0] += n + 0x100; return a
        AL = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_size_t); FR = ctypes.CFUNCTYPE(None, ctypes.c_void_p)
        a, f = AL(al), FR(lambda p: None)
        pool = ctypes.create_string_buffer(1024)
        lib.bigpool_init(pool, a, f)
        b = lib.bigpool_get(pool, 464 * 464 * 2 + 16, 0)   # a clip's block (a whole frame)
        lib.bigpool_put(pool, b, 0)
        self.assertEqual(lib.bigpool_take_mismatch(pool), 0)
        lib.bigpool_get(pool, 262 * 1024, 0)                  # too far below it: the spare goes first
        self.assertEqual(lib.bigpool_take_mismatch(pool), FRAME)
        self.assertEqual(lib.bigpool_take_mismatch(pool), 0)   # read once

    def test_each_path_says_so(self):
        src = (FW / "bigbuf.c").read_text()
        self.assertIn('use_log("bigbuf: spare freed by %s %u KB"', src)
        self.assertIn('void bigbuf_trim(void) { said("trim", trim(BB_HOLD_MS)); }', src)
        self.assertIn('void bigbuf_trim_all(void) { said("rescue", trim(0)); }', src)
        self.assertEqual(src.count('said("mismatch", mis);'), 3)   # bigbuf_get, bigbuf_get_if_room and the face's own ask
        # the fixed frame blocks: given back as free, never freed
        for fn in ("bigbuf_put", "bigbuf_drop"):
            body = re.search(r"void %s\(void \*p\) \{.*?\n" % fn, src).group(0)
            self.assertRegex(body, r"\{ back\(p, (true|false)\); \}")
            self.assertIn("bool fixed = bigfix_give(&s_fx, p)", src[src.index("static void back(void *p, bool drop)"):])
        self.assertIn("if (pooled) bigbuf_trim_all();", (FW / "mem_rescue.c").read_text())
        self.assertIn("bigbuf_trim();   // big blocks nobody took in 3 s go back", (FW / "sprites.c").read_text())


if __name__ == "__main__":
    unittest.main()
