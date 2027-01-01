"""What a live call shares with the rest of Puffs, and what never reaches OpenAI without the owner's yes."""
import base64
import io
import json
import sys
import tempfile
import threading
import time
import types
import unittest
import urllib.error
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge  # noqa: E402
import puffs_budget  # noqa: E402
import puffs_live  # noqa: E402
import puffs_live_link  # noqa: E402
import puffs_live_memory as mem  # noqa: E402
from tests.test_live import Base, QUIET, until  # noqa: E402

JSON = lambda say: [{"type": "text", "text": json.dumps({"state": "idle", "show": "x", "say": say})}]  # noqa: E731


def brain(*turns, last=None, **cfg):
    b = puffs_bridge.Brain({"brain": "api", "memory_minutes": 15, "voice_personal": True, **cfg})
    b.last = time.time() if last is None else last
    for q, a, *tools in turns:
        b.history.append({"role": "user", "content": q})
        for t in tools:
            b.history += [{"role": "assistant", "content": [{"type": "tool_use", "name": t, "id": "1", "input": {}}]},
                          {"role": "user", "content": [{"type": "tool_result", "tool_use_id": "1", "content": "SECRET"}]}]
        b.history.append({"role": "assistant", "content": JSON(a)})
    return b


class Before(unittest.TestCase):
    def test_the_last_minutes_as_they_were_said(self):
        b = brain(("What's on the list?", "Milk.", "list_read"), ("And music?", "Playing.", "music"))
        self.assertEqual(mem.before(b, b.cfg), [("you", "What's on the list?"), ("puffs", "Milk."),
                                                ("you", "And music?"), ("puffs", "Playing.")])

    def test_nothing_at_all_until_openai_keeps_nothing(self):
        on = {"voice_private": True, "voice_cameras": True}       # these two never open it by themselves
        b = brain(("Hi", "Hello."), **on, voice_personal=False)
        self.assertEqual(mem.before(b, b.cfg), [])
        cams = types.SimpleNamespace(knows=lambda e: True, asking=lambda e: "PRIVATE")
        self.assertEqual(mem.About(on, "v1", b, cams).text, "")
        sent, tools = [], types.SimpleNamespace(
            definitions=lambda: [{"name": n, "description": "", "input_schema": {}} for n in puffs_live.NOTE_TOOLS + puffs_live.PRIVATE_TOOLS],
            lists_for_brain=lambda: "PRIVATE", memories=lambda: ["PRIVATE"], run=lambda n, a: ("PRIVATE", False))
        def post(key, body):
            sent.append(json.dumps(body))
            return {"status": "completed", "usage": {}, "output": [{"type": "function_call", "name": "vault_search", "arguments": "{}", "call_id": "c"}]
                    if len(sent) == 1 else [{"type": "message", "content": [{"type": "output_text", "text": "Done."}]}]}
        puffs_live.gpt_lookup({**on, "location": {"city": "PRIVATE"}}, "k", tools=tools, post=post)("Person: hi")
        self.assertEqual(len(sent), 2)
        self.assertNotIn("PRIVATE", "".join(sent))
        self.assertNotIn("mail_search", sent[0])

    def test_nothing_old(self):
        b = brain(("Hi", "Hello."), last=time.time() - 16 * 60)
        self.assertEqual(mem.before(b, b.cfg), [])
        self.assertEqual(mem.before(None, {}), [])

    def test_mail_and_calendar_stop_it_there_until_the_yes(self):
        turns = [("Hi", "Hello."), ("Did Sam reply?", "Sam says Friday.", "mail_search"), ("Who else?", "Just Sam.")]
        b = brain(*turns)
        self.assertEqual(mem.before(b, b.cfg), [("you", "Hi"), ("puffs", "Hello.")])
        self.assertEqual(len(mem.before(b, {**b.cfg, "voice_private": True})), 6)
        self.assertNotIn("SECRET", json.dumps(mem.before(b, {**b.cfg, "voice_private": True})))
        b = brain(("Anything new?", "An email from the school."))      # answered without a tool
        self.assertEqual(mem.before(b, b.cfg), [])

    def test_cameras_and_alerts_stop_it_there_until_the_yes(self):
        b = brain(("That was Sam (about the camera video \"A man\", Porch)", "Got it."), ("Thanks", "Sure."))
        self.assertEqual(mem.before(b, b.cfg), [])
        self.assertEqual(len(mem.before(b, {**b.cfg, "voice_cameras": True})), 4)

    def test_an_unknown_tool_is_private(self):
        b = brain(("Do it", "Done.", "some_new_tool"))
        self.assertEqual(mem.before(b, {**b.cfg, "voice_private": True, "voice_cameras": True}), [])


