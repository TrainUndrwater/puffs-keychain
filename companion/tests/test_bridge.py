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
            self.assertEqual(frames[2][0], b"A")
            self.assertGreater(len(frames[2][1]), 1000)
        self.assertIn("What is two plus two? → Four.", (Path(self.cfg["vault"]) / "Puffs" / "Log.md").read_text())
        log = next((Path(self.cfg["vault"]) / "Puffs" / "Conversations").glob("*.md")).read_text()
        self.assertIn("What is two plus two?", log)
        self.assertIn("Four.", log)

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

    def test_echo_line(self):
        self.assertEqual(puffs_bridge.echo_line("Um, add milk to, uh, my shopping list"),
                         "Add milk to my shopping list")
        self.assertTrue(puffs_bridge.echo_line("word " * 40).endswith("..."))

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
        (t / "Puffs").mkdir()
        (t / "Puffs" / "Today.md").write_text("# Puffs\n- Take an umbrella — rain from 3 PM\n")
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
        f = Path(self.cfg["vault"]) / "Puffs" / "Today.md"
        f.parent.mkdir()
        f.write_text("Yesterday's idea")
        os.utime(f, (0, 0))
        self.assertIsNone(puffs_bridge.todays_suggestion(self.cfg))

    def test_speakable(self):
        self.assertEqual(puffs_bridge.speakable("**Hi** see [docs](https://x.y) - `ok`"), "Hi see docs - ok")


if __name__ == "__main__":
    unittest.main()
