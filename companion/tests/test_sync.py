"""End-to-end test of puffs_sync against a fake device and a fake whisper.

    python3 -m unittest discover -s companion/tests
"""
import http.server
import json
import os
import stat
import struct
import sys
import tempfile
import threading
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_sync  # noqa: E402

TOKEN = "test-token-1234567890"


def wav_bytes(seconds: float, rate=16000, fix_header=True) -> bytes:
    data = b"\x01\x00" * int(seconds * rate)
    n = len(data) if fix_header else 0
    head = b"RIFF" + struct.pack("<I", 36 + n) + b"WAVEfmt " + struct.pack(
        "<IHHIIHH", 16, 1, 1, rate, rate * 2, 2, 16) + b"data" + struct.pack("<I", n)
    return head + data


class FakeDevice(http.server.BaseHTTPRequestHandler):
    files = {}
    chat = None
    clock = None
    sync_states = []
    pages, vnote_code = [], 200

    def log_message(self, *a):
        pass

    def _ok(self, body, ctype="application/json"):
        if isinstance(body, (dict, list)):
            body = json.dumps(body).encode()
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _auth(self):
        if self.headers.get("X-Puffs-Token") != TOKEN:
            self.send_error(401)
            return False
        return True

    def do_GET(self):
        if not self._auth():
            return
        if self.path == "/api/status":
            return self._ok({"battery_percent": 80, "files_waiting": len(self.files), "sd_free_mb": 30000})
        if self.path == "/api/chat":
            if FakeDevice.chat is None:
                return self.send_error(404)
            return self._ok(FakeDevice.chat, "text/plain")
        if self.path == "/api/files":
            return self._ok({"files": [{"name": k, "size": len(v)} for k, v in self.files.items()]})
        name = self.path.split("/api/files/", 1)[1]
        return self._ok(self.files[name], "audio/wav")

    def do_DELETE(self):
        if self._auth():
            self.files.pop(self.path.split("/api/files/", 1)[1])
            self._ok({"ok": True})

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length") or 0))
        if not self._auth():
            return
        if self.path == "/api/vnote":
            if FakeDevice.vnote_code != 200:
                return self.send_error(FakeDevice.vnote_code)
            FakeDevice.pages.append(json.loads(body))
        if self.path.startswith("/api/time"):
            FakeDevice.clock = int(self.path.split("epoch=")[1])
        if self.path.startswith("/api/sync"):
            FakeDevice.sync_states.append(self.path.split("state=")[1])
        self._ok({"ok": True})


