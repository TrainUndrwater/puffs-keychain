"""tools/worktree.sh: work folders only in <repo>/worktrees,
finished with plain `git worktree remove`, never forced, and the branch always stays."""
import pathlib
import shutil
import subprocess
import tempfile
import unittest

TOOL = pathlib.Path(__file__).resolve().parents[2] / "tools" / "worktree.sh"


def run(*a, cwd=None, ok=True):
    r = subprocess.run(list(a), cwd=cwd, capture_output=True, text=True)
    if ok and r.returncode:
        raise AssertionError(f"{a}: {r.stdout}{r.stderr}")
    return r


class WorktreeTool(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.repo = pathlib.Path(self.tmp.name) / "repo"
        (self.repo / "tools").mkdir(parents=True)
        shutil.copy(TOOL, self.repo / "tools" / "worktree.sh")
        g = lambda *a: run("git", "-C", str(self.repo), *a)
        g("init", "-q", "-b", "dev")
        g("config", "user.email", "t@example.invalid")   # puffs-allow-secret (made up)
        g("config", "user.name", "t")
        g("add", "tools")
        g("commit", "-qm", "start")
        self.g = g

    def tearDown(self):
        self.tmp.cleanup()

    def tool(self, *a, ok=True):
        return run("bash", str(self.repo / "tools" / "worktree.sh"), *a, ok=ok)

    def test_add_puts_it_in_worktrees_and_keeps_it_out_of_git(self):
        d = self.tool("add", "topic").stdout.strip()
        self.assertEqual(pathlib.Path(d).resolve(), (self.repo / "worktrees" / "topic").resolve())
        self.assertIn("/worktrees/", (self.repo / ".git" / "info" / "exclude").read_text())
        self.assertEqual(self.g("status", "--porcelain").stdout, "")
        self.assertTrue(self.tool("list").stdout.startswith("in 0d clean topic"))

    def test_finish_refuses_uncommitted_work(self):
        d = pathlib.Path(self.tool("add", "topic").stdout.strip())
        (d / "new.txt").write_text("x")
        r = self.tool("finish", "topic", ok=False)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("uncommitted or untracked", r.stdout)
        self.assertTrue(d.exists())

    def test_finish_refuses_unmerged_commits_unless_kept_and_the_branch_stays(self):
        d = pathlib.Path(self.tool("add", "topic").stdout.strip())
        (d / "a.txt").write_text("a")
        run("git", "-C", str(d), "add", "a.txt")
        run("git", "-C", str(d), "commit", "-qm", "a")
        r = self.tool("finish", "topic", ok=False)
        self.assertIn("on no other branch and not in dev", r.stdout)
        self.assertTrue(d.exists())
        self.tool("finish", "topic", "--kept")
        self.assertFalse(d.exists())
        self.assertEqual(self.g("rev-parse", "--verify", "-q", "topic").returncode, 0)   # the branch stays

    def test_finish_a_merged_branch(self):
        d = pathlib.Path(self.tool("add", "topic").stdout.strip())
        self.tool("finish", "topic")
        self.assertFalse(d.exists())

    def test_never_forced(self):
        body = TOOL.read_text().split("set -u", 1)[1]
        self.assertNotIn("--force", body)
        removes = [l for l in body.splitlines() if "worktree remove" in l]
        self.assertEqual(len(removes), 1)
        self.assertIn('git -C "$REPO" worktree remove "$d"', removes[0])

    def test_check_is_one_line(self):
        self.tool("add", "topic")
        out = self.tool("check").stdout.strip().splitlines()
        self.assertEqual(len(out), 1)
        self.assertRegex(out[0], r"^worktrees: 1 work folders, 0 older than 7 days, 0 outside worktrees/; Puffs on disk \d+ GB, free \d+ GB$")


if __name__ == "__main__":
    unittest.main()
