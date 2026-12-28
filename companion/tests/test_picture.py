"""Email a picture by voice (25 Dec). Really sent only to the owner and the people on the owner's list;
anyone else gets a draft (25 Dec). No network: a made-up keychain and made-up mail servers."""
import email
import email.policy
import io
import json
import smtplib
import ssl
import sys
import tempfile
import unittest
import urllib.error
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_live  # noqa: E402
import puffs_mail  # noqa: E402
import puffs_picture as pic  # noqa: E402
import puffs_tools  # noqa: E402

JPG, GIF = b"\xff\xd8 a crow \xff\xd9", b"GIF89a fox ;"
CFG = {"mail_me": "me@example.com", "mail_default": "work",
       "mail_send_to": [{"name": "Dana", "aliases": ["my sister"], "address": "dana@example.com"}],
       "mail_accounts": [{"name": "work", "provider": "fastmail", "address": "me@example.com", "token": "t"}]}


def listing(**more):
    return {"pictures": [{"id": 9, "name": "A disco penguin", "ago": 60, "anim": True},
                         {"id": 7, "name": "A crow on a fence", "ago": 4000, "anim": False}], "drawing": False, **more}


class Keychain:
    def __init__(self, got=None, files=None):
        self.got, self.files, self.asked = got or listing(), files or {"9.gif": GIF, "9.jpg": JPG, "7.jpg": JPG}, []

    def json(self, method, path):
        return self.got

    def _req(self, method, path):
        name = path.rsplit("/", 1)[-1]
        self.asked.append(name)
        if name not in self.files:
            raise urllib.error.HTTPError(path, 404, "no", {}, None)
        return io.BytesIO(self.files[name])


class Which(unittest.TestCase):
    def test_this_is_the_newest(self):
        for w in ("", "this", "that one", "the picture"):
            self.assertEqual(pic.pick(listing(), w)["id"], 9)

    def test_this_is_the_one_just_looked_at(self):
        self.assertEqual(pic.pick(listing(seen=7, seen_ago=20))["id"], 7)
        self.assertEqual(pic.pick(listing(seen=7, seen_ago=90))["id"], 9)     # a newer one was made after
        got = listing(seen=7, seen_ago=999)
        self.assertEqual(pic.pick(got)["id"], 9)

    def test_by_name(self):
        self.assertEqual(pic.pick(listing(), "the crow picture")["id"], 7)
        with self.assertRaisesRegex(pic.PictureError, "disco penguin"):
            pic.pick(listing(), "the dragon")                                 # never a wrong picture instead

    def test_still_being_drawn(self):
        with self.assertRaisesRegex(pic.PictureError, "still being drawn"):
            pic.pick(listing(drawing=True))
        self.assertEqual(pic.pick(listing(drawing=True), "crow")["id"], 7)

    def test_moving_ones_go_as_gifs(self):
        self.assertEqual(pic.fetch(Keychain())[1:], ("A-disco-penguin.gif", "image/gif", GIF))
        k = Keychain(files={"9.jpg": JPG})                                    # drawn before the GIFs were kept
        self.assertEqual(pic.fetch(k)[2], "image/jpeg")

    def test_a_cut_picture_never_goes(self):
        with self.assertRaisesRegex(pic.PictureError, "whole"):
            pic.fetch(Keychain(files={"7.jpg": JPG[:-2]}), "crow")

    def test_old_firmware_and_no_keychain(self):
        k = Keychain()
        k.json = mock.Mock(side_effect=urllib.error.HTTPError("u", 404, "no", {}, None))
        with self.assertRaisesRegex(pic.PictureError, "update"):
            pic.fetch(k)
        k.json = mock.Mock(side_effect=OSError())
        with self.assertRaisesRegex(pic.PictureError, "Wi-Fi"):
            pic.fetch(k)


