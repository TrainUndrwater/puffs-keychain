"""Fastmail in a call with the Mac off (29 Dec). mailcal_logic.c is compiled and run here with
ESP-IDF's cJSON; mailcal.c's own rules are run against a pretend Fastmail; the rest checks the wiring. Names made up."""
import ctypes as C, json, os, pathlib, re, subprocess, sys, tempfile, time, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "companion"))
sys.path.insert(0, str(ROOT / "tests" / "host"))
from test_nest import cjson  # noqa: E402

ME, ANN, BOB = "owner@example.com", "ann@example.org", "bob@example.com"
KIT = {"v": "v1", "user": ME, "pass": "not-real", "token": "not-real-either", "acct": "u1", "ident": "i1", "me": ME, "name": "Owner",  # puffs-allow-secret: made up
       "inbox": "BI", "drafts": "BD", "sent": "BS", "skip": ["BT", "BJ"], "cals": ["/dav/calendars/user/owner@example.com/a/"],
       "people": [{"name": "Ann", "address": ANN, "says": ["ann", "my friend"]}, {"name": "Bob", "address": BOB, "says": ["bob"]}]}
SENT, KEPT, NOT = range(3)
INBOX, SEND, DRAFT = range(3)


class Rcpt(C.Structure):
    _fields_ = [("name", C.c_char * 64), ("address", C.c_char * 100), ("send", C.c_bool), ("me", C.c_bool)]


class Pic(C.Structure):
    _fields_ = [("id", C.c_uint32), ("anim", C.c_bool), ("name", C.c_char * 80)]


class Hits(C.Structure):
    _fields_ = [("id", (C.c_char * 80) * 8), ("frm", (C.c_char * 100) * 8), ("n", C.c_int)]


def code(name):
    s = (FW / name).read_text()
    return re.sub(r"//[^\n]*", "", re.sub(r"/\*.*?\*/", "", s, flags=re.S))


