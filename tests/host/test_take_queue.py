"""Record at any time (owner, 20 Dec 6:57 PM): nothing dropped, asked in the order recorded, Puffs quiet meanwhile."""
import subprocess
import tempfile
import unittest
from pathlib import Path

MAIN = Path(__file__).resolve().parents[2] / "firmware" / "main"
C = r'''
#include "take_queue.h"
#include <assert.h>
int main(void) {
    take_queue_t q = {0}; take_t t; static ptt_rec_t a, b, c, d;
    assert(!take_pop(&q, &t));
    assert(take_push(&q, &a, 1, "alert1") && take_push(&q, &b, 2, NULL) && take_push(&q, &c, 3, ""));
    assert(take_pop(&q, &t) && t.rec == &a && !strcmp(t.about, "alert1"));
    assert(take_push(&q, &d, 4, "a-very-long-alert-id-that-does-not-fit"));
    assert(take_pop(&q, &t) && t.rec == &b && !t.about[0]);
    assert(take_pop(&q, &t) && t.rec == &c && t.n == 3);
    assert(take_pop(&q, &t) && t.rec == &d && strlen(t.about) == 23);
    assert(!take_pop(&q, &t));
    for (int i = 0; i < TAKE_MAX; i++) assert(take_push(&q, &a, i, NULL));
    assert(!take_push(&q, &a, 9, NULL) && q.n == TAKE_MAX);
    assert(take_end(1000, true, 500, false, false) == 0);
    assert(take_end(4000, true, 1600, false, false) == 1);
    assert(take_end(4000, false, 4000, false, false) == 0);
    assert(take_end(15000, false, 9000, false, false) == -1);
    assert(take_end(900, true, 0, true, false) == 1 && take_end(900, false, 0, true, false) == -1);
    assert(take_end(900, true, 0, true, true) == -1);
    assert(take_end(58000, true, 0, false, false) == 1);
    return 0;
}'''


def read(name):
    return (MAIN / name).read_text()


class TakeQueue(unittest.TestCase):
    def test_first_in_first_out(self):
        with tempfile.TemporaryDirectory() as d:
            src, exe = Path(d) / "t.c", Path(d) / "t"
            src.write_text(C)
            subprocess.run(["cc", "-Wall", "-I", str(MAIN), str(src), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

    def test_a_press_while_it_works_records(self):
        m = read("main.c")
        press = m[m.index("// a press while an earlier question is still being worked on"):]
        self.assertLess(press.index("take_want = true;"), press.index("cam_alert_tell()"))
        block = m[m.index("// ---- recordings made meanwhile"):m.index("// What should the critter look like right now?")]
        self.assertIn("if (talk == TALK_SPEAKING) talk_hush();", block)     # never talks over you
        self.assertIn("talk == TALK_IDLE && !take_on && takes.n", block)    # one at a time, in order
        self.assertIn("home_conv_until = 0;", block)
        self.assertIn("mood = MOOD_ASKING", m)

    def test_the_first_one_is_all_sent_before_its_buffer_is_used_again(self):
        self.assertIn("return s_busy && s_released && s_t_sent > 0;", read("talk.c"))
        self.assertIn("talk_sent()", read("main.c"))
        a = read("audio.c")
        t = a[a.index("ptt_rec_t *audio_ptt_take("):]
        t = t[:t.index("\n}\n")]
        self.assertLess(t.index("s_ptt_keep, true"), t.index("audio_ptt_end("))   # the first ask ending can't free it meanwhile
        self.assertIn("if (atomic_load(&s_ptt_keep)) return;", a)

    def test_waiting_bubbles_keep_their_order(self):
        n = read("nav.c")
        self.assertIn("void nav_chat_queue_add(void)", n)
        li = n[n.index("void nav_chat_listen(void)"):]
        self.assertIn("if (!queue_adopt()) you_typing();", li[:li.index("\n}\n")])


if __name__ == "__main__":
    unittest.main()
