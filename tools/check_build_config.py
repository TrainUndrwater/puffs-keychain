#!/usr/bin/env python3
"""Preflash guard: the build folder about to be flashed keeps the settings we chose (16 Dec).

A build folder keeps its own sdkconfig, so an old one can quietly bring back a fixed bug (the
bottom band came back from build/m11n's ROTATION_90 at 6 PM). Usage: check_build_config.py <build dir>
"""
import sys
from pathlib import Path

# setting -> (wanted value, why); None means "must not be set"
KEPT = {
    "CONFIG_PUFFS_LIVE_VOICE": ("y", "live voice straight to OpenAI (owner, 21 Dec)"),
    "CONFIG_MBEDTLS_SSL_DTLS_SRTP": ("y", "live voice's encrypted sound needs it"),
    "CONFIG_PUFFS_ROTATION": ("0", "upright panel: a turned panel (MADCTL MV) leaves the stale bottom band"),
    "CONFIG_PUFFS_ROTATE_START": ("0", "picture in the panel's own direction, nothing turned (owner 16 Dec 7:31 PM, USB on the side)"),
    "CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT": ("1", "two draw units measured slower (64 vs 52 ms chat)"),
    "CONFIG_PUFFS_LCD_BUF_LINES": ("40", "40-line strips (36: chat 52 -> 41 ms; 48 from 19 Dec; 40 from 28 Dec, ~15 KB internal back)"),
    "CONFIG_PUFFS_WAKE_WORD": (None, "wake word off (owner's card, 16 Dec): its RAM pays for the strips"),
    "CONFIG_PUFFS_LCD_PCLK_MHZ": ("80", "panel link 80 MHz"),
    # row pictures again on 19 Dec with that fixed (44fd21f, build f19fde0): no gain, Messages scroll 20.9-21.6 -> 21.6 fps, open 21-30 -> 14-19 (off, 80a9086)
    "CONFIG_PUFFS_ROW_PICTURES": (None, "row pictures off: doubled bubble text (16 Dec 11:33)"),
    "CONFIG_PUFFS_S3_SIMD": (None, "vector blend measured slower"),
    "CONFIG_LV_DEF_REFR_PERIOD": ("20", "refresh every 20 ms"),
    "CONFIG_LV_OS_FREERTOS": ("y", "LVGL on FreeRTOS with its draw thread"),
    "CONFIG_PUFFS_PERF_SERIAL": (None, "a measurement build, not for keeps"),
    "CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE": ("y", "flashing over Wi-Fi: a new build that doesn't stay up rolls back (19 Dec)"),
    "CONFIG_HEAP_POISONING_LIGHT": (None, "heap poisoning off: the 17 Dec overrun was the AEC buffer (601ddc4); ~18 KB internal back (19 Dec)"),
}


def read(path):
    vals = {}
    for line in path.read_text().splitlines():
        if line.startswith("CONFIG_") and "=" in line:
            k, v = line.split("=", 1)
            vals[k] = v.strip('"')
    return vals


def problems(vals):
    out = []
    for k, (want, why) in KEPT.items():
        have = vals.get(k)
        if want is None:
            if have not in (None, "n"):
                out.append(f"{k}={have}, wanted off: {why}")
        elif have != want:
            out.append(f"{k}={have if have is not None else '(not set)'}, wanted {want}: {why}")
    return out


def main(argv):
    if len(argv) != 2:
        print(__doc__)
        return 2
    cfg = Path(argv[1]) / "sdkconfig"
    if not cfg.exists():
        print(f"build config check: no {cfg}")
        return 1
    bad = problems(read(cfg))
    for b in bad:
        print(f"build config check: {cfg}: {b}")
    if bad:
        print("build config check: FAILED (fix the sdkconfig or use a fresh build folder)")
        return 1
    print(f"build config check: {cfg} keeps every chosen setting")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
