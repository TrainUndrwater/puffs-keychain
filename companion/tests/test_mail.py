"""Tests for puffs_mail's Gmail backend and account picking (no network)."""
import base64
import email
import json
import os
import sys
import tempfile
import time
import unittest
import urllib.error
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_mail  # noqa: E402


class GmailTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        d = Path(self.tmp.name)
        (d / "client.json").write_text(json.dumps({"installed": {"client_id": "cid", "client_secret": "cs"}}))
        self.tok = d / "puffs" / "gmail-home.json"
        puffs_mail.write_private(self.tok, {"refresh_token": "r", "access_token": "old", "expiry": 0})
        self.g = puffs_mail.Gmail("me@example.com", self.tok, d / "client.json")
        self.calls = []

    def tearDown(self):
        self.tmp.cleanup()

    def fake_http(self, responses):
        def f(url, data=None, headers=None, method=None, form=False, timeout=15):
            self.calls.append((method or ("POST" if data is not None else "GET"), url, data))
            r = responses.pop(0)
            if isinstance(r, Exception):
                raise r
            return r
        return mock.patch.object(puffs_mail, "_http", f)

    def test_token_file_is_private_and_refreshed(self):
        self.assertEqual(os.stat(self.tok).st_mode & 0o777, 0o600)
        with self.fake_http([{"access_token": "new", "expires_in": 3600}, {"id": "d1"}]):
            self.assertEqual(self.g.save(["a@example.org"], "Hi", "Body text"), "d1")
        self.assertEqual(self.calls[0][2]["grant_type"], "refresh_token")
        method, url, data = self.calls[1]
        self.assertEqual((method, url), ("POST", puffs_mail.GMAIL_API + "/drafts"))
        msg = email.message_from_bytes(base64.urlsafe_b64decode(data["message"]["raw"]))
        self.assertEqual((msg["From"], msg["To"], msg["Subject"]), ("me@example.com", "a@example.org", "Hi"))
        self.assertEqual(json.loads(self.tok.read_text())["access_token"], "new")
        self.assertEqual(os.stat(self.tok).st_mode & 0o777, 0o600)

    def test_revision_updates_the_same_draft(self):
        self.g._tok = {"access_token": "a", "expiry": time.time() + 3600}
        with self.fake_http([{"id": "d1"}]):
            self.assertEqual(self.g.save([], "s", "two", "d1"), "d1")
        self.assertEqual(self.calls[0][:2], ("PUT", puffs_mail.GMAIL_API + "/drafts/d1"))

    def test_revision_of_a_draft_deleted_in_gmail_makes_a_new_one(self):
        self.g._tok = {"access_token": "a", "expiry": time.time() + 3600}
        gone = urllib.error.HTTPError("u", 404, "gone", {}, None)
        with self.fake_http([gone, {"id": "d2"}]):
            self.assertEqual(self.g.save([], "s", "two", "d1"), "d2")

    def test_expired_sign_in_says_what_to_do(self):
        bad = urllib.error.HTTPError("u", 400, "invalid_grant", {}, None)
        with self.fake_http([bad]):
            with self.assertRaisesRegex(puffs_mail.MailError, "login"):
                self.g.save([], "s", "b")

    def test_not_signed_in(self):
        g = puffs_mail.Gmail("x@example.com", Path(self.tmp.name) / "none.json")
        with self.assertRaisesRegex(puffs_mail.MailError, "isn't signed in"):
            g.save([], "s", "b")


