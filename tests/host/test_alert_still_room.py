"""Camera alerts with no picture after 30 s (26-27 Dec: 7 of 9, PSRAM's largest 49-240 KB with the face's frame
blocks held). The full-screen player let the face's frames go only once it was up, and it came up only with its
still, which needed that room. camera_still now makes the player's room first (cam_alert_make_room, as drawings
and place maps do) once the Mac has the still, then takes the picture's buffer: the pixels before the JPEG."""
import pathlib, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


def body(src, head):
    s = src[src.index(head):]
    return s[:s.index("\n}\n")]


class StillRoom(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.w = (FW / "watch.c").read_text()
        cls.still = body(cls.w, "static uint16_t *camera_still(")
        cls.px = body(cls.w, "static uint16_t *still_px(")

    def test_room_made_for_the_player_only(self):
        s = self.still
        self.assertIn("cam_alert_make_room(true);", s)
        rnd = s[s.index("if (round) {"):s.index("room = true;")]
        self.assertIn("if (!side || (jpg && (n <= 4 || px))) break;", rnd)   # a card's still, or no still yet: nothing let go
        self.assertLess(rnd.index("break;"), rnd.index("cam_alert_make_room(true);"))
        self.assertLess(rnd.index("break;"), rnd.index("cam_alert_make_room_still("))
        self.assertIn("still_room_wait(", rnd)   # waits for the face to let go, bounded
        self.assertIn("sprites_frames_released()", body(self.w, "static bool still_room_wait("))
        self.assertIn("#define STILL_ROOM_WAIT_MS 1000", self.w)

    def test_pixels_before_the_jpeg(self):
        s = self.still
        self.assertLess(s.index("px = still_px(side != NULL, one, &full);"), s.index("jpg = psram_malloc_if_room(jcap, PSRAM_ROOM_SPARE);"))
        self.assertLess(s.index("camplay_still_read(id, jpg, jcap)"), s.index("request_st(path"))   # the SD card first

    def test_a_frame_block_for_the_player(self):
        p = self.px
        self.assertIn("camplay_fits(bb_free, bb_largest, CAM_ALERT_PX, 1)", p)
        self.assertIn("bigbuf_get(STILL_FULL_BYTES, false)", p)
        self.assertIn("#define STILL_FULL_BYTES ((size_t)CAM_ALERT_PX * CAM_ALERT_PX * 2 + 16)", self.w)   # a free frame block counts in bigbuf_room

    def test_the_hold_goes_back_unless_a_player_opens(self):
        c = (FW / "cam_alert.c").read_text()
        self.assertIn("if (s_room_held && !s_room_long && !s_root && !s_wait.set && now_ms() - s_room_at > ROOM_HOLD_MS)", c)
        self.assertIn("s_room_held = false;   // (the room made ahead is this player's now", c)

    def test_said_in_the_log(self):
        self.assertIn('"camera %s: room made for its still (%s), %d px"', self.still)
        self.assertIn('"one frame block, the face held" : "the face let go first"', self.still)
        self.assertIn('"camera %s: no room for its still%s: PSRAM free %u KB, largest %u"', self.still)


if __name__ == "__main__":
    unittest.main()
