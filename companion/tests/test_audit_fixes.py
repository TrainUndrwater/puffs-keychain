"""Fixes from the security audit of 18 Dec 2026 (presence and behaviour, kept small for preflash)."""
import json, os, shutil, subprocess, sys, tempfile, textwrap, time, types, unittest
from pathlib import Path
HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
import puffs_bridge
import puffs_tools


class OwnPackages(unittest.TestCase):
    """7: the bridge's own venv is compared with requirements.txt at start."""

    def _venv(self, d: Path, pkgs: dict):
        sp = d / ".venv/lib/python3.13/site-packages"
        for n, v in pkgs.items():
            (sp / f"{n}-{v}.dist-info").mkdir(parents=True)
            (sp / f"{n}-{v}.dist-info/METADATA").write_text(f"Name: {n}\nVersion: {v}\n\n")

    def test_matching_venv_passes_and_a_stray_package_stops_the_start(self):
        with tempfile.TemporaryDirectory() as t:
            d = Path(t)
            (d / "requirements.txt").write_text("anthropic==2.18.0 \\\n    --hash=sha256:aa\nidna==3.21\n")
            self._venv(d, {"anthropic": "2.18.0", "idna": "3.21", "pip": "26.2.2"})
            self.assertEqual(puffs_bridge.own_packages_problems(str(d / ".venv"), d), [])
            self._venv(d, {"evilpkg": "1.0"})
            bad = puffs_bridge.own_packages_problems(str(d / ".venv"), d)
            self.assertEqual(len(bad), 1)
            self.assertIn("not in lock: evilpkg==1.0", bad[0])

    def test_another_python_is_left_alone(self):
        with tempfile.TemporaryDirectory() as t:
            self.assertEqual(puffs_bridge.own_packages_problems("/usr", Path(t)), [])

    def test_wired_into_startup(self):
        src = (HERE / "puffs_bridge.py").read_text()
        self.assertIn("problems += own_packages_problems()", src)


class HandedToPrograms(unittest.TestCase):
    """2: a protected path can't be handed to another program either."""

    def test_popen_with_a_protected_path_is_refused(self):
        with tempfile.TemporaryDirectory() as t:
            docs = Path(t) / "Documents"
            (docs / "Taxes").mkdir(parents=True)
            (docs / "Puffs").mkdir()
            (docs / "Taxes/2026.pdf").write_text("secret")
            (docs / "Puffs/ok.md").write_text("fine")
            code = textwrap.dedent(f"""
                import subprocess, sys
                sys.path.insert(0, {str(HERE)!r})
                import puffs_paths
                g = puffs_paths.Guard([{str(docs / "Puffs")!r}], [], protected=({str(docs)!r},))
                sys.addaudithook(g.hook)
                out = []
                for name, argv, kw in [
                    ("cat_taxes", ["cat", {str(docs / "Taxes/2026.pdf")!r}], {{}}),
                    ("cat_lower", ["cat", {str(docs).replace("Documents", "documents") + "/Taxes/2026.pdf"!r}], {{}}),
                    ("cwd_taxes", ["true"], {{"cwd": {str(docs / "Taxes")!r}}}),
                    ("cat_ok", ["cat", {str(docs / "Puffs/ok.md")!r}], {{}}),
                    ("say_words", ["echo", "--", "/ is a slash and ~ is a tilde"], {{}}),
                ]:
                    try:
                        subprocess.run(argv, capture_output=True, **kw); out.append(name + ":ran")
                    except PermissionError:
                        out.append(name + ":refused")
                print(",".join(out))
            """)
            r = subprocess.run([sys.executable, "-I", "-c", code], capture_output=True, text=True)
            self.assertEqual(r.stdout.strip(), "cat_taxes:refused,cat_lower:refused,cwd_taxes:refused,"
                                               "cat_ok:ran,say_words:ran", r.stderr)


NS = types.SimpleNamespace
ANSWER = '{"state":"idle","show":"x","done":true,"tone":"neutral","say":"Done."}'


class FakeStream:
    def __init__(self, final, events=()):
        self.final, self.events = final, list(events)
    def __enter__(self):
        return self
    def __exit__(self, *a):
        return False
    def __iter__(self):
        return iter(self.events)
    def get_final_message(self):
        return self.final


def calls_round(*names, before=()):
    blocks = list(before) + [NS(type="tool_use", id=f"t{i}", name=n, input={}) for i, n in enumerate(names)]
    return FakeStream(NS(stop_reason="tool_use", content=blocks))