class After(unittest.TestCase):
    def test_a_sentence_puffs_began_on_stays_one_row(self):
        """Puffs began on a pause twice; one sentence, one reply."""
        said = [["you", "Great. Just out buying some"], ["puffs", "Oh"], ["you", "bread. How is your side of"],
                ["puffs", "Pretty"], ["you", "things"], ["puffs", "calm here too. Glad you're out."],
                ["you", "Can you draw a tree"], ["puffs", "Sure."]]
        at = [0, 2.6, 3.9, 5.6, 6.5, 7.1, 20, 22]                     # that call's spacing, in seconds
        self.assertEqual(mem.exchanges(said, at), [
            ("Great. Just out buying some bread. How is your side of things", "Oh Pretty calm here too. Glad you're out."),
            ("Can you draw a tree", "Sure.")])
        self.assertEqual(len(mem.exchanges(said)), 4)                 # no times: the rows as said
        short = [["you", "Nice"], ["puffs", "Right?"], ["you", "bye"]]
        self.assertEqual(mem.exchanges(short, [0, 1, 1 + mem.SHORT_S]), [("Nice", "Right?")])   # a real short answer
        self.assertEqual(mem.exchanges(short, [0, 1, 2]), [("Nice bye", "Right?")])

    def test_two_replies_back_to_back_keep_a_space(self):
        self.assertTrue(puffs_live.sentence_run("Making it now.", "I'm drawing"))
        self.assertFalse(puffs_live.sentence_run("Making it", "now"))
        self.assertFalse(puffs_live.sentence_run("It costs 3.", "5 dollars"))

    def test_a_call_is_remembered_by_the_next_ask_and_logged(self):
        b, log = brain(), []
        said = [["you", "Who won"], ["you", " the game?"], ["puffs", "The Kraken. "], ["you", "Nice"], ["puffs", "Right?"], ["you", "bye"]]
        self.assertEqual(mem.keep(b, said, lambda q, a: log.append((q, a))), 2)
        self.assertEqual(log, [("Who won the game?", "The Kraken."), ("Nice", "Right?")])
        self.assertEqual(mem.before(b, b.cfg)[:2], [("you", "Who won the game?"), ("puffs", "The Kraken.")])

    def test_the_call_log_is_one_private_line_and_never_grows_forever(self):
        with tempfile.TemporaryDirectory() as d, patch.object(mem, "KEEP_CALLS", 3):
            p = Path(d) / "Logs" / "live-calls.jsonl"
            for i in range(5):
                mem.record({"seconds": i}, p)
            got = [json.loads(x) for x in p.read_text().splitlines()]
            self.assertEqual([g["seconds"] for g in got], [2, 3, 4])
            self.assertEqual(p.stat().st_mode & 0o777, 0o600)
        self.assertIn("Documents/Puffs/Logs", str(mem.CALLS_FILE))      # everything Puffs in one folder


class Video(unittest.TestCase):
    def setUp(self):
        self.taught = []
        self.cams = types.SimpleNamespace(knows=lambda e: e == "v1", asking=lambda e: "(A woman at the door)",
                                          teach=lambda e, t, fix="": self.taught.append((e, t, fix)) or "OK, that's Mom.")
        self.tools = types.SimpleNamespace(definitions=lambda: [], run=lambda n, a: ("ran " + n, False))

    def test_nothing_about_cameras_without_the_yes(self):
        a = mem.About({}, "v1", brain(), self.cams)
        self.assertEqual((a.text, mem.CallTools(self.tools, a).definitions()), ("", [mem.CallTools.SHOW]))   # only the list tool
        mem.CallTools(self.tools, a).run("video_note", {"words": "hi"})
        self.assertEqual(self.taught, [])

    def test_a_list_goes_to_the_screen(self):   # show_text (22 Dec: a recipe, formatted)
        told = []
        t = mem.CallTools(self.tools, mem.About({}, "", brain(), self.cams), tell=lambda **k: told.append(k))
        said, bad = t.run("show_text", {"markdown": "## Steps\n1. Mix\n2. Bake "})
        self.assertEqual((told, bad), ([{"text": "## Steps\n1. Mix\n2. Bake"}], False))
        self.assertIn("never read the list out", said)
        self.assertEqual(t.run("show_text", {"markdown": " "})[1], True)

    def test_a_video_and_putting_it_right(self):
        b = brain()
        a = mem.About({"voice_personal": True, "voice_cameras": True}, "v1", b, self.cams)
        t = mem.CallTools(self.tools, a)
        self.assertEqual([d["name"] for d in t.definitions()], ["show_text", "video_note"])
        self.assertEqual(t.run("video_note", {"words": "that's my sister"}), ("OK, that's Mom.", False))
        later = mem.About({"voice_personal": True, "voice_cameras": True}, "", b, self.cams)     # a new call, a moment later
        mem.CallTools(self.tools, later).run("video_note", {"words": "no, that was Mom"})
        self.assertEqual(self.taught, [("v1", "that's my sister", ""), ("v1", "no, that was Mom", "that's my sister")])
        self.assertTrue(t.run("video_note", {})[1])

    def test_an_alert_can_be_mail_so_it_needs_both(self):
        w = types.SimpleNamespace(about_alert=lambda i: "(from Sam)")
        self.assertEqual(mem.About({"voice_personal": True, "voice_cameras": True}, "a1", brain(), self.cams, w).text, "")
        self.assertEqual(mem.About({"voice_personal": True, "voice_cameras": True, "voice_private": True}, "a1", brain(), self.cams, w).text, "(from Sam)")


