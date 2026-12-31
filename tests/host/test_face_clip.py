"""The jump after a wake (29 Dec): a wake plays the
"wake" state for 2.6 s, then idle; on a one-loop face both are the same clip, opened twice, with a fade between. The rule
that keeps it going is taken from sprites.c itself and run here, frame by frame, with and without it."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
SRC = (FW / "sprites.c").read_text()
IDLE, LISTENING, THINKING, TALKING, SLEEP, WAKE, COUNT = range(7)
RULE = SRC[SRC.index("        sprite_state_t want = s_want;\n"):SRC.index("        if (want != cur || !f || (want == SPR_SLEEP")]

C = """
#include "face_clip_logic.h"
typedef enum { SPR_IDLE, SPR_LISTENING, SPR_THINKING, SPR_TALKING, SPR_SLEEP, SPR_WAKE, SPR_COUNT } sprite_state_t;
static int8_t s_clip[SPR_COUNT];
static face_clip_id_t id[SPR_COUNT];
static void clips_look(void) { face_clips(id, SPR_COUNT, SPR_IDLE, s_clip); }
void file(int st, int what) { id[st].n = what ? 4 : 0; id[st].size = 1000; memset(id[st].head, what, 4); }
// want[t]: the state asked for at tick t, -1 a new face. out: the frame shown, fade: whether it began a fade
void run(const int *asked, int n, int frames, int slow, int *out, int *fade)
{
    sprite_state_t s_want = SPR_IDLE, cur = SPR_COUNT;
    bool s_low_color = false, s_reopen = false, s_face_new = false;
    const void *f = 0, *vid = 0;
    int frame = 0, wait = 0;
    for (int t = 0; t < n; t++) {
        fade[t] = 0;
        if (asked[t] < 0) s_reopen = s_face_new = true; else s_want = (sprite_state_t)asked[t];
RULE
        if (want != cur || !f || s_reopen) {
            fade[t] = cur != SPR_COUNT && want != cur;
            f = id; cur = want; frame = 0; s_reopen = s_face_new = false; wait = slow;
        }
        (void)low; (void)vid;
        if (wait > 0) { wait--; out[t] = -1; continue; }   // still reading from the card: the picture before stays
        out[t] = frame;
        frame = (frame + 1) % frames;
    }
}
"""


def lib(tmp, name, rule):
    c, so = Path(tmp) / (name + ".c"), Path(tmp) / (name + ".so")
    c.write_text(C.replace("RULE", rule))
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Wno-unused-function", "-Werror", "-I", str(FW), "-o", str(so), str(c)], check=True)
    return ctypes.CDLL(str(so))


class Clip(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.now = lib(cls.tmp.name, "now", RULE)
        cls.before = lib(cls.tmp.name, "before", "sprite_state_t want = s_want; bool low = s_low_color;")

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def play(self, c, asked, files=(7, 0, 0, 0, 0, 0), frames=40, slow=0):
        for st, what in enumerate(files):
            c.file(st, what)
        n = len(asked)
        out, fade = (ctypes.c_int * n)(), (ctypes.c_int * n)()
        c.run((ctypes.c_int * n)(*asked), n, frames, slow, out, fade)
        return [x for x in out if x >= 0], sum(fade)

    def smooth(self, asked, **k):
        got, fades = self.play(self.now, asked, **k)
        self.assertEqual((got, fades), ([i % 40 for i in range(len(got))], 0))

    WAKE_UP = [WAKE] * 26 + [IDLE] * 80

    def test_the_jump_as_it_was(self):
        got, fades = self.play(self.before, self.WAKE_UP)
        self.assertEqual((got[25], got[26], fades), (25, 0, 1))   # 2.6 s in: a fade, and from the start again

    def test_a_wake_plays_on(self):
        self.smooth(self.WAKE_UP)
        self.smooth(self.WAKE_UP, files=(7, 7, 7, 7, 7, 7))      # copies of idle, as the converter makes them
        self.smooth(self.WAKE_UP, slow=9)                        # a slow card
        self.smooth([IDLE] * 9 + [SLEEP] * 3 + self.WAKE_UP)     # it was asleep

    def test_a_second_wake_in_the_middle(self):
        self.smooth([WAKE] * 26 + [IDLE] * 5 + [SLEEP] * 2 + [WAKE] * 26 + [IDLE] * 50)

    def test_a_talk_starts_and_ends(self):
        self.smooth([IDLE] * 13 + [LISTENING] * 11 + [THINKING] * 9 + [TALKING] * 30 + [IDLE] * 40)

    def test_another_clip_still_switches(self):
        got, fades = self.play(self.now, [IDLE] * 10 + [TALKING] * 5 + [THINKING] * 5, files=(7, 0, 0, 9, 0, 0))
        self.assertEqual((got[10], got[15], fades), (0, 0, 2))

    def test_a_new_face_starts_over(self):
        self.assertEqual(self.play(self.now, [WAKE] * 5 + [-1] + [WAKE] * 5)[0], [0, 1, 2, 3, 4, 0, 1, 2, 3, 4, 5])

    def test_in_the_build(self):
        self.assertIn("if (face_same_clip(s_clip, cur, want)) cur = want;", RULE)
        self.assertIn("s_clips_dir[0] = 0;", SRC)   # a face's new files: looked at again


if __name__ == "__main__":
    unittest.main()
