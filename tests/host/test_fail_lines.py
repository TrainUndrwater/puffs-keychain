"""Faults the harness reads in battery.log (29 Dec): neither talk control in Messages, a notes copy that gave up, saved
groups the card didn't take. Each at most once in 10 minutes, never a word, a name or a title."""
import pathlib
import re
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731
PROG = r"""
#include <assert.h>
#include <string.h>
#include "fail_log.h"
#include "mynotes_logic.h"
static int run(fail_neither_t *f, bool up, bool bar, bool mic, int64_t from, int64_t to)
{ int n = 0; for (int64_t t = from; t <= to; t += 16) n += fail_neither(f, up, bar, mic, t); return n; }
int main(void) {
    fail_neither_t f = { 0 };
    assert(run(&f, true, false, false, 0, 1990) == 0);            /* a moment between the two is no fault */
    assert(run(&f, true, false, true, 2000, 9000) == 0 && run(&f, true, true, false, 9000, 20000) == 0);
    assert(run(&f, false, false, false, 20000, 60000) == 0);      /* Messages down, or on its way */
    assert(run(&f, true, false, false, 60000, 61990) == 0);
    assert(run(&f, true, false, false, 62000, 62100) == 1);       /* more than 2 s: said */
    assert(run(&f, true, false, false, 62116, 62000 + 590000) == 0);
    assert(run(&f, true, false, false, 62000 + 590016, 62000 + 620000) == 1);   /* still so 10 minutes on: once more */
    assert(run(&f, true, false, true, 700000, 700016) == 0 && run(&f, true, false, false, 700032, 710000) == 0);   /* again within 10: held */
    fail_neither_t g = { 0 };
    assert(!fail_looking(&g, 0)); fail_neither(&g, true, false, false, 1000);
    assert(fail_looking(&g, 3050) && !fail_looking(&g, 3200));    /* then the tick may rest: a lasting fault costs no battery */
    int64_t next = 0;
    assert(fail_due(&next, 5) && !fail_due(&next, 6) && !fail_due(&next, 5 + FAIL_AGAIN_MS - 1) && fail_due(&next, 5 + FAIL_AGAIN_MS));
    for (int s = MN_SILENT; s <= MN_IN_USE; s++) { assert(strlen(mn_stop_words(s)) > 5); for (int o = 0; o < s; o++) assert(strcmp(mn_stop_words(s), mn_stop_words(o))); }
    assert(!strcmp(mn_stop_words((mn_stop_t)99), "?") && !strcmp(mn_stop_words(MN_NOT_TAKEN), "the card didn't take it"));
    return 0;
}
"""


class FailLines(unittest.TestCase):
    def test_when_each_is_said(self):
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "t.c").write_text(PROG)
        subprocess.run(["cc", "-std=gnu11", "-Wall", "-Werror", "-fsanitize=address,undefined", "-I", str(FW), "-o", str(d / "t"), str(d / "t.c"), str(FW / "mynotes_logic.c"), "-lm"], check=True)
        subprocess.run([str(d / "t")], check=True)

    def test_messages_is_looked_at_as_it_is_on_the_screen(self):
        t = read("voicechat.c")
        t = t[t.index("static void tick(lv_timer_t *tm)"):]
        self.assertLess(t.index("chat_tick(now, chat);"), t.index("fail_neither(&neither, up, s_ov && lv_obj_is_visible(s_ov), s_mic && lv_obj_is_visible(s_mic), now)"))
        self.assertIn("&& !fail_looking(&neither, now))\n        timer_pause();", t)      # it goes on looking till the 2 s are up

    def test_a_stopped_copy_says_why_and_someone_using_puffs_is_no_fault(self):
        m = read("mynotes.c")
        sync = m[m.index("static void sync_mac(void)"):m.index("static bool sync_due(void)")]
        self.assertIn("if (!whole && s_stop != MN_IN_USE)", sync)
        self.assertIn("if (fail_due(&fault, now_ms())) use_log(", sync)
        for why in ("MN_SILENT", "MN_SAID_NO", "MN_CUT", "MN_NOT_TAKEN", "MN_BAD_LIST", "MN_NO_MEMORY", "MN_IN_USE"):
            self.assertIn(f"s_stop = {why};", m)

    def test_saved_groups_go_by_musics_own_limit(self):
        m = read("music.c")
        self.assertIn('music_log("saved groups: not copied (the card didn\'t take them)', m)
        self.assertIn("#define AGAIN_MS (10 * 60 * 1000)", read("music_log.c"))

    def test_no_words_in_them(self):
        for f in ("voicechat.c", "mynotes.c"):
            line = re.search(r'use_log\("\w+: fault: [^;]*;', read(f)).group(0)
            self.assertNotRegex(line, r"\bname\b|s_name|text|title")


if __name__ == "__main__":
    unittest.main()