class Doing(unittest.TestCase):
    """Watches, alerts, notes and hand-offs in a call, with the real tools."""

    def setUp(self):
        import puffs_tools
        import puffs_watch
        puffs_live._Turn.saved.clear()      # watch ids are by the millisecond: two tests can share one
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.dir = Path(t.name)
        cfg = {**puffs_tools.TOOL_DEFAULTS, "vault": str(self.dir), "folder": "", "voice_personal": True}
        self.tools = puffs_tools.Tools(cfg)
        self.tools.watcher = w = puffs_watch.Watcher.__new__(puffs_watch.Watcher)
        w.lock, w._wake, w._save = threading.RLock(), threading.Event(), lambda: None
        w.state = {"watches": [], "items": [], "drafts": []}
        self.w, self.cfg, self.told = w, cfg, []

    def call(self, eid="", **more):
        cfg = {**self.cfg, **more}
        about = mem.About(cfg, "")
        about.eid = eid
        t = mem.CallTools(self.tools, about, cfg, lambda **k: self.told.append(k))
        return puffs_live._Turn(cfg, t, lambda: "", "Person: hi")

    def watch(self, source):
        return {"title": "Lego", "source": source, "what": "price", "every": "daily", "once": True, "plan": "Every morning. Watch it?"}

    def test_a_watch_is_proposed_shown_and_answered(self):
        t = self.call()
        out, bad = t.run("create_watch", self.watch("web"))
        wid = self.w.state["watches"][0]["id"]
        self.assertFalse(bad, out)
        self.assertEqual(self.told, [{"watch": wid, "show": "Every morning. Watch it?"}])
        self.assertTrue(t.run("confirm_watch", {"id": wid})[1])     # not in the same breath
        self.assertEqual(self.w.state["watches"][0]["status"], "proposed")
        later = self.call()                                 # "yes" is a lookup of its own: it knows the id
        self.assertIn(wid, later.ask)
        self.assertFalse(later.run("confirm_watch", {"id": wid})[1])
        self.assertEqual(self.w.state["watches"][0]["status"], "active")
        self.assertEqual(self.told[1:], [{"watch": "", "show": ""}, {"added": True}])

    def test_mail_watches_and_alerts_wait_for_the_yes(self):
        mail = self.w.propose("Sam", "todo", "a reply from Sam")
        mail["source"] = "mail"                             # one from before new mail stopped being checked
        self.w.state["items"] = [{"id": "a1", "question": "SECRET", "title": "x", "to_addr": "sam@example.com"}]
        t = self.call()
        self.assertNotIn("Sam", t.ask)
        self.assertNotIn("SECRET", t.ask)
        self.assertNotIn("alert_done", [d["name"] for d in t.defs])
        for name, args in (("create_watch", self.watch("mail")), ("confirm_watch", {"id": mail["id"]}),
                           ("stop_watch", {"id": mail["id"]}), ("alert_done", {"id": "a1"})):
            self.assertTrue(t.run(name, args)[1], name)
        self.assertEqual((self.w.state["watches"][0]["status"], len(self.w.state["items"]), self.told), ("proposed", 1, []))
        self.assertIn("SECRET", self.call(voice_private=True).ask)

    def test_only_the_alert_the_call_is_about(self):
        done = []
        self.w.answer_no = lambda i: done.append(i) or True
        t = self.call(eid="v1")
        self.assertTrue(t.run("alert_done", {"id": "a1"})[1])
        self.assertFalse(t.run("alert_done", {"id": "v1"})[1])
        self.assertEqual(done, ["v1"])

    def test_notes_are_added_to_and_never_lose_their_end(self):
        t = self.call()
        self.assertFalse(t.run("vault_append", {"path": "Trip.md", "text": "Pack socks"})[1])
        self.assertEqual(self.told, [{"added": True}])
        self.assertTrue(t.run("vault_update", {"path": "Trip.md", "text": "new"})[1])          # not read yet
        t.run("vault_read", {"path": "Trip.md"})
        self.assertFalse(t.run("vault_update", {"path": "Trip.md", "text": "Pack hats"})[1])
        self.assertIn("Pack hats", (self.dir / "Trip.md").read_text())
        (self.dir / "Long.md").write_text("x" * 13000)
        t.run("vault_read", {"path": "Long.md"})
        self.assertTrue(t.run("vault_update", {"path": "Long.md", "text": "gone"})[1])
        self.assertEqual(len((self.dir / "Long.md").read_text()), 13000)
        self.assertFalse(t.run("vault_update", {"path": "Fresh.md", "text": "a new note"})[1])

    def test_nothing_is_done_after_reading_the_web(self):
        t = self.call()
        t.strangers = True
        for name in ("vault_append", "vault_update", "create_watch", "confirm_watch", "handoff_to_desktop"):
            self.assertTrue(t.run(name, {})[1], name)

    def test_switching_back_to_claude_is_heard_in_a_call(self):
        import puffs_model_switch
        cfg = {**self.cfg, "brain": "api", "provider": "gpt"}
        switch = puffs_model_switch.ModelSwitch(cfg, types.SimpleNamespace(history=[], timed_out=None), path=None, log=QUIET)
        for more in ({}, {"voice_personal": False}):
            cfg["provider"] = "gpt"
            use = {**cfg, **more}
            t = puffs_live._Turn(use, mem.CallTools(self.tools, mem.About(use, ""), use, switch=switch), lambda: "", "Person: use Claude")
            self.assertIn("use_claude", [d["name"] for d in t.defs])
            out, bad = t.run("use_claude", {})
            self.assertEqual((bad, cfg["provider"]), (False, "claude"), out)
        self.assertNotIn("use_claude", [d["name"] for d in self.call().defs])       # no switch, no tool

    def test_none_of_it_before_personal_is_on(self):
        t = self.call(voice_personal=False)
        self.assertEqual({d["name"] for d in t.defs}, set(puffs_live.OPEN_TOOLS) - {"use_claude", "first_room"})   # (offered only to a Puffs that takes it)