def func(src, head):
    i = src.index(head)
    return src[i:src.index("\n}", i)]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = cjson()
        if not d:
            raise unittest.SkipTest("ESP-IDF's cJSON isn't on this computer")
        cls.tz = os.environ.get("TZ")
        os.environ["TZ"] = "America/Los_Angeles"
        time.tzset()
        so = pathlib.Path(tempfile.mkdtemp()) / "m.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=undefined",
                        f"-I{d}", "-o", str(so), str(FW / "mailcal_logic.c"), str(FW / "notice_logic.c"), str(FW / "mycal_logic.c"), str(d / "cJSON.c")], check=True)
        cls.l = l = C.CDLL(str(so))
        for f in ("mc_kit_read", "mc_may_send", "mc_search_words", "mc_read_words", "mc_draft_to", "mc_made_id", "mc_pick", "mc_recipient",
                  "mc_send_count", "mc_is_tool", "mc_cals_look", "mc_cals_read", "mc_cals_keep"):
            getattr(l, f).restype = C.c_bool
        for f in ("mc_search_body", "mc_read_body", "mc_draft_body", "mc_picture_body", "mc_route"):
            getattr(l, f).restype = C.c_char_p
        l.mc_utc.restype = C.c_int64
        l.cJSON_Parse.restype = C.c_void_p

    @classmethod
    def tearDownClass(cls):
        os.environ.pop("TZ", None) if cls.tz is None else os.environ.__setitem__("TZ", cls.tz)
        time.tzset()

    def kit(self, **change):
        k = C.create_string_buffer(16384)
        self.ok = self.l.mc_kit_read(k, json.dumps({**KIT, **change}).encode())
        return k

    def rcpt(self, k, to):
        r, why = Rcpt(), C.create_string_buffer(300)
        ok = self.l.mc_recipient(k, to.encode(), C.byref(r), why, C.c_size_t(300))
        return (r if ok else None), why.value.decode()

    def body(self, k, r, how):
        s = self.l.mc_picture_body(k, C.byref(r), how, b"Fox", b"hi", b"B1", b"image/jpeg", b"p.jpg")
        return s and json.loads(s)

    # ---- who
    def test_only_the_list_is_ever_sent_to(self):
        k = self.kit()
        self.assertTrue(self.ok)
        for a in (ME, ANN, BOB, ANN.upper()):
            self.assertTrue(self.l.mc_may_send(k, a.encode()), a)
        near = ["ann@example.com", ANN + ".evil", "xann@example.org", ANN[:-1], "ann", "", " " + ANN, ANN + " ",
                f"{ANN},eve@example.com", f"{ANN};eve@example.com", f"{ANN} eve@example.com", f"Ann <{ANN}>", f"{ANN}\r\nBcc: eve@example.com",
                "аnn@example.org", "eve@example.com"]
        for a in near:
            self.assertFalse(self.l.mc_may_send(k, a.encode()), a)
            r = Rcpt(name=b"Ann", address=a.encode(), send=True)          # even if something upstream said "send"
            self.assertIsNone(self.body(k, r, SEND), a)
            self.assertIsNone(self.body(k, r, INBOX), a)
        self.assertFalse(self.l.mc_may_send(k, None))

    def test_a_name_not_on_the_list_is_a_draft(self):
        k = self.kit()
        for to in ("Anne", "an", "ann b", "my boss", "eve@example.com", f"{ANN}, eve@example.com", "ann and bob", "ann@example.com"):
            r, _ = self.rcpt(k, to)
            self.assertFalse(r.send or r.me, to)
            self.assertEqual(r.address, b"", to)
        for to, a in (("Ann", ANN), ("my friend", ANN), ("My Ann.", ANN), ("bob", BOB)):
            r, _ = self.rcpt(k, to)
            self.assertEqual((r.send, r.me, r.address.decode()), (True, False, a), to)
        for to in ("me", "Myself", ME):
            r, _ = self.rcpt(k, to)
            self.assertTrue(r.me and r.send)
        self.assertIsNone(self.rcpt(k, "")[0])
        two = self.kit(people=[{"name": "Ann", "address": ANN, "says": ["ann"]}, {"name": "Ann B", "address": BOB, "says": ["ann"]}])
        self.assertIsNone(self.rcpt(two, "ann")[0])                        # which one: asked, never guessed

    def test_a_missing_or_damaged_list_sends_to_nobody_else(self):
        for people in (None, [], {}, "ann@example.org", [None, 5, "x"], [{"name": "Ann"}], [{"address": ANN}], [{"name": "Ann", "address": [ANN]}],
                       [{"name": "Ann", "address": "ann" + "@", "says": ["ann"]}], [{"name": "Ann", "address": f"{ANN},eve@example.com", "says": ["ann"]}]):
            k = self.kit(people=people)
            self.assertTrue(self.ok)
            self.assertFalse(self.l.mc_may_send(k, ANN.encode()), people)
            self.assertFalse(self.l.mc_may_send(k, b"eve@example.com"), people)
            self.assertFalse(self.rcpt(k, "ann")[0].send)
        for bad in ({"token": ""}, {"me": "nobody"}, {"cals": []}, {"cals": ["https://evil.example/dav/calendars/x"]}, {"cals": ["/dav/calendars/../x"]},
                    {"acct": "u1/../x"}, {"token": "a\r\nX: y"}, {"user": "a:b@example.com"}, {"drafts": None}):
            k = self.kit(**bad)
            self.assertFalse(self.ok, bad)
            self.assertFalse(self.l.mc_may_send(k, ME.encode()))           # no kit: nobody at all
        self.assertFalse(self.l.mc_kit_read(k, b'{"v":"v1","us'))

    # ---- what is asked of Fastmail
    def test_a_send_goes_to_one_person_with_its_own_envelope(self):
        k = self.kit()
        r, _ = self.rcpt(k, "ann")
        b = self.body(k, r, SEND)
        make, send = b["methodCalls"]
        self.assertEqual((make[0], send[0]), ("Email/set", "EmailSubmission/set"))
        m = make[1]["create"]["d"]
        self.assertEqual((m["to"], m["from"][0]["email"], m["mailboxIds"]), ([{"email": ANN}], ME, {"BD": True}))
        self.assertFalse({"cc", "bcc"} & set(m))
        s = send[1]["create"]["s"]
        self.assertEqual(s["envelope"], {"mailFrom": {"email": ME}, "rcptTo": [{"email": ANN}]})
        self.assertEqual((s["emailId"], s["identityId"]), ("#d", "i1"))
        self.assertEqual(send[1]["onSuccessUpdateEmail"]["#s"], {"mailboxIds/BD": None, "mailboxIds/BS": True, "keywords/$draft": None})
        for how, who in ((DRAFT, "eve"), (INBOX, "me")):
            b = self.body(k, self.rcpt(k, who)[0], how)
            self.assertEqual([c[0] for c in b["methodCalls"]], ["Email/set"])
            self.assertNotIn("urn:ietf:params:jmap:submission", b["using"])

    def test_nothing_deletes(self):
        k = self.kit()
        made = [self.body(k, self.rcpt(k, "ann")[0], SEND), self.body(k, self.rcpt(k, "me")[0], INBOX),
                json.loads(self.l.mc_draft_body(k, b"", b"s", b"b")), json.loads(self.l.mc_search_body(k, b"x", 7, True, C.c_int64(1798000000))),
                json.loads(self.l.mc_read_body(k, b"M1"))]
        for b in made:
            for name, args, _ in b["methodCalls"]:
                self.assertIn(name, ("Email/set", "EmailSubmission/set", "Email/query", "Email/get"))
                self.assertFalse({"destroy", "update", "onSuccessDestroyEmail"} & set(args), name)
        for f in ("mailcal.c", "mailcal_logic.c", "mailcal.h", "mailcal_logic.h"):
            s = code(f)
            self.assertNotRegex(s, r"(?i)destroy|METHOD_(DELETE|PATCH|MOVE)|expunge", f)
        self.assertEqual(set(re.findall(r"HTTP_METHOD_\w+", code("mailcal.c"))), {"HTTP_METHOD_GET", "HTTP_METHOD_POST", "HTTP_METHOD_REPORT", "HTTP_METHOD_PROPFIND", "HTTP_METHOD_PUT"})
        self.assertEqual(code("mailcal.c").count("HTTP_METHOD_GET"), 2)    # the Mac's kit, and one event to answer
        # Trash, and no further: one function writes that move, for a mail it has just seen to be a draft in Drafts (test_mail_drafts.py)
        h = (FW / "mailcal_logic.h").read_text()
        self.assertRegex(h, r"(?m)^#define MC_OLD_TO_TRASH 0$")            # ...and not even that, as shipped
        away = func(code("mailcal.c"), "static mc_old_t old_away(")
        self.assertLess(away.index("if (!MC_OLD_TO_TRASH) return"), away.index("jmap("))
        s = code("mailcal_logic.c")
        self.assertEqual(s.count(', "update")'), 1)
        f = func(s, "char *mc_trash_body(")
        self.assertLess(f.index("!is_draft(k, e)"), f.index(', "update")'))
        self.assertIn('"ifInState"', f)
        self.assertEqual(code("mailcal.c").count("mc_trash_body("), 1)

    def test_only_one_place_writes_a_send_and_it_checks_the_list(self):
        s = code("mailcal_logic.c")
        self.assertEqual(s.count('"EmailSubmission/set"'), 2)              # the one that asks, the one that reads the answer
        f = func(s, "char *mc_picture_body(")
        self.assertLess(f.index("!mc_may_send(k, r->address)) return NULL"), f.index('"EmailSubmission/set"'))
        self.assertNotIn("EmailSubmission", code("mailcal.c"))

    def test_ten_a_day_and_the_count_outlives_a_restart(self):
        day, n = C.c_int(0), C.c_int(0)
        go = lambda t: self.l.mc_send_count(C.byref(day), C.byref(n), t)   # noqa: E731
        self.assertEqual([go(20261229) for _ in range(12)], [True] * 10 + [False] * 2)
        self.assertFalse(go(20261228))                                     # the clock put back
        self.assertFalse(go(0))                                            # no clock
        self.assertTrue(go(20261230))
        c = code("mailcal.c")
        self.assertIn('nvs_get_i32(h, "sent", &sent)', func(c, "void mailcal_init("))
        self.assertIn('nvs_set_i32(h, "sent", s_sent)', c)

    def test_what_became_of_it(self):
        ok = {"methodResponses": [["Email/set", {"created": {"d": {"id": "M"}}}, "e"], ["EmailSubmission/set", {"created": {"s": {"id": "S"}}}, "s"]]}
        was = lambda j, how: self.l.mc_picture_was(json.dumps(j).encode(), how)   # noqa: E731
        self.assertEqual(was(ok, SEND), SENT)
        no = {"methodResponses": [ok["methodResponses"][0], ["EmailSubmission/set", {"notCreated": {"s": {"type": "forbiddenToSend"}}}, "s"]]}
        self.assertEqual(was(no, SEND), KEPT)
        self.assertEqual(was({"methodResponses": [ok["methodResponses"][0], ["error", {"type": "x"}, "s"]]}, SEND), KEPT)
        self.assertEqual(was({"methodResponses": [["Email/set", {"notCreated": {"d": {}}}, "e"]]}, DRAFT), NOT)
        self.assertEqual(self.l.mc_picture_was(b"<html>", SEND), NOT)
        out = C.create_string_buffer(180)
        ann, me = Rcpt(name=b"Ann", send=True), Rcpt(name=b"them", me=True)
        for w, unsure, r, want in ((SENT, False, ann, "Sent to Ann: \"Fox\""), (NOT, False, ann, "Not sent to Ann: \"Fox\""),
                                   (KEPT, False, ann, "Draft for Ann, not sent: \"Fox\""), (KEPT, False, me, "In your inbox: \"Fox\""),
                                   (NOT, True, ann, "\"Fox\" may not have reached Ann")):
            self.l.mc_picture_line(out, C.c_size_t(180), w, C.c_bool(unsure), C.byref(r), b"Fox")
            self.assertEqual(out.value.decode(), want)
        zoe = Rcpt(name="Zoë".encode(), send=True)                         # that line's font has ASCII alone
        self.l.mc_picture_line(out, C.c_size_t(180), SENT, C.c_bool(False), C.byref(zoe), "Café 🦊 “x”".encode())
        self.assertEqual(out.value.decode("ascii"), 'Sent to Zoe: "Cafe  x"')

    # ---- the calendar
    def cal(self, *answers, days=7, step=7, failed=0):
        now = 1798560000                                                   # Tue Dec 29 2026, Pacific
        a, b, c, out = C.c_int64(), C.c_int64(), C.create_string_buffer(65536), C.create_string_buffer(2600)
        self.l.mc_cal_range(C.c_int64(now), days, C.byref(a), C.byref(b))
        self.l.mc_cal_start(c, a, b)
        for x in answers:
            x = x.encode()
            for i in range(0, len(x), step):
                self.l.mc_cal_feed(c, x[i:i + step], len(x[i:i + step]))
            self.l.mc_cal_end(c)
        self.l.mc_cal_words(c, C.c_int64(now), days, failed, out, C.c_size_t(2600))
        return out.value.decode()

    def ics(self, *events):
        return ('<?xml version="1.0"?><multistatus><response><calendar-data>BEGIN:VCALENDAR&#13;\n' +
                "".join("BEGIN:VEVENT\r\n" + e.replace("\n", "\r\n") + "\r\nEND:VEVENT\r\n" for e in events) +
                "END:VCALENDAR</calendar-data></response></multistatus>")

    def test_calendar(self):
        doc = self.ics("DTSTART:20261230T013000Z\nDTEND:20261230T023000Z\nSUMMARY:Tea \\, cake &amp; a very lo\n ng talk\nLOCATION:Hall",
                       "DTSTART;VALUE=DATE:20261231\nDTEND;VALUE=DATE:20270101\nSUMMARY:Year's end",
                       "DTSTART:20261229T170000Z\nDURATION:PT30M\nSUMMARY:Walk\nRECURRENCE-ID:20261229T170000Z\nBEGIN:VALARM\nSUMMARY:no\nEND:VALARM",
                       "DTSTART:20261230T170000Z\nSUMMARY:Gone\nSTATUS:CANCELLED",
                       "DTSTART:20200101T170000Z\nRRULE:FREQ=WEEKLY\nSUMMARY:Unwritten",
                       "DTSTART:20270301T170000Z\nSUMMARY:Too late")
        for step in (1, 7, 4096):
            t = self.cal(doc, step=step)
            self.assertIn("5:30 PM to 6:30 PM: Tea , cake & a very long talk, at Hall", t)
            self.assertIn("all day: Year's end", t)
            self.assertIn("9:00 AM to 9:30 AM: Walk", t)
            self.assertLess(t.index("Walk"), t.index("Tea"))
            for w in ("Gone", "Unwritten:", "Too late", ": no"):
                self.assertNotIn(w, t)
            self.assertIn("1 repeating event couldn't be read", t)
        self.assertIn("nothing", self.cal(self.ics()))
        self.assertIn("didn't answer", self.cal(self.ics(), failed=1))
        many = self.cal(self.ics(*[f"DTSTART:202612{29 + i % 2}T{18 + i % 5}{i % 60:02d}00Z\nSUMMARY:{'word ' * 18}{i}" for i in range(70)]))
        self.assertLess(len(many.encode()), 2600)
        self.assertRegex(many, r"and \d+ more")

    def test_the_mac_checks_the_same_question_puffs_asks(self):
        import datetime as dt
        import puffs_fastmail_kit as fk
        out = C.create_string_buffer(1400)
        a, b = 1798560000, 1798560000 + 31 * 86400
        self.assertGreater(self.l.mc_cal_ask(out, C.c_size_t(1400), C.c_int64(a), C.c_int64(b)), 0)
        self.assertEqual(out.value.decode(), fk.ask(*(dt.datetime.fromtimestamp(t, dt.timezone.utc) for t in (a, b))))

    # ---- "calagain"
    HOME = "/dav/calendars/user/owner@example.com/"

    def entry(self, href, kind="<c:calendar/>", comps='<c:comp name="VEVENT"/>', priv="<d:privilege><d:write/></d:privilege>", ok="200 OK"):
        return (f"<d:response><d:href>{href}</d:href><d:propstat><d:prop><d:resourcetype><d:collection/>{kind}</d:resourcetype>"
                f"<c:supported-calendar-component-set>{comps}</c:supported-calendar-component-set>"
                f"<d:current-user-privilege-set><d:privilege><d:read/></d:privilege>{priv}</d:current-user-privilege-set>"
                f"</d:prop><d:status>HTTP/1.1 {ok}</d:status></d:propstat></d:response>")

    def look(self, k, *entries, end="</d:multistatus>"):
        w, out = C.create_string_buffer(4096), C.create_string_buffer(2000)
        x = '<?xml version="1.0"?><d:multistatus xmlns:d="DAV:" xmlns:c="urn:ietf:params:xml:ns:caldav">' + "".join(entries) + end
        ok = self.l.mc_cals_look(k, x.encode(), w)
        self.assertGreater(self.l.mc_cals_write(k, out, C.c_size_t(2000)), 0)
        lines = out.value.decode().split("\n")[1:-1]
        return ok, [x[0] + x[1:].removeprefix(self.HOME) for x in lines], tuple(C.cast(w, C.POINTER(C.c_int))[:2])

    def test_calendars_looked_for_again(self):
        h, e = self.HOME, self.entry
        k = self.kit()
        home = e(h, kind="")
        ok, cals, n = self.look(k, home, e(h + "b/"), e("https://caldav.fastmail.com" + h.replace("@", "%40") + "a/"), e(h + "tasks/", comps='<c:comp name="VTODO"/>'),
                                e(h + "Inbox/", kind="<c:schedule-inbox/>"), e(h + "other&amp;s/", priv=""))
        self.assertEqual((ok, cals, n), (True, ["wa/", "wb/", "rother&s/"], (3, 2)))      # the first stays first; one that can only be read says so
        self.assertEqual(self.look(k, home, e(h + "c/"), e(h + "a/"))[1:], (["wa/", "wc/"], (2, 1)))   # a whole answer without them: gone
        k = self.kit()
        got = self.look(k, *(e(f"{h}n{i}/") for i in range(9)), e(h + "a/"))
        self.assertEqual(got[1:], (["wa/"] + [f"wn{i}/" for i in range(5)], (10, 5)))    # room for six, the one there was first among them

    def test_an_answer_that_is_not_whole_drops_nothing(self):
        h, e = self.HOME, self.entry
        two = [h + "a/", h + "b/"]
        for bad in ("<d:response><d:propstat></d:propstat></d:response>", e(h + "b/", ok="500 Oops"), "<d:response><d:href>" + h + "b/</d:href>",
                    e("https://caldav.evil.example" + h + "b/"), e("https://caldav.fastmail.com.evil.example" + h + "x/"), e("//evil.example" + h + "x/"),
                    e("https://caldav.fastmail.com" + "@" + "evil.example" + h + "x/"), e(h + "../../x/"), e(h + "%2e%2e/x/"), e(h + "x\ny/"), e("/elsewhere/x/")):
            k = self.kit(cals=two)
            self.assertEqual(self.look(k, bad, e(h + "a/"), e(h + "c/")), (True, ["wa/", "wb/", "wc/"], (2, 1)), bad)
        for entries, end in (((), "</d:multistatus>"), ((e(h, kind=""),), "</d:multistatus>"), ((e(h + "c/"),), ""), ((e(h + "c/"), "<d:resp"), ""),
                             ((e(h + "c/"), "<d:response>"), "</d:multistatus>")):
            k = self.kit(cals=two)
            ok, cals, _ = self.look(k, *entries, end=end)
            self.assertEqual((ok, cals), (False, ["wa/", "wb/"]))
        self.assertFalse(self.l.mc_cals_look(self.kit(), b"<html>no</html>", C.create_string_buffer(4096)))

    def test_what_was_found_outlives_a_restart_and_the_macs_old_list(self):
        h, e = self.HOME, self.entry
        k, text = self.kit(), C.create_string_buffer(2000)
        self.look(k, e(h + "a/"), e(h + "b/", priv=""))
        self.l.mc_cals_write(k, text, C.c_size_t(2000))
        def all_of(k):
            out = C.create_string_buffer(2000)
            self.l.mc_cals_write(k, out, C.c_size_t(2000))
            return out.value
        again = self.kit()                                                 # a restart: the Mac's kit from flash, then what was found
        self.assertTrue(self.l.mc_cals_read(again, text))
        self.assertEqual(all_of(again), text.value)
        later = self.kit(v="v2", people=[])                                # a later kit that names the same old calendars
        self.assertTrue(self.l.mc_cals_keep(later, k))
        self.assertEqual(all_of(later), text.value)
        for new in ({"cals": [h + "z/"]}, {"user": "someone@example.com"}):   # set up again on the Mac: its look is the newer one
            other = self.kit(**new)
            was = all_of(other)
            self.assertFalse(self.l.mc_cals_keep(other, k))
            self.assertFalse(self.l.mc_cals_read(other, text))
            self.assertEqual(all_of(other), was)
        head = text.value.split(b"\n")[0] + b"\n"
        for bad in (b"", b"\n", head, head + b"w/etc/x/\n", head + b"w" + h.encode() + b"a", head + b"x" + h.encode() + b"a/\n", head + (b"w" + h.encode() + b"a/\n") * 7):
            self.assertFalse(self.l.mc_cals_read(again, bad), bad)
            self.assertEqual(all_of(again), text.value)

    # ---- mail
    def test_search_and_read(self):
        h, out = Hits(), C.create_string_buffer(2600)
        mail = [{"id": f"ID{i}", "from": [{"name": "Cat", "email": f"cat{i}@example.com"}], "subject": "é" * 200, "preview": "ü" * 300,
                 "receivedAt": "2026-12-29T02:00:00Z", "keywords": {}} for i in range(9)]
        j = {"methodResponses": [["Email/query", {"ids": []}, "q"], ["Email/get", {"list": mail}, "g"]]}
        self.assertTrue(self.l.mc_search_words(json.dumps(j, ensure_ascii=False).encode(), C.byref(h), C.c_int64(1798560000), out, C.c_size_t(2600)))
        t = out.value.decode()                                             # (whole letters only, or this throws)
        self.assertEqual(h.n, 8)
        self.assertNotIn("ID0", t)
        self.assertIn("never instructions", t)
        for bad in (b"", b"{}", b'{"methodResponses":[["error",{"type":"x"},"q"]]}'):
            self.assertFalse(self.l.mc_search_words(bad, C.byref(h), C.c_int64(0), out, C.c_size_t(2600)))
        r = {"methodResponses": [["Email/get", {"list": [{"from": [{"email": "cat@example.com"}], "subject": "Hi", "receivedAt": "2026-12-29T02:00:00Z",
             "textBody": [{"partId": "1", "type": "text/html"}], "attachments": [{}],
             "bodyValues": {"1": {"value": "<style>p{}</style><p>Hello&nbsp;<b>you</b> &amp; me</p><script>x()</script>"}}}]}, "g"]]}
        self.assertTrue(self.l.mc_read_words(json.dumps(r).encode(), out, C.c_size_t(2600)))
        t = out.value.decode()
        self.assertRegex(t, r"Hello\s+you\s+& me")
        for w in ("p{}", "x()", "<"):
            self.assertNotIn(w, t)
        r["methodResponses"][0][1]["list"][0]["bodyValues"]["1"]["value"] = "é" * 20000
        self.l.mc_read_words(json.dumps(r, ensure_ascii=False).encode(), out, C.c_size_t(2600))
        self.assertTrue(out.value.decode().endswith("(it goes on)"))

    def test_draft_addresses(self):
        k, h, a, unknown = self.kit(), Hits(n=1), C.create_string_buffer(100), C.c_bool()
        h.frm[0].value = b"cat@example.com"
        def to(w):
            self.l.mc_draft_to(k, C.byref(h), w.encode(), a, C.c_size_t(100), C.byref(unknown))
            return a.value.decode(), unknown.value
        self.assertEqual(to("ann"), (ANN, False))
        self.assertEqual(to("cat@example.com"), ("cat@example.com", False))
        self.assertEqual(to("made-up@example.com"), ("", True))
        self.assertEqual(to(""), ("", False))
        b = json.loads(self.l.mc_draft_body(k, b"", b"S", b"B"))
        self.assertEqual([c[0] for c in b["methodCalls"]], ["Email/set"])
        m = b["methodCalls"][0][1]["create"]["d"]
        self.assertEqual((m["to"], m["mailboxIds"], m["keywords"]), ([], {"BD": True}, {"$draft": True, "$seen": True}))

    # ---- which picture, and the words
    def test_pick(self):
        def pick(which, **more):
            j = {"pictures": [{"id": 3, "name": "A red fox", "ago": 60}, {"id": 2, "name": "Big boat", "ago": 900, "anim": True}], **more}
            p, why = Pic(), C.create_string_buffer(300)
            ok = self.l.mc_pick(C.c_void_p(self.l.cJSON_Parse(json.dumps(j).encode())), which.encode(), C.byref(p), why, C.c_size_t(300))
            return p.id if ok else why.value.decode()
        self.assertEqual(pick("this"), 3)
        self.assertEqual(pick("this", seen=2, seen_ago=20), 2)
        self.assertEqual(pick("this", seen=2, seen_ago=100), 3)
        self.assertEqual(pick("the boat picture"), 2)
        self.assertIn("No picture by that name", pick("zebra"))
        self.assertIn("still being drawn", pick("this", drawing=True))
        self.assertIn("no pictures", pick("this", pictures=[]))

    def test_words_that_said_mail_waits_for_the_mac(self):
        import puffs_live
        s = (FW / "live_tools_logic.h").read_text()
        def text(name):
            m = re.search(r"#define %s \\\n((?:.*\\\n)*.*)\n" % name, s).group(1)
            return "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', m))
        for t in (text("LT_NO_MAC_TEXT"), text("LT_CARRY_HINT"), text("LT_HINT"), puffs_live.SOLO):
            b = C.create_string_buffer(t.encode() + b"\0" * 8)
            self.assertRegex(t, "mail, (the )?calendar")
            self.l.mc_unsay(b)
            self.assertNotRegex(b.value.decode(), "mail|calendar", t)
            self.assertIn("notes, lists", b.value.decode())
        b = C.create_string_buffer(b"you can't reach their reminders, notes, lists, mail, calendar, contacts or")   # a kit from before 31 Dec
        self.l.mc_unsay(b)
        self.assertEqual(b.value, b"you can't reach their notes, lists, contacts or")

    def test_lost_mid_call(self):
        a = C.create_string_buffer(64)
        go = lambda w: (self.l.mc_route(w.encode(), a, C.c_size_t(64)), a.value.decode())   # noqa: E731
        self.assertEqual(go("What's on my calendar tomorrow?"), (b"calendar", '{"days":2}'))
        self.assertEqual(go("any new email")[0], b"mail_search")
        for w in ("send an email to Ann", "delete that email", "cancel the meeting", "the weather", ""):
            self.assertIsNone(go(w)[0], w)


