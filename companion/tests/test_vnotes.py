"""Voice notes on the Mac: written up once, sent to Puffs, to-dos ticked both places, asked
about in chat. Made-up words only; Claude is never called."""
import json
import re
import sys
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_live  # noqa: E402
import puffs_live_memory  # noqa: E402
import puffs_sync  # noqa: E402
import puffs_tools  # noqa: E402
import puffs_vnotes  # noqa: E402
import tests.test_sync as ts  # noqa: E402
from puffs_bridge import device_text  # noqa: E402

BRIDGE = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
ID = "20261208T171503Z_note"
LONG = " ".join(["We measured the shelf and it moves a foot to the left."] * 8)
SAID = {"title": "Shelf plans", "summary": ["It moves a foot left", "Pine costs \u201cless\u201d"], "decisions": ["Pine it is"],
        "action_items": [{"task": "Buy screws", "owner": "Robin", "due": "Friday"}, {"task": "Paint it", "owner": "", "due": ""}]}


class Base(ts.SyncTest):
    test_full_sync = test_meeting_summary = test_summary_failure_keeps_transcript = test_chat_history_backup = test_bad_token = None

    def setUp(self):
        super().setUp()
        ts.FakeDevice.files = {ID + ".wav": ts.wav_bytes(3)}
        self.cfg["plain"] = device_text
        self.text = LONG
        self.calls = []
        for p in (mock.patch.object(puffs_sync, "transcribe", lambda c, w, **k: self.calls.append(k) or self.text),
                  mock.patch.object(puffs_sync, "claude_summary", lambda c, t: SAID), mock.patch.object(puffs_sync, "log", self.logged)):
            p.start()
            self.addCleanup(p.stop)
        self.lines = []
        self.dev = puffs_sync.Device(self.cfg["device"], ts.TOKEN)

    def logged(self, m):
        self.lines.append(m)

    def go(self):
        return puffs_sync.sync_once(self.cfg, self.dev)

    def md(self):
        return next((Path(self.cfg["vault"]) / "Puffs" / "Notes").glob("*.md"))


