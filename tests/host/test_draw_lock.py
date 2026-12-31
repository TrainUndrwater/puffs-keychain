"""Nothing the main loop calls draws without the display lock. Two tasks drawing at once wait for each other for good: Puffs
stood still for 20 s and restarted when the talk button was pressed over Now (30 Dec, watch_idle_close). Read from the
sources: every function that ends in one of LVGL's own drawing loops, followed up through its callers until one takes the lock."""
import pathlib
import re
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware/main"
DRAWS = {"lv_snapshot_take", "lv_snapshot_take_to_draw_buf", "lv_refr_now", "lv_draw_dispatch_wait_for_request"}
# takes the lock, and lets go inside a branch that returns: read by hand
KNOWN = {("cam_alert.c", "cam_alert_tell"), ("nav.c", "nav_chat_partial"), ("nav.c", "show_do")}


def functions(files):
    body, static = {}, {}
    for name, s in files.items():
        s = re.sub(r"//[^\n]*", "", s)
        s = re.sub(r"/\*.*?\*/", "", s, flags=re.S)
        s = re.sub(r'"(\\.|[^"\\\n])*"', '""', s)
        for m in re.finditer(r"^(?!\s|#|typedef|\})[\w \*]*?\b(\w+)\s*\([^;{}]*\)\s*\{", s, re.M):
            i, d = m.end(), 1
            while i < len(s) and d:
                d += (s[i] == "{") - (s[i] == "}")
                i += 1
            body[name, m[1]] = s[m.end():i]
            static[name, m[1]] = "static" in m[0].split("(")[0]
    return body, static


def open_drawing(files):
    """{(file, function): what it calls that draws with no lock of its own}"""
    body, static = functions(files)
    where = {}
    for f, n in body:
        where.setdefault(n, []).append(f)
    found = {}

    def draws(f, t):
        if t in DRAWS:
            return True
        if (f, t) in body:
            return (f, t) in found
        return any((g, t) in found and not static[g, t] for g in where.get(t, []))

    more = True
    while more:
        more = False
        for k, b in body.items():
            if k in found or k in KNOWN:
                continue
            for c in re.finditer(r"\b(\w+)\s*\(", b):
                if c[1] == k[1] or not draws(k[0], c[1]):
                    continue
                if b.rfind("bsp_display_lock(", 0, c.start()) > b.rfind("bsp_display_unlock(", 0, c.start()):
                    continue
                found[k] = c[1]
                more = True
                break
    return found


class DrawLock(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.files = {p.name: p.read_text(errors="ignore") for p in FW.glob("*.c")}

    def test_main_loop(self):
        self.assertNotIn(("main.c", "app_main"), open_drawing(self.files))

    def test_it_would_have_seen_it(self):
        w = self.files["watch.c"]
        i = w.index("void watch_idle_close(")
        j = w.index("\n}", i)
        old = w[i:j].replace("bsp_display_lock(-1);", "").replace("bsp_display_unlock();", "")
        found = open_drawing({**self.files, "watch.c": w[:i] + old + w[j:]})
        self.assertEqual(found.get(("main.c", "app_main")), "watch_idle_close")


if __name__ == "__main__":
    unittest.main()
