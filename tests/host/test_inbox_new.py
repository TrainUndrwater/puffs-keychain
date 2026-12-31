"""30 Dec: the empty inbox took ~0.5 s to look through (a FAT folder keeps its deleted files' places), under the face's reads.
Made new once at the start; never one that holds something, and never while something may be recorded."""
import pathlib
import unittest

S = (pathlib.Path(__file__).resolve().parents[2] / "firmware/main/storage.c").read_text()


class InboxMadeNew(unittest.TestCase):
    def test_only_an_empty_slow_one_at_the_start(self):
        b = S[S.index("esp_err_t storage_init(void)"):]
        b = b[:b.index("\n}\n")]
        self.assertEqual(S.count("rmdir("), 1)
        i = b.index("if (!held && ms > 50) {")
        self.assertLess(b.index("held++;"), b.index("if (n > 5 &&"))          # anything at all in it counts
        self.assertLess(b.index("closedir(d);"), i)
        self.assertLess(i, b.index("rmdir(STORAGE_INBOX)"))
        self.assertLess(b.index("rmdir(STORAGE_INBOX)"), b.rindex("mkdir_p(STORAGE_INBOX);"))
        self.assertLess(b.rindex("mkdir_p(STORAGE_INBOX);"), b.index("s_ready = true"))   # nothing records before


if __name__ == "__main__":
    unittest.main()