class Call(Base):
    def test_it_starts_knowing_and_counts_the_rhythm(self):
        s = self.session()
        s.earlier, s.about = [("you", "Hi"), ("puffs", "Hello.")], "(A woman at the door)"
        s.start()
        until(lambda: s.started)
        got = self.ai.of("session.start")[0]["session"]["input"]
        self.assertEqual([(m["role"], m["content"][0]["type"]) for m in got],
                         [("user", "input_text"), ("assistant", "output_text"), ("developer", "input_text"),
                          ("developer", "input_text")])   # the earlier talk is done (EARLIER_DONE), then what it's about
        self.assertEqual(got[2]["content"][0]["text"], puffs_live.EARLIER_DONE)
        s.started -= 10                      # ten seconds in, by this Mac's clock
        for who, a, b in (("input", 0, 500), ("output", 1300, 4000), ("input", 3000, 3600), ("output", 4200, 5000)):
            self.ai.send({"type": f"session.{who}_transcript.delta", "delta": "words", "start_ms": a, "end_ms": b})
        self.ai.send({"type": "session.delegation.created", "delegation": {"id": "d1"}})
        until(lambda: s.stats["lookups"])
        self.assertIn("(A woman at the door)", self.asked[0])
        self.assertIn("Person: Hi\nPuffs: Hello.", self.asked[0])
        s.stop()
        self.assertTrue(s.done.wait(5))
        n = s.numbers()
        self.assertEqual((n["replies"], n["reply_ms_most"], n["interruptions"], n["seconds"]), (2, 800, 1, 12))
        self.assertEqual(n["first_word_ms"], 0)
        self.assertTrue(9500 <= n["wait_ms_most"] < 11500, n)      # by the clock, not along the sound
        self.assertEqual((n["lookups"][0]["ok"], n["lookups"][0]["usd"]), (True, 0.02))
        self.assertNotIn("words", json.dumps(n))
        self.assertEqual(len(s.said), 4)

    def test_nothing_before_means_nothing_sent(self):
        self.live()
        self.assertNotIn("input", self.ai.of("session.start")[0]["session"])

    def test_what_a_lookup_used_is_named_not_told(self):
        puffs_live._used.names = names = []
        tools = types.SimpleNamespace(definitions=lambda: [{"name": "music"}], lists_for_brain=lambda: "", memories=lambda: [],
                                      run=lambda n, a: ("ok", False))
        t = puffs_live._Turn({}, tools, lambda: "", "Person: hi")
        t.run("music", {"action": "pause"})
        t.run("mail_read", {"id": "1"})
        self.assertEqual(names, ["music", "refused"])
        t.strangers = True                       # after the web or mail, a video note waits too
        self.assertTrue(t.run("remember", {"fact": "x"})[1])


