#!/usr/bin/env python3
"""
Puffs' main voice: Chatterbox Turbo (Resemble AI, MIT) on Apple's MLX, kept
warm beside the bridge so each sentence comes back fast.

    companion/.venv-voice/bin/python -I companion/chatterbox_server.py

Listens on 127.0.0.1 only (default port 8768). POST /tts?voice=<id> with the
sentence as the body; the answer is a 16 kHz mono 16-bit WAV, what the
keychain plays. The text may carry Chatterbox's own sound tags ([laugh],
[chuckle], [sigh], [gasp], [whispering]); any other [tag] is dropped.

Voices: "juniper" is the model's built-in voice (unless juniper.wav is given). Every other voice is a short
reference clip, <voices dir>/<id>.wav (5-15 s of clean speech), which
Chatterbox copies; each clip is read once and kept in memory.

Memory: the model takes a few GB while loaded, so it unloads after
--idle minutes with no requests (default 10). While it is unloaded, or still
loading, /tts answers 503 at once and starts loading in the background: the
bridge speaks that sentence with Kokoro instead, so nobody waits.

The weights come from the local Hugging Face cache only (HF_HUB_OFFLINE=1):
mlx-community/chatterbox-turbo-fp16 and mlx-community/S3TokenizerV2,
pinned in the README.
"""
import argparse
import gc
import http.server
import io
import json
import os
import re
import sys
import threading
import time
import wave
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))   # -I leaves the script's folder off the path
import speaker_eq  # noqa: E402

OUT_RATE = 16000
MODEL_REPO = "mlx-community/chatterbox-turbo-fp16"
MODEL_REV = "b2d0a13aa7cfff0a06d9acb247ae91c8f19a6d75"
TAGS = ("laugh", "chuckle", "sigh", "gasp", "whispering")
_TAG = re.compile(r"\[([a-z ]{2,20})\]")


def clean_tags(text: str) -> str:
    """Keep the sound tags Chatterbox Turbo knows; drop any other [tag]."""
    text = _TAG.sub(lambda m: m.group(0) if m.group(1) in TAGS else " ", text)
    return re.sub(r"\s+", " ", text).strip()


