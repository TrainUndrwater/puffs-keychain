"""No card work while holding a lock that LVGL-side code takes
"""
import re, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
CARD = re.compile(r"\b(fopen|fread|fwrite|fclose|opendir|readdir|rename|unlink|stat|card_done|card_frames|card_read|card_write|"
                  r"storage_append|storage_event|read_all|thumb_get|watch_request\w*|watch_post|nvs_commit|vTaskDelay)\s*\(")


def spans(src):
    """(start line, text) of each lock()..unlock() stretch: it ends at an unlock() at the lock's own brace depth (an
    unlock() inside a nested "{ ...; return; }" is an early way out, and the lock is still held after it)."""
    out, held, depth, ldepth, buf = [], None, 0, 0, []
    for i, l in enumerate(src.split("\n"), 1):
        code = l.split("//")[0]
        toks = re.split(r"(\bunlock\(\);|\block\(\);|[{}])", code)
        for tk in toks:
            if tk == "{": depth += 1
            elif tk == "}": depth -= 1
            elif tk == "lock();" and held is None: held, ldepth, buf = i, depth, []
            elif tk == "unlock();" and held is not None and depth == ldepth:
                out.append((held, "".join(buf))); held = None
            elif held is not None: buf.append(tk)
        if held is not None: buf.append("\n")
    return out


class NoCardUnderLock(unittest.TestCase):
    def check(self, name):
        bad = [(n, m.group(1)) for n, t in spans((FW / name).read_text()) for m in [CARD.search(t)] if m]
        self.assertEqual(bad, [], f"{name}: card/network/sleep work under its lock at {bad}")

    def test_camplay(self):
        self.check("camplay.c")

    def test_gallery(self):
        self.check("gallery.c")

    def test_frame_done_writes_after_unlock(self):
        c = (FW / "camplay.c").read_text()
        fd = c[c.index("static void frame_done("):]
        fd = fd[:fd.index("\n}\n")]
        last_unlock = fd.index("    unlock();\n    // no card work under s_mu")
        self.assertLess(last_unlock, fd.index("if (mark && card_frames(id, NULL) < 0) {"))
        self.assertIn("mark = !raw && s.saved == i;", fd)
        self.assertNotIn("card_done(id, i);\n            remember(id);", fd[:last_unlock])

    def test_a_stalled_write_cant_hold_lvgl(self):
        # the stall model: LVGL-side calls (camplay_start/stop/playing/busy, from Gallery's open, drag and close) only
        # ever wait for s_mu; s_mu is never held across card work (above), so a 30 s card stall delays none of them
        c = (FW / "camplay.c").read_text()
        for fn in ("bool camplay_busy(void)", "bool camplay_holds_awake(void)"):
            body = c[c.index(fn):]
            body = body[:body.index("\n")]
            self.assertIsNone(CARD.search(body))


if __name__ == "__main__":
    unittest.main()
