#!/usr/bin/env python3
"""The bridge runs from an installed copy of one commit, not from the working folder (audit, 18 Dec 2026).

The Mac app used to start companion/puffs_bridge.py straight out of this repo, with the
app's Documents and Local Network permissions. The repo is where every thread edits, switches
branches and keeps half-done work, so whatever happened to be checked out went live on the
next restart. Now a restart only ever runs what was installed on purpose:

    tools/puffs_install.py                install the commit this repo is on (HEAD), then restart from the Puffs menu
    tools/puffs_install.py install dev    ...or a named branch or commit
    tools/puffs_install.py restart        stop the bridge so the app starts what's installed; never during a talk (--hung-talk: one that hangs)
    tools/puffs_install.py status         what's installed, and whether the repo has moved on
    tools/puffs_install.py rollback       back to the build before this one
    tools/puffs_install.py remove         run from the repo again, as before (the builds stay on disk)

A build is `git archive` of companion/ and tools/puffs_config.py from that commit, in
~/Library/Application Support/Puffs/builds/<commit>, with "current" pointing at the live one.
Only committed files get in. The Python environments (companion/.venv*) and the built
calendar reader stay in the repo and are linked, not copied: the bridge checks .venv against
requirements.txt at every start. The newest three builds are kept.
"""
from __future__ import annotations

import io
import os
import shutil
import subprocess
import sys
import tarfile
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
ROOT = Path(os.environ.get("PUFFS_INSTALL_ROOT", "~/Library/Application Support/Puffs")).expanduser()
WHAT = ["companion", "tools/puffs_config.py", "tools/worktree.sh", "tools/private_backup.py", "tools/check_secrets.py"]   # the last three: daily jobs
LINKED = [".venv", ".venv-tts", ".venv-voice", ".venv-faces", "calendar/bin", "contacts/bin", "maps/bin"]   # under companion/, never in git
KEEP = 3


def git(*args: str, repo: Path = REPO) -> str:
    r = subprocess.run(["git", "-C", str(repo), *args], capture_output=True)
    if r.returncode != 0:
        raise SystemExit(f"git {' '.join(args)}: {r.stderr.decode(errors='replace').strip()}")
    return r.stdout.decode(errors="replace").strip()


def current(root: Path = ROOT) -> Path | None:
    link = root / "current"
    return link.resolve() if link.is_symlink() and link.exists() else None


def builds(root: Path = ROOT) -> list[Path]:
    d = root / "builds"
    return sorted((p for p in d.iterdir() if p.is_dir() and not p.name.startswith(".")),
                  key=lambda p: p.stat().st_mtime, reverse=True) if d.is_dir() else []


def env_home(repo: Path) -> Path:
    """Where the Python environments live: this checkout's if it has them, else the main repo's. A worktree has none.
   """
    if (repo / "companion" / ".venv").exists():
        return repo
    common = Path(git("rev-parse", "--path-format=absolute", "--git-common-dir", repo=repo))
    return common.parent if common.name == ".git" else repo


def broken_links(build: Path) -> list[str]:
    bad = [n for n in LINKED if (build / "companion" / n).is_symlink() and not (build / "companion" / n).exists()]
    if not (build / "companion" / ".venv" / "bin").is_dir():
        bad.append(".venv (missing)")
    return bad


def _point(root: Path, target: Path) -> None:
    tmp = root / "current.new"
    if tmp.is_symlink() or tmp.exists():
        tmp.unlink()
    os.symlink(target, tmp)
    os.replace(tmp, root / "current")   # switched in one step: never a half-installed bridge