def answer_round():
    ev = [NS(type="content_block_delta", delta=NS(type="text_delta", text=ANSWER))]
    return FakeStream(NS(stop_reason="end_turn", content=[NS(type="text", text=ANSWER)]), ev)


class RecordingTools:
    music_said = None
    def __init__(self):
        self.ran = []
    def run(self, name, inp):
        self.ran.append(name)
        return "ok", False


ALL = [{"name": n} for n in ("mail_read", "mail_search", "remember", "vault_update", "vault_append", "list_add",
                             "create_watch", "handoff_to_desktop", "draft_email", "list_read")]


class HeldAfterReading(unittest.TestCase):
    """4: once a turn has read mail or the web, the saving tools are put away until the next ask."""

    def run_rounds(self, rounds):
        b = puffs_bridge.Brain.__new__(puffs_bridge.Brain)
        b.history, b.tools, b.cfg = [], RecordingTools(), {"api_model": "m"}
        b.MAX_TOOL_ROUNDS = 5
        it, self.offered, self.systems = iter(rounds), [], []
        def stream(**k):
            self.offered.append([d["name"] for d in k.get("tools", [])])
            self.systems.append(" ".join(x["text"] for x in k["system"]))
            return next(it)
        client = NS(beta=NS(messages=NS(stream=stream)))
        st = {"deadline": time.time() + 5, "said": False, "t0": time.time()}
        list(b._rounds(client, ALL, [], st))
        return b

    def test_after_mail_the_saving_tools_are_gone_but_drafting_stays(self):
        b = self.run_rounds([calls_round("mail_read"), calls_round("remember", "draft_email"), answer_round()])
        self.assertIn("remember", self.offered[0])                      # a clean turn has everything
        for held in puffs_tools.HELD_AFTER_READING:
            self.assertNotIn(held, self.offered[1])
        self.assertIn("draft_email", self.offered[1])
        self.assertIn("put away", self.systems[1])
        self.assertNotIn("put away", self.systems[0])
        # and even if Claude names one anyway, it doesn't run
        self.assertEqual(b.tools.ran, ["mail_read", "draft_email"])
        held = [r for m in b.history if m["role"] == "user" for r in m["content"] if r.get("is_error")]
        self.assertEqual(len(held), 1)
        self.assertIn("Not saved", held[0]["content"])

    def test_a_save_asked_for_alongside_the_read_still_runs(self):
        """Decided before anything was read (same reply, no web results before it)."""
        b = self.run_rounds([calls_round("remember", "mail_search"), answer_round()])
        self.assertEqual(b.tools.ran, ["remember", "mail_search"])

    def test_a_save_right_after_web_results_in_one_reply_is_held(self):
        web = [NS(type="server_tool_use", id="s1", name="web_search", input={}),
               NS(type="web_search_tool_result", tool_use_id="s1", content=[])]
        b = self.run_rounds([calls_round("vault_update", "list_read", before=web), calls_round("create_watch"),
                             answer_round()])
        self.assertEqual(b.tools.ran, ["list_read"])
        self.assertNotIn("create_watch", self.offered[1])

    def test_no_reading_no_change(self):
        b = self.run_rounds([calls_round("list_read"), calls_round("list_add"), answer_round()])
        self.assertEqual(b.tools.ran, ["list_read", "list_add"])
        self.assertEqual(self.offered[0], self.offered[1])


