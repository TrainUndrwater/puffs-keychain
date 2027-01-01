"""A talk through a Wi-Fi drop. 31 Dec: carried away from access point A at -89 dBm, with D at -66 on the same channel, the
talk ended at once. Now it is held, the voice kept, one quick look finds D, and the talk goes on there."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
NONE, BEGAN, ON, BACK, OVER = range(5)
WAIT, GO, DROP = range(3)
I64, B, I = ctypes.c_int64, ctypes.c_bool, ctypes.c_int
SEND = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint8), I)
KEEP = 32 * 1024


class Hold(ctypes.Structure):
    _fields_ = [("since", I64), ("most", I), ("on", B), ("over", B)]


class Keep(ctypes.Structure):
    _fields_ = [("buf", ctypes.c_void_p), ("r", ctypes.c_uint32), ("n", ctypes.c_uint32)] + \
        [(f, I) for f in ("packets", "quiet", "kept", "sent", "lost")]


def setup():
    so = Path(tempfile.mkdtemp()) / "hold.so"
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Werror", "-o", str(so), str(FW / "talk_hold_logic.c"),
                    str(FW / "wifi_roam_logic.c")], check=True)
    L = ctypes.CDLL(str(so))
    L.talk_hold_step.argtypes = [ctypes.POINTER(Hold), I64, B, I, I64, I64, B]
    L.talk_keep_voice.argtypes = [B, B, I, I64]
    L.talk_keep_voice.restype = B
    L.talk_relink.argtypes = [B, I64, B, I64, I]
    L.talk_relink_note.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, B]
    L.talk_relink_note.restype = B
    L.talk_look_due.argtypes = [I, I64, B, B, B, I64, I64]
    L.talk_look_due.restype = B
    L.talk_look_chans.argtypes = [I, ctypes.c_uint16, B]
    L.talk_look_chans.restype = ctypes.c_uint16
    L.talk_move_when.argtypes = [I, B, B, I64, I64]
    L.talk_keep_pass.argtypes = [ctypes.POINTER(Keep), ctypes.c_char_p, I, B, B, ctypes.c_char_p, I, SEND, ctypes.c_void_p]
    L.roam_pick_moving.argtypes = [ctypes.POINTER(ctypes.c_int8)] * 2 + [I, I, I, I64, I64]
    return L


L = setup()


class Voice:
    def __init__(self, room=True):
        self.mem = ctypes.create_string_buffer(KEEP)
        self.k = Keep(buf=ctypes.addressof(self.mem) if room else None)
        self.out, self.tmp, self.n = [], ctypes.create_string_buffer(1275), 0
        self.cb = SEND(lambda a, p, n: self.out.append(int.from_bytes(bytes(p[:4]), "little")))

    def say(self, keep, voiced=True, size=60):
        self.n += 1
        L.talk_keep_pass(ctypes.byref(self.k), self.n.to_bytes(4, "little") + bytes(size - 4), size, voiced, keep, self.tmp, 1275, self.cb, None)


class Replay(unittest.TestCase):
    """the whole of it, as talk_link.c and sync.c put it together, every 200 ms"""

    def walk(self, ms, other=-66, join=1200, moved=True, speaking=True, stop_at=None, cur=lambda t: -89, sound_until=10**9):
        h, v, at, now0 = Hold(), Voice(), "A", 100000
        log, joining, last, moved_at, found, pending = [], None, 0, 0, 0, False
        for t in range(0, ms, 200):
            now = now0 + t
            if stop_at is not None and t >= stop_at:
                return log + [(t, "stopped")], v
            if joining is not None and t >= joining:
                at, joining = "D", None
            wifi = joining is None
            rssi = 0 if not wifi else cur(t) if at == "A" else other
            live = wifi and (at == "D" or t < sound_until)
            if live:
                heard = t
            sound = t - heard
            e = L.talk_hold_step(ctypes.byref(h), now, wifi, rssi, sound, sound, moved)
            if e in (BEGAN, BACK, OVER):
                log.append((t, {BEGAN: "began", BACK: "back", OVER: "over"}[e]))
            if e == OVER:
                return log, v
            for _ in range(10):
                v.say(L.talk_keep_voice(wifi, h.on, rssi, sound))
            if not wifi:
                continue
            if pending:
                w = L.talk_move_when(rssi, h.on, speaking, found, now)
                pending = w == WAIT
                if w == GO:
                    log.append((t, "moves"))
                    moved_at, joining = now, t + join
                elif w == DROP:
                    log.append((t, "stays"))
                continue
            if L.talk_look_due(rssi, sound, moved, h.on, e == BEGAN, last, now):
                last = now
                chans = L.talk_look_chans(6, 1 << 6, h.on)
                self.assertEqual(chans, 1 << 6)           # its own channel only
                s = (ctypes.c_int8 * 4)(*((rssi, 0, 0, other) if at == "A" else (-89, 0, 0, rssi)))
                if L.roam_pick_moving(s, s, 4, 0 if at == "A" else 3, rssi, moved_at, now) >= 0:
                    found, pending = now, True
        return log, v

    def test_the_3_47_talk_goes_on(self):
        log, v = self.walk(12000)
        self.assertEqual([x for _, x in log], ["moves", "began", "back"])
        self.assertLessEqual(log[0][0], 400)                    # at -89 at once, though you were speaking
        self.assertLessEqual(log[2][0] - log[0][0], 1600)
        self.assertEqual(v.out, sorted(v.out))                  # every word, in order
        self.assertEqual(v.out, list(range(1, v.n + 1)))
        self.assertEqual((v.k.packets, v.k.lost), (0, 0))

    def test_dead_while_joined(self):
        """the sound stops at -78 while you speak: kept from 1 s on, and the move needs no pause in a hold"""
        log, v = self.walk(14000, cur=lambda t: -78, sound_until=3000)
        names = [x for _, x in log]
        self.assertIn("began", names)
        self.assertEqual(names[-1], "back")
        self.assertLess(names.index("began"), names.index("moves"))
        self.assertEqual(v.out, list(range(1, v.n + 1)))

    def test_it_runs_out(self):
        for moved, most in ((True, 10000), (False, 6000)):
            h = Hold()
            ev = [L.talk_hold_step(ctypes.byref(h), 5000 + t, False, 0, t, t, moved) for t in range(0, most + 400, 200)]
            self.assertEqual(ev[0], BEGAN)
            self.assertEqual(ev.index(OVER) * 200, most)
            self.assertEqual(ev.count(OVER), 1)
            self.assertTrue(h.over)                             # live_chat ends the talk on this

    def test_picked_up_in_the_hold_gives_it_10_s(self):
        h = Hold()
        ev = [L.talk_hold_step(ctypes.byref(h), 5000 + t, False, 0, t, t, t == 4000) for t in range(0, 10400, 200)]
        self.assertEqual(ev.index(OVER) * 200, 10000)

    def test_stop_ends_it_at_once(self):
        log, _ = self.walk(12000, join=99999, stop_at=3000)
        self.assertEqual(log[-1], (3000, "stopped"))
        c = (FW / "live_chat.c").read_text()
        stop = c[c.index("bool live_chat_stop("):]
        self.assertIn("if (s_on && !talk_link_holding() && !home_hold() && (live_stop_waits(", stop)   # not "sending"

    def test_no_move_mid_sentence_above_82(self):
        log, _ = self.walk(20000, cur=lambda t: -78)
        self.assertNotIn("moves", [x for _, x in log])
        self.assertIn("stays", [x for _, x in log])
        self.assertEqual([x for _, x in self.walk(3000, cur=lambda t: -78, speaking=False)[0]][0], "moves")
        self.assertEqual([x for _, x in self.walk(3000, cur=lambda t: -82)[0]][0], "moves")

    def test_two_alike_never_swap(self):
        log, _ = self.walk(60000, other=-78, cur=lambda t: -78, speaking=False)
        self.assertEqual(log, [])


class Rules(unittest.TestCase):
    def test_hold_begins(self):
        def first(wifi, rssi, rx):
            return L.talk_hold_step(ctypes.byref(Hold()), 9000, wifi, rssi, rx, rx, False)
        self.assertEqual(first(False, 0, 0), BEGAN)
        self.assertEqual(first(True, -80, 2900), NONE)
        self.assertEqual(first(True, -80, 3000), BEGAN)
        self.assertEqual(first(True, -60, 9000), NONE)          # a good signal: not the Wi-Fi

    def test_looks(self):
        due = lambda rssi, sound=0, carried=False, hold=False, began=False, last=0, now=100000: \
            L.talk_look_due(rssi, sound, carried, hold, began, last, now)  # noqa: E731
        self.assertFalse(due(-74))
        self.assertTrue(due(-75))
        self.assertEqual([due(-80, carried=True, last=100000 - g) for g in (4800, 5000)], [False, True])
        self.assertEqual([due(-80, last=100000 - g) for g in (5000, 29800, 30000)], [False, False, True])
        self.assertTrue(due(-80, sound=1000, last=100000 - 5000))       # nothing in for 1 s
        self.assertTrue(due(-60, began=True, last=99900))

    def test_another_channel_only_in_a_hold(self):
        c = L.talk_look_chans
        self.assertEqual(c(6, (1 << 6) | (1 << 11), False), 1 << 6)
        self.assertEqual(c(1, 1 << 11, False), 0)
        self.assertEqual(c(1, 1 << 11, True), (1 << 1) | (1 << 11))

    def test_kept_from_1_s_of_quiet(self):
        k = L.talk_keep_voice
        self.assertTrue(k(False, False, 0, 0))
        self.assertTrue(k(True, True, -60, 0))
        self.assertEqual([k(True, False, -75, t) for t in (900, 1000, 3900, 4000)], [False, True, True, False])
        self.assertFalse(k(True, False, -74, 2000))


class Kept(unittest.TestCase):
    def test_order_and_twice_the_pace(self):
        v = Voice()
        for _ in range(5):
            v.say(False)
        for _ in range(100):
            v.say(True)
        self.assertEqual(len(v.out), 5)
        n = 0
        while v.k.packets:
            v.say(False)
            n += 1
        self.assertEqual(n, 100)                                # 2 s late, caught up in 2 s
        v.say(False)
        self.assertEqual(v.out, list(range(1, v.n + 1)))

    def test_full_drops_the_oldest(self):
        for size in (60, 120):
            v = Voice()
            for _ in range(700):
                v.say(True, size=size)
            left = v.k.packets
            self.assertLessEqual(left, 500)
            self.assertLessEqual(v.k.n, KEEP)
            self.assertEqual(v.k.lost, 700 - left)
            v.say(False, size=size)
            self.assertIn(v.out[0], (700 - left + 1, 700 - left + 2))   # (one more went for the newest)
        v = Voice()
        for _ in range(500):
            v.say(True)
        self.assertEqual((v.k.packets, v.k.lost), (500, 0))     # 10 s fit

    def test_a_pause_is_shortened(self):
        v = Voice()
        v.say(True)
        for _ in range(200):
            v.say(True, voiced=False)
        v.say(True)
        self.assertEqual(v.k.packets, 1 + 10 + 1)

    def test_no_memory_is_as_before(self):
        v = Voice(room=False)
        v.say(True)
        v.say(False)
        self.assertEqual((v.out, v.k.lost), ([2], 1))


class Relink(unittest.TestCase):
    """Wi-Fi back, the talk's own link dead: one new one inside the talk"""
    NO, WAIT, NOW = range(3)

    def r(self, used=False, hold=3000, down=False, wifi=2000, rssi=-66):
        return L.talk_relink(used, hold, down, wifi, rssi)

    def test_when(self):
        self.assertEqual(self.r(), self.NOW)
        self.assertEqual(self.r(wifi=1999), self.NO)                # it may still wake up by itself
        self.assertEqual(self.r(wifi=0, down=True), self.NOW)       # it said it is gone: nothing to wait for
        self.assertEqual(self.r(hold=-1), self.NO)                  # not held: nothing is made again
        self.assertEqual(self.r(hold=-1, down=True), self.NO)       # OpenAI ended it on good Wi-Fi: over, as before
        self.assertEqual(self.r(wifi=-1), self.NO)
        self.assertEqual(self.r(wifi=-1, down=True), self.WAIT)     # the talk stays up till Wi-Fi is there
        self.assertEqual(self.r(hold=-1, wifi=-1, down=True), self.WAIT)   # (the hold begins within 200 ms)
        self.assertEqual(self.r(rssi=-82), self.NO)
        self.assertEqual(self.r(rssi=-82, down=True), self.WAIT)

    def test_once_and_never_too_late(self):
        for hold in range(-1, 10000, 250):
            for down in (False, True):
                for wifi in (-1, 0, 2000, 9000):
                    self.assertEqual(self.r(used=True, hold=hold, down=down, wifi=wifi), self.NO)
                    if hold > 7000:
                        self.assertNotEqual(self.r(hold=hold, down=down, wifi=wifi), self.NOW)

    def test_what_the_new_session_is_told(self):
        import json
        out = ctypes.create_string_buffer(512)   # live.c's s_note_out
        self.assertTrue(L.talk_relink_note(out, 512, b"", False))
        self.assertNotIn("Not answered", json.loads(out.value)["content"])
        for said in ('made "up" \\ words\n', "\u00e9" * 250, "x" + "\u20ac" * 170):
            self.assertTrue(L.talk_relink_note(out, 512, said.encode(), False))
            e = json.loads(out.value.decode())                      # whole characters, whole JSON
            self.assertEqual((e["type"], e["delegation_id"]), ("session.thinking.append", None))
            self.assertIn("Not answered yet, they said: ", e["content"])
        self.assertFalse(L.talk_relink_note(out, 100, b"words", False))

    def test_voice_said_meanwhile_comes_in_order(self):
        v = Voice()
        for i in range(50):
            v.say(False)
        for i in range(250):
            v.say(True)          # the drop, the old link's close, the new one's making
        for i in range(400):
            v.say(False)
        self.assertEqual(v.out, list(range(1, 701)))

    def test_wired(self):
        r = (FW / "live.c").read_text()
        on = r[r.index("static bool carry_on("):]
        on = on[:on.index("\n}\n")]
        self.assertLess(on.index("if (talk_at && relink_due()) { again = true; break; }"), on.index("if (link_gone())"))
        self.assertLess(on.index("hang_up_in(sid, key, HANG_UP_QUICK_MS);"), on.index("heap_caps_free(result);\n        return true;"))   # the old one is closed
        link = r[r.index("static bool run_link(char *sdp, int64_t began)"):]
        self.assertIn("own || s_again_at || !live_try_mac(", link)
        self.assertIn("if (talking && relink_due()) { again = true; break; }", link)
        m = (FW / "live_rtc.c").read_text()
        op = m[m.index("bool live_rtc_open("):m.index("const char *live_rtc_offer")]
        self.assertIn("if (!stayed) keep_begin();", op)          # the words kept so far stay
        self.assertIn("s_mic_stays = false;", op)
        cl = m[m.index("void live_rtc_close(void)"):]
        self.assertLess(cl.index("atomic_store(&s_connected, false);"), cl.index("esp_peer_close(s_peer)"))   # livemic sends nothing into it
        self.assertLess(r.index("    talk_link_end();\n    live_rtc_mic_end();"), r.index("static void live_task("))


