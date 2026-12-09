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

    pipe = KPipeline(lang_code="a")   # American English
    list(pipe("Ready.", voice=a.voice))   # warm up: loads the model and the voice

    class H(http.server.BaseHTTPRequestHandler):
        def do_POST(self):
            if self.path != "/tts":
                self.send_error(404)
                return
            text = self.rfile.read(int(self.headers.get("Content-Length", 0))).decode("utf-8", "replace").strip()
            t0 = time.monotonic()
            parts = [r.audio.numpy() for r in pipe(text or ".", voice=a.voice, speed=a.speed) if r.audio is not None]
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
