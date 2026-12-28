"""26 Dec: tools/puffs_add_face.py takes 380x380 frames as well as 466x466: no profile scaling, a one-row sheet straight
to sprites_to_sd.py with --rows 1 and --loop-ms (default the frames at 15 fps); its checks stay (380 glow on a side
edge is a note, not a stop); --profile-line adds "<name> ..." to face-profiles.txt once per name. Tiny synthetic
frames in a temp dir only: never the real art. The end-to-end dry run needs Pillow (companion/.venv-faces)."""
import importlib.util, pathlib, shutil, subprocess, sys, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools" / "puffs_add_face.py"
FACES_PY = pathlib.Path.home() / "puffs-keychain" / "companion" / ".venv-faces" / "bin" / "python"
NAME = "zz-hosttest-face"

spec = importlib.util.spec_from_file_location("puffs_add_face", TOOL)
paf = importlib.util.module_from_spec(spec)
spec.loader.exec_module(paf)

MAKE = r'''
import sys
from pathlib import Path
from PIL import Image, ImageDraw
out, n, side, glow, gap, odd = Path(sys.argv[1]), int(sys.argv[2]), int(sys.argv[3]), sys.argv[4] == "1", int(sys.argv[5]), sys.argv[6] == "1"
out.mkdir(parents=True, exist_ok=True)
for i in range(n):
    if i == gap: continue
    s = side + 2 if odd and i == 3 else side
    im = Image.new("RGB", (s, s))
    d = ImageDraw.Draw(im)
    d.ellipse((s // 4 + i % 5, s // 3, 3 * s // 4, s - 1), fill=(200, 120, 60))   # a bust on the bottom edge
    if glow: d.rectangle((0, s // 2, 2, s // 2 + 60), fill=(80, 60, 120))       # glow touching the left edge
    im.save(out / f"frame_{i:04d}.png")
'''


class Pure(unittest.TestCase):
    def test_loop_at_15_fps(self):
        self.assertEqual(paf.bust_loop_ms(180), 12000)
        self.assertEqual(paf.bust_loop_ms(12), 800)

    def test_profile_line_added_once(self):
        with tempfile.TemporaryDirectory() as t:
            p = pathlib.Path(t) / "cfg" / "face-profiles.txt"
            self.assertIn("would add", paf.add_profile_line(p, "deer", "grow=110 bottom=12", dry_run=True))
            self.assertFalse(p.exists())
            paf.add_profile_line(p, "deer", "grow=110 bottom=12")
            paf.add_profile_line(p, "deer", "deer grow=90")                  # a second: never
            paf.add_profile_line(p, "deer-2", "deer-2 bottom=4 dx=3")        # given whole, name first
            self.assertEqual(p.read_text(), "deer grow=110 bottom=12\ndeer-2 bottom=4 dx=3\n")

    def test_existing_line_with_a_tab_counts(self):
        with tempfile.TemporaryDirectory() as t:
            p = pathlib.Path(t) / "face-profiles.txt"
            p.write_text("# comment deer\nfox\tgrow=100")
            self.assertIn("already", paf.add_profile_line(p, "fox", "grow=120"))
            paf.add_profile_line(p, "deer", "top=40")
            self.assertEqual(p.read_text(), "# comment deer\nfox\tgrow=100\ndeer top=40\n")


@unittest.skipUnless(FACES_PY.exists(), "needs Pillow: companion/.venv-faces")
class DryRun(unittest.TestCase):
    def setUp(self):
        self.t = pathlib.Path(tempfile.mkdtemp())
        self.mock = ROOT / "build" / "mockups" / f"{NAME}-home.png"

    def tearDown(self):
        shutil.rmtree(self.t, ignore_errors=True)
        self.mock.unlink(missing_ok=True)

    def frames(self, n=12, side=380, glow=False, gap=-1, odd=False):
        src = self.t / f"frames-{n}-{side}-{gap}-{int(odd)}"
        subprocess.run([str(FACES_PY), "-I", "-c", MAKE, str(src), str(n), str(side), "1" if glow else "0", str(gap),
                        "1" if odd else "0"], check=True)
        return src

    def run_tool(self, src, *extra):
        r = subprocess.run([str(FACES_PY), "-I", str(TOOL), NAME, "--src", str(src), "--staging", str(self.t / "stage"),
                            "--profiles-file", str(self.t / "face-profiles.txt"), "--dry-run", *extra],
                           capture_output=True, text=True, timeout=120)
        return r.returncode, r.stdout + r.stderr

    def test_380_converts_unscaled_one_row(self):
        code, out = self.run_tool(self.frames(glow=True), "--profile-line", "grow=100 bottom=0")
        self.assertEqual(code, 0, out)
        self.assertIn("no profile", out)
        self.assertIn("loop 800 ms", out)                  # 12 frames at 15 fps
        self.assertIn("touches a side edge", out)          # a note, not a stop
        self.assertIn("would add", out)
        self.assertFalse((self.t / "face-profiles.txt").exists())
        idle = self.t / "stage" / "puffs" / "sprites" / NAME / "idle.bin"
        hdr = idle.read_bytes()[:14]
        self.assertEqual(hdr[:4], b"PSPR")
        w, h, n, loop = (int.from_bytes(hdr[i:i + 2], "little") for i in (6, 8, 10, 12))
        self.assertEqual((w, h), (380, 380))               # not scaled, not cropped
        self.assertGreaterEqual(n, 1)
        self.assertLessEqual(loop, 800)

    def test_checks_still_stop(self):
        code, out = self.run_tool(self.frames(n=14, gap=5))
        self.assertEqual(code, 1, out)
        self.assertIn("numbering gaps", out)
        code, out = self.run_tool(self.frames(n=14, odd=True))
        self.assertEqual(code, 1, out)
        self.assertIn("different sizes", out)

    def test_466_still_gets_its_profile(self):
        code, out = self.run_tool(self.frames(side=466), "--big")
        self.assertEqual(code, 0, out)
        self.assertIn("profile 115: 1.15x", out)

    def test_466_refused_without_big(self):
        # 27 Dec: a 466 face holds ~290 KB more PSRAM than a 380 one, all the time (calls, music search)
        code, out = self.run_tool(self.frames(side=466))
        self.assertEqual(code, 1, out)
        self.assertIn("NOT converted: 466x466 frames hold 848 KB of PSRAM for the face's two blocks, 284 KB more than a 380x380 face (564 KB)", out)
        self.assertIn("pass --big", out)
        self.assertFalse((self.t / "stage").exists())   # nothing converted

    def test_size_rule(self):
        self.assertEqual(paf.too_big(380, 380), "")
        self.assertEqual(paf.too_big(320, 320), "")
        self.assertIn("NOT converted", paf.too_big(400, 400))

    def test_other_sizes_refused(self):
        code, out = self.run_tool(self.frames(side=320))
        self.assertEqual(code, 1, out)
        self.assertIn("466x466 (full screen) or 380x380", out)


if __name__ == "__main__":
    unittest.main()