def install(ref: str = "HEAD", repo: Path = REPO, root: Path = ROOT, say=print) -> Path:
    sha = git("rev-parse", "--verify", "--short=12", ref + "^{commit}", repo=repo)
    target = root / "builds" / sha
    if not target.is_dir():
        tmp = root / "builds" / f".{sha}.tmp"
        if tmp.exists():
            shutil.rmtree(tmp)
        tmp.mkdir(parents=True)
        have = [w for w in WHAT if git("ls-tree", "--name-only", sha, "--", w, repo=repo)]   # older commits lack some
        r = subprocess.run(["git", "-C", str(repo), "archive", "--format=tar", sha, *have], capture_output=True)
        if r.returncode != 0:
            raise SystemExit(f"git archive: {r.stderr.decode(errors='replace').strip()}")
        with tarfile.open(fileobj=io.BytesIO(r.stdout)) as tar:
            tar.extractall(tmp, filter="data")
        home = env_home(repo)
        for name in LINKED:
            src = home / "companion" / name
            if src.exists():
                dst = tmp / "companion" / name
                dst.parent.mkdir(parents=True, exist_ok=True)
                if dst.is_symlink() or dst.is_file():
                    dst.unlink()
                elif dst.is_dir():   # were it ever committed by mistake: the repo's own is the one to run
                    shutil.rmtree(dst)
                os.symlink(src, dst)
        (tmp / "BUILD").write_text(f"{sha} {git('log', '-1', '--format=%cd %s', '--date=format:%d %b %H:%M', sha, repo=repo)[:120]}\n")
        os.replace(tmp, target)
    bad = broken_links(target)
    if bad:   # never switch the bridge to a build that can't start; what runs now stays
        raise SystemExit(f"not installed: {', '.join(bad)} in {target.name} lead nowhere; run this from ~/puffs-keychain")
    os.utime(target)   # newest = the one just made live
    _point(root, target)
    for old in builds(root)[KEEP:]:
        if old != target:
            shutil.rmtree(old, ignore_errors=True)
    say(f"installed {(target / 'BUILD').read_text().strip()}")
    dirty = git("status", "--porcelain", "--", "companion", "tools/puffs_config.py", repo=repo)
    if dirty:
        say("note: uncommitted changes in companion/ are NOT in this build (only committed files are installed)")
    say("Restart the bridge from the Puffs menu to run it.")
    return target


def status(repo: Path = REPO, root: Path = ROOT) -> str:
    cur = current(root)
    if cur is None:
        return "not installed: the Mac app runs the bridge from the repo folder (tools/puffs_install.py to change that)"
    head = git("rev-parse", "--short=12", "HEAD", repo=repo)
    line = f"installed: {(cur / 'BUILD').read_text().strip()}"
    if cur.name != head:
        changed = git("diff", "--stat", cur.name, "HEAD", "--", *WHAT, repo=repo)
        line += (f"\nrepo is at {head}: " + ("bridge files differ, run tools/puffs_install.py to update"
                                               if changed else "no bridge changes since"))
    return line


def rollback(root: Path = ROOT, say=print) -> Path | None:
    cur, all_ = current(root), builds(root)
    older = [b for b in all_ if b.resolve() != cur]   # resolved like current(): /var is /private/var on macOS
    if not older:
        say("no earlier build to go back to")
        return None
    os.utime(older[0], (time.time(), time.time()))
    _point(root, older[0])
    say(f"back to {(older[0] / 'BUILD').read_text().strip()}\nRestart the bridge from the Puffs menu to run it.")
    return older[0]


def restart(hung: bool = False, health=None, stop=os.kill, say=print) -> int:
    """TERM to the bridge, which the Mac app starts again. The talk check and the stop are one step."""
    import signal
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import puffs_talk
    h = (health or puffs_talk.health)()
    why = puffs_talk.refusal(h, hung)
    if why or not h:
        say(f"not now: {why or 'the bridge does not answer'}")
        return 3
    stop(int(h["pid"]), signal.SIGTERM)
    say(f"stopped {h['pid']}; the Mac app starts it again")
    return 0


def main(argv: list[str]) -> int:
    cmd = argv[0] if argv else "install"
    if cmd == "install":
        install(argv[1] if len(argv) > 1 else "HEAD")
    elif cmd == "restart":
        return restart("--hung-talk" in argv)
    elif cmd == "status":
        print(status())
    elif cmd == "rollback":
        rollback()
    elif cmd == "remove":
        link = ROOT / "current"
        if link.is_symlink():
            link.unlink()
        print("The Mac app runs the bridge from the repo folder again. Restart it from the Puffs menu.")
    else:
        print(__doc__.strip())
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
