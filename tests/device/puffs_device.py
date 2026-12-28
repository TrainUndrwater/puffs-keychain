"""Drive a Puffs keychain from the Mac, for tests (firmware built with
CONFIG_PUFFS_TEST_HOOKS). Everything goes over Wi-Fi to the keychain's
/api/test routes and to the test bridge on this Mac (puffs_bridge.py --test).
No sound is ever played on the Mac: questions are made into files with the
macOS voice (say -o) and sent to the keychain as audio in place of its mics.

The token is read from ~/.config/puffs/config.json and never printed."""
from __future__ import annotations

import json
import os
import subprocess
import tempfile
import time
import urllib.error
import urllib.request
import wave
from pathlib import Path

CONFIG = Path("~/.config/puffs/config.json").expanduser()
CACHE = Path(__file__).with_name("audio-cache")   # made-up questions as 16 kHz PCM (git-ignored)


def _token() -> str:
    if os.environ.get("PUFFS_TOKEN"):
        return os.environ["PUFFS_TOKEN"]
    try:
        return json.loads(CONFIG.read_text()).get("token", "")
    except (OSError, ValueError):
        return ""


class Device:
    def __init__(self, host: str | None = None, bridge: str = "http://127.0.0.1:8790"):
        self.host = host or os.environ.get("PUFFS_HOST", "puffs.local")
        self.bridge = bridge
        self._tok = _token()

    # ---- keychain
    def _req(self, method: str, path: str, body: bytes | None = None, timeout: float = 15) -> bytes:
        req = urllib.request.Request(f"http://{self.host}{path}", data=body, method=method,
                                     headers={"X-Puffs-Token": self._tok})
        last = None
        for _ in range(3):
            try:
                with urllib.request.urlopen(req, timeout=timeout) as r:
                    return r.read()
            except urllib.error.HTTPError as e:
                return e.read()
            except (urllib.error.URLError, TimeoutError, ConnectionError, OSError) as e:
                last = e
                time.sleep(1.0)
        raise ConnectionError(f"keychain not answering: {last}")

    def cmd(self, command: str) -> dict:
        out = self._req("POST", "/api/test", command.encode())
        try:
            return json.loads(out)
        except ValueError:
            return {"ok": False, "raw": out[:200].decode(errors="replace")}

    # Gestures: every device test drives touches through these, never its own
    # command strings, so one change here covers every screen.
    def swipe(self, direction: str) -> dict:
        """A finger swipe fed in where real touches arrive: up, down, left or right."""
        if direction not in ("up", "down", "left", "right"):
            raise ValueError(direction)
        return self.cmd(f"swipe {direction}")

    def state(self) -> dict:
        return json.loads(self._req("GET", "/api/test/state"))

    def audio(self, pcm: bytes) -> None:
        self._req("PUT", "/api/test/audio", pcm, timeout=30)

    def reachable(self) -> bool:
        try:
            self.state()
            return True
        except Exception:
            return False

    def wait(self, pred, timeout: float, every: float = 0.25):
        """Polls the state until pred(state) is true; returns that state, or None."""
        end = time.time() + timeout
        while time.time() < end:
            try:
                st = self.state()
            except Exception:
                st = None
            if st and pred(st):
                return st
            time.sleep(every)
        return None

    def screenshot(self, out: Path) -> None:
        tool = Path(__file__).resolve().parents[2] / "tools" / "puffs_screen.py"
        subprocess.run(["python3", str(tool), str(out), "--host", self.host, "--round"],
                       check=False, capture_output=True)

    # ---- test bridge on this Mac
    def mock(self, mode: str = "echo", slow: float = 0, clear: bool = False) -> None:
        body = json.dumps({"mode": mode, "slow": slow, "minutes": 240, "clear": clear}).encode()
        urllib.request.urlopen(urllib.request.Request(self.bridge + "/test/mock", data=body, method="POST"),
                               timeout=5).read()

    def heard(self) -> list[dict]:
        with urllib.request.urlopen(self.bridge + "/test/heard", timeout=5) as r:
            return json.loads(r.read())["heard"]


# ---- made-up speech, as files only
def speech(text: str, rate: int = 185) -> bytes:
    """16 kHz mono PCM of the macOS voice saying text, written to a file (never
    played). Cached by text. A "|" in the text is a pause of 0.9 s there."""
    CACHE.mkdir(exist_ok=True)
    import hashlib
    key = hashlib.sha1(f"{rate}:{text}".encode()).hexdigest()[:16]
    f = CACHE / f"{key}.pcm"
    if f.exists():
        return f.read_bytes()
    parts = []
    for i, piece in enumerate(text.split("|")):
        if i:
            parts.append(silence(0.9))
        if piece.strip():
            parts.append(_say(piece.strip(), rate))
    pcm = b"".join(parts)
    f.write_bytes(pcm)
    return pcm


def _say(text: str, rate: int) -> bytes:
    with tempfile.TemporaryDirectory() as td:
        aiff, wav = Path(td) / "s.aiff", Path(td) / "s.wav"
        subprocess.run(["say", "-r", str(rate), "-o", str(aiff), text], check=True)   # to a file: silent
        subprocess.run(["afconvert", "-f", "WAVE", "-d", "LEI16@16000", "-c", "1", str(aiff), str(wav)], check=True)
        with wave.open(str(wav)) as w:
            pcm = w.readframes(w.getnframes())
    # a little louder, like someone close to the keychain
    import array
    a = array.array("h", pcm)
    peak = max(1, max(abs(x) for x in a))
    g = min(4.0, 14000 / peak)
    return array.array("h", (max(-32767, min(32767, int(x * g))) for x in a)).tobytes()


def silence(seconds: float) -> bytes:
    return bytes(2 * int(16000 * seconds))


def noise(seconds: float, level: int = 2500, seed: int = 1) -> bytes:
    """A steady hiss (a fan, a TV in the next room)."""
    import array
    import random
    r = random.Random(seed)
    return array.array("h", (r.randint(-level, level) for _ in range(int(16000 * seconds)))).tobytes()