class WrittenUp(Base):
    def test_a_note_from_puffs_to_markdown_and_back(self):
        self.assertEqual(self.go(), 1)
        self.assertEqual(ts.FakeDevice.files, {})
        first, page = ts.FakeDevice.pages
        self.assertEqual((first["id"], first["state"]), (ID, "writing"))
        self.assertEqual((page["state"], page["title"], page["secs"]), ("done", "Shelf plans", 3))
        self.assertEqual(page["summary"], 'It moves a foot left\nPine costs "less"')   # letters Puffs has
        self.assertEqual(page["todos"], [{"t": "Buy screws (Robin, due Friday)", "done": False}, {"t": "Paint it", "done": False}])
        self.assertEqual(page["transcript"], LONG)
        self.assertIn(f"\nid: {ID}\n", self.md().read_text())
        line = next(x for x in self.lines if x.startswith("vnote-mac"))
        self.assertRegex(line, rf"^vnote-mac id={ID} rec_s=3 words=96 todos=2 title=yes summary=yes saved=yes sent=yes took_s=\d+$")
        self.assertFalse(any("shelf" in x.lower() for x in self.lines if "vnote" in x))   # never its words

    def test_it_waits_as_long_as_it_takes_and_gets_no_hint_from_the_chat(self):
        big = Path(self.tmp.name) / "big.bin"
        big.write_bytes(b"x")
        self.cfg["final_model"] = str(big)
        self.go()
        self.assertEqual(self.calls, [{"model": str(big), "context": False}])

    def test_puffs_goes_away_before_its_told(self):   # the words are kept; the next round only tells it
        ts.FakeDevice.vnote_code = 503
        with self.assertRaises(ConnectionError):
            self.go()
        self.assertIn(ID + ".wav", ts.FakeDevice.files)   # still there: nothing lost
        ts.FakeDevice.vnote_code = 200
        self.assertEqual(self.go(), 1)
        self.assertEqual(len(self.calls), 1)              # not transcribed, or summed up, twice
        self.assertEqual([p["state"] for p in ts.FakeDevice.pages], ["done"])
        self.assertEqual(ts.FakeDevice.files, {})

    def test_one_that_cant_be_written_up_says_so_and_holds_up_nothing(self):
        ts.FakeDevice.files = {ID + ".wav": ts.wav_bytes(1), "20261209T171503Z_note.wav": b"not sound at all, just some bytes" * 9}
        with self.assertRaises(ConnectionError):
            self.go()
        self.assertEqual(list(ts.FakeDevice.files), ["20261209T171503Z_note.wav"])   # kept, to try again
        self.assertTrue(any(re.fullmatch(r"vnote-mac id=20261209T171503Z_note saved=no sent=no why=ValueError took_s=\d+", x) for x in self.lines))

    def test_older_firmware_still_empties(self):
        ts.FakeDevice.vnote_code = 404
        self.assertEqual(self.go(), 1)
        self.assertEqual(ts.FakeDevice.files, {})

    def test_nothing_heard(self):
        self.text = ""
        self.go()
        self.assertEqual((ts.FakeDevice.pages[-1]["state"], ts.FakeDevice.pages[-1]["title"], ts.FakeDevice.pages[-1]["transcript"]),
                         ("empty", "No words heard", ""))

    def test_a_short_one_never_asks_claude(self):
        with mock.patch.object(puffs_sync, "claude_summary", side_effect=AssertionError):
            self.assertEqual(puffs_vnotes.write_up(self.cfg, "buy oat milk."), ("Buy oat milk", ""))
        title, md = puffs_vnotes.write_up(self.cfg, LONG[:200])   # some words: a title and to-dos, no summary of the same length
        self.assertEqual(title, "Shelf plans")
        self.assertTrue(md.startswith("## Decisions"), md)
        with mock.patch.object(puffs_sync, "claude_summary", side_effect=OSError("offline")):
            self.assertEqual(puffs_vnotes.write_up(self.cfg, LONG), ("We measured the shelf and it...", ""))

    def test_two_in_one_second_and_strange_names(self):
        ts.FakeDevice.files = {ID + ".wav": ts.wav_bytes(1), ID + "_2.wav": ts.wav_bytes(1), "x_note.wav": ts.wav_bytes(1)}
        self.assertEqual(self.go(), 2)
        self.assertEqual(list(ts.FakeDevice.files), ["x_note.wav"])

    def test_a_meeting_fits_on_puffs(self):
        self.text = "We talked about the garden \u2014 again. " * 4000
        self.go()
        page = ts.FakeDevice.pages[-1]
        self.assertLess(len(json.dumps(page)), 20 * 1024)   # firmware sync.c h_vnote
        self.assertTrue(page["transcript"].endswith("The rest is on your Mac."))
        self.assertTrue(page["transcript"].isascii())


