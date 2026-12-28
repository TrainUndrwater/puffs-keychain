"""puffs_daily: once a day the bridge logs one line for the work folders and one for the private backup.
26 Dec: the launcher runs them (outside the sandbox), from a job name only, one at a time, each once in 23 h."""
import os
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
import puffs_daily  # noqa: E402
import puffs_helpers  # noqa: E402
import puffs_launch  # noqa: E402
puffs_launch.LOG_FILE = Path(tempfile.gettempdir()) / "puffs-launch-test.log"   # never the live bridge log

ROOT = HERE.parent


class Daily(unittest.TestCase):
    def setUp(self):
        self.t = Path(tempfile.mkdtemp())
        self.repo, self.tools, self.stamps = self.t / "repo", self.t / "tools", self.t / "stamps"
        self.repo.mkdir(); self.tools.mkdir()
        subprocess.run(["git", "init", "-q", str(self.repo)], check=True)
        self.jobs = puffs_daily.Jobs(self.repo, self.tools, self.stamps)

    def tearDown(self):
        import shutil
        shutil.rmtree(self.t, ignore_errors=True)

    def ask(self, name):
        self.jobs.claim(name)
        return self.jobs.run(name)

    def test_one_line_each_from_the_repo(self):
        (self.tools / "worktree.sh").write_text('echo "worktrees: 0 work folders in $(basename "$PWD")"\n')
        (self.tools / "private_backup.py").write_text("print('noise'); print('5 refs up to date')\n")
        got = []
        puffs_daily.run_once(got.append, self.ask)
        self.assertEqual(got, ["daily worktrees: worktrees: 0 work folders in repo",
                               "daily backup: 5 refs up to date (exit 0: no message)"])

    def test_a_failure_says_why(self):   # 26 Dec: exit 126 and 2 with no output, for days
        (self.tools / "worktree.sh").write_text('echo "first" >&2; echo "Operation not permitted" >&2; exit 126\n')
        (self.tools / "private_backup.py").write_text("import sys; sys.exit('no backup.json')\n")
        got = []
        puffs_daily.run_once(got.append, self.ask)
        self.assertEqual(got, ["daily worktrees: (no output) (exit 126: Operation not permitted)",
                               "daily backup: (no output) (exit 1: no backup.json)"])

    def test_result_line_format(self):   # 14696820's: the job's own line, else stderr's last line with ~, exit code
        self.assertEqual(puffs_daily.result_line("backup", 0, "x\nbackup: ok\n", ""), "backup: ok")
        self.assertEqual(puffs_daily.result_line("backup", 2, "", f"a\n{Path.home()}/x: denied\n"),
                         "(no output) (exit 2: ~/x: denied)")
        self.assertEqual(puffs_daily.result_line("worktrees", 1, "half\n", ""), "half (exit 1: no message)")

    def test_no_repo_is_one_line(self):
        jobs = puffs_daily.Jobs(Path("/nonexistent-puffs"), self.tools, self.stamps)
        got = []
        puffs_daily.run_once(got.append, lambda n: (jobs.claim(n), jobs.run(n))[1])
        self.assertEqual(len(got), 2)
        self.assertIn("no Puffs repo", got[0])

    def test_unknown_names_refused(self):
        for bad in ("bash", "", "worktrees; rm", "../backup", None):
            with self.assertRaises(ValueError):
                self.jobs.claim(bad)
        self.assertFalse(self.stamps.exists())

    def test_second_job_while_one_runs_refused(self):
        self.jobs.claim("worktrees")
        with self.assertRaises(OSError):
            self.jobs.claim("backup")
        self.jobs.run("worktrees")   # done: the other may go
        self.jobs.claim("backup")

    def test_repeat_within_23_hours_refused(self):
        (self.tools / "worktree.sh").write_text('echo "worktrees: 0"\n')
        self.assertEqual(self.ask("worktrees"), "worktrees: 0")
        with self.assertRaises(OSError):
            self.jobs.claim("worktrees")
        (self.stamps / "worktrees.last").write_text(f"{time.time() - 23 * 3600 - 5:.0f}\n")
        self.assertEqual(self.ask("worktrees"), "worktrees: 0")

    def test_commands_are_fixed(self):
        self.assertEqual(self.jobs.argv("worktrees"), ["/bin/bash", str(self.tools / "worktree.sh"), "check"])
        self.assertEqual(self.jobs.argv("backup")[1:], ["-I", str(self.tools / "private_backup.py")])
        self.assertEqual(puffs_daily.TOOLS, HERE.parent / "tools")
        self.assertTrue(str(puffs_daily.STAMPS).startswith(str(Path.home() / "Library/Application Support/Puffs")))

    def test_through_the_launcher_only_a_name(self):
        (self.tools / "worktree.sh").write_text('echo "worktrees: via launcher"\n')
        mine, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_DGRAM)
        srv = puffs_launch.Server(mine, {})
        srv.jobs = self.jobs
        threading.Thread(target=srv.serve, daemon=True).start()
        old = puffs_helpers._link
        puffs_helpers._link = puffs_helpers.Link(theirs.detach())
        try:
            self.assertEqual(puffs_helpers.daily("worktrees", timeout=30), "worktrees: via launcher")
            with self.assertRaises(OSError):   # again within 23 h
                puffs_helpers.daily("worktrees", timeout=30)
            with self.assertRaises(OSError):
                puffs_helpers.daily("rm -rf", timeout=30)
            with self.assertRaises(OSError):   # no pipe, no job
                puffs_helpers._link.ask({"op": "daily", "name": "backup"})
        finally:
            puffs_helpers._link.sock.close()
            puffs_helpers._link = old

    def test_the_bridge_starts_it_and_the_installer_ships_its_tools(self):
        self.assertIn("puffs_daily.start(log)", (ROOT / "companion" / "puffs_bridge.py").read_text())
        src = (HERE / "puffs_daily.py").read_text()
        self.assertNotIn("subprocess.run(self.argv(name)", src.split("def run_once", 1)[1])   # the bridge only asks
        inst = (ROOT / "tools" / "puffs_install.py").read_text()
        for f in ("tools/worktree.sh", "tools/private_backup.py", "tools/check_secrets.py"):
            self.assertIn(f'"{f}"', inst)


if __name__ == "__main__":
    unittest.main()
