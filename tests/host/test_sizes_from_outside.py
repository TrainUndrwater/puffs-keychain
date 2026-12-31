"""Sizes that come from a file, a camera or the network, held to a limit before they're used (29 Dec, after the panic of
3:57 PM, where the touch chip's garbled answer sized a write). The code itself, cut out and run."""
import pathlib
import re
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


def cut(f, start):
    s = (FW / f).read_text()
    s = s[s.index(start):]
    return s[:s.index("\n}\n") + 3]


def run(src):
    with tempfile.TemporaryDirectory() as d:
        c, exe = pathlib.Path(d) / "t.c", pathlib.Path(d) / "t"
        c.write_text(src)
        subprocess.run(["cc", "-O1", "-g", "-fsanitize=address,undefined", str(c), "-o", str(exe)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True)


class Sizes(unittest.TestCase):
    def test_an_idle_loop_cut_short(self):
        r = run("""
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
static bool s_from_mem = true, s_ra_on; static uint8_t *s_idle_mem; static size_t s_idle_pos, s_idle_size = 100;
static size_t ra_read(void *d, size_t n) { return 0; } static size_t aligned_read(int f, void *d, size_t n) { return 0; }
""" + cut("sprites.c", "static size_t src_read(int fd") + """
int main(void) {
    s_idle_mem = malloc(100); char *b = malloc(40);
    s_idle_pos = 80; assert(src_read(0, b, 40) == 20 && s_idle_pos == 100);
    assert(!src_read(0, b, 40)); s_idle_pos = 5000; assert(!src_read(0, b, 4) && !src_read(0, b, 40)); return 0;
}
""")
        self.assertEqual(r.returncode, 0, r.stderr[:600])

    def test_a_sender_that_vanished(self):
        s = (FW / "sync.c").read_text()
        waits = re.search(r"#define BODY_WAITS \d+", s).group(0)
        r = run("""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
enum { HTTPD_SOCK_ERR_TIMEOUT = -3 }; typedef int httpd_req_t; static bool s_body_on; static int ANSWER;
static int httpd_req_recv(httpd_req_t *r, char *b, size_t n) { return ANSWER; }
""" + waits + "\n" + cut("sync.c", "static int body_recv(").split("    mbedtls_sha256_update")[0] + """    return got; }
int main(void) {
    ANSWER = HTTPD_SOCK_ERR_TIMEOUT; int n = 0; while (body_recv(0, 0, 9) == HTTPD_SOCK_ERR_TIMEOUT) assert(++n < 20); assert(n == BODY_WAITS - 1);
    for (int k = 0; k < 50; k++) { ANSWER = k % 3 ? HTTPD_SOCK_ERR_TIMEOUT : 7; assert(body_recv(0, 0, 9) == ANSWER); }   /* slow, but there */
    return 0;
}
""")
        self.assertEqual(r.returncode, 0, r.stderr[:600])
        self.assertEqual(s.count("httpd_req_recv("), 1)               # everything that takes a body goes through it

    def test_a_camera_pictures_crop(self):
        self.assertIn("l > 2048 || r > 2048 || t > 2048 || d > 2048) BROKEN(\"crop\")", (FW / "h264_still.c").read_text())


if __name__ == "__main__":
    unittest.main()
