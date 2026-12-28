"""The bridge runs inside bridge.sb (audit fix 2, owner 18 Dec: "The full sandbox")."""
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))
import puffs_helpers  # noqa: E402
import puffs_launch  # noqa: E402
puffs_launch.LOG_FILE = Path(tempfile.gettempdir()) / "puffs-launch-test.log"   # tests never write the live bridge log (18 Dec)

PROFILE = HERE / "bridge.sb"
MAC = sys.platform == "darwin" and Path("/usr/bin/sandbox-exec").is_file()


class Profile(unittest.TestCase):
    def test_profile_locks_the_home_folder(self):
        sb = PROFILE.read_text()
        self.assertIn('(deny file-read* file-write* (subpath (param "HOME")))', sb)
        self.assertIn("(deny lsopen)", sb)
        self.assertIn("(deny appleevent-send)", sb)
        self.assertIn('(deny file-write* (literal (string-append (param "CONFIG") "/config.json")))', sb)
        self.assertNotIn('(subpath (param "HOME"))\n', sb.split("(allow file-read*", 1)[1])   # home never re-opened
        # the Claude sign-in (~/.config/anthropic) is readable and refreshable, or asks fail (18 Dec 10:39)
        reads = sb.split("(allow file-read*", 1)[1].split("(allow file-write*", 1)[0]
        writes = sb.split("(allow file-write*", 1)[1].split(";;", 1)[0]
        self.assertIn('(subpath (param "ANTHROPIC"))', reads)
        self.assertIn('(subpath (param "ANTHROPIC"))', writes)
        self.assertEqual(puffs_launch.params({}, sys.executable)["ANTHROPIC"],
                         Path("~/.config/anthropic").expanduser().resolve())

    OUTSIDE = ("/opt", "/usr/local", "/Applications", "/Library", "/private/etc")

    def test_code_outside_home_is_never_written(self):
        # 26 Dec: (allow default) let the bridge rewrite Homebrew (the launcher's Python, git, gh), which run
        # outside the sandbox. The denials come after every write allow (later rules win) and cover hard links.
        sb = PROFILE.read_text()
        block = sb.split("(deny file-write* file-link", 1)[1].split(")\n\n", 1)[0]
        for place in self.OUTSIDE:
            self.assertIn(f'(subpath "{place}")', block)
        self.assertGreater(sb.index("(deny file-write* file-link"), sb.rindex("(allow file-write*"))
        self.assertNotIn("(allow file-write", sb.split("(deny file-write* file-link", 1)[1])

    def test_private_words_never_read_or_written(self):
        # 27 Dec: private-words.txt sits in CONFIG (writable) but is only for tools/check_secrets.py,
        # outside this sandbox; the bridge has no code path to it and the profile shuts it, after the allows
        sb = PROFILE.read_text()
        rule = '(deny file-read* file-write* file-link (literal (string-append (param "CONFIG") "/private-words.txt")))'
        self.assertIn(rule, sb)
        self.assertGreater(sb.index(rule), sb.rindex("(allow file-write*"))
        code = [f for f in HERE.glob("*.py") if re.search(r"private.words", f.read_text(), re.I)]
        self.assertEqual(code, [])

    def test_no_write_param_covers_code_or_backup_settings(self):
        # the launcher, tools/, the repo, the daily stamps and the backup settings stay out of reach
        import puffs_daily
        sys.path.insert(0, str(HERE.parent / "tools"))
        writes = re.findall(r'\((subpath|prefix) \(param "([A-Z_]+)"\)\)',
                            PROFILE.read_text().split("(allow file-write*", 1)[1].split(";;", 1)[0])
        self.assertEqual({k for _, k in writes}, {"CONFIG", "VAULT", "AUDIO", "CACHE", "ANTHROPIC", "LOGPREFIX"})
        p = puffs_launch.params({}, sys.executable)
        repo = Path(os.path.realpath(Path("~/puffs-keychain").expanduser()))
        protected = [HERE, HERE.parent / "tools", repo, repo / "tools", repo / ".git",
                     Path(os.path.realpath(puffs_daily.STAMPS)),
                     Path(os.path.realpath(Path("~/Library/Application Support/Puffs/backup").expanduser())),
                     Path(os.path.realpath(Path("~/Library/Application Support/Puffs/current").expanduser()))]
        for kind, k in writes:
            for q in protected:
                if kind == "prefix":
                    self.assertFalse(str(q).startswith(str(p[k])), (k, q))
                else:
                    self.assertFalse(q == p[k] or q.is_relative_to(p[k]), (k, q))
        backup = (HERE.parent / "tools" / "private_backup.py").read_text()
        self.assertIn('"~/Library/Application Support/Puffs/backup"', backup)
        self.assertIn('"~/Library/Application Support/Puffs/daily"', (HERE / "puffs_daily.py").read_text())

    def test_battery_copy_writes_only_puffs_files_in_logs(self):
        # 18 Dec: its ".battery.log.part" was outside LOGPREFIX, so the sandboxed copy silently stopped
        import inspect, puffs_sync
        src = inspect.getsource(puffs_sync.fetch_battery_log)
        self.assertIn('with_name(f"puffs-{name}.part")', src)
        self.assertTrue(puffs_sync.BATTERY_LOG.name.startswith("puffs-"))

    def test_battery_copy_lives_in_the_puffs_folder(self):
        # owner 20 Dec 8:34 AM: everything in one Puffs folder, nothing in ~/Library/Logs; the
        # sandbox already lets the bridge write there (VAULT), so the copy keeps working
        import puffs_sync
        vault = Path(puffs_launch.params({}, sys.executable)["VAULT"])
        self.assertEqual(puffs_sync.BATTERY_LOG.parent, Path("~/Documents/Puffs/Logs").expanduser())
        self.assertTrue(str(puffs_sync.BATTERY_LOG.parent.resolve()).startswith(str(vault)))
        for t in ("battery_report.py", "fps_report.py", "screen_pass.py", "battery_log.py"):
            self.assertNotIn("Library/Logs/puffs-battery", (Path(__file__).resolve().parents[2] / "tools" / t).read_text())

    def test_launcher_fills_every_param(self):
        wanted = set(re.findall(r'\(param "([A-Z_]+)"\)', PROFILE.read_text()))
        self.assertEqual(wanted, set(puffs_launch.params({}, sys.executable)))

    def test_launcher_runs_the_bridge_inside_it(self):
        argv = puffs_launch.bridge_argv({}, ["--test"], "/x/bin/python")
        self.assertEqual(argv[:3], ["/usr/bin/sandbox-exec", "-f", str(PROFILE)])
        self.assertEqual(argv[-3:], ["/x/bin/python", "puffs_bridge.py", "--test"])

    def test_switch_and_missing_profile_fall_back(self):
        self.assertIn("bridge_sandbox", puffs_launch.sandbox_reason({"bridge_sandbox": False}))
        if MAC:
            self.assertEqual(puffs_launch.sandbox_reason({}), "")

    def test_a_setting_naming_home_opens_nothing(self):
        p = puffs_launch.params({"vault": "~", "audio_dir": "/"}, sys.executable)
        self.assertTrue(str(p["VAULT"]).startswith("/nonexistent-puffs"))
        self.assertTrue(str(p["AUDIO"]).startswith("/nonexistent-puffs"))

    def test_puffsbar_starts_the_launcher(self):
        swift = (HERE.parent / "mac/PuffsBar/Sources/PuffsBar/Bridge.swift").read_text()
        self.assertIn('"-I", "puffs_launch.py"', swift)