class Who(unittest.TestCase):
    def who(self, to, contacts=()):
        return pic.recipient(CFG, to, lambda q: list(contacts))

    def test_me_and_the_list_really_send(self):
        self.assertEqual(self.who("me")["address"], "me@example.com")
        for said in ("Dana", "dana", "my sister", "sister"):
            w = self.who(said)
            self.assertEqual((w["address"], w["send"]), ("dana@example.com", True), said)

    def test_everyone_else_is_a_draft(self):
        w = self.who("Sam Lee", ["Sam Lee; phone 555; email sam@example.org"])
        self.assertEqual((w["address"], w["send"]), ("sam@example.org", False))
        self.assertEqual(self.who("Nobody"), {"name": "Nobody", "address": "", "send": False, "me": False})
        self.assertFalse(self.who("eve@example.org")["send"])

    def test_a_first_name_match_isnt_the_person(self):      # Contacts falls back to the first name alone
        self.assertEqual(self.who("Sam Smith", ["Sam Lee; email sam@example.org"])["address"], "")

    def test_two_people_asks(self):
        with self.assertRaisesRegex(pic.PictureError, "Which one"):
            self.who("Sam", ["Sam Lee; email a@example.org", "Sam Cho; email b@example.org"])

    def test_the_gate(self):
        self.assertTrue(pic.may_send(CFG, "DANA@example.com"))
        for a in ("eve@example.org", "", None):
            self.assertFalse(pic.may_send(CFG, a))
        self.assertFalse(pic.may_send({}, "me@example.com"))


class Smtp:
    """A made-up mail server. how: "" takes it, "login" refuses the sign-in, "down" can't be reached, "from" / "rcpt" /
    "data" refuse at that step, "drop" goes away once the message has started."""
    how, opened, log = "", [], []

    def __init__(self, host, port, timeout=None, context=None):
        Smtp.opened.append((host, port, context.verify_mode, context.check_hostname))
        if Smtp.how == "down":
            raise OSError("no route")

    def login(self, user, password):
        self.log.append(("login", user, password))
        if self.how == "login":
            raise smtplib.SMTPAuthenticationError(535, b"no")

    def mail(self, sender):
        self.log.append(("from", sender))
        return (550 if self.how == "from" else 250), b""

    def rcpt(self, to):
        self.log.append(("to", to))
        return (550 if self.how == "rcpt" else 250), b""

    def data(self, raw):
        self.log.append(("data", raw))
        if self.how == "drop":
            raise smtplib.SMTPServerDisconnected("gone")
        return (554 if self.how == "data" else 250), b""

    def quit(self):
        pass

    close = quit


class Servers(unittest.TestCase):
    """A made-up Fastmail: its mail API and its SMTP server, and a made-up Keychain."""

    def setUp(self):
        self.posts, self.uploads, self.already, self.copy_fails = [], [], [], False
        Smtp.how, Smtp.opened, Smtp.log = "", [], []
        self.login = json.dumps({"user": "login@example.com", "password": "p"})   # puffs-allow-secret
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.sends = Path(t.name) / "state" / "picture-sends.json"                # never the real count
        for x in (mock.patch.object(puffs_mail, "SENDS_PATH", self.sends),
                  mock.patch.object(puffs_mail, "_http", self.http),
                  mock.patch.object(puffs_mail, "_post_bytes", self.upload),
                  mock.patch.object(puffs_mail.smtplib, "SMTP_SSL", Smtp),
                  mock.patch.object(puffs_mail.puffs_secrets, "available", lambda: True),
                  mock.patch.object(puffs_mail.puffs_secrets, "get", self.secret),
                  mock.patch.object(sys, "stderr", io.StringIO())):
            x.start()
            self.addCleanup(x.stop)
        self.box = puffs_mail.Mailboxes(CFG)

    def secret(self, name):
        self.assertEqual(name, "fastmail-caldav")
        return self.login

    def upload(self, url, data, kind, headers, **kw):
        self.uploads.append((kind, data))
        return {"blobId": "B"}

    def http(self, url, data=None, headers=None, **k):
        if url.endswith("/session"):
            return {"primaryAccounts": {"urn:ietf:params:jmap:mail": "A"}, "apiUrl": "api", "uploadUrl": "up/{accountId}/",
                    "capabilities": {"urn:ietf:params:jmap:core": {}, "urn:ietf:params:jmap:mail": {}},
                    "username": "me@example.com"}
        out = []
        for name, args, tag in data["methodCalls"]:
            self.posts.append((name, args))
            if name == "Mailbox/query":
                out.append([name, {"ids": [args["filter"]["role"].upper()]}, tag])
            elif name == "Email/query":
                out.append([name, {"ids": self.already}, tag])
            elif name == "Email/import":
                if self.copy_fails:
                    raise OSError("line dropped")
                out.append([name, {"created": {"c": {"id": "C"}}}, tag])
            elif name == "Email/set":
                out.append([name, {"created": {"d": {"id": "E"}}}, tag])
            else:
                self.fail(f"unexpected mail call {name}")
        return {"methodResponses": out}

    def made(self):
        return [a["create"]["d"] for n, a in self.posts if n == "Email/set"]

    def copies(self):
        return [a["emails"]["c"] for n, a in self.posts if n == "Email/import"]

    def did(self, what):
        return [x[1] for x in Smtp.log if x[0] == what]


