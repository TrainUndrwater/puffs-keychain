"""Accept / Decline on an invite set your PARTSTAT on the real Fastmail event (owner, 22 Dec 10:15 PM). Mocked server."""
import io
import json
import sys
import unittest
import urllib.error
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_caldav as cd  # noqa: E402

ME = "me@example.com"
ICS = ("BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//x//EN\r\nBEGIN:VEVENT\r\nUID:abc-1\r\nSUMMARY:Team dinner at Rosa\\, Friday\r\n"
       "DTSTART:20261230T190000Z\r\nORGANIZER;CN=Sam:mailto:sam@example.org\r\n"
       "ATTENDEE;CN=Sam;PARTSTAT=ACCEPTED:mailto:sam@example.org\r\n"
       "ATTENDEE;CN=\"Me; Myself\";ROLE=REQ-PARTICIPANT;PARTSTAT=NEEDS-ACTION;RSVP=TRUE:mailto:Me@example.com\r\n"
       "BEGIN:VALARM\r\nACTION:DISPLAY\r\nTRIGGER:-PT15M\r\nEND:VALARM\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n")
OTHER = ICS.replace("abc-1", "zzz-9").replace("Team dinner at Rosa\\, Friday", "Dentist").replace("sam@example.org", "desk@example.org")


def ms(*responses):
    return ('<?xml version="1.0"?><d:multistatus xmlns:d="DAV:" xmlns:c="urn:ietf:params:xml:ns:caldav">'
            + "".join(responses) + "</d:multistatus>").encode()


class Resp(io.BytesIO):
    def __init__(self, status, body=b""):
        super().__init__(body)
        self.status, self.headers = status, {}

    def __enter__(self):
        return self

    def __exit__(self, *a):
        return False


class FakeFastmail:
    def __init__(self, events, put_status=204, auth_ok=True, start_ok=True):
        self.start_ok = start_ok
        self.events, self.put_status, self.auth_ok, self.calls, self.puts = events, put_status, auth_ok, [], []

    def __call__(self, req, timeout=None):
        self.calls.append((req.get_method(), req.full_url))
        assert req.full_url.startswith("https://caldav.fastmail.com/")
        if not self.auth_ok:
            raise urllib.error.HTTPError(req.full_url, 401, "no", {}, io.BytesIO(b""))
        body = (req.data or b"").decode()
        m = req.get_method()
        path = req.full_url[len("https://caldav.fastmail.com"):]
        if not path.startswith("/dav/") or (path == "/dav/calendars" and not self.start_ok):   # (as the real server: "/" is a 404)
            raise urllib.error.HTTPError(req.full_url, 404, "no", {}, io.BytesIO(b""))
        if m == "PROPFIND" and "current-user-principal" in body:
            return Resp(207, ms('<d:response><d:href>/</d:href><d:propstat><d:prop><d:current-user-principal>'
                                '<d:href>/dav/principals/user/me/</d:href></d:current-user-principal></d:prop></d:propstat></d:response>'))
        if m == "PROPFIND" and "calendar-home-set" in body:
            return Resp(207, ms('<d:response><d:href>/dav/principals/user/me/</d:href><d:propstat><d:prop>'
                                '<c:calendar-home-set><d:href>/dav/calendars/user/me/</d:href></c:calendar-home-set>'
                                f'<c:calendar-user-address-set><d:href>mailto:{ME}</d:href><d:href>/dav/principals/user/me/</d:href>'
                                '</c:calendar-user-address-set></d:prop></d:propstat></d:response>'))
        if m == "PROPFIND":
            return Resp(207, ms('<d:response><d:href>/dav/calendars/user/me/</d:href><d:propstat><d:prop><d:resourcetype><d:collection/></d:resourcetype></d:prop></d:propstat></d:response>',
                                '<d:response><d:href>/dav/calendars/user/me/Default/</d:href><d:propstat><d:prop><d:resourcetype><d:collection/><c:calendar/></d:resourcetype></d:prop></d:propstat></d:response>'))
        if m == "REPORT":
            assert "time-range" in body
            rs = "".join(f'<d:response><d:href>/dav/calendars/user/me/Default/{h}.ics</d:href><d:propstat><d:prop>'
                         f'<d:getetag>"e{h}"</d:getetag><c:calendar-data>{ics.replace("&", "&amp;").replace("<", "&lt;")}</c:calendar-data>'
                         '</d:prop></d:propstat></d:response>' for h, ics in self.events)
            return Resp(207, ms(rs))
        if m == "PUT":
            self.puts.append((req.full_url, req.headers.get("If-match"), body))
            return Resp(self.put_status)
        raise AssertionError(m)


def server(fake):
    return cd.Fastmail("me@example.com", "app-pass", opener=fake)


INVITE = {"from_addr": "sam@example.org", "subject": "Invitation: Team dinner at Rosa, Friday", "title": "Team dinner"}


