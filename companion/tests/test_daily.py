"""puffs_daily: once a day the bridge logs one line for the work folders and one for the private backup."""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_daily  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]


class Daily(unittest.TestCase):
    def test_one_line_each_from_the_repo(self):
        with tempfile.TemporaryDirectory() as t:
            t = Path(t)
            repo, tools = t / "repo", t / "tools"
            repo.mkdir(); tools.mkdir()
            subprocess.run(["git", "init", "-q", str(repo)], check=True)
            (tools / "worktree.sh").write_text('echo "worktrees: 0 work folders in $(basename "$PWD")"\n')
            (tools / "private_backup.py").write_text("print('noise'); print('5 refs up to date')\n")
            got = []
            puffs_daily.run_once(got.append, repo, tools)
            self.assertEqual(got, ["daily worktrees: worktrees: 0 work folders in repo",
                                   "daily backup: 5 refs up to date (exit 0)"])

    def test_no_repo_is_one_line(self):
        got = []
        puffs_daily.run_once(got.append, Path("/nonexistent-puffs"), Path("/nonexistent"))
        self.assertEqual(len(got), 1)

    def test_the_bridge_starts_it_and_the_installer_ships_its_tools(self):
        self.assertIn("puffs_daily.start(log)", (ROOT / "companion" / "puffs_bridge.py").read_text())
        inst = (ROOT / "tools" / "puffs_install.py").read_text()
        for f in ("tools/worktree.sh", "tools/private_backup.py", "tools/check_secrets.py"):
            self.assertIn(f'"{f}"', inst)


if __name__ == "__main__":
    unittest.main()