class Fastmail(Servers):
    """What really goes over the wire."""

    def go(self, address, send=True, cfg=CFG):
        return self.box.send_picture(cfg, address, send, "A crow", "Hi \u2744 Zo\u00eb", ("crow.jpg", "image/jpeg", JPG))

    def one_draft(self):
        self.assertEqual([d["mailboxIds"] for d in self.made()], [{"DRAFTS": True}])
        self.assertEqual(self.copies(), [])

    def test_to_me_goes_in_my_inbox_with_nothing_sent(self):
        self.assertEqual(self.go("me@example.com"), "inbox")
        d, = self.made()
        self.assertEqual((d["mailboxIds"], d["keywords"]), ({"INBOX": True}, {}))
        self.assertEqual(d["attachments"][0]["name"], "crow.jpg")
        self.assertEqual(Smtp.opened, [])

    def test_me_from_another_account_is_a_draft_not_a_send(self):
        self.box.accounts[0]["address"] = "other@example.com"
        self.assertEqual(self.go("me@example.com"), "draft")
        self.assertEqual(Smtp.opened, [])

    def test_the_list_is_sent_to_exactly_one(self):
        self.assertEqual(self.go("dana@example.com"), "sent")
        self.assertEqual(Smtp.opened, [("smtp.fastmail.com", 465, ssl.CERT_REQUIRED, True)])
        self.assertEqual(Smtp.log[0], ("login", "login@example.com", "p"))
        self.assertEqual((self.did("from"), self.did("to")), (["me@example.com"], ["dana@example.com"]))
        raw, = self.did("data")
        self.assertTrue(raw.isascii())                                        # whatever the note says, 7 bit on the wire
        m = email.message_from_bytes(raw, policy=email.policy.default)
        self.assertEqual((m["From"], m["To"], m["Cc"], m["Bcc"]), ("me@example.com", "dana@example.com", None, None))
        self.assertEqual(m.get_body().get_content().strip(), "Hi \u2744 Zo\u00eb")
        a, = m.iter_attachments()
        self.assertEqual((a.get_filename(), a.get_content()), ("crow.jpg", JPG))
        self.assertEqual(self.made(), [])                                     # no draft left behind

    def test_the_copy_in_sent_is_what_went(self):
        self.go("dana@example.com")
        self.assertEqual(self.uploads, [("message/rfc822", self.did("data")[0])])
        c, = self.copies()
        self.assertEqual((c["mailboxIds"], c["keywords"]), ({"SENT": True}, {"$seen": True}))

    def test_no_second_copy_when_fastmail_filed_one(self):
        self.already = ["X"]
        self.assertEqual(self.go("dana@example.com"), "sent")
        self.assertEqual(self.copies(), [])

    def test_a_failed_copy_is_still_sent(self):
        self.copy_fails = True
        self.assertEqual(self.go("dana@example.com"), "sent")
        self.assertEqual(len(self.did("data")), 1)
        self.assertEqual(self.made(), [])

    def test_anyone_else_never_opens_smtp_even_if_told_to_send(self):
        for a in ("eve@example.org", "dana@example.com, eve@example.org", "", "me@example.com"):
            with self.assertRaises(puffs_mail.CantSend):
                puffs_mail.smtp_picture(CFG, a, "A crow", "Hi", ("crow.jpg", "image/jpeg", JPG))
        self.assertEqual(self.go("eve@example.org"), "draft")
        self.assertEqual(Smtp.opened, [])
        self.one_draft()

    def test_the_gate_is_asked_again_right_before_sending(self):
        yes = iter([True, True, False])                                       # taken off the list while signing in
        with mock.patch.object(pic, "may_send", lambda cfg, a: next(yes)):
            self.assertEqual(self.go("dana@example.com"), "draft")
        self.assertEqual((self.did("from"), self.did("to"), self.did("data")), ([], [], []))
        self.one_draft()

    def test_anything_refused_is_one_draft(self):
        for how in ("login", "down", "from", "rcpt", "data"):
            with self.subTest(how):
                self.posts, Smtp.how, Smtp.log, Smtp.opened = [], how, [], []
                self.assertEqual(self.go("dana@example.com"), "draft")
                self.assertEqual(len(Smtp.opened), 1)
                self.one_draft()

    def test_no_password_is_one_draft(self):
        self.login = None
        self.assertEqual(self.go("dana@example.com"), "draft")
        self.assertEqual(Smtp.opened, [])
        self.one_draft()

    def test_a_drop_mid_message_is_neither_sent_nor_a_draft(self):
        Smtp.how = "drop"
        with self.assertRaises(puffs_mail.NotConfirmed):
            self.go("dana@example.com")
        self.assertEqual((len(Smtp.opened), len(self.did("data"))), (1, 1))
        self.assertEqual((self.made(), self.copies()), ([], []))


