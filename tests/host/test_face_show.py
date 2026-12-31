"""26 Dec: "face <name>" (nav_show, POST /api/show) shows a face on home to read its placement, never saved as the
owner's choice (no NVS write, no settings change); back to the saved face after 60 s, at any touch, or with
"face back". face_show_logic.c is compiled and run here; the wiring is read from nav.c and sprites.c."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
NAV = (FW / "nav.c").read_text()
SPRITES = (FW / "sprites.c").read_text()
OK, BAD, UNKNOWN, RETIRED = 0, 1, 2, 3
NONE, BACK, END = 0, 1, 2


def body(text, start, end="\n}\n"):
    i = text.index(start)
    return text[i:text.index(end, i)]


class Show(ctypes.Structure):
    _fields_ = [("on", ctypes.c_bool), ("shown", ctypes.c_char * 24), ("at_ms", ctypes.c_longlong)]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        so = d / "face.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-I", str(FW), "-o", str(so), str(FW / "face_show_logic.c")],
                       check=True)
        lib = cls.lib = ctypes.CDLL(str(so))
        lib.face_show_check.argtypes = [ctypes.c_char_p, ctypes.c_bool, ctypes.c_bool]
        lib.face_show_begin.argtypes = [ctypes.POINTER(Show), ctypes.c_char_p, ctypes.c_longlong]
        lib.face_show_tick.argtypes = [ctypes.POINTER(Show), ctypes.c_char_p, ctypes.c_longlong, ctypes.c_longlong]
        lib.face_show_back.argtypes = [ctypes.POINTER(Show), ctypes.c_char_p]

    def title(self, folder, n=24):
        b = ctypes.create_string_buffer(b"\xff" * n, n)
        self.lib.face_title.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t]
        self.lib.face_title.restype = None
        self.lib.face_title(folder, b, n)
        return b.value

    def test_names_on_screen(self):
        """28 Dec: a second otter, "Fishy Otter". Uploads take no space in a folder name."""
        self.assertEqual(self.title(b"fishy-otter"), b"Fishy Otter")
        for f in (b"juniper", b"finn", b"ollie", b"pip", b"bramble", b"rowan", b"beavers",      # shown
                  b"tansy", b"flurry", b"moss", b"zip", b"santa", b"drizzle", b"fern", b"fox", b"christmas",       # hidden
                  b"creature", b"monster", b"reindeer", b"reindeer7", b"pip8", b"pip824", b"finn8", b"ollie8", b"juniper8"):
            self.assertEqual(self.title(f), f.capitalize())   # as before
        # the only other folders with a dash (hidden): a space there too
        self.assertEqual([self.title(f) for f in (b"tansy-320", b"tansy-hifi", b"reindeer7-115")],
                         [b"Tansy 320", b"Tansy Hifi", b"Reindeer7 115"])
        self.assertEqual(self.title(b"a_b"), b"A_b")
        self.assertEqual(self.title(b""), b"")
        self.assertEqual(self.title(b"fishy-otter", 7), b"Fishy ")   # cut, still ended

    def test_one_helper_names_every_face(self):
        self.assertEqual(NAV.count("face_title("), 3)   # the card's list, the no-card fallback, Settings' row
        self.assertNotIn("toupper", NAV)

    def test_refuses_unknown_hidden_retired_and_bad_names(self):
        c = self.lib.face_show_check
        self.assertEqual(c(b"reindeer7", True, False), OK)
        self.assertEqual(c(b"nosuch", False, False), UNKNOWN)       # hidden faces are moved off the sprites folder
        self.assertEqual(c(b"tansy", True, True), RETIRED)
        for bad in (b"", b"../x", b"a/b", b"x.new", b".hidden", b"two words", b"x" * 24):
            self.assertEqual(c(bad, True, False), BAD, bad)

    def run_show(self, ticks):
        f = Show()
        self.lib.face_show_begin(ctypes.byref(f), b"reindeer7", 1000)
        acts = [self.lib.face_show_tick(ctypes.byref(f), cur, now, idle) for cur, now, idle in ticks]
        return f, acts

    def test_back_after_60_s(self):
        f, acts = self.run_show([(b"reindeer7", 1000 + t, 999999) for t in (250, 30000, 59999, 60000, 60250)])
        self.assertEqual(acts, [NONE, NONE, NONE, BACK, NONE])
        self.assertFalse(f.on)

    def test_back_at_a_touch(self):
        _, acts = self.run_show([(b"reindeer7", 1500, 99999), (b"reindeer7", 5000, 300)])   # touched 300 ms ago
        self.assertEqual(acts, [NONE, BACK])

    def test_face_back(self):
        f = Show()
        self.assertEqual(self.lib.face_show_back(ctypes.byref(f), b"moss"), NONE)   # nothing shown
        self.lib.face_show_begin(ctypes.byref(f), b"reindeer7", 0)
        self.assertEqual(self.lib.face_show_back(ctypes.byref(f), b"reindeer7"), BACK)
        self.assertEqual(self.lib.face_show_back(ctypes.byref(f), b"moss"), NONE)

    def test_a_face_picked_meanwhile_stays(self):
        _, acts = self.run_show([(b"reindeer7", 2000, 99999), (b"fox", 3000, 99999)])
        self.assertEqual(acts, [NONE, END])


SAVE = re.compile(r"nvs_|sprites_set_pal\(|settings_|set_str|commit")


class NeverSaved(unittest.TestCase):
    def test_the_show_path_never_calls_the_save_path(self):
        for fn in ("static void face_show_end(int act)", "static void face_show_tick_cb(lv_timer_t *t)",
                   "static bool face_show_cmd(const char *arg)"):
            b = body(NAV, fn)
            self.assertIsNone(SAVE.search(b), fn)
        self.assertIn("sprites_preview_pal(arg)", body(NAV, "static bool face_show_cmd(const char *arg)"))
        self.assertIn("sprites_preview_pal(saved)", body(NAV, "static void face_show_end(int act)"))
        self.assertIn('if (!strncmp(what, "face ", 5)) return face_show_cmd(what + 5);', body(NAV, "static bool show_do(const char *what)"))

    def test_show_pal_is_set_pal_without_save_and_nvs_only_under_save(self):
        self.assertIn("bool sprites_preview_pal(const char *pal) { return set_pal(pal, false, NULL); }", SPRITES)
        self.assertIn("bool sprites_set_pal(const char *pal) { return set_pal(pal, true, NULL); }", SPRITES)
        sp = body(SPRITES, "static bool set_pal(const char *pal, bool save, const sprite_hdr_t *known)")
        guarded = body(sp, "    if (save) {", "\n    }\n")
        self.assertNotIn("nvs_", sp)
        self.assertEqual((sp.count("pal_save();"), guarded.count("pal_save();"), SPRITES.count("pal_save();")), (1, 1, 2))   # (and sprites_save_pal, for one owed)
        self.assertEqual((sp.count("s_save_due = "), guarded.count("s_save_due = "), SPRITES.count("s_save_due = ")), (1, 1, 2))
        self.assertEqual(SPRITES.count('nvs_set_str(n, sprites_is_drawing'), 1)

    def test_the_timer_lives_until_the_show_ends(self):
        end = body(NAV, "static void face_show_end(int act)")
        self.assertLess(end.index("if (act == FACE_ACT_NONE) return;"), end.index("lv_timer_delete"))

    def test_logs_and_placement(self):
        self.assertIn('"face show: %s (not saved)"', NAV)
        self.assertIn('"face back: %s%s"', NAV)
        # the placement line comes from any switch: set_pal wakes Voice chat, whose bake places a face not yet placed
        self.assertIn("voicechat_wake();", body(SPRITES, "static bool set_pal(const char *pal, bool save, const sprite_hdr_t *known)"))
        vc = (FW / "voicechat.c").read_text()
        self.assertIn("if (strcmp(pal, vcface_placed()))", body(vc, "static void bake(int64_t now)"))
        self.assertIn("shown at %d%% from y %d", (FW / "voicechat_face.c").read_text())


if __name__ == "__main__":
    unittest.main()
