"""tools/private_backup.py (a private repo for unreleased work, the public one for releases): it pushes only
to a repo GitHub reports private, never to origin, never forced, holds commits with real secrets, and leaves the
public pre-push guard (check_secrets.py --push) as strict as before."""
import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest

TOOLS = pathlib.Path(__file__).resolve().parents[2] / "tools"
FAKE_KEY = "sk-ant-" + "A1b2C3d4E5f6G7h8I9j0K1l2"   # puffs-allow-secret (made up, built at run time)


def run(*a, cwd=None, env=None, ok=True, stdin=None):
    r = subprocess.run(list(a), cwd=cwd, env=env, capture_output=True, text=True, input=stdin)
    if ok and r.returncode:
        raise AssertionError(f"{a}: {r.stdout}{r.stderr}")
    return r


class PrivateBackup(unittest.TestCase):
    def setUp(self):
        self.tmp = pathlib.Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.repo, self.backup, self.origin = self.tmp / "repo", self.tmp / "backup.git", self.tmp / "puffs-keychain.git"
        run("git", "init", "-q", "--bare", str(self.backup))
        run("git", "init", "-q", "--bare", str(self.origin))
        (self.repo / "tools").mkdir(parents=True)
        for f in ("private_backup.py", "check_secrets.py"):
            shutil.copy(TOOLS / f, self.repo / "tools" / f)
        self.git("init", "-q", "-b", "dev")
        self.git("config", "user.email", "someone@personal-mail.test")   # puffs-allow-secret (made up)
        self.git("config", "user.name", "t")
        self.git("remote", "add", "origin", str(self.origin))
        self.commit("a.txt", "hello\n")
        self.git("tag", "v1")
        self.gh = self.tmp / "gh"
        self.private(True)
        self.env = dict(os.environ, PUFFS_BACKUP_URL=str(self.backup), PUFFS_GH=str(self.gh), PUFFS_BACKUP_SLUG="example-owner/example-private",
                        PUFFS_BACKUP_CONFIG=str(self.tmp / "none.json"),
                        PUFFS_BACKUP_LOG=str(self.tmp / "log"), PUFFS_BACKUP_REVIEWED=str(self.tmp / "reviewed"))

    def git(self, *a, ok=True):
        return run("git", "-C", str(self.repo), *a, ok=ok)

    def commit(self, name, text):
        (self.repo / name).write_text(text)
        self.git("add", name)
        self.git("commit", "-qm", name)

    def private(self, yes):
        self.gh.write_text(f"#!/bin/sh\necho '{{\"private\": {'true' if yes else 'false'}}}'\n")
        self.gh.chmod(0o755)

    def backup_run(self, *a, ok=True):
        return run("python3", "-I", "tools/private_backup.py", *a, cwd=self.repo, env=self.env, ok=ok)

    def refs(self, bare):
        return run("git", "-C", str(bare), "for-each-ref", "--format=%(refname)").stdout.split()

    def test_pushes_branches_and_tags_and_never_origin(self):
        self.git("branch", "topic")
        self.backup_run("--setup")
        self.backup_run()
        self.assertEqual(sorted(self.refs(self.backup)), ["refs/heads/dev", "refs/heads/topic", "refs/tags/v1"])
        self.assertEqual(self.refs(self.origin), [])
        self.assertEqual(self.git("for-each-ref", "refs/remotes/backup").stdout, "")   # no tracking refs
        self.assertIn("held for secrets 0", (self.tmp / "log").read_text())

    def test_refuses_a_repo_that_is_not_private(self):
        self.backup_run("--setup")
        self.private(False)
        r = self.backup_run(ok=False)
        self.assertIn("does not report example-owner/example-private as private", r.stdout)
        self.assertEqual(self.refs(self.backup), [])

    def test_refuses_when_backup_points_at_origin(self):
        self.git("remote", "add", "backup", str(self.origin))
        self.env["PUFFS_BACKUP_URL"] = str(self.origin)
        r = self.backup_run(ok=False)
        self.assertIn("refused", r.stdout)
        self.assertEqual(self.refs(self.origin), [])

    def test_refuses_a_fetch_refspec(self):
        self.git("remote", "add", "backup", str(self.backup))   # default fetch refspec
        r = self.backup_run(ok=False)
        self.assertIn("fetch refspec", r.stdout)

    def test_holds_a_branch_with_a_real_secret_and_pushes_the_rest(self):
        self.git("checkout", "-qb", "leaky")
        self.commit("k.py", f'KEY = "{FAKE_KEY}"\n')
        self.git("checkout", "-q", "dev")
        self.backup_run("--setup")
        r = self.backup_run(ok=False)
        self.assertNotIn(FAKE_KEY, r.stdout + (self.tmp / "log").read_text())   # never the value
        self.assertIn("held for secrets 1 (possible Anthropic API key)", r.stdout)
        self.assertEqual(sorted(self.refs(self.backup)), ["refs/heads/dev", "refs/tags/v1"])

    def test_never_forced(self):
        self.backup_run("--setup")
        self.backup_run()
        self.git("commit", "-q", "--amend", "-m", "rewritten")
        r = self.backup_run(ok=False)
        self.assertIn("not fast-forward 1 (dev)", r.stdout)
        src = (TOOLS / "private_backup.py").read_text()
        self.assertNotIn("--force", src)
        self.assertIn('f"{x}:{x}"', src)   # refspecs without a leading +
        self.assertNotIn('f"+', src)
        self.assertNotIn("origin\", \"", src)

    def test_the_public_guard_still_scans_backed_up_commits(self):
        self.backup_run("--setup")
        self.backup_run()
        sha = self.git("rev-parse", "dev").stdout.strip()
        zero = "0" * 40
        r = run("python3", "-I", "tools/check_secrets.py", "--push", cwd=self.repo, ok=False,
                stdin=f"refs/heads/dev {sha} refs/heads/dev {zero}\n")
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("author/committer email would be public", r.stderr)


    def test_no_repo_set_pushes_nothing(self):
        # the repo is never written in the code: without backup.json (or the env), nothing is pushed
        env = {k: v for k, v in self.env.items() if k not in ("PUFFS_BACKUP_SLUG", "PUFFS_BACKUP_URL")}
        r = run("python3", "-I", "tools/private_backup.py", cwd=self.repo, env=env)
        self.assertIn("nothing pushed", r.stdout)
        self.assertEqual(self.refs(self.backup), [])
        (self.tmp / "none.json").write_text('{"repo": "example-owner/example-private"}')
        env["PUFFS_BACKUP_URL"] = str(self.backup)
        run("python3", "-I", "tools/private_backup.py", "--setup", cwd=self.repo, env=env)
        run("python3", "-I", "tools/private_backup.py", cwd=self.repo, env=env)
        self.assertIn("refs/heads/dev", self.refs(self.backup))

    def test_settings_moved_out_of_the_bridges_reach(self):
        # 26 Dec: ~/.config/puffs is writable by the sandboxed bridge, so backup.json and backup-reviewed.txt live in
        # ~/Library/Application Support/Puffs/backup; the old ones are never read, only reported as "move it"
        home = self.tmp / "home"
        old = home / ".config" / "puffs"
        old.mkdir(parents=True)
        (old / "backup.json").write_text('{"repo": "example-owner/example-private"}')
        (old / "backup-reviewed.txt").write_text("deadbeef k.py\n")
        env = {k: v for k, v in self.env.items()
               if k not in ("PUFFS_BACKUP_SLUG", "PUFFS_BACKUP_URL", "PUFFS_BACKUP_CONFIG", "PUFFS_BACKUP_REVIEWED")}
        env["HOME"] = str(home)
        r = run("python3", "-I", "tools/private_backup.py", cwd=self.repo, env=env)
        self.assertIn("backup: no private repo set in ~/Library/Application Support/Puffs/backup/backup.json", r.stdout)
        self.assertIn("backup.json and backup-reviewed.txt in ~/.config/puffs is no longer read: move", r.stdout)
        self.assertIn("no longer read", (self.tmp / "log").read_text())
        new = home / "Library" / "Application Support" / "Puffs" / "backup"
        new.mkdir(parents=True)
        (old / "backup.json").rename(new / "backup.json")
        (old / "backup-reviewed.txt").rename(new / "backup-reviewed.txt")
        env["PUFFS_BACKUP_URL"] = str(self.backup)   # the named repo, pushed to the local bare copy
        run("python3", "-I", "tools/private_backup.py", "--setup", cwd=self.repo, env=env)
        r = run("python3", "-I", "tools/private_backup.py", cwd=self.repo, env=env)
        self.assertIn("refs up to date in example-owner/example-private", r.stdout)
        self.assertNotIn("no longer read", r.stdout)
        src = (TOOLS / "private_backup.py").read_text()
        self.assertNotIn('"~/.config/puffs/backup', src)

    def test_backup_log_never_follows_a_link(self):
        target = self.tmp / "elsewhere"
        target.write_text("")
        (self.tmp / "log").symlink_to(target)
        self.backup_run("--setup")
        self.backup_run()
        self.assertEqual(target.read_text(), "")

    def test_no_repo_name_in_the_code(self):
        src = (TOOLS / "private_backup.py").read_text()
        self.assertNotIn('PUFFS_BACKUP_SLUG", "', src)    # no default repo


if __name__ == "__main__":
    unittest.main()
