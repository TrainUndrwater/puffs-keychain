"""The apps' one table (nav.c APPS): an app is built at an open that finds it gone (test_app_free.py: when it goes), told each time it shows, and told once when it
goes, whichever way it goes. The real code is run here with made-up apps."""
import ctypes
import pathlib
import re
import subprocess
import tempfile
import unittest

NAV = (pathlib.Path(__file__).resolve().parents[2] / "firmware/main/nav.c").read_text()
TABLE = NAV[NAV.index("APPS[] = {"):NAV.index("#define APPS_N")]
MOMENTS = ("landed", "leaving", "closed")   # what only some want told
LISTED = []   # panel, name, build, shown, hidden, tick
for line in re.findall(r"^    \{ &(.*?) \},", TABLE, re.M):
    parts = [p.strip() for p in line.split(",")]
    tick = [p.split("=")[1].strip() for p in parts if p.startswith(".tick")]
    plain = [p for p in parts if not p.startswith(".")]
    plain += [None] * (6 - len(plain))
    LISTED.append((plain[0], plain[1].strip('"'), *plain[2:5], (tick or [plain[5]])[0]))


class AppPanels(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        code = NAV[NAV.index("typedef struct {\n    lv_obj_t **panel;"):]
        code = code[:code.index("static void panel_drop(")]
        tick = NAV[NAV.index("    const app_panel_t *open = app_of(s_panel);"):]
        for name, where in (("landed", "    const app_panel_t *up = app_of(s_panel);"), ("closed", "    const app_panel_t *app = app_of(a->var);")):
            at = NAV.index(where)
            code += "typedef struct { lv_obj_t *var; } var_t;\n" * (name == "landed") + f"static void {name}_now(var_t *a) {{\n" + where + "\n" + next(x for x in NAV[at:].split("\n") if f"->{name}) " in x) + "\n}\n"
        code += """void t_moments(const char *n) {
    for (size_t i = 0; i < APPS_N; i++) if (!strcmp(APPS[i].name, n)) {
        static int own[40]; lv_obj_t *was = *APPS[i].panel; *APPS[i].panel = s_panel = &own[i];
        landed_now(NULL); app_leaving(s_panel); closed_now(&(var_t){ s_panel }); *APPS[i].panel = was; s_panel = NULL;
    }
    landed_now(NULL); app_leaving(NULL); closed_now(&(var_t){ NULL });   // nothing open, some never built: nobody is told
}
"""
        code += "void t_tick(void) {\n" + tick[:tick.index("    live_tick();")] + "}\n"
        opener = NAV[NAV.index("static void app_make("):]
        code += opener[:opener.index("// close at once")]
        panels = "".join(f"static lv_obj_t *{p};\n" for p, *_ in LISTED)
        funcs = "".join(f'static void {b}(lv_obj_t *p) {{ (void)p; say("build {n}"); }}\n' * bool(b) + f'static void {s}(void) {{ say("shown {n}"); }}\n' * bool(s)
                        + f'static void {h}(void) {{ say("hidden {n}"); }}\n' * bool(h) for _, n, b, s, h, _ in LISTED)
        cls.told = {n: dict(re.findall(r"\.(landed|leaving|closed) = (\w+)", line)) for n, line in re.findall(r'^    \{ &s_\w+, "(\w+)"(.*?) \},', TABLE, re.M)}
        funcs += "".join(f'static void {f}(void) {{ say("{k} {n}"); }}\n' for n, m in cls.told.items() for k, f in m.items())
        funcs += "".join(f"static void {f}(void) {{ }}\n" for f in re.findall(r"\.freed = (\w+)", TABLE)) + "".join(f"static bool {f}(void) {{ return false; }}\n" for f in re.findall(r"\.busy = (\w+)", TABLE))
        funcs += "".join(f'static void {t}(void) {{ say("tick {n}"); }}\n' for *_, n, _, _, _, t in LISTED if t)
        opens = "".join(f'    if (!strcmp(n, "{n}")) {{ app_open(&{p}); return true; }}\n' for p, n, b, *_ in LISTED if b)
        src = ('#include <stdbool.h>\n#include <stdint.h>\n#define SPR_LEND_MUSIC 16u\n#define SPR_LEND_GALLERY 2u\n#include <stddef.h>\n#include <string.h>\ntypedef int lv_obj_t; static long long esp_timer_get_time(void) { return 0; } static void use_log(const char *f, ...) { (void)f; } typedef int lv_screen_load_anim_t; enum { LV_SCR_LOAD_ANIM_NONE };\n'
               'static char LOG[2000]; static void say(const char *s) { strcat(LOG, s); strcat(LOG, ";"); }\nstatic lv_obj_t *s_apps;\nstatic void drawer_hidden(void) { say("hidden drawer"); }\nvoid t_drawer(void);\nstatic int OBJ[40], N; static lv_obj_t *LAST, *s_panel;\n'
               + panels + funcs + "static lv_obj_t *new_screen(void) { return &OBJ[N++]; }\n"
               'static void go(lv_obj_t *t, lv_screen_load_anim_t a) { (void)a; LAST = s_panel = t; say("slide"); }\n' + code
               + "bool t_open(const char *n) {\n" + opens + "    return false;\n}\n"
               'const char *t_log(void) { return LOG; }\nvoid t_clear(void) { LOG[0] = 0; }\nvoid t_hide(void) { app_hidden(LAST); s_panel = NULL; }\nconst char *t_name(void) { return panel_name(LAST); }\n'
               'void t_drawer(void) { static int d; s_apps = &d; app_hidden(s_apps); s_apps = NULL; app_hidden(NULL); }\n'
               'const char *t_none(void) { app_hidden(NULL); return panel_name(NULL); }\n')
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "a.c").write_text(src)
        subprocess.run(["cc", "-shared", "-fPIC", "-w", "-o", str(d / "a.so"), str(d / "a.c")], check=True)
        cls.lib = ctypes.CDLL(str(d / "a.so"))
        for f in ("t_log", "t_name", "t_none"):
            getattr(cls.lib, f).restype = ctypes.c_char_p
        cls.lib.t_open.restype = ctypes.c_bool

    def log(self):
        s = self.lib.t_log().decode()
        self.lib.t_clear()
        return s

    def test_the_drawer_is_told_once(self):   # a sheet, not one of the table's, but gone by the same word
        self.log()
        self.lib.t_drawer()
        self.assertEqual(self.log(), "hidden drawer;")

    def test_each_app(self):
        self.log()
        for _, name, build, shown, hidden, tick in LISTED:
            if not build:
                continue
            on, off = f"shown {name};" * bool(shown), f"hidden {name};" * bool(hidden)
            self.assertTrue(self.lib.t_open(name.encode()))
            self.assertEqual(self.log(), f"build {name};{on}slide;")
            self.assertEqual(self.lib.t_name().decode(), name)
            self.lib.t_tick()
            self.assertEqual(self.log(), f"tick {name};" * bool(tick))
            self.lib.t_hide()
            self.assertEqual(self.log(), off)
            self.lib.t_tick()   # nothing open: no app's (28 Dec: "no panel" was taken for a Settings not built yet)
            self.assertEqual(self.log(), "")
            self.lib.t_open(name.encode())
            self.assertEqual(self.log(), f"{on}slide;")   # still there: not built again

    def test_the_moments(self):   # landed, about to move, closed: each app hears its own, in that order, once
        self.log()
        for _, name, *_ in LISTED:
            self.lib.t_moments(name.encode())
            self.assertEqual(self.log(), "".join(f"{k} {name};" for k in MOMENTS if k in self.told[name]))
        self.assertEqual({n for n, m in self.told.items() if len(m) == 3}, {"Pals", "Picker"})
        self.assertIn("app_leaving(s_pd.panel);", NAV)           # a finger pulls it
        self.assertIn("if (closing) app_leaving(o);", NAV)       # its close

    def test_nothing_open(self):   # an app never opened yet is no panel, and neither is nothing
        self.log()
        self.assertEqual(self.lib.t_none().decode(), "panel")
        self.assertEqual(self.log(), "")

    def test_the_moved_ones(self):
        moved = {n for _, n, b, *_ in LISTED if b}
        self.assertLessEqual({"Haptics", "Cameras", "Guide", "Force", "Notes", "Gallery", "Settings"}, moved)
        self.assertEqual(len(LISTED), len({p for p, *_ in LISTED}))
        self.assertEqual(NAV.count("app_hidden(a->var);"), 1)   # closed
        self.assertEqual(NAV.count("app_hidden(under);"), 1)    # covered by another app
        self.assertIn("Settings", {n for _, n, *_, t in LISTED if t})
        for _, n, b, s, h, t in LISTED:   # told by the table only
            for f in filter(None, (b, h, t)):
                self.assertEqual(len(re.findall(rf"^    .*\b{f}\((?!lv_obj_t|void)", NAV, re.M)), int(f in ("settings_tick", "music_build")), (n, f))   # (Settings: a page just built shows its values at once; Music is still opened by its own music_open_panel)


if __name__ == "__main__":
    unittest.main()
