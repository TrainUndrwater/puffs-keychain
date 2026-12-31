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
The art itself is never committed.

380x380 frames (26 Dec) are taken as well: busts the keychain places itself, so no display profile is applied;
they go as a one-row sheet straight to sprites_to_sd.py (--rows 1, --loop-ms by default the frames at 15 fps,
e.g. 180 frames -> 12000). Their glow may touch the side edges: a note, never a stop.

--profile-line "grow=G bottom=B ..." adds "<name> grow=G bottom=B ..." to ~/.config/puffs/face-profiles.txt
(never a second line for a name already there; a dry run only says what it would add). start=N, the first frame
that moves (tools/face_start.py), is added to it (27 Dec), so a picked face starts moving at once."""
import argparse
import re
import subprocess
import sys
from datetime import datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "companion"))
import puffs_faces  # noqa: E402  (the settings file as Puffs gets it; how a face was drawn)

# name -> (scale, px the base sits past the screen's bottom edge). "115": reindeer7-115, approved 23 Dec 3:05 PM.
PROFILES = {"115": (1.15, 20), "native": (1.0, 0)}
SIDE = 466
BUST = 380          # 380x380 frames: no profile, one row straight to the converter
SIZES = (SIDE, BUST)
MIN_FRAMES = 12
LOOP_MS = 15000
BUST_FPS = 15
PROFILES_TXT = Path.home() / ".config" / "puffs" / "face-profiles.txt"
LOG = Path.home() / "Documents" / "Puffs" / "Logs" / "puffs-battery.log"
SHOWN_S = 60 + 130   # a "face NAME" show, and the log's next push (2 min at most)


def bust_loop_ms(n: int) -> int:
    """A 380 face's loop: its frames at 15 fps (180 frames -> 12000 ms)."""
    return round(n * 1000 / BUST_FPS)


def add_profile_line(path: Path, name: str, line: str, dry_run: bool = False) -> str:
    """Append "<name> <line>" to the face-profiles file unless the name has a line already. What was done, in words."""
    rest = line.strip()
    if rest.split(None, 1)[0:1] == [name]:   # given whole, name first
        rest = rest[len(name):].strip()
    if not rest or "\n" in rest:
        raise SystemExit("--profile-line: one line of settings, e.g. \"grow=1.10 bottom=12\"")
    text = path.read_text() if path.exists() else ""
    if any(l.split(None, 1)[0] == name for l in text.splitlines() if l.strip() and not l.lstrip().startswith("#")):
        return f"{path} already has a line for {name}: left as it is"
    new = f"{name} {rest}"
    if dry_run:
        return f"dry run: would add to {path}: {new}"
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("a") as f:
        f.write(("" if not text or text.endswith("\n") else "\n") + new + "\n")
    return f"added to {path}: {new}"


def reaches(path: Path, name: str) -> str:
    """28 Dec: "" when the face's line will reach Puffs, else why not (Fishy Otter's was cut off, silently)."""
    stamp, data, err = puffs_faces.to_send(path)
    if err:
        return err
    return "" if puffs_faces.has_line(data, name) else f"{name} has no line in {path.name}: Puffs would size it by itself"


def check_drawn(name: str, since: str, wait_s: float = SHOWN_S, log: Path = LOG, ask=None) -> int:
    """After an upload (28 Dec: a face isn't done until its speed on Puffs is measured): Puffs shows it on home (never
    saved, back by itself after 60 s or at a touch), then its log says how it was drawn and how fast it played.
    0: its own size and speed. 1: automatic, scaled or slow. 2: not measured (Puffs in use, or too few loops)."""
    import time
    ask = ask or (lambda c: subprocess.run([sys.executable, str(ROOT / "tools" / "show_one.py"), c]).returncode)
    rc = ask("awake") or ask("home") or ask("face " + name)
    if rc:
        r = {"ok": None, "why": f"{name}: " + ("Puffs is in use" if rc == 3 else "an alert just came up" if rc == 6 else "Puffs didn't take the face")}
    else:
        end = time.monotonic() + wait_s
        while True:
            r = puffs_faces.drawn(log.read_text(errors="replace") if log.exists() else "", name, since)
            if r["ok"] is not None or time.monotonic() >= end:
                break
            time.sleep(5)
    if r["ok"] is None:
        print(f"NOT DONE, not measured: {r['why']}. Later: tools/puffs_add_face.py {name} --check-drawn")
        return 2
    print(("Measured on Puffs: " if r["ok"] else "FAILED on Puffs: ") + r["why"])
    return 0 if r["ok"] else 1


