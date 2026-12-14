"""Voice tests: sound tags, tone, the voice list, and Chatterbox -> Kokoro fallback."""
import http.server
import io
import json
import sys
import tempfile
import threading
import unittest
import wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge as b  # noqa: E402


def wav16k(n=1600) -> bytes:
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(16000)
        w.writeframes(b"\x01\x00" * n)
    return buf.getvalue()


class FakeVoice:
    """A tiny voice server: answers `status` (200 or 503) and records requests."""

    def __init__(self, status=200, frames=1600):
        self.calls = []
        outer = self

        class H(http.server.BaseHTTPRequestHandler):
            def do_POST(self):
                body = self.rfile.read(int(self.headers.get("Content-Length", 0))).decode()
                outer.calls.append((self.path, body))
                if outer.status != 200:
                    self.send_error(outer.status)
                    return
                data = wav16k(frames)
                self.send_response(200)
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)

            def log_message(self, *a):
                pass

        self.status = status
        self.srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()
        self.url = f"http://127.0.0.1:{self.srv.server_address[1]}/tts"

    def close(self):
        self.srv.shutdown()
        self.srv.server_close()


class TagTest(unittest.TestCase):
    def test_strip_tags_for_screen_and_logs(self):
        self.assertEqual(b.strip_tags("[laugh] A dinosaur in socks [chuckle]! I love it."),
                         "A dinosaur in socks! I love it.")
        self.assertEqual(b.strip_tags("No tags here."), "No tags here.")

    def test_voice_text_keeps_known_tags_only(self):
        self.assertEqual(b.voice_text("[Laugh] Ha [bogus] socks? [sigh] ok", None),
                         "[laugh] Ha socks? [sigh] ok")

    def test_bedtime_is_whispered_once(self):
        self.assertEqual(b.voice_text("Goodnight.", "bedtime"), "[whispering] Goodnight.")
        self.assertEqual(b.voice_text("[whispering] Goodnight.", "bedtime"), "[whispering] Goodnight.")


class ToneTest(unittest.TestCase):
    def test_tone_arrives_before_say(self):
        r = b.ReplyReader()
        out = r.feed('{"state":"idle","show":"Socks!","done":true,"tone":"excited",'
                     '"say":"[laugh] A dinosaur in socks? That is the silliest thing ever. I love it!"}')
        self.assertEqual(r.meta["tone"], "excited")
        self.assertTrue(out[0].startswith("[laugh]"))

    def test_schema_asks_for_tone_first(self):
        keys = list(b.REPLY_SCHEMA["properties"])
        self.assertLess(keys.index("tone"), keys.index("say"))
        self.assertIn("tone", b.REPLY_SCHEMA["required"])


class VoiceListTest(unittest.TestCase):
    def setUp(self):
        self.old = b.VOICE_FILE
        b.VOICE_FILE = Path(tempfile.mkdtemp()) / "voice.json"

    def tearDown(self):
        b.VOICE_FILE = self.old

    def test_six_voices_with_juniper_default(self):
        self.assertLessEqual(len(b.VOICES), 6)
        self.assertEqual(b.current_voice(), "juniper")
        for vid, name, kokoro in b.VOICES:
            self.assertLess(len(vid), 24)
            self.assertLess(len(name), 20)
            self.assertRegex(kokoro, r"^[ab][fm]_[a-z]+$")

    def test_old_kokoro_pick_maps_to_new_voice(self):
        b.VOICE_FILE.write_text(json.dumps({"voice": "am_michael"}))
        self.assertEqual(b.current_voice(), "theo")
        b.VOICE_FILE.write_text(json.dumps({"voice": "hazel"}))
        self.assertEqual(b.current_voice(), "juniper")
        b.set_voice("marcus")
        self.assertEqual(b.current_voice(), "marcus")


class FallbackTest(unittest.TestCase):
    def setUp(self):
        self.old = b.VOICE_FILE
        b.VOICE_FILE = Path(tempfile.mkdtemp()) / "voice.json"
        b.set_voice("theo")

    def tearDown(self):
        b.VOICE_FILE = self.old

    def test_chatterbox_speaks_with_tags(self):
        cb, kk = FakeVoice(200), FakeVoice(200)
        try:
            cfg = {"tts": "chatterbox", "chatterbox_url": cb.url, "kokoro_url": kk.url}
            pcm = b.synthesize_pcm(cfg, "[laugh] Socks!", "happy")
            self.assertEqual(len(pcm), 3200)
            self.assertEqual(b.last_voice_source, "chatterbox")
            self.assertEqual(cb.calls, [("/tts?voice=theo", "[laugh] Socks!")])
            self.assertEqual(kk.calls, [])
        finally:
            cb.close()
            kk.close()

    def test_loading_chatterbox_falls_back_to_kokoro_without_tags(self):
        cb, kk = FakeVoice(503), FakeVoice(200)
        try:
            cfg = {"tts": "chatterbox", "chatterbox_url": cb.url, "kokoro_url": kk.url}
            b.synthesize_pcm(cfg, "[sigh] Okay, sleepyhead.", "bedtime")
            self.assertEqual(b.last_voice_source, "kokoro")
            self.assertEqual(kk.calls, [("/tts?voice=am_michael&speed=0.85", "Okay, sleepyhead.")])
        finally:
            cb.close()
            kk.close()


if __name__ == "__main__":
    unittest.main()


class SpeakableKeepsTags(unittest.TestCase):
    def test_closing_tag_survives(self):
        self.assertEqual(b.speakable("That's a hot dog! [laugh]"), "That's a hot dog! [laugh]")
        self.assertEqual(b.speakable('All done."}'), "All done.")



class TranscribeContext(unittest.TestCase):
    def test_last_reply_leads_the_prompt_then_fades(self):
        import puffs_sync as s
        s.set_context("If she's more of a listener, skip singing in front of people.")
        self.assertIn("singing", s.context_hint())
        s._context = (s._context[0], s._context[1] - s.CONTEXT_S - 1)
        self.assertEqual(s.context_hint(), "")

    def test_prompt_passed_to_whisper(self):
        import subprocess
        import puffs_sync as s
        seen = {}

        def fake_run(cmd, **kw):
            seen["cmd"] = cmd
            out = Path(cmd[cmd.index("-of") + 1]).with_suffix(".txt")
            out.write_text("she's a singer")
            return subprocess.CompletedProcess(cmd, 0)
        s.set_context("Do you like singing?")
        real = s.subprocess.run
        s.subprocess.run = fake_run
        try:
            text = s.transcribe({"whisper_bin": "w", "model": "m", "language": "en"}, Path("/x.wav"))
        finally:
            s.subprocess.run = real
            s.set_context("")
        prompt = seen["cmd"][seen["cmd"].index("--prompt") + 1]
        self.assertTrue(prompt.startswith("Do you like singing?"))
        self.assertIn("Puffs", prompt)
        self.assertEqual(text, "she's a singer")
