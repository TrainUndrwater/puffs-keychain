"""27 Dec: Juniper picked in Faces showed her first frame 344 ms after the pick, but her loop opens with ~0.5 s
of near-still frames, so she seemed to take ages to start. tools/face_start.py finds the first frame that moves
(three steps in a row over 2.0 mean brightness change on the lit area), tools/puffs_add_face.py adds start=N to the
profile line it prints, and the keychain starts a picked face there (only a pick: not a wake, a state change or a
loop's restart). The pick's wait is shorter (PAL_PICK_MS 520 -> 300) and the quick-ask stills (~580 KB) wait 4 s
after a pick instead of stopping the face as it begins to move. Made-up frames only."""
import ctypes
import importlib.util
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "tools"))
import face_start  # noqa: E402


def pspr(frames, version=2, loop_ms=1000):
    """A PSPR file of h x w RGB565 frames, as tools/sprites_to_sd.py writes them."""
    h, w = frames[0].shape
    out = b"PSPR" + struct.pack("<BBHHHH", version, 0, w, h, len(frames), loop_ms)
    for fr in frames:
        if version == 1:
            out += fr.astype("<u2").tobytes()
            continue
        body = b""
        for y in range(h):
            xs = np.nonzero(fr[y])[0]
            if not len(xs):
                body += struct.pack("<HH", 0, 0)
                continue
            x0, x1 = int(xs[0]), int(xs[-1]) + 1
            body += struct.pack("<HH", x0, x1 - x0) + fr[y, x0:x1].astype("<u2").tobytes()
        out += struct.pack("<I", len(body)) + body
    return out


def bust(dx=0, shade=0x7BEF, wiggle=0):
    """A grey square on black (40x40), moved dx px; wiggle flips a few pixels (a breath's noise)."""
    fr = np.zeros((40, 40), np.uint16)
    fr[10:36, 8 + dx:28 + dx] = shade
    if wiggle:
        fr[12, 10:10 + wiggle] = 0xFFFF
    return fr


class Detect(unittest.TestCase):
    def detect(self, frames, version=2):
        with tempfile.TemporaryDirectory() as t:
            p = Path(t) / "idle.bin"
            p.write_bytes(pspr(frames, version))
            return face_start.start_of(p)

    def test_still_frames_then_motion(self):
        frames = [bust(wiggle=i % 2) for i in range(6)] + [bust(dx=2 * k) for k in range(1, 6)] + [bust()] * 8
        self.assertEqual(self.detect(frames), 5)            # the step 5 -> 6 is the first of the moving run
        self.assertEqual(self.detect(frames, version=1), 5)  # raw v1 frames read the same

    def test_moving_from_the_start_is_zero(self):
        self.assertEqual(self.detect([bust(dx=2 * k) for k in range(8)] + [bust()] * 8), 0)

    def test_one_flicker_doesnt_count(self):
        frames = [bust()] * 3 + [bust(dx=4)] + [bust()] * 4 + [bust(dx=2 * k) for k in range(5)] + [bust()] * 8
        # 2->3 and 3->4 move (the flicker), 4->5 doesn't: the run starts at 8 (8->9, 9->10, 10->11 all move)
        self.assertEqual(self.detect(frames), 8)

    def test_never_moving_or_late_is_zero(self):
        self.assertEqual(self.detect([bust()] * 12), 0)
        self.assertEqual(self.detect([bust()] * 14 + [bust(dx=2 * k) for k in range(4)]), 0)   # past half the loop

    def test_add_face_puts_start_on_the_profile_line(self):
        spec = importlib.util.spec_from_file_location("puffs_add_face", ROOT / "tools" / "puffs_add_face.py")
        paf = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(paf)
        frames = [bust()] * 4 + [bust(dx=2 * k) for k in range(1, 6)] + [bust()] * 6
        with tempfile.TemporaryDirectory() as t:
            p = Path(t) / "idle.bin"
            p.write_bytes(pspr(frames))
            self.assertEqual(paf.with_start("grow=110 bottom=466", p), ("grow=110 bottom=466 start=3", 3))
            self.assertEqual(paf.with_start(None, p), ("start=3", 3))
            self.assertEqual(paf.with_start("width=311 start=9", p)[0], "width=311 start=9")   # given: kept
        src = (ROOT / "tools" / "puffs_add_face.py").read_text()
        self.assertIn('print(f"starts moving at frame {start}; profile line: {a.name} {line}".rstrip())', src)


