#!/usr/bin/env python3
"""
Back up every local branch and tag to your own PRIVATE GitHub repo: unreleased work stays private, and the public
repo gets releases only.

The repo is named in ~/Library/Application Support/Puffs/backup/backup.json as {"repo": "owner/name"} (or
PUFFS_BACKUP_SLUG). There is no default: without it, nothing is pushed. 26 Dec: that file and backup-reviewed.txt
moved out of ~/.config/puffs, which the sandboxed bridge can write (it could have named another repo, or let
findings through); the old place is never read again, only noticed, so a file left there says "move it".

    python3 tools/private_backup.py            # scan what's new, check the repo is private, push, log one line
    python3 tools/private_backup.py --setup    # add the "backup" remote (no fetch refspec) and stop

What it refuses, every time:
  - a "backup" remote whose URL is not exactly the private repo's, or is origin's;
  - a repo that GitHub does not report as private (checked through the API before every push);
  - any commit with a real secret: the same patterns as tools/check_secrets.py. Author emails and private words are
    fine in a private repo, so only those two kinds of finding are let through;
  - force: branches are pushed by name, fast-forward only. A branch rewritten on purpose is held and logged.

origin (the public repo) is never named here. The "backup" remote has no fetch refspec, so nothing lands in
refs/remotes/backup: the public pre-push guard (check_secrets.py --push, which skips commits already on a remote)
still scans every commit that has only been backed up.
"""
from __future__ import annotations

import datetime
import json
import os
import pathlib
import subprocess
import sys

SETTINGS = pathlib.Path("~/Library/Application Support/Puffs/backup").expanduser()   # outside bridge.sb's write params
OLD_SETTINGS = pathlib.Path("~/.config/puffs").expanduser()   # before 26 Dec: never read, only checked for leftovers
CONFIG = pathlib.Path(os.environ.get("PUFFS_BACKUP_CONFIG", str(SETTINGS / "backup.json"))).expanduser()


def configured_slug() -> str:
    """owner/name of the private repo, or "" when none is set (then nothing is pushed)."""
    if os.environ.get("PUFFS_BACKUP_SLUG"):
        return os.environ["PUFFS_BACKUP_SLUG"]
    try:
        repo = json.loads(CONFIG.read_text()).get("repo", "")
    except (OSError, ValueError, AttributeError):
        return ""
    return repo if isinstance(repo, str) and repo.count("/") == 1 and " " not in repo else ""


SLUG = configured_slug()
URL = os.environ.get("PUFFS_BACKUP_URL", f"https://github.com/{SLUG}.git" if SLUG else "")
GH = os.environ.get("PUFFS_GH", "gh")
LOG = pathlib.Path(os.environ.get("PUFFS_BACKUP_LOG", "~/Library/Logs/puffs-backup.log")).expanduser()
REVIEWED = pathlib.Path(os.environ.get("PUFFS_BACKUP_REVIEWED", str(SETTINGS / "backup-reviewed.txt"))).expanduser()
ALLOWED_IN_PRIVATE = ("author/committer email would be public", "a private word")

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import check_secrets  # noqa: E402


def git(*a: str, check: bool = True) -> str:
    return subprocess.run(["git", *a], capture_output=True, text=True, errors="replace", check=check).stdout


def log(line: str) -> None:
    stamp = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    try:   # never through a link: the sandboxed bridge can write ~/Library/Logs/puffs-* (26 Dec)
        LOG.parent.mkdir(parents=True, exist_ok=True)
        fd = os.open(LOG, os.O_WRONLY | os.O_APPEND | os.O_CREAT | os.O_NOFOLLOW, 0o600)
        with os.fdopen(fd, "a") as f:
            f.write(f"{stamp} backup: {line}\n")
    except OSError:
        pass
    print(line)


def left_behind() -> str:
    """The old settings files, if still there (never read): a note saying to move them."""
    old = [n for n in ("backup.json", "backup-reviewed.txt") if (OLD_SETTINGS / n).exists()]
    if not old:
        return ""
    return f" ({' and '.join(old)} in ~/.config/puffs is no longer read: move to {_tilde(SETTINGS)})"


def _tilde(p: pathlib.Path) -> str:
    return str(p).replace(str(pathlib.Path.home()), "~", 1)


