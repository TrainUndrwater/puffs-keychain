"""perf/30fps (13 Dec): the chat/Alerts backdrop blur does the same sums faster.
blur_line (running sum) is taken from avatar.c and compared with the old per-pixel window;
the scale-up's 32-bit maths is compared with the old 64-bit maths over its whole input range."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"

C = r"""
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define BLUR_R 2
%s
static void old_line(const uint8_t *in, uint8_t *out, int n, int step)
{
    for (int i = 0; i < n; i++)
        for (int k = 0; k < 3; k++) {
            int sum = 0;
            for (int d = -BLUR_R; d <= BLUR_R; d++) {
                int j = i + d;
                j = j < 0 ? 0 : j >= n ? n - 1 : j;
                sum += in[j * step + k];
            }
            out[i * step + k] = (uint8_t)(sum / (2 * BLUR_R + 1));
        }
}
int main(void)
{
    static uint8_t in[120 * 120 * 3], a[120 * 120 * 3], b[120 * 120 * 3];
    uint32_t s = 7;
    for (int n = 1; n <= 117; n += (n < 8 ? 1 : 23)) {
        for (size_t i = 0; i < sizeof(in); i++) { s = s * 1664525u + 1013904223u; in[i] = (uint8_t)(s >> 24); }
        memset(a, 0, sizeof(a)); memset(b, 0, sizeof(b));
        for (int y = 0; y < n; y++) { blur_line(in + y * n * 3, a + y * n * 3, n, 3); old_line(in + y * n * 3, b + y * n * 3, n, 3); }
        if (memcmp(a, b, sizeof(a))) { printf("rows differ n=%%d\n", n); return 1; }
        for (int x = 0; x < n; x++) { blur_line(in + x * 3, a + x * 3, n, n * 3); old_line(in + x * 3, b + x * 3, n, n * 3); }
        if (memcmp(a, b, sizeof(a))) { printf("columns differ n=%%d\n", n); return 1; }
    }
    // the scale-up: mix = p0 * ix + p1 * wx is at most 65280 * 256; keep is 1..256
    for (uint32_t mix = 0; mix <= 65280u * 256u; mix += 251) {
        for (int keep = 1; keep <= 256; keep += (keep < 4 || keep > 250 ? 1 : 5)) {
            int o = (int)(((int64_t)(int32_t)mix * keep) >> 24), n = (int)((mix * (uint32_t)keep) >> 24);
            if (o != n) { printf("scale differs %%u %%d\n", (unsigned)mix, keep); return 1; }
        }
    }
    printf("same\n");
    return 0;
}
"""


class BlurFast(unittest.TestCase):
    def test_same_as_before(self):
        src = (FW / "avatar.c").read_text()
        m = re.search(r"static void blur_line\(.*?\n}\n", src, re.S)
        self.assertTrue(m)
        self.assertIn("(uint32_t)(p0[0] * ix + p1[0] * wx) * (uint32_t)keep) >> 24", src)
        with tempfile.TemporaryDirectory() as d:
            c = Path(d) / "t.c"
            c.write_text(C % m.group(0))
            exe = Path(d) / "t"
            subprocess.run(["cc", "-O2", "-Wall", "-Werror", "-o", str(exe), str(c)], check=True)
            out = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(out.stdout.strip(), "same", out.stdout)


if __name__ == "__main__":
    unittest.main()
