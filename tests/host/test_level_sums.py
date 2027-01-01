"""31 Dec: the mics' loudness is summed in whole numbers. The chip has no double unit, and the sums are the same to the last digit."""
import pathlib
import random
import unittest

A = (pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main" / "audio.c").read_text()


class Sums(unittest.TestCase):
    def test_same_and_fits(self):
        r = random.Random(1)
        for f in [[-32768] * 320, [32767] * 320] + [[r.randint(-32768, 32767) for _ in range(320)] for _ in range(50)]:
            whole, dbl = sum(v * v for v in f), 0.0
            for v in f:
                dbl += float(v) * v
            self.assertEqual(float(whole), dbl)
            self.assertLess(whole, 2 ** 53)
        self.assertLess(32768 * 32768, 2 ** 31)   # one square fits an int32

    def test_no_double_per_sample(self):
        c = A[A.index("static void capture_task("):A.index("static void writer_task(")]
        self.assertIn("int64_t sq = 0, sq0 = 0, sq1 = 0;", c)
        self.assertIn("int64_t rq = sq, cq = 0;", c)
        self.assertNotIn("(double)", c)


if __name__ == "__main__":
    unittest.main()