class Hello(Base):
    def make(self, heard):
        s = self.session(a=heard)
        self.made = getattr(self, "made", 0) + 1

        def talk():
            until(lambda: self.ai.of("session.input_audio.append"))
            loud, hush = (base64.b64encode(v * 3000).decode() for v in (b"\x00\x10", b"\x05\x00"))
            for d in [hush] * 3 + [loud] * 5 if self.speaks else []:
                self.ai.send({"type": "session.output_audio.delta", "delta": d})
            for _ in range(40):              # the sound goes on after the last word, silent (21 Dec)
                time.sleep(0.05)
                try:
                    self.ai.send({"type": "session.output_audio.delta", "delta": hush})
                except OSError:
                    return
        threading.Thread(target=talk, daemon=True).start()
        return s

    def test_a_voice_says_hello_once_and_is_kept(self):
        self.speaks = True
        (self.dir / "live-hello-gleam.pcm").write_bytes(b"old words" * 9000)      # never played again
        a = puffs_live.hello("gleam", self.ledger, self.make, self.dir)
        self.assertEqual(len(a), 5 * 6000 + 3200 + 6400)      # the words, not the silence around them
        self.assertGreater(self.ledger.spent(), 0)
        self.assertEqual(puffs_live.hello("gleam", self.ledger, self.make, self.dir), a)
        self.assertEqual(self.made, 1)
        self.assertEqual(len(list(self.dir.glob("live-hello-gleam*"))), 1)          # the clip with other words went
        # an instruction at the start doesn't make it speak (OpenAI's guide): it is asked to say the line
        say = self.ai.of("session.instructions.append")[0]
        self.assertEqual((say["delegation_id"], "<say>Hi, my name is Gleam. It's great to meet you.</say>" in say["content"]), (None, True))
        with self.assertRaises(puffs_live.LiveError):
            puffs_live.hello("../x", self.ledger, self.make, self.dir)

    def test_a_sample_is_as_loud_as_the_local_voices(self):
        import array
        import math
        tone = lambda v: array.array("h", [round(v * math.sin(i / 5)) for i in range(16000)]).tobytes()  # noqa: E731
        for v, came in ((1500, -30), (3000, -24)):
            out, was = puffs_live._level(tone(v) + bytes(16000))
            self.assertAlmostEqual(was, came, delta=0.5)
            again = puffs_live._level(out)[1]
            self.assertAlmostEqual(again, -19, delta=1)
            self.assertLess(max(map(abs, array.array("h", out))), 0.35 * 32768)
        self.assertEqual(puffs_live._level(bytes(6400))[0], bytes(6400))

    def test_half_a_hello_is_never_kept(self):
        self.speaks = False
        threading.Timer(1, lambda: self.ai.send({"type": "session.closed", "usage": {"seconds": 1}})).start()
        with self.assertRaises(puffs_live.LiveError):
            puffs_live.hello("marin", self.ledger, self.make, self.dir)
        self.assertEqual(list(self.dir.glob("live-hello*")), [])