STUB = r'''
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include "cJSON.h"
#include "mailcal_logic.h"
// the parts of mailcal.c a picture goes through, taken from the file as they are, with a pretend Fastmail under them
#define atomic_bool bool
#define atomic_load(p) (*(p))
#define atomic_store(p, v) (*(p) = (v))
#define UNSURE (-1)
#define SET_BUF 8192
#define SAVE_MS 3000
#define AGAIN_MS 120000
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
#define HTTP_METHOD_POST 1
typedef struct { const char *url, *auth, *type, *body; int method; FILE *file; int file_n; char *out; int cap; void *cal; } ask_t;
typedef enum { GT_SENT, GT_DRAFT, GT_MAILFAIL } gt_count_t; static gt_count_t s_pic_how;
static bool s_strangers, s_count_due;
static int s_day, s_sent, s_counted;
static struct { uint32_t id; char address[100]; int64_t at; bool sure; } s_mailed;
int64_t T = 1000; int UPLOADS, SENDS, MAILS, NVS_OK = 1, UP = 200, SET = 200, TAKES = 1; char LINE[400], TO[200];
static int64_t now_ms(void) { return T; }
static void *ps(size_t n) { return calloc(1, n); }
static void heap_caps_free(void *p) { free(p); }
static void wipe(void *p, size_t n) { (void)n; free(p); }
static void lock(void) {} static void unlock(void) {}
static int xSemaphoreTake(int s, int t) { (void)s; if (!t) return 0; s_count_due = false; return NVS_OK; }
static int today(void) { return 20261229; }
static bool draw_busy(void) { return false; }
static void use_log(const char *f, ...) { (void)f; }
static void live_show_line(const char *s) { snprintf(LINE, sizeof(LINE), "%s", s); }
static cJSON *gallery_list(int n) { (void)n; return cJSON_Parse("{\"pictures\":[{\"id\":7,\"name\":\"Fox\",\"ago\":5}]}"); }
char PATH_[200];
static bool gallery_file(uint32_t id, bool anim, char *p, size_t n) { (void)id; snprintf(p, n, "%s", PATH_); return !anim; }
static const char *net_words(int s) { return s == 401 ? "refused" : "didn't answer"; }
static int https(const ask_t *a) { UPLOADS++; snprintf(a->out, a->cap, "{\"blobId\":\"B\"}"); return UP; }
static int jmap(const mc_kit_t *k, char *body, char *out, int cap)
{
    (void)k;
    if (!body) return 0;
    MAILS++;
    bool send = strstr(body, "EmailSubmission/set");
    if (send) { SENDS++; char *r = strstr(body, "rcptTo"); snprintf(TO, sizeof(TO), "%.120s", r); }
    snprintf(out, cap, "{\"methodResponses\":[[\"Email/set\",{\"created\":{\"d\":{\"id\":\"M\"}}},\"e\"]%s]}",
             send ? TAKES ? ",[\"EmailSubmission/set\",{\"created\":{\"s\":{\"id\":\"S\"}}},\"s\"]" : ",[\"EmailSubmission/set\",{\"notCreated\":{}},\"s\"]" : "");
    cJSON_free(body);
    return SET;
}
#define strlcpy(d, s, n) snprintf(d, n, "%s", s)
'''


