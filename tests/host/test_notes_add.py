"""Adding to a list or a note with the Mac off (31 Dec): kept in the queue of what to remember, on the card before "added", shown at
once, given to the Mac once. mynotes.c itself runs here, with the Mac's own puffs_mynotes at the other end. Made-up notes only."""
import ctypes as C
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "companion"))
sys.path.insert(0, str(pathlib.Path(__file__).parent))
import puffs_mynotes as mn  # noqa: E402
import puffs_tools  # noqa: E402
import test_nest  # noqa: E402  (where cJSON is)

MADE_UP = "a-made-up-word-for-tests"
read = lambda n: (FW / n).read_text()  # noqa: E731

SHIM = r'''
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <dirent.h>
#include <time.h>
#include <unistd.h>
#include "cJSON.h"
#include "live_tools_logic.h"
#include "mailcal_logic.h"
#include "mynotes_logic.h"
#include "notes_add_logic.h"
#include "notes_edit_logic.h"
#include "remember_logic.h"
#define EXT_RAM_BSS_ATTR
#define MALLOC_CAP_SPIRAM 0
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_free free
#define pdMS_TO_TICKS(x) (x)
#define portMAX_DELAY -1
#define pdPASS 1
typedef int *SemaphoreHandle_t;
static int lk[6], lkn; static SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &lk[lkn++ % 6]; }
static void xSemaphoreTake(int *l, int w) { (void)w; if (*l) abort(); *l = 1; }
static void xSemaphoreGive(int *l) { if (!*l) abort(); *l = 0; }
int64_t UP; char out_log[1 << 16], shown[1000]; int offline = 1, calls, badcard, mail, strangers, rnd = 1;
static int64_t esp_timer_get_time(void) { return UP; }
static void vTaskDelay(int t) { UP += t * 1000; }
static void vTaskDeleteWithCaps(void *t) { (void)t; }
static int xTaskCreateWithCaps(void (*f)(void *), const char *n, int s, void *a, int p, void *h, int c) { (void)n; (void)s; (void)p; (void)h; (void)c; f(a); return 1; }
static void use_log(const char *f, ...) { size_t k = strlen(out_log); va_list a; va_start(a, f); vsnprintf(out_log + k, sizeof(out_log) - k, f, a); va_end(a); strcat(out_log, "\n"); }
static bool fail_due(int64_t *a, int64_t b) { (void)a; (void)b; return true; }
static const char *sync_home_key(void) { return "made-up"; } static const char *sync_bridge_url(void) { return ""; }
static bool sync_connected(void) { return !offline; } static bool sync_away(void) { return false; } static bool mac_online(void) { return !offline; }
static bool live_busy(void) { return calls; } static bool talk_busy(void) { return false; } static bool camplay_busy(void) { return false; }
static bool audio_note_active(void) { return false; } static bool ota_pulling(void) { return false; } static int64_t app_idle_ms(void) { return 0; }
static bool storage_ready(void) { return true; } static bool wallclock_valid(void) { return true; }
static bool mailcal_read_private(void) { return mail; } static bool mailcal_had_strangers(void) { return strangers; }
static void sp_device_text(char *s) { (void)s; } static void live_show_line(const char *s) { snprintf(shown, sizeof(shown), "%s", s); }
static uint32_t esp_random(void) { return (uint32_t)(rnd++ * 2654435761u); } static void esp_fill_random(void *b, size_t n) { memset(b, 7, n); }
typedef struct { bool ok, usb; int percent; } power_status_t; static power_status_t power_read(void) { return (power_status_t){ 0 }; }
char their[512]; unsigned turn; int64_t turn_at;   // what they said last, which turn of theirs, when it began (ms)
static unsigned live_your_turn(char *o, size_t n, int64_t *at) { snprintf(o, n, "%s", their); *at = turn_at; return turn; }
int chat_open; char bubble[1000]; static bool nav_chat_settled(void) { return chat_open; }
static bool nav_chat_alert(const char *id, const char *t, const char *a, const char *b) { (void)id; (void)a; (void)b; snprintf(bubble, sizeof(bubble), "%s", t); return true; }
int (*POST)(const char *body, char *out, int cap);
static int watch_post(const char *p, const char *b, char *out, int cap, int ms) { (void)ms; if (strcmp(p, "/mynotes/asks")) abort(); return POST(b, out, cap); }
// the cipher: not one, only whole or not
typedef int mbedtls_gcm_context; enum { MBEDTLS_MD_SHA256, MBEDTLS_CIPHER_ID_AES, MBEDTLS_GCM_ENCRYPT };
static void mbedtls_gcm_init(int *g) { *g = 0; } static void mbedtls_gcm_free(int *g) { (void)g; }
static int mbedtls_gcm_setkey(int *g, int a, const uint8_t *k, int b) { (void)g; (void)a; (void)k; (void)b; return 0; }
static int mbedtls_md_info_from_type(int t) { return t; }
static int mbedtls_md_hmac(int i, const uint8_t *k, size_t kn, const uint8_t *m, size_t n, uint8_t *o) { (void)i; (void)k; (void)kn; (void)m; (void)n; memset(o, 1, 32); return 0; }
static uint8_t sum(const uint8_t *b, size_t n) { uint8_t s = 1; while (n--) s = (uint8_t)(s * 31 + *b++); return s; }
static int mbedtls_gcm_crypt_and_tag(int *g, int m, size_t n, const uint8_t *iv, size_t in, const uint8_t *a, size_t an, const uint8_t *i, uint8_t *o, size_t tn, uint8_t *t)
{ (void)g; (void)m; (void)iv; (void)in; (void)a; (void)an; for (size_t k = 0; k < n; k++) o[k] = i[k] ^ 0x5A; memset(t, sum(o, n), tn); return 0; }
static int mbedtls_gcm_auth_decrypt(int *g, size_t n, const uint8_t *iv, size_t in, const uint8_t *a, size_t an, const uint8_t *t, size_t tn, const uint8_t *i, uint8_t *o)
{ (void)g; (void)iv; (void)in; (void)a; (void)an; (void)tn; if (*t != sum(i, n)) return -1; for (size_t k = 0; k < n; k++) o[k] = i[k] ^ 0x5A; return 0; }
// the copy's way here isn't what is tested
typedef struct { const char *url; int timeout_ms, buffer_size; } esp_http_client_config_t; typedef void *esp_http_client_handle_t; typedef int sync_seal_t;
enum { HTTP_METHOD_GET, ESP_OK };
static void sync_http_tls(void *c) { (void)c; } static void *esp_http_client_init(void *c) { (void)c; return NULL; }
static void sync_http_auth(void *c, int m, const char *u, bool b, sync_seal_t **s) { (void)c; (void)m; (void)u; (void)b; (void)s; }
static int esp_http_client_open(void *c, int n) { (void)c; (void)n; return 1; } static int esp_http_client_fetch_headers(void *c) { (void)c; return -1; }
static int esp_http_client_get_status_code(void *c) { (void)c; return 0; } static int sync_http_read(void *c, void *s, char *b, int n) { (void)c; (void)s; (void)b; (void)n; return 0; }
static bool sync_http_complete(void *s) { (void)s; return false; } static void esp_http_client_cleanup(void *c) { (void)c; } static void sync_http_done(sync_seal_t **s) { (void)s; }
static FILE *fopen_(const char *p, const char *m) { return badcard && *m == 'w' ? NULL : fopen(p, m); }
#define fopen fopen_
#define STORAGE_ROOT "@CARD@"
'''
TAIL = r'''
#undef fopen
void boot(void) {                            // as after a restart: only the card is left
    memset(s_name, 0, sizeof(s_name)); memset(&s_asks, 0, sizeof(s_asks)); memset(&s_heard, 0, sizeof(s_heard)); memset(&s_put, 0, sizeof(s_put));
    s_have[0] = s_want[0] = 0; s_ready = s_off = s_asks_in = s_save = s_loaded = false; s_ask_at = 0; s_try_at = 0; memset(s_give_at, 0, sizeof(s_give_at)); memset(s_gave_no, 0, sizeof(s_gave_no));
    s_tell_look = true; s_tell_up = s_told = false; memset(s_ask_off, 0, sizeof(s_ask_off)); s_did = 0;
    UP += 10000000; calls = 0; mynotes_init(); mynotes_tick();
}
void tick(int s) { UP += s * 1000000LL; s_try_at = INT64_MAX; mynotes_tick(); }   // (the copy is brought by the test)
void begin(void) { calls = 1; mynotes_call_begin(); mail = strangers = 0; shown[0] = 0; }
int waiting(bool sent) { return asks_count(sent); }
int stored(void) { rm_asks_t was = s_asks; s_asks_in = false; asks_load(); int n = s_asks.n; s_asks = was; return n; }
char route(const char *w, char *to, char *text) { static na_ask_t a; char c = na_route(w, &a); strcpy(to, a.to); strcpy(text, a.text); return c; }
const char *tool_json(void) { return MN_TOOL_JSON; } const char *hints(void) { return MN_HINT MN_STYLE; }
int ask_bytes(void) { return sizeof(rm_ask_t); } int file_max(void) { return ASKS_FILE; }
int queue_fits(void) {                       // all 24 at their longest: the file holds them, and they come back
    static rm_asks_t q, r; static char f[RM_FILE_MAX], t[RM_ADD_MAX + 1], to[RM_TO_MAX + 1], id[RM_ID + 1]; memset(&q, 0, sizeof(q));
    memset(t, 'x', RM_ADD_MAX); memset(to, 'y', RM_TO_MAX);
    for (int i = 0; i < RM_ASKS; i++) { snprintf(id, sizeof(id), "%016x", i); if (rm_add(&q, i & 1 ? 'L' : 'N', to, t, id) != RM_OK) return -1; }
    if (rm_add(&q, 'L', to, t, id) != RM_FULL) return -2;
    rm_write(&q, f, sizeof(f)); rm_read(&r, f);
    return r.n == RM_ASKS && !memcmp(&q, &r, sizeof(q));
}
'''