class Ticks(Base):
    def test_ticked_on_puffs(self):
        self.go()
        ask = lambda i, d, id_=ID: puffs_vnotes.heard(self.cfg, "/vnote/todo", {"id": [id_], "i": [str(i)], "done": [d]})[0]
        self.assertEqual(ask(1, "1"), 200)
        self.assertIn("- [ ] Buy screws (Robin, due Friday)\n- [x] Paint it", self.md().read_text())
        self.md().rename(self.md().with_name("My own name.md"))     # renamed in Obsidian: still found
        self.assertEqual(ask(1, "0"), 200)
        self.assertNotIn("[x]", self.md().read_text())
        self.assertEqual([ask(2, "1"), ask("-1", "1"), ask(0, "1", "20250101T000000Z_note"), ask(0, "1", "../../x")], [404, 404, 404, 400])

    def test_what_waits_on_puffs_is_fetched_until_it_works(self):
        """/status goes on working while the download fails five times (weak Wi-Fi): still fetched, never hammered."""
        now, tries, left = [1000.0], [], ["1"]
        def collect():
            tries.append(now[0])
            puffs_vnotes.waiting("1")                       # a check-in while it's at it: no second fetch
            self.assertFalse(puffs_vnotes.WAKE.is_set())
            if len(tries) <= 5:
                raise OSError("weak Wi-Fi")
            left[0] = "0"
            return 1
        def check_ins(secs, n=None):                        # one every 20 s, and the bridge's loop
            for _ in range(secs // 20):
                puffs_vnotes.waiting(left[0] if n is None else n)
                if puffs_vnotes.WAKE.is_set():
                    puffs_vnotes.fetch(collect)
                now[0] += 20
        puffs_vnotes.WAKE.clear()
        with mock.patch.dict(puffs_vnotes._fetch, {"busy": False, "fails": 0, "next": 0.0}), \
                mock.patch.object(puffs_vnotes.time, "time", lambda: now[0]), mock.patch.object(puffs_sync, "log"):
            for n in ("", "0", "-1", "x"):                  # nothing waits: nothing done
                check_ins(600, n)
            self.assertEqual(tries, [])
            t0 = now[0]
            check_ins(3600)
            self.assertEqual([t - t0 for t in tries], [0, 60, 120, 180, 480, 780])   # the sixth works, and that's all
            puffs_vnotes._fetch["next"] = now[0] + 300      # resting after a failure, but a new note was just saved
            puffs_vnotes.heard(self.cfg, "/vnote/new", {"id": [ID]})
            self.assertTrue(puffs_vnotes.WAKE.is_set())
        puffs_vnotes.WAKE.clear()

    def test_a_saved_note_wakes_the_collecting(self):
        puffs_vnotes.WAKE.clear()
        self.assertEqual(puffs_vnotes.heard(self.cfg, "/vnote/new", {"id": [ID]})[0], 200)
        self.assertTrue(puffs_vnotes.WAKE.is_set())
        puffs_vnotes.WAKE.clear()
        self.assertEqual(puffs_vnotes.heard(self.cfg, "/vnote/new", {})[0], 400)
        self.assertFalse(puffs_vnotes.WAKE.is_set())
        i = BRIDGE.index('if self.path.startswith("/vnote/"):')
        self.assertIn("if not self._authorized():", BRIDGE[i:i + 260])


class Asked(Base):
    def test_about_past_notes(self):
        self.assertIn("no voice notes", puffs_vnotes.told(self.cfg))
        self.go()
        ts.FakeDevice.files = {"20261209T171503Z_note.wav": ts.wav_bytes(2)}
        self.text = "Remember the red kite needs string."
        self.go()
        tools = puffs_tools.Tools(self.cfg)
        out, bad = tools.run("voice_notes", {"query": ""})
        self.assertFalse(bad)
        self.assertTrue(out.startswith('"Remember the red kite needs string"'), out)   # the newest, whole
        self.assertIn('Others: "Shelf plans"', out)
        out, _ = tools.run("voice_notes", {"query": "my last meeting about the shelf"})
        self.assertTrue(out.startswith('"Shelf plans"'))
        for s in ("Decided: Pine it is", "To do: Buy screws (Robin, due Friday); Paint it", "What was said: We measured"):
            self.assertIn(s, out)
        self.assertIn("No voice note mentions that", tools.run("voice_notes", {"query": "submarine"})[0])

    def test_take_one(self):
        tools = puffs_tools.Tools(self.cfg)
        out, bad = tools.run("voice_note", {})
        self.assertFalse(bad)
        self.assertIs(tools.last_vnote, True)
        fw = (Path(puffs_tools.__file__).parents[1] / "firmware/main/live_tools_logic.h").read_text()
        if "LT_VNOTE_SAID" in fw:   # the same words with the Mac off
            self.assertIn(puffs_tools.VNOTE_SAID, fw)
            self.assertIn(puffs_tools.VNOTE_DESCRIPTION, re.sub(r'" \\\n\s*"', "", fw))
        i = BRIDGE.index('self._frame(b"P", b"vnote")')
        self.assertIn('"last_vnote", False) is True:', BRIDGE[i - 200:i])

    def test_in_a_call(self):
        self.assertIn("voice_note", puffs_live.OPEN_TOOLS)
        self.assertIn("voice_note", puffs_live.NOTE_TOOLS)
        self.assertIn("voice_notes", puffs_live.NOTE_TOOLS)
        self.assertNotIn("voice_notes", puffs_live.OPEN_TOOLS)   # their own words: only with personal context on
        told = []
        on = puffs_live_memory.About(self.cfg, "", None, None, None)
        call = puffs_live_memory.CallTools(puffs_tools.Tools(self.cfg), on, self.cfg, lambda **k: told.append(k))
        self.assertFalse(call.run("voice_note", {})[1])
        self.assertEqual(told, [{"vnote": True}])


del Base


if __name__ == "__main__":
    unittest.main()
