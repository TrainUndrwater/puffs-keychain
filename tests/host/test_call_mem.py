"""Who holds internal RAM as a call takes the most (30 Dec 8:41 AM: 7 KB left, and no log could say why)."""
import ctypes
import pathlib
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class E(ctypes.Structure):
    _fields_ = [("p", ctypes.c_void_p), ("size", ctypes.c_uint), ("who", ctypes.c_char * 12)]


class CallMem(unittest.TestCase):
    def test_line(self):
        with tempfile.TemporaryDirectory() as d:
            subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Wextra", "-Werror", "-I", str(FW), "-o", d + "/t.so", str(FW / "call_mem_line.c")], check=True)
            f = ctypes.CDLL(d + "/t.so").call_mem_line
            rows = [(1, 9216, b"nest"), (0, 50000, b"gone"), (2, 8192, b"live"), (3, 8704, b"live"), (4, 512, b"music")]
            e, out = (E * 5)(*rows), ctypes.create_string_buffer(96)
            self.assertEqual(f(e, 5, out, 96), 3)
            self.assertEqual(out.value, b"live 16.5K/2, nest 9.0K/1, music 0.5K/1")
            many = (E * 64)(*[(i + 1, 1024 * (i + 1), b"task-name%02d" % i) for i in range(64)])
            f(many, 64, out, 96)                     # what doesn't fit is left out, whole
            self.assertLess(len(out.value), 96)
            self.assertTrue(out.value.startswith(b"task-name63 64.0K/1, "))
            self.assertRegex(out.value.decode(), r"K/1$")

    def test_wired(self):
        t = (FW / "live.c").read_text()
        self.assertEqual((t.count("call_mem_begin();"), t.count("call_mem_end(")), (2, 2))
        self.assertIn("CONFIG_HEAP_USE_HOOKS=y", (FW.parent / "sdkconfig.defaults").read_text())


if __name__ == "__main__":
    unittest.main()