class Limit(Servers):
    """At most 10 real sends a Pacific day, counted before DATA; a count that can't be kept is a draft (27 Dec)."""

    def setUp(self):
        super().setUp()
        self.at(2026, 12, 27, 9)

    def at(self, *when):
        p = mock.patch.object(puffs_mail, "_now", lambda: puffs_mail.dt.datetime(*when, tzinfo=puffs_mail.PACIFIC))
        p.start()
        self.addCleanup(p.stop)

    def go(self):
        return self.box.send_picture(CFG, "dana@example.com", True, "A crow", "Hi", ("crow.jpg", "image/jpeg", JPG))

    def count(self):
        return json.loads(self.sends.read_text())

    def test_ten_go_and_the_eleventh_is_a_draft_with_no_connection(self):
        for _ in range(10):
            self.assertEqual(self.go(), "sent")
        self.assertEqual(self.count(), {"day": "2026-12-27", "sent": 10})
        self.assertEqual(oct(self.sends.stat().st_mode & 0o777), oct(0o600))
        self.assertEqual(oct(self.sends.parent.stat().st_mode & 0o777), oct(0o700))
        opened = len(Smtp.opened)
        self.assertEqual(self.go(), "draft")
        self.assertEqual(len(Smtp.opened), opened)                            # not even a connection
        self.assertIn("sent 10 pictures today", self.box.why)
        self.assertEqual(len(self.made()), 1)
        with self.assertRaises(puffs_mail.OverLimit):
            puffs_mail.smtp_picture(CFG, "dana@example.com", "A crow", "Hi", ("crow.jpg", "image/jpeg", JPG))
        self.assertEqual(len(Smtp.opened), opened)

    def test_counted_before_data_so_a_failed_or_dropped_one_counts(self):
        Smtp.how = "data"
        self.assertEqual(self.go(), "draft")
        self.assertEqual(self.count()["sent"], 1)
        Smtp.how = "drop"
        with self.assertRaises(puffs_mail.NotConfirmed):
            self.go()
        self.assertEqual(self.count()["sent"], 2)
        Smtp.how = "rcpt"                                                     # refused before DATA: not a send
        self.assertEqual(self.go(), "draft")
        self.assertEqual(self.count()["sent"], 2)

    def test_a_new_pacific_day_starts_again(self):
        self.sends.parent.mkdir(mode=0o700)
        self.sends.write_text(json.dumps({"day": "2026-12-27", "sent": 10}))
        p = mock.patch.object(puffs_mail, "_now",                             # 23:59 Pacific on the 27th, in UTC
                              lambda: puffs_mail.dt.datetime(2026, 12, 28, 7, 59, tzinfo=puffs_mail.dt.timezone.utc))
        p.start()
        self.assertEqual(self.go(), "draft")
        p.stop()
        self.at(2026, 12, 28, 0, 1)
        self.assertEqual(self.go(), "sent")
        self.assertEqual(self.count(), {"day": "2026-12-28", "sent": 1})

    def test_a_count_that_cant_be_read_is_a_draft(self):
        self.sends.parent.mkdir(mode=0o700)
        for bad in ("{not json", "[]", '{"day": "2026-12-27", "sent": "3"}', '{"sent": 1}'):
            with self.subTest(bad):
                self.sends.write_text(bad)
                Smtp.opened, self.posts = [], []
                self.assertEqual(self.go(), "draft")
                self.assertEqual(Smtp.opened, [])
                self.assertIn("count", self.box.why)
        self.sends.write_text("{}")
        self.sends.chmod(0)
        self.addCleanup(self.sends.chmod, 0o600)
        self.assertEqual(self.go(), "draft")
        self.assertEqual(Smtp.opened, [])

    def test_a_count_that_cant_be_written_is_a_draft_and_no_data(self):
        with mock.patch.object(puffs_mail, "write_private", mock.Mock(side_effect=PermissionError)):
            self.assertEqual(self.go(), "draft")
        self.assertEqual(self.did("data"), [])
        self.assertIn("write down", self.box.why)

    def test_drafts_and_my_own_inbox_are_not_counted(self):
        self.box.send_picture(CFG, "me@example.com", True, "A crow", "Hi", ("crow.jpg", "image/jpeg", JPG))
        self.box.send_picture(CFG, "eve@example.org", True, "A crow", "Hi", ("crow.jpg", "image/jpeg", JPG))
        self.assertFalse(self.sends.exists())


