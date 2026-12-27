"""Once a day, from the bridge: one line on the work folders (tools/worktree.sh check) and the private backup
(tools/private_backup.py, which does nothing unless a private repo is set). Both run in the Puffs repo,
from the installed copies of those tools; each writes one line to the bridge log (counts only, never file contents)."""
from __future__ import annotations

import os
import shutil
import subprocess
import sys
import threading
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1] / "tools"
REPO = Path(os.environ.get("PUFFS_REPO", "~/puffs-keychain")).expanduser()
FIRST_WAIT, EVERY = 600, 86400   # ten minutes after the bridge starts, then daily


def _last(text: str) -> str:
    lines = [l for l in text.splitlines() if l.strip()]
    return lines[-1][:300] if lines else "(no output)"


def run_once(log, repo: Path = REPO, tools: Path = TOOLS) -> None:
    if not (repo / ".git").exists():
        log(f"daily: no Puffs repo at {repo}, skipped")
        return
    env = dict(os.environ, PATH=os.environ.get("PATH", "") + ":/opt/homebrew/bin:/usr/local/bin")
    env.setdefault("PUFFS_GH", shutil.which("gh", path=env["PATH"]) or "gh")
    for name, cmd in (("worktrees", ["bash", str(tools / "worktree.sh"), "check"]),
                      ("backup", [sys.executable, "-I", str(tools / "private_backup.py")])):
        try:
            r = subprocess.run(cmd, cwd=repo, env=env, capture_output=True, text=True, timeout=1800)
            line = _last(r.stdout)
            log(f"daily {name}: {line}" if line.startswith(name) else f"daily {name}: {line} (exit {r.returncode})")
        except (OSError, subprocess.SubprocessError) as e:
            log(f"daily {name}: not run ({type(e).__name__})")


def start(log, stop: threading.Event | None = None) -> threading.Thread:
    stop = stop or threading.Event()

    def loop():
        if stop.wait(FIRST_WAIT):
            return
        while True:
            run_once(log)
            if stop.wait(EVERY):
                return
    t = threading.Thread(target=loop, daemon=True, name="daily")
    t.start()
    return t
