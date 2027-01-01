"""31 Dec: the "say that again?" lines and the hellos stay on Puffs' card. voice_clip.c and voices.c's own fetch over a folder
as the card; the Mac, the talk and the memory are stand-ins, the sound is made up."""
import pathlib, struct, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
V = (FW / "voices.c").read_text()
STUBS = {
    "chores.h": "#include <stdbool.h>\nbool chore_begin(void); void chore_end(void);",
    "talk.h": "#include <stdbool.h>\nbool talk_busy(void);", "live.h": "#include <stdbool.h>\nbool live_busy(void);",
    "esp_heap_caps.h": "#include <stdlib.h>\n#define MALLOC_CAP_SPIRAM 0\nextern int room;\n#define heap_caps_malloc(n, c) malloc(n)\n"
                       "#define heap_caps_calloc(a, n, c) calloc(a, n)\n#define heap_caps_free free\n#define heap_caps_get_free_size(c) ((size_t)room)",
    "esp_timer.h": "#include <stdint.h>\nint64_t esp_timer_get_time(void);", "freertos/FreeRTOS.h": "#define pdPASS 1", "freertos/task.h": "",
    "freertos/idf_additions.h": "#define vTaskDeleteWithCaps(x)\nint xTaskCreateWithCaps(void (*f)(void *), const char *, int, void *, int, void *, int);",
    "storage.h": '#include <stdbool.h>\n#include <stddef.h>\n#define STORAGE_ROOT "card"\nbool storage_ready(void);', "use_log.h": "void use_log(const char *f, ...);",
}
MAIN = r"""
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "voice_clip.h"
#include "esp_heap_caps.h"
int room = 4 << 20; static int talk, mac = 1, full = 12, asked, kept_back, cut, chores, pieces = -1, rnd; static long long T; static char voice[16] = "marin", askedfor[80];
bool chore_begin(void) { return !talk && !chores ? (chores = 1) : 0; } void chore_end(void) { chores = 0; }
bool talk_busy(void) { if (pieces >= 0 && !pieces--) talk = 1; return talk; } bool live_busy(void) { return talk; }
int64_t esp_timer_get_time(void) { return T += 2000000; } bool storage_ready(void) { return true; } void use_log(const char *f, ...) { (void)f; }
int xTaskCreateWithCaps(void (*f)(void *), const char *n, int s, void *a, int p, void *h, int c) { f(a); return 1; }
static const char *live_voice_id(void) { return voice; } static bool mac_online(void) { return mac; } static bool sync_away(void) { return false; }
static uint32_t esp_random(void) { return rnd++; }
static int again_from_mac(const char *v, const char *skip, bool text_only, char *w, int cap, int *num, int16_t **pcm, bool *whole)
{   // the Mac's own pick: the first not skipped, else any
    *pcm = NULL; *num = -1; w[0] = 0; *whole = false;
    asked++;
    snprintf(askedfor, sizeof(askedfor), "%s", skip);
    if (!mac || !full) return -1;
    if (kept_back) { strcpy(w, " "); return 0; }
    int no = 0, i = 0; char s[80]; strcpy(s, skip);
    for (char *t = strtok(s, ","); t; t = strtok(NULL, ",")) if (atoi(t) >= 0) no |= 1 << atoi(t);
    while (i < full && (no >> i & 1)) i++;
    *num = i < full ? i : 0;
    snprintf(w, cap, "%s words %d", v, *num);
    if (text_only) return 0;
    *pcm = malloc(20000 * 2);
    for (int k = 0; k < 20000; k++) (*pcm)[k] = (int16_t)(v[0] * 100 + *num);
    *whole = !cut;
    return 20000;
}
@FETCH@
int main(int c, char **a)
{
    int l0 = -1, l1 = -1;
    for (int i = 1; i < c; i++) {
        int v;
        if (sscanf(a[i], "talk=%d", &talk) == 1 || sscanf(a[i], "mac=%d", &mac) == 1 || sscanf(a[i], "full=%d", &full) == 1 || sscanf(a[i], "room=%d", &room) == 1 ||
            sscanf(a[i], "cut=%d", &cut) == 1 || sscanf(a[i], "back=%d", &kept_back) == 1 || sscanf(a[i], "pieces=%d", &pieces) == 1 || sscanf(a[i], "voice=%s", voice) == 1) continue;
        if (!strcmp(a[i], "tick")) { voice_clip_tick(); continue; }
        if (!strcmp(a[i], "hello")) {
            int16_t *p = NULL, some[2000]; char w[4]; memset(some, 7, sizeof(some));
            int n = voice_clip_load(voice, VC_HELLO, w, 4, &p);
            printf("hello %d %d\n", n, n && !memcmp(p, some, sizeof(some)));
            free(p);
            if (!n) voice_clip_keep(voice, VC_HELLO, "", some, 2000);
            continue;
        }
        bool text = !strcmp(a[i], "text"); char skip[24], w[160]; int num, was = asked; int16_t *p;
        snprintf(skip, sizeof(skip), "%d,%d", l0, l1);
        int n = voices_again_fetch(skip, text, w, sizeof(w), &num, &p);
        char want[40]; snprintf(want, sizeof(want), "%s words %d", voice, num);
        printf("%s n %d num %d %s %s %s\n", asked > was ? "mac" : "card", n, num, strcmp(w, want) ? "other-words" : "right-words",
               !p ? "silent" : p[0] == voice[0] * 100 + num && p[n - 1] == p[0] ? "right-sound" : "WRONG", num >= 0 && (num == l0 || num == l1) ? "again" : "new");
        if (num >= 0) { l1 = l0; l0 = num; }
        voices_again_done(p);
        free(p);
    }
}
"""


