"""One place looked up while the first answer is being said (31 Dec). OpenAI, the calendar and the map are stand-ins;
every name is made up."""
import datetime as dt
import json
import sys
import threading
import time
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_ahead  # noqa: E402
import puffs_live as live  # noqa: E402
import puffs_live_memory as mem  # noqa: E402
import puffs_notice  # noqa: E402
import puffs_place  # noqa: E402

NOW = dt.datetime(2026, 1, 5, 14, 0)
SHOW = "Mon 2026-01-05 13:00-15:30  Puppet show for Kim (Family)"
CFG = {"voice_personal": True, "voice_private": True}
PLACE = {"name": "Blue Teapot", "address": "1 Sample St, Exampleton", "hours": "Open till 8 PM", "reasons": ["five minutes away", "good for children"]}


def words(text):
    return {"type": "message", "content": [{"type": "output_text", "text": text}]}


def call(tool, **args):
    return {"type": "function_call", "name": tool, "arguments": json.dumps(args), "call_id": "c"}


class Ledger:
    monthly_usd = 15.0

    def __init__(self, spent=0.0):
        self.usd = spent

    def spent(self):
        return self.usd

    def spend(self, usd):
        self.usd += usd


class Tools:
    def __init__(self, events=SHOW, places=None):
        self.events, self.places, self.ran, self.place_card, self.cards = events, places, [], None, []

    def definitions(self):
        return [{"name": n, "description": "", "input_schema": {}} for n in ("calendar", "show_place", "list_add")]

    def lists_for_brain(self):
        return ""

    def memories(self):
        return []

    def run(self, name, args):
        self.ran.append(name)
        if name == "calendar":
            return self.events, False
        if name == "show_place":
            self.place_card, said, bad = self.places.show(args)
            return said, bad
        return "Done.", False


