#!/usr/bin/env python3
"""One command for a new full-screen face (owner, 23 Dec 6:12 PM: "one last experimental reindeer ... call it
Christmas"; 6:13 PM: "a reworked version of 115 so use the same display profile as 115"):

    companion/.venv-faces/bin/python tools/puffs_add_face.py christmas            # check, convert, upload
    companion/.venv-faces/bin/python tools/puffs_add_face.py christmas --dry-run  # everything but the upload

It reads the PNG frames in avatar/<name>/ (or any folder below it), checks them (count, one size, square,
numbering gaps, blank or black frames, art cut by the top or side edges), and stops with what to fix before
anything is written. Then it makes them a one-row sheet with the display profile (default "115": the frames
1.15x larger from the bottom centre, the base 20 px past the bottom, as reindeer7-115), converts once with
tools/sprites_to_sd.py (lit rows only, the round preview, its clock-overlap check) into
~/Puffs/sd-staging-<name>, renders a home mockup to build/mockups/<name>-home.png, and uploads with
tools/puffs_upload_pals.py over the home Wi-Fi (Puffs awake). It never uploads while another upload runs.
The art itself is never committed."""
import argparse
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

# name -> (scale, px the base sits past the screen's bottom edge). "115": reindeer7-115, approved 23 Dec 3:05 PM.
PROFILES = {"115": (1.15, 20), "native": (1.0, 0)}
SIDE = 466
MIN_FRAMES = 12
LOOP_MS = 15000


def frames_in(folder: Path) -> list[Path]:
    return sorted((p for p in folder.rglob("*.png") if not p.name.startswith(".")), key=lambda p: (str(p.parent), p.name))


def check(fs: list[Path]) -> tuple[list[str], list[str]]:
    """(problems that stop it, notes)."""
    from PIL import Image
    import numpy as np
    bad, notes = [], []
    if len(fs) < MIN_FRAMES:
        bad.append(f"{len(fs)} PNG frames; at least {MIN_FRAMES} are needed")
        return bad, notes
    if len({p.parent for p in fs}) > 1:
        bad.append("frames in more than one folder: " + ", ".join(sorted({str(p.parent.name) for p in fs})[:4]))
    nums = [int(m.group()) for p in fs if (m := re.search(r"\d+(?=\.png$)", p.name))]
    if len(nums) == len(fs):
        missing = sorted(set(range(min(nums), max(nums) + 1)) - set(nums))
        if missing:
            bad.append(f"numbering gaps: {missing[:8]}{' ...' if len(missing) > 8 else ''}")
    sizes, blank, top_cut, side_cut = set(), [], 0, 0
    for p in fs:
        im = Image.open(p)
        sizes.add(im.size)
        a = np.asarray(im.convert("L"))
        if a.max() < 15:
            blank.append(p.name)
            continue
        lit = a > 14
        if lit[0].mean() > 0.05:
            top_cut += 1
        if lit[:, 0].mean() > 0.6 and lit[:, -1].mean() > 0.6:
            side_cut += 1
    if len(sizes) > 1:
        bad.append("frames of different sizes: " + ", ".join(f"{w}x{h}" for w, h in sorted(sizes)))
    elif sizes and next(iter(sizes)) != (SIDE, SIDE):
        bad.append(f"frames are {next(iter(sizes))[0]}x{next(iter(sizes))[1]}; full-screen faces are {SIDE}x{SIDE}")
    if blank:
        bad.append(f"{len(blank)} black or empty frames: {blank[:6]}")
    if top_cut:
        notes.append(f"art touches the top edge in {top_cut} frames (it will run off the glass)")
    if side_cut:
        notes.append(f"art fills both side edges in {side_cut} frames")
    return bad, notes


def art_box(fs: list[Path], step: int = 10) -> tuple[int, int, int, int]:
    from PIL import Image
    import numpy as np
    box = None
    for p in fs[::step]:
        ys, xs = np.nonzero(np.asarray(Image.open(p).convert("L")) > 14)
        if len(xs):
            b = (int(xs.min()), int(ys.min()), int(xs.max()), int(ys.max()))
            box = b if box is None else (min(box[0], b[0]), min(box[1], b[1]), max(box[2], b[2]), max(box[3], b[3]))
    return box


def placed(im, scale: float, base_off: int):
    """A frame at the profile's size: scaled from the bottom centre, its base base_off px past the bottom."""
    from PIL import Image
    if scale == 1.0 and base_off == 0:
        return im
    big = round(SIDE * scale)
    im = im.resize((big, big), Image.LANCZOS)
    y0, x0 = big - SIDE - base_off, (big - SIDE) // 2
    return im.crop((x0, y0, x0 + SIDE, y0 + SIDE))