class Rsvp(unittest.TestCase):
    def test_accept_sets_only_my_partstat(self):
        f = FakeFastmail([("a", ICS), ("b", OTHER)])
        self.assertTrue(cd.rsvp(INVITE, "accepted", server(f), now=1798600000, log=lambda *_: None))
        self.assertEqual(len(f.puts), 1)
        url, etag, body = f.puts[0]
        self.assertTrue(url.endswith("/Default/a.ics"))
        self.assertEqual(etag, '"ea"')   # (If-Match: never overwrites a newer copy)
        ev = cd.vevents(body)[0]
        self.assertEqual(ev["attendees"][ME], "ACCEPTED")
        self.assertEqual(ev["attendees"]["sam@example.org"], "ACCEPTED")
        self.assertNotIn("RSVP=TRUE", body)
        self.assertIn('CN="Me; Myself"', body)
        before = [l for l in cd.unfold(ICS) if not l.startswith("ATTENDEE;CN=\"Me")]
        after = [l for l in cd.unfold(body) if not l.lower().endswith("mailto:me@example.com")]
        self.assertEqual(before, after)   # every other line exactly as it was (the alarm too)

    def test_decline(self):
        f = FakeFastmail([("a", ICS)])
        self.assertTrue(cd.rsvp(INVITE, "declined", server(f), now=1798600000, log=lambda *_: None))
        self.assertEqual(cd.vevents(f.puts[0][2])[0]["attendees"][ME], "DECLINED")

    def test_no_matching_event_changes_nothing(self):
        f = FakeFastmail([("b", OTHER)])
        self.assertFalse(cd.rsvp(INVITE, "accepted", server(f), now=1798600000, log=lambda *_: None))
        self.assertEqual(f.puts, [])

    def test_two_equal_matches_change_nothing(self):
        f = FakeFastmail([("a", ICS), ("c", ICS.replace("abc-1", "abc-2"))])
        self.assertFalse(cd.rsvp(INVITE, "accepted", server(f), now=1798600000, log=lambda *_: None))
        self.assertEqual(f.puts, [])

    def test_refused_put_is_false(self):
        f = FakeFastmail([("a", ICS)], put_status=412)
        self.assertFalse(cd.rsvp(INVITE, "accepted", server(f), now=1798600000, log=lambda *_: None))

    def test_bad_sign_in_raises(self):
        with self.assertRaises(cd.CalDavError):
            cd.rsvp(INVITE, "accepted", server(FakeFastmail([], auth_ok=False)), now=0, log=lambda *_: None)

    def test_sign_in_never_asks_the_root(self):
        """Owner, 23 Dec: setup said "PROPFIND 404" (it asked "/", which Fastmail doesn't serve)."""
        f = FakeFastmail([])
        self.assertEqual(server(f).me(), ("/dav/calendars/user/me/", {ME}))
        self.assertEqual(f.calls[0], ("PROPFIND", "https://caldav.fastmail.com/dav/calendars"))

    def test_start_not_there_uses_the_logins_own_page(self):
        f = FakeFastmail([], start_ok=False)
        self.assertEqual(server(f).me(), ("/dav/calendars/user/me/", {ME}))
        self.assertEqual(f.calls[1][1], "https://caldav.fastmail.com/dav/principals/user/me@example.com/")

    def test_only_fastmail_and_only_reads_then_one_put(self):
        f = FakeFastmail([("a", ICS)])
        cd.rsvp(INVITE, "accepted", server(f), now=1798600000, log=lambda *_: None)
        self.assertEqual([m for m, _ in f.calls], ["PROPFIND", "PROPFIND", "PROPFIND", "REPORT", "PUT"])

    def test_log_never_has_the_password(self):
        lines = []
        f = FakeFastmail([("a", ICS)])
        cd.rsvp(INVITE, "accepted", server(f), now=1798600000, log=lines.append)
        self.assertTrue(lines)
        self.assertFalse(any("app-pass" in l or "Team dinner" in l for l in lines))


class Keychain(unittest.TestCase):
    class Secrets:
        def __init__(self, v):
            self.v = v

        def available(self):
            return True

        def get(self, name):
            assert name == "fastmail-caldav"
            return self.v

    def test_none_without_a_sign_in(self):
        self.assertIsNone(cd.from_keychain(self.Secrets(None)))
        self.assertIsNone(cd.from_keychain(self.Secrets("not json")))

    def test_server_from_keychain(self):
        s = cd.from_keychain(self.Secrets(json.dumps({"user": "u@x", "password": "p"})))
        self.assertIsInstance(s, cd.Fastmail)


class Folding(unittest.TestCase):
    def test_long_lines_fold_and_unfold_back(self):
        line = "ATTENDEE;CN=\"Ünïcødé " + "x" * 120 + "\";PARTSTAT=ACCEPTED:mailto:me@example.com"
        out = cd.fold([line])
        self.assertTrue(all(len(l.encode()) <= 75 for l in out.split("\r\n")))
        self.assertEqual(cd.unfold(out), [line])


class Wiring(unittest.TestCase):
    def test_bridge_answers_invites_through_fastmail(self):
        src = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
        self.assertIn("watcher.rsvp = calendar_rsvp", src)
        self.assertIn("puffs_caldav.from_keychain(puffs_secrets)", src)
        w = (Path(__file__).resolve().parents[1] / "puffs_watch.py").read_text()
        self.assertIn('"from_addr": src.get("from_addr", "")', w)


if __name__ == "__main__":
    unittest.main()
