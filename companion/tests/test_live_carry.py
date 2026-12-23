"""22 Dec 11:54 AM: the keychain's Wi-Fi was weak (-71 dBm), its line to the Mac dropped, and the Mac ended the call
("Lost your Mac, so I ended the call"). The sound never went through the Mac, so now the keychain carries the call
on by itself with its own tools, and the Mac lets go: it stops answering the lookups and never hangs up on it, but
still watches the quiet minute, ten minutes and the month's limit. No sockets or keys needed here."""
import sys
import threading
import time
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_live  # noqa: E402
import puffs_live_link as link  # noqa: E402

QUIET = lambda *a: None  # noqa: E731


class Carried:
    """Stands in for puffs_live.DirectSession."""
    made: list = []

    def __init__(self, t, s, voice, about=""):
        self.sid, self.started, self.carried, self.ended = "live_1", True, False, False
        Carried.made.append(self)

    def start(self, offer):
        return "v=0 answer"

    def let_go(self):
        self.carried = True

    def stop(self, reason=""):
        self.ended = True


class LinkLetsGo(unittest.TestCase):
    def setUp(self):
        Carried.made = []
        self.link = link.Link(Carried, QUIET)

    def test_a_dropped_line_is_carried_on_not_ended(self):
        sent = []

        def send(kind, payload):            # the keychain's line: gone after the answer and the session's id
            sent.append((kind, payload))
            return len(sent) < 2 or False
        self.link.call("v=0 offer", "gleam", send)
        s = Carried.made[0]
        self.assertEqual(sent, [(b"S", b"v=0 answer"), (b"L", b'{"sid": "live_1"}')])   # the id, for its own hang-up
        self.assertEqual((s.carried, s.ended), (True, False))
        self.assertIs(self.link.now, s)     # a new call still ends it
        threading.Thread(target=self.link.call, args=("v=0 offer", "gleam", lambda k, p: False), daemon=True).start()
        end = time.monotonic() + 5
        while not s.ended and time.monotonic() < end:
            time.sleep(0.01)
        self.assertTrue(s.ended)

    def test_a_call_that_ends_normally_still_stops(self):
        class Ends(Carried):
            def start(self, offer):
                self.s("ended", "It went quiet, so I stopped.")
                return "v=0 answer"

            def __init__(self, t, s, voice, about=""):
                super().__init__(t, s, voice, about)
                self.s = s
        self.link = link.Link(Ends, QUIET)
        self.link.call("v=0 offer", "gleam", lambda k, p: True)
        self.assertEqual((Carried.made[0].carried, Carried.made[0].ended), (False, True))
        self.assertIsNone(self.link.now)


class SessionLetsGo(unittest.TestCase):
    def session(self):
        self.asked, self.dropped = [], []
        ledger = mock.Mock(monthly_usd=15.0, **{"spent.return_value": 0.0})
        s = puffs_live.DirectSession("sk-test-not-real", ledger, lambda talk: (self.asked.append(talk), ("Sunny.", 0.0))[1],   # puffs-allow-secret (a dummy)
                                     hang_up=self.dropped.append, log=QUIET)
        s.sid = "live_1"
        return s

    def test_lookups_are_left_to_the_keychain_and_it_is_never_hung_up(self):
        s = self.session()
        s.started = time.monotonic()
        s.let_go()
        self.assertTrue(s.carried)
        with mock.patch.object(threading, "Thread") as thread:
            s._delegate("d1")                # a lookup after the line dropped: the keychain answers it
        thread.assert_not_called()
        s._ended()                           # this Mac's own connection to OpenAI going: no hang-up
        self.assertEqual((self.asked, self.dropped), ([], []))

    def test_not_carried_before_the_call_is_up_or_once_ending(self):
        s = self.session()
        s.let_go()
        self.assertFalse(s.carried)
        s._ended()
        self.assertEqual(self.dropped, ["live_1"])   # as before: an unwatched call is hung up
        s = self.session()
        s.started, s.ending = time.monotonic(), True
        s.let_go()
        self.assertFalse(s.carried)


if __name__ == "__main__":
    unittest.main()