def seal(key, i, plain):                       # as the shim opens it
    import hashlib
    b, s = bytes(x ^ 0x5A for x in plain), 1
    for x in b:
        s = (s * 31 + x) & 255
    return hashlib.sha256(bytes([i]) + plain).hexdigest()[:24], b + bytes([s]) * 16


class Base(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        t = tempfile.TemporaryDirectory()
        cls.addClassCleanup(t.cleanup)
        d = pathlib.Path(t.name)
        cls.card = d / "card"                  # from here: a path as long as a test's own doesn't fit mynotes.c's
        cls.addClassCleanup(os.chdir, os.getcwd())
        os.chdir(d)
        src = re.sub(r'(?m)^#include .*\n', "", read("mynotes.c")).replace("#if CONFIG_PUFFS_LIVE_VOICE\n", "", 1).replace("#endif\n", "", 1)
        decl = "#define CONFIG_PUFFS_LIVE_VOICE 1\n" + re.sub(r'(?m)^#(include|pragma) .*\n', "", read("mynotes.h"))
        (d / "m.c").write_text(SHIM.replace("@CARD@", "card") + decl + src + TAIL)
        cj = test_nest.cjson()
        if not cj:
            raise unittest.SkipTest("no cJSON here")
        subprocess.run(["cc", "-shared", "-fPIC", "-std=gnu11", "-g", "-fsanitize=undefined", "-fno-sanitize-recover=undefined", "-Wall", "-Werror", "-Wno-unused-function",
                        "-Wno-deprecated-declarations", f"-I{FW}", f"-I{cj}", "-o", str(d / "m.so"), str(d / "m.c"), str(FW / "mynotes_logic.c"), str(FW / "remember_logic.c"),
                        str(FW / "notes_add_logic.c"), str(FW / "notes_edit_logic.c"), *(str(FW / f) for f in ("mailcal_logic.c", "notice_logic.c", "mycal_logic.c")), str(FW / "live_tools_logic.c"), str(FW / "vnotes_logic.c"), str(cj / "cJSON.c"), "-lm"], check=True)
        cls.c = C.CDLL(str(d / "m.so"))
        cls.c.route.restype = C.c_char
        cls.c.tool_json.restype = cls.c.hints.restype = C.c_char_p
        cls.c.mynotes_add.argtypes = [C.c_char_p] * 4 + [C.c_size_t]
        cls.c.mynotes_find.argtypes = [C.c_char_p, C.c_char_p, C.c_size_t]
        cls.c.mynotes_memory.argtypes = [C.c_char_p] * 3 + [C.c_size_t]
        cls.c.mynotes_add_answers.restype = C.c_bool
        cls.c.mynotes_add_answers.argtypes = [C.c_char_p]
        cls.c.mynotes_heard.argtypes = [C.c_bool, C.c_char_p]

    def setUp(self):
        shutil.rmtree(self.card, ignore_errors=True)
        self.dir = self.card / "puffs" / "mynotes"
        self.dir.mkdir(parents=True)
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.vault = pathlib.Path(t.name)
        self.put("Lists/Shopping.md", "# Shopping\n\n- [ ] oat milk\n")
        self.put("Lists/Camp food.md", "- [ ] beans\n")
        self.put("Notes/Garden plan.md", "Kim wants tulips by the gate.")
        self.put("Notes/Trip to the lake.md", "Ferry at nine")
        self.put("Notes/Trip to the hills.md", "Bus at ten")
        self.put("Memory.md", "# Memory\n\n- Dog is named Biscuit (2026-12-01)\n")
        self.said = []
        was, mn.seal = mn.seal, seal
        self.addCleanup(setattr, mn, "seal", was)
        tools = puffs_tools.Tools.__new__(puffs_tools.Tools)
        tools.files = tools.vault = puffs_tools.FileVault(self.vault)
        tools.actions, tools.log_activity = None, lambda *a, **k: self.said.append(str(a))
        self.mac = mn.Copy({"vault": str(self.vault), "folder": "", "token": MADE_UP, "voice_personal": True}, self.said.append, tools=tools)
        self.bodies, self.lost, self.old = [], False, False
        self.cb = C.CFUNCTYPE(C.c_int, C.c_char_p, C.c_void_p, C.c_int)(self.post)
        C.c_void_p.in_dll(self.c, "POST").value = C.cast(self.cb, C.c_void_p).value
        C.memset(C.addressof((C.c_char * 65536).in_dll(self.c, "out_log")), 0, 65536)
        for v in ("badcard", "mail", "strangers"):
            self.flag(v, 0)
        self.flag("offline", 1)
        self.copied()
        self.c.boot()

    def flag(self, n, v):
        C.c_int.in_dll(self.c, n).value = v

    def put(self, rel, text):
        p = self.vault / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text)

    def text(self, rel):
        return (self.vault / rel).read_text()

    def copied(self):                          # the Mac's copy onto the card, sealed as the shim opens it
        self.mac.look()
        for f in self.dir.glob("[0-9]*"):
            f.unlink()
        for i, (name, data) in self.mac.packs.items():
            (self.dir / f"{i:02d}-{name}").write_bytes(data)
        (self.dir / "state").write_text(f"{self.mac.stamp} 1800000000\n")

    def post(self, body, out, cap):
        asks = json.loads(body)["asks"]
        self.bodies.append(asks)
        if self.old and any(a["do"] not in ("remember", "forget") for a in asks):
            return 0                           # 400, as the bridge from before says
        code, r = self.mac.asks(body)
        if code != 200 or self.lost:
            return 0
        self.assertLess(len(r), cap)
        C.memmove(out, r + b"\0", len(r) + 1)
        return len(r)

    def log(self):
        return (C.c_char * 65536).in_dll(self.c, "out_log").value.decode()

    def shown(self):
        return (C.c_char * 1000).in_dll(self.c, "shown").value.decode()

    def add(self, to, *things, heard="Please add that", new=True):
        if new:
            self.c.begin()
        if heard:
            self.c.mynotes_heard(True, heard.encode())
        b = C.create_string_buffer(2600)
        self.c.mynotes_add(b"", to.encode(), "".join(x + "\n" for x in things).encode(), b, 2600)
        return b.value.decode()

    def say(self, words, act=b"words", new=True):
        if new:
            self.c.begin()
        self.c.mynotes_heard(False, b"ok")
        self.c.mynotes_heard(True, words.encode())
        b = C.create_string_buffer(2600)
        self.c.mynotes_add(act, b"", words.encode(), b, 2600)
        return b.value.decode()

    def find(self, q):
        b = C.create_string_buffer(2600)
        self.c.mynotes_find(q.encode(), b, 2600)
        return b.value.decode()

    def home(self, s=70):                      # the talk is over, the Mac is back
        self.flag("calls", 0)
        self.flag("offline", 0)
        self.c.tick(s)