class Said(Servers):
    """The whole way, from the ask to the words Puffs gets back."""

    def setUp(self):
        super().setUp()
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        two = {**CFG, "mail_send_to": [*CFG["mail_send_to"], {"name": "Alex Lee", "aliases": ["Alex"], "address": "a@example.org"},
                                       {"name": "Alex Cho", "aliases": ["Alex"], "address": "b@example.org"}]}
        self.tools = puffs_tools.Tools({"vault": t.name, "folder": "", **two}, lambda what, result: None)
        self.tools._keychain = lambda: Keychain()
        self.contacts = []
        c = mock.patch.object(puffs_tools, "contacts_find", lambda q: self.contacts)
        c.start()
        self.addCleanup(c.stop)

    def ask(self, to):
        return self.tools.run("email_picture", {"to": to})

    def test_sent(self):
        self.assertEqual(self.ask("Dana"), ("'A disco penguin' was sent to Dana.", False))

    def test_refused_is_said_as_a_draft(self):
        Smtp.how = "login"
        out, bad = self.ask("Dana")
        self.assertFalse(bad)
        self.assertIn("saved as a draft for Dana, not sent", out)
        self.assertEqual(len(self.made()), 1)

    def test_over_the_limit_says_why(self):
        self.sends.parent.mkdir(mode=0o700)
        self.sends.write_text(json.dumps({"day": puffs_mail._now().date().isoformat(), "sent": 10}))
        out, bad = self.ask("Dana")
        self.assertFalse(bad)
        self.assertIn("saved as a draft for Dana, not sent: Puffs has already sent 10 pictures today", out)
        self.assertNotIn("Fastmail", out)
        self.assertEqual(Smtp.opened, [])

    def test_a_drop_is_not_confirmed_and_never_tried_twice(self):
        Smtp.how = "drop"
        for _ in range(2):                                                    # the second: the model asking again
            out, bad = self.ask("Dana")
            self.assertTrue(bad)
            self.assertIn("isn't confirmed", out)
            self.assertIn("check before", out)
            self.assertNotIn("was sent", out)
            self.assertNotIn("draft", out)
        self.assertEqual((len(Smtp.opened), len(self.did("data"))), (1, 1))

    def test_two_people_asks_and_touches_no_mail(self):
        self.contacts = ["Sam Lee; email c@example.org", "Sam Cho; email d@example.org"]
        for to in ("Sam", "Alex"):
            out, bad = self.ask(to)
            self.assertTrue(bad)
            self.assertIn("Which one", out)
        self.assertEqual((self.posts, self.uploads, Smtp.opened), ([], [], []))

    def test_nobody_by_that_name_is_a_draft_with_no_address(self):
        out, bad = self.ask("Pat")
        self.assertFalse(bad)
        self.assertIn("still needs their address", out)
        self.assertEqual([d["to"] for d in self.made()], [[]])
        self.assertEqual(Smtp.opened, [])