def to_16k(audio: np.ndarray, rate: int) -> np.ndarray:
    """Proper (filtered) resampling: plain interpolation dulled the 5-8 kHz air and breath."""
    from math import gcd
    from scipy.signal import resample_poly
    g = gcd(OUT_RATE, rate)
    x = resample_poly(audio, OUT_RATE // g, rate // g) if rate != OUT_RATE else audio
    return x


def pcm16(x: np.ndarray) -> bytes:
    return (np.clip(x, -1, 1) * 32767).astype("<i2").tobytes()


def wav_bytes(pcm: bytes) -> bytes:
    b = io.BytesIO()
    with wave.open(b, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(OUT_RATE)
        w.writeframes(pcm)
    return b.getvalue()


class Voice:
    """The model, loaded on demand and dropped after a quiet spell."""

    def __init__(self, voices_dir: Path, idle_s: float, temperature: float = 0.8, eq: dict | None = None):
        self.eq = eq   # speaker_eq settings, None = off
        self.voices_dir = voices_dir
        self.temperature = temperature
        self.idle_s = idle_s
        self.model = None
        self.default_conds = None
        self.conds: dict[str, object] = {}
        self.lock = threading.Lock()        # one generation at a time (MLX isn't thread-safe)
        self.loading = threading.Event()
        self.last = time.monotonic()
        threading.Thread(target=self._reaper, daemon=True).start()

    def _model_path(self) -> str:
        p = (Path(os.environ["HF_HOME"]) / "hub" / ("models--" + MODEL_REPO.replace("/", "--"))
             / "snapshots" / MODEL_REV)
        if not (p / "model.safetensors").exists():
            raise FileNotFoundError(f"{MODEL_REPO}@{MODEL_REV[:10]} not downloaded (see README)")
        return str(p)

    def load(self) -> None:
        if self.model is not None or self.loading.is_set():
            return
        self.loading.set()
        try:
            t0 = time.monotonic()
            from mlx_audio.tts.utils import load_model
            m = load_model(self._model_path())
            for _ in m.generate(text="Ready."):   # warm the Metal kernels
                pass
            with self.lock:
                self.model, self.default_conds, self.conds = m, m._conds, {}
                self.last = time.monotonic()
            print(f"[chatterbox] loaded in {time.monotonic() - t0:.1f}s", flush=True)
        except Exception as e:
            print(f"[chatterbox] load failed: {e.__class__.__name__}: {e}", flush=True)
        finally:
            self.loading.clear()

    def load_soon(self) -> None:
        if self.model is None and not self.loading.is_set():
            threading.Thread(target=self.load, daemon=True).start()

    def _reaper(self) -> None:
        while True:
            time.sleep(30)
            if self.model is not None and time.monotonic() - self.last > self.idle_s:
                self.unload("idle")

    def unload(self, why: str) -> None:
        """Drop the model and give its memory back (idle, or the Mac app's Free memory)."""
        if self.model is None:
            return
        with self.lock:
            self.model = self.default_conds = None
            self.conds = {}
        import mlx.core as mx
        gc.collect()
        mx.clear_cache()
        print(f"[chatterbox] {why}: unloaded", flush=True)

    def _conds_for(self, voice: str):
        if not re.fullmatch(r"[a-z0-9_-]{1,23}", voice):
            return self.default_conds
        if voice not in self.conds:
            clip = self.voices_dir / f"{voice}.wav"
            if not clip.exists():   # Juniper: the model's own voice unless a clip is given
                if voice != "juniper":
                    print(f"[chatterbox] no clip for {voice}; built-in voice", flush=True)
                return self.default_conds
            self.conds[voice] = self.model._build_conditionals(str(clip))
        return self.conds[voice]

    def speak(self, text: str, voice: str, temperature: float | None = None, eq: bool = True) -> bytes | None:
        """16 kHz PCM, or None while the model isn't loaded (and starts it)."""
        self.last = time.monotonic()
        if self.model is None:
            self.load_soon()
            return None
        import mlx.core as mx
        with self.lock:
            m = self.model
            if m is None:
                return None
            # a whisper only holds when the voice copies a whispered clip: <voice>-whisper.wav
            whisper = "[whispering]" in text and (self.voices_dir / f"{voice}-whisper.wav").exists()
            m._conds = self._conds_for(f"{voice}-whisper" if whisper else voice)
            parts = [np.array(r.audio, dtype=np.float32).reshape(-1)
                     for r in m.generate(text=clean_tags(text) or ".",
                                         temperature=temperature or self.temperature)]
            m._conds = self.default_conds
            mx.clear_cache()
            self.last = time.monotonic()
            rate = m.sample_rate
        audio = np.concatenate(parts) if parts else np.zeros(1, np.float32)
        x = to_16k(audio, rate)
        if eq and self.eq:
            x = speaker_eq.shape(x, self.eq)
        return pcm16(x)


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8768)
    ap.add_argument("--voices", default=str(Path("~/.config/puffs/voices").expanduser()))
    ap.add_argument("--idle", type=float, default=10, help="minutes without asks before unloading")
    ap.add_argument("--eq", default="warm", help="speaker shaping preset: warm, warm_bass, clear, keychain or off")
    ap.add_argument("--eq-gains", default="", help='JSON overrides, e.g. {"warmth_db": 5}')
    ap.add_argument("--temperature", type=float, default=0.8,
                    help="sampling: higher = livelier and less even, lower = steadier")
    ap.add_argument("--models", default=str(Path("~/Puffs/voice-models").expanduser()),
                    help="Hugging Face cache that holds the pinned weights")
    a = ap.parse_args()
    os.environ["HF_HOME"] = a.models          # before huggingface_hub is imported
    os.environ.setdefault("HF_HUB_OFFLINE", "1")
    os.environ.setdefault("HF_HUB_DISABLE_TELEMETRY", "1")
    try:
        gains = json.loads(a.eq_gains) if a.eq_gains else {}
    except ValueError:
        gains = {}
    v = Voice(Path(a.voices), a.idle * 60, a.temperature, speaker_eq.settings(a.eq, gains))
    v.load_soon()   # warm at start, like Kokoro

    class H(http.server.BaseHTTPRequestHandler):
        def do_GET(self):   # /status: is the model loaded?
            if self.path != "/status":
                self.send_error(404)
                return
            body = b"loaded" if v.model is not None else (b"loading" if v.loading.is_set() else b"unloaded")
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_POST(self):
            path, _, query = self.path.partition("?")
            if path not in ("/tts", "/warm", "/unload"):
                self.send_error(404)
                return
            if path == "/unload":   # the Mac app's Free memory button (18 Dec); the next ask reloads it
                v.unload("asked")
                self.send_response(204)
                self.end_headers()
                return
            n = int(self.headers.get("Content-Length", 0))
            text = self.rfile.read(min(n, 4000)).decode("utf-8", "replace").strip()
            if path == "/warm":   # an ask is coming: load now if it's unloaded
                v.last = time.monotonic()
                v.load_soon()
                self.send_response(204)
                self.end_headers()
                return
            from urllib.parse import parse_qs
            q = parse_qs(query)
            voice = q.get("voice", ["juniper"])[0]
            try:   # ?temp=0.95 tries a livelier read for one sentence
                temp = min(1.2, max(0.5, float(q["temp"][0]))) if "temp" in q else None
            except ValueError:
                temp = None
            eq = q.get("eq", ["on"])[0] != "off"   # ?eq=off: the plain voice, for listening tests
            t0 = time.monotonic()
            try:
                pcm = v.speak(text, voice, temp, eq)
            except Exception as e:
                print(f"[chatterbox] failed: {e.__class__.__name__}: {e}", flush=True)
                self.send_error(500)
                return
            if pcm is None:
                self.send_error(503, "loading")
                return
            body = wav_bytes(pcm)
            print(f"[chatterbox] {voice}: {len(text)} chars in {time.monotonic() - t0:.2f}s", flush=True)
            self.send_response(200)
            self.send_header("Content-Type", "audio/wav")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *args):
            pass

    print(f"[chatterbox] listening on 127.0.0.1:{a.port}", flush=True)
    http.server.ThreadingHTTPServer(("127.0.0.1", a.port), H).serve_forever()


if __name__ == "__main__":
    main()
