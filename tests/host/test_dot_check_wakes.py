"""The green dot's camera check wakes the screen for a fresh alert (owner, 21 Dec 12:21 PM: a driveway alert never showed).
The screen wakes only with the alert's picture, and Wi-Fi goes off as the check returns: so the check stays until the
picture is in. pending_ask itself is compiled and run here, with a pretend Mac."""
import pathlib, re, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
W = (FW / "watch.c").read_text()


def cut(start, end):
    i = W.index(start)
    return W[i:W.index(end, i)]


HEAD = r'''
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdarg.h>
#define pdMS_TO_TICKS(x) (x)
#define HTTP_METHOD_GET 0
static int waited, asks, jobs, fail_asks, picture_on, gone; static const char *waiting; static char said[300];
static char s_cam_last[24];
static void vTaskDelay(int ms) { waited += ms; }
static void use_log(const char *f, ...) { va_list a; va_start(a, f); vsnprintf(said, sizeof(said), f, a); va_end(a); }
static int request(const char *p, int m, const void *a, int al, const void *b, int bl, char *out, int cap, int t)
{ if (asks++ < fail_asks) return -1; snprintf(out, cap, "%s", waiting); return strlen(out); }
typedef struct { char *valuestring; } cJSON;
static cJSON one;
static cJSON *cJSON_Parse(const char *s) { one.valuestring = strdup(s); return &one; }
static cJSON *cJSON_GetObjectItem(cJSON *j, const char *k) { return j; }
static bool cJSON_IsString(const cJSON *j) { return j && *j->valuestring > 32; }
static void cJSON_Delete(cJSON *j) { }
static bool cam_alert_id_ok(const char *id) { return strlen(id) > 3; }
#define RTC_NOINIT_ATTR
'''
JOB = r'''
__attribute__((constructor)) static void power_on(void) { memset(s_cam_got, 0xA5, sizeof(s_cam_got)); s_cam_got_n = 0xA5A5A5A5; s_cam_got_set = 0xA5A5A5A5; }   // noise
static bool camera_job(const char *id, char *buf, int cap)
{
    bool again = !strcmp(s_cam_last, id);
    snprintf(s_cam_last, sizeof(s_cam_last), "%s", id);
    if (jobs++ == 0 && again) printf("NOT NEW ");       // its words must be offered afresh
    if (gone) return true;
    if (!picture_on || jobs < picture_on) return false;
    if (!cam_got(id)) snprintf(s_cam_got[s_cam_got_n++ % 8], sizeof(s_cam_got[0]), "%s", id);
    return true;
}
'''
MAIN = r'''
int main(int c, char **v)
{
    waiting = v[1]; fail_asks = atoi(v[2]); picture_on = atoi(v[3]); gone = atoi(v[4]);
    char buf[64];
    if (v[5][0]) snprintf(s_cam_last, sizeof(s_cam_last), "%s", v[5]);     // a poke had its words already
    for (int i = atoi(v[6]); i > 0; i--) { jobs = 0; pending_ask(buf, sizeof(buf)); }
    printf("%d jobs, %d ms, %s", jobs, waited, said);
}
'''


