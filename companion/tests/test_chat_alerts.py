"""Watching alerts in the one chat (owner, 11 Dec 6:18): alerts are in the chat brain's
context, a tap under one is a typed turn, alert_done takes it off the list. Made-up people."""
import http.client
import sys
import tempfile
import threading
import time
import unittest
import http.server
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge  # noqa: E402
import puffs_sync  # noqa: E402
import puffs_tools  # noqa: E402
import puffs_watch  # noqa: E402
sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_bridge as tb  # noqa: E402
from test_bridge import TOKEN, script  # noqa: E402


def alert(iid, question, to_addr="sam@example.com"):
    return {"id": iid, "key": f"mail:{iid}", "source": "Mail", "title": "Sam - Party", "question": question,
            "to_name": "Sam", "to_addr": to_addr, "subject": "Re: Party", "context": "Sam invites you to a party.",
            "ts": time.time()}


class AlertsInChatTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.real_state = puffs_watch.STATE_PATH
        puffs_watch.STATE_PATH = self.root / "watch.json"
        self.tools = puffs_tools.Tools({"vault": str(self.root), "folder": ""}, lambda what, result: None)
        self.watcher = puffs_watch.Watcher({}, self.tools)
        self.tools.watcher = self.watcher
        self.watcher.state["items"] = [alert("w1", "Sam invited you to a party Tuesday at 7. Should I accept on your behalf?")]

    def tearDown(self):
        puffs_watch.STATE_PATH = self.real_state
        self.tmp.cleanup()

    def test_alert_in_brain_context_with_sender(self):
        ctx = self.tools.context()
        self.assertIn("w1", ctx)
        self.assertIn("Should I accept on your behalf?", ctx)
        self.assertIn("sam@example.com", self.tools.seen_addrs)   # the reply may go to the sender

    def test_just_shown_alert_is_marked(self):
        self.watcher.mark_chat_shown("w1")
        self.assertIn("JUST SHOWN", self.tools.context())

    def test_yes_drafts_in_chat_then_done(self):
        self.tools.context()
        out, err = self.tools.run("draft_email", {"name": "Reply to Sam", "to": ["sam@example.com"],
                                                  "subject": "Re: Party", "body": "Hi Sam,\n\nI'd love to come."})
        self.assertFalse(err, out)
        self.assertTrue(self.tools.last_draft)       # shown in Messages like any chat draft
        out, err = self.tools.run("alert_done", {"id": "w1"})
        self.assertFalse(err, out)
        self.assertEqual(self.watcher.summary()["count"], 0)

    def test_no_takes_it_off(self):
        out, err = self.tools.run("alert_done", {"id": "w1"})
        self.assertFalse(err, out)
        self.assertEqual(self.watcher.summary()["count"], 0)
        out, err = self.tools.run("alert_done", {"id": "w1"})
        self.assertTrue(err)   # already gone


class PauseTest(AlertsInChatTest):
    def test_pause_keeps_it_listed_but_unchecked(self):
        self.watcher.state["watches"] = [{"id": "v1", "title": "Concert tickets", "source": "web", "what": "tickets",
                                          "every": "daily", "until": "", "status": "active", "latest": ""}]
        self.assertTrue(self.watcher.pause("v1", True))
        w = self.watcher.summary()["watches"]
        self.assertEqual([(x["id"], x["paused"]) for x in w], [("v1", True)])
        self.assertEqual(self.watcher.state["watches"][0]["status"], "paused")   # the checks skip it
        self.assertTrue(self.watcher.pause("v1", False))
        self.assertFalse(self.watcher.summary()["watches"][0]["paused"])
        self.assertFalse(self.watcher.pause("nope", True))


class TappedTurnTest(unittest.TestCase):
    """A tap under an alert reaches the brain as words, with no transcription."""
    setUp, tearDown, frames = tb.BridgeTest.setUp, tb.BridgeTest.tearDown, staticmethod(tb.BridgeTest.frames)
    def test_tap_is_a_typed_turn(self):
        t = Path(self.tmp.name)
        # the brain echoes what it was asked; whisper must not run for a tap
        self.cfg["brain_cmd"] = script(t / "brain2", "print('Heard: ' + sys.stdin.read())\n")
        self.cfg["whisper_bin"] = script(t / "whisper-fail", "sys.exit(3)\n")
        handler = puffs_bridge.make_handler(self.cfg, puffs_bridge.Brain(self.cfg))
        srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        try:
            c = http.client.HTTPConnection("127.0.0.1", srv.server_port, timeout=10)
            c.request("POST", "/ask", body=puffs_bridge.clean_wav(b""),
                      headers={"X-Puffs-Token": TOKEN, "Content-Type": "audio/wav",
                               "X-Puffs-Text": "Yes", "X-Puffs-Alert": "w1"})
            r = c.getresponse()
            body = r.read()
            self.assertEqual(r.status, 200)
            fr = self.frames(body)
            self.assertIn((b"T", b"Yes"), fr)   # your bubble: the button's word
            said = b"".join(p for k, p in fr if k in (b"Z", b"A", b"L"))
            self.assertIn(b"tapped under the alert w1", said + body)
        finally:
            srv.shutdown()
            srv.server_close()


if __name__ == "__main__":
    unittest.main()
