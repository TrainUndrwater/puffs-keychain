#!/usr/bin/env python3
"""Measure the keychain's speaker with its own mics (test-hooks build):
plays exponential sine sweeps on the keychain (never on the Mac), records the
mics meanwhile (PUT /api/test/play, GET /api/test/record), and works out the
frequency response and the harmonic distortion at each level.
Run with companion/.venv-voice/bin/python (numpy, scipy).
Usage: tools/speaker_measure.py OUT_DIR [--levels 0.1 0.25 0.5]"""
import argparse, json, sys, time
from pathlib import Path
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests" / "device"))
from puffs_device import Device   # noqa: E402

SR = 16000
ap = argparse.ArgumentParser()
ap.add_argument("out")
ap.add_argument("--levels", type=float, nargs="*", default=[0.1, 0.25, 0.5])
ap.add_argument("--f0", type=float, default=80)
ap.add_argument("--f1", type=float, default=7500)
ap.add_argument("--secs", type=float, default=6.0)
ap.add_argument("--clips", nargs="*", default=[], help="extra 16 kHz mono .raw clips to play and record")
a = ap.parse_args()
out = Path(a.out); out.mkdir(parents=True, exist_ok=True)
d = Device()


def sweep(f0, f1, secs, amp):
    n = int(SR * secs); t = np.arange(n) / SR
    L = secs / np.log(f1 / f0)
    x = np.sin(2 * np.pi * f0 * L * (np.exp(t / L) - 1))
    fade = int(SR * 0.05)
    x[:fade] *= np.linspace(0, 1, fade); x[-fade:] *= np.linspace(1, 0, fade)
    inv = x[::-1] * np.exp(-t / L)   # Farina inverse filter
    return x * amp, inv, L


def play_record(pcm16: np.ndarray) -> np.ndarray:
    d._req("PUT", "/api/test/play", pcm16.astype("<i2").tobytes(), timeout=30)
    time.sleep(len(pcm16) / SR + 1.2)
    for _ in range(20):
        r = d._req("GET", "/api/test/record", timeout=30)
        if r:
            return np.frombuffer(r, "<i2").astype(np.float64) / 32768
        time.sleep(0.5)
    raise RuntimeError("no recording")


results = {}
for lvl in a.levels:
    x, inv, L = sweep(a.f0, a.f1, a.secs, lvl)
    rec = play_record(np.round(x * 32767))
    np.save(out / f"sweep_{lvl}.npy", rec)
    n = len(rec) + len(inv)
    nf = 1 << int(np.ceil(np.log2(n)))
    ir = np.fft.irfft(np.fft.rfft(rec, nf) * np.fft.rfft(inv, nf), nf)
    pk = int(np.argmax(np.abs(ir)))
    def band(i0, length):
        seg = ir[max(0, i0): i0 + length]
        H = np.abs(np.fft.rfft(seg * np.hanning(len(seg)), 8192))
        return H
    lin = band(pk - 64, 1024)
    # harmonic IRs sit before the main one at L*ln(k) seconds
    h2 = band(pk - int(SR * L * np.log(2)) - 64, 512)
    h3 = band(pk - int(SR * L * np.log(3)) - 64, 512)
    f = np.fft.rfftfreq(8192, 1 / SR)
    def octs(H, scale=1.0):
        rows = []
        for fc in [100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300]:
            m = (f >= fc / 2 ** (1 / 6)) & (f < fc * 2 ** (1 / 6))
            rows.append((fc, 20 * np.log10(np.mean(H[m]) + 1e-12)))
        return rows
    fr = octs(lin)
    ref = max(v for _, v in fr)
    # distortion at fundamental fc: harmonic k shows at k*fc in its IR's spectrum
    thd = []
    for fc, v in fr:
        def at(H, ff):
            m = (f >= ff / 2 ** (1 / 6)) & (f < ff * 2 ** (1 / 6))
            return np.mean(H[m]) if m.any() else 0
        lin_v = at(lin, fc)
        hv = np.sqrt(at(h2, 2 * fc) ** 2 + at(h3, 3 * fc) ** 2) if 3 * fc < 7900 else at(h2, 2 * fc)
        thd.append((fc, 100 * hv / (lin_v + 1e-12)))
    peak = float(np.abs(rec).max())
    results[lvl] = {"response_db": [(fc, round(v - ref, 1)) for fc, v in fr],
                    "distortion_pct": [(fc, round(p, 1)) for fc, p in thd], "mic_peak": round(peak, 3)}
    print(f"\nlevel {lvl}: mic peak {peak:.3f}")
    for (fc, v), (_, p) in zip(fr, thd):
        print(f"  {fc:5d} Hz {v - ref:6.1f} dB   distortion {p:5.1f}%  " + "#" * max(0, int((v - ref + 40) / 2)))
for c in a.clips:
    pcm = np.fromfile(c, "<i2")
    rec = play_record(pcm)
    np.save(out / (Path(c).stem + ".npy"), rec)
    r = np.sqrt(np.convolve(rec ** 2, np.ones(4800) / 4800, "valid").max())
    print(f"clip {Path(c).name}: recorded loudness {20 * np.log10(r + 1e-12):.1f} dBFS (300 ms window), peak {np.abs(rec).max():.3f}")
    results[Path(c).name] = {"loud_db": round(20 * np.log10(r + 1e-12), 1)}
(out / "results.json").write_text(json.dumps(results, indent=1))
print("saved", out / "results.json")