class Again(Base):
    """GPT-Live won't speak unprompted, so each voice says its "say that again?" lines once, in its own words."""
    LINES = (["Sorry, could you say that again?", "Mind repeating that?", "Sorry, could you say that again?",
                  "One more time, please?"] + ["Say it once more?"] * 20)

    def setUp(self):
        super().setUp()
        self.lines = iter(self.LINES)

    def make(self, heard):
        from tests.test_live import OpenAI, cert
        if getattr(self, "made", 0):                 # one connection per fake service: a new one for each line
            self.asks = getattr(self, "asks", []) + self.ai.of("session.instructions.append")
            self.ai = OpenAI(cert(self.dir))
        s = self.session(a=heard)
        self.made = getattr(self, "made", 0) + 1
        words = next(self.lines)

        def talk(ai=None):
            ai = ai or self.ai   # its own connection: never the next line's
            until(lambda: ai.of("session.instructions.append"))
            loud, hush = (base64.b64encode(v * 3000).decode() for v in (b"\x00\x10", b"\x05\x00"))
            ai.send({"type": "session.output_transcript.delta", "delta": words})
            for d in [hush] * 2 + [loud] * 4:
                ai.send({"type": "session.output_audio.delta", "delta": d})
            # quiet goes on until the Mac hangs up, as the real service's would: a fixed 2 s of it raced the Mac's
            # 1.5 s quiet rule on a busy Mac
            for _ in range(600):
                time.sleep(0.05)
                try:
                    ai.send({"type": "session.output_audio.delta", "delta": hush})
                except OSError:
                    return
        threading.Thread(target=talk, args=(self.ai,), daemon=True).start()
        return s

    def test_lines_made_once_each_different_then_picked(self):
        usd = puffs_live.again_make("gleam", self.ledger, self.make, self.dir, n=3)
        self.assertGreater(usd, 0)
        got = puffs_live.again_lines("gleam", self.dir)
        self.assertEqual([w for _, w in got], ["Sorry, could you say that again?", "Mind repeating that?", "One more time, please?"])
        asks = getattr(self, "asks", []) + self.ai.of("session.instructions.append")
        self.assertIn('different words from all of these: "Sorry, could you say that again?"', asks[-1]["content"])
        self.assertTrue(all(e["delegation_id"] is None for e in asks))
        made = self.made
        puffs_live.again_make("gleam", self.ledger, self.make, self.dir, n=3)   # all there: no more paid calls
        self.assertEqual(self.made, made)
        for _ in range(20):                                                       # never the last two
            i, words, pcm = puffs_live.again_pick("gleam", {0, 1}, self.dir)
            self.assertEqual((i, words), (2, "One more time, please?"))
            self.assertGreater(len(pcm), 6000)
        self.assertIsNone(puffs_live.again_pick("marin", set(), self.dir))       # none made: nothing

    def test_stops_at_its_cost_limit(self):
        puffs_live.again_make("gleam", self.ledger, self.make, self.dir, n=12, most_usd=0.0001)
        self.assertEqual(len(puffs_live.again_lines("gleam", self.dir)), 1)


