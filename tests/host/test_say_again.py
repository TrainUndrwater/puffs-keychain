"""The "say that again?" line comes only when nothing at all came back for what you said (31 Dec: it talked over an
answer). live_chat.c's and live.c's own code over a made-up clock; the Mac, the speaker and Messages are stand-ins."""
import pathlib, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


def body(src, head):
    i = src.index(head + "\n{")
    return src[i:src.index("\n}\n", i) + 3]


C, L = (FW / "live_chat.c").read_text(), (FW / "live.c").read_text()
SRC = """
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <stdarg.h>
#include "live_logic.h"
enum { LIVE_CONNECTING, LIVE_LISTENING, LIVE_LOOKING };
#define SPEAKING_MS 700
#define pdMS_TO_TICKS(x) (x)
static long long T; static int64_t s_t0; static int64_t now_ms(void) { return T; }
static atomic_bool s_busy = true, s_stop, s_spk_mute, s_spk_run = true, s_note_due; static atomic_int s_again_n, s_again_pos, s_voice_in_at, s_state = LIVE_LISTENING;
static int16_t *volatile s_again_pcm; static char s_note_out[600];
static bool s_on = true, s_sending, s_turn_words, s_asked, s_wave_due, hung, begun, begun_sound; static char s_why[8];
static volatile bool s_again_busy, s_again_off; static int s_again_last[LIVE_AGAIN_SKIP] = { -1, -1 }; static live_wave_t s_wv;
static int V, Q = 60000, shown, fetched, look0 = -1, look1 = -1, ans0 = -1, ans1 = -1, words_at = -1, hang_at = -1, fetch_ms = 900, silence = 1; static unsigned U;
static int says[8][2], nsays;
static int live_state(void) { return atomic_load(&s_state); }
static bool live_busy(void) { return atomic_load(&s_busy); } static bool live_hung(void) { return hung; } static bool audio_incognito(void) { return false; }
static void live_mic_voice(int *v, int *q, unsigned *u) { *v = V; *q = Q; *u = U; }
static void nav_chat_live_line(const char *w) { (void)w; } static void nav_talk_home_open(const char *w) { (void)w; }
static void nav_chat_live_say(const char *w) { (void)w; shown++; } static void nav_chat_live_break(void) {}
static void use_log(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); puts(""); }
#define heap_caps_free free
#define voices_again_done(p)
#define vTaskDeleteWithCaps(x)
static void words_in(bool you);
static void wave_tick(void);
static void world(int ms)        // time goes by, 20 ms at a time; the call's own tick runs with it
{
    for (; ms > 0; ms -= 20) {
        T += 20; Q += 20;
        for (int i = 0; i < nsays; i++) if (T == says[i][0]) { V = says[i][1]; Q = 0; U++; }
        if (T == look0) s_state = LIVE_LOOKING;
        if (T == look1) s_state = LIVE_LISTENING;
        if (T == words_at) words_in(true);
        if (ans0 >= 0 && T >= ans0 && T < ans1) atomic_store(&s_voice_in_at, (int)T);
        if (T == ans0 + 200 && ans0 >= 0) words_in(false);
        if (T == hang_at) hung = true;
        int n = atomic_load(&s_again_n);   // the speaker
        if (n) { atomic_fetch_add(&s_again_pos, 320); if (atomic_load(&s_again_pos) >= n) atomic_store(&s_again_n, 0); }
        wave_tick();
    }
}
static void vTaskDelay(int ms) { world(ms); }
static int voices_again_fetch(const char *skip, bool text, char *w, int cap, int *num, int16_t **pcm)
{ (void)skip; fetched++; world(fetch_ms); snprintf(w, cap, "again"); *num = 3; if (text) return 0; *pcm = calloc(32000, 2); return 32000; }
"""
MAIN = """
static bool again_start(bool sound) { if (s_again_busy) return false; s_again_busy = true; s_again_off = false; begun = true; begun_sound = sound; return true; }
static void words_in(bool you)
{
    if (you) { s_turn_words = true; s_asked = false; s_again_off = true; }
    %s
}
int main(int c, char **v)
{
    for (int i = 1; i < c; i++) {
        int a = 0, b = 0;
        if (sscanf(v[i], "say=%%d,%%d", &a, &b) == 2) { says[nsays][0] = a; says[nsays++][1] = b; }
        sscanf(v[i], "look=%%d,%%d", &look0, &look1); sscanf(v[i], "answer=%%d,%%d", &ans0, &ans1);
        sscanf(v[i], "words=%%d", &words_at); sscanf(v[i], "hang=%%d", &hang_at);
    }
    while (T < 40000) { world(20); if (begun) { begun = false; again_task((void *)(intptr_t)begun_sound); } }
    printf("shown %%d fetched %%d note %%d asked %%d\\n", shown, fetched, (int)atomic_load(&s_note_due), s_asked);
}
"""


