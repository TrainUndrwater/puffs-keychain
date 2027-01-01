"""Only one task draws at a time: every task, web request and event handler that reaches LVGL holds the display lock on the way.
Two drawing at once wait for each other for good: Puffs stood still for 20 s and restarted when the talk button was pressed
over Now (30 Dec, watch_idle_close, on the main loop). Read from the sources: from each task's first function down
through everything it calls, to the first LVGL call that changes or draws something, with no lock taken on the way."""
import pathlib
import re
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware/main"
LOCK, UNLOCK = {"bsp_display_lock", "screen_lock"}, {"bsp_display_unlock"}   # (screen_lock: main.c's, that gives up after 2 s)
# LVGL calls that only read, compute, or fill in something of the caller's own
READS = re.compile(r"lv_(color_|font_get|event_get|obj_get(?!_index)|obj_has|obj_check|obj_is|tick|version|area_|pct|draw_(?!dispatch)|image_get|label_get"
                   r"|image_src_get|anim_init|anim_set|anim_path|mem|timer_get|display_get|map|trigo|sqrt|point|text_|style_|indev_get|layer_"
                   r"|screen_active|array|malloc|free|rand|bezier|cubic|refr_get|snapshot_reshape)")
WORD = re.compile(r"[{};]|\b(return|break|continue|goto)\b|\b(\w+)\s*\(")
START = re.compile(r"xTaskCreate\w*\s*\(\s*(\w+)|\.handler\s*=\s*(\w+)|\.callback\s*=\s*(\w+)|esp_event_handler\w*register\s*\([^;]*?,\s*&?(\w+)\s*,"
                   r"|nav_on_screen_task\s*\(\s*(\w+)\s*,")   # (handed over by the main loop: run there if the screen's task doesn't take it)


def functions(files):
    body, static = {}, {}
    for name, s in files.items():
        s = re.sub(r"//[^\n]*", "", s)
        s = re.sub(r"/\*.*?\*/", "", s, flags=re.S)
        s = re.sub(r"__attribute__\s*\(\(.*?\)\)(?!\))", "", s)
        s = re.sub(r'"(\\.|[^"\\\n])*"', '""', s)
        for m in re.finditer(r"^(?!\s|#|typedef|\})[\w \*]*?\b(\w+)\s*\([^;{}]*\)\s*\{", s, re.M):
            i, d = m.end(), 1
            while i < len(s) and d:
                d += (s[i] == "{") - (s[i] == "}")
                i += 1
            body[name, m[1]] = s[m.end():i]
            static[name, m[1]] = "static" in m[0].split("(")[0]
    return body, static


def calls(b):
    """(name, is the lock held) of every call in order. A lock let go in a block that ends by leaving counts in there only."""
    held, stack, out, leaving, left = 0, [], [], False, False
    for m in WORD.finditer(b):
        t, c = m[0], m[2]
        if t == "{":
            stack.append(held)
            left = False
        elif t == "}":
            if stack:
                before = stack.pop()
                held = before if left else held
            left = False
        elif t == ";":
            left, leaving = leaving, False
        elif m[1]:
            leaving = True
        else:
            left = False
            if c in LOCK:
                held += 1
            elif c in UNLOCK:
                held = max(0, held - 1)
            else:
                out.append((c, held > 0))
    return out


def unlocked(files):
    """The starting functions that reach LVGL with no lock: {(file, function): the way there}"""
    body, static = functions(files)
    where, does = {}, {k: calls(b) for k, b in body.items()}
    for f, n in body:
        where.setdefault(n, []).append(f)
    found = {}

    def to(f, c):   # the function c is, called from file f, if it reaches LVGL
        if (f, c) in body:
            return (f, c) if (f, c) in found else None
        return next(((g, c) for g in where.get(c, []) if (g, c) in found and not static[g, c]), None)

    more = True
    while more:
        more = False
        for k, cs in does.items():
            if k in found:
                continue
            for c, held in cs:
                if held or c == k[1]:
                    continue
                if to(k[0], c) or (c.startswith("lv_") and c not in where and not READS.match(c)):
                    found[k] = c
                    more = True
                    break
    starts = {("main.c", "app_main")}
    for f, s in files.items():
        starts |= {(f, n) for m in START.finditer(s) for n in m.groups() if n and (f, n) in body}
    out = {}
    for k in sorted(starts & set(found)):
        way, at = [], k
        while at and len(way) < 20:
            way.append(at[1])
            c = found[at]
            at = to(at[0], c)
        out[k] = " > ".join(way + [c])
    return out, starts


class DrawLock(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.files = {p.name: p.read_text(errors="ignore") for p in [*FW.glob("*.c"), *FW.glob("*.cpp")]}

    def without_lock(self, name, start):
        s = self.files[name]
        i = s.index(start)
        j = s.index("\n}", i)
        return {**self.files, name: s[:i] + s[i:j].replace("bsp_display_lock(-1);", "").replace("bsp_display_unlock();", "") + s[j:]}

    def test_no_task_draws_without_it(self):
        bad, starts = unlocked(self.files)
        self.assertEqual(bad, {})
        self.assertGreater(len(starts), 100)   # every task, web request and event handler: it really looked
        self.assertIn(("talk.c", "talk_task"), starts)

    def test_it_would_have_seen_the_freeze(self):   # 30 Dec
        bad, _ = unlocked(self.without_lock("watch.c", "static void idle_close_run("))
        self.assertIn("idle_close_run", bad.get(("watch.c", "idle_close_run"), ""))

    def test_it_sees_another_task_and_a_plain_change(self):
        bad, _ = unlocked(self.without_lock("nav.c", "void nav_chat_say("))
        self.assertIn("nav_chat_say", bad.get(("talk.c", "talk_task"), ""))

    def test_a_branch_that_leaves(self):
        self.assertEqual(calls("lock(); bsp_display_lock(-1); if (x) { a(); bsp_display_unlock(); return; } b(); bsp_display_unlock(); c();"),
                         [("lock", False), ("if", True), ("a", True), ("b", True), ("c", False)])


if __name__ == "__main__":
    unittest.main()