class AheadTest(unittest.TestCase):
    def setUp(self):
        home = mock.patch.object(puffs_ahead.puffs_forecast, "location", lambda: {"city": "Exampleton"})
        home.start()
        self.addCleanup(home.stop)
        self.bodies, self.front, self.maps, self.cards, self.notes = [], [], [], [], []
        self.gate = threading.Event()        # what the background search waits for
        self.gate.set()
        self.outing, self.work, self.found = True, False, PLACE

    def back(self, key, body):               # the background's own requests
        self.bodies.append(body)
        usage = {"output_tokens": 1000}      # a cent
        if body["instructions"] == puffs_ahead.PICK:
            return {"status": "completed", "usage": usage, "output": [words(json.dumps(
                {"outing": self.outing, "work": self.work, "area": "", "from": "15:30"}))]}
        self.gate.wait(5)
        if isinstance(self.found, Exception):
            raise self.found
        return {"status": "completed", "usage": usage, "output": [{"type": "web_search_call"}, words(json.dumps(self.found))]}

    def make(self, events=SHOW, spent=0.0, script=()):
        """(lookup, ahead, tools): the real lookup code and CallTools, GPT's answers in script."""
        places = puffs_place.Places({}, log=lambda *a: None, run_app=lambda ask: self.maps.append(ask) or {"ok": True})
        self.tools, self.ledger, script = Tools(events, places), Ledger(spent), list(script)
        ahead = puffs_ahead.Ahead("k", self.ledger, places, post=self.back, log=lambda *a: None, now=lambda: NOW)
        ahead.note = self.notes.append

        def post(key, body):
            self.front.append(json.loads(json.dumps(body)))
            return {"status": "completed", "output": script.pop(0), "usage": {}}
        ct = mem.CallTools(self.tools, mem.About({}, ""), CFG, lambda **k: self.cards.append(k))
        return live.gpt_lookup(CFG, "k", tools=ct, post=post, ahead=ahead), ahead

    FIRST = ([call("calendar", days=1)], [words("The puppet show, till half past three.")])

    def searches(self):
        return [b for b in self.bodies if b.get("tools")]

    def test_the_first_answer_waits_for_nothing_and_shows_nothing(self):
        self.gate.clear()
        look, ahead = self.make(script=self.FIRST)
        said, _ = look("Person: What's left today?")
        self.assertEqual(said, "The puppet show, till half past three.")
        self.assertTrue(ahead.running())
        self.assertIn("without searching", json.dumps(self.front[1]["input"]))
        self.gate.set()
        self.assertTrue(ahead.done.wait(5))
        for _ in range(100):                 # its map, made unseen
            if self.maps:
                break
            time.sleep(0.01)
        self.assertEqual((len(self.maps), self.cards, self.tools.ran), (1, [], ["calendar"]))

    def test_the_next_answer_uses_it_with_no_second_search_and_one_request(self):
        look, ahead = self.make(script=self.FIRST + (
            [words("Blue Teapot is five minutes away."), call("show_place", name="Blue Teapot", address="1 Sample St")],))
        look("Person: What's left today?")
        ahead.done.wait(5)
        said, _ = look("Person: What's left today?\nPuffs: The puppet show.\nPerson: We should go out after.")
        self.assertEqual(said, "Blue Teapot is five minutes away.")
        self.assertIn("Blue Teapot", self.front[2]["input"][0]["content"])
        self.assertEqual((len(self.front), len(self.searches()), len(self.maps)), (3, 1, 1))
        self.assertEqual([list(c) for c in self.cards], [["card"]])         # only now
        self.assertEqual(self.cards[0]["card"]["name"], "Blue Teapot")

    def test_an_errand_beside_the_day_takes_the_same_way(self):
        """"I need to ... What's my afternoon look like?": the event's times are there, and nothing waits."""
        self.gate.clear()
        look, ahead = self.make(script=self.FIRST)
        look("Person: I need to post a parcel. What's my afternoon look like?")
        self.assertTrue(ahead.running())     # answered with the search still going
        self.gate.set()
        ahead.done.wait(5)
        self.assertEqual((self.tools.ran, len(self.searches())), (["calendar"], 1))
        self.assertIn("13:00-15:30", json.dumps(self.front[1]["input"]))

    def test_the_last_day_is_noticed_then_like_what_gets_the_place(self):
        """31 Dec: notice first, then recommend. Nothing in the title says outing."""
        self.outing = False
        fact = ('\n"Knot tying": today is the last one. It was also on Tuesday, Wednesday and Thursday, and the calendar has none '
                'in the next 14 days.')
        look, ahead = self.make("Mon 2026-01-05 13:00-15:30  Knot tying (Home)" + puffs_notice.HEAD + fact, script=(
            [call("calendar", days=1)], [words("Go before one. It's the last day of knot tying, so how about something special after?")],
            [words("Blue Teapot. It's five minutes away."), call("show_place", name="Blue Teapot", address="1 Sample St")]))
        ahead.past = lambda: {"knot tying": {"days": set(), "area": "Sampleville, XY 00000"}}
        look("Person: I need to post a parcel. What's my afternoon look like?")
        self.assertNotIn("Sampleville", json.dumps(self.front) + json.dumps(self.bodies[0]))
        self.assertIn("is the last one", json.dumps(self.front[1]["input"]))
        ahead.done.wait(5)
        said, _ = look("Person: I need to post a parcel. What's my afternoon look like?\nPuffs: How about something special after?\n"
                       "Person: Ooh, like what?")
        self.assertEqual((said, len(self.searches()), len(self.front)), ("Blue Teapot. It's five minutes away.", 1, 3))
        self.assertIn("like what?", self.front[2]["input"][0]["content"])
        self.assertEqual(self.cards[0]["card"]["name"], "Blue Teapot")
        sent = json.dumps(self.searches()[0])
        self.assertIn("small celebration", sent)
        self.assertIn("Sampleville, XY 00000", sent)
        self.assertNotIn("Knot", sent)

    def test_like_what_cannot_search_again_while_the_place_is_ready(self):
        """Practice, 31 Dec: the place was there, and the answer to the second line searched again (3.8 s)."""
        web = lambda b: any(t.get("type") == "web_search" for t in b["tools"])  # noqa: E731
        show = [words("Blue Teapot."), call("show_place", name="Blue Teapot", address="1 Sample St")]
        look, ahead = self.make(script=self.FIRST + (show, [words("Red Kite, then.")]))
        look("Person: What's left today?")
        ahead.done.wait(5)
        look("Person: What's left today?\nPuffs: The show. Something special after?\nPerson: Ooh, like what?")
        self.assertFalse(web(self.front[2]))
        look("Puffs: Blue Teapot.\nPerson: Yeah, tell me more")   # its card is up: as usual again
        self.assertTrue(web(self.front[3]))

    def test_anything_else_may_still_search(self):
        import puffs_ahead as pa
        offer = "Person: x\nPuffs: Something special after?\nPerson: "
        for said in ("Like what?", "Ooh, like what?", "Where?", "Tell me more", "Yes please", "What do you have in mind?", "Oh yeah? Like what?"):
            self.assertTrue(pa.asks_for_it(offer + said), said)
        for said in ("Somewhere else", "Like what we did last year", "No", "Yes, but somewhere closer", "What's the news?",
                     "Where is the library?", "Tell me a joke"):
            self.assertFalse(pa.asks_for_it(offer + said), said)
        self.assertFalse(pa.asks_for_it("Person: Like what?"))

    def test_the_last_day_of_a_job_isnt_an_outing(self):
        self.outing, self.work = False, True
        look, ahead = self.make(SHOW + puffs_notice.HEAD + '\n"X": today is the last one.', script=self.FIRST)
        look("Person: What's left today?")
        ahead.done.wait(5)
        self.assertEqual(self.searches(), [])

    def test_one_still_running_is_waited_for(self):
        self.gate.clear()
        look, ahead = self.make(script=self.FIRST + (
            [call("place_ahead")], [words("Blue Teapot it is."), call("show_place", name="Blue Teapot", address="x")]))
        look("Person: What's left today?")
        threading.Timer(0.2, self.gate.set).start()
        said, _ = look("Person: We should go out after.")
        self.assertIn("place_ahead", [t.get("name") for t in self.front[2]["tools"]])
        self.assertIn("Blue Teapot", json.dumps(self.front[3]["input"]))
        self.assertEqual((said, len(self.searches())), ("Blue Teapot it is.", 1))

    def test_it_starts_once_and_only_with_an_outing(self):
        look, ahead = self.make(script=self.FIRST + self.FIRST)
        look("Person: What's left today?")
        ahead.done.wait(5)
        look("Person: And again?")
        self.assertEqual((len(self.bodies), len(self.searches())), (2, 1))
        self.bodies.clear()
        self.outing = False                  # a work day: asked about, never searched
        look, ahead = self.make("Mon 2026-01-05 15:00-16:00  Budget call (Work)", script=self.FIRST)
        look("Person: What's left today?")
        ahead.done.wait(5)
        self.assertEqual((len(self.bodies), self.searches(), ahead.fact()), (1, [], ""))
        self.bodies.clear()
        for events in ("No events.", "Mon 2026-01-05 09:00-10:00  Puppet show (Family)", "Tue 2026-01-06 09:00-10:00  Puppet show (Family)"):
            look, ahead = self.make(events, script=self.FIRST)
            look("Person: What's left today?")
            self.assertFalse(ahead.started, events)

    def test_the_search_never_gets_the_event(self):
        look, ahead = self.make(script=self.FIRST)
        look("Person: What's left today?")
        ahead.done.wait(5)
        sent = json.dumps(self.searches()[0])
        self.assertIn("Exampleton", sent)
        self.assertIn("15:30", sent)
        for private in ("Puppet", "Kim", "Family)"):
            self.assertNotIn(private, sent)

    def test_a_hang_up_drops_it_and_its_cost_still_counts(self):
        self.gate.clear()
        look, ahead = self.make(script=self.FIRST)
        look("Person: What's left today?")
        for _ in range(200):
            if self.searches():
                break
            time.sleep(0.01)
        ahead.alive = lambda: False
        self.gate.set()
        ahead.done.wait(5)
        self.assertEqual((ahead.place, ahead.fact(), self.maps), (None, "", []))
        self.assertAlmostEqual(self.ledger.usd, 0.01 + 0.01 + live.GPT_SEARCH_USD)
        self.assertEqual(self.notes[0]["tools"], ["ahead", "web_search"])
        self.assertAlmostEqual(self.notes[0]["usd"], 0.03)

    def test_a_failure_is_silent_and_the_next_lookup_searches_itself(self):
        self.found = OSError("down")
        look, ahead = self.make(script=self.FIRST + ([words("I found one myself.")],))
        look("Person: What's left today?")
        self.assertTrue(ahead.done.wait(5))
        self.assertEqual(ahead.wait(), puffs_ahead.NOTHING)
        said, _ = look("Person: We should go out after.")
        self.assertEqual(said, "I found one myself.")
        self.assertNotIn("already looked up for after", self.front[2]["input"][0]["content"])
        self.assertIn({"type": "web_search"}, self.front[2]["tools"])

    def test_near_the_months_limit_it_doesnt_start(self):
        look, ahead = self.make(spent=14.9, script=self.FIRST)
        look("Person: What's left today?")
        self.assertEqual((ahead.started, self.bodies), (False, []))

    def test_a_real_call_has_one_and_a_hang_up_reaches_it(self):
        import puffs_live_link as link
        got = {}

        def lookup_for(cfg, key, facts, tools, ahead=None):
            got["ahead"] = ahead
            return lambda talk: ("", 0.0)
        with mock.patch.object(live, "lookup_for", lookup_for), mock.patch.object(live, "key", lambda: "k"), \
                mock.patch.object(live, "ledger", lambda cfg, log: Ledger()), mock.patch.object(live, "voice", lambda v=None: "marin"):
            made = link.start({**CFG, "live_voice": True}, Tools(), None, log=lambda *a: None)
            s = made.make_session(lambda *a: None, lambda *a, **k: None, "marin", "")
            self.assertTrue(got["ahead"].alive())
            got["ahead"].note({"usd": 0.03})
            self.assertEqual(s.stats["lookups"], [{"usd": 0.03}])
            s.ending = True
            self.assertFalse(got["ahead"].alive())
            made = link.start({"live_voice": True}, Tools(), None, log=lambda *a: None)     # no yes to the calendar: none
            made.make_session(lambda *a: None, lambda *a, **k: None, "marin", "")
            self.assertIsNone(got["ahead"])

    def test_nothing_is_saved_after_it(self):
        look, ahead = self.make(script=self.FIRST + ([call("list_add", list="x", item="y")], [words("ok")]))
        look("Person: What's left today?")
        ahead.done.wait(5)
        look("Person: Add it to my list.")
        self.assertNotIn("list_add", self.tools.ran)