class DailyCeiling(unittest.TestCase):
    """5: asks, Mac jobs and web-watch checks are counted per day and stop at a limit."""

    def setUp(self):
        import puffs_budget
        self.pb = puffs_budget
        self.t = tempfile.TemporaryDirectory()
        self.f = Path(self.t.name) / "daily-use.json"
        self.clock = [time.mktime((2026, 12, 18, 10, 0, 0, 0, 0, -1))]
        self.said = []
        self.d = puffs_budget.Daily({"jobs": 2, "asks": 1, "web_checks": 0}, self.f, lambda: self.clock[0], self.said.append)

    def tearDown(self):
        self.t.cleanup()

    def test_counts_stops_and_starts_again_at_midnight(self):
        self.assertTrue(self.d.take("jobs") and self.d.take("jobs"))
        self.assertFalse(self.d.take("jobs"))
        self.assertFalse(self.d.take("jobs"))
        self.assertEqual(len(self.said), 1)                       # said once, not on every refusal
        self.assertEqual(self.d.left("jobs"), 0)
        self.assertTrue(all(self.d.take("web_checks") for _ in range(100)))   # 0 = no limit
        self.clock[0] += 86400
        self.assertTrue(self.d.take("jobs"))

    def test_survives_a_restart_and_the_file_is_private(self):
        self.d.take("jobs"); self.d.take("jobs")
        again = self.pb.Daily({"jobs": 2}, self.f, lambda: self.clock[0], self.said.append)
        self.assertFalse(again.take("jobs"))
        self.assertEqual(self.f.stat().st_mode & 0o777, 0o600)

    def test_an_ask_past_the_limit_gets_a_spoken_line_and_no_claude(self):
        b = puffs_bridge.Brain.__new__(puffs_bridge.Brain)
        b.cfg, b.history, b.session_id, b.last, b.budget = {"brain": "api", "memory_minutes": 15}, [], None, time.time(), self.d
        b._api_stream = lambda text: iter([("say", "from Claude")])
        self.assertEqual([v for k, v in b.ask_stream("hi") if k == "say"], ["from Claude"])
        self.assertEqual([v for k, v in b.ask_stream("hi") if k == "say"], [self.pb.DONE_FOR_TODAY])

    def test_jobs_and_web_watches_ask_the_counter(self):
        import puffs_jobs, puffs_watch
        j = puffs_jobs.LongJobs.__new__(puffs_jobs.LongJobs)
        j.lock, j.state, j.budget = __import__("threading").Lock(), {"jobs": [], "next": 1}, self.d
        j._cancel, j._save, j.activity, j.log, j._run = {}, lambda: None, lambda *a: None, lambda *a: None, lambda jid: None
        j.start("One", "do it"); j.state["jobs"][0]["status"] = "done"
        j.start("Two", "do it"); j.state["jobs"][1]["status"] = "done"
        with self.assertRaises(ValueError) as e:
            j.start("Three", "do it")
        self.assertIn("for today", str(e.exception))
        src = (HERE / "puffs_watch.py").read_text()
        self.assertIn('budget.take("web_checks")', src)
        self.assertIn("puffs_budget.Daily(cfg.get(\"daily_limits\")", (HERE / "puffs_bridge.py").read_text())


class FakeSecurity:
    """Stands in for /usr/bin/security: a dict, speaking the two commands Puffs uses."""
    def __init__(self):
        self.items, self.argv_seen = {}, []
    def __call__(self, args=None, stdin=None):
        self.argv_seen.append(args)
        if args and args[0] == "find-generic-password":
            v = self.items.get((args[args.index("-s") + 1], args[args.index("-a") + 1]))
            return NS(returncode=0 if v else 44, stdout=(v or "") + "\n", stderr="")
        import shlex
        w = shlex.split(stdin)
        self.items[(w[w.index("-s") + 1], w[w.index("-a") + 1])] = w[w.index("-w") + 1]
        return NS(returncode=0, stdout="", stderr="")


