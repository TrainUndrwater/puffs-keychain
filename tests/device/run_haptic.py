#!/usr/bin/env python3
"""Haptic motor check on the real keychain (SparkFun DA7280 on the 8-pin header, docs/HAPTIC.md).

    python3 tests/device/run_haptic.py            # all checks
    python3 tests/device/run_haptic.py --no-imu   # skip the "can the case feel it" checks

Needs a test-hooks build on Wi-Fi (same as run_tests.py). No sound is played. Each check prints
PASS or FAIL with the numbers; any FAIL exits 1. The motor buzzes for about 5 s in total.

What it checks, in order:
  1. found      the driver answered at 0x4A on the header, and on which GPIOs
  2. chip       CHIP_REV reads 0xBA (it really is a DA7280, and reads work)
  3. config     every setup register reads back what the firmware wrote (writes work)
  4. faults     no fault bits latched after setup
  5. patterns   every pattern plays to the end with no over-current / actuator fault
  6. feel       the IMU measures the case shaking during a buzz, well above stillness
  7. no wake    a buzz doesn't fire a raise-to-wake or double-tap by itself
  8. strength   0 % plays nothing you can measure, and the setting comes back
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from puffs_device import Device  # noqa: E402

PATTERNS = ["tap", "silent_on", "silent_off", "answer", "listen", "error", "alert", "test"]
# what firmware/main/haptic_logic.c writes for the G1040003D (tests/host/test_haptic.py checks the maths)
EXPECT = {"cfg1": 0x1C, "a1": 0x5A, "a2": 96, "a3": 19, "v2i": 197, "per": 4412}
FEEL_RATIO = 3.0     # buzz spread must be at least 3x stillness (guess until the first real run)
FEEL_MIN_MG = 15     # and at least 15 mg


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--no-imu", action="store_true")
    ap.add_argument("--host")
    a = ap.parse_args()
    d = Device(a.host)
    fails = 0

    def check(name: str, ok: bool, detail: str) -> bool:
        nonlocal fails
        print(f"{'PASS' if ok else 'FAIL'}  {name:9} {detail}")
        fails += 0 if ok else 1
        return ok

    info = d.cmd("haptic info")
    if not check("found", info.get("present") == 1,
                 f"SDA GPIO{info.get('sda')}, SCL GPIO{info.get('scl')}" if info.get("present")
                 else "no answer at 0x4A on GPIO16/17/18: check the wiring (docs/HAPTIC.md), then reboot"):
        return 1
    if (info["sda"], info["scl"]) != (17, 18):
        print(f"      note: found on SDA {info['sda']} / SCL {info['scl']}, not the guide's 17/18. "
              "It works (the firmware looks), but the wires are swapped or one hole over.")
    check("chip", info["rev"] == 0xBA, f"CHIP_REV 0x{info['rev']:02X}")
    EXPECT["per"] = info.get("res_per", 4412)   # the measured resonance once there is one
    bad = {k: (info[k], v) for k, v in EXPECT.items() if info[k] != v}
    hz = round(1e9 / (info.get("res_per", 4412) * 1333.32))
    print(f"      resonance {hz} Hz ({'measured' if info.get('res_meas') or info.get('res_per') != 4412 else 'datasheet'}), "
          f"waveform memory: {info.get('wm_stored')} presets stored, {info.get('wm_plays')} plays")
    print(f"      supply {info.get('vdd_mv')} mV, motor {info.get('imp_mohm', 0) / 1000:.1f} ohms, chip features 0x{info.get('chip', 0):02X}")
    check("config", not bad, "all setup registers read back" if not bad else f"read, wanted: {bad}")
    check("faults", (info["irq"] & 0xF0) == 0, f"IRQ_EVENT1 0x{info['irq']:02X}")

    if info.get("strength", 100) == 0:
        print("      note: strength was 0 (off); setting 100 for the test")
    d.cmd("haptic strength 100")
    for p in PATTERNS:
        r = d.cmd(f"haptic play {p}")
        check("patterns", r.get("ok") is True and r.get("played") == 1 and r.get("faults") == 0,
              f"{p}: {r}")

    if not a.no_imu:
        r = d.cmd("haptic vibe test")
        still, buzz = r.get("still_mg", -1), r.get("buzz_mg", -1)
        if still < 0:
            print("SKIP  feel      the IMU isn't running on this build (raise-to-wake off)")
        else:
            check("feel", buzz >= max(FEEL_MIN_MG, FEEL_RATIO * max(still, 1)),
                  f"still {still} mg, buzzing {buzz} mg (want >= {FEEL_RATIO:g}x and >= {FEEL_MIN_MG} mg). "
                  "Fails if the motor is loose in the air: it must touch the case")
            check("no wake", r.get("imu_events") == 0, f"{r.get('imu_events')} raise/tap events during the buzz")
            d.cmd("haptic strength 0")
            r0 = d.cmd("haptic vibe test")
            d.cmd("haptic strength 100")
            check("strength", r0.get("buzz_mg", 999) < max(FEEL_MIN_MG, FEEL_RATIO * max(r0.get("still_mg", 1), 1)),
                  f"at 0 %: still {r0.get('still_mg')} mg, 'buzzing' {r0.get('buzz_mg')} mg")
    back = d.cmd("haptic info").get("strength")
    check("strength", back == 100, f"setting reads back {back}")
    end = d.cmd("haptic info")
    print(f"      after: {end.get('wm_plays')} plays from chip memory, kick start held at the ceiling "
          f"{end.get('limited')} times ({end.get('no_kick')} patterns now kick-less), supply {end.get('vdd_mv')} mV, "
          f"motor {end.get('imp_mohm', 0) / 1000:.1f} ohms")
    print("haptic:", "all passed" if not fails else f"{fails} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
