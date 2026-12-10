#!/usr/bin/env python3
"""
A small local voice server for the Puffs bridge: Kokoro (hexgrad, Apache-2.0)
kept warm in memory, so each sentence comes back fast.

    companion/.venv-tts/bin/python companion/kokoro_server.py

Listens on 127.0.0.1 only (default port 8766). POST /tts with the text as the
body; the answer is a 16 kHz mono 16-bit WAV, what the keychain plays.
The bridge uses it when config has "tts": "kokoro", and falls back to the
Mac's own voice if this server is down or slow.
"""
import argparse
import http.server
import io
import re
import urllib.parse
import time
import wave

import numpy as np
from kokoro import KPipeline

OUT_RATE = 16000
KOKORO_RATE = 24000


def to_16k(audio: np.ndarray) -> bytes:
    """24 kHz float -> 16 kHz int16 (linear resample: plenty for a tiny speaker)."""
    n_out = int(len(audio) * OUT_RATE / KOKORO_RATE)
    x = np.interp(np.linspace(0, len(audio) - 1, n_out), np.arange(len(audio)), audio)
    return (np.clip(x, -1, 1) * 32767).astype("<i2").tobytes()


def wav_bytes(pcm: bytes) -> bytes:
    b = io.BytesIO()
    with wave.open(b, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(OUT_RATE)
        w.writeframes(pcm)
    return b.getvalue()


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8766)
    ap.add_argument("--voice", default="af_heart")
    ap.add_argument("--speed", type=float, default=1.0)
    a = ap.parse_args()

    pipes = {"a": KPipeline(lang_code="a")}   # American English; British ("b") loads when first asked
    list(pipes["a"]("Ready.", voice=a.voice))   # warm up: loads the model and the voice

    def pipe_for(voice: str):
        lang = voice[0] if voice[:1] in ("a", "b") else "a"
        if lang not in pipes:
            pipes[lang] = KPipeline(lang_code=lang, repo_id="hexgrad/Kokoro-82M", model=pipes["a"].model)   # same model, other accent
        return pipes[lang]

    class H(http.server.BaseHTTPRequestHandler):
        def do_POST(self):
            path, _, query = self.path.partition("?")
            if path != "/tts":
                self.send_error(404)
                return
            # ?voice=af_bella: one of Kokoro's voice packs (name checked; unknown falls back)
            q = urllib.parse.parse_qs(query)
            voice = q.get("voice", [a.voice])[0]
            try:   # ?speed=0.85: slower for bedtime, a touch quicker when excited
                speed = min(1.3, max(0.7, float(q.get("speed", [a.speed])[0])))
            except ValueError:
                speed = a.speed
            if not re.fullmatch(r"[ab][fm]_[a-z]{2,20}", voice):
                voice = a.voice
            text = self.rfile.read(int(self.headers.get("Content-Length", 0))).decode("utf-8", "replace").strip()
            t0 = time.monotonic()
            try:
                parts = [r.audio.numpy() for r in pipe_for(voice)(text or ".", voice=voice, speed=speed)
                         if r.audio is not None]
            except Exception as e:   # voice pack missing: the default voice
                print(f"[kokoro] voice {voice} failed ({e.__class__.__name__}); using {a.voice}", flush=True)
                parts = [r.audio.numpy() for r in pipes["a"](text or ".", voice=a.voice, speed=speed)
                         if r.audio is not None]
            audio = np.concatenate(parts) if parts else np.zeros(1, dtype=np.float32)
            body = wav_bytes(to_16k(audio))
            print(f"[kokoro] {len(text)} chars in {time.monotonic() - t0:.2f}s", flush=True)
            self.send_response(200)
            self.send_header("Content-Type", "audio/wav")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *args):
            pass

    print(f"[kokoro] voice {a.voice} ready on 127.0.0.1:{a.port}", flush=True)
    http.server.ThreadingHTTPServer(("127.0.0.1", a.port), H).serve_forever()


if __name__ == "__main__":
    main()