class SigninsInKeychain(unittest.TestCase):
    """3: sign-in files become pointers; the values live in the Keychain."""

    def setUp(self):
        import puffs_secrets, puffs_mail
        self.ps, self.pm = puffs_secrets, puffs_mail
        self.sec = FakeSecurity()
        self._old = (puffs_secrets._run, puffs_mail.subprocess)
        puffs_secrets._run = self.sec
        puffs_secrets._cache.clear()
        puffs_mail._keychain_cache.clear()
        fake = self.sec
        puffs_mail.subprocess = NS(run=lambda argv, input=None, **k: fake(argv[1:] if argv[1:] != ["-i"] else None, input))
        self.t = tempfile.TemporaryDirectory()
        self.d = Path(self.t.name)
        self.tok = {"refresh_token": "1//r-\"quoted\"\\x", "access_token": "ya", "expiry": 5}
        (self.d / "google-sdm.json").write_text(json.dumps(self.tok))
        (self.d / "google-sdm-client.json").write_text(json.dumps({"web": {"client_id": "c", "client_secret": "s"}}))
        (self.d / "gmail-home.json").write_text(json.dumps({"refresh_token": "g"}))
        (self.d / "cameras-settings.json").write_text("{}")
        self.cfg = self.d / "config.json"
        self.cfg.write_text(json.dumps({"token": "bridge-token-stays", "mail_accounts": [
            {"name": "work", "provider": "fastmail", "token": "fm-secret"},
            {"name": "home", "provider": "gmail", "address": "me@example.com"}]}))
        os.chmod(self.cfg, 0o600)

    def tearDown(self):
        self.ps._run, self.pm.subprocess = self._old
        self.t.cleanup()

    def test_plain_files_still_work_untouched(self):
        self.assertEqual(self.ps.load_json(self.d / "google-sdm.json"), self.tok)
        wrote = []
        self.ps.save_json(self.d / "google-sdm.json", {"a": 1}, lambda p, o: wrote.append((p.name, o)))
        self.assertEqual(wrote, [("google-sdm.json", {"a": 1})])
        self.assertEqual(self.sec.items, {})

    def test_migrate_moves_signins_and_leaves_pointers(self):
        plan = [w for w, _ in self.ps.plan(self.d, json.loads(self.cfg.read_text()))]
        self.assertEqual(plan, ["google-sdm.json", "google-sdm-client.json", "gmail-home.json",
                                "mail account work (token)"])
        self.assertEqual(self.ps.migrate(self.d, self.cfg, say=lambda m: None), 4)
        self.assertEqual(json.loads((self.d / "google-sdm.json").read_text()), {"keychain": "google-sdm"})
        self.assertNotIn("1//r", (self.d / "google-sdm.json").read_text())
        self.assertEqual((self.d / "google-sdm.json").stat().st_mode & 0o777, 0o600)
        self.assertEqual((self.d / "cameras-settings.json").read_text(), "{}")          # not a sign-in
        self.ps._cache.clear()
        self.assertEqual(self.ps.load_json(self.d / "google-sdm.json"), self.tok)        # odd characters survive
        cfg = json.loads(self.cfg.read_text())
        self.assertEqual(cfg["mail_accounts"][0]["token"], "keychain")
        self.assertEqual(cfg["token"], "bridge-token-stays")
        self.assertEqual(self.cfg.stat().st_mode & 0o777, 0o600)
        self.assertNotIn("fm-secret", self.cfg.read_text())
        self.assertEqual(self.pm.keychain_get("work"), "fm-secret")
        self.assertEqual(self.ps.plan(self.d, cfg), [])                                   # nothing left; safe to run twice
        self.assertEqual(self.ps.migrate(self.d, self.cfg, say=lambda m: None), 0)
        for argv in self.sec.argv_seen:                                                   # values never on a command line
            self.assertNotIn("fm-secret", " ".join(argv or []))

    def test_a_refreshed_token_goes_back_to_the_keychain_not_the_file(self):
        import puffs_cameras
        self.ps.migrate(self.d, self.cfg, say=lambda m: None)
        g = puffs_cameras.Google({"token_file": str(self.d / "google-sdm.json"),
                                  "client_file": str(self.d / "google-sdm-client.json")})
        old_http = puffs_cameras._http
        puffs_cameras._http = lambda *a, **k: {"access_token": "fresh", "expires_in": 3600}
        try:
            self.assertEqual(g.token(), "fresh")
        finally:
            puffs_cameras._http = old_http
        self.assertEqual(json.loads((self.d / "google-sdm.json").read_text()), {"keychain": "google-sdm"})
        self.ps._cache.clear()   # the hour's token stays in memory; the Keychain keeps the lasting sign-in
        self.assertNotEqual(self.ps.load_json(self.d / "google-sdm.json")["access_token"], "fresh")
        g._tok["expiry"] = 0     # ...but a new refresh token from Google does go back to the Keychain
        puffs_cameras._http = lambda *a, **k: {"access_token": "fresh2", "expires_in": 3600, "refresh_token": "new-r"}
        try:
            self.assertEqual(g.token(), "fresh2")
        finally:
            puffs_cameras._http = old_http
        self.ps._cache.clear()
        self.assertEqual(self.ps.load_json(self.d / "google-sdm.json")["refresh_token"], "new-r")
        self.assertEqual(json.loads((self.d / "google-sdm.json").read_text()), {"keychain": "google-sdm"})

    def test_a_missing_item_reads_as_not_signed_in(self):
        import puffs_cameras
        (self.d / "google-sdm.json").write_text('{"keychain": "gone"}')
        g = puffs_cameras.Google({"token_file": str(self.d / "google-sdm.json")})
        with self.assertRaises(puffs_cameras.CameraError):
            g.token()



