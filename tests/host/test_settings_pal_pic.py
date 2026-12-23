"""Settings' character picture (owner photo, 21 Dec: "the avatar is not really centered ... Dog is just barely seeing
its face"): pals_logic.c's pal_head_find / pal_head_bake, compiled on the Mac. One rule finds every pal's head, so the
picture is the head and face in a filled round tile. Checked against a Python copy of the rule on the real idle stills
(the SD card copy on this Mac, or PUFFS_SPRITES=<dir with <pal>/idle.bin>), and on drawn pals that always run.
PAL_PIC_OUT=dir also writes each pal's baked picture there (<pal>.bin, RGB565A8)."""
import os
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
T = 84
SPRITE_DIRS = [os.environ.get("PUFFS_SPRITES", ""),
               str(Path.home() / "puffs-keychain/sd-backup/2026-12-11-0841/card/puffs/sprites"),
               str(Path.home() / "puffs-keychain/sd-backup/2026-12-11-0841/card/puffs/sprites-retired")]
PALS = ["creature", "dog", "fox", "monster", "moss", "santa", "zip", "flurry", "juniper", "pip", "tansy", "tansy-hifi"]

HARNESS = r'''
#include <stdio.h>
#include <stdlib.h>
#include "pals_logic.h"
int main(int argc, char **argv)   // in.raw w h out.bin
{
    int w = atoi(argv[2]), h = atoi(argv[3]);
    uint16_t *px = malloc((size_t)w * h * 2);
    FILE *f = fopen(argv[1], "rb");
    if (fread(px, 2, (size_t)w * h, f) != (size_t)w * h) return 2;
    fclose(f);
    pal_head_t hd;
    if (!pal_head_find(px, w, h, &hd)) { printf("none\n"); return 0; }
    uint8_t *bg = malloc((size_t)w * h), *out = malloc(84 * 84 * 3);
    if (!pal_head_bake(px, w, h, bg, 84, out)) return 3;
    f = fopen(argv[4], "wb");
    fwrite(out, 1, 84 * 84 * 3, f);
    fclose(f);
    printf("%d %d %d %.3f %.3f %.3f\n", hd.top, hd.x0, hd.x1, hd.cx, hd.cy, hd.d);
    return 0;
}
'''


def load_still(path):
    """First frame of a PSPR file: (w, h, list of RGB565 values)."""
    b = Path(path).read_bytes()
    magic, ver, fmt, w, h = struct.unpack("<4sBBHH", b[:10])
    assert magic == b"PSPR" and fmt == 0
    px = [0] * (w * h)
    o = 14
    if ver == 2:
        o += 4
        for y in range(h):
            x0, n = struct.unpack("<HH", b[o:o + 4])
            o += 4
            px[y * w + x0:y * w + x0 + n] = struct.unpack(f"<{n}H", b[o:o + 2 * n])
            o += 2 * n
    else:
        px = list(struct.unpack(f"<{w * h}H", b[o:o + 2 * w * h]))
    return w, h, px


def ink(c):
    r, g, b = c >> 11, (c >> 5) & 63, c & 31
    return max(r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2) > 14


