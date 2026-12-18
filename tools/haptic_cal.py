#!/usr/bin/env python3
"""Haptic calibration over the USB cable (17 Dec: the motor glued in the case). Needs a measurement
build (CONFIG_PUFFS_PERF_SERIAL + CONFIG_PUFFS_TEST_HOOKS): it sends the test hooks as "P> test ..."
lines and reads the "TEST>" replies. Nothing plays aloud; the motor buzzes for ~20 s in all.

    python tools/haptic_cal.py --port /dev/cu.usbmodem1101 --out hardware/haptic/calibration-<date>-<label>

Writes <out>.md (summary) and <out>.csv (one row per preset)."""
from __future__ import annotations

import argparse
import ctypes
import json
import subprocess
import tempfile
import time
from pathlib import Path

import serial

FW = Path(__file__).resolve().parents[1] / "firmware" / "main"
# what haptic_logic.c writes for the G1040003D (tests/device/run_haptic.py)
EXPECT = {"cfg1": 0x1C, "a1": 0x5A, "a2": 96, "a3": 19, "v2i": 197, "per": 4412}


def preset_names() -> list[str]:
    so = Path(tempfile.mkdtemp()) / "lab.so"
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "haptic_lab_logic.c"),
                    str(FW / "haptic_logic.c")], check=True)
    L = ctypes.CDLL(str(so))

    class Preset(ctypes.Structure):
        _fields_ = [("name", ctypes.c_char_p)]
    L.hl_preset.restype = ctypes.POINTER(Preset)
    return [L.hl_preset(i).contents.name.decode() for i in range(L.hl_preset_count())]


class Dev:
    def __init__(self, port: str):
        self.s = serial.Serial()
        self.s.port, self.s.baudrate, self.s.timeout = port, 115200, 0.1
        self.s.dtr = self.s.rts = False   # no reset
        self.s.open()

    def test(self, cmd: str, wait: float = 6.0) -> dict:
        self.s.reset_input_buffer()
        self.s.write(f"P> test {cmd}\n".encode())
        end, buf = time.time() + wait, b""
        while time.time() < end:
            buf += self.s.read(4096)
            for line in buf.split(b"\n")[:-1]:   # complete lines only
                line = line.strip()
                if line.startswith(b"TEST>"):
                    body = line[5:].decode("utf-8", "replace")
                    ok, _, js = body.partition(" ")
                    try:
                        d = json.loads(js)
                    except ValueError:
                        d = {"raw": js}
                    d["_ok"] = ok == "1"
                    return d
        return {"_ok": False, "timeout": True}


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--runs", type=int, default=3)
    a = ap.parse_args()
    d = Dev(a.port)
    names = preset_names()
    info = d.test("haptic info")
    res = []
    for _ in range(a.runs):
        res.append(d.test("haptic remeasure"))
        time.sleep(0.5)
    info2 = d.test("haptic info")
    rows = []
    for i, n in enumerate(names):
        p = d.test(f"haptic lab {i}")
        time.sleep(0.4)
        t = d.test(f"haptic trace {i}")
        time.sleep(0.4)
        rows.append({"i": i, "name": n, "played": p.get("played"), "faults": p.get("faults"), "irq": p.get("irq"),
                     "ok": p.get("ok"), "ms": t.get("ms"), "peak_mg": t.get("peak_mg"), "still_mg": t.get("still_mg"),
                     "settle_ms": t.get("settle_ms")})
    out = Path(a.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    cols = list(rows[0].keys())
    out.with_suffix(".csv").write_text(",".join(cols) + "\n" + "".join(
        ",".join(f'"{r[c]}"' if c == "name" else str(r[c]) for c in cols) + "\n" for r in rows))
    md = [f"# Haptic calibration: {out.name}", "",
          f"Taken {time.strftime('%Y-%m-%d %H:%M %Z')} with tools/haptic_cal.py over USB (measurement build).", "",
          "## Chip", "", "| reading | value | expected |", "|---|---|---|"]
    for k in ("present", "sda", "scl", "rev", "irq", "faults", "strength", "res_per", "res_meas", "chip", "vdd_mv", "imp_mohm"):
        md.append(f"| {k} | {info2.get(k)} | {'0xBA = 186' if k == 'rev' else ''} |")
    for k, v in EXPECT.items():
        md.append(f"| {k} (readback) | {info2.get(k)} | {v} |")
    md += ["", "## Resonance, measured " + str(a.runs) + " times", "", "| run | Hz | res_per | vdd mV | impedance mohm | faults |",
           "|---|---|---|---|---|---|"]
    for k, r in enumerate(res, 1):
        md.append(f"| {k} | {r.get('hz')} | {r.get('res_per')} | {r.get('vdd_mv')} | {r.get('imp_mohm')} | {r.get('faults')} |")
    md += ["", "## Presets (one pass)", "", "| # | preset | faults | felt peak mg | still mg | settles ms | length ms |",
           "|---|---|---|---|---|---|---|"]
    for r in rows:
        md.append(f"| {r['i']} | {r['name']} | {r['faults']} | {r['peak_mg']} | {r['still_mg']} | {r['settle_ms']} | {r['ms']} |")
    md += ["", "Raw rows: the .csv beside this file. Info before the resonance runs: `" + json.dumps(info) + "`", ""]
    out.with_suffix(".md").write_text("\n".join(md))
    print("\n".join(md))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