class HourlyRefreshLeavesTheKeychainAlone(unittest.TestCase):
    """18 Dec: inside bridge.sb the Keychain can be read, not written, and the camera
    token refresh failed on the write every hour. An hourly refresh changes only the
    short-lived token, so nothing needs writing."""

    def setUp(self):
        import puffs_secrets
        self.s = puffs_secrets
        self.dir = Path(tempfile.mkdtemp())
        self.file = self.dir / "google-sdm.json"
        self.file.write_text(json.dumps({puffs_secrets.POINTER: "google-sdm"}))
        self.store = {"google-sdm": json.dumps({"refresh_token": "r1", "access_token": "a1", "expiry": 1})}
        self.puts = []
        self.old = (puffs_secrets.get, puffs_secrets.put)
        puffs_secrets.get = lambda name: self.store.get(name)

        def put(name, text):
            self.puts.append(name)
            raise puffs_secrets.SecretError("the Keychain didn't take " + name)
        puffs_secrets.put = put
        puffs_secrets._warned.clear()

    def tearDown(self):
        self.s.get, self.s.put = self.old

    def test_only_the_hours_token_changed_nothing_written(self):
        self.s.save_refreshed(self.file, {"refresh_token": "r1", "access_token": "a2", "expiry": 99}, None)
        self.assertEqual(self.puts, [])

    def test_new_long_lived_part_is_tried_and_a_refusal_is_not_an_error(self):
        self.s.save_refreshed(self.file, {"refresh_token": "r2", "access_token": "a2", "expiry": 99}, None)
        self.s.save_refreshed(self.file, {"refresh_token": "r2", "access_token": "a3", "expiry": 100}, None)
        self.assertEqual(self.puts, ["google-sdm", "google-sdm"])
        self.assertEqual(self.s._warned, {"google-sdm"})   # said once

    def test_plain_file_still_rewritten(self):
        plain, wrote = self.dir / "plain.json", []
        plain.write_text("{}")
        self.s.save_refreshed(plain, {"access_token": "a"}, lambda p, o: wrote.append(o))
        self.assertEqual(wrote, [{"access_token": "a"}])

    def test_both_refreshers_use_it(self):
        root = Path(__file__).resolve().parents[1]
        for f in ("puffs_cameras.py", "puffs_mail.py"):
            self.assertIn("puffs_secrets.save_refreshed(self.token_file", (root / f).read_text(), f)


