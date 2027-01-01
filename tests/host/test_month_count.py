"""What Puffs itself spends at OpenAI in a month (31 Dec): month_logic.c, with the Mac's amounts and its $15, and where it is hooked in.
One limit for it and the Mac (companion/puffs_budget.py): two counts that never overlap, each told to the other as a whole."""
import ctypes as C
import json
import datetime as dt
import os
import pathlib
import random
import re
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "companion"))
import puffs_bridge  # noqa: E402
import puffs_budget  # noqa: E402
import puffs_llm  # noqa: E402
import puffs_live  # noqa: E402

read = lambda n: (FW / n).read_text()  # noqa: E731
JAN, FEB = 126 * 12, 126 * 12 + 1
MIN = 60000
START, CAP, DRAW = 12500, 15000000, 32300


class Kept1(C.Structure):
    _fields_ = [("month", C.c_int32), ("usd", C.c_int32), ("loose", C.c_int32)]


class Kept(C.Structure):
    _fields_ = [(k, C.c_int32) for k in ("month", "usd", "loose", "mac", "base", "joined")]


class File(C.Structure):
    _fields_ = [("magic", C.c_uint32), ("sum", C.c_uint32), ("k", Kept)]


class M(C.Structure):
    _fields_ = [("k", Kept), ("dirty", C.c_bool), ("news", C.c_bool), ("sure", C.c_bool), ("on", C.c_bool), ("carry", C.c_bool), ("began", C.c_int64), ("checks", C.c_int),
                ("wait", C.c_bool), ("wait_at", C.c_int64), ("wait_usd", C.c_int32), ("wait_checks", C.c_int)]


class Base(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tz = os.environ.get("TZ")
        os.environ["TZ"] = "America/Los_Angeles"
        time.tzset()
        so = pathlib.Path(tempfile.mkdtemp()) / "m.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=undefined",
                        "-o", str(so), str(FW / "month_logic.c")], check=True)
        cls.l = l = C.CDLL(str(so))
        l.mo_month.argtypes = [C.c_int64]
        l.mo_ok.restype = l.mo_talk_full.restype = l.mo_unpack.restype = l.mo_heard.restype = C.c_bool
        l.mo_begin.argtypes = [C.c_void_p, C.c_int32, C.c_int64]
        for f in (l.mo_carry, l.mo_end, l.mo_tick):
            f.argtypes = [C.c_void_p, C.c_int32, C.c_int64, C.c_int]
        l.mo_unpack.argtypes = [C.c_void_p, C.c_void_p, C.c_size_t]

    @classmethod
    def tearDownClass(cls):
        os.environ.pop("TZ") if cls.tz is None else os.environ.__setitem__("TZ", cls.tz)
        time.tzset()

    def setUp(self):
        self.m = M()

    def do(self, f, *a):
        return getattr(self.l, f)(C.byref(self.m), *a)

    def say(self, month):
        b = C.create_string_buffer(24)
        self.do("mo_say", month, b, C.c_size_t(24))
        return b.value.decode()

    def restart(self):
        """Only what the card has comes back."""
        f, new = File(), M()
        self.l.mo_pack(C.byref(f), C.byref(self.m.k))
        self.assertTrue(self.l.mo_unpack(C.byref(new.k), C.byref(f), C.sizeof(f)))
        self.m = new