class LoginTest(unittest.TestCase):
    def test_loopback_sign_in_saves_a_private_token(self):
        import threading
        import urllib.parse
        import urllib.request
        with tempfile.TemporaryDirectory() as d:
            client = Path(d) / "client.json"
            client.write_text(json.dumps({"installed": {"client_id": "cid", "client_secret": "cs"}}))
            seen = {}

            def browser(url):
                q = dict(urllib.parse.parse_qsl(urllib.parse.urlparse(url).query))
                seen.update(q)
                back = f"{q['redirect_uri']}/?state={q['state']}&code=abc"
                threading.Thread(target=lambda: urllib.request.urlopen(back, timeout=5).read()).start()

            answers = [{"refresh_token": "r", "access_token": "a", "expires_in": 3600,
                        "scope": puffs_mail.GMAIL_SCOPE}, {"emailAddress": "Me@example.com"}]
            with mock.patch.object(puffs_mail, "_http", lambda *a, **k: answers.pop(0)), \
                    mock.patch("builtins.print"):
                who = puffs_mail.gmail_login("me@example.com", Path(d) / "t.json", client, browser)
            self.assertEqual(who, "Me@example.com")
            self.assertEqual(seen["scope"], puffs_mail.GMAIL_SCOPE)
            self.assertEqual(seen["code_challenge_method"], "S256")
            self.assertEqual(json.loads((Path(d) / "t.json").read_text())["refresh_token"], "r")


class AccountsTest(unittest.TestCase):
    CFG = {"mail_accounts": [
        {"name": "personal", "provider": "gmail", "address": "first@example.com"},
        {"name": "Trail", "provider": "gmail", "address": "second@example.com"},
        {"name": "home", "provider": "fastmail", "address": "me@example.org", "token": "t" * 20},
        {"name": "nope", "provider": "outlook"}],
        "mail_default": "me@example.org"}

    def test_resolve_by_name_address_or_part(self):
        b = puffs_mail.Mailboxes(self.CFG)
        self.assertEqual(list(b.backends), ["personal", "Trail", "home"])
        self.assertEqual(b.default, "home")
        self.assertEqual(b.resolve(""), "home")
        self.assertEqual(b.resolve("trail"), "Trail")
        self.assertEqual(b.resolve("second@example.com"), "Trail")
        self.assertEqual(b.resolve("example.org"), "home")
        with self.assertRaises(puffs_mail.MailError):
            b.resolve("example.com")       # two Gmail accounts match
        self.assertTrue(str(b.get("Trail").token_file).endswith("gmail-trail.json"))

    def test_fastmail_without_token_is_skipped(self):
        b = puffs_mail.Mailboxes({"mail_accounts": [{"name": "h", "provider": "fastmail"}]})
        self.assertFalse(b)
        self.assertEqual(b.default, "")


class GmailImapTest(unittest.TestCase):
    def test_save_and_replace(self):
        import imaplib
        from unittest import mock
        import puffs_mail
        fake = mock.MagicMock()
        fake.list.return_value = ("OK", [b'(\\HasNoChildren \\Drafts) "/" "[Gmail]/Drafts"'])
        fake.append.return_value = ("OK", [b""])
        fake.search.return_value = ("OK", [b"7"])
        with mock.patch.object(imaplib, "IMAP4_SSL", return_value=fake):
            box = puffs_mail.GmailImap("me@example.com", "abcd efgh ijkl mnop")
            first = box.save(["dana@example.com"], "Hi", "Friday works")
            second = box.save(["dana@example.com"], "Hi", "Saturday works", first)
        self.assertNotEqual(first, second)
        fake.login.assert_called_with("me@example.com", "abcdefghijklmnop")
        self.assertEqual(fake.append.call_args[0][0], '"[Gmail]/Drafts"')
        self.assertIn("\\Draft", fake.append.call_args[0][1])
        fake.store.assert_called_with(b"7", "+FLAGS", "\\Deleted")
        fake.send.assert_not_called()

    def test_picked_when_app_password_set(self):
        import puffs_mail
        b = puffs_mail.Mailboxes({"mail_accounts": [
            {"name": "p", "provider": "gmail", "address": "me@example.com", "app_password": "x"}]})
        self.assertIsInstance(b.get("p"), puffs_mail.GmailImap)



if __name__ == "__main__":
    unittest.main()
