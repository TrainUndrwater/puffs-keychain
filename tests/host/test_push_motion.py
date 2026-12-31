"""How a push moves what it's on (29 Dec)."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
PROG = r"""
#include "push_motion.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
int main(void)
{
    pm_t m = { 0 }; float e = 0, top = 0; int t;
    assert(pm_pressed(0, 0, 2400) == 0 && pm_pressed(1, 0, 2400) == PM_REST && pm_pressed(1500, 499, 2400) == PM_REST);   /* no reading: nothing; a light finger: a little */
    assert(pm_pressed(2400, 0, 2400) == 1000 && pm_pressed(9000, 0, 2400) == 1000 && pm_pressed(1950, 0, 2400) > 550 && pm_pressed(1950, 0, 2400) < 600);      /* as hard as it presses, to where it pops */
    assert(pm_pressed(1500, 1000, 2400) == 1000 && pm_pressed(1500, 750, 2400) > 550 && pm_pressed(2400, 0, 0) == 1000 && pm_pressed(2400, 0, 1000) == 1000);   /* a light one that pushes: how close it is */
    for (int was = 0, k = 1; k < 4000; k += 10) { int a = pm_pressed(k, 0, 2400); assert(a >= was); was = a; }
    for (t = 0; t < 1000; t += 16) assert(pm_step(&m, 0, 16, 1) == 0);                                          /* no finger: nothing */
    for (t = 0; t < 160; t += 16) { float was = e; e = pm_step(&m, 1000, 16, 1); assert(e > was && e - was < 0.3f); } assert(e > 0.9f);   /* it follows within 0.16 s, no jump */
    for (t = 0; t < 400; t += 16) { e = pm_step(&m, 500, 16, 1); if (t > 200) assert(fabsf(e - 0.5f) < 0.02f); } top = e;                 /* lighter: it comes back out, and no further */
    for (t = 0; t < 600; t += 16) { e = pm_step(&m, t / 16 % 2 ? 480 : 520, 16, 1); assert(fabsf(e - top) < 0.004f); }                    /* a finger's own noise moves nothing */
    for (t = 0; e > 0; t += 16) e = pm_step(&m, 0, 16, 1); assert(t < 260);                                     /* let go: back, to nothing */
    assert(pm_step(&m, 0, 16, 1) == 0 && m.v == 0);
    for (t = 0; t < 48; t += 16) e = pm_step(&m, 900, 16, 1); for (; e > 0; t += 16) e = pm_step(&m, 0, 16, 1); assert(t < 400);           /* let go on its way in */
    for (t = 0; t < 300; t += 16) e = pm_step(&m, 900, 16, 0); assert(e > 0.85f); for (t = 0; t < 400; t += 16) e = pm_step(&m, 900, 16, -1); assert(e == 0);   /* it drags: back */
    for (t = 0; t < 100; t += 16) assert(pm_step(&m, 900, 16, 0) == 0); for (t = 0; t < 300; t += 16) e = pm_step(&m, 900, 16, 1); assert(e > 0.85f);           /* till it's still again */
    assert(pm_rests(0) == 1 && pm_rests(7.9f) == 1 && pm_rests(8) == 0 && pm_rests(15) == 0 && pm_rests(28) == -1);
    assert(pm_size(0, 0.88f) == 1 && fabsf(pm_size(1, 0.88f) - 0.88f) < 1e-4f && fabsf(pm_size(PM_REST / 1000.0f, 0.88f) - 0.98f) < 0.001f);
    /* the pop, as gp_spring moves it: past its end once, by about a tenth, there within 0.4 s */
    float z = 1, v = PM_POP_V, w = 2 * 3.14159265f / PM_POP_S, low = 1; int in = 0;
    for (int ms = 0; ms < 600; ms++) { v += (-w * w * z - 2 * PM_POP_D * w * v) * 0.001f; z += v * 0.001f; if (z < low) low = z; if (fabsf(z) > 0.02f) in = ms; }
    assert(low < -0.05f && low > -0.2f && in < 400);
    printf("ok %.2f %d", low, in); return 0;
}
"""


class PushMotion(unittest.TestCase):
    def test_give_and_pop(self):
        with tempfile.TemporaryDirectory() as d:
            c = Path(d) / "t.c"
            c.write_text(PROG)
            subprocess.run(["cc", "-std=gnu11", "-Wall", "-I", FW, c, FW / "push_motion.c", "-lm", "-o", d + "/t"], check=True)
            self.assertTrue(subprocess.run([d + "/t"], capture_output=True, text=True, check=True).stdout.startswith("ok"))

    def test_one_push_for_every_screen(self):   # 30 Dec
        code = {f.name: re.sub(r"//[^\n]*", "", f.read_text()) for f in [*FW.glob("*.c"), *FW.glob("*.h")]}
        own = {"press_force.c", "press_force.h", "push_motion.c", "push_motion.h", "touch_sig.c", "ui_micro.c", "ui_micro.h"}
        for name, t in code.items():
            if name in own:
                continue
            for gone in ("push_motion.h", "pm_step(", "ui_micro_hold_card", "ui_micro_pop_half(", "tsig_press(", "tsig_pressing(", "hp_hold(", "hp_refuse(", "HP_READY_MS", "HP_LOOK_MS"):
                if not name.startswith("home_picker_logic") and not name.startswith("touch_sig"):
                    self.assertNotIn(gone, t, name)     # no numbers, no hold timer and no pop of its own
            self.assertNotRegex(t, r"\bPM_[A-Z]", name)
            self.assertNotRegex(t, r"gp_spring\([^;]*0\.58f", name)
        kinds = {n: re.findall(r"static const press_kind_t (\w+) = \{([^}]*)\}", t) for n, t in code.items()}
        self.assertEqual({n: len(k) for n, k in kinds.items() if k}, {"nav.c": 1, "gallery.c": 2, "speaker_tiles.c": 1})
        for n, k in kinds.items():
            for name, body in k:
                self.assertRegex(body, r"\.most = PRESS_MOST(_TILE)?\b", n)
                self.assertIn(".give = ", body)         # each shows the sign
                self.assertRegex(code[n], rf"press_force_(arm|touch)\([^;]*&{name}\b")
        self.assertIn("press_force_practice(n.press, n.pops,", code["force_app.c"])
        self.assertEqual(code["touch_sig.c"].count("rests = pm_rests("), 2)
        self.assertIn("press_kind_t", (FW.parents[1] / "docs" / "PUSH.md").read_text())

    def test_wired(self):
        pick = (FW / "home_picker.c").read_text()
        self.assertIn('"push_motion.c"', (FW / "CMakeLists.txt").read_text())
        self.assertIn("press_force_spring(&s_k, size_exec, shrunk, s_k, HP_K);", pick)
        give = pick[pick.index("void home_picker_press(float size)"):pick.index("void home_picker_ready(bool on)")]
        self.assertIn("lv_obj_set_size(s_press, 466, 466);", give)   # room for the ring round it
        self.assertIn("lv_obj_invalidate_area(s_press, &s_press_box);", give)   # and a step draws no more than the two rings
        self.assertNotIn("lv_obj_invalidate(s_press);", give)
        self.assertEqual(pick.count("ring_at(s_k)") + pick.count("ring_at(s_press_k)"), 2)   # the same ring before and after the pop
        self.assertNotIn("full_make", give)      # the picture made ready as the finger rests; none: nothing moves


if __name__ == "__main__":
    unittest.main()
