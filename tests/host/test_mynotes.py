"""Answers from the notes' copy on the card with the Mac off (29 Dec). Made-up notes only."""
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731

PROG = r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "live_tools_logic.h"
#include "mynotes_logic.h"
static bool has(const mn_terms_t *q, const char *w) { for (int i = 0; i < q->n; i++) if (!strcmp(q->t[i], w)) return true; return false; }
static mn_seen_t seen[MN_NOTES_MAX];
static char out[2600];
static int ask(const char *pack, size_t n, const char *query, size_t room) {   /* as mynotes.c does it */
    mn_terms_t q; mn_note_t o; size_t at = 0, k = 0; int have = 0, best[MN_BEST];
    mn_terms(&q, query);
    for (;;) { size_t from = at; if (!mn_next(pack, n, &at, &o)) break; mn_look(&q, &o, &seen[have]); seen[have++].at = from; }
    int f = mn_best(&q, seen, have, best);
    out[0] = 0;
    for (int i = 0; i < f; i++) { at = seen[best[i]].at; assert(mn_next(pack, n, &at, &o)); k = mn_snippet(&q, &o, out, k, room); assert(k == strlen(out) && k < room); }
    return f;
}
int main(int argc, char **argv) {
    static char pack[MN_PACK_MAX + 1];
    if (argc > 2) {                        /* a pack the Mac made, and a question */
        FILE *f = fopen(argv[1], "rb"); size_t n = fread(pack, 1, MN_PACK_MAX, f); fclose(f);
        int got = ask(pack, n, argv[2], sizeof(out)); printf("%d%s\n", got, out); return 0;
    }
    char name[MN_NAME + 1], file[40]; const char *N = "00112233445566778899aabb";
    assert(mn_file_name(file, sizeof(file), 7, N) && !strcmp(file, "07-00112233445566778899aabb") && mn_file_read(file, name) == 7 && !strcmp(name, N));
    assert(mn_file_read("state", name) == -1 && mn_file_read("new.part", name) == -1 && mn_file_read("40-00112233445566778899aabb", name) == -1);
    assert(!mn_file_name(file, sizeof(file), 32, N) && !mn_name_ok("../../x") && !mn_stamp_ok("off") && !mn_stamp_ok("") && mn_stamp_ok("0123456789ab"));
    uint8_t iv[12]; mn_iv(N, iv); assert(iv[0] == 0 && iv[1] == 0x11 && iv[11] == 0xbb);
    mn_terms_t q;
    mn_terms(&q, "What's on Sam\xE2\x80\x99s shopping list for May 12?"); assert(has(&q, "sam") && has(&q, "shopping") && has(&q, "list") && has(&q, "may") && has(&q, "12") && q.n == 5);
    mn_terms(&q, "what did I say in my notes"); assert(q.n == 0); mn_terms(&q, NULL); assert(q.n == 0);
    mn_terms(&q, "caf\xC3\xA9 caf\xC3\xA9"); assert(q.n == 1 && !strcmp(q.t[0], "caf\xC3\xA9"));
    mn_terms(&q, "one1 two2 three3 four4 five5 six6 seven7 eight8 nine9 ten10"); assert(q.n == MN_TERMS);
    mn_terms(&q, "aaaaaaaaaaaaaaaaaaaaaa\xC3\xA9\xC3\xA9\xC3\xA9"); assert(q.n == 1 && strlen(q.t[0]) == 22);
    assert(mn_wants("What's on my shopping list?") && mn_wants("read my notes about the garden"));
    assert(!mn_wants("add milk to my list") && !mn_wants("play the blacklist soundtrack") && !mn_wants("any email in my notes") && !mn_wants(NULL));
    /* the wording, before and after mail's own */
    char a[] = LT_NO_MAC_TEXT, b[] = LT_CARRY_HINT, c[] = "you can't reach their notes, lists, mail, calendar, contacts or", d[] = "so notes, lists and the cameras have to wait";
    char h[] = LT_HINT; mn_unsay(h); assert(!strncmp(h, "Reminders, mail, the calendar, contacts and", 43));
    mn_unsay(a); mn_unsay(b); mn_unsay(c); mn_unsay(d);
    assert(strstr(a, "so reminders, mail, the calendar and the cameras have") && strstr(b, "so reminders, mail, the calendar and the cameras have"));
    assert(!strcmp(c, "you can't reach their mail, calendar, contacts or") && !strcmp(d, "so the cameras have to wait"));
    char age[32];
    mn_age(age, 32, 0); assert(!strcmp(age, "unknown")); mn_age(age, 32, 600); assert(!strcmp(age, "under two hours"));
    mn_age(age, 32, 5 * 3600); assert(!strcmp(age, "about 5 hours")); mn_age(age, 32, 3 * 86400); assert(!strcmp(age, "about 3 days"));
    /* broken packs: skipped, never read past */
    size_t at = 0; mn_note_t o;
    assert(!mn_next("", 0, &at, &o)); at = 0; assert(!mn_next("\001", 1, &at, &o)); at = 0; assert(!mn_next("\00112\tno end", 10, &at, &o));
    const char *bad = "\001x\tq\nno\001" "5\tok.md\nyes\n"; at = 0; assert(mn_next(bad, strlen(bad), &at, &o) && o.text_n == 3 && !mn_next(bad, strlen(bad), &at, &o));
    /* rarer words win, then the newest; the newest with no words; never more than the best few */
    const char *p = "\001" "10\tNotes/A.md\nthe boat and the boat\n\001" "20\tNotes/B.md\nboat with a zebra\n\001" "30\tNotes/C.md\nboat\n\001" "40\tNotes/D.md\nnothing\n\001" "50\tNotes/E.md\nlast\n";
    assert(ask(p, strlen(p), "boat zebra", sizeof(out)) == 3 && strstr(out, "Notes/B") < strstr(out, "Notes/A"));
    assert(ask(p, strlen(p), "", sizeof(out)) == MN_BEST && !strncmp(out, " [Notes/E", 9)); assert(ask(p, strlen(p), "giraffe", sizeof(out)) == 0);
    /* a long note: the lines that match and their neighbours; whole letters at the end */
    int k = snprintf(pack, sizeof(pack), "\001" "10\tNotes/Long.md\n");
    for (int i = 0; i < 400; i++) k += snprintf(pack + k, sizeof(pack) - k, i == 200 ? "Plumber: 555-0100\n" : "caf\xC3\xA9 line %d\n", i);
    assert(ask(pack, k, "plumber", sizeof(out)) == 1 && strstr(out, "line 199 | Plumber: 555-0100 | caf") && strstr(out, "line 201") && !strstr(out, "line 202") && !strstr(out, "line 198"));
    for (size_t r = 1; r < 300; r++) { ask(pack, k, "line", r); size_t n = strlen(out); assert(!n || (unsigned char)out[n - 1] != 0xC3); }
    puts("ok");
    return 0;
}
'''


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.t = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.t.cleanup)
        d = pathlib.Path(cls.t.name)
        (d / "t.c").write_text(PROG)
        cls.exe = d / "t"
        subprocess.run(["cc", "-std=gnu11", "-g", "-fsanitize=address,undefined", "-Wall", "-Werror", f"-I{FW}", str(d / "t.c"),
                        str(FW / "mynotes_logic.c"), "-o", str(cls.exe), "-lm"], check=True)

    def test_rules(self):
        got = subprocess.run([str(self.exe)], capture_output=True, text=True)
        self.assertEqual(got.stdout.strip(), "ok", got.stderr[-2000:])

    def test_the_macs_packs_read_here(self):
        sys.path.insert(0, str(ROOT / "companion"))
        import puffs_mynotes as mn
        plain = mn._entry("Lists/Shopping.md", 1_800_000_000, "- [ ] oat milk\r\n- [ ] \x01marbles\n") + mn._entry("Notes/Trip.md", 1_800_000_000, "Ferry at nine")
        f = pathlib.Path(self.t.name) / "pack"
        f.write_bytes(plain)
        got = subprocess.run([str(self.exe), str(f), "shopping"], capture_output=True, text=True, check=True).stdout
        self.assertRegex(got, r"^1 \[Lists/Shopping, \w{3} 2027-01-1[45]\] - \[ \] oat milk \| - \[ \] marbles$")
        for here, there in (("MN_PACKS", mn.PACKS), ("MN_NOTES_MAX", mn.NOTES_MAX), ("MN_PACK_MAX", mn.PACK_MAX)):
            v = re.search(rf"#define {here}\s+(\([^)]*\)|\d+)", read("mynotes_logic.h")).group(1)
            self.assertEqual(eval(v), there)   # noqa: S307 (a number from our own header)
        self.assertIn(f'"{mn.KEY_FOR.decode()}"', read("mynotes.c"))


class Rules(unittest.TestCase):
    def setUp(self):
        self.c = read("mynotes.c")

    def test_present_and_hooked_in(self):
        self.assertIn('"mynotes.c" "mynotes_logic.c"', read("CMakeLists.txt"))
        m = read("main.c")
        self.assertLess(m.index("mynotes_init();"), m.index("mac_status_start();"))
        self.assertIn("mynotes_tick();", m)
        self.assertIn('mynotes_offer(cJSON_GetStringValue(cJSON_GetObjectItem(root, "mn")));', read("mac_status.c"))
        self.assertIn("cJSON_AddItemToArray(tools, cJSON_Parse(MN_TOOL_JSON))", read("live.c"))
        self.assertIn("mynotes_find(a.args, text, sizeof(text))", read("live_tools.c"))

    def test_a_pack_is_whole_or_not_there(self):
        f = body(self.c, "static bool fetch_pack(")
        self.assertLess(f.index("fopen(PART_PATH"), f.index("unlink(old)"))
        self.assertLess(f.index("unlink(old)"), f.index("rename(PART_PATH, to)"))
        s = body(self.c, "static void sync_mac(void)")
        self.assertLess(s.index("if (whole) {"), s.index("save_state();"))    # its stamp only once every pack is in
        self.assertIn("mbedtls_gcm_auth_decrypt", body(self.c, "static size_t open_pack("))

    def test_a_touch_a_call_or_a_clip_stops_the_copy(self):
        m = body(self.c, "static bool may_go(void)")
        for w in ("live_busy()", "talk_busy()", "camplay_busy()", "audio_note_active()", "app_idle_ms() >= IDLE_MS", "sync_away()"):
            self.assertIn(w, m)
        self.assertIn("if (!may_go()) { status = 0; s_stop = MN_IN_USE; }\n            else if (!take(ctx, piece, k)) { status = 0;", self.c)
        self.assertIn("p.percent < BATTERY_MIN", self.c)

    def test_erase_takes_the_stamp_first(self):
        e = body(self.c, "static void erase(void)")
        self.assertLess(e.index("unlink(STATE_PATH)"), e.index("pack_path("))

    def test_no_words_in_the_log(self):
        for line in re.findall(r"use_log\([^;]*;", self.c):
            self.assertNotRegex(line, r"\b(query|text|path|name|o\.|args)\b(?=\s*[,).])", line)
        self.assertNotIn("ESP_LOG", self.c)


if __name__ == "__main__":
    unittest.main()