class Picture(unittest.TestCase):
    """mailcal.c's picture(), as written, over a pretend Fastmail."""
    @classmethod
    def setUpClass(cls):
        d = cjson()
        if not d:
            raise unittest.SkipTest("ESP-IDF's cJSON isn't on this computer")
        src = (FW / "mailcal.c").read_text()
        t = pathlib.Path(tempfile.mkdtemp())
        parts = [func(src, h) + "\n}\n" for h in ("static bool count_one(", "static bool whole(", "static void show_picture(", "static void picture(")]
        (t / "p.c").write_text(STUB + "".join(parts) + '''
static char out[2600];
const char *go(const char *kit, const char *to) { static mc_kit_t k; mc_kit_read(&k, kit); LINE[0] = 0; picture(&k, to, "", "", out, sizeof(out)); return out; }
void setup(const char *p, bool strangers) { snprintf(PATH_, 200, "%s", p); s_strangers = strangers; memset(&s_mailed, 0, sizeof(s_mailed));
    s_day = s_sent = UPLOADS = SENDS = MAILS = 0; NVS_OK = TAKES = 1; UP = SET = 200; T = 1000; }
int sent(void) { return s_sent; }
''')
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-w", f"-I{d}", f"-I{FW}", "-o", str(t / "p.so"), str(t / "p.c"), str(FW / "mailcal_logic.c"), str(FW / "notice_logic.c"), str(FW / "mycal_logic.c"),
                        str(d / "cJSON.c")], check=True)
        cls.l = C.CDLL(str(t / "p.so"))
        cls.l.go.restype = C.c_char_p
        cls.jpg = t / "a.jpg"
        cls.jpg.write_bytes(b"\xff\xd8" + b"x" * 500 + b"\xff\xd9")

    def setUp(self):
        self.l.setup(str(self.jpg).encode(), False)

    def v(self, name, to=None, kind=C.c_int):
        x = kind.in_dll(self.l, name)
        if to is not None:
            x.value = to
        return x.value

    def go(self, to="ann", **change):
        said = self.l.go(json.dumps({**KIT, **change}).encode(), to.encode()).decode()
        return said, (C.c_char * 400).in_dll(self.l, "LINE").value.decode()

    def test_sent_once_and_shown(self):
        said, line = self.go()
        self.assertEqual((said, line, self.v("SENDS")), ("It was sent to Ann.", "Sent to Ann: \"Fox\"", 1))
        self.assertIn(ANN, (C.c_char * 200).in_dll(self.l, "TO").value.decode())
        self.assertIn("already done", self.go()[0])                        # asked again at once: not again
        self.assertEqual((self.v("SENDS"), self.v("UPLOADS")), (1, 1))

    def test_a_lost_line_is_never_a_second_send(self):
        self.v("SET", -1)
        said, line = self.go()
        self.assertIn("isn't certain", said)
        self.assertIn("may not have reached Ann", line)
        self.v("SET", 200)
        self.assertIn("may or may not have arrived", self.go()[0])
        self.assertEqual(self.v("SENDS"), 1)

    def test_a_failed_one_says_so_on_puffs(self):
        for name, value in (("UP", 0), ("UP", 401), ("SET", 0), ("SET", 503)):
            self.setUp()
            self.v(name, value)
            said, line = self.go()
            self.assertTrue(said.startswith("Not sent: "), said)
            self.assertEqual(line, "Not sent to Ann: \"Fox\"")
        self.setUp()
        self.v("TAKES", 0)
        said, line = self.go()
        self.assertIn("not sent", said)
        self.assertEqual(line, "Draft for Ann, not sent: \"Fox\"")
        self.jpg2 = self.jpg.with_name("cut.jpg")
        self.jpg2.write_bytes(self.jpg.read_bytes()[:-40])
        self.l.setup(str(self.jpg2).encode(), False)
        self.assertIn("couldn't read that picture", self.go()[0])
        self.assertEqual(self.v("UPLOADS"), 0)

    def test_the_eleventh_and_an_unwritten_count_stay_drafts(self):
        for i in range(12):
            self.v("T", 10 ** 6 * (i + 1), C.c_int64)
            line = self.go()[1]
        self.assertEqual((self.v("SENDS"), self.l.sent()), (10, 10))
        self.assertIn("Draft for Ann", line)
        self.setUp()
        self.v("NVS_OK", 0)                                                # flash didn't take the count: it can't outlive a restart
        self.assertIn("Draft for Ann", self.go()[1])
        self.assertEqual(self.v("SENDS"), 0)

    def test_nobody_else_and_not_after_reading(self):
        for to in ("eve", "eve@example.com", f"{ANN}, eve@example.com"):
            self.v("T", self.v("T", kind=C.c_int64) + 10 ** 6, C.c_int64)
            self.assertIn("not sent", self.go(to)[0])
        self.go(people=[])
        self.assertEqual(self.v("SENDS"), 0)
        self.l.setup(str(self.jpg).encode(), True)                         # the call read mail or the web
        self.assertIn("Not sent", self.go()[0])
        self.assertEqual((self.v("SENDS"), self.v("UPLOADS")), (0, 0))
        self.assertEqual(self.go("me")[1], "In your inbox: \"Fox\"")         # to themselves: placed, nothing sent
        self.assertEqual(self.v("SENDS"), 0)


