"""The camera notes on Puffs (owner, 22 Dec 8:54 AM): after a call, one small request picks out what was said about the
cameras; the lines are kept on the SD card, go into every call, and to the Mac for the clips. Made-up names only."""
import json
import pathlib
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731

PROG = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "house_notes_logic.h"
static house_t h, g;
static house_said_t s;
int main(int argc, char **argv) {
    if (argc > 1) { puts(HOUSE_SCHEMA); return 0; }
    char b[HOUSE_FILE_MAX], c[64];
    /* lines: tidy, no doubles, whole letters */
    assert(house_add(&h, "  Sam:  brings the\nmail  ") && !strcmp(h.t[0], "Sam: brings the mail"));
    assert(!house_add(&h, "sam: brings the mail") && !house_add(&h, " \n ") && !house_add(&h, NULL) && h.n == 1);
    char lng[400]; memset(lng, 'a', sizeof(lng)); lng[HOUSE_LINE_MAX - 1] = (char)0xC3; lng[HOUSE_LINE_MAX] = (char)0xA9; lng[399] = 0;
    assert(house_add(&h, lng) && strlen(h.t[1]) == HOUSE_LINE_MAX - 1);
    assert(house_clean(c, sizeof(c), "x") && !house_clean(c, 0, "x"));
    /* there and back */
    assert(house_write(&h, b, sizeof(b)) == strlen(b)); house_read(&g, b);
    assert(g.n == 2 && !strcmp(g.t[0], h.t[0]) && !strcmp(g.t[1], h.t[1]));
    house_read(&g, ""); assert(g.n == 0); house_read(&g, "\n\none\n\ntwo"); assert(g.n == 2 && !strcmp(g.t[1], "two"));
    /* full: the oldest goes */
    memset(&h, 0, sizeof(h));
    for (int i = 0; i < HOUSE_LASTING + 3; i++) { snprintf(c, sizeof(c), "line %d", i); assert(house_add(&h, c)); }
    assert(h.n == HOUSE_LASTING && !strcmp(h.t[0], "line 3"));
    /* one-offs: only ever in each other's place, the oldest first; kept as such in the file */
    for (int i = 0; i < 20; i++) { snprintf(c, sizeof(c), "once %d", i); assert(house_add_kind(&h, c, true)); }
    assert(h.n == HOUSE_LINES && !strcmp(h.t[0], "line 3") && !strcmp(h.t[HOUSE_LASTING - 1], "line 26"));
    assert(!strcmp(h.t[HOUSE_LASTING], "once 14") && !strcmp(h.t[HOUSE_LINES - 1], "once 19"));
    assert(house_write(&h, b, sizeof(b)) == strlen(b)); house_read(&g, b); assert(!memcmp(&g, &h, sizeof(h)));
    assert(house_add(&h, "Kim: new here") && h.n == HOUSE_LINES && !strcmp(h.t[0], "line 4") && !h.once[HOUSE_LINES - 1]);
    assert(!house_add(&h, "once 17")); int o = 0; for (int i = 0; i < h.n; i++) o += h.once[i];   /* told as a lasting one */
    assert(o == 5 && !strcmp(h.t[0], "line 5"));
    house_op_t p[] = { { 'c', 1, "line 5, and by the shed today", true } }; assert(house_apply(&h, p, 1) == 1 && !h.once[0]);
    while (h.n < HOUSE_LINES) { snprintf(c, sizeof(c), "more %d", h.n); assert(house_add_kind(&h, c, true)); }
    for (int i = 0; i < h.n; i++) { memset(h.t[i], 'x', HOUSE_LINE_MAX); h.t[i][0] = 'A' + i; h.t[i][HOUSE_LINE_MAX] = 0; }
    assert(house_write(&h, b, sizeof(b)) < HOUSE_FILE_MAX); house_read(&g, b); assert(g.n == HOUSE_LINES);
    /* a call's changes: numbers are the list's as it was sent */
    house_read(&h, "one\ntwo\nthree\nfour");
    house_op_t ops[] = { { 'r', 1, "" }, { 'c', 3, "three, put right" }, { 'a', 0, "five" }, { 'r', 1, "" }, { 'r', 9, "" }, { 'c', 0, "no" } };
    assert(house_apply(&h, ops, 6) == 3 && h.n == 4);
    assert(!strcmp(h.t[0], "two") && !strcmp(h.t[1], "three, put right") && !strcmp(h.t[2], "four") && !strcmp(h.t[3], "five"));
    house_op_t same[] = { { 'c', 1, "FOUR" }, { 'a', 0, "five" }, { 'x', 1, "?" }, { 'c', 2, " " } };
    assert(house_apply(&h, same, 4) == 1 && h.n == 3 && !strcmp(h.t[0], "three, put right"));   /* now the same as another */
    house_op_t many[HOUSE_OPS + 4]; char w[HOUSE_OPS + 4][8];
    for (int i = 0; i < HOUSE_OPS + 4; i++) { snprintf(w[i], sizeof w[i], "n%d", i); many[i] = (house_op_t){ 'a', 0, w[i] }; }
    memset(&h, 0, sizeof(h)); assert(house_apply(&h, many, HOUSE_OPS + 4) == HOUSE_OPS);
    /* the call's words; which calls are worth the request */
    house_said_start(&s); house_said_add(&s, true, "This is "); house_said_add(&s, true, "Sam."); house_said_add(&s, false, "Got it"); house_said_add(&s, true, "ok");
    assert(!strcmp(s.t, "Them: This is Sam.\nPuffs: Got it\nThem: ok"));
    assert(house_worth_asking(&s, true) && !house_worth_asking(&s, false));
    house_said_start(&s); assert(!house_worth_asking(&s, true));
    house_said_add(&s, false, "I can't see your camera"); assert(!house_worth_asking(&s, false) && !house_worth_asking(&s, true));
    house_said_add(&s, true, "what's nine times seven"); assert(!house_worth_asking(&s, false));
    house_said_add(&s, true, "? and in the Drive"); house_said_add(&s, true, "way that's Sam"); assert(house_worth_asking(&s, false));
    house_said_start(&s);
    for (int i = 0; i < 3000; i++) { house_said_add(&s, i % 40 < 20, "caf\xC3\xA9 "); assert(s.n == strlen(s.t) && s.n <= HOUSE_SAID_MAX); }
    assert(!strncmp(s.t, "Them: ", 6) || !strncmp(s.t, "Puffs: ", 7));
    /* into a call */
    memset(&h, 0, sizeof(h)); assert(!house_for_call(&h, b, sizeof(b)));
    house_read(&h, "one\ntwo"); assert(house_for_call(&h, b, sizeof(b)) && strstr(b, " one; two.")); assert(!house_for_call(&h, b, 40));
    puts("ok");
    return 0;
}
'''


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class Logic(unittest.TestCase):
    def test_rules(self):
        with tempfile.TemporaryDirectory() as d:
            src, exe = pathlib.Path(d) / "t.c", pathlib.Path(d) / "t"
            src.write_text(PROG)
            subprocess.run(["cc", "-std=gnu11", "-g", "-fsanitize=address,undefined", "-Wall", "-Werror", f"-I{FW}", str(src),
                            str(FW / "house_notes_logic.c"), "-o", str(exe)], check=True)
            self.assertEqual(subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.strip(), "ok")
            schema = json.loads(subprocess.run([str(exe), "schema"], capture_output=True, text=True, check=True).stdout)
        one = schema["properties"]["changes"]["items"]
        self.assertEqual(sorted(one["required"]), sorted(one["properties"]))   # strict: OpenAI wants every one


class Hooks(unittest.TestCase):
    def test_most_calls_ask_nothing(self):
        self.assertIn("house_worth_asking(w, s_about)", body(read("house_notes.c"), "static char *call_words(void)"))

    def test_nothing_said_is_kept_by_openai_or_logged(self):
        h = read("house_notes.c")
        self.assertIn('cJSON_AddBoolToObject(b, "store", false);', h)
        self.assertIn("if (secret) memset(secret, 0, KIT_KEY_MAX + 1);", h)
        for line in h.splitlines():
            if "use_log(" in line:
                self.assertNotRegex(line, r"\b(said|s_said|got|body|secret|line)\b(?!\")\s*[,)]", line)

    def test_hooked_in(self):
        lv = read("live.c")
        self.assertIn("house_notes_heard(you, t);", body(lv, "static void words(bool you, const char *t)"))   # both kinds of call
        self.assertIn("house_notes_call_begin(s_about);", lv)
        self.assertIn("house_notes_call_end(!mailcal_read_private());", body(lv, "static void live_task(void *arg)"))
        self.assertIn("house_notes_for_call()", body(lv, "static bool run_solo(const char *offer, int64_t began)"))
        m = read("main.c")
        self.assertIn("house_notes_init();", m)
        self.assertIn("house_notes_tick();", m)
        self.assertIn('"house_notes.c" "house_notes_logic.c"', read("CMakeLists.txt"))

    def test_saved_whole_or_not_at_all(self):
        s = body(read("house_notes.c"), "static void save(void)")
        self.assertLess(s.index('fopen(FILE_PATH ".part", "w")'), s.index("rename("))


if __name__ == "__main__":
    unittest.main()
