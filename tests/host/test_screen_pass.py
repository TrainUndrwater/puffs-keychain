"""19 Dec: one light screen pass on the keychain, armed from the Mac with no cable (the bridge's answer
to the battery.log push). It never taps, never drags across a control, plays nothing, changes nothing."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
SP = (FW / "screen_pass.c").read_text()


def steps():
    return re.findall(r'\{ "([^"]+)", (\d+) \}', SP[SP.index("STEPS[] = {"):SP.index("};", SP.index("STEPS[] = {"))])


class PassIsSafe(unittest.TestCase):
    def test_only_screens_and_drags(self):
        allowed = ("awake", "home", "wait", "apps", "settings", "haptics", "chat", "camplayer", "gallery", "drawedit ", "chatexp ", "stroke ")
        for cmd, _ in steps():
            c = cmd.split(":", 1)[1] if re.match(r"m\d+:", cmd) else cmd
            self.assertTrue(c in allowed[:-1] or c.startswith("stroke ") or c.startswith("chatexp ") or c in ("arcbar 0", "arcbar 1", "drawedit 1", "drawedit 0", "gallery open", "gallery close")
                            or c in ("pals", "palnext", "palprev", "palsizes 4", "palsizes 2"), c)
            self.assertNotEqual(c, "palpick")   # choosing a face changes the owner's pal
            self.assertNotIn("haptics:", cmd)   # a Haptics row plays its pattern
            if c.startswith("stroke "):
                x0, y0, x1, y1, ms = map(int, c.split()[1:])
                self.assertGreaterEqual(abs(y1 - y0) + abs(x1 - x0), 150, c)   # a drag, never a tap
                self.assertIn(x0, (110, 233))                                 # labels side, or the middle edge swipes
                if x0 == 233:
                    self.assertTrue(y0 <= 10 or y0 >= 450, c)                 # only the edge pulls go down the middle

    def test_waits_for_idle_and_day(self):
        poll = SP[SP.index("void screen_pass_poll(void)"):]
        self.assertIn("if (idle < 120000) return;", poll)
        self.assertIn("cam_quiet_now()", poll)

    def test_armed_by_the_bridge(self):
        m = (FW / "main.c").read_text()
        self.assertIn('if (!strncmp(out, "ok selftest", 11)) screen_pass_arm();', m)
        self.assertIn("screen_pass_poll();", m)
        self.assertIn('#include "selftest.h"', m)   # the day-one hardware check is still there
        b = (ROOT / "companion" / "puffs_bridge.py").read_text()
        self.assertIn('if self.path == "/api/screen-pass" and self.client_address[0] in ("127.0.0.1", "::1"):', b)
        self.assertIn('go = SCREEN_PASS.pop("armed", False)', b)
        self.assertIn('"screen_pass.c"', (FW / "CMakeLists.txt").read_text())


class NestPlayerStep(unittest.TestCase):
    """19 Dec: the player swapping screens crashed the keychain twice. The pass opens it from home and over
    the settled Alerts list, silently, marking nothing."""
    def test_player_steps(self):
        cmds = [c for c, _ in steps()]
        self.assertEqual(cmds.count("m3000:camplayer"), 2)
        i = cmds.index("m3000:camplayer", cmds.index("m3000:camplayer") + 1)
        self.assertEqual(cmds[i - 1], "m1500:stroke 233 8 233 420 320")   # the second over the open Alerts list
        w = (FW / "watch.c").read_text()
        f = w[w.index("bool watch_test_player(void)"):]
        f = f[:f.index("\n}\n")]
        self.assertIn("post_job(J_PLAYER, id, \"\");", f)
        self.assertNotIn("J_ACT", f)                    # the alert stays in the stack
        self.assertIn("camplay_newest_cached(id, sizeof(id))", f)   # no camera alert in the stack: a clip on the card
        self.assertIn('if (!strcmp(what, "camplayer")) return watch_test_player();', (FW / "nav.c").read_text())


class StrokeSplit(unittest.TestCase):
    """20 Dec: each scroll step logs its render split (draw vs flush wait) through ui_meas."""
    def test(self):
        s = (FW / "screen_pass.c").read_text()
        self.assertIn('bool split = strstr(STEPS[i].cmd, "stroke ") != NULL || !strcmp(STEPS[i].cmd, "m1500:chat");', s)
        # Messages' open and its close (a pull from the top band) both split: real use opened at 18-23 fps, closed at 38-39
        self.assertIn('{ "m1500:stroke 110 40 110 430 300", 2200 },', s)
        self.assertIn("ui_meas_begin(STEPS[i].cmd);", s)
        self.assertIn("ui_meas_end(STEPS[i].cmd);", s)


class PassMarksNothing(unittest.TestCase):
    """20 Dec: an alert was cleared during a pass. While a pass runs nothing sends done / no."""
    def test(self):
        w = (FW / "watch.c").read_text()
        self.assertIn("if (!screen_pass_running()) return true;", w)
        acts = [l for l in w.splitlines() if "post_job(J_ACT" in l and ('"done"' in l or '"no"' in l)]
        self.assertEqual(len(acts), 4)          # the third: said in a talk; the fourth: "donetest"'s practice
        for l in acts:
            self.assertIn("may_mark(", l)
        # and the pal never reads an alert out during a pass (20 Dec: it read one out)
        says = [l for l in w.splitlines() if "post_job(J_SAY" in l]
        self.assertTrue(says)
        for l in says:
            self.assertIn("!screen_pass_running()", l)


class ChatExpMeasureOnly(unittest.TestCase):
    """20 Dec: the chatexp steps (Messages parts off in turn) put everything back, also when a touch stops the pass."""
    def test(self):
        cmds = [c for c, _ in steps() if c.startswith("chatexp ")]
        self.assertEqual(cmds[-1], "chatexp 0")
        end = SP[SP.index("if (rounds > 1 && !aborted) use_log(\"st soak"):]
        self.assertLess(end.index('nav_show("chatexp 0");'), end.index("if (aborted) {"))
        n = (FW / "nav.c").read_text()
        x = n[n.index('if (!strncmp(what, "chatexp ", 8))'):n.index('if (!strcmp(what, "chatplain 1")')]
        self.assertIn("if (s_chat_list && !(x & 8)) regroup();", x)   # tails back only where a run ends
        self.assertNotIn("lv_obj_remove_flag(c, LV_OBJ_FLAG_HIDDEN)", x)


class PickerGlides(unittest.TestCase):
    """27 Dec: the Faces picker's glides metered with two sizes a face, then the old four, on one build; always
    back to two, also when the pass stops early."""
    def test_both_runs(self):
        cmds = [c for c, _ in steps()]
        a, b = cmds.index("palsizes 2"), cmds.index("palsizes 4")
        self.assertLess(a, b)
        for start in (a, b):
            run = cmds[start + 1:start + 7]
            self.assertEqual(run[0], "m1500:pals")
            self.assertEqual(run.count("m1500:palnext"), 3)
            self.assertIn("m1500:palprev", run)
            self.assertEqual(run[-1], "m1500:home")
        self.assertEqual([c for c in cmds if c.startswith("palsizes ")][-1], "palsizes 2")

    def test_restored_however_it_ends(self):
        t = SP[SP.index("static void st_task(void *arg)"):]
        t = t[:t.index("\n}\n")]
        end = t[t.index("// aborted: nothing more is shown"):]
        self.assertIn('    nav_show("palsizes 2");', end)
        self.assertLess(end.index('nav_show("palsizes 2");'), end.index("if (aborted) {"))
        self.assertNotIn('if (!aborted) nav_show("palsizes 2")', end)

    def test_runs_told_apart_in_the_log(self):
        n = (FW / "nav.c").read_text()
        x = n[n.index('if (!strcmp(what, "palsizes 4") || !strcmp(what, "palsizes 2")) {'):]
        x = x[:x.index("return true;")]
        self.assertIn('use_log("pass: picker %d sizes", s_pal_sizes_ask);', x)
        # before the "pal" glide commands, which refuse anything else starting with "pal"
        self.assertLess(n.index('"palsizes 4"'), n.index('if (!strncmp(what, "pal", 3) && strcmp(what, "pals")) {'))


class Soak(unittest.TestCase):
    """19 Dec (run over Wi-Fi): the same allowlisted steps, round after round, armed the same way."""
    def test_rounds(self):
        task = SP[SP.index("static void st_task(void *arg)"):]
        self.assertIn("for (r = 0; r < rounds && !aborted && !night; r++) {", task)
        self.assertIn("night = cam_quiet_now();", task)          # never into the quiet hours
        self.assertIn("aborted = touched_since(t0) || owner_guard_refuse(STEPS[i].cmd);", task)       # a finger still stops it at once
        self.assertIn("s_rounds = 1;", task)                       # one-off: the next arm is one pass again
        self.assertIn("#define SCREEN_PASS_MAX_ROUNDS 20", (FW / "screen_pass.h").read_text())
        m = (FW / "main.c").read_text()
        self.assertIn('if (!strncmp(out, "ok selftest ", 12)) screen_pass_set_rounds(atoi(out + 12));', m)
        self.assertLess(m.index("screen_pass_set_rounds(atoi(out + 12))"), m.index('if (!strncmp(out, "ok selftest", 11)) screen_pass_arm();'))
        b = (ROOT / "companion" / "puffs_bridge.py").read_text()
        self.assertIn('SCREEN_PASS["armed"] = max(1, min(rounds, 20))', b)
        tool = (ROOT / "tools" / "screen_pass.py").read_text()
        self.assertIn('choices=["arm", "soak", "read", "summary"]', tool)


class MeterCompact(unittest.TestCase):
    def test_short_line(self):
        so = pathlib.Path(tempfile.mkdtemp()) / "p.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "perf_logic.c")], check=True)
        f = ctypes.CDLL(str(so)).perf_meter_compact
        out = ctypes.create_string_buffer(112)
        j = (b'{"k":"meter","name":"stroke 110 380 110 120 300","span_ms":1500,"cmd_ms":2,"frames":40,"fps":41.5,'
             b'"active_ms":940,"first_ms":12,"ravg":9.1,"rmax":31.2,"r33":0,"r50":0,"g33":2,"g50":0,"gmax":44.0,'
             b'"flush":3.1,"int_min":40960}')
        self.assertTrue(f(j, out, 112))
        self.assertEqual(out.value, b"st stroke 110 380 110 120 300 fps 41.5 fr 40 rmax 31 gmax 44 g33 2 imin 40")
        self.assertFalse(f(b'{"k":"shot"}', out, 112))


if __name__ == "__main__":
    unittest.main()


class TouchStopsIt(unittest.TestCase):
    """A real finger aborts the pass at once: nothing more is shown, and it stays cancelled."""
    def test_abort(self):
        t = SP[SP.index("static void st_task(void *arg)"):]
        self.assertIn("ui_fps_watch_real();", t)
        self.assertIn("aborted = touched_since(t0) || owner_guard_refuse(STEPS[i].cmd);", t)
        self.assertIn('use_log("st aborted: the owner");', t)   # a button, a call, the dock too; nothing shown after (26 Dec)
        self.assertNotIn("s_armed = true;", t[:t.index("\n}\n")])   # cancelled for good, not re-armed (26 Dec)
        fps = (FW / "ui_fps.c").read_text()
        rd = fps[fps.index("static void read_cb("):fps.index("\n}\n", fps.index("static void read_cb("))]
        self.assertIn("if (d->state == LV_INDEV_STATE_PRESSED) s_real_press = esp_timer_get_time();", rd)