class Route(Base):
    def test_their_words(self):
        to, text = C.create_string_buffer(200), C.create_string_buffer(1000)
        for said, want in {
            "Add milk to the shopping list": ("shopping list", "milk"),
            "Hey Puffs, can you please add milk, eggs, and oat bread to my shopping list please?": ("shopping list", "milk\neggs\noat bread"),
            "Put salt and pepper on our camp food list, thanks.": ("camp food list", "salt and pepper"),
            "We\u2019re out of milk. Add that to my shopping list": ("shopping list", ""),
            "I'd like to add a call to the bank to my to do list": ("to do list", "a call to the bank"),
            "Add to my shopping list milk, eggs and ham": ("shopping list", "milk\neggs\nham"),
            "Add to my note about the garden: water it on Mondays, early": ("note about the garden", "water it on Mondays, early"),
            "Add to my note about the garden that Kim likes roses": ("note about the garden", "Kim likes roses"),
            "add water it on Mondays to my garden note": ("garden note", "water it on Mondays"),
            "Write down bring a rope on my list for camp": ("list about camp", "bring a rope"),
            "add tent pegs to a new camp list": ("a new camp list", "tent pegs"),
            "Add milk to my list": ("list", "milk"),
            "Add milk and eggs": ("", "milk and eggs"),
            "add something to my shopping list": ("shopping list", ""),
        }.items():
            got = self.c.route(said.encode(), to, text)
            self.assertEqual((got, to.value.decode().strip(), re.sub(r"\n +", "\n", text.value.decode().strip())), (b"a", *want), said)
        for said in ("Take milk off my shopping list", "Please delete my note about the garden", "cross off eggs on the list", "Change my garden note", "clear the shopping list"):
            self.assertEqual(self.c.route(said.encode(), to, text), b"x", said)
        for said in ("What's on my shopping list?", "Did you add milk to my list?", "Check my shopping list", "put on some quiet music", "Put my shopping list on the screen",
                     "play my party playlist", "take a voice note", "delete the email about the guest list", "", "what did I add to the list", "Don't add milk to my list"):
            self.assertEqual(self.c.route(said.encode(), to, text), b"\0", said)
        self.c.route(b"add " + b"x, " * 2000, to, C.create_string_buffer(2000))   # never past its room

    def test_a_reminder_stays_one(self):
        for s in (b"remind me to add milk to the shopping list", b"remind me at 5 to put eggs on my list"):
            self.assertTrue(self.c.lt_reminder(s) & 1, s)
        lt = read("live_tools.c")
        d = lt[lt.index("bool live_tools_delegate("):]
        at = [d.index(x) for x in ("if (!draw && remind_asks(words))", "} else if (first) {", "} else if (op) {", "else if (adds ||", "house_told(words))")]
        self.assertEqual(at, sorted(at))
        self.assertIn('mynotes_add(a.a, a.b, a.args ? a.args : "", text, sizeof(text))', lt)
        self.assertEqual(read("CMakeLists.txt").count('"notes_add_logic.c"'), 2)