def remote_ok() -> str | None:
    urls = git("remote", "get-url", "--all", "backup", check=False).split()
    push = git("remote", "get-url", "--push", "--all", "backup", check=False).split()
    origin = set(git("remote", "get-url", "--all", "origin", check=False).split()) | \
        set(git("remote", "get-url", "--push", "--all", "origin", check=False).split())
    if urls != [URL] or push != [URL]:
        return f"refused: the backup remote is {urls or 'missing'}, not {URL}"
    if URL in origin or "puffs-keychain" in URL:
        return "refused: the backup URL is the public repo's"
    if git("config", "--get-all", "remote.backup.fetch", check=False).strip():
        return "refused: the backup remote has a fetch refspec (it would hide commits from the public guard)"
    return None


def is_private() -> bool:
    r = subprocess.run([GH, "api", f"repos/{SLUG}"], capture_output=True, text=True)
    try:
        return r.returncode == 0 and json.loads(r.stdout).get("private") is True
    except ValueError:
        return False


def reviewed() -> set[str]:   # "<sha8> <path>" lines a person checked by hand (made-up test values); never values
    try:
        return {l.strip() for l in REVIEWED.read_text().splitlines() if l.strip() and not l.startswith("#")}
    except OSError:
        return set()


def real_problems(shas: list[str]) -> list[str]:
    ok = reviewed()
    out = []
    for sha in shas:
        for p in check_secrets.scan_diff(git("show", "--format=", "--unified=0", sha), f"{sha[:8]} "):
            if any(a in p for a in ALLOWED_IN_PRIVATE):
                continue
            if p.split(":")[0] in ok:
                continue
            out.append(p)
    return out


def main(argv: list[str]) -> int:
    if not SLUG or not URL:
        note = left_behind()   # settings still in the old place: said in the backup log too, every day until moved
        (log if note else print)(f"backup: no private repo set in {_tilde(CONFIG)}, nothing pushed{note}")
        return 0
    if "--setup" in argv:
        if not git("remote", check=False).split().count("backup"):
            git("remote", "add", "--no-tags", "backup", URL)
        git("config", "--unset-all", "remote.backup.fetch", check=False)
        print(remote_ok() or f"backup remote ready: {URL}")
        return 0
    why = remote_ok()
    if why:
        log(why)
        return 1
    if not is_private():
        log(f"refused: GitHub does not report {SLUG} as private")
        return 1
    branches = git("for-each-ref", "--format=%(refname)", "refs/heads").split()
    tags = git("for-each-ref", "--format=%(refname)", "refs/tags").split()
    there = [l.split()[0] for l in git("ls-remote", URL, check=False).splitlines() if "\t" in l]
    known = [s for s in there if git("cat-file", "-t", s, check=False).strip()]   # what the backup already has
    new = git("rev-list", *branches, *tags, "--not", *known).split()
    bad = real_problems(new)
    held: set[str] = set()
    for p in bad:
        sha = p.split()[0]
        held |= {r for r in branches + tags
                 if subprocess.run(["git", "merge-base", "--is-ancestor", sha, r], capture_output=True).returncode == 0}
    refs = [r for r in branches + tags if r not in held]
    pushed, rejected = 0, []
    for i in range(0, len(refs), 50):   # by name, never forced; --no-verify only skips the public guard's
        chunk = refs[i:i + 50]          # email/private-word checks, which real_problems() replaced above
        r = subprocess.run(["git", "push", "--no-verify", "--porcelain", "backup", *[f"{x}:{x}" for x in chunk]],
                           capture_output=True, text=True)
        for line in r.stdout.splitlines():
            if line[:1] in ("*", " ", "=") and "\t" in line:
                pushed += 1
            elif line.startswith("!") and "\t" in line:
                rejected.append(line.split("\t")[1].split(":")[0])
    kinds = sorted({p.split(": ", 1)[1].split(" (")[0] for p in bad})
    log(f"{pushed} refs up to date in {SLUG} ({len(branches)} branches, {len(tags)} tags here); "
        f"{len(new)} new commits scanned; held for secrets {len(held)}{' (' + ', '.join(kinds) + ')' if kinds else ''}; "
        f"not fast-forward {len(rejected)}{' (' + ', '.join(x.split('/')[-1] for x in rejected[:5]) + ')' if rejected else ''}" + left_behind())
    return 1 if held or rejected else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