class Tool(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.tools = puffs_tools.Tools({"vault": t.name, "folder": "", **CFG}, lambda what, result: None)
        self.k = Keychain()
        self.tools._keychain = lambda: self.k
        self.sent = []

        def send(cfg, address, send, subject, body, file):
            self.sent.append((address, subject, body, file[0]))
            return "inbox" if address == "me@example.com" else "sent" if send else "draft"
        self.tools.mail.send_picture = send
        c = mock.patch.object(puffs_tools, "contacts_find", lambda q: [])
        c.start()
        self.addCleanup(c.stop)

    def test_to_me(self):
        out, bad = self.tools.run("email_picture", {"to": "me"})
        self.assertEqual((out, bad), ("'A disco penguin' is in the user's own inbox.", False))
        self.assertEqual(self.sent, [("me@example.com", "A disco penguin", "A picture from Puffs.\n", "A-disco-penguin.gif")])
        self.assertIn("email_picture", self.tools.acted_now)

    def test_asked_twice_is_one_email(self):                # 25 Dec: one request had to be made twice
        self.tools.run("email_picture", {"to": "Dana"})
        out, bad = self.tools.run("email_picture", {"to": "my sister"})
        self.assertIn("Already done", out)
        self.assertEqual(len(self.sent), 1)

    def test_a_draft_is_never_called_sent(self):
        out, _ = self.tools.run("email_picture", {"to": "Grandma", "which": "crow"})
        self.assertIn("draft for Grandma, not sent", out)
        self.assertNotIn("@", out)

    def test_after_strangers_words_only_to_me(self):
        t = puffs_live._Turn({"voice_personal": True, "voice_private": True}, self.tools, lambda: "", "Person: hi")
        t.strangers = True
        self.assertTrue(t.run("email_picture", {"to": "Dana"})[1])
        self.assertEqual(self.sent, [])
        self.assertFalse(t.run("email_picture", {"to": "me"})[1])
        self.assertTrue(puffs_tools.held("email_picture", {"to": "Dana"}))
        self.assertFalse(puffs_tools.held("email_picture", {"to": "me"}))
        self.assertTrue(puffs_tools.held("remember", {}))

    def test_sending_a_picture_is_not_a_draw_ask(self):
        for said in ("Send this to me", "can you send that to me?", "email me the picture of the crow"):
            self.assertIsNone(puffs_live.draw_ask("Person: " + said), said)

    def test_offered_only_with_the_mail_yes(self):
        for private in (True, False):
            t = puffs_live._Turn({"voice_personal": True, "voice_private": private}, self.tools, lambda: "", "Person: hi")
            self.assertEqual("email_picture" in t.allowed, private)


if __name__ == "__main__":
    unittest.main()