class Cards(unittest.TestCase):
    """The weather and now-playing cards, in a call (owner's first real calls, 21 Dec)."""

    def test_a_weather_question_shows_the_card_and_needs_no_search(self):
        shown, sky = [], types.SimpleNamespace(
            for_place=lambda q: {"card": {"city": "Lima"}, "claude": "Lima 30F"} if "Lima" in q else None,
            for_question=lambda: {"city": "Home"}, for_claude=lambda: "home weather")
        w = mem.Weather(sky, puffs_bridge.weather_ask, shown.append)
        look = w.lookup(lambda talk: (w.facts(), 0.0))
        self.assertEqual(look("Person: What's the weather?\nPuffs: One sec")[0], "home weather")
        self.assertIn("Lima 30F", look("Person: hi\nPuffs: hey\nPerson: what's the weather in Lima, Peru?")[0])
        self.assertEqual(look("Person: What's the weather?\nPuffs: 44.\nPerson: tell me about cats")[0], "home weather")
        look("Person: hi\nPuffs: hey\nPerson: what's the weather in Lima, Peru?")      # looked up twice: one card
        self.assertEqual(shown, [{"city": "Home"}, {"city": "Lima"}])
        self.assertIn("never for weather", puffs_live.LOOKUP)
        self.assertEqual(mem.Weather(None, puffs_bridge.weather_ask, shown.append).facts(), "")

    def test_the_card_goes_out_as_the_talk_paths_own_frame(self):
        sent, link = [], None

        def make(on_text, on_state, voice, about):
            def start(offer):
                on_state("looking", card={"temp": 44})
                on_state("ended")
                return "sdp"
            return types.SimpleNamespace(start=start, stop=lambda: None)
        link = puffs_live_link.Link(make, QUIET)
        link.call("offer", "marin", lambda k, p: sent.append((k, p)))
        self.assertEqual(sent[1], (b"F", b'{"temp": 44}'))

    def test_a_video_remark_gpt_never_noted_is_kept_after_the_call(self):
        """21 Dec: GPT said "Got it" and kept nothing."""
        taught = []
        cams = types.SimpleNamespace(teach=lambda eid, w, fix="": taught.append((eid, w)) or "Got it.")
        on = mem.About({}, "")
        on.eid, on.cameras = "ev1", cams
        said = [["you", "This is a neighbour putting "], ["you", "recycling in the driveway"], ["puffs", "Okay. Got it."]]
        self.assertEqual(on.keep_unnoted(said), "Got it.")
        self.assertEqual(taught, [("ev1", "This is a neighbour putting recycling in the driveway")])
        on.note("This is a neighbour putting recycling in the driveway")   # noted whole in the call: nothing more afterwards
        taught.clear()
        self.assertIsNone(on.keep_unnoted(said))
        self.assertEqual(taught, [])
        self.assertIsNone(mem.About({}, "").keep_unnoted(said))   # not about a video

    def test_a_draft_is_shown_whole_in_messages(self):
        """21 Dec: in a call the draft was paraphrased, not shown."""
        told = []
        tools = types.SimpleNamespace(run=lambda n, a: ("Saved the draft.", False), ACTION_TOOLS=("draft_email",),
                                      last_draft={"to": ["sam@example.com"], "subject": "Thursday", "body": "Hi Sam,\n\nYes!"})
        mem.CallTools(tools, mem.About({}, ""), {}, lambda **k: told.append(k)).run("draft_email", {})
        self.assertEqual(told, [{"draft": "To: sam@example.com\nSubject: Thursday\n\nHi Sam,\n\nYes!"}, {"added": True}])
        self.assertIsNone(tools.last_draft)
        self.assertIn("never read it out", puffs_live.LOOKUP)

    def test_the_draft_goes_out_as_its_own_frame(self):
        sent = []

        def make(on_text, on_state, voice, about):
            def start(offer):
                on_state("looking", draft="To: a@example.com\n\nHello")
                on_state("ended")
                return "sdp"
            return types.SimpleNamespace(start=start, stop=lambda: None)
        puffs_live_link.Link(make, QUIET).call("offer", "marin", lambda k, p: sent.append((k, p)))
        self.assertEqual(sent[1], (b"D", b"To: a@example.com\n\nHello"))

    def test_what_is_playing(self):
        told = []
        tools = types.SimpleNamespace(run=lambda n, a: ("Playing.", False), music_card={"title": "Song"}, ACTION_TOOLS=())
        mem.CallTools(tools, mem.About({}, ""), {}, lambda **k: told.append(k)).run("music", {})
        self.assertEqual((told, tools.music_card), ([{"card": {"title": "Song"}}], None))


class FromOpenAI(unittest.TestCase):
    """OpenAI's own ids, times, limits and error codes, next to ours (21 Dec)."""
    HEADERS = {"X-Request-Id": "req_1", "openai-processing-ms": "120", "x-ratelimit-remaining-requests": "59",
               "x-ratelimit-reset-tokens": "6m0s", "x-ratelimit-odd": "some words here", "openai-organization": "their name"}

    def opener(self, body=b"{}", code=200):
        def go(req, timeout=0):
            if code != 200:
                raise urllib.error.HTTPError(req.full_url, code, "no", self.HEADERS, io.BytesIO(body))
            r = io.BytesIO(body)
            r.headers, r.status = self.HEADERS, 200
            return r
        return patch("urllib.request.build_opener", lambda *a: types.SimpleNamespace(open=go))

    def test_a_request_is_noted_and_nothing_else_is(self):
        got = []
        with self.opener(b'{"output": "secret words"}'), puffs_live._noting(got):
            puffs_live.openai_post("k", {})
        self.assertGreaterEqual(got[0].pop("ms"), 0)
        self.assertEqual(got, [{"for": "answer", "req": "req_1", "status": 200, "openai_ms": 120,
                                "limits": {"remaining_requests": 59, "reset_tokens": "6m0s"}}])
        with self.opener():
            puffs_live.openai_post("k", {})                     # outside a call: noted nowhere, and no error
        self.assertEqual(len(got), 1)

    def test_a_call_openai_refused_says_why(self):
        body = b'{"error": {"code": "rate_limit_exceeded", "message": "secret words"}}'
        led = types.SimpleNamespace(monthly_usd=0, spent=lambda: 0, spend=lambda x: None)
        s = puffs_live.DirectSession("k", led, None, log=QUIET)
        with self.opener(body, 429), self.assertRaises(puffs_live.LiveError):
            s.start("offer")
        n = s.numbers()
        self.assertEqual((n["requests"][0]["for"], n["requests"][0]["status"], n["requests"][0]["error"], n["errors"]),
                         ("start", 429, "rate_limit_exceeded", ["rate_limit_exceeded"]))
        self.assertNotIn("secret", json.dumps(n))

    def test_an_error_during_a_call(self):
        led = types.SimpleNamespace(monthly_usd=0, spent=lambda: 0, spend=lambda x: None)
        s = puffs_live.DirectSession("k", led, None, log=QUIET)
        s.started = time.monotonic()
        s._event({"type": "error", "error": {"type": "server_error", "code": None, "message": "secret words", "event_id": "say_1"}})
        e = s.numbers()["error_events"][0]
        self.assertLess(e.pop("at_ms"), 1000)
        self.assertEqual(e, {"code": "", "type": "server_error", "event": "say_1"})

    def test_asks_outside_a_call_have_their_own_file(self):
        import puffs_llm
        with tempfile.TemporaryDirectory() as d, patch.object(puffs_llm, "LOG", Path(d) / "x.jsonl"), \
                patch.object(puffs_live, "key", lambda: "k"), patch.object(puffs_llm, "_ledger", types.SimpleNamespace(
                    has_money=lambda k: True, spend=lambda x: None)):
            ask = dict(model="claude-haiku-5-5", max_tokens=50, messages=[{"role": "user", "content": "secret words"}])
            with self.opener(json.dumps({"status": "completed", "output": [], "usage": {"input_tokens": 9, "output_tokens": 2}}).encode()):
                puffs_llm.Client().create(**ask)
            with self.opener(b"", 500), self.assertRaises(urllib.error.HTTPError):
                puffs_llm.Client().create(**ask)
            text = puffs_llm.LOG.read_text()
        a, b = map(json.loads, text.splitlines())
        self.assertEqual((a["req"], a["in"], a["out"], a["answer"], b["status"], b["error"]),
                         ("req_1", 9, 2, "completed", 500, "http_500"))
        self.assertNotIn("secret", text)


