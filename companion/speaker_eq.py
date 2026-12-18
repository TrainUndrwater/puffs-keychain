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
# Measured 10 Dec with the keychain's own mics (tools/speaker_measure.py, a
# sine sweep at 0.1 of full scale): the speaker makes almost nothing below
# ~800 Hz (-30 to -60 dB against its peak), rises steeply through 1-1.25 kHz,
# peaks at 1.6-2 kHz, dips ~11 dB at 2.5-3.2 kHz, comes back at 4-5 kHz and
# falls off above 6 kHz. Below ~800 Hz what you hear is mostly distortion
# (harmonics louder than the tone itself): so the old 350 Hz warmth and the
# virtual-bass harmonics (170-520 Hz) mostly made crackle, and the 2 kHz
# peak is the "tinny" part. The new presets keep energy where the speaker
# works: a steep high-pass below it, warmth as high as it can go (~1 kHz,
# the bottom of what it plays), the 1.8 kHz peak cut, the 2.8 kHz dip
# filled a little, and peaks kept ~3 dB under the keychain's soft knee.
# The maker's curves for this speaker (Waveshare "8 ohm 2 W Speaker B", the
# 2030 sealed cavity) agree: impedance peak (F0) at ~1.25 kHz, output falling
# ~24 dB/octave below it, a +8 dB peak at 1.3-1.4 kHz, flat 2-7 kHz. In the
# keychain's case the peak sits higher (1.6-2 kHz, measured), so the measured
# numbers win. To re-tune for another speaker: run tools/speaker_measure.py
# and move highpass_hz (about half an octave under F0), warmth_hz (the bottom
# of the usable range) and peak_hz/peak_db (the measured peak).
WARM = {
    "highpass_hz": 600, "highpass_order": 4,   # ~half an octave under F0: less excursion, less crackle
    "bass_harmonics": 0.0,
    "fake_bass": 0.0,        # harmonics of the 120-500 Hz voice placed at 0.9-2 kHz (0 = off)
    "warmth_hz": 1000, "warmth_db": 6.0, "warmth_q": 0.9,
    "peak_hz": 1800, "peak_db": -7.0, "peak_q": 1.4,
    "harsh_hz": 2800, "harsh_db": 3.0,
    "deess_hz": 5500, "deess_db": -4.0,
    "target_dbfs": -19.0,
    "limit": 0.35,           # x2 on the keychain = 0.70, just at its soft knee: no rounding off
}
CLEAR = dict(WARM, highpass_hz=750, warmth_db=3.5, peak_db=-5.0, harsh_db=5.0, deess_hz=6500, deess_db=-2.0)
# "Fake bass" (as phones do): the voice's low notes, which this speaker can't
# play, made into their own overtones in the range it can; the ear hears the
# missing low pitch from those. 0.5 = the overtones at half the low band's level.
WARM_BASS = dict(WARM, fake_bass=0.5)
# PUI Audio ASE02008MS-LW100-R (owner fitted it 17 Dec: "much better"). Set from its DATASHEET,
# not measured (owner, 17 Dec 11:41 AM: the built-in mics aren't good enough to calibrate from):
# 8 ohm, F0 950 Hz, -10 dB at 500 Hz, roughly flat 1-15 kHz (2.83 V / 10 cm curve), Xmax 0.3 mm.
# The stock speaker's corrections go (rung 1, remove): no 1.8 kHz peak cut, no 2.8 kHz dip fill.
# The 600 Hz 4th-order high-pass stays (about half an octave under F0, guards the 0.3 mm Xmax).
# Warmth moves down to 800 Hz and halves (the curve is ~4 dB under its 1-2 kHz level there);
# a gentler de-ess shelf, since nothing here is harsh to begin with. Notes: docs/speaker-pui (project files).
PUI = dict(WARM, warmth_hz=800, warmth_db=3.0, peak_db=0.0, harsh_db=0.0, deess_hz=6500, deess_db=-2.0)
PRESETS = {"keychain": KEYCHAIN, "warm": WARM, "clear": CLEAR, "warm_bass": WARM_BASS, "pui": PUI}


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
    s = {"highpass_order": 2, "warmth_q": 0.8, "peak_hz": 1800, "peak_db": 0.0, "peak_q": 1.4, **s}
    # virtual bass: the low band, rectified (makes 2nd/4th harmonics), band-limited back
    if s["bass_harmonics"] > 0:
        low = sosfilt(butter(2, [80, s["highpass_hz"]], "bandpass", fs=RATE, output="sos"), x)
        harm = sosfilt(butter(2, [s["highpass_hz"], 520], "bandpass", fs=RATE, output="sos"), np.abs(low))
        x = x + s["bass_harmonics"] * 2.0 * harm
    if s.get("fake_bass", 0) > 0:
        low = sosfilt(butter(2, [120, 500], "bandpass", fs=RATE, output="sos"), x)
        env = sosfilt(butter(1, 30, "lowpass", fs=RATE, output="sos"), np.abs(low)) + 1e-4
        gen = np.abs(low) + env * np.tanh(2.5 * low / env)   # even + odd overtones, level follows the voice
        harm = sosfilt(butter(4, [900, 2000], "bandpass", fs=RATE, output="sos"), gen)
        rl, rh = np.sqrt(np.mean(low ** 2)) + 1e-9, np.sqrt(np.mean(harm ** 2)) + 1e-9
        x = x + s["fake_bass"] * (rl / rh) * harm
    y = sosfilt(butter(int(s["highpass_order"]), s["highpass_hz"], "highpass", fs=RATE, output="sos"), x)
    rows = [_peaking(s["warmth_hz"], s["warmth_db"], s["warmth_q"]),
            _peaking(s["harsh_hz"], s["harsh_db"], 1.2),
            _high_shelf(s["deess_hz"], s["deess_db"])]
    if s["peak_db"]:
        rows.append(_peaking(s["peak_hz"], s["peak_db"], s["peak_q"]))
    sos = np.vstack(rows)
    y = sosfilt(sos, y)
    # level: the speech part to target, then a soft compressor and a limiter
    y *= 10 ** (s["target_dbfs"] / 20) / speech_rms(y)
    lim = s["limit"]
    knee = 0.6 * lim
    a = np.abs(y)
    over = a > knee
    a[over] = knee + (lim - knee) * np.tanh((a[over] - knee) / (lim - knee))
    return (np.sign(y) * a).astype(np.float32)