def ref_find(w, h, px):
    """The rule as the coordinator wrote it (numpy there, plain Python here)."""
    m = [ink(c) for c in px]
    top = next(y for y in range(h) if sum(m[y * w:(y + 1) * w]) >= 6)
    band = range(top, min(h, top + w // 4))
    cols = [x for x in range(w) if sum(m[y * w + x] for y in band) >= 6]
    x0, x1 = cols[0], cols[-1]
    d = (x1 - x0 + 1) * 1.20
    return (x0 + x1) / 2, top - 0.04 * d + d / 2, d


class Baker:
    exe = None

    @classmethod
    def build(cls):
        if not cls.exe:
            cls.dir = tempfile.TemporaryDirectory()
            (Path(cls.dir.name) / "t.c").write_text(HARNESS)
            cls.exe = f"{cls.dir.name}/t"
            subprocess.run(["cc", "-O2", f"-I{FW}", f"{cls.dir.name}/t.c", str(FW / "pals_logic.c"), "-lm", "-o", cls.exe], check=True)

    @classmethod
    def bake(cls, w, h, px, keep=None):
        cls.build()
        with tempfile.TemporaryDirectory() as d:
            Path(d, "in.raw").write_bytes(struct.pack(f"<{w * h}H", *px))
            out = keep or f"{d}/out.bin"
            s = subprocess.run([cls.exe, f"{d}/in.raw", str(w), str(h), out], check=True, capture_output=True, text=True).stdout.split()
            if s == ["none"]:
                return None, None
            pic = Path(out).read_bytes()
        top, x0, x1 = map(int, s[:3])
        cx, cy, dd = map(float, s[3:])
        return (cx, cy, dd, top, x0, x1), pic


def rgb565(r, g, b):
    return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3


def pixel(pic, x, y):
    c = struct.unpack_from("<H", pic, (y * T + x) * 2)[0]
    return c >> 11, (c >> 5) & 63, c & 31, pic[T * T * 2 + y * T + x]


BG = tuple(v for v in (0x3A >> 3, 0x54 >> 2, 0x60 >> 3))


def drawn_pal(w=380, h=380, head=(150, 120, 60), body_w=200, tail=True):
    """A drawn pal: a red disc head (two black eyes), a wider green body under it, a tail out to the right."""
    hx, hy, r = head
    red, green = rgb565(220, 40, 40), rgb565(40, 200, 60)
    px = [0] * (w * h)
    for y in range(h):
        for x in range(w):
            if (x - hx) ** 2 + (y - hy) ** 2 <= r * r:
                eye = any((x - ex) ** 2 + (y - hy + 10) ** 2 <= 36 for ex in (hx - 20, hx + 20))
                px[y * w + x] = 0 if eye else red
            elif y > hy + r + 2 + (w // 4 - 2 * r) and abs(x - hx) < body_w // 2:   # body starts below the band
                px[y * w + x] = green
            elif tail and hy <= y < hy + 4 and hx + r + 10 < x < w - 5:   # a tail: in the band, too thin to count
                px[y * w + x] = green
    return w, h, px


class DrawnPal(unittest.TestCase):
    def test_head_in_the_middle_of_the_picture(self):
        w, h, px = drawn_pal(tail=False)
        box, pic = Baker.bake(w, h, px)
        for a, b in zip(box[:3], ref_find(w, h, px)):
            self.assertAlmostEqual(a, b, places=2)
        reds = [(x, y) for y in range(T) for x in range(T) if pixel(pic, x, y)[0] > 20 and pixel(pic, x, y)[1] < 30]
        mx = sum(x for x, _ in reds) / len(reds) + 0.5
        my = sum(y for _, y in reds) / len(reds) + 0.5
        # the rule puts the head's centre 0.104 r above the box's middle: 84 * 0.104 / 2.4 = 3.6 px above 42
        self.assertLessEqual(abs(mx - 42), 1)
        self.assertLessEqual(abs(my - (42 - 3.64)), 1)
        self.assertLessEqual(abs(my - 42), 4)

    def test_black_outside_is_the_fill_eyes_stay_black(self):
        w, h, px = drawn_pal(tail=False)
        box, pic = Baker.bake(w, h, px)
        corner = pixel(pic, 14, 14)   # inside the circle, outside the head
        self.assertEqual(corner[3], 255)
        self.assertLessEqual(max(abs(a - b) for a, b in zip(corner[:3], BG)), 1)
        k = box[2] / T
        ex, ey = int((150 - 20 - (box[0] + 0.5 - box[2] / 2)) / k), int((110 - (box[1] - box[2] / 2)) / k)
        self.assertLess(max(pixel(pic, ex, ey)[:3]), 4)   # an eye: still black, not the fill

    def test_round_alpha(self):
        w, h, px = drawn_pal()
        _, pic = Baker.bake(w, h, px)
        self.assertEqual(pixel(pic, 0, 0)[3], 0)
        self.assertEqual(pixel(pic, 83, 83)[3], 0)
        self.assertEqual(pixel(pic, 42, 42)[3], 255)
        self.assertGreaterEqual(pixel(pic, 42, 0)[3], 250)   # the circle fills the picture: 84 px across
        self.assertGreaterEqual(pixel(pic, 0, 42)[3], 250)

    def test_crop_past_the_frame_is_fill(self):
        w, h, px = drawn_pal(head=(30, 30, 28), tail=False)   # the head at the frame's corner
        box, pic = Baker.bake(w, h, px)
        self.assertLess(box[0] - box[2] / 2, 0)
        p = pixel(pic, 2, 42)
        self.assertLessEqual(max(abs(a - b) for a, b in zip(p[:3], BG)), 1)

    def test_empty_frame(self):
        self.assertEqual(Baker.bake(40, 40, [0] * 1600), (None, None))


def find_still(pal):
    for d in SPRITE_DIRS:
        if d and Path(d, pal, "idle.bin").exists():
            return Path(d, pal, "idle.bin")


@unittest.skipUnless(find_still("dog"), "needs the pals' idle stills (the SD card copy on the Mac)")
class RealPals(unittest.TestCase):
    def test_every_pal_matches_the_rule(self):
        keep = os.environ.get("PAL_PIC_OUT")
        for pal in PALS:
            p = find_still(pal)
            if not p:
                continue
            with self.subTest(pal=pal):
                w, h, px = load_still(p)
                box, pic = Baker.bake(w, h, px, keep and f"{keep}/{pal}.bin")
                cx, cy, d = ref_find(w, h, px)
                err = max(abs(box[0] - cx), abs(box[1] - cy), abs(box[2] - d))
                print(f"{pal}: head centre {box[0]:.1f},{box[1]:.1f} d {box[2]:.1f}; Python {cx:.1f},{cy:.1f} d {d:.1f}; error {err:.2f} px")
                self.assertLessEqual(err, 4)
                # the head is the picture's middle: its box (x0..x1, from the top) lands centred, inside the circle
                k = box[2] / T
                left = (box[4] - (box[0] + 0.5 - box[2] / 2)) / k
                right = (box[5] + 1 - (box[0] + 0.5 - box[2] / 2)) / k
                self.assertLessEqual(abs((left + right) / 2 - 42), 4)
                self.assertGreater(left, 0)
                self.assertLess(right, T)
                self.assertEqual(len(pic), T * T * 3)


if __name__ == "__main__":
    unittest.main()