class Firmware(unittest.TestCase):
    s = (FW / "sprites.c").read_text()

    def test_profile_start_parsed(self):
        with tempfile.TemporaryDirectory() as t:
            so = Path(t) / "vc.so"
            subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "voicechat_logic.c"), "-lm"], check=True)
            vc = ctypes.CDLL(str(so))
            st = lambda line, n=114: vc.vc_profile_start(line.encode() if line is not None else None, n)
            self.assertEqual(st(" width=311 bottom=466 start=5"), 5)
            self.assertEqual(st(" width=311 bottom=466"), 0)
            self.assertEqual(st(" start=114"), 0)     # past the loop's end: from 0
            self.assertEqual(st(" start=-3"), 0)
            self.assertEqual(st(None), 0)

    def test_start_only_on_a_pick(self):
        s = self.s
        self.assertIn("start_at = face_pending && cur == SPR_IDLE && !vid ? voicechat_face_start(s_pal, h.frames) : 0;", s)
        # face_pending comes only from a chosen face (sprites_set_pal / a "face" show)
        self.assertIn("if (s_face_new) face_pending = true;", s)
        loop0 = s[s.index("if (frame == 0 || frame == h.frames) {"):]
        loop0 = loop0[:loop0.index("int64_t r0 = esp_timer_get_time();")]
        self.assertIn("off_t o = frame_at(fd, &h, start_at, frame_bytes);", loop0)
        self.assertIn("if (o > 0) { at = o; frame = start_at; pace_t0 = t0 - pdMS_TO_TICKS(face_due_ms(start_at, h.loop_ms, h.frames)); }", loop0)   # the frame clock as if from frame 0
        self.assertIn("start_at = 0;", loop0)                 # once: the loop comes round to frame 0 as ever
        self.assertIn("src_seek(fd, at, sizeof(h) + s_p8_len, !vid && !s_from_mem && h.frames > 1);", loop0)   # 27 Dec: after v3's palettes
        self.assertIn("s_idle_pos = at;", loop0)

    def test_frame_walk_reads_lengths_only(self):
        a = self.s.index("static off_t frame_at(")
        fa = self.s[a:self.s.index("\n}\n", a)]
        self.assertIn("pread(fd, &len, 4, o)", fa)            # the file's place doesn't move
        self.assertIn("o + (off_t)n * (off_t)frame_bytes", fa)  # v1: straight arithmetic
        self.assertIn("memcpy(&len, s_idle_mem + o, 4)", fa)   # a loop kept in PSRAM: no card at all
        vc = (FW / "voicechat.c").read_text()
        b = vc.index("bool voicechat_face_profile(const char *pal, char *line, size_t n)")
        read = vc[b:vc.index("static void bake(int64_t now)", b)]
        self.assertIn("heap_caps_malloc(2048, MALLOC_CAP_SPIRAM)", read)
        self.assertNotRegex(read, r"char \w+\[\d{4,}\]")   # no stack: the player's is 8 KB, and the main task had 1,000 bytes left (30 Dec)
        self.assertEqual(read.count("fopen("), 1)              # one reader for the line and the start

    def test_waits_shortened(self):
        nav = (FW / "nav.c").read_text()
        self.assertIn("#define PAL_PICK_MS 300 ", nav)
        a = self.s.index("static void load_talk_stills(void)")
        lt = self.s[a:self.s.index("\n}\n", a)]
        self.assertLess(lt.index("measure_head();"), lt.index("STILLS_AFTER_PICK_US) return;"))
        self.assertLess(lt.index("STILLS_AFTER_PICK_US) return;"), lt.index("load_still_file(path"))
        self.assertIn("#define STILLS_AFTER_PICK_US 4000000", self.s)


if __name__ == "__main__":
    unittest.main()