LAST = "\"Knot tying\": today is the last one. It was also on Tuesday, Wednesday and Thursday, and the calendar has none in the next 14 days."
FULL = {**PLACE, "until": "20:00", "good": "cinnamon buns"}


def row(title="Knot tying", day="2026-01-08", a="13:00", b="15:30"):
    return f"{day}T{a}:00\t{day}T{b}:00\t0\tHome\t{title}"


def before(title="Knot tying", area="Sampleville, XY 00000"):
    return {puffs_notice.key(title): {"days": {dt.date(2026, 1, d) for d in (5, 6, 7, 8)}, "area": area}}


class CardAfterWordsTest(unittest.TestCase):
    """31 Dec: the card stood where Puffs' words should have been."""

    def setUp(self):
        import types
        self.s = types.SimpleNamespace(lock=threading.Lock(), said=[["you", "What's on?"], ["puffs", "Good idea. "]], ending=False, carried=False,
                                       looking=1, done=threading.Event())
        self.got = []
        for k, v in (("QUIET_S", 0.2), ("UNNAMED_S", 0.3), ("DONE_S", 0.02), ("GAP_S", 0.01), ("STEP_S", 0.005)):
            p = mock.patch.object(puffs_ahead.AfterWords, k, v)
            p.start()
            self.addCleanup(p.stop)
        self.after = puffs_ahead.AfterWords(self.s, lambda c: self.got.append(c["name"]), self.got.append, answer=lambda: self.answer)
        self.answer = ""
        self.card = {"place": 1, "name": "Blue Teapot"}

    def say(self, who, words):
        with self.s.lock:
            if self.s.said[-1][0] == who:
                self.s.said[-1][1] += words
            else:
                self.s.said.append([who, words])

    def wait(self, s=0.15):
        import time
        time.sleep(s)
        return self.got

    def test_it_comes_after_the_words_and_under_a_line(self):
        self.after(self.card)
        self.assertEqual(self.wait(0.25), [])               # still looking
        self.s.looking = 0
        self.assertEqual(self.wait(0.25), [])               # nothing of the answer said yet
        self.say("puffs", "Knot tying till 3:30. ")
        self.assertEqual(self.wait(0.1), [])
        self.say("puffs", "Blue Teapot after?")
        self.assertEqual(self.wait(0.04), [])               # maybe not done talking
        self.assertEqual(self.wait(0.25), [puffs_ahead.AfterWords.LINE, "Blue Teapot"])
        self.after(self.card)                               # "like what?": it is up already
        self.say("you", "Like what?")
        self.say("puffs", "Blue Teapot has buns.")
        self.assertEqual(len(self.wait(0.3)), 2)

    def test_they_speak_first_and_it_comes_at_once(self):
        """31 Dec: the map card was gone again: they answered in the quiet it waited for."""
        self.after(self.card)
        self.s.looking = 0
        self.say("puffs", "Blue Teapot after? ")
        self.wait(0.05)
        self.s.looking = 1                                  # and what they say is being looked up
        self.say("you", "Great idea")
        self.assertEqual(self.wait(0.05), ["Blue Teapot"])
        self.s.looking = 0
        self.say("puffs", "Have fun!")
        self.assertEqual(self.wait(0.4), ["Blue Teapot"])

    def test_the_answers_last_words_bring_it_without_the_wait(self):
        self.answer = "Knot tying till 3:30. Blue Teapot after? It's close by."
        self.after(self.card)
        self.s.looking = 0
        self.say("puffs", "How about Blue Teapot after?")
        self.assertEqual(self.wait(0.06), [])               # the reason is still to come
        self.say("puffs", " It's close by")
        self.assertEqual(self.wait(0.08), [])               # its full stop comes by itself
        self.say("puffs", ".")
        self.assertEqual(self.wait(0.12), [puffs_ahead.AfterWords.LINE, "Blue Teapot"])

    def test_a_name_never_said_still_gets_its_card_once_the_answer_is_over(self):
        self.after(self.card)
        self.s.looking = 0
        self.say("puffs", "There's a place close by.")
        self.assertEqual(self.wait(0.12), [])
        self.assertEqual(self.wait(0.3)[-1:], ["Blue Teapot"])

    def test_a_talk_that_ends_first_shows_none(self):
        self.after(self.card)
        self.s.looking = 0
        self.say("puffs", "Blue Tea")
        self.s.ending = True
        self.assertEqual(self.wait(0.4), [])