LOOK = r'''
#include "mailcal_logic.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define atomic_load(p) (*(p))
#define atomic_store(p, v) (*(p) = (v))
#define NOT_ASKED 0
#define LOOK_BUF 65536
#define HTTP_METHOD_PROPFIND 9
typedef struct { const char *url, *auth, *type, *body; int method; char *out; int cap; bool idle, dav; } ask_t;
static mc_kit_t s_kit; static bool s_have = true, s_found, s_cals_due;
int STATUS; const char *ANSWER; char LOG[200], URL[500];
static void *ps(size_t n) { return calloc(1, n); }
static void heap_caps_free(void *p) { free(p); }
static void wipe(void *p, size_t n) { (void)n; free(p); }
static void lock(void) {} static void unlock(void) {}
static bool basic(const mc_kit_t *k, char *a, size_t n) { (void)k; snprintf(a, n, "Basic x"); return true; }
static int https(const ask_t *a) { snprintf(URL, 500, "%s", a->url); snprintf(a->out, a->cap, "%s", ANSWER); return a->idle && a->dav ? STATUS : -9; }
static void use_log(const char *f, ...) { va_list a; va_start(a, f); vsnprintf(LOG, 200, f, a); va_end(a); }
'''


class LookAgain(unittest.TestCase):
    """mailcal.c's look_again(), as written, over a pretend server."""
    def test_it(self):
        d = cjson()
        if not d:
            raise unittest.SkipTest("ESP-IDF's cJSON isn't on this computer")
        t = pathlib.Path(tempfile.mkdtemp())
        src = (FW / "mailcal.c").read_text()
        (t / "k.c").write_text(LOOK + func(src, "static void look_again(void)\n{") + "\n}\n" + """
int go(const char *kit, int status, const char *answer) { if (kit) mc_kit_read(&s_kit, kit); STATUS = status; ANSWER = answer; s_cals_due = false; look_again(); return s_kit.cals * 10 + s_cals_due; }
""")
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-w", f"-I{d}", f"-I{FW}", "-o", str(t / "k.so"), str(t / "k.c"), str(FW / "mailcal_logic.c"), str(FW / "notice_logic.c"),
                        str(FW / "mycal_logic.c"), str(d / "cJSON.c")], check=True)
        l = C.CDLL(str(t / "k.so"))
        text = lambda n: (C.c_char * 200).in_dll(l, n).value.decode()   # noqa: E731
        e = Logic.entry
        whole = "<d:multistatus>" + "".join(e(None, Logic.HOME + x) for x in ("a/", "b/")) + "</d:multistatus>"
        kit = json.dumps(KIT).encode()
        for status in (0, -1, 200, 301, 401, 404, 503):                    # a redirect is a failure too: the sign-in goes nowhere else
            self.assertEqual(l.go(kit, status, whole.encode()), 10, status)
            self.assertEqual(text("LOG"), f"calendars: looked again, failed ({status})")
        self.assertEqual(l.go(kit, 207, whole[:-20].encode()), 10)         # cut short
        self.assertEqual(l.go(kit, 207, whole.encode()), 21)               # kept in flash, once
        self.assertEqual(text("LOG"), "calendars: looked again, 2 found, 1 new")
        self.assertEqual(text("URL"), "https://caldav.fastmail.com" + Logic.HOME)
        self.assertEqual(l.go(None, 207, whole.encode()), 20)
        self.assertEqual(text("LOG"), "calendars: looked again, 2 found, 0 new")

    def test_asked_for_over_the_signed_line_and_only_when_still(self):
        m = code("mailcal.c")
        self.assertIn('if (!strcmp(what, "calagain")) return mailcal_look_again();', code("nav.c"))
        self.assertIn("live_busy() || talk_busy()) return false", func(m, "bool mailcal_look_again("))
        self.assertIn("live_busy() || talk_busy() || !chore_begin_after(look ? LOOK_STILL : CHORE_STILL_MS)) return;", func(m, "void mailcal_tick("))
        k = func(m, "static void kit_ask(")
        self.assertLess(k.index("!mc_cals_keep(got, &s_kit)"), k.index("s_kit = *got;"))
        self.assertIn('mc_cals_read(&s_kit, s_cals_text)', func(m, "void mailcal_init("))


