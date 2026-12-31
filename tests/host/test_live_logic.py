"""Live voice on the keychain (owner, 21 Dec 2026): the Mac's frames, hanging up by itself, the sound
waiting for the speaker, and that press-to-talk stays turn by turn."""
import subprocess, tempfile, unittest
from pathlib import Path

M = Path(__file__).resolve().parents[2] / "firmware" / "main"
A = (M / "audio.c").read_text()
PROG = r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "live_logic.h"
static char log_[4096]; static int big;
static void cb(void *a, char t, const char *p, size_t n) {
    (void)a; assert(p[n] == 0);
    if (n > 100) { big++; return; }
    size_t k = strlen(log_);
    snprintf(log_ + k, sizeof(log_) - k, "%c:%s;", t, p);
}
static size_t frame(uint8_t *o, char t, const void *p, size_t n) {
    o[0] = t; o[1] = n; o[2] = n >> 8; o[3] = n >> 16; memcpy(o + 4, p, n); return n + 4;
}
int main(void) {
    /* frames, cut anywhere */
    static uint8_t in[80000]; static char x[40000]; memset(x, 'x', sizeof(x));
    size_t n = 0;
    n += frame(in + n, 'S', "v=0", 3); n += frame(in + n, 'L', "{}", 2); n += frame(in + n, 'W', "", 0);
    n += frame(in + n, 'S', x, LIVE_SDP_MAX + 1);     /* too long: dropped */
    n += frame(in + n, 'W', x, 30000);                /* cut, never past the buffer */
    n += frame(in + n, 'U', "bye", 3);
    for (int step = 1; step < 5000; step = step * 3 + 1) {
        live_frames_t f = { .buf = malloc(LIVE_SDP_MAX + 1) };
        log_[0] = 0; big = 0;
        for (size_t i = 0; i < n; i += step) live_frames_feed(&f, in + i, n - i < (size_t)step ? n - i : step, cb, 0);
        assert(!strcmp(log_, "S:v=0;L:{};W:;U:bye;")); assert(big == 1);
        free(f.buf);
    }
    /* a weather card comes whole, as big as a question's can be */
    static uint8_t cf[LIVE_SDP_MAX + 1]; live_frames_t c1 = { .buf = (char *)cf }; big = 0;
    n = frame(in, 'F', x, 8192); live_frames_feed(&c1, in, n, cb, 0); assert(big == 1 && strlen((char *)cf) == 8192);
    n = frame(in, 'F', x, LIVE_SDP_MAX + 1); live_frames_feed(&c1, in, n, cb, 0); assert(big == 1);   /* half a card is no use */
    /* as loud as the Mac's voices, whatever came; no clipping, and silence stays silent */
    for (int amp = 1200; amp <= 9600; amp *= 2) {
        live_level_t lv = {0}; live_level_begin(&lv, "marin"); int16_t s[320]; double sq = 0; int most = 0;
        for (int f = 0; f < 1500; f++) {
            for (int i = 0; i < 320; i++) s[i] = f % 50 < 35 ? amp * sinf((f * 320 + i) / 5.0f) : 0;
            live_level(&lv, s, 320);
            for (int i = 0; i < 320; i++) { if (abs(s[i]) > most) most = abs(s[i]); if (f >= 1450 && f < 1485) sq += (double)s[i] * s[i]; }
            if (f % 50 >= 35) assert(!s[0] && !s[319]);
        }
        double out = 10 * log10(sq / (35 * 320) / (32768.0 * 32768.0));
        assert(fabs(live_level_db(&lv) - 20 * log10(amp / 1.41421 / 32768)) < 0.5);
        assert(most < 0.35 * 32768 && fabs(out + 17.5) < 0.7);          /* a loud one comes down too (21 Dec, -16 dBFS) */
        assert(lv.rounded < lv.samples / 100);
        float g = lv.gain; live_level_begin(&lv, "marin"); assert(lv.gain == g && !lv.frames);
        live_level_begin(&lv, "gleam"); assert(lv.gain == 1);           /* another voice: not the last one's gain */
    }
    /* whose bubble: late words of yours stay with their question, later ones are a new turn */
    live_turns_t lt = {0};
    assert(live_turn(&lt, true, 0) == LIVE_TURN_MORE && live_turn(&lt, true, 50) == LIVE_TURN_MORE);
    assert(live_turn(&lt, false, 1000) == LIVE_TURN_MORE);
    assert(live_turn(&lt, true, 1500) == LIVE_TURN_MORE);
    assert(live_turn(&lt, false, 1600) == LIVE_TURN_MORE);
    assert(live_turn(&lt, true, 5000) == LIVE_TURN_NEW && live_turn(&lt, true, 5100) == LIVE_TURN_MORE);
    assert(live_turn(&lt, false, 6000) == LIVE_TURN_MORE && live_turn(&lt, true, 6900) == LIVE_TURN_NEW);
    // your words float up once you pause: once per message, soon-after words still belong to it, later ones are the next
    lt = (live_turns_t){0};
    assert(!live_pause(&lt, 5000));                                   // nobody has spoken
    live_turn(&lt, true, 1000); live_turn(&lt, true, 1500);
    assert(!live_pause(&lt, 1500 + LIVE_PAUSE_MS - 1) && live_pause(&lt, 1500 + LIVE_PAUSE_MS) && !live_pause(&lt, 9000));
    assert(live_turn(&lt, true, 1500 + LIVE_JOIN_MS) == LIVE_TURN_MORE && lt.sent && !live_pause(&lt, 9000));
    assert(live_turn(&lt, true, 9000) == LIVE_TURN_NEXT && !lt.sent && live_turn(&lt, true, 9100) == LIVE_TURN_MORE);
    assert(live_turn(&lt, false, 9200) == LIVE_TURN_MORE && !live_pause(&lt, 20000));   // Puffs answers: nothing of yours waits
    assert(live_turn(&lt, true, 9300) == LIVE_TURN_MORE);                               // a late word: still that question
    assert(live_turn(&lt, true, 20000) == LIVE_TURN_NEW && live_pause(&lt, 20000 + LIVE_PAUSE_MS));
    /* A measured pattern: Puffs began on a pause ("Oh", 1 word), your sentence went on; it began again (1 word),
       your last word came; then its reply. Your words in one row, its reply in one row; a real answer still ends it */
    lt = (live_turns_t){0};
    assert(live_turn(&lt, true, 0) == LIVE_TURN_MORE);
    assert(live_turn(&lt, false, 2600) == LIVE_TURN_MORE); live_turn_said(&lt, "Oh");
    assert(live_turn(&lt, true, 3900) == LIVE_TURN_MORE && live_turn(&lt, true, 4700) == LIVE_TURN_MORE);
    assert(live_turn(&lt, false, 5600) == LIVE_TURN_MORE); live_turn_said(&lt, " Pre"); live_turn_said(&lt, "tty");
    assert(lt.puffs_words == 1);                                      // a word in two pieces is one word
    assert(live_turn(&lt, true, 6500) == LIVE_TURN_MORE);
    assert(live_turn(&lt, false, 7100) == LIVE_TURN_MORE); live_turn_said(&lt, " quiet here too. I'm glad the rain has stopped.");
    assert(live_turn(&lt, true, 9000) == LIVE_TURN_NEW);              // after a real answer: your next turn
    lt = (live_turns_t){0};                                           // a one-word answer, then a new question later
    live_turn(&lt, true, 0); live_turn(&lt, false, 1000); live_turn_said(&lt, "Sure.");
    assert(live_turn(&lt, true, 1000 + LIVE_SHORT_MS) == LIVE_TURN_NEW);
    /* hanging up */
    assert(live_check(1000, 0, 0, false) == LIVE_GO);
    assert(live_check(LIVE_CONNECT_MS + 1, 0, LIVE_CONNECT_MS, false) == LIVE_NO_ANSWER);
    assert(live_check(60000, 0, 59000, true) == LIVE_GO);
    assert(live_check(60000, 0, 54000, true) == LIVE_NO_MAC);
    assert(live_check(LIVE_MOST_MS + 1, 0, LIVE_MOST_MS, true) == LIVE_TOO_LONG);
    /* sound: in order, silence when dry, never past the end, also as the counters wrap */
    live_ring_t q = { .buf = malloc(2 * 64), .cap = 64, .w = 0xFFFFFFF0u, .r = 0xFFFFFFF0u, .lead = 8 };
    int16_t v[100], o[16], next = 1, want = 1;
    for (int i = 0; i < 4; i++) v[i] = next++;
    assert(live_ring_put(&q, v, 4) == 4);
    live_ring_get(&q, o, 4); assert(o[0] == 0 && !q.playing);          /* waits for its lead */
    for (int k = 0; k < 1000; k++) {
        for (int i = 0; i < 8; i++) v[i] = next++;
        assert(live_ring_put(&q, v, 8) == 8);
        live_ring_get(&q, o, 8);
        for (int i = 0; i < 8; i++) { assert(o[i] == want); want++; }
        if (next > 30000) break;
    }
    live_ring_get(&q, o, 16); assert(o[3] == want + 3 && o[4] == 0 && o[15] == 0 && !q.playing);
    assert(live_ring_put(&q, v, 100) == 64); assert(q.lost == 36 && q.dry >= 1);
    {   /* the gaps: went on within 1.5 s; an answer's end isn't one; the worst first, with a drawing saved or not */
        static int16_t b[1024], o2[1600], sp[1600];
        live_ring_t g = { .buf = b, .cap = 1024, .lead = 160 };
        char line[200];
        assert(live_gaps_line(&g, line, sizeof line) == 0 && !line[0]);
        int quiet[] = { 3, 20, 200, 8, 40, 5, 60, 7 };           /* tenths of a second... of 160 samples (10 ms) each */
        for (int k = 0; k < 8; k++) {
            for (int j = 0; j < 100; j++) { assert(live_ring_put(&g, sp, 160) == 160); live_ring_get(&g, o2, 160); }
            for (int j = 0; j < quiet[k]; j++) { g.mark = k == 4 && j == 7; live_ring_get(&g, o2, 160); }
            g.mark = false;
        }
        assert(live_ring_put(&g, sp, 160) == 160); live_ring_get(&g, o2, 160);
        int n = live_gaps_line(&g, line, sizeof line);
        assert(n == 7);                                          /* 2 s isn't a gap */
        assert(strstr(line, " 600 ms, ") && strstr(line, " 400 ms saving a drawing, "));
        assert(strstr(line, " 600 ms") < strstr(line, " 400 ms") && strstr(line, " 200 ms") && strstr(line, " 80 ms") && !strstr(line, " 30 ms"));
        assert(!strncmp(line, "9.7 s 600 ms", 12));
    }
    /* words said while it connects: kept, sent at the normal pace, caught up in the pauses */
    enum { FR = 512 };
    static int16_t eb[LIVE_EARLY_CAP], fr[FR], got_[FR]; static int heard[400]; int nh = 0;
    live_early_t e = { .buf = eb, .cap = LIVE_EARLY_CAP };
    int tag = 0, up_at = 60, live_at = -1;
    for (int k = 0; k < 400; k++) {
        bool say = (k >= 5 && k < 40) || (k >= 70 && k < 90) || (k >= 200 && k < 220);   /* frames of speech */
        for (int i = 0; i < FR; i++) fr[i] = (i & 1 ? 1 : -1) * (say ? 1000 + tag : 4);
        if (say) tag++;
        size_t o_ = live_early(&e, fr, FR, k >= up_at, got_);
        assert(o_ <= FR); if (k < up_at) assert(o_ == 0);
        if (o_ == FR && abs(got_[0]) >= 1000) heard[nh++] = abs(got_[0]) - 1000;
        if (k >= up_at && !e.n && live_at < 0) live_at = k;
    }
    assert(nh == tag && tag == 75); for (int i = 0; i < nh; i++) assert(heard[i] == i);   /* every word once, in order */
    assert(e.lost == 0 && live_at > up_at && live_at < 200);
    live_early_t f2 = { .buf = eb, .cap = LIVE_EARLY_CAP };               /* talking on and on: never past the room */
    for (int i = 0; i < FR; i++) fr[i] = i & 1 ? 3000 : -3000;
    for (int k = 0; k < 400; k++) live_early(&f2, fr, FR, false, got_);
    assert(f2.n <= LIVE_EARLY_CAP && f2.lost > 0);
    uint32_t gone = f2.lost;
    for (int k = 0; k < 12 * 16000 / FR; k++) live_early(&f2, fr, FR, true, got_);
    assert(f2.n && f2.lost - gone <= FR);        /* 12 s without a pause: nothing more is lost */
    for (int k = 0; k < 20 * 16000 / FR; k++) live_early(&f2, fr, FR, true, got_);
    assert(f2.n == 0);                                                    /* and it never stays behind for good */
    live_early_t f3 = {0}; assert(live_early(&f3, fr, FR, false, got_) == 0 && live_early(&f3, fr, FR, true, got_) == FR);
    /* a press while Puffs speaks */
    live_hush_t h; live_hush_start(&h, 0);
    for (int ms = 0; ms < 4000; ms += 20) assert(live_hush_drop(&h, ms % 1000 < 400, ms));    /* pauses in the answer: still silent */
    assert(!live_hush_drop(&h, true, 4000 + LIVE_HUSH_MS) && !live_hush_drop(&h, true, 6000));  /* the next answer plays */
    live_hush_start(&h, 0); assert(live_hush_drop(&h, true, 100)); h.voice = LIVE_HUSH_VOICE;
    assert(live_hush_drop(&h, true, 200) && !live_hush_drop(&h, true, 500));                    /* you spoke: sooner */
    printf("ok");
    return 0;
}
'''


class LiveLogic(unittest.TestCase):
    def test_frames_hanging_up_and_sound(self):
        with tempfile.TemporaryDirectory() as d:
            c, exe = Path(d) / "t.c", Path(d) / "t"
            c.write_text(PROG)
            subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-I", str(M), str(c),
                            str(M / "live_logic.c"), "-o", str(exe)], check=True)
            self.assertEqual(subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout, "ok")

    def test_the_mics_stay_open_only_in_a_live_call(self):
        cap = A[A.index("static void capture_task(void *arg)"):]
        self.assertIn("|| MIC_ALWAYS || live_on();", cap)
        self.assertIn("bool over = live || (TALK_OVER_ON && s_spk_held && !s_spk_sample);", cap)
        self.assertIn("if (TALK_OVER_ON && !live && barge_ms >= BARGE_MS)", cap)
        self.assertIn("return atomic_load(&s_live);", A)
        self.assertEqual(A.count("atomic_store(&s_live, true)"), 1)

    def test_its_own_voice_never_goes_out_uncleaned(self):
        cap = A[A.index("static void capture_task(void *arg)"):]
        send = cap[cap.index("        if (live) {"):]
        self.assertLess(send.index("if (!s_aec) memset(mono, 0"), send.index("if (mic) mic(mono, FRAME_SAMPLES);"))
        self.assertLess(cap.index("aec_frame(mono);"), cap.index("if (mic) mic(mono, FRAME_SAMPLES);"))
        self.assertIn("aec_close();", cap[:cap.index("        if (live) {")])      # and its memory goes back after


if __name__ == "__main__":
    unittest.main()