class InstalledCopy(unittest.TestCase):
    """6: the Mac app runs an installed copy of one commit, not the working folder."""

    def setUp(self):
        sys.path.insert(0, str(HERE.parent / "tools"))
        import puffs_install
        self.pi = puffs_install
        self.t = tempfile.TemporaryDirectory()
        self.repo, self.root = Path(self.t.name) / "repo", Path(self.t.name) / "Puffs"
        (self.repo / "companion").mkdir(parents=True)
        (self.repo / "tools").mkdir()
        (self.repo / "firmware").mkdir()
        self.git("init", "-q")
        self.commit("one")
        (self.repo / "companion/.venv/bin").mkdir(parents=True)          # never in git: linked, not copied
        (self.repo / "companion/.venv/bin/python").write_text("#!py")

    def tearDown(self):
        self.t.cleanup()

    def git(self, *a):
        subprocess.run(["git", "-C", str(self.repo), "-c", "user.name=t", "-c", "user.email=t@example.com", *a],
                       check=True, capture_output=True)

    def commit(self, text):
        (self.repo / "companion/puffs_bridge.py").write_text(f"# {text}\n")
        (self.repo / "tools/puffs_config.py").write_text("# cfg\n")
        (self.repo / "firmware/main.c").write_text("// not the bridge\n")
        self.git("add", "-A"); self.git("commit", "-qm", text)

    def test_a_worktree_links_the_main_repos_environments(self):
        wt = Path(self.t.name) / "wt"
        self.git("worktree", "add", "-q", str(wt))
        b = self.pi.install("HEAD", wt, self.root, lambda m: None)
        self.assertEqual((b / "companion/.venv").resolve(), (self.repo / "companion/.venv").resolve())
        self.assertEqual(self.pi.broken_links(b), [])

    def test_refuses_a_build_whose_links_lead_nowhere(self):
        b = self.pi.install("HEAD", self.repo, self.root, lambda m: None)
        shutil.rmtree(self.repo / "companion/.venv")
        self.commit("two")
        with self.assertRaises(SystemExit) as e:
            self.pi.install("HEAD", self.repo, self.root, lambda m: None)
        self.assertIn(".venv", str(e.exception))
        self.assertEqual((self.root / "current").resolve(), b.resolve())   # what ran stays

    def test_only_committed_bridge_files_are_installed(self):
        (self.repo / "companion/half_done.py").write_text("import os  # uncommitted")
        (self.repo / "companion/puffs_bridge.py").write_text("# edited, not committed\n")
        said = []
        b = self.pi.install("HEAD", self.repo, self.root, said.append)
        cur = self.root / "current"
        self.assertEqual(cur.resolve(), b.resolve())
        self.assertEqual((cur / "companion/puffs_bridge.py").read_text(), "# one\n")
        self.assertFalse((cur / "companion/half_done.py").exists())
        self.assertFalse((cur / "firmware").exists())
        self.assertTrue((cur / "tools/puffs_config.py").is_file())
        self.assertEqual((cur / "companion/.venv/bin/python").resolve(),
                         (self.repo / "companion/.venv/bin/python").resolve())
        self.assertTrue(any("NOT in this build" in s for s in said))
        self.assertIn("one", (cur / "BUILD").read_text())

    def test_update_rollback_and_three_builds_kept(self):
        self.git("checkout", "-q", "--", ".")
        first = self.pi.install("HEAD", self.repo, self.root, lambda s: None)
        for i in range(4):
            self.commit(f"v{i}")
            time.sleep(0.02)
            last = self.pi.install("HEAD", self.repo, self.root, lambda s: None)
        self.assertEqual((self.root / "current/companion/puffs_bridge.py").read_text(), "# v3\n")
        self.assertEqual(len(self.pi.builds(self.root)), 3)
        self.assertFalse(first.exists())
        back = self.pi.rollback(self.root, lambda s: None)
        self.assertEqual((self.root / "current/companion/puffs_bridge.py").read_text(), "# v2\n")
        self.assertNotEqual(back, last)
        self.assertIn("differ", self.pi.status(self.repo, self.root))

    def test_the_app_and_health_know_about_it(self):
        swift = (HERE.parent / "mac/PuffsBar/Sources/PuffsBar/Bridge.swift").read_text()
        self.assertIn("Library/Application Support/Puffs/current", swift)
        self.assertIn('base.appendingPathComponent("companion")', swift)
        self.assertNotIn('repo.appendingPathComponent("tools/puffs_config.py")', swift)
        self.assertEqual(puffs_bridge.build_line(), "repo folder")
        self.assertIn('"build": build_line()', (HERE / "puffs_bridge.py").read_text())