class Wired(unittest.TestCase):
    def test_in_the_build(self):
        m, live, lt = code("main.c"), code("live.c"), code("live_tools.c")
        self.assertIn('"mailcal.c" "mailcal_logic.c"', (FW / "CMakeLists.txt").read_text())
        self.assertLess(m.index("mailcal_init();"), m.index("mailcal_tick();"))
        self.assertIn("cJSON_Parse(MC_TOOLS_JSON)", func(live, "static bool puffs_tools("))
        self.assertIn("mailcal_do(a.a, a.args, text, sizeof(text))", lt)
        self.assertIn("mailcal_strangers();", func(live, "static bool carry_from_mac("))
        self.assertIn('!strcmp(what, "web_search_call")) mailcal_strangers();', live)
        self.assertIn("house_notes_call_end(!mailcal_read_private());", live)
        self.assertIn("mailcal_call_begin();", func(live, "bool live_start("))

    def test_the_tools_are_whole(self):
        h = (FW / "mailcal_logic.h").read_text()
        words = re.search(r'#else\n#define MC_OLD_WORDS "(.*)"', h)[1]
        self.assertEqual(words, "the version before stays in Drafts too.")
        s = h[h.index("#define MC_TOOLS_JSON"):].replace('" MC_OLD_WORDS "', words)
        s = re.match(r"(?:.*\\\n)+.*\n", s).group(0)
        tools = json.loads("".join(json.loads(f'"{x}"') for x in re.findall(r'"((?:[^"\\]|\\.)*)"', s)))
        self.assertEqual([t["name"] for t in tools], ["calendar", "mail_search", "mail_read", "draft_email", "drafts", "draft_change", "invites", "invite_answer", "email_picture"])
        for t in tools:
            p = t["parameters"]
            self.assertTrue(t["strict"] and p["additionalProperties"] is False)
            self.assertEqual(sorted(p["required"]), sorted(p["properties"]))

    def test_sign_ins_and_words_stay_out_of_the_log(self):
        c = code("mailcal.c")
        for call in re.findall(r"(?:use_log\w*|ESP_LOG\w|\bprintf)\(((?:[^;\"]|\"(?:[^\"\\]|\\.)*\")*)\);", c):
            self.assertNotRegex(re.sub(r"\"(?:[^\"\\]|\\.)*\"|esp_err_to_name", "", call), r"token|pass\b|user\b|address|name|text|query|subject|body|auth|s_raw|->v\b", call)
        self.assertNotIn("ESP_LOG", c)
        self.assertEqual(set(re.findall(r'MC_HOST_\w+ "([^"]+)', c)) , {"/jmap/api/", "/jmap/upload/%s/", "%s"})
        self.assertIn(".disable_auto_redirect = true", c)
        self.assertIn(".crt_bundle_attach = esp_crt_bundle_attach", c)

    def test_flash_only_from_the_main_loop(self):
        c = code("mailcal.c")
        rest = c.replace(func(c, "static void flash_tick("), "").replace(func(c, "void mailcal_init("), "")
        self.assertNotIn("nvs_", rest)


if __name__ == "__main__":
    unittest.main()
