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
    clock = None
    sync_states = []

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
        if self.path == "/api/files":
            return self._ok({"files": [{"name": k, "size": len(v)} for k, v in self.files.items()]})
        name = self.path.split("/api/files/", 1)[1]
        return self._ok(self.files[name], "audio/wav")

    def do_DELETE(self):
        if self._auth():
            self.files.pop(self.path.split("/api/files/", 1)[1])
            self._ok({"ok": True})

    def do_POST(self):
        if not self._auth():
            return
        if self.path.startswith("/api/time"):
            FakeDevice.clock = int(self.path.split("epoch=")[1])
        if self.path.startswith("/api/sync"):
            FakeDevice.sync_states.append(self.path.split("state=")[1])
        self._ok({"ok": True})


class SyncTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        t = Path(self.tmp.name)
        FakeDevice.files = {
            "20261208T171503Z_note.wav": wav_bytes(3),
            "20261208T172000Z_amb.wav": wav_bytes(5, fix_header=False),  # power-loss file
            "20261208T173000Z_amb.wav": wav_bytes(2),                    # just noise
        }
        FakeDevice.sync_states = []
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
                        token=TOKEN, vault=str(t / "vault"), audio_dir=str(t / "audio"),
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

        vault = Path(self.cfg["vault"]) / "Puffs"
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
        self.assertEqual(d.count("## "), 1, "noise-only clip should not add a section")

        # the power-loss file got its header repaired
        fixed = next(Path(self.cfg["audio_dir"]).rglob("20261208T172000Z_amb.wav")).read_bytes()
        self.assertEqual(struct.unpack_from("<I", fixed, 40)[0], len(fixed) - 44)

    def test_bad_token(self):
        dev = puffs_sync.Device(self.cfg["device"], "wrong-token")
        with self.assertRaises(puffs_sync.urllib.error.HTTPError):
            puffs_sync.sync_once(self.cfg, dev)


if __name__ == "__main__":
    unittest.main()