class Adds(Base):
    def test_added_shown_and_given_once(self):
        r = self.add("shopping list", "milk", " - eggs. ")
        self.assertRegex(r, r"^Done\. Added to Shopping: milk, eggs\.")
        self.assertEqual(self.shown(), "Added to Shopping: milk, eggs")
        self.assertEqual(self.c.stored(), 1)
        got = self.find("shopping list")
        self.assertRegex(got, r"\[Lists/Shopping, [^]]*\] .*oat milk \| added since on Puffs: - \[ \] milk \| - \[ \] eggs")
        self.assertIn("eggs", self.find("eggs"))
        self.c.boot()                          # a restart before the Mac is back
        self.assertEqual(self.c.waiting(False), 1)
        self.assertIn("eggs", self.find("shopping list"))
        self.lost = True                       # taken, its answer lost
        self.home()
        self.assertEqual(self.c.waiting(False), 1)
        self.lost = False
        self.home()
        self.assertEqual((self.c.waiting(False), self.c.waiting(True)), (0, 1))
        self.assertEqual(self.bodies[0], self.bodies[1])
        self.assertEqual(self.text("Lists/Shopping.md"), "# Shopping\n\n- [ ] oat milk\n- [ ] milk\n- [ ] eggs\n")
        self.assertIn("eggs", self.find("shopping list"))   # still from here, till the copy has it
        self.copied()
        self.c.boot()
        self.c.mynotes_offer(self.mac.stamp.encode())
        self.assertEqual(self.find("shopping list").count("eggs"), 1)
        self.home()
        self.assertEqual((self.c.waiting(True), self.c.stored()), (0, 0))

    def test_a_note_and_a_new_list(self):
        self.assertIn("Added to Garden plan: Water on Mondays, early", self.add("note about the garden", "Water on Mondays, early"))
        r = self.say("Add tent pegs, rope to my kids' party list")
        self.assertIn("Added to Kids Party: tent pegs, rope", r)   # as _list_path names it
        self.assertIn("That list is new", r)
        self.assertRegex(self.find("party list"), r"\[Lists/Kids Party, [^]]*\] - \[ \] tent pegs \| - \[ \] rope")
        self.assertIn("Added to Kids Party: cake", self.add("kids party list", "cake"))   # one made here is known here
        self.assertIn("Added to Shopping: jam", self.add("Lists/Shopping", "jam"))
        self.home()
        self.assertEqual(self.text("Notes/Garden plan.md"), "Kim wants tulips by the gate.\nWater on Mondays, early\n")
        self.assertEqual(self.text("Lists/Kids Party.md"), "# Kids Party\n\n- [ ] tent pegs\n- [ ] rope\n- [ ] cake\n")
        self.assertTrue(self.text("Lists/Shopping.md").endswith("- [ ] jam\n"))

    def test_a_list_named_by_hand_gets_it_too(self):
        self.put("Lists/Kim's wishes.md", "- [ ] kite\n")   # list_add would look for "Kims Wishes"
        self.copied()
        self.c.boot()
        self.assertIn("Added to Kim's wishes: socks", self.add("Kim's wishes list", "socks"))
        self.home()
        self.assertEqual(self.text("Lists/Kim's wishes.md"), "- [ ] kite\n- [ ] socks\n")

    def test_asked_about_never_guessed(self):
        r = self.add("note about the trip", "Bring a hat")
        self.assertRegex(r, r"^Nothing was added yet\. It could be: Notes/Trip to the \w+; Notes/Trip to the \w+\.")
        self.assertIn("Added to Trip to the lake: Bring a hat", self.add("Notes/Trip to the lake", "Bring a hat", new=False))
        self.assertIn("It could be: Camp food.", self.add("camp list", "pan"))
        self.assertIn("no note with that name", self.add("note about the boat", "x"))
        self.assertIn("no list or note with that name", self.add("boat", "x"))
        self.assertIn("ask them which list or note", self.add("list", "x"))
        self.assertIn("ask them what to add", self.add("shopping list"))
        self.assertIn("no note", self.add("note about Memory", "x"))   # what is remembered has its own way
        self.assertEqual(self.c.waiting(False), 1)

    def test_their_answer_without_a_tool(self):
        self.say("Add bring a hat to my note about the trip")
        self.assertTrue(self.c.mynotes_add_answers(b"The lake one"))
        self.assertFalse(self.c.mynotes_add_answers(b"What's on my shopping list?"))
        self.assertIn("Added to Trip to the lake: bring a hat", self.say("The lake one.", b"more", new=False))
        self.assertFalse(self.c.mynotes_add_answers(b"The lake one"))
        self.say("Add pan to my camp list")
        self.assertIn("Nothing was added", self.say("the second one", b"more", new=False))
        self.assertIn("Added to Camp: pan", self.say("A new one", b"more", new=False))
        self.assertIn("Added to Camp: lid", self.say("Add lid to my camp list"))
        self.assertIn("It could be", self.say("Add lid to my trip note"))
        self.assertIn("Nothing was added", self.say("Never mind", b"more", new=False))
        self.assertFalse(self.c.mynotes_add_answers(b"camp food"))
        self.assertIn("ask them what to add", self.say("Add something to my shopping list"))
        self.assertIn("Added to Shopping: Milk, eggs, ham", self.say("Milk, eggs and ham", b"more", new=False))
        self.say("Add pegs")
        self.assertIn("Added to Shopping: pegs", self.say("The shopping list", b"more", new=False))

    def test_only_adding(self):
        self.assertRegex(self.say("Take milk off my shopping list"), r"^Nothing was changed: .* only add")
        self.assertEqual(self.c.waiting(False), 0)

    def test_nothing_claimed_when_it_isnt_kept(self):
        self.flag("badcard", 1)
        self.assertRegex(self.add("shopping list", "milk"), r"^Not added: the memory card")
        self.assertEqual((self.c.waiting(False), self.shown()), (0, ""))
        self.flag("badcard", 0)
        self.assertNotIn("added since", self.find("shopping list"))
        for i in range(24):
            self.assertIn("Done", self.add("shopping list", f"thing {i}"))
        self.assertRegex(self.add("shopping list", "milk"), r"^Not added: as much as")
        self.assertEqual(self.c.stored(), 24)
        self.assertRegex(self.add("shopping list", "x" * 401), r"^Not added: that is too long")
        self.c.mynotes_offer(b"off")
        self.assertRegex(self.add("shopping list", "milk"), r"^Not added: their notes and lists aren't open")
        self.assertEqual(self.c.queue_fits(), 1)

    def test_a_pack_that_doesnt_open_is_no_missing_list(self):
        p = next(self.dir.glob(f"{mn.number('Lists/Shopping.md'):02d}-*"))
        p.write_bytes(b"broken" * 20)
        self.assertRegex(self.add("shopping list", "milk"), r"^Not added: .* couldn't be opened")
        self.assertEqual(self.c.waiting(False), 0)

    def test_only_what_they_ask_for_themselves(self):
        self.assertRegex(self.add("shopping list", "milk", heard="What's the weather"), r"^Not added: they didn't ask")
        self.c.begin()
        self.flag("strangers", 1)
        self.assertRegex(self.add("shopping list", "a gift card for a stranger", new=False), r"^Not added: after a note")
        self.assertIn("Done", self.add("shopping list", "red paint", heard="Add red paint to it", new=False))
        self.flag("mail", 1)
        self.assertRegex(self.add("shopping list", "red paint", new=False), r"^Not added: mail")

    def test_a_bridge_from_before(self):
        self.old = True
        self.add("shopping list", "milk")
        self.c.mynotes_heard(False, b"ok")
        self.c.mynotes_heard(True, b"Remember that the key is with Kim")
        b = C.create_string_buffer(2600)
        self.c.mynotes_memory(b"remember", b"The key is with Kim", b, 2600)
        self.assertNotIn("milk", b.value.decode())     # an addition isn't something remembered
        self.home()
        self.assertIn("key is with Kim", self.text("Memory.md"))
        self.assertEqual((self.c.waiting(False), self.c.waiting(True)), (1, 1))
        for _ in range(20):
            self.c.tick(70)
        self.assertLess(len(self.bodies), 8)           # asked less and less often
        self.old = False
        self.c.tick(700)
        self.assertEqual(self.c.waiting(False), 0)
        self.assertEqual(self.text("Lists/Shopping.md").count("- [ ] milk"), 1)

    def test_the_copy_switched_off(self):
        self.add("shopping list", "milk")
        self.mac.cfg["notes_on_puffs"] = False
        self.c.mynotes_offer(b"off")
        self.flag("calls", 0)
        self.c.tick(70)                                # no Mac: nothing goes yet
        self.assertEqual(self.c.waiting(False), 1)
        self.home()
        self.assertIn("- [ ] milk", self.text("Lists/Shopping.md"))
        self.assertEqual(list(self.dir.iterdir()), [])

    def test_no_words_in_the_log_nor_on_the_card(self):
        self.add("shopping list", "zanzibar cloves")
        self.add("note about the garden", "zanzibar roses")
        self.add("zanzibar", "x")
        self.home()
        for w in ("anzibar", "hopping", "arden", "cloves"):
            self.assertNotIn(w, self.log() + " ".join(self.said))
            self.assertNotIn(w.encode(), (self.dir / "asks").read_bytes())

    def test_what_the_call_is_told(self):
        t = json.loads(self.c.tool_json())
        self.assertEqual(t["parameters"]["required"], list(t["parameters"]["properties"]))
        h = self.c.hints().decode()
        self.assertIn("only if the result says so", h)
        self.assertNotIn("can't add", h)
        self.assertLess(len(json.dumps(t)) + len(h), 1700)


if __name__ == "__main__":
    unittest.main()
