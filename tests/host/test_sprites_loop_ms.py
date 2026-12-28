"""sprites_to_sd.py takes a scene's own timing (23 Dec: the 15 s Christmas diorama at 200 ms a frame
would have played in 2.6 s with the fixed loop)."""
import sys
import unittest
from pathlib import Path

SRC = (Path(__file__).resolve().parents[2] / "tools" / "sprites_to_sd.py").read_text()


class LoopMs(unittest.TestCase):
    def test_option_and_default(self):
        self.assertIn('"--loop-ms", type=int, default=LOOP_MS', SRC)
        self.assertIn("LOOP_MS = 2600", SRC)

    def test_header_uses_it(self):
        self.assertEqual(SRC.count("size, size - top, n, loop_ms))"), 1)
        self.assertEqual(SRC.count("sw // size, loop_ms))"), 1)
        self.assertNotIn(", LOOP_MS))", SRC)

    def test_16_bit_bound(self):
        self.assertIn("0 < loop_ms <= 65535", SRC)
        self.assertIn("a.legacy, a.loop_ms, a.keep_fades,", SRC)



class OneLoop(unittest.TestCase):
    # owner, 23 Dec 9:03 AM: "we're no longer using the thinking talking etc. If there's only a single
    # version of the animation": a one-row sheet is written once, as idle (no mood copies)
    def test_one_row_is_idle_only(self):
        self.assertIn('states = ["idle"] if rows == 1 else', SRC)
        self.assertIn("if rows is None and h in FRAME_SIZES and w % h == 0:", SRC)
        self.assertIn("choices=[1, 4, 6, 8, 11, 12]", SRC)

    def test_keychain_plays_idle_for_a_missing_mood(self):
        fw = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "sprites.c").read_text()
        self.assertIn("if (!f && want != SPR_IDLE) {   // missing row: idle\n                    f = open_state(SPR_IDLE, &h);", fw)


    def test_keychain_dims_sleep_when_it_plays_idle(self):
        fw = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "sprites.c").read_text()
        self.assertIn("sleep_dim = f && want == SPR_SLEEP && !low;", fw)
        self.assertIn("if (ok && sleep_dim && !p8) dim_spans(slot, s_w, s_h);", fw)   # (v3: its palettes, 27 Dec)
        self.assertIn("* 115 >> 8", fw)   # 45%, as the converter's sleep copy (dim=0.45)



class Retire(unittest.TestCase):
    # owner, 23 Dec 9:09 AM: hide reindeer v1/v2 from Faces but keep them; the keychain's existing
    # /api/sprites-retire moves a folder aside (no flash needed), the upload tool calls it
    def test_upload_tool_retires(self):
        up = (Path(__file__).resolve().parents[2] / "tools" / "puffs_upload_pals.py").read_text()
        self.assertIn('"--retire", action="store_true"', up)
        self.assertIn('call("POST", "/api/sprites-retire?name=" + pal', up)
        fw = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "sync.c").read_text()
        self.assertIn('"/api/sprites-retire", .method = HTTP_POST', fw)

    def test_retire_retries_once_without_a_traceback(self):
        # 23 Dec 9:14: the owner's --retire timed out while an update was arriving: a traceback
        up = (Path(__file__).resolve().parents[2] / "tools" / "puffs_upload_pals.py").read_text()
        # 27 Dec: a missed answer (or 409 "in use") now waits and asks again (tools/upload_wait.py), not just once
        self.assertIn('send(lambda: call("POST", "/api/sprites-retire?name=" + pal, b"", timeout=30), pal)', up)
        self.assertIn("except (OSError, TimeoutError) as e:", up)
        self.assertIn("not on the card (already hidden", up)



class FacesList(unittest.TestCase):
    # 23 Dec 10:10 AM: "Reindeer 4 is still missing?" / "Reindeer five is missing too": the Faces scan
    # stopped at PALS_MAX 16 folders, so new faces past the 16th never showed
    def test_room_for_24_faces_in_psram(self):
        nav = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()
        self.assertIn("#define PALS_MAX 24", nav)
        self.assertIn("static EXT_RAM_BSS_ATTR char PAL_DIR[PALS_MAX][24], PAL_NAME[PALS_MAX][24];", nav)
        self.assertIn("int gap = PALS_N > 16 ? 3 : PAL_DOT_GAP;", nav)
        self.assertIn("x += w + gap;", nav)

    def test_a_loops_fade_to_black_is_cut(self):
        # owner, 23 Dec 11:57 AM: "There's also a fade to black in between playing that I don't like": reindeer5's
        # frames ran 0, 3, 12, 23, 32 ... 50 ... 30, 21, 12, 5, 1, 0 bright; the dark ends go, the middle stays
        sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
        import sprites_to_sd
        means = [0, 3.4, 12.3, 23.4, 32.5, 36.5, 37.1] + [45.0] * 160 + [49.7, 45.9, 39.2, 30.6, 21.3, 12.4, 5.5, 1.0, 0.0]
        a, b = sprites_to_sd.fade_trim(means)
        self.assertEqual(a, 5)                    # 0..32.5 cut (under 0.75 x the median 45)
        self.assertEqual(len(means) - b, 6)       # 30.6 .. 0 cut
        self.assertEqual(sprites_to_sd.fade_trim([40.0] * 50), (0, 50))   # no fade: nothing cut
        self.assertEqual(sprites_to_sd.fade_trim([0.0] * 50 + [40.0] * 50)[0], 15)   # never more than 15% an end

    def test_only_visible_faces_take_a_place(self):
        # owner, 23 Dec 10:28 AM: "These limits should apply to visible faces only": hidden folders, the
        # uploader's x.new / x.old-N, retired names and folders with no idle.bin are skipped before counting;
        # retired faces live in puffs/sprites-retired/, outside the scanned folder
        nav = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()
        scan = nav[nav.index("static void pals_scan(void)"):]
        scan = scan[:scan.index("closedir(d)")]
        skip = scan.index("if (e->d_name[0] == '.' || strchr(e->d_name, '.')")
        retired = scan.index("if (!sprites_pal_present(e->d_name)) continue;")
        count = scan.index("n++;", retired)
        self.assertLess(skip, retired)
        self.assertLess(retired, count)
        sync = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "sync.c").read_text()
        self.assertIn('#define RETIRED_ROOT STORAGE_ROOT "/puffs/sprites-retired"', sync)

    def test_upload_tool_lists(self):
        up = (Path(__file__).resolve().parents[2] / "tools" / "puffs_upload_pals.py").read_text()
        self.assertIn('call("GET", "/api/sprites", None, timeout=30)', up)


if __name__ == "__main__":
    unittest.main()
