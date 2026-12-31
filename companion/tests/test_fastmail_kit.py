"""Fastmail's two sign-ins for Puffs (29 Dec): what the Mac hands over, to whom, and what setup checks first.
No network and no Keychain: both are dicts here. Names and addresses made up."""
import contextlib, http.client, io, json, subprocess, sys, unittest, urllib.error
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve()
sys.path.insert(0, str(HERE.parents[1]))
sys.path.insert(0, str(HERE.parent))
sys.path.insert(0, str(HERE.parents[2] / "tools"))
import puffs_away, puffs_fastmail as tool, puffs_fastmail_kit as fk, puffs_secrets
from test_live_link import TOKEN, LinkTest

ME = "owner@example.com"
CFG = {"mail_me": ME, "mail_send_to": [{"name": "Ann", "address": "ann@example.org", "aliases": ["my friend"]}]}
D = {"user": ME, "pass": "not-real-1", "token": "not-real-2", "acct": "u1", "ident": "i1", "me": ME, "name": "Owner", "inbox": "BI",  # puffs-allow-secret: made up
     "drafts": "BD", "sent": "BS", "skip": ["BT"], "cals": ["/dav/calendars/user/x/a/"]}


class Keychain:
    def __init__(self, d=None):
        self.item, self.broken = d and json.dumps(d), False

    def run(self, args=None, stdin=None):
        code = 36 if self.broken else 0 if self.item else 44
        if args and args[0].startswith("delete") and not code:
            self.item = None
        return subprocess.CompletedProcess(args, code, "", "")

    def get(self, name):
        return self.item

    def put(self, name, text):
        self.item = text


class Base(unittest.TestCase):
    def keychain(self, d=None):
        k = Keychain(d)
        for n, f in (("_run", k.run), ("get", k.get), ("put", k.put), ("available", lambda: True)):
            p = mock.patch.object(puffs_secrets, n, f)
            p.start()
            self.addCleanup(p.stop)
        return k


class Kit(Base):
    def test_hands_over_what_puffs_needs_once(self):
        self.keychain(D)
        code, body = fk.kit(CFG)
        got = json.loads(body)
        self.assertEqual((code, got["token"], got["pass"], got["me"]), (200, "not-real-2", "not-real-1", ME))
        self.assertEqual(got["people"], [{"name": "Ann", "address": "ann@example.org", "says": ["ann", "my friend"]}])
        self.assertEqual(fk.kit(CFG, got["v"]), (204, b""))
        self.assertEqual(fk.kit({**CFG, "mail_send_to": []}, got["v"])[0], 200)      # off the list on the Mac: Puffs hears of it
        self.assertEqual(json.loads(fk.kit({**CFG, "mail_send_to": []})[1])["people"], [])
        self.assertLessEqual(len(body), fk.MOST)

    def test_forgotten_erases_and_trouble_doesnt(self):
        k = self.keychain()
        self.assertEqual(fk.kit(CFG, "x")[0], 410)
        k = self.keychain(D)
        k.broken = True                                                            # a locked Keychain isn't "forget"
        self.assertEqual(fk.kit(CFG, "x")[0], 503)
        k.broken = False
        self.assertEqual(fk.kit({}, "x")[0], 503)
        self.assertEqual(fk.kit({**CFG, "mail_me": "other@example.com"}, "x")[0], 503)
        k.item = "{"
        self.assertEqual(fk.kit(CFG, "x")[0], 503)

    def test_puffs_reads_it(self):
        sys.path.insert(0, str(HERE.parents[2] / "tests" / "host"))
        h = (HERE.parents[2] / "firmware/main/mailcal_logic.h").read_text()
        for name, n in (("MC_KIT_MAX", fk.MOST), ("MC_CALS", fk.CALS), ("MC_PEOPLE", fk.PEOPLE), ("MC_SAYS", fk.SAYS)):
            self.assertRegex(h, rf"#define {name}\s+{n}\b")