class DotCheck(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        seen = cut("#define CAM_GOT_SET", "static bool camera_job(")
        ask = cut("#define CAM_CHECK_TRIES", "// counted when a check is over")
        (d / "t.c").write_text(HEAD + seen + JOB + ask + MAIN)
        subprocess.run(["cc", "-w", "-o", str(d / "t"), str(d / "t.c")], check=True)
        cls.exe = str(d / "t")

    def go(self, waiting="cabc12", fails=0, picture=1, gone=0, last="", times=1):
        return subprocess.run([self.exe, waiting, str(fails), str(picture), str(gone), last, str(times)],
                              capture_output=True, text=True, check=True).stdout

    def test_what_was_shown_is_known_after_a_restart(self):   # 30 Dec: the last one played again after each install
        c = pathlib.Path(__file__).resolve().parents[2].joinpath("firmware/main/watch.c").read_text()
        for line in ("static RTC_NOINIT_ATTR char s_cam_got[8][24];", "static RTC_NOINIT_ATTR uint32_t s_cam_got_n, s_cam_got_set;"):
            self.assertIn(line, c)

    def test_a_fresh_alert_goes_to_the_screen(self):
        self.assertEqual(self.go(), "1 jobs, 0 ms, camera check: cabc12 waiting, picture in, to the screen after 1 tries")

    def test_it_stays_until_the_picture_is_there(self):          # 12:24 PM: 14 s after the alert
        out = self.go(picture=3)
        self.assertIn("picture in, to the screen after 3 tries", out)

    def test_a_poke_that_only_had_the_words_doesnt_count(self):
        out = self.go(last="cabc12")
        self.assertNotIn("NOT NEW", out)
        self.assertIn("to the screen", out)

    def test_shown_once(self):
        self.assertIn("0 jobs, 0 ms, camera check: cabc12 waiting, already shown", self.go(times=2))

    def test_no_picture_taken_back_and_no_answer(self):
        out = self.go(picture=0)
        self.assertIn("no picture after", out)
        window = int(re.search(r"#define CAM_WINDOW_MS (\d+)", (FW / "main.c").read_text())[1])
        self.assertLess(int(re.search(r"(\d+) ms", out)[1]), window - 8000)   # the time to join Wi-Fi too
        self.assertIn("1 jobs, 0 ms, camera check: cabc12 waiting, taken back", self.go(gone=1))
        self.assertIn("to the screen", self.go(fails=2))                      # the first tries failed
        self.assertIn("no answer from the Mac", self.go(fails=9))
        self.assertIn("nothing waiting", self.go(waiting=" "))

    def test_the_picture_wakes_it_by_day_only(self):
        c = (FW / "cam_alert.c").read_text()
        self.assertIn("bool quiet = !s_wait.force && cam_quiet_now();", c)
        self.assertIn("app_post(EV_CAMERA_WAKE, 0);\n            use_log(", c)
        m = (FW / "main.c").read_text()
        self.assertEqual(len(re.findall(r"#define CAM_CHECK_MS ", m)), 1)      # how often: one number


NEW_MAIN = r'''
int main(int c, char **v)
{
    waiting = ""; picture_on = atoi(v[1]); gone = atoi(v[2]);
    char buf[64];
    camnew_job("cabc12", buf, sizeof(buf));
    printf("%d jobs, %d ms, %s", jobs, waited, said);
}
'''


class CheckInAlert(unittest.TestCase):
    """26 Dec: an alert heard on the check-in (the Mac's poke: no route to the keychain) asked once, before the still
    was ready (~6 s after the words), and never again: 3 of 5 stayed the card, "no picture in 30 s"."""
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        seen = cut("#define CAM_GOT_SET", "static bool camera_job(")
        ask = cut("#define CAM_CHECK_TRIES", "// counted when a check is over")
        (d / "t.c").write_text(HEAD + seen + JOB + ask + NEW_MAIN)
        subprocess.run(["cc", "-w", "-o", str(d / "t"), str(d / "t.c")], check=True)
        cls.exe = str(d / "t")

    def go(self, picture=1, gone=0):
        return subprocess.run([self.exe, str(picture), str(gone)], capture_output=True, text=True, check=True).stdout

    def test_asks_again_until_the_still_is_in(self):
        out = self.go(picture=4)                       # the still on the Mac by the 4th ask
        self.assertIn("4 jobs, 6000 ms, camera new cabc12: picture in after 4 tries", out)

    def test_first_try_in_is_quiet_and_gives_up_inside_the_wait(self):
        self.assertEqual(self.go(picture=1), "1 jobs, 0 ms, ")
        out = self.go(picture=0)
        self.assertIn("no picture after", out)
        wait = int(re.search(r"#define CAM_STILL_WAIT_MS (\d+)", (FW / "cam_alert_logic.h").read_text())[1])
        self.assertLess(int(re.search(r"(\d+) ms", out)[1]), wait - 10000)   # each ask takes time too
        self.assertIn("1 jobs, 0 ms, ", self.go(gone=1))                        # taken back: once
        self.assertIn("case J_CAMNEW:", W)
        self.assertIn("camnew_job(j.id, buf, WBUF);", W[W.index("case J_CAMNEW:"):][:220])


if __name__ == "__main__":
    unittest.main()
