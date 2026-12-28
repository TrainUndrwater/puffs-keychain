"""Once a day, from the bridge: one line on the work folders (tools/worktree.sh check) and the private backup
(tools/private_backup.py, which does nothing unless a private repo is set). Both run in the Puffs repo,
from the installed copies of those tools; each writes one line to the bridge log (counts only, never file contents).

26 Dec: inside bridge.sb they can't run (the sandbox can't read tools/: exit 126 and 2), and they shouldn't: the
backup pushes with git and gh. So the launcher (puffs_launch.py, outside the sandbox) runs them. The bridge sends
only a job name; Jobs below builds both fixed commands itself, runs one at a time and each at most once in 23 hours
(its timestamps live where the bridge can't write), and hands back the result line. Standard library only: the
launcher imports it. A bridge started without the launcher (no sandbox) uses the same Jobs in its own process.
"""
from __future__ import annotations

import os
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOLS = HERE.parent / "tools"
REPO = Path(os.environ.get("PUFFS_REPO", "~/puffs-keychain")).expanduser()
STAMPS = Path("~/Library/Application Support/Puffs/daily").expanduser()   # outside every bridge.sb write param
NAMES = ("worktrees", "backup")
FIRST_WAIT, EVERY = 600, 86400   # ten minutes after the bridge starts, then daily
GAP = 23 * 3600                  # the launcher refuses a job asked for again sooner


def _last(text: str) -> str:
    lines = [l for l in text.splitlines() if l.strip()]
    return lines[-1][:300] if lines else "(no output)"


def result_line(name: str, rc: int, out: str, err: str) -> str:
    """What follows "daily <name>: " in the log: the job's own line, or why it stopped (stderr's last line, home as ~)."""
    line = _last(out)
    if line.startswith(name):
        return line
    why = _last(err).replace(str(Path.home()), "~")[:200] if err.strip() else "no message"
    return f"{line} (exit {rc}: {why})"


class Jobs:
    """The two daily jobs, run outside the bridge's sandbox: fixed commands, one at a time, each once in 23 h."""

    def __init__(self, repo: Path = REPO, tools: Path = TOOLS, stamps: Path = STAMPS, python: str = sys.executable):
        self.repo, self.tools, self.stamps, self.python = Path(repo), Path(tools), Path(stamps), python
        self.lock = threading.Lock()
        self.running: str | None = None

    def argv(self, name: str) -> list[str]:
        if name == "worktrees":
            return ["/bin/bash", str(self.tools / "worktree.sh"), "check"]
        if name == "backup":
            return [self.python, "-I", str(self.tools / "private_backup.py")]
        raise ValueError(f"no daily job called {name!r}")

    def claim(self, name: str) -> None:
        """Refuses (ValueError / OSError) an unknown name, a second job while one runs, a repeat within 23 h."""
        if name not in NAMES:
            raise ValueError(f"no daily job called {name!r}")
        with self.lock:
            if self.running:
                raise OSError(f"daily {self.running} is still running")
            stamp = self.stamps / f"{name}.last"
            try:
                last = float(stamp.read_text().strip() or 0)
            except (OSError, ValueError):
                last = 0.0
            if 0 <= time.time() - last < GAP:
                raise OSError(f"daily {name} already ran in the last 23 hours")
            self.stamps.mkdir(parents=True, exist_ok=True)
            stamp.write_text(f"{int(time.time())}\n")   # rounded down; written before it runs: a crash never repeats it sooner
            self.running = name

    def run(self, name: str) -> str:
        """Run a claimed job; the result line (see result_line)."""
        try:
            if not (self.repo / ".git").exists():
                return f"no Puffs repo at {str(self.repo).replace(str(Path.home()), '~')}, skipped"
            env = dict(os.environ, PATH=os.environ.get("PATH", "/usr/bin:/bin") + ":/opt/homebrew/bin:/usr/local/bin")
            env.setdefault("PUFFS_GH", shutil.which("gh", path=env["PATH"]) or "gh")
            try:
                r = subprocess.run(self.argv(name), cwd=self.repo, env=env, stdin=subprocess.DEVNULL,
                                   capture_output=True, text=True, timeout=1800)
            except (OSError, subprocess.SubprocessError) as e:
                return f"not run ({type(e).__name__})"
            return result_line(name, r.returncode, r.stdout, r.stderr)
        finally:
            with self.lock:
                self.running = None


def run_once(log, ask=None) -> None:
    """Both jobs, one after the other. ask(name) -> result line (the launcher's, or a local Jobs without one)."""
    if ask is None:
        import puffs_helpers
        ask = puffs_helpers.daily
    for name in NAMES:
        try:
            log(f"daily {name}: {ask(name)}")
        except (OSError, ValueError) as e:
            log(f"daily {name}: not run ({str(e)[:200]})")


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