def mockup(sheet_frames: list, out: Path) -> None:
    """The face over a home screen with the clock (a real screenshot's top, when one is there)."""
    from PIL import Image, ImageDraw, ImageFont
    ref = ROOT / "build" / "screens" / "home-20261223-144828.png"   # a home with the clock and alerts line (2:48 PM)
    shots = [ref] if ref.exists() else []
    base = Image.open(shots[0]).convert("RGB") if shots else Image.new("RGB", (SIDE, SIDE))
    bg = base.copy()
    ImageDraw.Draw(bg).rectangle((0, 196, SIDE, SIDE), fill=(0, 0, 0))
    if not shots:
        try:
            f = ImageFont.truetype("/System/Library/Fonts/Helvetica.ttc", 150)
        except OSError:
            f = ImageFont.load_default()
        ImageDraw.Draw(bg).text((SIDE // 2, 125), "10:58", fill=(220, 220, 220), font=f, anchor="mm")
    glass = Image.new("L", (SIDE, SIDE), 0)
    ImageDraw.Draw(glass).ellipse((0, 0, SIDE - 1, SIDE - 1), fill=255)
    picks = [sheet_frames[i * (len(sheet_frames) - 1) // 3] for i in range(4)]
    sheet = Image.new("RGB", (476 * 4, SIDE), (255, 255, 255))
    for k, fr in enumerate(picks):
        im = bg.copy()
        im.paste(fr, (0, 0), fr.convert("L").point(lambda v: 255 if v > 14 else 0))
        c = Image.new("RGB", (SIDE, SIDE), (255, 255, 255))
        c.paste(im, (0, 0), glass)
        sheet.paste(c, (k * 476, 0))
    out.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(out)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("name", help="the face's name, letters, digits and - only (its folder: avatar/<name>)")
    ap.add_argument("--src", type=Path, help="the folder of PNG frames (default avatar/<name>)")
    ap.add_argument("--profile", default="115", choices=sorted(PROFILES), help="display profile (default 115)")
    ap.add_argument("--loop-ms", type=int, default=LOOP_MS)
    ap.add_argument("--staging", type=Path, help="where it's converted (default ~/Puffs/sd-staging-<name>)")
    ap.add_argument("--dry-run", action="store_true", help="check, convert and render; no upload")
    a = ap.parse_args(argv)
    if not re.fullmatch(r"[a-z0-9][a-z0-9-]{0,30}", a.name):
        sys.exit("the name: lower-case letters, digits and - only")
    src = a.src or ROOT / "avatar" / a.name
    if not src.is_dir():
        sys.exit(f"no folder {src}")
    fs = frames_in(src)
    bad, notes = check(fs)
    print(f"{len(fs)} frames in {fs[0].parent if fs else src}")
    for n in notes:
        print("note:", n)
    if bad:
        print("NOT converted, fix first:")
        for b in bad:
            print("  -", b)
        return 1
    box = art_box(fs)
    scale, off = PROFILES[a.profile]
    print(f"art box {box} in the {SIDE} frame; profile {a.profile}: {scale}x from the bottom centre, base {off} px past the bottom")
    from PIL import Image
    import tempfile
    placed_frames = [placed(Image.open(p).convert("RGB"), scale, off) for p in fs]
    with tempfile.TemporaryDirectory() as t:
        sheet_path = Path(t) / f"{a.name}-sprites.png"
        sheet = Image.new("RGB", (SIDE * len(placed_frames), SIDE))
        for i, fr in enumerate(placed_frames):
            sheet.paste(fr, (i * SIDE, 0))
        sheet.save(sheet_path)
        staging = (a.staging or Path.home() / "Puffs" / f"sd-staging-{a.name}").expanduser()
        old = staging / "puffs" / "sprites" / a.name
        if old.exists():   # never wiped: the earlier conversion goes to the Trash with the time
            import shutil, time
            dest = Path.home() / ".Trash" / f"sd-staging-{a.name}-{time.strftime('%Y%m%d-%H%M%S')}"
            shutil.move(str(staging), str(dest))
            print(f"earlier conversion moved to {dest}")
        staging.mkdir(parents=True, exist_ok=True)
        r = subprocess.run([sys.executable, str(ROOT / "tools" / "sprites_to_sd.py"), str(sheet_path), str(staging),
                            "--name", a.name, "--rows", "1", "--loop-ms", str(a.loop_ms)], capture_output=True, text=True)
        print("\n".join(l for l in (r.stdout + r.stderr).splitlines()[-4:] if l.strip()))
        if r.returncode:
            print("conversion FAILED")
            return 1
    mock = ROOT / "build" / "mockups" / f"{a.name}-home.png"
    mockup(placed_frames, mock)
    size_mb = sum(p.stat().st_size for p in (staging / "puffs" / "sprites" / a.name).rglob("*") if p.is_file()) / 1e6
    print(f"staged {staging} ({size_mb:.1f} MB); mockup {mock}")
    if a.dry_run:
        print("dry run: not uploaded. To upload: python3 tools/puffs_upload_pals.py --src", staging, a.name)
        return 0
    if subprocess.run(["pgrep", "-f", "puffs_upload_pals.py"], capture_output=True).returncode == 0:
        print("another upload is running: not uploaded (try again when it's done)")
        return 1
    up = subprocess.run([sys.executable, str(ROOT / "tools" / "puffs_upload_pals.py"), "--src", str(staging), a.name])
    print(f"{a.name}: {'on Puffs: pick it in Faces' if up.returncode == 0 else 'upload FAILED (Puffs awake and on the home Wi-Fi?)'}")
    return up.returncode


if __name__ == "__main__":
    sys.exit(main())