class SyncTest(unittest.TestCase):
    def setUp(self):
        # the fake keychain takes the plain token: never read the live config's home_link (18 Dec:
        # sealing the real link made these tests 401)
        import puffs_away
        puffs_away._stays = False
        self.tmp = tempfile.TemporaryDirectory()
        t = Path(self.tmp.name)
        FakeDevice.files = {
            "20261208T171503Z_note.wav": wav_bytes(3),
            "20261208T172000Z_amb.wav": wav_bytes(5, fix_header=False),  # power-loss file
            "20261208T173000Z_amb.wav": wav_bytes(2),                    # just noise
        }
        FakeDevice.sync_states = []
        FakeDevice.pages, FakeDevice.vnote_code = [], 200
        self.srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), FakeDevice)
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()

        # fake whisper-cli: writes a transcript to <-of>.txt
        whisper = t / "whisper-cli"
        whisper.write_text(
            "#!/usr/bin/env python3\n"
            "import sys\n"
            "a = sys.argv\n"
            "out = a[a.index('-of') + 1]\n"
            "wav = a[a.index('-f') + 1]\n"
            "text = '[BLANK_AUDIO]' if '173000' in wav else ('Buy oat milk.' if 'note' in wav else 'We talked about the trip.')\n"
            "open(out + '.txt', 'w').write(text + '\\n')\n")
        whisper.chmod(whisper.stat().st_mode | stat.S_IEXEC)
        model = t / "model.bin"
        model.write_bytes(b"x")
        self.cfg = dict(puffs_sync.DEFAULTS, device=f"http://127.0.0.1:{self.srv.server_port}",
                        token=TOKEN, vault=str(t / "vault"), folder="Puffs", audio_dir=str(t / "audio"),
                        whisper_bin=str(whisper), model=str(model))

    def tearDown(self):
        self.srv.shutdown()
        self.srv.server_close()
        self.tmp.cleanup()

    def test_full_sync(self):
        dev = puffs_sync.Device(self.cfg["device"], TOKEN)
        n = puffs_sync.sync_once(self.cfg, dev)
        self.assertEqual(n, 3)
        self.assertEqual(FakeDevice.files, {}, "device should be emptied")
        self.assertEqual(FakeDevice.sync_states, ["begin", "end"])
        self.assertIsNotNone(FakeDevice.clock)

        vault = Path(self.cfg["vault"]) / self.cfg["folder"]
        notes = list((vault / "Notes").glob("*.md"))
        self.assertEqual(len(notes), 1)
        note = notes[0].read_text()
        self.assertIn("Buy oat milk.", note)
        self.assertIn("type: puffs-note", note)
        self.assertIn("duration_s: 3", note)

        daily = list((vault / "Daily").glob("*.md"))
        self.assertEqual(len(daily), 1)
        d = daily[0].read_text()
        self.assertIn("We talked about the trip.", d)
        self.assertNotIn("BLANK_AUDIO", d)
        self.assertEqual(d.count("## "), 2, "one ambient section + one note link; noise adds nothing")
        # the note's time is local (this test runs in any timezone)
        self.assertRegex(d, r"note: \[\[2026-12-0[78] \d{6} Buy oat milk\]\]")   # a short note is its own title

        # the power-loss file got its header repaired
        fixed = next(Path(self.cfg["audio_dir"]).rglob("20261208T172000Z_amb.wav")).read_bytes()
        self.assertEqual(struct.unpack_from("<I", fixed, 40)[0], len(fixed) - 44)

    def test_meeting_summary(self):
        fake = {"title": "Trip planning: Lisbon", "summary": ["Picked dates", "Booked nothing yet"],
                "decisions": ["Go in March"],
                "action_items": [{"task": "Book the ferry", "owner": "Sam", "due": "Friday"},
                                 {"task": "Pack", "owner": "", "due": ""}]}
        cfg = dict(self.cfg, summarize="claude", summary_min_words=3)
        orig = puffs_sync.claude_summary
        puffs_sync.claude_summary = lambda c, t: fake
        try:
            title, md = puffs_sync.summarize(cfg, "we planned the trip to Lisbon in March")
            self.assertEqual(puffs_sync.summarize(dict(cfg, summarize="off"), "a b c d"), ("", ""))
            self.assertEqual(puffs_sync.summarize(dict(cfg, summary_min_words=99), "a b c"), ("", ""))
        finally:
            puffs_sync.claude_summary = orig
        self.assertEqual(title, "Trip planning: Lisbon")
        self.assertIn("## Action items\n- [ ] Book the ferry (Sam, due Friday)\n- [ ] Pack", md)
        self.assertIn("## Decisions\n- Go in March", md)
        import datetime as dt
        out = puffs_sync.write_note(cfg, dt.datetime(2026, 12, 8, 9, 30), 600, "transcript here",
                                    Path("/x.wav"), md, title)
        self.assertEqual(out.name, "2026-12-08 093000 Trip planning Lisbon.md")
        body = out.read_text()
        self.assertLess(body.index("## Summary"), body.index("## Transcript"))
        self.assertIn("meeting]", body)

    def test_summary_failure_keeps_transcript(self):
        def boom(c, t): raise RuntimeError("offline")
        orig = puffs_sync.claude_summary
        puffs_sync.claude_summary = boom
        try:
            self.assertEqual(puffs_sync.summarize(dict(self.cfg, summarize="claude", summary_min_words=1), "hi there"), ("", ""))
        finally:
            puffs_sync.claude_summary = orig

    def test_chat_history_backup(self):
        dev = puffs_sync.Device(self.cfg["device"], TOKEN)
        dest = Path(self.cfg["vault"]) / self.cfg["folder"] / "Keychain" / "chat.txt"
        FakeDevice.chat = None
        self.assertIsNone(puffs_sync.backup_chat(self.cfg, dev))   # none yet: nothing written
        self.assertFalse(dest.exists())
        FakeDevice.chat = b"T 1765000000\nY hi\nC hello\n"
        self.assertEqual(puffs_sync.backup_chat(self.cfg, dev), dest)
        self.assertEqual(dest.read_bytes(), FakeDevice.chat)
        FakeDevice.chat += b"Y again\nC sure\n"
        puffs_sync.backup_chat(self.cfg, dev)
        self.assertEqual(dest.read_bytes(), FakeDevice.chat)
        self.assertEqual(dest.with_name("chat.prev.txt").read_bytes(), b"T 1765000000\nY hi\nC hello\n")
        FakeDevice.chat = None

    def test_bad_token(self):
        dev = puffs_sync.Device(self.cfg["device"], "wrong-token")
        with self.assertRaises(puffs_sync.urllib.error.HTTPError):
            puffs_sync.sync_once(self.cfg, dev)


if __name__ == "__main__":
    unittest.main()


class HallucinationTest(unittest.TestCase):
    def test_silence_phrases_and_repeats_dropped(self):
        from puffs_sync import is_hallucination as h
        for t in ["Just, just, just, just.", "Thank you for watching!", "you", "Bye."]:
            self.assertTrue(h(t), t)
        for t in ["What is the weather?", "no no no", "Remind me to buy milk", "okay okay", ""]:
            self.assertFalse(h(t), t)
