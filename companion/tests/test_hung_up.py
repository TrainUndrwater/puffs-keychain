"""31 Dec: a caller that goes away while it is answered is one line in the log, not a traceback. Anything else still shows in full."""
import contextlib
import io
import pathlib
import sys
import unittest
from unittest import mock

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import puffs_bridge as b


class HungUp(unittest.TestCase):
    def run_one(self, e):
        said, err = [], io.StringIO()
        s = b.HomeOnlyServer.__new__(b.HomeOnlyServer)
        with mock.patch.object(b, "log", said.append), contextlib.redirect_stderr(err):
            try:
                raise e
            except Exception:
                s.handle_error(None, ("127.0.0.1", 1))
        return said, err.getvalue()

    def test_gone(self):
        for e in (BrokenPipeError(32, "Broken pipe"), ConnectionResetError()):
            said, err = self.run_one(e)
            self.assertEqual(said, [f"home: the caller hung up mid-answer ({type(e).__name__})"])
            self.assertEqual(err, "")

    def test_a_real_error_is_kept(self):
        said, err = self.run_one(KeyError("x"))
        self.assertEqual(said, [])
        self.assertIn("Traceback", err)


if __name__ == "__main__":
    unittest.main()