class Moved(unittest.TestCase):
    def test_the_months_count_moves_with_the_file(self):
        with tempfile.TemporaryDirectory() as d:
            old, new = Path(d) / "old.json", Path(d) / "App" / "voice-use.json"
            with patch.object(puffs_live, "OLD_USE_FILE", old), patch.object(puffs_live, "VOICE_USE_FILE", new):
                puffs_budget.Daily(path=old, log=QUIET, monthly_usd=15).spend(1.25)
                self.assertAlmostEqual(puffs_live.ledger({}, QUIET).spent(), 1.25)
                puffs_live.ledger({}, QUIET).spend(0.5)
                self.assertAlmostEqual(puffs_live.ledger({}, QUIET).spent(), 1.75)     # not copied over again


class Wired(unittest.TestCase):
    def test_the_link_passes_what_it_is_about_and_finishes_up(self):
        got, over = [], threading.Event()

        class S:
            def start(self, offer): return "v=0"
            def stop(self, reason=""): self.s("ended", reason)
        s = S()

        def make(t, st, voice, about):
            s.s = st
            got.append((voice, about))
            return s
        link = puffs_live_link.Link(make, QUIET, after=lambda x: got.append(x) or over.set())
        link.call("v=0", "gleam", lambda k, p: False, "v1")
        self.assertTrue(over.wait(5))
        self.assertEqual(got, [("gleam", "v1"), s])

    def test_the_keychain_hears_of_a_save_and_a_watch(self):
        sent = []

        class S:
            def start(self, offer):
                self.s("looking", added=True)
                self.s("looking", watch="v1", show="Watch it?")
                self.s("ended")
                return "v=0"
            def stop(self, reason=""): pass
        s = S()

        def make(t, st, voice, about):
            s.s = st
            return s
        puffs_live_link.Link(make, QUIET).call("v=0", "gleam", lambda k, p: sent.append((k, p)))
        got = [json.loads(p) for k, p in sent if k == b"L"]
        self.assertEqual(got[0], {"s": "looking", "why": "", "added": True})
        self.assertEqual((got[1]["watch"], got[1]["show"]), ("v1", "Watch it?"))

    def test_the_bridge_hands_everything_over_and_both_are_off(self):
        src = (Path(puffs_bridge.__file__)).read_text()
        self.assertIn("brain=brain, cameras=cameras, watcher=watcher", src)
        self.assertIn('(q.get("about") or [""])[0][:80]', src)
        self.assertFalse(puffs_bridge.BRIDGE_DEFAULTS["voice_personal"] or puffs_bridge.BRIDGE_DEFAULTS["voice_private"] or puffs_bridge.BRIDGE_DEFAULTS["voice_cameras"])


if __name__ == "__main__":
    unittest.main()
