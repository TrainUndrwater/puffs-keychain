"""A "face" show logs every loop (its fps), and the Gallery opening logs an fps line (26 Dec)."""
import unittest
from pathlib import Path

MAIN = Path(__file__).resolve().parents[2] / "firmware" / "main"


class Lines(unittest.TestCase):
    def test_face_show_logs_every_loop(self):
        src = (MAIN / "sprites.c").read_text()
        self.assertIn("(s_saved_pal[0] && strcmp(s_saved_pal, s_pal))", src)
        self.assertLess(src.index("static char s_saved_pal[32];"), src.index("(s_saved_pal[0] && strcmp(s_saved_pal, s_pal))"))

    def test_face_command_window(self):
        src = (MAIN / "sprites.c").read_text()
        self.assertIn('use_log("pal: %s frame %d late: %d ms (want %d), read %d ms"', src)
        self.assertIn('use_log("pal: %s restart read %d ms (frame 0, %s)"', src)
        self.assertIn("gap * 10 > want_ms * 13", src)
        self.assertIn("sprites_log_loops_for(120000);", (MAIN / "nav.c").read_text())

    def test_gallery_opening_fps(self):
        src = (MAIN / "nav.c").read_text()
        self.assertIn('use_log("panel gallery: %.1f fps', src)


if __name__ == "__main__":
    unittest.main()