class Wired(unittest.TestCase):
    def test_talk(self):
        c = (FW / "live_chat.c").read_text()
        t = c[c.index("call_link_t l = roam_call_link("):]
        self.assertLess(t.index("if (l == LINK_DROPPED && !talk_link_over()) l = LINK_OK;"), t.index("if (l != LINK_OK) {"))
        self.assertLess(t.index("talk_link_holding() || talk_link_fresh()"), t.index("if (l != LINK_OK) {"))
        r = (FW / "live.c").read_text()
        run = r[r.index("static void run_call("):]
        self.assertLess(run.index("talk_link_begin(false);"), run.index("run_link("))
        self.assertLess(run.index("run_link("), run.index("talk_link_end();"))
        m = (FW / "live_rtc.c").read_text()
        mic = m[m.index("static void mic_task("):m.index("static bool codecs")]
        self.assertIn("talk_keep_pass(&s_keep, s_packet, out.encoded_bytes, atomic_load(&s_voiced), keep, ", mic)
        self.assertNotIn("esp_peer_send_audio", mic)            # one way out, in order

    def test_looks_never_in_a_recording_or_an_upload(self):
        s = (FW / "sync.c").read_text()
        t = s[s.index("void sync_talk_tick("):s.index("static void __attribute__((noinline)) talk_look_done")]
        busy = t.index("if (audio_note_active() || uploading() || ota_pulling()) return;")
        self.assertLess(busy, t.index("roam_scan(ch)"))
        self.assertLess(busy, t.index("move_to(to, rssi)"))

    def test_lost_in_a_talk_looks_on_homes_channels_first(self):
        s = (FW / "sync.c").read_text()
        ev = s[s.index("static void wifi_event("):]
        self.assertLess(ev.index("talk_rejoin()) return;"), ev.index("esp_wifi_connect();   // keep trying"))
        self.assertIn("bool weak = !s_talk_on && s_boot_stage == ROAM_BOOT_QUICK", s)
        self.assertIn("if (!s_talk_on) ui_status_wifi(false);", ev)
        off = s[s.index("void sync_talk_on(bool on)"):]
        self.assertIn("if (!s_connected) ui_status_wifi(false);", off[:off.index("\n}\n")])

    def test_kept_voice_is_wiped_and_never_written(self):
        r = (FW / "live_rtc.c").read_text()
        end = r[r.index("static void keep_end(void)"):]
        end = end[:end.index("\n}\n")]
        self.assertLess(end.index("explicit_bzero(s_keep.buf, KEEP_BYTES);"), end.index("heap_caps_free(s_keep.buf);"))
        close = r[r.index("void live_rtc_close(void)"):]
        self.assertLess(close.index("s_tasks"), close.index("if (!stays) mic_gone();"))   # its task has gone first
        gone = r[r.index("static void mic_gone(void)"):]
        self.assertIn("keep_end();", gone[:gone.index("\n}\n")])   # (with a new link coming inside the talk it stays)
        early = r[r.index("void live_rtc_mic_end(void)"):r.index("void live_rtc_close(void)")]
        self.assertIn("mic_gone();", early)                       # stopped before that link: wiped too
        self.assertIn("live_rtc_practice_end();", (FW / "live.c").read_text())
        for f in ("talk_hold_logic.c", "talk_link.c", "live_rtc.c"):
            self.assertNotIn("fopen", (FW / f).read_text())

    def test_practice_dead_link(self):
        """made, closed and made again for real, and nothing ever sent to OpenAI"""
        self.assertIn('!strncmp(what, "callsim dead ", 13)', (FW / "nav.c").read_text())
        r = (FW / "live.c").read_text()
        sim = r[r.index("static bool sim_link("):r.index("static EXT_RAM_BSS_ATTR void *s_fill")]
        for no in ("live_rtc_answer", "hang_up", "http", "run_solo", "month_talk"):
            self.assertNotIn(no, sim)
        self.assertLess(sim.index("live_rtc_mic_stays();"), sim.index("live_rtc_close();\n            if (!sim_link"))

    def test_practice_drop(self):
        self.assertIn('!strncmp(what, "callsim drop ", 13)', (FW / "nav.c").read_text())


if __name__ == "__main__":
    unittest.main()