class ReadyTest(AheadTest):
    """31 Dec: suggest one spot and say exactly where. Looked up before the talk."""
    for _n in [n for n in dir(AheadTest) if n.startswith("test_")]:
        locals()[_n] = None                  # (only its stand-ins)
    del _n

    def setUp(self):
        super().setUp()
        import tempfile
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.file, self.clock, self.said = Path(self.dir.name) / "a.json", [dt.datetime(2026, 1, 8, 9, 0)], []
        self.found = FULL

    def ready(self, spent=0.0, drive=12, rows=None, past=None):
        self.led = Ledger(spent)
        self.shop = puffs_place.Places({"home_address": "x"}, log=lambda *a: None, cache=Path(self.dir.name),
                                       run_app=lambda ask: self.maps.append(ask) or {"ok": True, "drive_min": drive})
        r = puffs_ahead.Ready(lambda: "k", self.led, lambda: self.shop, post=self.back, log=self.said.append, now=lambda: self.clock[0], file=self.file)
        r.consider([row()] if rows is None else rows, before() if past is None else past)
        self.assertTrue(r.done.wait(5))
        return r

    def talk(self, r, *script):
        look, ahead = self.make("Thu 2026-01-08 13:00-15:30  Knot tying (Home)" + puffs_notice.HEAD + "\n" + LAST, script=script)
        self.tools.places, ahead.ready, ahead.now = self.shop, r, lambda: self.clock[0]
        return look, ahead

    def test_ready_before_the_talk_with_only_a_town_a_day_and_a_time(self):
        r = self.ready()
        self.assertEqual(r.place(), {**PLACE, "good": "cinnamon buns", "drive": "12 min drive from home", "when": "today"})
        sent = json.dumps(self.bodies)
        self.assertEqual(len(self.bodies), 1)
        for has in ("Sampleville, XY 00000", "Thursday 08 January 2026 from 15:30", "for a family with children, for", "small celebration"):
            self.assertIn(has, sent)
        self.assertNotIn("Knot", sent)
        self.assertEqual(len(self.maps), 1)
        self.assertRegex(self.said[-1], r"^place ahead: 1 ready, hours confirmed yes, map no, \$0\.0\d\d$")
        self.assertNotIn("Teapot", " ".join(self.said))
        self.assertNotIn("Knot", self.file.read_text())
        self.assertEqual(self.file.stat().st_mode & 0o777, 0o600)

    def test_the_kind_of_place_fits_the_plan_and_only_the_kind_is_sent(self):
        self.enterContext(mock.patch.object(puffs_ahead.puffs_plan, "NEW_WORDS", True))     # (held for now: tests/host/test_plan_kinds.py)
        for title, who, kids in (("Zebra day camp", "a family with children", True), ("Zebra date night", "two grown-ups", False), ("Zebra book club", "a small group of friends", False),
                                 ("Zebra conference", "a few people from work", False), ("Zebra knots", "a few people", False)):
            self.bodies.clear()
            self.file.unlink(missing_ok=True)
            r = self.ready(rows=[row(title)], past=before(title))
            self.assertIn(f", for {who}, for a small celebration", self.bodies[0]["input"])
            self.assertNotRegex(json.dumps(self.bodies), "(?i)zebra|camp|date night|book club|conference|knots")
            self.assertEqual("good for children" in r.place()["reasons"], kids, title)

    def test_today_the_finished_request_says_only_children_and_a_small_celebration(self):
        self.assertFalse(puffs_ahead.puffs_plan.NEW_WORDS)
        for title, kids in (("Zebra day camp", True), ("Zebra date night", False), ("Zebra book club", False), ("Zebra conference", False), ("Zebra knots", True)):
            self.bodies.clear()
            self.file.unlink(missing_ok=True)
            self.ready(rows=[row(title)], past=before(title, "00000"))
            self.assertRegex(self.bodies[0]["input"], r"^One place in or near ZIP code 00000( \(home is Exampleton\))?" + (", for a family with children" if kids else "") +
                             r", for a small celebration, open on [A-Z][a-z]+ \d\d January 2026 from \d\d:\d\d for at least two hours more, the nearer the better\. "
                             r"Only one whose hours that day you confirmed\.$")
            self.assertNotRegex(json.dumps(self.bodies), "(?i)zebra|camp|date night|book club|conference|knots|grown-?up|friends|couple|from work")

    def test_the_first_answer_has_the_place_and_its_card_in_two_requests(self):
        r = self.ready()
        look, ahead = self.talk(r, [call("calendar", days=1)], [words("Go at noon. It's the last knot tying! Blue Teapot after? The map's up.")],
                                [words("They're known for cinnamon buns.")])
        said, _ = look("Person: I need to post a parcel. What's my afternoon look like?")
        self.assertIn("Blue Teapot", said)
        self.assertEqual((len(self.front), len(self.bodies), len(self.maps)), (2, 1, 1))      # no search and no map in the talk
        self.assertEqual([c["card"]["name"] for c in self.cards], ["Blue Teapot"])
        told = json.dumps(self.front[1]["input"])
        self.assertIn("End your answer on this place", told)
        self.assertIn("only one of its reasons", told)
        self.assertIn("stays within 40 words", told)
        look("Person: x\nPuffs: Blue Teapot after?\nPerson: Ooh, like what?")                  # reused: more of it, one card
        self.assertNotIn("web_search", json.dumps(self.front[2]["tools"]))
        self.assertIn("cinnamon buns", self.front[2]["input"][0]["content"])
        self.assertEqual((len(self.front), len(self.bodies), len(self.cards)), (3, 1, 1))

    def test_an_answer_about_the_day_that_leaves_the_place_out_gets_it(self):
        """Practice, 31 Dec: a loose idea at the end, and no place."""
        for asked in ("I need to post a parcel. What's my afternoon look like?", "What's left today?", "How\u2019s my day?", "What's on tonight?"):
            self.cards.clear()
            look, ahead = self.talk(self.ready(), [call("calendar", days=1)], [words("Knot tying till 3:30. It's the last one, so do something nice.")])
            said, _ = look("Person: " + asked)
            self.assertTrue(said.endswith("something nice. How about Blue Teapot after? " + PLACE["reasons"][0].capitalize() + "."), said)
            self.assertEqual([c["card"]["name"] for c in self.cards], ["Blue Teapot"])
            self.assertTrue(ahead.shown)
        long = ["A quick walk to the post fits now.", *[f"Then thing number {n} runs from one until two." for n in range(6)], "It's the last knot tying."]
        look, ahead = self.talk(self.ready(), [call("calendar", days=1)], [words(" ".join(long))])     # a list of the day
        said, _ = look("Person: What's my afternoon look like?")
        self.assertLessEqual(len(said.split()), 40)
        self.assertTrue(said.startswith(long[0]) and long[-1] + " How about Blue Teapot after?" in said, said)
        look, ahead = self.talk(self.ready(), [call("calendar", days=1)], [words("The last one! Blue Teapot after?")])
        self.assertEqual(look("Person: What's my afternoon look like?")[0], "The last one! Blue Teapot after?")       # there already
        self.assertIn("never on a looser idea", self.front[-1]["input"][-1]["output"])

    def test_one_card_when_the_model_shows_it_itself_and_a_line_in_the_log(self):
        import contextlib
        import io
        show = {"name": PLACE["name"], "address": PLACE["address"], "hours": PLACE["hours"], "lat": 0, "lon": 0, "chips": []}
        both, alone, forgot = [call("show_place", **show), words("The last one! Blue Teapot after?")], [call("show_place", **show)], [words("The last one! Go somewhere nice?")]
        for rest, line in (([both], None), ([alone, [words("The last one! Blue Teapot after?")]], "named: yes, card: yes"), ([forgot], "named: yes (added), card: yes")):
            self.cards.clear()
            look, ahead = self.talk(self.ready(), [call("calendar", days=1)], *rest)
            with contextlib.redirect_stdout(io.StringIO()) as out:
                said, _ = look("Person: What's my afternoon look like?")
            self.assertIn("Blue Teapot after?", said)
            self.assertEqual(said.count("Blue Teapot"), 1)
            self.assertEqual(len(self.cards), 1)
            if line:
                self.assertIn("place given with the calendar: yes, " + line, out.getvalue())
            self.assertNotIn("Teapot", out.getvalue())

    def test_a_question_about_one_thing_is_left_alone(self):
        look, ahead = self.talk(self.ready(), [call("calendar", days=1)], [words("At one.")])
        self.assertEqual(look("Person: When does knot tying start?")[0], "At one.")
        self.assertEqual(self.cards, [])

    def test_its_card_comes_when_it_is_named_the_way_people_say_it(self):
        """31 Dec: the first answer came without its card."""
        for name, said, yes in (("The Blue Teapot Sampleton", "How about The Blue Teapot in Sampleton after?", True),
                                ("The Blue Teapot Sampleton", "Blue Teapot's close by!", True), ("Zuzu's Ice Cream", "Zuzu\u2019s Ice Cream after?", True),
                                ("The Blue Teapot Sampleton", "A blue sky and a teapot in Sampleton.", False), ("Pizza House Sampleton", "Get pizza at the house.", False),
                                ("The Coffee House Sampleton", "Any coffee house will do.", False), ("Blimpo", "Blimpo after?", True)):
            self.assertEqual(puffs_ahead._says(said, {"name": name}), yes, (name, said))
        self.found = {**FULL, "name": "The Blue Teapot Sampleton"}
        look, ahead = self.talk(self.ready(), [call("calendar", days=1)], [words("The last one! How about The Blue Teapot in Sampleton after?")])
        look("Person: What's my afternoon look like?")
        self.assertEqual([c["card"]["name"] for c in self.cards], ["The Blue Teapot Sampleton"])
        self.assertTrue(ahead.is_it("The Blue Teapot"))

    def test_no_card_when_the_answer_leaves_the_place_out(self):
        look, ahead = self.talk(self.ready(), [call("calendar", days=1)], [words("At noon.")])
        look("Person: When's knot tying?")
        self.assertEqual(self.cards, [])
        self.assertFalse(ahead.shown)

    def test_nothing_confirmed_open_keeps_no_place(self):
        for found in ({"name": ""}, {**FULL, "hours": ""}, {**FULL, "until": ""}, {**FULL, "until": "16:00"}):
            self.found = found
            self.file.unlink(missing_ok=True)
            self.bodies.clear()
            r = self.ready()
            self.assertIsNone(r.place(), found)
            self.assertIn("0 ready, hours confirmed no", self.said[-1])
            r.consider([row()], before())
            self.assertTrue(r.done.wait(5))
            self.assertEqual(len(self.bodies), 1)      # not asked again

    def test_no_web_links_on_the_card_or_in_what_is_said(self):
        """31 Dec: "Open 3-6 PM. ([site.com]" was on its way to the card."""
        site = "([sample.com](https://www.sample.com/a/b-c?utm=1))"
        self.found = {**FULL, "hours": f"Open till 8 PM. {site}", "reasons": [f"Drinks for grown-ups {site}", "Close by (five minutes)"],
                      "good": f"cinnamon buns https://sample.com/x"}
        got = self.ready().place()
        self.assertEqual((got["hours"], got["reasons"], got["good"]), ("Open till 8 PM.", ["Drinks for grown-ups", "Close by (five minutes)"], "cinnamon buns"))
        self.assertNotRegex(json.dumps(got) + self.file.read_text(), r"http|sample\.com|\[s")
        self.assertEqual(puffs_ahead._words("one two three", 9), "one two")

    def test_somewhere_to_walk_into_and_open_two_hours_more(self):
        self.ready()
        self.assertIn("Never a one-off event, a party", self.bodies[0]["instructions"])
        self.file.unlink()
        for bad in ({"until": "16:45"}, {"name": "Town Hall New Year's Party"}):
            self.found = {**FULL, **bad}
            self.assertIsNone(self.ready().place(), bad)
            self.file.unlink()

    def test_a_zip_code_is_never_a_reason_also_for_one_already_kept(self):
        self.found = {**FULL, "reasons": ["In ZIP code 00000", "Kids menu"]}
        r = self.ready(rows=[row("Day camp")], past=before("Day camp"))
        self.assertEqual((r.place()["reasons"], r.place()["near"]), (["Kids menu"], "close to where that event is"))
        kept = json.loads(self.file.read_text())         # as the version before kept it
        kept["place"].pop("near")
        kept["place"]["reasons"] = ["In ZIP code 00000", "Kids menu"]
        self.file.write_text(json.dumps(kept))
        got = self.ready(rows=[row("Day camp")], past=before("Day camp")).place()
        self.assertEqual((got["reasons"], got["near"], got["drive"]), (["Kids menu"], "close to where that event is", "12 min drive from home"))
        self.assertEqual(len(self.bodies), 1)            # not looked up again
        self.assertNotIn("00000", json.dumps(got))
        far = puffs_ahead._place({**FULL, "reasons": ["In 00002", "Area code 555", "Quiet"]}, "Sampleville, XY 00000")
        self.assertEqual((far["reasons"], "near" in far), (["Quiet"], False))

    def test_a_place_kept_under_older_rules_is_looked_up_again(self):
        self.ready()
        with mock.patch.object(puffs_ahead, "RULES", puffs_ahead.RULES + 1):
            self.assertTrue(self.ready().place())
        self.assertEqual(len(self.bodies), 2)

    def test_one_picture_keeps_one_map_id_over_a_restart(self):
        """Two ids of one map on screen flashed, as the keychain holds one (31 Dec)."""
        shop = puffs_place.Places({}, log=lambda *a: None, cache=Path(self.dir.name))
        shop._keep("p0123456789", [b"jpeg-1", b"full"])                  # made before ids came from the picture
        again = puffs_place.Places({}, log=lambda *a: None, cache=Path(self.dir.name))
        self.assertEqual(again._known(b"jpeg-1"), "p0123456789")
        self.assertEqual(again._known(b"jpeg-2"), "")
        self.assertEqual(puffs_place.map_id(b"jpeg-2"), puffs_place.map_id(b"jpeg-2"))
        self.assertRegex(puffs_place.map_id(b"jpeg-2"), puffs_place.ID_RE)

    def test_handed_to_puffs_so_nobody_pays_twice(self):
        r = self.ready()
        code, body = r.handover()
        got = json.loads(body)
        self.assertEqual((code, got["day"], got["from"], got["place"]["name"], got["place"]["until"]), (200, "2026-01-08", "15:30", "Blue Teapot", FULL["until"]))
        self.assertNotIn("Knot", body.decode())
        self.assertNotIn("drive", got["place"])              # Puffs asks for its own, for its own map
        r.done.clear()
        self.assertEqual(r.handover(), (204, b""))           # still looking
        self.file.unlink()
        self.found = {"name": ""}
        self.assertEqual(json.loads(self.ready().handover()[1]), {"day": "2026-01-08", "from": "15:30", "none": True})
        self.assertEqual(self.ready(rows=[]).handover(), (204, b""))

    def test_past_midnight_is_open(self):
        self.found = {**FULL, "until": "01:00"}
        self.assertTrue(self.ready().place())

    def test_once_per_event_also_over_a_restart_and_again_when_it_moves(self):
        self.ready().consider([row()], before())
        r = self.ready()                               # the bridge restarted
        self.assertEqual(len(self.bodies), 1)
        self.assertTrue(r.place())
        self.assertIn("$0.000, from before", self.said[-1])
        r.consider([row(b="16:30")], before())
        self.assertTrue(r.done.wait(5))
        self.assertEqual(len(self.bodies), 2)
        r.consider([], before())                       # called off
        self.assertIsNone(r.place())

    def test_a_failure_is_tried_once_more_only(self):
        self.found = OSError("x")
        r = self.ready()
        for _ in range(3):
            r.consider([row()], before())
            self.assertTrue(r.done.wait(5))
        self.assertEqual(len(self.bodies), 2)
        self.assertEqual([b["reasoning"]["effort"] for b in self.bodies], ["medium", "low"])

    def test_over_when_the_day_or_its_hours_are(self):
        r = self.ready()
        self.clock[0] = dt.datetime(2026, 1, 8, 19, 20)
        self.assertTrue(r.place())
        self.clock[0] = dt.datetime(2026, 1, 8, 19, 45)
        self.assertIsNone(r.place())
        self.clock[0] = dt.datetime(2026, 1, 9, 9, 0)
        self.assertIsNone(r.place())

    def test_not_for_work_a_treatment_or_near_the_months_limit(self):
        for title in ("Work shift", "Chemo", "Dentist"):
            r = self.ready(rows=[row(title)], past=before(title))
            self.assertIsNone(r.place())
        self.ready(spent=14.9)
        self.assertEqual(self.bodies, [])

    def test_a_hang_up_shows_nothing(self):
        r = self.ready()
        look, ahead = self.talk(r, [call("calendar", days=1)], [words("Blue Teapot after?")])
        ahead.alive = lambda: False
        look("Person: What's left?")
        self.assertEqual(self.cards, [])
        self.assertTrue(r.place())                     # still there for the next talk

    def test_one_still_being_looked_up_is_never_searched_twice(self):
        self.gate.clear()
        self.shop, self.led = puffs_place.Places({}, log=lambda *a: None, run_app=lambda ask: {"ok": True}), Ledger()
        r = puffs_ahead.Ready(lambda: "k", self.led, lambda: self.shop, post=self.back, log=self.said.append, now=lambda: self.clock[0], file=self.file)
        r.consider([row()], before())
        look, ahead = self.talk(r, [call("calendar", days=1)], [words("At noon.")])
        look("Person: What's left?")
        self.gate.set()
        self.assertTrue(ahead.done.wait(5))
        self.assertEqual((ahead.place["name"], len(self.bodies)), ("Blue Teapot", 1))


if __name__ == "__main__":
    unittest.main()