class Setup(Base):
    def http(self, url, data=None, headers=None):
        if url == fk.SESSION:
            return {"primaryAccounts": {fk.MAIL: "u1"}, "capabilities": self.caps, "accounts": {"u1": {"isReadOnly": self.read_only}}}
        self.asked.append([c[0] for c in data["methodCalls"]])
        return {"methodResponses": [["Mailbox/get", {"list": [{"id": r[:2], "role": r} for r in ("inbox", "drafts", "sent", "trash", "junk")]}, "m"],
                                    ["Identity/get", {"list": [{"id": "i0", "email": "alias@example.com"}, {"id": "i1", "email": ME, "name": "Owner"}]}, "i"]]}

    def setUp(self):
        self.caps, self.read_only, self.asked = {fk.CORE: {}, fk.MAIL: {}, fk.SUBMIT: {}}, False, []

    def test_the_mail_token(self):
        got = fk.look_mail("t", ME, self.http)
        self.assertEqual((got["ident"], got["inbox"], got["drafts"], got["sent"], got["skip"]), ("i1", "in", "dr", "se", ["tr", "ju"]))
        self.assertEqual(self.asked, [["Mailbox/get", "Identity/get"]])                # reads only
        with self.assertRaisesRegex(fk.KitError, "doesn't send from"):
            fk.look_mail("t", "someone@example.com", self.http)
        self.read_only = True
        with self.assertRaisesRegex(fk.KitError, "Email submission"):
            fk.look_mail("t", ME, self.http)
        self.read_only, self.caps = False, {fk.MAIL: {}}
        with self.assertRaisesRegex(fk.KitError, "Email submission"):
            fk.look_mail("t", ME, self.http)

        def no(url, *_):
            raise urllib.error.HTTPError(url, 401, "no", {}, None)
        with self.assertRaisesRegex(fk.KitError, "didn't take that token"):
            fk.look_mail("SECRET", ME, no)

    def calendars(self, ics):
        s = mock.Mock()
        s.me.return_value = ("/home/", {ME})
        s.calendars.return_value = [f"/dav/calendars/user/x/{i}/" for i in range(8)]
        xml = f'<m xmlns:c="urn:ietf:params:xml:ns:caldav"><c:calendar-data>{ics}</c:calendar-data></m>'
        s._req.return_value = (207, {}, xml.encode())
        return s

    def test_the_calendars(self):
        s = self.calendars("BEGIN:VEVENT\nDTSTART:20261230T010000Z\nEND:VEVENT\nBEGIN:VEVENT\nDTSTART;TZID=X:20261230T010000\nRRULE:FREQ=DAILY\nEND:VEVENT")
        got, there, events, unwritten, zoned = fk.look_calendars(s)
        self.assertEqual((len(got), there, events, unwritten, zoned), (6, 8, 12, 6, 6))
        self.assertEqual({c.args[0] for c in s._req.call_args_list}, {"REPORT"})       # reads only

    def run_tool(self, what, answers=(), secrets=(), opens=False):
        out = io.StringIO()
        with mock.patch.object(tool, "settings", lambda: CFG), mock.patch.object(fk, "look_mail", lambda t, me: {k: D[k] for k in D if k not in ("user", "pass", "token", "cals")}), \
                mock.patch.object(fk, "opens_mail", lambda u, p: opens), mock.patch.object(fk, "look_calendars", lambda s: (D["cals"], 1, 3, 0, 0)), \
                mock.patch("builtins.input", mock.Mock(side_effect=answers)), mock.patch.object(tool.getpass, "getpass", mock.Mock(side_effect=secrets)), \
                mock.patch.object(sys, "argv", ["x", what]), contextlib.redirect_stdout(out):
            return tool.main(), out.getvalue()

    def test_setup_says_what_a_copied_sign_in_could_do_first(self):
        k = self.keychain()
        code, said = self.run_tool("setup", ["n"])
        self.assertEqual((code, k.item), (1, None))
        for w in ("delete all your mail", "send email as you to", "remove both at Fastmail", "never deletes"):
            self.assertIn(w, said)
        code, said = self.run_tool("setup", ["y", ME], ["not-real-2", "not-real-1"])
        self.assertEqual((code, json.loads(k.item)["token"]), (0, "not-real-2"))
        self.assertNotIn("not-real", said)
        self.assertEqual(self.run_tool("check")[0], 0)
        self.assertEqual((self.run_tool("forget")[0], k.item), (0, None))

    def test_a_password_that_opens_mail_is_turned_down(self):
        k = self.keychain()
        code, said = self.run_tool("setup", ["y", ME], ["not-real-2", "not-real-1"], opens=True)
        self.assertEqual((code, k.item), (1, None))
        self.assertIn("opens mail too", said)


class Route(unittest.TestCase):
    setUp, serve = LinkTest.setUp, LinkTest.serve

    def test_never_with_the_plain_token_or_from_this_mac_or_away(self):
        c = http.client.HTTPConnection("127.0.0.1", self.srv.server_port, timeout=10)
        c.request("GET", "/mail/kit", headers={"X-Puffs-Token": TOKEN})
        self.assertEqual(c.getresponse().status, 403)
        for allowed in (v for k, v in vars(puffs_away).items() if k.startswith("AWAY_")):
            if isinstance(allowed, (tuple, list, set, frozenset, dict)):
                self.assertNotIn("/mail/kit", allowed)


if __name__ == "__main__":
    unittest.main()
