import json
"""The silent dictation check: times only, its own caps, and a missing transcript is flagged."""
import tempfile
import threading
import unittest
import wave
from pathlib import Path
from unittest import mock

import puffs_selftest_dictation as sd


class Ledger:
    monthly_usd = 0

    def __init__(self):
        self.usd = 0.0

    def spent(self):
        return self.usd

    def spend(self, u):
        self.usd += u


class Fake(sd._Timed):
    def __init__(self, transcribe=True):
        super().__init__("k", Ledger(), lambda t: ("", 0.0), lambda pcm: None, connect=lambda: None)
        self.transcribe, self.n = transcribe, 0

    def start(self):
        self.started = 1.0

    def hear(self, pcm):
        self.n += 1
        if self.t0 is not None and self.n % 20 == 0:
            if self.transcribe:
                self._event({"type": "session.input_transcript.delta", "delta": "words never kept"})
            self._event({"type": "session.output_transcript.delta", "delta": "reply"})

    def stop(self, reason=""):
        self.done.set()


class Dictation(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.TemporaryDirectory()
        a = Path(self.d.name)
        for n in ("ask", "stop", "after", "pause", "story", "greet"):
            with wave.open(str(a / f"{n}.wav"), "wb") as w:
                w.setnchannels(1); w.setsampwidth(2); w.setframerate(16000); w.writeframes(bytes(16000))
        self.p = mock.patch.object(sd, "AUDIO", a)
        self.p.start()
        self.sleep = mock.patch.object(sd.time, "sleep", lambda s: None)
        self.sleep.start()

    def tearDown(self):
        self.p.stop(); self.sleep.stop(); self.d.cleanup()

    def test_lead_cases_count_words(self):
        """2.6 s said while connecting, 1 word written down. Silence first, then the greeting."""
        heard = []
        class Lead(Fake):
            def hear(s2, pcm):
                heard.append(any(pcm))
                super().hear(pcm)
        res = sd.run(Ledger(), ["lead300", "lead0"], "low", key="k", day_file=Path(self.d.name) / "day.json",
                     make=lambda: Lead())
        r300, r0 = res["results"]
        self.assertEqual((r300["lead_ms"], r0["lead_ms"]), (300, 0))
        self.assertEqual(r300["spoken_words"], sd.GREET_WORDS)
        self.assertGreater(r300["you_words"], 0)
        self.assertNotIn("words never kept", json.dumps(res))   # counts only
        self.assertEqual(sd.GREET_WORDS, len(sd.GREET.split()))

    def test_times_no_words(self):
        res = sd.run(Ledger(), ["open"], "low", key="k", day_file=Path(self.d.name) / "day.json", make=lambda: Fake())
        r = res["results"][0]
        self.assertFalse(r["no_transcript"])
        self.assertIsNotNone(r["you_first_ms"])
        self.assertNotIn("words never kept", repr(res))

    def test_flags_no_transcript(self):
        res = sd.run(Ledger(), ["open"], "medium", key="k", day_file=Path(self.d.name) / "day.json",
                     make=lambda: Fake(transcribe=False))
        self.assertTrue(res["results"][0]["no_transcript"])
        self.assertEqual(res["results"][0]["eagerness"], "medium")

    def test_caps(self):
        day = Path(self.d.name) / "day.json"
        sd.st._add_today(0.49, day)
        res = sd.run(Ledger(), ["open"], "low", key="k", day_file=day, make=lambda: Fake())
        self.assertEqual(res["stopped"], "the test budget for today is used up")
        res = sd.run(Ledger(), ["open"], "loud", key="k", day_file=day, make=lambda: Fake())
        self.assertIn("eagerness", res["stopped"])
        res = sd.run(Ledger(), ["open"], "low", key="k", busy=lambda: True, day_file=Path(self.d.name) / "d2.json",
                     make=lambda: Fake())
        self.assertEqual(res["stopped"], "a call started")

    def test_eagerness_reaches_the_session(self):
        src = (Path(sd.__file__).parent / "puffs_live.py").read_text()
        self.assertIn('"speech_eagerness": getattr(self, "eagerness", EAGERNESS)', src)


class EventCases(unittest.TestCase):
    def test_same_text_as_the_firmware(self):
        import re
        fw = Path(__file__).resolve().parents[2] / "firmware" / "main"
        if not (fw / "live_logic.h").exists() or "LIVE_REPEAT_ASK" not in (fw / "live_logic.h").read_text():
            self.skipTest("this branch's firmware has no voice message yet (checked where it does)")
        dl = (fw / "draw_logic.c").read_text()
        self.assertIn("is finished and showing in Messages now. If they ask, it's done; don't call draw again for it.", dl)
        self.assertIn(sd.NOTE_LANDED.split(") ", 1)[1], "is finished and showing in Messages now. If they ask, it's done; "
                      "don't call draw again for it.")
        lh = (fw / "live_logic.h").read_text()
        i = lh.index("#define LIVE_REPEAT_ASK")
        txt = "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', lh[i:lh.index("#define LIVE_LOST_LINE")]))
        self.assertIn(sd.REPEAT_ASK, txt.replace('\\"', '"'))