class Helpers(unittest.TestCase):
    def test_only_three_helpers_and_checked_options(self):
        with self.assertRaises(ValueError):
            puffs_helpers.helper_argv("bash")
        with self.assertRaises(ValueError):
            puffs_helpers.helper_argv("kokoro", ["--port", "9"])
        with self.assertRaises(ValueError):
            puffs_helpers.chatterbox_extra(["--exec", "rm"])
        with self.assertRaises(ValueError):
            puffs_helpers.chatterbox_extra(["--eq", "a b; rm"])
        ok = ["--port", "8768", "--idle", "10", "--eq", "pui", "--eq-gains", '{"low": 1.5}']
        self.assertEqual(puffs_helpers.chatterbox_extra(ok), ok)

    def test_bridge_starts_helpers_through_puffs_helpers(self):
        src = (HERE / "puffs_bridge.py").read_text()
        self.assertIn('puffs_helpers.popen("kokoro")', src)
        self.assertIn('puffs_helpers.popen("chatterbox"', src)
        self.assertIn('puffs_helpers.popen("camhelper"', (HERE / "puffs_cameras.py").read_text())


@unittest.skipUnless(MAC, "macOS sandbox")
class Live(unittest.TestCase):
    """A real sandbox: the vault works, the rest of the home folder doesn't, children included."""

    def setUp(self):
        base = Path.home() / ".cache"
        base.mkdir(exist_ok=True)
        self.tmp = Path(tempfile.mkdtemp(prefix="puffs-sb-test-", dir=base))
        self.vault = self.tmp / "vault"
        self.vault.mkdir()
        self.secret = Path(tempfile.mkdtemp(prefix="puffs-sb-secret-", dir=base)) / "secret.txt"
        self.secret.write_text("not for the bridge\n")
        cfg = {"vault": str(self.vault), "audio_dir": str(self.tmp / "audio"), "model": str(self.tmp / "m/x.bin")}
        self.prefix = puffs_launch.bridge_argv(cfg, [], sys.executable)[:-2]   # sandbox-exec ... params

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)
        shutil.rmtree(self.secret.parent, ignore_errors=True)

    def run_in(self, *argv):
        return subprocess.run(self.prefix + list(argv), capture_output=True, text=True, timeout=30)

    def test_vault_works(self):
        note = self.vault / "note.md"
        r = self.run_in("/bin/sh", "-c", f"echo hi > '{note}' && /bin/cat '{note}'")
        self.assertEqual((r.returncode, r.stdout), (0, "hi\n"), r.stderr)

    def test_rest_of_home_fails_even_through_cat(self):
        self.assertNotEqual(self.run_in("/bin/cat", str(self.secret)).returncode, 0)
        self.assertNotEqual(self.run_in("/bin/ls", str(Path.home() / "Desktop")).returncode, 0)
        r = self.run_in(sys.executable, "-I", "-c", f"open({str(self.secret)!r}).read()")
        self.assertIn("Operation not permitted", r.stderr)

    def test_homebrew_and_apps_refused(self):   # 26 Dec: a harmless empty file, removed if it ever lands
        for place in ("/opt/homebrew", "/opt/homebrew/bin", "/Applications", "/Library/Caches"):
            if not Path(place).is_dir():
                continue
            probe = Path(place) / f".puffs-sb-test-{os.getpid()}"
            try:
                r = self.run_in("/usr/bin/touch", str(probe))
                self.assertFalse(probe.exists(), place)
                self.assertIn("Operation not permitted", r.stderr)
            finally:
                if probe.exists():
                    probe.unlink()

    def test_temp_folders_still_work(self):
        for place in (tempfile.gettempdir(), "/private/tmp"):
            probe = Path(os.path.realpath(place)) / f".puffs-sb-test-{os.getpid()}"
            try:
                r = self.run_in("/usr/bin/touch", str(probe))
                self.assertTrue(probe.exists(), r.stderr)
            finally:
                if probe.exists():
                    probe.unlink()

    def test_private_words_shut_even_inside_config(self):
        # a stand-in CONFIG folder (never the real ~/.config/puffs): its other files stay writable
        conf = self.tmp / "conf"
        conf.mkdir()
        words = conf / "private-words.txt"
        words.write_text("stand-in\n")
        prefix = [f"CONFIG={conf}" if a.startswith("CONFIG=") else a for a in self.prefix]
        run = lambda *argv: subprocess.run(prefix + list(argv), capture_output=True, text=True, timeout=30)
        self.assertEqual(run("/usr/bin/touch", str(conf / "watch.json")).returncode, 0)
        self.assertNotEqual(run("/bin/cat", str(words)).returncode, 0)
        for how in (f"echo x >> '{words}'", f"rm '{words}'", f"echo x > '{conf}/n' && mv '{conf}/n' '{words}'",
                    f"ln '{words}' '{conf}/w' && echo x >> '{conf}/w'"):
            run("/bin/sh", "-c", how)
            self.assertEqual(words.read_text(), "stand-in\n", how)

    def test_no_sandbox_inside_it_so_the_launcher_starts_helpers(self):
        r = self.run_in("/usr/bin/sandbox-exec", "-p", "(version 1)(allow default)", "/bin/echo", "x")
        self.assertNotEqual(r.returncode, 0)   # macOS can't nest sandboxes: why puffs_launch.py exists

    def test_launcher_refuses_anything_but_its_helpers(self):
        mine, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_DGRAM)
        threading.Thread(target=puffs_launch.Server(mine, {}).serve, daemon=True).start()
        code = ("import os, sys; sys.path.insert(0, os.getcwd()); import puffs_helpers\n"
                "try:\n    puffs_helpers.popen('bash'); print('started')\n"
                "except OSError as e:\n    print('refused', e)\n")
        r = subprocess.run(self.prefix + [sys.executable, "-I", "-c", code], cwd=str(HERE), capture_output=True,
                           text=True, timeout=30, env={**os.environ, puffs_helpers.SPAWN_FD: str(theirs.fileno())},
                           pass_fds=[theirs.fileno()])
        theirs.close()
        self.assertIn("refused", r.stdout, r.stderr)


if __name__ == "__main__":
    unittest.main()
