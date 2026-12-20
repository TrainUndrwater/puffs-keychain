import json
import sys
import tempfile
import threading
import time
import types
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_jobs  # noqa: E402
import puffs_tools  # noqa: E402


def block(**kw):
    return types.SimpleNamespace(**kw)


class FakeClient:
    """Reads a note once, then answers; or never answers (to test stop)."""

    def __init__(self, hang=False):
        self.hang, self.calls = hang, []
        self.beta = types.SimpleNamespace(messages=types.SimpleNamespace(create=self.create))

    def create(self, **kw):
        self.calls.append(kw)
        if self.hang:
            time.sleep(0.05)
            return block(stop_reason="tool_use", content=[block(type="tool_use", id=f"t{len(self.calls)}",
                                                                name="vault_search", input={"query": "x"})])
        if len(self.calls) == 1:
            return block(stop_reason="tool_use", content=[
                block(type="tool_use", id="t1", name="vault_read", input={"path": "Chats.md"}),
                block(type="tool_use", id="t2", name="draft_email", input={"name": "x", "subject": "s", "body": "b"})])
        out = {"title": "Today's chats", "summary": "You asked about tea and bikes.", "note": "## Chats\n- tea\n- bikes"}
        return block(stop_reason="end_turn", content=[block(type="text", text=json.dumps(out))])


class JobsTest(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        (self.dir / "vault").mkdir()
        (self.dir / "vault" / "Chats.md").write_text("tea, bikes")
        cfg = dict(puffs_tools.TOOL_DEFAULTS) if hasattr(puffs_tools, "TOOL_DEFAULTS") else {}
        self.tools = types.SimpleNamespace(
            vault=puffs_tools.FileVault(self.dir / "vault"), actions=None,
            definitions=lambda: [{"name": n} for n in ("vault_read", "vault_search", "draft_email", "remember")],
            context=lambda: "", ran=[])

        def run(name, args):
            self.tools.ran.append(name)
            return self.tools.vault.read(args["path"]) if name == "vault_read" else "ok", False
        self.tools.run = run
        self.cfg = {"api_model": "m", "job_minutes": 1}

    def jobs(self, client):
        return puffs_jobs.LongJobs(self.cfg, self.tools, log=lambda *a: None, client_factory=lambda: client,
                                   state_path=self.dir / "jobs.json")

    def wait(self, jobs, jid, status):
        for _ in range(200):
            if jobs._job(jid)["status"] == status:
                return
            time.sleep(0.02)
        self.fail(f"job {jid} is {jobs._job(jid)['status']}, wanted {status}")

    def test_job_writes_note_and_waits_in_watching(self):
        client = FakeClient()
        jobs = self.jobs(client)
        j = jobs.start("Chat summary", "Summarise today's chats")
        items, watches = jobs.watching()
        self.assertTrue(watches or items)
        self.wait(jobs, j["id"], "ready")
        self.assertEqual(self.tools.ran, ["vault_read"])          # draft_email was refused
        self.assertNotIn("draft_email", [d.get("name") for d in client.calls[0]["tools"]])
        note = self.dir / "vault" / jobs._job(j["id"])["path"]
        self.assertIn("## Chats", note.read_text())
        items, watches = jobs.watching()
        self.assertEqual(watches, [])
        self.assertTrue(items[0]["title"].startswith("Ready: "))
        self.assertEqual(items[0]["kind"], "hit")
        self.assertIn("tea and bikes", items[0]["question"])
        self.assertEqual(jobs.say(j["id"]), "It's ready. The full note is on your Mac.")
        self.assertEqual(jobs.take_notes(), ["Ready on the Mac: Chat summary"])
        jobs.dismiss(j["id"])
        self.assertEqual(jobs.watching(), ([], []))

    def test_cancel_by_words(self):
        jobs = self.jobs(FakeClient(hang=True))
        j = jobs.start("Kids bike comparison", "Compare bikes")
        self.assertEqual(jobs.watching()[1][0]["line"], "Working on it")
        self.assertEqual(jobs.cancel("the bike one")["id"], j["id"])
        self.assertEqual(jobs._job(j["id"])["status"], "cancelled")
        self.assertEqual(jobs.watching(), ([], []))

    def test_restart_marks_running_jobs_failed(self):
        (self.dir / "jobs.json").write_text(json.dumps({"next": 4, "jobs": [
            {"id": "j3", "title": "t", "task": "x", "status": "running", "started": time.time(), "ended": 0,
             "summary": "", "path": "", "seen": False}]}))
        jobs = self.jobs(FakeClient())
        self.assertEqual(jobs._job("j3")["status"], "failed")
        self.assertTrue(jobs.watching()[0][0]["title"].startswith("Not done: "))


if __name__ == "__main__":
    unittest.main()


class MailReadTest(unittest.TestCase):
    def test_blank_plain_part_falls_back_to_html(self):
        import email
        import email.policy
        import puffs_mailread
        raw = (b"Content-Type: multipart/alternative; boundary=x\r\n\r\n--x\r\nContent-Type: text/plain\r\n\r\n \r\n"
               b"--x\r\nContent-Type: text/html\r\n\r\n<style>p{}</style><p>Zoo trip Thursday.</p><p>Bring a lunch &amp; water.</p>\r\n--x--\r\n")
        text = puffs_mailread._body(email.message_from_bytes(raw, policy=email.policy.default))
        self.assertIn("Zoo trip Thursday.", text)
        self.assertIn("lunch & water", text)
        self.assertNotIn("p{}", text)

    def test_jobs_may_read_mail_but_not_write(self):
        self.assertIn("mail_read", puffs_jobs.READ_ONLY)
        for w in ("draft_email", "vault_update", "vault_append", "list_add", "remember", "start_job"):
            self.assertNotIn(w, puffs_jobs.READ_ONLY)


class AnsweredInChat(unittest.TestCase):
    """Owner, 19 Dec 1:18 PM: research, summaries and plans are answered in the same turn, not as Mac jobs."""

    def test_no_job_tools_offered(self):
        import puffs_tools
        names = [d["name"] for d in puffs_tools.TOOL_DEFS]
        self.assertNotIn("start_job", names)
        self.assertNotIn("cancel_job", names)
        for keep in ("mail_search", "vault_search", "calendar", "draft_email"):
            self.assertIn(keep, names)

    def test_prompt_says_answer_now_briefly(self):
        import puffs_bridge
        src = Path(puffs_bridge.__file__).read_text()
        self.assertNotIn("start_job", src)
        self.assertIn("do it now, in \"\n    \"this turn", src)
        self.assertIn("a search or two at most", src)