class SayAgain(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = tempfile.TemporaryDirectory()
        cls.addClassCleanup(d.cleanup)
        puffs = C[C.index("else { s_wv.st = 0;"):].splitlines()[0][5:]
        code = SRC + "bool live_answering(void);\n" + "".join(body(L, h) for h in (
            "bool live_answering(void)", "bool live_again_play(const int16_t *pcm, int n)", "int live_again_said(int n)"))
        code += "static bool live_again_playing(void) { return atomic_load(&s_again_n) > 0; }\nstatic void live_again_stop(void) { atomic_store(&s_again_n, 0); }\n"
        code += "static bool again_start(bool sound);\n" + body(C, "static void again_task(void *arg)") + body(C, "static void wave_tick(void)") + MAIN % puffs
        p = pathlib.Path(d.name)
        (p / "a.c").write_text(code)
        subprocess.run(["cc", "-w", "-O1", "-I", str(FW), "-o", str(p / "a"), str(p / "a.c"), str(FW / "live_logic.c"), "-lm"], check=True)
        cls.exe = str(p / "a")

    def go(self, *a):
        return subprocess.run([self.exe, *a], check=True, capture_output=True, text=True, timeout=20).stdout

    NOTHING = "shown 0 fetched 0 note 0"

    def test_nothing_came_back_it_asks_once_and_gpt_knows(self):
        o = self.go("say=1000,900", "say=20000,900")
        self.assertIn("said and shown, 2000 of 2000 ms heard", o)
        self.assertIn("shown 1 fetched 1 note 1", o)

    def test_a_cough_in_a_long_lookup(self):       # the talk of 31 Dec: understood, 14.8 s, the cough's 8 s end just after it
        for cough in range(8000, 21000, 500):
            self.assertIn(self.NOTHING, self.go("say=1000,2000", "words=1400", "look=7000,21800", f"say={cough},700", "answer=23000,30000"), cough)

    def test_the_lookup_ends_around_the_8_seconds(self):
        for end in range(8000, 11000, 100):
            self.assertIn(self.NOTHING, self.go("say=1000,900", f"look=3000,{end}", f"answer={end + 1200},{end + 6000}"), end)

    def test_an_answer_while_the_line_is_fetched_or_said(self):
        for at in range(1500, 9400, 100):
            self.assertIn(self.NOTHING, self.go("say=1000,900", f"answer={at},{at + 5000}"), at)   # the wait
        for at in range(9500, 10300, 100):          # being fetched: nothing said, shown or told
            o = self.go("say=1000,900", f"answer={at},{at + 5000}")
            self.assertIn("shown 0 fetched 1 note 0 asked 0", o, at)
        for at in range(10400, 12200, 100):         # being said: cut at once, GPT not told
            o = self.go("say=1000,900", f"answer={at},{at + 5000}")
            self.assertIn("note 0", o, at)
            self.assertNotIn("2000 of 2000", o, at)

    def test_a_lookup_begun_while_it_is_fetched(self):
        self.assertIn("shown 0 fetched 1 note 0", self.go("say=1000,900", "look=9800,20000"))

    def test_a_hang_up(self):
        self.assertIn("shown 1 fetched 1 note 0", self.go("say=1000,900", "hang=3000"))   # never answered: the line in words, as before
        self.assertIn(self.NOTHING, self.go("say=1000,900", "look=2000,9000", "hang=5000"))   # understood: none

    def test_a_missed_turn_after_an_answered_one(self):
        o = self.go("say=1000,900", "words=1800", "answer=3000,6000", "say=12000,900")
        self.assertIn("shown 1 fetched 1 note 1", o)


if __name__ == "__main__":
    unittest.main()
