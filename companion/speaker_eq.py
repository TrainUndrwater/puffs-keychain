"""
Voice shaping for the keychain's tiny speaker (owner, 10 Dec: "very tinny",
and the chime was louder than the voice).

A speaker this small can't move real bass, so boosting it only distorts.
Instead, per spoken piece (16 kHz mono float, -1..1):
  1. high-pass at ~170 Hz: drop what the speaker can't play anyway
  2. "virtual bass": harmonics of the 80-170 Hz content, so the ear fills in
     the low end the speaker can't make
  3. warmth: a broad boost around 350 Hz
  4. a small cut in the harsh 2.5-4 kHz zone, and a gentle shelf above 6.5 kHz
     (softens "s" sounds)
  5. loudness: every piece brought to the same speech level, a gentle
     compressor, then a limiter, so the keychain's own 2x gain stays clean

Pieces start and end in silence (each is its own sentence or two), so the
filters start fresh per piece without clicks. Needs numpy and scipy (both in
.venv-voice).
"""
import numpy as np
from scipy.signal import butter, sosfilt

RATE = 16000

# "keychain" preset; every value can be overridden in config.json under
# "speaker_eq_gains", e.g. {"warmth_db": 5}
KEYCHAIN = {
    "highpass_hz": 170,      # below this the speaker only rattles
    "bass_harmonics": 0.35,  # how much virtual bass (0 = none)
    "warmth_hz": 350, "warmth_db": 4.0,
    "harsh_hz": 3200, "harsh_db": -3.0,
    "deess_hz": 6500, "deess_db": -3.0,
    "target_dbfs": -19.0,    # speech level (RMS of the voiced part)
    "limit": 0.42,           # peak ceiling; the keychain doubles it, its soft knee starts at 0.7
}
PRESETS = {"keychain": KEYCHAIN}


def _peaking(f0: float, db: float, q: float):
    """RBJ peaking EQ biquad as one SOS row."""
    a = 10 ** (db / 40)
    w = 2 * np.pi * f0 / RATE
    al = np.sin(w) / (2 * q)
    b0, b1, b2 = 1 + al * a, -2 * np.cos(w), 1 - al * a
    a0, a1, a2 = 1 + al / a, -2 * np.cos(w), 1 - al / a
    return np.array([[b0 / a0, b1 / a0, b2 / a0, 1, a1 / a0, a2 / a0]])


def _high_shelf(f0: float, db: float):
    a = 10 ** (db / 40)
    w = 2 * np.pi * f0 / RATE
    al = np.sin(w) / 2 * np.sqrt(2)   # slope 1
    c, sa = np.cos(w), 2 * np.sqrt(a) * al
    b0 = a * ((a + 1) + (a - 1) * c + sa)
    b1 = -2 * a * ((a - 1) + (a + 1) * c)
    b2 = a * ((a + 1) + (a - 1) * c - sa)
    a0 = (a + 1) - (a - 1) * c + sa
    a1 = 2 * ((a - 1) - (a + 1) * c)
    a2 = (a + 1) - (a - 1) * c - sa
    return np.array([[b0 / a0, b1 / a0, b2 / a0, 1, a1 / a0, a2 / a0]])


def settings(preset: str | None, overrides: dict | None = None) -> dict | None:
    """The preset's values with any overrides; None means off."""
    if not preset or preset == "off" or preset not in PRESETS:
        return None
    s = dict(PRESETS[preset])
    for k, v in (overrides or {}).items():
        if k in s and isinstance(v, (int, float)):
            s[k] = float(v)
    return s


def speech_rms(x: np.ndarray) -> float:
    """RMS over the louder frames only, so pauses don't drag the level down."""
    n = 320
    if len(x) < n:
        return float(np.sqrt(np.mean(x ** 2)) + 1e-9)
    f = x[: len(x) // n * n].reshape(-1, n)
    r = np.sqrt(np.mean(f ** 2, axis=1))
    loud = r[r > 0.1 * r.max()]
    return float(np.sqrt(np.mean(loud ** 2)) + 1e-9)


def shape(x: np.ndarray, s: dict | None) -> np.ndarray:
    """One spoken piece in, the same piece shaped for the keychain out."""
    if s is None or len(x) == 0:
        return x
    x = x.astype(np.float64)
    # virtual bass: the low band, rectified (makes 2nd/4th harmonics), band-limited back
    if s["bass_harmonics"] > 0:
        low = sosfilt(butter(2, [80, s["highpass_hz"]], "bandpass", fs=RATE, output="sos"), x)
        harm = sosfilt(butter(2, [s["highpass_hz"], 520], "bandpass", fs=RATE, output="sos"), np.abs(low))
        x = x + s["bass_harmonics"] * 2.0 * harm
    y = sosfilt(butter(2, s["highpass_hz"], "highpass", fs=RATE, output="sos"), x)
    sos = np.vstack([_peaking(s["warmth_hz"], s["warmth_db"], 0.8),
                     _peaking(s["harsh_hz"], s["harsh_db"], 1.2),
                     _high_shelf(s["deess_hz"], s["deess_db"])])
    y = sosfilt(sos, y)
    # level: the speech part to target, then a soft compressor and a limiter
    y *= 10 ** (s["target_dbfs"] / 20) / speech_rms(y)
    lim = s["limit"]
    knee = 0.6 * lim
    a = np.abs(y)
    over = a > knee
    a[over] = knee + (lim - knee) * np.tanh((a[over] - knee) / (lim - knee))
    return (np.sign(y) * a).astype(np.float32)
