"""perf/30fps (13 Dec): the fast colour fills (firmware/main/lvfast/puffs_blend.h) give exactly
LVGL's pixels. Compared in C against LVGL 9.4's own lv_color_16_16_mix and its fill loops:
every background colour x every opacity for the plain fill, and random masks at every
alignment and width for the masked ones."""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HDR = ROOT / "firmware/main/lvfast"

C = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define PUFFS_BLEND_HOST_TEST
#include "puffs_blend.h"
// LVGL 9.4, src/misc/lv_color.c
static uint16_t ref_mix(uint16_t c1, uint16_t c2, uint8_t mix)
{
    if(mix == 255) return c1;
    if(mix == 0) return c2;
    if(c1 == c2) return c1;
    uint16_t ret;
    mix = (uint32_t)((uint32_t)mix + 4) >> 3;
    uint32_t bg = (uint32_t)(c2 | ((uint32_t)c2 << 16)) & 0x7E0F81F;
    uint32_t fg = (uint32_t)(c1 | ((uint32_t)c1 << 16)) & 0x7E0F81F;
    uint32_t result = ((((fg - bg) * mix) >> 5) + bg) & 0x7E0F81F;
    ret = (uint16_t)(result >> 16) | result;
    return ret;
}
static uint32_t rnd_s = 12345;
static uint32_t rnd(void) { rnd_s = rnd_s * 1664525u + 1013904223u; return rnd_s >> 8; }
int main(void)
{
    static const uint16_t cols[] = { 0x0000, 0xFFFF, 0x1C1C, 0x0A7F, 0xF800, 0x07E0, 0x001F, 0x8410, 0x39C7, 0xE8E4 };
    static uint16_t a[65536], b[65536];
    // plain opacity: every background, every opacity (LVGL's loop is per pixel ref_mix)
    for (unsigned ci = 0; ci < sizeof(cols) / 2; ci++) {
        for (int opa = 0; opa < 256; opa++) {
            for (int i = 0; i < 65536; i++) { a[i] = (uint16_t)i; b[i] = ref_mix(cols[ci], (uint16_t)i, (uint8_t)opa); }
            puffs_fill_opa(a, 256, 256, 512, cols[ci], (uint8_t)opa);
            if (memcmp(a, b, sizeof(a))) { printf("opa differs: colour %04x opa %d\n", cols[ci], opa); return 1; }
        }
    }
    // masks: random content with runs of 0 and 255, every start alignment, widths 1..40
    static uint8_t mask[64 * 48 + 8];
    for (int round = 0; round < 4000; round++) {
        int w = 1 + rnd() % 40, h = 1 + rnd() % 5, off = rnd() % 4, ms = w + rnd() % 5;
        uint16_t c = cols[rnd() % (sizeof(cols) / 2)];
        uint8_t opa = (uint8_t)(rnd() % 256);
        for (size_t i = 0; i < sizeof(mask); i++) { uint32_t r = rnd(); mask[i] = (r & 3) == 0 ? 0 : (r & 3) == 1 ? 255 : (uint8_t)(r >> 4); }
        if (round % 3 == 0) memset(mask, round % 2 ? 255 : 0, sizeof(mask) / 2);
        for (int i = 0; i < 48 * 6; i++) a[i] = b[i] = (uint16_t)rnd();
        const uint8_t *m = mask + off;
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) b[y * 48 + x] = ref_mix(c, b[y * 48 + x], m[y * ms + x]);
        puffs_fill_mask(a, w, h, 96, c, m, ms);
        if (memcmp(a, b, 48 * 6 * 2)) { printf("mask differs: round %d\n", round); return 1; }
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) b[y * 48 + x] = ref_mix(c, b[y * 48 + x], (uint8_t)(((int32_t)m[y * ms + x] * opa) >> 8));
        puffs_fill_mask_opa(a, w, h, 96, c, m, ms, opa);
        if (memcmp(a, b, 48 * 6 * 2)) { printf("mask+opa differs: round %d\n", round); return 1; }
    }
    printf("same\n");
    return 0;
}
"""


class BlendFast(unittest.TestCase):
    def test_same_pixels_as_lvgl(self):
        with tempfile.TemporaryDirectory() as d:
            src = Path(d) / "t.c"
            src.write_text(C)
            exe = Path(d) / "t"
            subprocess.run(["cc", "-O2", "-Wall", "-Werror", "-I", str(HDR), "-o", str(exe), str(src)], check=True)
            out = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(out.stdout.strip(), "same", out.stdout)

    def test_hooked_through_lvgl_config(self):
        cfg = (ROOT / "firmware/sdkconfig.defaults").read_text()
        self.assertIn("CONFIG_LV_DRAW_SW_ASM_CUSTOM=y", cfg)
        self.assertIn('CONFIG_LV_DRAW_SW_ASM_CUSTOM_INCLUDE="puffs_blend.h"', cfg)
        self.assertIn("main/lvfast", (ROOT / "firmware/CMakeLists.txt").read_text())
        h = (HDR / "puffs_blend.h").read_text()
        for name in ("WITH_OPA", "WITH_MASK", "MIX_MASK_OPA"):
            self.assertIn(f"#define LV_DRAW_SW_COLOR_BLEND_TO_RGB565_{name}(dsc)", h)


if __name__ == "__main__":
    unittest.main()
