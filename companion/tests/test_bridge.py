"""Bridge test: fake keychain request -> fake whisper -> fake brain -> fake voice."""
import http.client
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

    def ask(self, token=TOKEN):
        question = puffs_bridge.clean_wav(b"\x00\x00" * 16000)
        c = http.client.HTTPConnection("127.0.0.1", self.srv.server_port, timeout=10)
        c.request("POST", "/ask", body=question, headers={"X-Puffs-Token": token, "Content-Type": "audio/wav"})
        r = c.getresponse()
        return r.status, r.read()

    def test_ask(self):
        status, body = self.ask()
        self.assertEqual(status, 200)
        self.assertEqual(body[:4], b"RIFF")
        self.assertEqual(struct.unpack_from("<I", body, 24)[0], 16000)
        self.assertEqual(struct.unpack_from("<I", body, 40)[0], len(body) - 44)
        log = next((Path(self.cfg["vault"]) / "Puffs" / "Conversations").glob("*.md")).read_text()
        self.assertIn("What is two plus two?", log)
        self.assertIn("Four.", log)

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
