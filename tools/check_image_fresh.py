#!/usr/bin/env python3
"""Preflash refuses unless the build folder holds the app image, built from this checkout's HEAD (its version string),
and newer than HEAD's commit time. Prints: image, version, commit, built-at."""
import re, subprocess, sys, time
from pathlib import Path


def version_of(img: bytes) -> str:
    # esp_app_desc_t: magic 0xABCD5432 then secure_version, reserv1[2], version[32]
    i = img.find(bytes.fromhex("3254cdab"))
    if i < 0:
        return ""
    v = img[i + 16:i + 48].split(b"\0", 1)[0]
    return v.decode("ascii", "replace")


def check(build: Path, head: str, commit_t: float) -> str:
    img = build / "puffs.bin"
    if not img.exists():
        return f"no image at {img}: the build didn't finish"
    v = version_of(img.read_bytes())
    if not v:
        return "no version string in the image"
    if not head.startswith(v.replace("-dirty", "")[:7]) or len(v) < 7:
        return f"image is {v}, the checkout is {head[:8]}"
    if img.stat().st_mtime < commit_t:
        return "image is older than its commit"
    return ""


def main():
    build = Path(sys.argv[1] if len(sys.argv) > 1 else "firmware/build/mem")
    head = subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip()
    ct = float(subprocess.check_output(["git", "show", "-s", "--format=%ct", "HEAD"], text=True).strip())
    why = check(build, head, ct)
    if why:
        print(f"image check: REFUSED: {why}")
        sys.exit(1)
    img = build / "puffs.bin"
    print(f"image check: {img} version {version_of(img.read_bytes())} = commit {head[:8]}, built "
          f"{time.strftime('%Y-%m-%d %H:%M:%S', time.localtime(img.stat().st_mtime))}")


if __name__ == "__main__":
    main()