class Month(Base):
    def test_the_macs_amounts_and_words(self):
        h = read("month_logic.h")
        n = lambda k: int(re.search(rf"#define {k}\s+(\d+)", h).group(1))  # noqa: E731
        self.assertEqual(n("MO_CAP"), puffs_live.DEFAULT_MONTHLY_USD * 1e6)
        self.assertAlmostEqual(n("MO_START"), puffs_live.START_SECONDS * puffs_live.USD_PER_SECOND * 1e6)
        self.assertEqual((n("MO_DRAW"), n("MO_DRAW")), (round(puffs_bridge.DRAW_USD_STILL * 1e6), round(puffs_bridge.DRAW_USD_ANIMATED * 1e6)))
        self.assertEqual(n("MO_CHANGE"), round(puffs_bridge.DRAW_USD_CHANGE * 1e6))
        self.assertIn("(text) * 5 + (image) * 8 + (out) * 30", h)
        self.assertEqual([round(x * 1e6) for x in (puffs_bridge.EDIT_USD_IN_TEXT, puffs_bridge.EDIT_USD_IN_IMAGE, puffs_bridge.EDIT_USD_OUT)], [5, 8, 30])
        self.assertIn(re.search(r'MO_TALK_FULL\s+"([^"]+)"', h).group(1), (ROOT / "companion/puffs_live.py").read_text())

    def usage(self, d, **kw):
        raw = d if isinstance(d, bytes) else json.dumps(d, **kw).encode()
        return self.l.mo_usage(raw, C.c_size_t(len(raw)))

    def test_a_small_ask_costs_what_its_answer_says(self):
        r = random.Random(1)
        out = [{"type": "mcp_list_tools", "tools": [{"usage": {"input_tokens": 9}, "x": "\\\"usage\\\": {"}]}, {"content": [{"text": '{"usage": {"input_tokens": 7}}'}]}]
        for _ in range(200):
            i, o = r.randrange(1, 40000), r.randrange(0, 500)
            c = r.randrange(0, i)
            w = r.randrange(0, i - c)
            u = {"input_tokens": i, "input_tokens_details": {"cached_tokens": c, "cache_write_tokens": w}, "output_tokens": o,
                 "output_tokens_details": {"reasoning_tokens": o // 2}, "total_tokens": i + o}      # reasoning is in output_tokens: not again
            want = puffs_llm.cost(puffs_llm.LUNA, u) * 1e6
            for kw in ({}, {"indent": 1}, {"separators": (",", ":")}):
                got = self.usage({"id": "r", "output": out, "usage": u, "user": None}, **kw)
                self.assertTrue(want - 0.01 <= got <= want + 1, (got, want))
        for none in ({"output": out}, {"usage": None, "output": out}, {"usage": {}}, b"", b"no", json.dumps({"output": out, "usage": u}).encode()[:-9]):
            self.assertEqual(self.usage(none), -1)

    def event(self, d, **kw):
        raw = json.dumps(d, **kw).encode()
        web = C.c_bool(True)
        return self.l.mo_talk_event(raw, C.c_size_t(len(raw)), C.byref(web)), web.value

    def test_a_lookup_in_a_talk_by_itself_costs_what_the_mac_would_count(self):
        u = {"input_tokens": 9000, "input_tokens_details": {"cached_tokens": 4000, "cache_write_tokens": 1000}, "output_tokens": 321}
        out = [{"type": "web_search_call", "id": "w"}, {"type": "message", "content": [{"text": 'say "response.completed" {"usage": {"input_tokens": 7}}'}]}]
        ev = lambda t, **r: {"type": "response.event", "delegation_id": "d", "event": {"type": t, "usage": None, "response": {"id": "r", "output": out, "usage": u, **r}}}  # noqa: E731
        want = puffs_live.gpt_cost(u) * 1e6
        for kw in ({}, {"indent": 1}, {"separators": (",", ":")}):
            for t in ("response.completed", "response.incomplete", "response.failed"):
                got, web = self.event(ev(t), **kw)
                self.assertTrue(want - 0.01 <= got <= want + 1, (got, want))
                self.assertFalse(web)                          # its searches came one by one before it: not again
        self.assertEqual(self.event({"type": "response.event", "event": {"type": "response.output_item.done", "item": out[0]}}), (round(puffs_live.GPT_SEARCH_USD * 1e6), True))
        self.assertEqual(self.event(ev("response.completed", usage=None))[0], round(puffs_live.gpt_cost({"input_tokens": 6000, "output_tokens": 300}) * 1e6))
        nothing = [ev("response.created"), ev("response.in_progress"), {"type": "session.output_transcript.delta", "delta": out[1]["content"][0]["text"]},
                   {"type": "session.usage.updated", "usage": {"seconds": 60}},
                   {"type": "response.event", "event": {"type": "response.output_item.done", "item": {"type": "function_call", "arguments": '{"query": "\\"web_search_call\\""}'}}},
                   {"type": "response.event", "event": {"type": "response.output_text.delta", "delta": '"response.completed"'}}]
        for d in nothing:
            self.assertEqual(self.event(d), (0, False), d["type"])

    def test_a_talk_by_itself_ends_with_the_month(self):
        full = lambda ms: self.do("mo_talk_full", JAN, C.c_int64(ms))  # noqa: E731
        self.assertFalse(full(0))                              # no talk on
        self.do("mo_spend", JAN, CAP - 100000)
        self.do("mo_begin", JAN, 0)
        self.assertFalse(full(2 * MIN - 1000))
        self.assertTrue(full(2 * MIN + 1000))                  # 10 cents are two minutes
        self.do("mo_spend", JAN, 50000)                        # a lookup in it
        self.assertTrue(full(MIN + 1000))
        self.assertFalse(full(MIN - 1000))
        self.assertFalse(self.do("mo_talk_full", 0, C.c_int64(9 * MIN)))     # no clock: as at its start
        self.do("mo_end", JAN, 2 * MIN, 0)
        self.assertFalse(full(9 * MIN))

    def test_one_without_its_usage_is_guessed_within_the_room_kept(self):
        h = read("month_logic.h")
        room, pic, sonos = (int(re.search(rf"#define {k}\s+(\d+)", h).group(1)) for k in ("MO_ASK", "MO_IN_PICTURE", "MO_IN_SONOS"))
        self.assertEqual(self.l.mo_ask_guess(sonos, 400), 1700)
        for i, o in ((sonos, 400), (pic + 4000, 200), (16000, 500)):
            self.assertTrue(0 < self.l.mo_ask_guess(i, o) <= room)

    def test_a_talk_is_its_minutes_and_never_under_the_start(self):
        self.do("mo_begin", JAN, 0)
        self.assertEqual(self.m.k.usd, START)                  # there from its beginning
        self.do("mo_end", JAN, 5000, 0)
        self.assertEqual(self.m.k.usd, START)                  # cut off after 5 s
        self.do("mo_begin", JAN, MIN)                          # a second one right behind it
        self.do("mo_end", JAN, 3 * MIN, 0)
        self.assertEqual(self.m.k.usd, START + 100000)
        self.do("mo_end", JAN, 9 * MIN, 0)                     # its end twice
        self.assertEqual(self.m.k.usd, START + 100000)

    def test_a_failed_link_made_again_is_two_sessions(self):
        self.do("mo_begin", JAN, 0)                            # no end came for the first
        self.do("mo_begin", JAN, 9000)
        self.do("mo_end", JAN, 9000 + MIN, 0)
        self.assertEqual(self.m.k.usd, START + 50000)

    def test_restart_or_power_cut_in_a_talk(self):
        self.do("mo_begin", JAN, 0)
        self.restart()
        self.assertEqual(self.m.k.usd, START)                  # its least, and once
        self.do("mo_end", JAN, 5 * MIN, 0)
        self.do("mo_tick", JAN, 9 * MIN, 0)
        self.assertEqual(self.m.k.usd, START)

    def test_a_torn_file_is_no_count(self):
        f, k = File(), Kept(9, 9)
        self.l.mo_pack(C.byref(f), C.byref(Kept(JAN, 77)))
        self.assertFalse(self.l.mo_unpack(C.byref(k), C.byref(f), C.sizeof(f) - 1))
        f.k.usd = 78
        self.assertFalse(self.l.mo_unpack(C.byref(k), C.byref(f), C.sizeof(f)))
        self.assertEqual((k.month, k.usd), (9, 9))

    def test_a_new_month_starts_at_nothing(self):
        self.do("mo_spend", JAN, CAP)
        self.assertFalse(self.do("mo_ok", JAN, START))
        self.assertTrue(self.do("mo_ok", FEB, START))
        self.assertEqual((self.m.k.month, self.m.k.usd, self.m.dirty), (FEB, 0, True))
        a, b = (self.l.mo_month(int(dt.datetime(*d).timestamp())) for d in ((2026, 1, 31, 23, 59), (2026, 2, 1, 0, 1)))
        self.assertEqual((a, b), (JAN, FEB))                   # by the clock on the wall
        self.do("mo_begin", FEB, 0)                            # over midnight: the rest is the new month's
        self.do("mo_end", FEB + 1, 2 * MIN, 0)
        self.assertEqual((self.m.k.month, self.m.k.usd), (FEB + 1, 100000 - START))

    def test_the_cap(self):
        self.do("mo_spend", JAN, CAP - START)
        self.assertTrue(self.do("mo_ok", JAN, START))
        self.assertFalse(self.do("mo_ok", JAN, DRAW))
        self.do("mo_begin", JAN, 0)
        self.do("mo_end", JAN, 10 * MIN, 0)                    # the one under way runs on, and is counted whole
        self.assertEqual(self.m.k.usd, CAP + 500000 - START)
        self.restart()
        self.assertFalse(self.do("mo_ok", JAN, START))

    def test_no_clock(self):
        self.assertEqual(self.l.mo_month(100), 0)
        self.do("mo_spend", JAN, CAP)
        self.do("mo_begin", 0, 0)
        self.assertTrue(self.do("mo_ok", 0, START))            # not known to be this month: not blocked
        self.restart()
        self.assertEqual((self.m.k.usd, self.m.k.loose), (CAP, START))
        self.do("mo_tick", FEB, 0, 0)
        self.assertEqual((self.m.k.month, self.m.k.usd, self.m.k.loose), (FEB, START, 0))

    def test_carried_on_is_counted_by_one_of_the_two(self):
        self.do("mo_carry", JAN, 0, 7)                         # the Mac's session, its start on the Mac's count
        self.assertEqual(self.m.k.usd, 0)
        self.do("mo_end", JAN, 2 * MIN, 7)
        self.do("mo_tick", JAN, 2 * MIN + 59000, 7)
        self.assertEqual(self.m.k.usd, 0)                      # not decided yet
        self.do("mo_tick", JAN, 3 * MIN, 7)
        self.do("mo_tick", JAN, 9 * MIN, 8)
        self.assertEqual(self.m.k.usd, 100000)                 # the Mac gone: only the part without it, once
        for heard_in_talk in (True, False):                    # it answers again, in the talk or just after: it follows the session itself
            self.m = M()
            self.do("mo_carry", JAN, 0, 7)
            self.do("mo_end", JAN, 2 * MIN, 8 if heard_in_talk else 7)
            self.do("mo_tick", JAN, 2 * MIN + 5000, 8)
            self.do("mo_tick", JAN, 9 * MIN, 8)
            self.assertEqual(self.m.k.usd, 0)
        self.m = M()
        self.do("mo_carry", JAN, 0, 7)
        self.do("mo_end", JAN, MIN, 7)
        self.do("mo_carry", JAN, MIN + 1000, 7)                # another right behind it: the first isn't lost
        self.assertEqual(self.m.k.usd, 50000)


    def test_the_first_days_file_is_read(self):
        k, raw = Kept1(JAN, 77, 5), None
        h = 2166136261
        for b in bytes(k):
            h = (h ^ b) * 16777619 & 0xFFFFFFFF
        raw = (0x484E4F4D ^ 20).to_bytes(4, "little") + h.to_bytes(4, "little") + bytes(k)
        self.assertTrue(self.l.mo_unpack(C.byref(self.m.k), raw, 20))
        self.assertEqual((self.m.k.month, self.m.k.usd, self.m.k.loose, self.m.k.mac, self.m.k.joined), (JAN, 77, 5, 0, 0))
        self.assertFalse(self.l.mo_unpack(C.byref(self.m.k), raw[:-1] + b"\1", 20))

    def test_what_is_said_and_taken(self):
        self.do("mo_spend", JAN, 500)
        self.assertEqual(self.say(JAN), "0.0")                 # not before the Mac said what it has
        self.assertFalse(self.do("mo_heard", JAN, 202602, 9, 9))   # another month's
        self.assertFalse(self.do("mo_heard", JAN, 202601, -1, 0))
        self.assertTrue(self.do("mo_heard", JAN, 202601, 1000, 0))
        self.assertEqual(self.say(JAN), "0.0")                 # nor before that is on the card
        self.do("mo_saved", C.byref(self.m.k))
        self.assertEqual(self.say(JAN), "202601.500")
        self.assertEqual(self.say(0), "0.0")                   # no clock
        self.do("mo_heard", JAN, 202601, 900, 0)
        self.assertEqual(self.m.k.mac, 1000)                   # never down in a month
        self.restart()                                         # the Mac's last sum is kept, for the days it is off
        self.assertEqual(self.m.k.mac, 1000)
        self.assertEqual(self.say(FEB), "0.0")
        self.assertEqual((self.m.k.usd, self.m.k.mac), (0, 0))

    def test_a_card_that_lost_it_has_it_back_once(self):
        self.do("mo_spend", JAN, 300)                          # on a new card, before the Mac is heard
        self.restart()
        self.do("mo_spend", JAN, 40)
        for _ in range(3):
            self.do("mo_heard", JAN, 202601, 0, 5000)
        self.assertEqual(self.m.k.usd, 5340)
        self.restart()
        self.do("mo_heard", JAN, 202601, 0, 5340)
        self.assertEqual(self.m.k.usd, 5340)

    def test_the_cap_is_the_two_together(self):
        self.do("mo_heard", JAN, 202601, CAP - START, 0)
        self.assertTrue(self.do("mo_ok", JAN, START))
        self.do("mo_spend", JAN, 1)
        self.assertFalse(self.do("mo_ok", JAN, START))
        self.assertTrue(self.do("mo_ok", FEB, START))


class Mac:
    """The bridge's side: its ledger's file, its /status and its /batlog (puffs_bridge.py)."""
    def __init__(self, path, clock):
        self.path, self.clock = path, clock
        self.start()

    def start(self):
        self.b = puffs_budget.Daily(path=self.path, now=lambda: self.clock["mac"], log=lambda *_: None, monthly_usd=15)

    def lines(self, usd):
        if not self.b.puffs_own:
            self.b.spend(usd / 1e6)
            return usd
        return 0


class Together(Base):
    """Made-up spending in any order against a plain sum of it: every cent on one count, once."""
    def new(self):
        self.m = M()
        self.clock = {"mac": 0.0, "puffs": 0.0}
        self.mac = Mac(pathlib.Path(tempfile.mkdtemp()) / "use.json", self.clock)
        self.card = File()
        self.l.mo_pack(C.byref(self.card), C.byref(self.m.k))
        self.set(1, 10)

    def set(self, month, day, who=("mac", "puffs")):
        for w in who:
            self.clock[w] = dt.datetime(2026, month, day, 12).timestamp()

    def month(self):
        return self.l.mo_month(int(self.clock["puffs"]))

    def write(self):
        self.l.mo_pack(C.byref(self.card), C.byref(self.m.k))
        self.do("mo_saved", C.byref(self.m.k))

    def power(self):                                           # what was not on the card is gone
        self.m = M()
        self.assertTrue(self.l.mo_unpack(C.byref(self.m.k), C.byref(self.card), C.sizeof(self.card)))

    def meet(self, reached=True, answered=True, old_mac=False):
        said = self.say(self.month())
        if not reached or old_mac:
            return
        oa = self.mac.b.heard(said)
        if answered:
            self.do("mo_heard", self.month(), oa["month"], oa["mac"], oa["puffs"])

    def both(self, puffs, mac):
        for _ in range(3):
            self.meet()
            self.write()
        self.assertEqual((self.m.k.usd, self.m.k.mac), (puffs, mac))
        self.assertAlmostEqual(self.mac.b.spent(), (puffs + mac) / 1e6, 4)

    def test_days_without_the_mac_then_back(self):
        self.new()
        self.mac.b.spend(4)
        self.meet()
        for d in range(11, 15):
            self.set(1, d, ("puffs",))
            self.do("mo_begin", self.month(), 0)
            self.do("mo_end", self.month(), 4 * MIN, 0)
            self.write()
            self.power()
            self.assertEqual(self.m.k.mac, 4000000)
        self.set(1, 15)
        self.both(800000, 4000000)

    def test_days_without_puffs_then_back(self):
        self.new()
        self.do("mo_spend", self.month(), DRAW)
        self.both(DRAW, 0)
        self.mac.b.spend(14.96)
        self.mac.start()                                       # restarted meanwhile: Puffs' sum is in its file
        self.assertAlmostEqual(self.mac.b.spent(), 14.9923, 4)
        self.assertTrue(self.mac.b.has_money("asks"))
        self.assertIsNone(self.mac.b.reserve(0.01))
        self.mac.b.spend(0.01)
        self.assertFalse(self.mac.b.has_money("asks"))         # the sum of the two stops this side
        self.both(DRAW, 14970000)
        self.assertFalse(self.do("mo_ok", self.month(), START))   # and that one

    def test_the_month_turns_on_one_side_first(self):
        for first in ("mac", "puffs"):
            self.new()
            self.mac.b.spend(2)
            self.do("mo_spend", self.month(), 700)
            self.both(700, 2000000)
            self.set(2, 1, (first,))
            for _ in range(3):
                self.meet()                                    # each keeps its own month's, and takes nothing of the other's
            self.assertAlmostEqual(self.mac.b.spent(), 0 if first == "mac" else 2.0007, 4)
            self.assertEqual((self.do("mo_ok", self.month(), 1), self.m.k.usd, self.m.k.mac), (1, 700, 2000000) if first == "mac" else (1, 0, 0))
            self.set(2, 1)
            self.both(0, 0)

    def test_an_answer_lost_and_the_same_said_again(self):
        self.new()
        self.meet()
        self.write()
        self.do("mo_spend", self.month(), 700)
        for _ in range(4):
            self.meet(answered=False)
        self.write()
        self.power()
        self.meet(answered=False)
        self.both(700, 0)

    def test_older_ones_on_either_side(self):
        self.new()
        self.assertEqual(self.mac.lines(DRAW), DRAW)           # an older keychain: from its log lines
        self.assertIsNone(self.mac.b.heard(None))
        self.assertEqual(self.mac.lines(DRAW), DRAW)
        self.do("mo_spend", self.month(), 5000)                # the new one, the bridge an older one: its own count, the Mac's not known
        self.meet(old_mac=True)
        self.assertEqual((self.m.k.usd, self.m.k.mac, self.say(self.month())), (5000, 0, "0.0"))
        self.meet()                                            # both new: from the first word on nothing of its is booked
        self.assertEqual(self.mac.lines(DRAW), 0)
        self.mac.start()
        self.assertEqual(self.mac.lines(DRAW), 0)
        self.both(5000, 2 * DRAW)                              # what was booked stays: the total never goes down
        self.mac.b.heard(None)                                 # the older firmware put back
        self.assertEqual(self.mac.lines(DRAW), DRAW)
        self.assertAlmostEqual(self.mac.b.spent(), (5000 + 3 * DRAW) / 1e6, 4)

    def test_an_older_bridges_file(self):
        self.new()
        self.mac.path.write_text('{"day": "2026-01-10", "used": {}, "month": "2026-01", "usd": 3.5}')
        self.mac.start()
        self.assertEqual((self.mac.b.spent(), self.mac.b.puffs_own), (3.5, False))

    def test_any_order(self):
        for seed in range(1500):
            r = random.Random(seed)
            self.new()
            self.meet()                                        # it counts its own before any of its lines arrive (main.c)
            ours, macs, unsaved, slack = {}, {}, 0, 0
            for step in range(120):
                what = r.choice(("talk", "draw", "search", "mac", "mac", "meet", "meet", "meet", "lost", "deaf", "write", "power", "bridge", "month"))
                pm, mm = self.month(), self.l.mo_month(int(self.clock["mac"]))
                if what in ("talk", "draw", "search"):
                    usd = {"talk": r.randrange(START, 90000), "draw": DRAW, "search": r.randrange(20000, 60000)}[what]
                    self.do("mo_spend", pm, usd)
                    ours[pm] = ours.get(pm, 0) + usd
                    unsaved += usd
                    if what != "talk":
                        self.assertEqual(self.mac.lines(usd), 0)
                elif what == "mac":
                    usd = r.randrange(1, 90000)
                    self.mac.b.spend(usd / 1e6)
                    macs[mm] = macs.get(mm, 0) + usd
                elif what in ("meet", "lost", "deaf"):
                    self.meet(reached=what != "deaf", answered=what == "meet")
                elif what == "write":
                    self.write()
                    unsaved = 0
                elif what == "power":
                    self.power()
                    slack += unsaved                           # at most this is gone, less what the Mac had heard
                    unsaved = 0
                elif what == "bridge":
                    self.mac.start()
                elif step > 60 and pm == mm and r.random() < 0.2 and pm < JAN + 3:
                    side = r.choice(("mac", "puffs"))
                    self.set(pm - JAN + 2, 1, (side,))
                elif pm != mm:
                    self.set(max(pm, mm) - JAN + 1, 1)
            self.set(max(self.month(), self.l.mo_month(int(self.clock["mac"]))) - JAN + 1, 1)
            for _ in range(3):
                self.meet()
                self.write()
            now, tag = self.month(), f"seed {seed}"
            self.assertEqual(self.m.k.mac, macs.get(now, 0), tag)
            self.assertLessEqual(self.m.k.usd, ours.get(now, 0), tag)          # never one twice
            self.assertGreaterEqual(self.m.k.usd, ours.get(now, 0) - slack, tag)
            self.assertAlmostEqual(self.mac.b.spent(), (self.m.k.usd + self.m.k.mac) / 1e6, 3, tag)
            if not slack:
                self.assertEqual(self.m.k.usd, ours.get(now, 0), tag)


class Hooks(unittest.TestCase):
    def test_only_the_sum_goes_to_the_mac(self):
        for f in FW.glob("*.c"):
            self.assertNotIn("kit/used", f.read_text(), f.name)
        s = read("mac_status.c")
        self.assertIn('"%cp=%s", hold || notes ? \'&\' : \'?\', month);', s)
        self.assertIn('month_heard(cJSON_GetObjectItem(root, "oa"));', s)
        self.assertIn("mac_status_checks() && batlog_push_due(", read("main.c"))   # who counts is known before any line is
        lines = "".join(f"2026-01-02 03:04:05 +9s {x}\n" for x in (
            "live by itself: 62 s, closed by OpenAI, hung up", "live carried on: 62 s, closed by OpenAI, hung up", "month count: $1.23 by Puffs itself, $2.34 by the Mac, of $15"))
        for _ in range(2):
            puffs_bridge._drawn_seen.clear()                   # (the bridge restarted)
            self.assertEqual((puffs_bridge.drawing_usd(lines), puffs_bridge.lookup_usd(lines)), (0.0, 0.0))

    def test_the_talk(self):
        s = read("live.c")
        solo = s[s.index("static bool run_solo("):s.index("static bool carry_from_mac(")]
        at = [solo.index(x) for x in ("month_ok(MO_START)", "esp_http_client_open(", "status != 200", "month_talk_begin();", "live_sid_ok(id)", "again = carry_on(", "month_talk_end();")]
        self.assertEqual(at, sorted(at))
        carry = s[s.index("static bool carry_from_mac("):s.index("static bool run_link(")]
        at = [carry.index(x) for x in ("month_talk_carry();", "carry_on(s_sid", "month_talk_end();")]
        self.assertEqual(at, sorted(at))
        self.assertEqual(s.count("month_"), 10)                # (the include, the two clients, and two with "ownway" on) none where a talk goes through the Mac
        self.assertIn("    if (atomic_load(&s_solo)) {   ", s)   # every talk of Puffs' own, whatever the switch says (31 Dec)
        self.assertIn("if (live_own_on() && !carry && month_talk_full()) { why(MO_TALK_FULL);", s)

    def test_the_drawing_and_the_search(self):
        s = read("draw.c")
        one = s[s.index("static void draw_one("):]
        at = [one.index(x) for x in ("kept_take(seq)", "month_ok(MO_DRAW)", "ask(seq, s_key", "if (o == DRAW_OK && !ed) month_spend(MO_DRAW);")]
        self.assertEqual(at, sorted(at))                       # one already paid for is never refused
        self.assertIn("MO_CHANGE_OF(s_use.text_in, s_use.image_in, s_use.out) : MO_CHANGE", s[s.index("static void paid("):s.index("static void tail_read(")])
        self.assertIn("rd_paid(k, now, usd);\n            month_spend(usd);", read("ready_place.c"))

    def test_every_request_to_openai_has_its_count(self):
        """A new one has to be added here, with who counts it."""
        uses = {}
        for f in sorted(FW.glob("*.c")):
            n = len(re.findall(r"= live_openai_(?:post|step)\(|= openai_client(?:_as)?\(", f.read_text()))
            if n:
                uses[f.name] = n
        self.assertEqual(uses, {"draw.c": 1, "house_notes.c": 1, "live.c": 3, "nest.c": 1, "ready_place.c": 1, "sonos_find.c": 2})   # live.c: the hang-up, and the session's two ways
        for f, n in (("nest.c", 1), ("house_notes.c", 1), ("sonos_find.c", 2)):
            self.assertEqual(read(f).count("month_asked("), n, f)
        live = read("live.c")
        self.assertIn("return month_ok(MO_ASK) ? openai_client(", live)        # at the limit no client, as with no way to OpenAI
        self.assertIn("return month_ok(MO_SEARCH) ? openai_client_as(", live)
        self.assertIn("RD_USD_MOST  50000", read("ready_logic.h"))
        for line in ("nest: OpenAI looked: 200, person, 900 ms", "camera notes: asked after the call, 200, 1 changed, in 900 ms",
                     "sonos find: 0; asked 200 in 900 ms (9 B), check 0, started 200 (0); 2000 ms"):   # the Mac books none of them
            self.assertEqual(puffs_bridge.drawing_usd(f"2026-01-02 03:04:05 +9s {line}\n") + puffs_bridge.lookup_usd(f"2026-01-02 03:04:05 +9s {line}\n"), 0)

    def test_the_card_is_never_written_as_a_talk_starts(self):
        s = read("month_count.c")
        tick = s[s.index("void month_tick("):]
        self.assertLess(tick.index("live_state() == LIVE_CONNECTING) return;"), tick.index("fopen("))
        self.assertIn("t - s_m.began < SETTLED_MS", tick)
        self.assertEqual(s.count('"wb"'), 1)
        self.assertNotIn("nvs_", s)
        self.assertIn("month_tick();", read("live_kit.c")[read("live_kit.c").index("static void kit_task("):])
        m = read("main.c")
        self.assertLess(m.index("month_init();"), m.index("live_kit_start();"))


if __name__ == "__main__":
    unittest.main()