def with_start(line: str | None, idle_bin: Path) -> tuple[str, int]:
    """27 Dec: the profile line with start=N, the first frame that moves (tools/face_start.py): a picked face starts
    there on Puffs, not in a still lead-in. A start= already given is kept."""
    import face_start
    n = face_start.start_of(idle_bin)
    words = (line or "").split()
    if not any(w.startswith("start=") for w in words) and n:
        words.append(f"start={n}")
    return " ".join(words), n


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
    sizes, blank, top_cut, side_cut, side_touch = set(), [], 0, 0, 0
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
        elif lit[:, 0].mean() > 0.05 or lit[:, -1].mean() > 0.05:
            side_touch += 1
    if len(sizes) > 1:
        bad.append("frames of different sizes: " + ", ".join(f"{w}x{h}" for w, h in sorted(sizes)))
    elif sizes:
        w, h = next(iter(sizes))
        if w != h:
            bad.append(f"frames are {w}x{h}; faces are square")
        elif w not in SIZES:
            bad.append(f"frames are {w}x{h}; faces are {SIDE}x{SIDE} (full screen) or {BUST}x{BUST}")
    if blank:
        bad.append(f"{len(blank)} black or empty frames: {blank[:6]}")
    if top_cut:
        notes.append(f"art touches the top edge in {top_cut} frames (it will run off the glass)")
    if side_cut:
        notes.append(f"art fills both side edges in {side_cut} frames")
    if side_touch and sizes == {(BUST, BUST)}:
        notes.append(f"art touches a side edge in {side_touch} frames (glow? it may show a straight edge)")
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
    if sheet_frames and sheet_frames[0].size != (SIDE, SIDE):   # a 380 bust: on the bottom edge, centred (as home does)
        fw, fh = sheet_frames[0].size
        def on_glass(fr):
            c = Image.new("RGB", (SIDE, SIDE))
            c.paste(fr, ((SIDE - fw) // 2, SIDE - fh))
            return c
        sheet_frames = [on_glass(fr) for fr in sheet_frames]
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


def blocks_kb(w: int, h: int) -> int:
    """The keychain holds two RGB565 frame blocks for the face on screen, all the time."""
    return w * h * 2 * 2 // 1024


def too_big(w: int, h: int) -> str:
    """Why a face this size is refused without --big, or "" (27 Dec: a 466 scene held ~290 KB more
    PSRAM than a 380 face, which calls and music search need; its frames also outran the card)."""
    have, cap = blocks_kb(w, h), blocks_kb(BUST, BUST)
    if have <= cap:
        return ""
    return (f"NOT converted: {w}x{h} frames hold {have} KB of PSRAM for the face's two blocks, {have - cap} KB more "
            f"than a {BUST}x{BUST} face ({cap} KB), all the time; calls and music search need that room. "
            f"Make it {BUST}x{BUST}, or pass --big to convert it anyway")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("name", help="the face's name, letters, digits and - only (its folder: avatar/<name>)")
    ap.add_argument("--src", type=Path, help="the folder of PNG frames (default avatar/<name>)")
    ap.add_argument("--profile", choices=sorted(PROFILES), help="display profile for 466 frames (default 115; 380 frames get none)")
    ap.add_argument("--loop-ms", type=int, help=f"one loop (default {LOOP_MS} for 466 frames, the frames at {BUST_FPS} fps for 380)")
    ap.add_argument("--profile-line", help='adds "<name> <this>" to face-profiles.txt, e.g. "grow=1.10 bottom=12"')
    ap.add_argument("--check-drawn", action="store_true", help="only show the face on Puffs and read how it was drawn")
    ap.add_argument("--profiles-file", type=Path, default=PROFILES_TXT, help=argparse.SUPPRESS)   # tests
    ap.add_argument("--staging", type=Path, help="where it's converted (default ~/Puffs/sd-staging-<name>)")
    ap.add_argument("--dry-run", action="store_true", help="check, convert and render; no upload")
    ap.add_argument("--big", action="store_true", help=f"allow frames larger than {BUST}x{BUST} (they hold more PSRAM all the time)")
    a = ap.parse_args(argv)
    if not re.fullmatch(r"[a-z0-9][a-z0-9-]{0,30}", a.name):
        sys.exit("the name: lower-case letters, digits and - only")
    if a.check_drawn:
        return check_drawn(a.name, f"{datetime.now():%Y-%m-%d %H:%M:%S}")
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
    from PIL import Image
    import tempfile
    side = Image.open(fs[0]).size[0]
    why = too_big(*Image.open(fs[0]).size)
    if why and not a.big:
        print(why)
        return 1
    box = art_box(fs)
    if side == BUST:
        if a.profile:
            print(f"note: --profile {a.profile} ignored: {BUST} frames are not scaled")
        loop_ms = a.loop_ms or bust_loop_ms(len(fs))
        print(f"art box {box} in the {BUST} frame; no profile (a {BUST} bust, placed by the keychain); loop {loop_ms} ms")
        placed_frames = [Image.open(p).convert("RGB") for p in fs]
    else:
        profile = a.profile or "115"
        scale, off = PROFILES[profile]
        loop_ms = a.loop_ms or LOOP_MS
        print(f"art box {box} in the {SIDE} frame; profile {profile}: {scale}x from the bottom centre, base {off} px past the bottom")
        placed_frames = [placed(Image.open(p).convert("RGB"), scale, off) for p in fs]
    with tempfile.TemporaryDirectory() as t:
        sheet_path = Path(t) / f"{a.name}-sprites.png"
        sheet = Image.new("RGB", (side * len(placed_frames), side))
        for i, fr in enumerate(placed_frames):
            sheet.paste(fr, (i * side, 0))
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
                            "--name", a.name, "--rows", "1", "--loop-ms", str(loop_ms)], capture_output=True, text=True)
        print("\n".join(l for l in (r.stdout + r.stderr).splitlines()[-4:] if l.strip()))
        if r.returncode:
            print("conversion FAILED")
            return 1
    mock = ROOT / "build" / "mockups" / f"{a.name}-home.png"
    mockup(placed_frames, mock)
    size_mb = sum(p.stat().st_size for p in (staging / "puffs" / "sprites" / a.name).rglob("*") if p.is_file()) / 1e6
    print(f"staged {staging} ({size_mb:.1f} MB); mockup {mock}")
    line, start = with_start(a.profile_line, staging / "puffs" / "sprites" / a.name / "idle.bin")
    print(f"starts moving at frame {start}; profile line: {a.name} {line}".rstrip())
    if a.profile_line:   # (otherwise only printed: a line added here would block a later --profile-line)
        print(add_profile_line(a.profiles_file.expanduser(), a.name, line, a.dry_run))
    if a.profile_line and not a.dry_run and (why := reaches(a.profiles_file.expanduser(), a.name)):
        print(f"STOPPED, not uploaded: {why}")
        return 1
    if a.dry_run:
        print("dry run: not uploaded. To upload: python3 tools/puffs_upload_pals.py --src", staging, a.name)
        return 0
    if subprocess.run(["pgrep", "-f", "puffs_upload_pals.py"], capture_output=True).returncode == 0:
        print("another upload is running: not uploaded (try again when it's done)")
        return 1
    since = f"{datetime.now():%Y-%m-%d %H:%M:%S}"
    up = subprocess.run([sys.executable, str(ROOT / "tools" / "puffs_upload_pals.py"), "--src", str(staging), a.name])
    print(f"{a.name}: {'on Puffs: pick it in Faces' if up.returncode == 0 else 'upload FAILED (Puffs awake and on the home Wi-Fi?)'}")
    return up.returncode or check_drawn(a.name, since)


if __name__ == "__main__":
    sys.exit(main())