class VoiceClip(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        t = tempfile.TemporaryDirectory()
        cls.addClassCleanup(t.cleanup)
        d = pathlib.Path(t.name)
        for n, s in STUBS.items():
            (d / n).parent.mkdir(exist_ok=True)
            (d / n).write_text(s + "\n")
        i = V.index("static struct { char voice[16], words[VC_WORDS]")
        end = "void voices_again_done(const int16_t *pcm)\n{"
        fetch = V[i:V.index("\n}\n", V.index(end)) + 3]
        (d / "m.c").write_text(MAIN.replace("@FETCH@", fetch))
        for f in ("voice_clip.c", "voice_clip.h", "live_logic.h"):
            (d / f).write_text((FW / f).read_text())
        subprocess.run(["cc", "-w", "-g", "-fsanitize=address,undefined", "-I", str(d), "-o", str(d / "a"), str(d / "m.c"), str(d / "voice_clip.c")], check=True)
        cls.exe = str(d / "a")

    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.d = pathlib.Path(t.name)
        (self.d / "card" / "puffs").mkdir(parents=True)
        self.v = self.d / "card" / "puffs" / "voice"

    def go(self, *a):
        return subprocess.run([self.exe, *a], cwd=self.d, check=True, capture_output=True, text=True, timeout=30).stdout.splitlines()

    def files(self):
        return sorted(p.name for p in self.v.iterdir()) if self.v.exists() else []

    def test_kept_then_from_the_card_with_the_mac_off(self):
        self.assertEqual(self.go("line", "tick"), ["mac n 20000 num 0 right-words right-sound new"])
        self.assertEqual(self.files(), ["marin_0"])
        o = self.go("mac=0", "line", "text")
        self.assertEqual(o[0], "card n 20000 num 0 right-words right-sound new")
        self.assertEqual(o[1], "card n 0 num 0 right-words silent again")     # Silent: its words alone

    def test_the_mac_is_asked_only_for_what_is_missing_and_a_full_set_never(self):
        o = self.go(*["line", "tick"] * 12)
        self.assertEqual([x.split()[4] for x in o], [str(i) for i in range(12)])
        self.assertEqual(len(self.files()), 12)
        self.assertLess(sum(p.stat().st_size for p in self.v.iterdir()), 12 * 129 * 1024)
        o = self.go(*["line", "tick"] * 40)
        for x in o:
            self.assertRegex(x, r"^card n 20000 num \d+ right-words right-sound new$")   # never the last two
        self.assertGreater(len({x.split()[4] for x in o}), 5)
        self.assertEqual(len(self.files()), 12)

    def test_the_mac_has_no_more(self):
        o = self.go("full=3", *["line", "tick"] * 6)
        self.assertEqual([x.split()[0] for x in o], ["mac"] * 4 + ["card"] * 2)    # asked once more, then not this boot
        self.assertTrue(all(x.endswith("right-words right-sound new") for x in o), o)

    def test_another_voice(self):
        self.go("line", "tick")
        self.assertEqual(self.go("mac=0", "voice=gleam", "line"), ["mac n -1 num -1 other-words silent new"])   # none of its own: text, as before
        self.go("voice=gleam", "line", "tick")
        self.assertEqual(self.go("mac=0", "voice=gleam", "line"), ["card n 20000 num 0 right-words right-sound new"])
        self.assertEqual(self.files(), ["gleam_0", "marin_0"])

    def test_a_half_or_changed_file_is_skipped_and_removed_later(self):
        for spoil in (lambda b: b[:len(b) // 2], lambda b: b[:-9] + b"x" + b[-8:], lambda b: b[:20], lambda b: b""):
            for p in self.v.glob("*"):
                p.unlink()
            self.go("line", "tick", "line", "tick")
            (self.v / "other").write_bytes(b"not ours")
            (self.v / "marin_0").write_bytes(spoil((self.v / "marin_0").read_bytes()))
            self.assertEqual(self.go("mac=0", "talk=1", "line", "line", "line", "tick")[2].split()[4], "1")
            self.assertIn("marin_0", self.files())                              # nothing is removed in the talk
            self.go("mac=0", "talk=1", *["line"] * 4, "talk=0", "tick", "tick")
            self.assertEqual(self.files(), ["marin_1", "other"])

    def test_nothing_is_written_in_a_talk(self):
        self.go("talk=1", "tick", "line", "tick", "tick", "tick")
        self.assertEqual(self.files(), [])
        self.go("talk=1", "tick", "line", "tick", "talk=0", "tick")
        self.assertEqual(self.files(), ["marin_0"])
        self.go("line", "talk=1", "tick", "talk=0", "tick")                     # one from before a talk gives its memory to it
        self.assertEqual(self.files(), ["marin_0"])
        self.go("line", "pieces=2", "tick", "talk=0", "tick")                   # a talk begins mid-write: never half a clip
        self.assertEqual(self.files(), ["marin_0", "part"])
        self.go("line", "tick")
        self.assertEqual(self.files(), ["marin_0", "marin_1"])

    def test_not_kept(self):
        self.go("cut=1", "line", "tick")                                        # half of it came
        self.go("room=300000", "line", "tick")                                  # PSRAM is short
        self.assertEqual(self.go("back=1", "line", "tick"), ["mac n 0 num -1 other-words silent new"])   # held back: as before
        self.go("text", "tick")
        self.assertEqual(self.files(), [])

    def test_the_hello_is_kept_too_and_is_no_line(self):
        self.assertEqual(self.go("hello", "tick", "hello"), ["hello 0 0", "hello 2000 1"])
        self.assertEqual(self.go("mac=0", "line"), ["mac n -1 num -1 other-words silent new"])
        h = V[V.index("static void hello_task("):V.index("static int again_from_mac(")]
        self.assertLess(h.index("voice_clip_load(id, VC_HELLO"), h.index("client(path, HTTP_METHOD_POST"))
        self.assertLess(h.index("audio_speaker_sample(false);"), h.index("if (whole) voice_clip_keep(id, VC_HELLO"))

    def test_wired(self):
        c = (FW / "live_chat.c").read_text()
        t = c[c.index("static void again_task("):c.index("static bool again_start(")]
        self.assertLess(t.index("while (said && live_again_playing())"), t.index("voices_again_done(pcm);"))   # after it played
        self.assertLess(t.index("voices_again_done(pcm);"), t.index("heap_caps_free(pcm);"))
        self.assertIn("        voice_clip_tick();\n", (FW / "main.c").read_text())


if __name__ == "__main__":
    unittest.main()
