"""A speaker that loads music takes a question and says nothing for 17 to 25 s (30 Dec: five questions in a row, each given up
on after 2.5 s). Now one stays open and is answered the moment the speaker is free. The real sonos_direct.c over a real connection on
this computer, and the whole way in the made-up home (start_world.py). Nothing goes to any speaker."""
import ctypes
import pathlib
import re
import socket
import tempfile
import threading
import time
import unittest

import start_world as W
import test_recents_no_mac as R
import test_rooms_no_mac as rooms

FW = W.HERE.parents[1] / "firmware/main"
PLAYS = 5


class Busy(threading.Thread):
    """Takes questions at once and answers them only once it is free."""

    def __init__(self, busy, close=False):
        super().__init__(daemon=True)
        self.free, self.close, self.asked, self.held = time.monotonic() + busy, close, [], []
        self.s = socket.create_server(("127.0.0.1", 0))
        self.port = self.s.getsockname()[1]

    def run(self):
        try:
            while True:
                c, _ = self.s.accept()
                self.asked.append(c.recv(4096).decode())
                if self.close:
                    c.close()
                    continue
                self.held.append(c)
                threading.Timer(max(0, self.free - time.monotonic()), self.answer, (c,)).start()
        except OSError:
            pass

    def answer(self, c):
        try:
            c.sendall(b"HTTP/1.1 200 OK\r\nCONTENT-LENGTH: 2\r\n\r\nok")
        except OSError:
            pass


class RealConnection(rooms.Household):
    def at(self, busy, **k):
        sp = Busy(busy, **k)
        sp.start()
        self.addCleanup(sp.s.close)
        self.start(R.Here(lead={"Den": "Den", "Attic": "Den"}))
        ctypes.c_int.in_dll(self.c, "sim_port").value = sp.port
        return sp, self.h.id("Den").encode()

    def test_it_is_answered_the_moment_the_speaker_is_free(self):
        sp, den = self.at(.7)
        self.assertEqual(self.c.sd_hold_wait(50), -1)                   # none is open
        self.assertTrue(self.c.sd_hold_ask(0, den) & 1)
        self.assertEqual(self.c.sd_hold_wait(200), 0)
        self.assertTrue(self.c.sd_hold_ask(1, den) & 1)                 # a second one beside it
        t = time.monotonic()
        self.assertEqual(self.c.sd_hold_wait(3000), 1)
        self.assertLess(time.monotonic() - t, 1)
        self.assertEqual(self.c.sd_hold_wait(50), -1)                   # both are closed
        self.assertEqual(len(sp.asked), 2)
        head, body = sp.asked[0].split("\r\n\r\n")
        self.assertIn('SOAPACTION: "urn:schemas-upnp-org:service:AVTransport:1#GetTransportInfo"', head)
        self.assertEqual(int(re.search(r"CONTENT-LENGTH: (\d+)", head)[1]), len(body))
        self.assertIn("<u:GetTransportInfo", body)                      # it only asks

    def test_dropped_closed_or_nobody_there(self):
        sp, den = self.at(9)
        self.assertTrue(self.c.sd_hold_ask(0, den) & 1)
        self.c.sd_hold_drop(0)
        self.assertEqual(self.c.sd_hold_wait(50), -1)
        time.sleep(.1)
        self.assertEqual(sp.held[0].recv(10), b"")                      # the connection is gone at its end too
        sp, den = self.at(0, close=True)
        self.assertTrue(self.c.sd_hold_ask(0, den) & 1)
        self.assertEqual(self.c.sd_hold_wait(1000), -1)                 # closed without a word is no answer
        self.assertFalse(self.c.sd_hold_ask(0, b"RINCON_NOBODY") & 1)


for _n in [n for n in dir(rooms.Household) if n.startswith("test_")]:   # its own tests run in their own file
    setattr(RealConnection, _n, None)


class Whole(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.so = W.build(FW, pathlib.Path(cls.tmp.name))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_(self, seed, ms, stood=0, change=None, **k):
        w = W.world("all is well", seed)
        w.stopped, w.nothing, w.loads = stood, 0, [ms]
        for q in w.q.values():
            q["state"] = "STOPPED"
        if change:
            change(w)
        w.run(self.so, after=lambda w, c: (c.holds(), c.left_open()), **k)
        self.assertIsNone(w.den_at)
        for r in W.ROOMS:
            self.assertNotIn(r, w.log)
        return w

    def test_loaded_but_standing_still_gets_its_play_right_away(self):   # 30 Dec: 27 s from the order to the music
        for ms in (3000, 10000, 19000, 25000):
            for seed in range(8):
                with self.subTest((ms, seed)):
                    w = self.run_(seed, ms, stood=1)
                    self.assertEqual((w.end, w.orders, sum(a == "Play" for _, _, a in w.calls)), (PLAYS, 1, 1), w.log)
                    self.assertLess(w.plays_at - w.frozen[0][2], 1800, w.log)
                    self.assertFalse([a for t, r, a in w.calls if w.frozen[0][1] <= t < w.frozen[0][2]])   # nothing but the open ones
                    self.assertLessEqual(w.went[0], 10)

    def test_an_answer_from_before_never_counts(self):   # what the open one says is never looked at: a whole new reading decides
        m = (FW / "music.c").read_text()
        i = m.index("static bool lead_speaks(")
        speaks = m[i:m.index("\n}\n", i)]
        self.assertNotIn("s_mark_is", speaks)
        self.assertIn("< atomic_load(&s_order_ms))) q_drop();", speaks)
        for seed in range(8):                            # the first order loads nothing, the second one does: never two kinds of music
            def change(w):
                w.loads, w.nothing, cloud = [19000, 12000], 1, w.cloud

                def second(kind, group):
                    if kind == 1 and w.frozen:
                        w.nothing = 0
                    return cloud(kind, group)
                w.cloud = second
            w = self.run_(seed, 0, change=change)
            self.assertEqual((w.end, w.orders), (PLAYS, 2), w.log)
            self.assertGreaterEqual(w.frozen[1][1], w.frozen[0][2])

    def test_volume_stop_and_another_wish_get_through_at_once(self):
        for at in (9000, 14000, 20000):
            for what in ("waits", "other"):
                seen = {}

                def then(c):
                    seen["at"] = 1
                    c.waits(1) if what == "waits" else c.other()
                with self.subTest((at, what)):
                    w = self.run_(1, 28000, meanwhile=[(at, then)])
                    if what == "other":
                        self.assertLess(w.ended - at, 1000, w.log)
                    else:                                # the worker lets go, and looks on in short ones
                        self.assertEqual((w.end, w.orders), (PLAYS, 1), w.log)
                        self.assertLess(int(re.search(r"listened (\d+) ms", w.log)[1]), at - w.sent_at + 1000)
                    self.assertEqual(w.went[1], 0)       # and none stays open after it

    def test_each_start_says_how_long_and_which_way(self):
        w = self.run_(2, 19000, stood=1)
        m = re.search(r"order to playing: (\d+) ms, cloud, 1 order; the speaker said nothing for (\d+) ms; Play needed: yes", w.log)
        self.assertTrue(m, w.log)
        self.assertTrue(18000 < int(m[2]) < 20500 and 19000 < int(m[1]) < 27000, m[0])


if __name__ == "__main__":
    unittest.main()
