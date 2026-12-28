"""The main loop always gets its turn at the display lock (13 Dec: the freeze guard restarted
the keychain three times in a child's normal use; the LVGL task was drawing all along)."""
import unittest
from pathlib import Path

MAIN = Path(__file__).resolve().parents[2] / "firmware/main"
PERIOD, FRAME = 33, 36   # the pal's frame period and one LVGL frame, ms: drawing just behind the pal


def run(main_wait_prio, pal_yields, ms=20000):
    """A FreeRTOS mutex: released, it goes to the highest-priority waiter (first come among
    equals). LVGL (6) holds it FRAME ms per frame, then lets go for under 1 ms; the pal's task
    (4) wants it every PERIOD ms for 1 ms; the main loop wants it once, from t = 100.
    Returns how long the main loop waited, or None if it never got it."""
    t, pal_next, pal_waiting, main_since = 0.0, 0.0, False, None
    while t < ms:
        t += FRAME                                   # LVGL holds the lock and draws
        if t >= 100 and main_since is None: main_since = t
        if t >= pal_next: pal_waiting = True
        waiters = []
        if pal_waiting: waiters.append((4, "pal"))
        if main_since is not None: waiters.append((main_wait_prio, "main"))
        if waiters:
            who = max(waiters)[1]
            if who == "main": return t - main_since
            pal_waiting = False                      # the pal shows its frame
            t += 1
            # behind: the old loop came straight back (vTaskDelayUntil returns at once)
            pal_next = t + PERIOD if pal_yields else max(pal_next + PERIOD, t - 1)
            if pal_yields and main_since is not None:   # one tick with nobody else waiting
                return t - main_since
        t += 0.5
    return None


class LockFair(unittest.TestCase):
    def test_as_it_was_the_main_loop_starves(self):
        self.assertIsNone(run(main_wait_prio=1, pal_yields=False))

    def test_waiting_above_the_others_it_gets_the_next_release(self):
        w = run(main_wait_prio=7, pal_yields=False)
        self.assertIsNotNone(w)
        self.assertLessEqual(w, 2 * FRAME)

    def test_a_pal_that_yields_when_behind_also_lets_it_in(self):
        w = run(main_wait_prio=1, pal_yields=True)
        self.assertIsNotNone(w)
        self.assertLessEqual(w, 3 * FRAME)

    def test_code(self):
        lw = (MAIN / "lockwatch.c").read_text()
        i = lw.index("esp_err_t __wrap_bsp_display_lock(")
        body = lw[i:lw.index("void __wrap_bsp_display_unlock")]
        self.assertLess(body.index("vTaskPrioritySet(NULL, LOCK_FAIR_WAIT_PRIO)"), body.index("__real_bsp_display_lock(timeout_ms)"))
        self.assertLess(body.index("__real_bsp_display_lock(timeout_ms)"), body.index("vTaskPrioritySet(NULL, ESP_TASK_MAIN_PRIO)"))
        h = (MAIN / "lock_fair_logic.h").read_text()
        self.assertIn("#define LOCK_FAIR_WAIT_PRIO 7", h)   # LVGL task 6; sprites 4, talk 5, caption 4, watch/music 3
        sp = (MAIN / "sprites.c").read_text()
        # 27 Dec: paced by the frame clock (face_due_ms), still yielding a tick and counting from now when behind
        self.assertIn("if (pal_frame_behind(delayed)) {\n            vTaskDelay(1);\n            pace_t0 = xTaskGetTickCount() - ", sp)
        m = (MAIN / "main.c").read_text()
        self.assertIn('"LVGL drew %u frames while the loop was stuck"', m)
        self.assertIn("#define FREEZE_RESTART_US 20000000", m)   # the guard itself is as it was
        g = m[m.index("static void stall_check("):m.index("esp_restart();", m.index("static void stall_check("))]
        self.assertNotIn("return;", g)                         # nothing spares the restart


if __name__ == "__main__":
    unittest.main()
