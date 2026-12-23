"""Bridge test: fake keychain request -> fake whisper -> fake brain -> fake voice."""
import http.client
import json
import stat
import struct
import sys
import tempfile
import threading
import unittest
import http.server
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge  # noqa: E402
import puffs_sync  # noqa: E402
import puffs_forecast  # noqa: E402

# the tests never ask Open-Meteo: no location file
puffs_forecast.LOCATION_FILE = Path(tempfile.gettempdir()) / "puffs-test-no-weather.json"
puffs_forecast.CONFIG_FILE = Path(tempfile.gettempdir()) / "puffs-test-no-config.json"   # no real home_coords in tests

TOKEN = "test-token-1234567890"


def script(path: Path, body: str) -> str:
    path.write_text("#!/usr/bin/env python3\nimport sys\n" + body)
    path.chmod(path.stat().st_mode | stat.S_IEXEC)
    return str(path)


class BridgeTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        t = Path(self.tmp.name)
        whisper = script(t / "whisper-cli",
                         "a = sys.argv\nopen(a[a.index('-of') + 1] + '.txt', 'w').write('What is two plus two?\\n')\n")
        brain = script(t / "brain", "q = sys.stdin.read()\nprint('**Four.** You asked: ' + q)\n")
        voice = script(t / "voice",
                       "import wave\ntext = sys.stdin.read()\nw = wave.open(sys.argv[1], 'wb')\n"
                       "w.setnchannels(1); w.setsampwidth(2); w.setframerate(16000)\n"
                       "w.writeframes(b'\\x10\\x00' * (len(text) * 100)); w.close()\n")
        (t / "model.bin").write_bytes(b"x")
        self.cfg = dict(puffs_sync.DEFAULTS, **puffs_bridge.BRIDGE_DEFAULTS)
        self.cfg.update(token=TOKEN, vault=str(t / "vault"), whisper_bin=whisper, model=str(t / "model.bin"),
                        brain="command", brain_cmd=brain, tts="command", tts_cmd=voice + " {out}")
        Path(self.cfg["vault"]).mkdir()
        handler = puffs_bridge.make_handler(self.cfg, puffs_bridge.Brain(self.cfg))
        self.srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()

    def tearDown(self):
        self.srv.shutdown()
        self.srv.server_close()
        self.tmp.cleanup()

    def ask(self, token=TOKEN, chunked=False):
        question = puffs_bridge.clean_wav(b"\x00\x00" * 16000)
        c = http.client.HTTPConnection("127.0.0.1", self.srv.server_port, timeout=10)
        if chunked:   # like the keychain: streamed while BOOT is held
            body = iter([question[i:i + 4096] for i in range(0, len(question), 4096)])
            c.request("POST", "/ask", body=body, encode_chunked=True,
                      headers={"X-Puffs-Token": token, "Content-Type": "audio/wav", "Transfer-Encoding": "chunked"})
        else:
            c.request("POST", "/ask", body=question, headers={"X-Puffs-Token": token, "Content-Type": "audio/wav"})
        r = c.getresponse()
        return r.status, r.read()

    @staticmethod
    def frames(body):
        out, i = [], 0
        while i < len(body):
            kind, n = body[i:i + 1], int.from_bytes(body[i + 1:i + 4], "little")
            out.append((kind, body[i + 4:i + 4 + n]))
            i += 4 + n
        return out

    def test_ask(self):
        for chunked in (False, True):
            status, body = self.ask(chunked=chunked)
            self.assertEqual(status, 200)
            frames = self.frames(body)
            self.assertEqual(frames[0], (b"T", b"What is two plus two?"))   # the echo comes first
            self.assertEqual(frames[1][0], b"R")
            self.assertEqual(json.loads(frames[1][1]), {"state": "idle", "show": "Four.", "done": True})
            self.assertEqual(frames[2][0], b"W")   # the sentence's text and play time...
            ms, text = frames[2][1].decode().split("\t", 1)
            self.assertTrue(text.startswith("Four."))
            self.assertEqual(frames[3][0], b"A")   # ...then its audio, for the keychain's speaker
            self.assertGreater(len(frames[3][1]), 1000)
            self.assertEqual(int(ms), len(frames[3][1]) // 32)
        self.assertIn("What is two plus two? → Four.", (Path(self.cfg["vault"]) / "Log.md").read_text())
        # the day's file, not the folder's README.md: glob order is the file system's, and APFS put
        # README first on some dates (13 Dec, after UTC midnight), so the test read the README
        log = next(p for p in (Path(self.cfg["vault"]) / "Conversations").glob("*.md") if p.name != "README.md").read_text()
        self.assertIn("What is two plus two?", log)
        self.assertIn("Four.", log)

    def test_live_caption(self):
        calls = []
        def fake(path):
            calls.append(Path(path).stat().st_size)
            return "Um, what about my"
        live = puffs_bridge.LiveCaption(self.cfg, transcriber=fake, every=0.05)
        live.start("s1")
        live.feed("s1", b"\0" * 44)                  # the keychain's WAV header
        live.feed("s1", b"\0" * 32000)               # one second of audio
        import time
        for _ in range(100):
            if live.text("s1"):
                break
            time.sleep(0.02)
        self.assertEqual(live.text("s1"), "What about my")   # filler trimmed, like the echo
        self.assertEqual(calls[0], 44 + 32000)               # a valid WAV of the audio so far
        live.stop("s1")
        n = len(calls)
        live.feed("s1", b"\0" * 32000)
        time.sleep(0.2)
        self.assertEqual(len(calls), n, "no more whisper runs after you let go")
        self.assertEqual(live.text("nope"), "")

    def test_claude_code_tool_use_is_working(self):
        t = Path(self.tmp.name)
        fake = script(t / "claude",
            "import json\n"
            "print(json.dumps({'type': 'system'}))\n"
            "print(json.dumps({'type': 'assistant', 'message': {'content': [{'type': 'tool_use', 'name': 'Read'}]}}))\n"
            "print(json.dumps({'type': 'result', 'result': 'Added it. Anything else?', 'session_id': 'abc'}))\n")
        cfg = dict(self.cfg, brain="claude-code", claude_bin=fake)
        brain = puffs_bridge.Brain(cfg)
        events = list(brain.ask_stream("add milk"))
        self.assertEqual(events[0], ("pose", "working"))
        self.assertEqual(events[1], ("job", "Reading your notes"))   # the chip's label (Voice chat beta)
        self.assertEqual(" ".join(v for k, v in events if k == "say"), "Added it. Anything else?")
        self.assertEqual(brain.session_id, "abc")

    def test_job_labels_for_long_jobs(self):
        # Voice chat (beta): the "working" chip on home says what the Mac is doing (19 Dec)
        self.assertEqual(puffs_bridge.job_label("mail_search"), "Searching mail")
        self.assertEqual(puffs_bridge.job_label("calendar"), "Checking your calendar")
        self.assertEqual(puffs_bridge.job_label("web_search"), "Searching the web")
        self.assertEqual(puffs_bridge.job_label("mcp__x__WebSearch"), "Searching the web")
        self.assertIsNone(puffs_bridge.job_label("remember"))   # quick: no label, "Working on it"
        self.assertIsNone(puffs_bridge.job_label(None))
        for label in puffs_bridge.JOB_LABELS.values():
            self.assertLessEqual(len(label.encode()), 39, label)   # fits the keychain's buffer
        # the reply loop frames it as J, never as words to say
        src = Path(puffs_bridge.__file__).read_text()
        self.assertIn('self._frame(b"J", str(value).encode()[:39])', src)

    def test_partial_endpoint(self):
        c = http.client.HTTPConnection("127.0.0.1", self.srv.server_port, timeout=5)
        c.request("GET", "/partial?s=unknown", headers={"X-Puffs-Token": TOKEN})
        r = c.getresponse()
        self.assertEqual((r.status, r.read()), (200, b""))
        c.request("GET", "/partial?s=x", headers={"X-Puffs-Token": "wrong-token-123456789"})
        self.assertEqual(c.getresponse().status, 401)

    def test_reply_reader_streams(self):
        reply = json.dumps({"state": "saved", "show": "Added to Christmas list", "done": True,
                            "say": "Done! I added a Lego set to your Christmas list. Anything else you\u2019d like?"})
        r, events = puffs_bridge.ReplyReader(), []
        for i in range(0, len(reply), 7):          # arrives in small pieces
            for sentence in r.feed(reply[i:i + 7]):
                events.append(("say", sentence, r.meta is not None))
        meta, rest = r.finish()
        self.assertEqual(meta["show"], "Added to Christmas list")
        self.assertEqual(events[0], ("say", "Done! I added a Lego set to your Christmas list.", True))
        self.assertEqual(rest, ["Anything else you\u2019d like?"])

    def test_done_ping(self):
        jobs = puffs_bridge.Jobs()
        jobs.start("a", "Sorting notes")
        self.assertIsNone(puffs_bridge.status_payload(jobs)["done"])
        jobs.done("a")
        self.assertEqual(puffs_bridge.status_payload(jobs)["done"], {"seq": 1, "show": "Done: Sorting notes"})

    def test_status_hold(self):
        # the Mac speaks up (owner, 19 Dec): ?wait is capped, and the key ignores a job's ticking seconds
        self.assertEqual(puffs_bridge.hold_seconds({}), 0)
        self.assertEqual(puffs_bridge.hold_seconds({"wait": ["50"]}), 50)
        self.assertEqual(puffs_bridge.hold_seconds({"wait": ["9999"]}), puffs_bridge.STATUS_HOLD_MAX_S)
        self.assertEqual(puffs_bridge.hold_seconds({"wait": ["-3"]}), 0)
        self.assertEqual(puffs_bridge.hold_seconds({"wait": ["x"]}), 0)
        self.assertLess(puffs_bridge.STATUS_HOLD_MAX_S + 8, 120)   # inside the signed request's 120 s
        a = {"tasks": [{"name": "Sorting notes", "seconds": 3}], "weather": None, "suggestion": None, "done": None}
        b = dict(a, tasks=[{"name": "Sorting notes", "seconds": 9}])
        self.assertEqual(puffs_bridge.status_key(a), puffs_bridge.status_key(b))
        self.assertNotEqual(puffs_bridge.status_key(a), puffs_bridge.status_key(dict(a, camera="c123")))
        self.assertNotEqual(puffs_bridge.status_key(a), puffs_bridge.status_key(dict(a, ota={"size": 1, "sha256": "x"})))
        self.assertEqual(puffs_bridge.status_key(a), puffs_bridge.status_key(dict(a, v="abc", held=True)))
        self.assertRegex(puffs_bridge.status_key(a), r"^[0-9a-f]{12}$")   # the keychain takes hex up to 16

    def test_echo_line(self):
        self.assertEqual(puffs_bridge.echo_line("Um, add milk to, uh, my shopping list"),
                         "Add milk to my shopping list")
        self.assertFalse(puffs_bridge.echo_line("word " * 100).endswith("..."))   # a dictated email shows whole (2400)
        self.assertTrue(puffs_bridge.echo_line("word " * 600).endswith("..."))

    def test_sentences(self):
        done, rest = puffs_bridge.take_sentences("It's 58 degrees and raining. Take an umbrella. Also a")
        self.assertEqual(done, ["It's 58 degrees and raining."])
        self.assertEqual(rest, "Take an umbrella. Also a")
        self.assertEqual(puffs_bridge.split_sentences("Hi. Yes."), ["Hi. Yes."])

    def test_bad_token(self):
        self.assertEqual(self.ask("nope")[0], 401)

    def get_status(self, token=TOKEN):
        import json
        c = http.client.HTTPConnection("127.0.0.1", self.srv.server_address[1], timeout=10)
        c.request("GET", "/status", headers={"X-Puffs-Token": token})
        r = c.getresponse()
        body = r.read()
        return r.status, (json.loads(body) if r.status == 200 else body)

    def test_jobs_show_on_status(self):
        cfg = dict(self.cfg, bridge_port=self.srv.server_address[1])
        self.assertEqual(self.get_status()[1]["tasks"], [])
        rc = puffs_bridge.run_job(cfg, "backup", [sys.executable, "-c",
            "import json,urllib.request as u;"
            f"r=u.Request('http://127.0.0.1:{cfg['bridge_port']}/status',headers={{'X-Puffs-Token':'{TOKEN}'}});"
            "t=json.load(u.urlopen(r))['tasks'];"
            "raise SystemExit(0 if t and t[0]['name']=='backup' else 3)"])
        self.assertEqual(rc, 0)   # the job saw itself listed while running
        self.assertEqual(self.get_status()[1]["tasks"], [])

    def test_status_needs_token(self):
        self.assertEqual(self.get_status("nope")[0], 401)

    def test_weather_and_suggestion_on_status(self):
        t = Path(self.cfg["vault"])
        (t / "Today.md").write_text("# Puffs\n- Take an umbrella — rain from 3 PM\n")
        self.cfg["weather_cmd"] = "printf '%s' '{\"condition\":\"Rain\",\"temp\":\"58°F\",\"rain\":\"80\"}' > {out}"
        w = puffs_bridge.Weather(self.cfg)
        self.assertEqual(w.refresh()["kind"], "rain")
        self.srv.RequestHandlerClass = puffs_bridge.make_handler(self.cfg, puffs_bridge.Brain(self.cfg), None, w)
        status = self.get_status()[1]
        self.assertEqual(status["weather"], {"kind": "rain", "text": "58F, Rain"})
        self.assertEqual(status["suggestion"], "Take an umbrella - rain from 3 PM")
        self.assertIn("58°F, Rain", w.for_claude())

    def test_parse_weather(self):
        w = puffs_bridge.parse_weather("Condition: Partly Cloudy\nTemp: 61\nRain: 0.7")
        self.assertEqual((w["kind"], w["text"]), ("rain", "61°, Partly Cloudy, 70% rain"))
        self.assertEqual(puffs_bridge.parse_weather("Snow showers")["kind"], "snow")
        self.assertIsNone(puffs_bridge.parse_weather("  "))

    def test_old_suggestion_ignored(self):
        import os
        f = Path(self.cfg["vault"]) / "Today.md"
        f.parent.mkdir(exist_ok=True)
        f.write_text("Yesterday's idea")
        os.utime(f, (0, 0))
        self.assertIsNone(puffs_bridge.todays_suggestion(self.cfg))

    def test_speakable(self):
        self.assertEqual(puffs_bridge.speakable("**Hi** see [docs](https://x.y) - `ok`"), "Hi see docs - ok")


if __name__ == "__main__":
    unittest.main()


class ForecastTest(unittest.TestCase):
    def test_build_card(self):
        hours = [f"2026-12-10T{h:02d}:00" for h in range(24)] + [f"2026-12-11T{h:02d}:00" for h in range(24)]
        data = {
            "current": {"time": "2026-12-10T07:30", "temperature_2m": 44.4, "weather_code": 61},
            "hourly": {"time": hours, "temperature_2m": [40 + i % 10 for i in range(48)],
                       "weather_code": [3] * 48, "precipitation_probability": [70] * 48},
            "daily": {"time": ["2026-12-10", "2026-12-11", "2026-12-12", "2026-12-13", "2026-12-14", "2026-12-15"],
                      "temperature_2m_max": [47, 50, 51, 49, 48, 46], "temperature_2m_min": [39, 40, 41, 38, 37, 36],
                      "weather_code": [61, 2, 0, 71, 95, 45]},
        }
        w = puffs_forecast.build(data, "Town")
        c = w["card"]
        self.assertEqual((c["temp"], c["cond"], c["kind"], c["hi"], c["lo"]), (44, "Light Rain", "rain", 47, 39))
        self.assertNotIn("hourly", c)   # Glance card (19 Dec): no hours on the keychain
        self.assertIn("Coming hours: 8AM", w["claude"])   # Claude still gets them
        self.assertEqual([d["d"] for d in c["daily"]], ["Today", "Fri", "Sat"])   # 3 days on the card
        self.assertEqual([d["k"] for d in c["daily"]], ["rain", "partly", "sun"])
        self.assertIn("Mon 37-48", w["claude"])   # Claude still gets all 5 days
        self.assertEqual(w["kind"], "rain")

    def test_hours_start_now_days_today(self):
        hours = [f"2026-12-10T{h:02d}:00" for h in range(24)] + [f"2026-12-11T{h:02d}:00" for h in range(24)]
        data = {
            "current": {"time": "2026-12-10T04:00", "temperature_2m": 40, "weather_code": 3},
            "hourly": {"time": hours, "temperature_2m": list(range(48)), "weather_code": [3] * 48},
            "daily": {"time": ["2026-12-09", "2026-12-10", "2026-12-11", "2026-12-12", "2026-12-13", "2026-12-14"],
                      "temperature_2m_max": [1, 2, 3, 4, 5, 6], "temperature_2m_min": [0, 1, 2, 3, 4, 5],
                      "weather_code": [3] * 6},
        }
        import datetime as dt
        w = puffs_forecast.build(data, "T", dt.datetime(2026, 12, 10, 9, 40))
        c = w["card"]
        self.assertIn("Coming hours: 10AM 10°", w["claude"])   # the hours start at this hour
        self.assertEqual(c["daily"][0]["d"], "Today")
        self.assertEqual(c["daily"][0]["hi"], 2)


class ForecastCodesTest(unittest.TestCase):
    ALL = [0, 1, 2, 3, 45, 48, *range(51, 58), *range(61, 68), *range(71, 78), 80, 81, 82, 85, 86, 95, 96, 99]

    def test_every_code_has_an_icon(self):
        for c in self.ALL:
            for day in (True, False):
                for wind in (None, 5, 25):
                    kind, words = puffs_forecast.code(c, day, wind)
                    self.assertIn(kind, puffs_forecast.ICONS, (c, day, wind))
                    self.assertTrue(words, c)

    def test_night_and_wind(self):
        self.assertEqual(puffs_forecast.code(0, False)[0], "moon")
        self.assertEqual(puffs_forecast.code(2, False)[0], "partly_night")
        self.assertEqual(puffs_forecast.code(3, True, 25), ("wind", "Windy"))
        self.assertEqual(puffs_forecast.code(63, True, 25)[0], "rain")   # rain wins over wind
        self.assertEqual(puffs_forecast.code(65)[0], "heavy_rain")
        self.assertEqual(puffs_forecast.code(66)[0], "sleet")
        self.assertEqual(puffs_forecast.code(53)[0], "drizzle")