class MonthInDollars(unittest.TestCase):
    """Owner, 18 Dec: no more than $5 a month. Real token use is turned into
    dollars; asks stop at the limit, Mac jobs and web watches at 60% of it."""

    def make(self, **kw):
        import puffs_budget
        self.b = puffs_budget
        self.t = [time.mktime((2026, 12, 18, 12, 0, 0, 0, 0, -1))]
        self.path = Path(tempfile.mkdtemp()) / "use.json"
        return puffs_budget.Daily({"asks": 0, "jobs": 0, "web_checks": 0}, self.path, now=lambda: self.t[0],
                                  log=lambda *_: None, **kw)

    def test_price_of_one_answer(self):
        d = self.make()
        usage = {"input_tokens": 2000, "output_tokens": 150, "cache_read_input_tokens": 6000,
                 "cache_creation_input_tokens": 0, "server_tool_use": {"web_search_requests": 2}}
        self.assertAlmostEqual(self.b.cost_usd("claude-sonnet-5-5", usage), 0.004 + 0.0015 + 0.0006 + 0.02)
        self.assertGreater(self.b.cost_usd("some-new-model", usage), self.b.cost_usd("claude-sonnet-5-5", usage))
        self.assertEqual(d.spent(), 0)

    def test_extras_stop_first_then_asks_and_the_first_resets(self):
        d = self.make(monthly_usd=5)
        d.spend(2.99)
        self.assertTrue(d.take("jobs") and d.take("web_checks") and d.take("asks"))
        d.spend(0.02)   # past $3
        self.assertFalse(d.take("jobs"))
        self.assertFalse(d.take("web_checks"))
        self.assertTrue(d.take("asks"))
        d.spend(2.0)    # past $5
        self.assertFalse(d.take("asks"))
        again = self.b.Daily({"asks": 0}, self.path, now=lambda: self.t[0], log=lambda *_: None, monthly_usd=5)
        self.assertFalse(again.take("asks"))            # kept across a restart
        self.t[0] += 20 * 86400                          # January
        self.assertTrue(again.take("asks") and again.take("jobs"))
        self.assertEqual(again.spent(), 0)

    def test_mail_sort_stops_with_the_extras_and_can_use_its_own_model(self):
        import puffs_watch
        d = self.make(monthly_usd=5)
        calls = []

        class FakeClient:
            class messages:
                @staticmethod
                def create(**kw):
                    calls.append(kw["model"])
                    return type("R", (), {"content": [], "usage": None})()
        w = puffs_watch.Watcher.__new__(puffs_watch.Watcher)
        w.cfg, w.budget = {"api_model": "claude-sonnet-5-5", "watch_model": "claude-haiku-5-5"}, d
        import sys
        import types
        old = sys.modules.get("anthropic")
        sys.modules["anthropic"] = types.SimpleNamespace(Anthropic=lambda: FakeClient)
        try:
            w._claude("s", "u", background=True)
            w._claude("s", "u")
            self.assertEqual(calls, ["claude-haiku-5-5", "claude-sonnet-5-5"])
            d.spend(3.5)
            with self.assertRaises(puffs_watch.OverBudget):
                w._claude("s", "u", background=True)
            w._claude("s", "u")           # a draft you asked for still works under $5
            d.spend(2)
            with self.assertRaises(puffs_watch.OverBudget):
                w._claude("s", "u")
            self.assertEqual(len(calls), 3)
        finally:
            if old is None:
                del sys.modules["anthropic"]
            else:
                sys.modules["anthropic"] = old

    def test_every_answer_is_counted(self):
        d = self.make(monthly_usd=5)
        old, self.b.ACTIVE = self.b.ACTIVE, d
        try:
            class R:
                model = "claude-haiku-5-5"
                usage = {"input_tokens": 1_000_000, "output_tokens": 0}
            self.b.note(R())
            self.b.note(object())   # nothing to count: no error
        finally:
            self.b.ACTIVE = old
        self.assertAlmostEqual(d.spent(), 0.10)
        root = Path(__file__).resolve().parents[1]
        for f, n in (("puffs_bridge.py", 2), ("puffs_watch.py", 3), ("puffs_jobs.py", 1), ("puffs_cameras.py", 1)):   # cameras: one helper makes every Haiku call (18 Dec)
            text = (root / f).read_text()
            calls = text.count("messages.create(") + text.count("messages.stream(")
            noted = text.count("puffs_budget.note(") + text.count("_note_cost(resp)") + text.count("self._note_cost(")
            self.assertEqual(calls, n, f"{f}: a new call to Claude? count it with puffs_budget.note")
            self.assertGreaterEqual(noted, n, f)


class TokenOffTheWifi(unittest.TestCase):
    """Audit fix 1: the sync token itself is never put in a request that
    crosses the Wi-Fi. (How the signing behaves is tested in test_away.)"""
    ROOT = Path(__file__).resolve().parents[2]

    def test_keychain_never_sends_the_token(self):
        for f in (self.ROOT / "firmware/main").glob("*.c"):
            self.assertNotRegex(f.read_text(errors="replace"), r'set_header\([^)]*"X-Puffs-Token"', f.name)
        sync = (self.ROOT / "firmware/main/sync.c").read_text()
        self.assertIn("home_key()", sync)
        self.assertIn("seal_verify(", sync)

    def test_mac_tools_sign_instead(self):
        for f in list((self.ROOT / "tools").glob("*.py")) + list((self.ROOT / "companion").glob("*.py")):
            text = f.read_text(errors="replace")
            if f.name in ("puffs_away.py",):
                continue
            for line in text.splitlines():
                if '"X-Puffs-Token":' in line:   # only the bridge's own loopback job report may
                    self.assertEqual(f.name, "puffs_bridge.py", f"{f.name}: {line.strip()}")

    def test_bridge_home_port_uses_the_sealed_handler(self):
        self.assertIn("puffs_away.start_home(", (self.ROOT / "companion/puffs_bridge.py").read_text())

if __name__ == "__main__":
    unittest.main()
