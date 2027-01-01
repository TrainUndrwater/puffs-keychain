"""Live voice, offline: a stand-in for OpenAI over real TLS, the real WebSocket client and the Mac page's server."""
import base64
import hashlib
import http.client
import json
import types
import ssl
import socket
import struct
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest.mock import patch
HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
import puffs_budget  # noqa: E402
import puffs_live as live  # noqa: E402
import puffs_live_mac as mac  # noqa: E402

QUIET = lambda *a: None  # noqa: E731


def cert(folder: Path):
    import datetime
    from cryptography import x509
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec
    k, name = ec.generate_private_key(ec.SECP256R1()), x509.Name([x509.NameAttribute(x509.NameOID.COMMON_NAME, "localhost")])
    now = datetime.datetime.now(datetime.timezone.utc)
    c = (x509.CertificateBuilder().subject_name(name).issuer_name(name).public_key(k.public_key()).serial_number(1)
         .not_valid_before(now - datetime.timedelta(days=1)).not_valid_after(now + datetime.timedelta(days=1))
         .add_extension(x509.SubjectAlternativeName([x509.DNSName("localhost")]), False).sign(k, hashes.SHA256()))
    p = folder / "c.pem"
    p.write_bytes(c.public_bytes(serialization.Encoding.PEM) + k.private_bytes(
        serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
    return p


class OpenAI:
    """One connection's worth of GPT-Live. Everything the client sends lands in .got."""

    def __init__(self, pem, status="101 Switching Protocols"):
        self.got, self.head, self.status = [], "", status
        self.ready = threading.Event()
        self.lis = socket.create_server(("127.0.0.1", 0))
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(pem)
        self.ctx, self.pem = ctx, pem
        threading.Thread(target=self.run, daemon=True).start()

    def connect(self):
        ctx = ssl.create_default_context(cafile=str(self.pem))
        raw = socket.create_connection(self.lis.getsockname(), timeout=5)
        return live.WebSocket.handshake(ctx.wrap_socket(raw, server_hostname="localhost"), "localhost", live.PATH,
                                        {"Authorization": "Bearer sk-test"})

    def run(self):
        try:
            s = self.ctx.wrap_socket(self.lis.accept()[0], server_side=True)
            s.settimeout(30)
            self.s, buf = s, b""
            while b"\r\n\r\n" not in buf:
                buf += s.recv(4096)
            self.head = buf.decode()
            nonce = self.head.split("Sec-WebSocket-Key: ")[1].split("\r\n")[0]
            acc = base64.b64encode(hashlib.sha1((nonce + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode()
            s.sendall(f"HTTP/1.1 {self.status}\r\nSec-WebSocket-Accept: {acc}\r\n\r\n".encode())
            f = s.makefile("rb")
            while True:
                a, b = f.read(2)
                assert b & 0x80, "a client must mask"
                n = b & 0x7F
                n = int.from_bytes(f.read(2), "big") if n == 126 else int.from_bytes(f.read(8), "big") if n == 127 else n
                m, d = f.read(4), f.read(n)
                d = bytes(x ^ m[i % 4] for i, x in enumerate(d))
                if a & 15 != 1:
                    self.got.append({"type": "op", "op": a & 15, "data": d})
                    continue
                ev = json.loads(d)
                self.got.append(ev)
                if ev["type"] == "session.start":
                    self.send({"type": "session.started", "session": {"id": "s"}})
                    self.ready.set()
                if ev["type"] == "session.close":
                    self.send({"type": "session.closed", "usage": {"seconds": 12}, "reason": "close_requested"})
        except Exception:
            pass

    def raw(self, op, d, fin=True):
        n = len(d)
        self.s.sendall(bytes([op | (0x80 if fin else 0)]) + (bytes([n]) if n < 126 else b"\x7e" + struct.pack(">H", n)
                                                             if n < 65536 else b"\x7f" + struct.pack(">Q", n)) + d)

    def send(self, obj):
        self.raw(1, json.dumps(obj).encode())

    def of(self, kind):
        return [e for e in list(self.got) if e["type"] == kind]


def until(ok, seconds=5):
    end = time.monotonic() + seconds
    while not ok():
        if time.monotonic() > end:
            raise AssertionError("timed out")
        time.sleep(0.01)


class Base(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.dir = Path(t.name)
        p = patch.object(live, "VOICE_FILE", self.dir / "voice.json")   # never the owner's own choice
        p.start()
        self.addCleanup(p.stop)
        self.ai = OpenAI(cert(self.dir))
        self.ledger = puffs_budget.Daily(path=self.dir / "use.json", log=QUIET, monthly_usd=15)
        self.audio, self.text, self.states, self.asked = [], [], [], []
        self.answer = lambda talk: ("Sunny.", 0.02)

    def session(self, **kw):
        kw.setdefault("voice", live.voice())
        def lookup(talk):
            self.asked.append(talk)
            return self.answer(talk)
        s = live.LiveSession("sk-test", self.ledger, lookup, kw.pop("a", self.audio.append),
                             kw.pop("t", lambda w, t: self.text.append((w, t))),
                             kw.pop("s", lambda st, d="": self.states.append((st, d))), connect=self.ai.connect, log=QUIET, voice=kw["voice"])
        self.addCleanup(lambda: s.ws and (s.ws.close(), s.done.wait(5)))   # done: its last cost is written
        return s

    def live(self):
        s = self.session()
        s.start()
        until(lambda: s.started)
        return s


class Conversation(Base):
    def test_starts_with_the_macs_own_backend_and_nothing_stored(self):
        self.live()
        self.assertIn("Authorization: Bearer sk-test", self.ai.head)
        c = self.ai.of("session.start")[0]["session"]
        self.assertEqual((c["model"], c["delegation"], c["store"], c["audio"]["format"]),
                         ("gpt-live-1.2", {"type": "client"}, False, {"type": "audio/pcm", "rate": 16000}))

    def test_hears_and_speaks_at_the_same_time(self):
        s = self.live()
        pcm = bytes(range(256)) * 5
        going = threading.Thread(target=lambda: [s.hear(pcm) for _ in range(300)])
        going.start()
        for _ in range(300):
            self.ai.send({"type": "session.output_audio.delta", "delta": base64.b64encode(pcm).decode()})
        going.join(10)
        until(lambda: len(self.audio) == 300 and len(self.ai.of("session.input_audio.append")) == 300)
        self.assertEqual(set(self.audio), {pcm})
        self.assertEqual({e["audio"] for e in self.ai.of("session.input_audio.append")}, {base64.b64encode(pcm).decode()})

    def test_a_quiet_line_never_holds_up_the_microphone(self):
        s = self.live()
        time.sleep(0.3)       # the reader is now waiting, with nothing coming
        t = time.monotonic()
        s.hear(b"\0\0" * 640)
        until(lambda: self.ai.of("session.input_audio.append"), 2)
        self.assertLess(time.monotonic() - t, 1)

    def test_a_question_goes_to_the_backend_and_comes_back_to_be_said(self):
        self.live()
        for w, d in (("input", "What's the "), ("input", "weather?"), ("output", "Let me look.")):
            self.ai.send({"type": f"session.{w}_transcript.delta", "delta": d})
        self.ai.send({"type": "session.delegation.created", "delegation": {"id": "item_1", "target": "client"}})
        until(lambda: self.ai.of("session.commentary.append"))
        e = self.ai.of("session.commentary.append")[0]
        self.assertEqual((e["delegation_id"], e["content"]), ("item_1", "Sunny."))
        self.assertEqual(self.asked, ["Person: What's the weather?\nPuffs: Let me look."])
        self.assertAlmostEqual(self.ledger.spent(), 0.02)

    def test_a_failed_or_long_lookup(self):
        self.answer = lambda talk: 1 / 0
        self.live()
        self.ai.send({"type": "session.delegation.created", "delegation": {"id": "a"}})
        until(lambda: len(self.ai.of("session.commentary.append")) == 1)
        self.assertIn("didn't work", self.ai.of("session.commentary.append")[0]["content"])
        self.answer = lambda talk: ("x" * 9000, 0)
        self.ai.send({"type": "session.delegation.created", "delegation": {"id": "b"}})
        until(lambda: len(self.ai.of("session.commentary.append")) == 2)
        self.assertLessEqual(len(self.ai.of("session.commentary.append")[1]["content"]), 1400)

    def test_one_delegation_runs_once_and_hears_the_last_words(self):
        self.live()
        self.ai.send({"type": "session.input_transcript.delta", "delta": "Add milk to"})
        for _ in range(3):
            self.ai.send({"type": "session.delegation.created", "delegation": {"id": "same"}})
        self.ai.send({"type": "session.input_transcript.delta", "delta": " the list."})
        until(lambda: self.ai.of("session.commentary.append"))
        time.sleep(0.4)
        self.assertEqual(self.asked, ["Person: Add milk to the list."])

    def test_split_messages_and_pings(self):
        self.live()
        whole = json.dumps({"type": "session.input_transcript.delta", "delta": "hello"}).encode()
        self.ai.raw(1, whole[:9], fin=False)
        self.ai.raw(9, b"hi")
        self.ai.raw(0, whole[9:])
        until(lambda: self.text == [("you", "hello")])
        until(lambda: any(e.get("op") == 10 and e["data"] == b"hi" for e in list(self.ai.got)))


class Refused(Base):
    def test_the_page_says_why_openai_refused_and_never_shows_a_key(self):
        """21 Dec: "OpenAI couldn't start the conversation" gave them nothing to act on."""
        send = self.ai.send
        self.ai.send = lambda o: send({"type": "error", "error": {"code": "credit_balance_exhausted", "message": "x"}}
                                      if o["type"] == "session.started" else o)
        s = self.session()
        s.start()
        self.assertTrue(s.done.wait(5))
        self.assertIn("no API credit", self.states[-1][1])
        self.assertIn("credit_balance_exhausted", self.states[-1][1])
        self.assertEqual(self.ledger.spent(), 0)
        other = live.why({"type": "invalid_request_error", "message": "Bad key sk-proj-abc123 here."})
        self.assertEqual(other, "OpenAI couldn't start: Bad key [key] here (invalid_request_error).")


class Money(Base):
    def test_seconds_are_a_running_total(self):
        s = self.live()
        for n in (3, 6, 6):
            self.ai.send({"type": "session.usage.updated", "usage": {"seconds": n}})
        s.stop()
        self.assertTrue(s.done.wait(5))
        self.assertAlmostEqual(self.ledger.spent(), 12 * 0.05 / 60)
        self.assertEqual(self.states[-1], ("ended", ""))

    def test_the_monthly_limit(self):
        self.ledger.spend(14.9995)
        s = self.live()
        self.ai.send({"type": "session.usage.updated", "usage": {"seconds": 9}})
        self.assertTrue(s.done.wait(5))
        self.assertIn("limit", self.states[-1][1])
        with self.assertRaises(live.LiveError):
            self.session().start()

    def test_the_limit_holds_when_openais_count_is_late(self):
        self.ledger.spend(15 - 0.4 * live.USD_PER_SECOND)
        s = self.live()                       # no usage event at all
        self.assertTrue(s.done.wait(5))
        self.assertIn("limit", self.states[-1][1])

    def test_no_lookup_starts_without_room_for_it(self):
        self.ledger.spend(15 - 0.05)
        self.live()
        self.ai.send({"type": "session.delegation.created", "delegation": {"id": "d"}})
        until(lambda: self.ai.of("session.commentary.append"))
        self.assertIn("limit", self.ai.of("session.commentary.append")[0]["content"])
        self.assertEqual(self.asked, [])

    def test_a_dropped_line_is_still_counted(self):
        s = self.live()
        time.sleep(0.2)
        self.ai.s.shutdown(socket.SHUT_RDWR)
        self.assertTrue(s.done.wait(5))
        self.assertGreater(self.ledger.spent(), 0)
        self.assertIn("dropped", self.states[-1][1])

    def test_quiet_and_long_conversations_end(self):
        for name in ("QUIET_SECONDS", "MAX_SECONDS"):
            self.ai = OpenAI(self.dir / "c.pem")
            with patch.object(live, name, 0.2):
                s = self.live()
                self.assertTrue(s.done.wait(5), name)

    def test_a_refused_key_says_so_without_showing_it(self):
        self.ai = OpenAI(self.dir / "c.pem", status="401 Unauthorized")
        with self.assertRaises(live.LiveError) as e:
            self.session().start()
        self.assertEqual(str(e.exception), "OpenAI didn't accept the key.")


class Direct(Base):
    """The sound goes straight to OpenAI; the Mac starts the call, joins it, and can always end it."""

    def call(self, **kw):
        self.made, self.dropped, self.tries = [], [], 0

        def create(body):
            self.made.append(body)
            return {"session": {"id": "live_1"}, "transport": {"type": "webrtc", "sdp": "v=0 answer"}}
        s = live.DirectSession("sk-test", self.ledger, lambda talk: self.asked.append(talk) or ("Sunny.", 0.02),
                               lambda w, t: self.text.append((w, t)), lambda st, d="": self.states.append((st, d)),
                               voice="gleam", create=kw.get("create", create),
                               attach=kw.get("attach", lambda sid: self.ai.connect()),
                               hang_up=self.dropped.append, log=QUIET)
        self.addCleanup(lambda: s.ws and (s.ws.close(), s.done.wait(5)))
        return s

    def started(self):
        s = self.call()
        self.answer_sdp = s.start("v=0 offer")
        until(lambda: self.ai.head)
        time.sleep(0.05)
        self.ai.send({"type": "session.started", "event_id": "e1", "session": {"id": "live_1"}})
        until(lambda: s.started)
        return s

    def test_the_call_is_made_and_joined(self):
        s = self.started()
        self.assertEqual(self.answer_sdp, "v=0 answer")
        self.assertEqual(self.made[0]["transport"], {"type": "webrtc", "sdp": "v=0 offer"})
        self.assertEqual(self.made[0]["session"]["audio"], {"output": {"voice": "gleam"}})   # WebRTC picks the format
        self.assertFalse(self.made[0]["session"]["store"])
        self.assertAlmostEqual(self.ledger.spent(), 15 * live.USD_PER_SECOND, 4)
        self.assertEqual(self.ai.of("session.start"), [])                       # the call itself started it
        s.stop()
        self.assertTrue(s.done.wait(5))
        self.assertEqual(self.dropped, [])
        self.assertAlmostEqual(self.ledger.spent(), 15 * live.USD_PER_SECOND, 4)   # 12 s used: inside the first 15

    def test_a_replayed_event_runs_once(self):
        self.started()
        for _ in range(2):
            self.ai.send({"type": "session.input_transcript.delta", "event_id": "e2", "delta": "Weather?"})
            self.ai.send({"type": "session.delegation.created", "event_id": "e3", "delegation": {"id": "d"}})
        until(lambda: self.ai.of("session.commentary.append"))
        self.assertEqual((self.asked, self.text), (["Person: Weather?"], [("you", "Weather?")]))

    def test_a_call_the_mac_cannot_watch_is_hung_up(self):
        def attach(sid):
            self.tries += 1
            raise live.LiveError("no")
        with patch.object(live.time, "sleep"):
            with self.assertRaisesRegex(live.LiveError, "couldn't join"):
                self.call(attach=attach).start("v=0")
        self.assertEqual((self.dropped, self.tries), (["live_1"], 4))
        s = self.started()
        self.dropped.clear()
        self.ai.s.shutdown(socket.SHUT_RDWR)                                    # and one it stops being able to watch
        self.assertTrue(s.done.wait(5))
        self.assertEqual(self.dropped, ["live_1"])

    def test_openais_reason_and_the_limit(self):
        import io
        import urllib.error

        def refuse(body):
            raise urllib.error.HTTPError("u", 402, "x", {}, io.BytesIO(b'{"error": {"code": "credit_balance_exhausted"}}'))
        with self.assertRaisesRegex(live.LiveError, "no API credit"):
            self.call(create=refuse).start("v=0")
        self.ledger.spend(14.999)
        with self.assertRaisesRegex(live.LiveError, "limit"):
            self.call().start("v=0")
        self.assertEqual(self.made, [])


class Private(unittest.TestCase):
    """What the thinking model may use, and so what can reach OpenAI. The same rules for GPT and Claude."""

    def ask(self, cfg, *replies, brain="gpt", tools=True):
        cfg = {"voice_personal": True, **cfg}
        import types
        ns = types.SimpleNamespace
        live._Turn.saved.clear()
        sent, ran, left = [], [], list(replies) + [["Done."]]
        have = ("list_add", "list_read", "vault_search", "calendar", "mail_read", "vault_update", "web_search")
        t = ns(definitions=lambda: [{"name": n, "description": "", "input_schema": {}} for n in have],
               lists_for_brain=lambda: "LISTS", memories=lambda: ["MEMORY"], context=lambda: "ALERTS",
               run=lambda n, a: ran.append(n) or ("ok", False)) if tools else None

        def post(key, body):
            sent.append(json.loads(json.dumps(body)))
            out = [{"type": "web_search_call"} if x == "web" else
                   {"type": "message", "content": [{"type": "output_text", "text": x}]} if x == "Done." else
                   {"type": "function_call", "name": x, "arguments": "{}", "call_id": "c_" + x} for x in left.pop(0)]
            return {"status": "completed", "output": out, "usage": {"input_tokens": 1000, "output_tokens": 100,
                                             "input_tokens_details": {"cached_tokens": 500}}}

        def create(**kw):
            sent.append(json.loads(json.dumps(kw, default=str)))
            c = [ns(type="web_search_tool_result") if x == "web" else ns(type="text", text=x) if x == "Done." else
                 ns(type="tool_use", name=x, id="t", input={}) for x in left.pop(0)]
            return ns(content=c, stop_reason="end_turn", usage={"input_tokens": 1000, "output_tokens": 100})
        fake = ns(Anthropic=lambda **k: ns(messages=ns(create=create)))     # preflash's python has no anthropic
        with patch.dict(sys.modules, {"anthropic": fake}):
            f = live.gpt_lookup(cfg, "sk-test", tools=t, post=post) if brain == "gpt" else live.claude_lookup(cfg, tools=t)
            said, usd = f("Person: hi")
        return said, usd, sent, ran, [x.get("name") or x["type"] for x in sent[0]["tools"]]

    def both(self, *a, **k):
        for brain in ("gpt", "claude"):
            with self.subTest(brain):
                yield self.ask(*a, brain=brain, **k)

    def test_notes_and_lists_but_no_mail_or_calendar_without_the_owners_yes(self):
        for said, _, sent, ran, names in self.both({"location": {"city": "X", "street": "Hidden St"}},
                                                   ["calendar", "mail_read", "vault_search", "list_add"]):
            self.assertEqual((said, names), ("Done.", ["list_add", "list_read", "vault_search", "vault_update", "find_about", "web_search"]))
            self.assertEqual(ran, ["vault_search", "list_add"])
            self.assertIn("LISTS", json.dumps(sent))
            for hidden in ("ALERTS", "Hidden St"):    # alerts hold mail; a street isn't needed
                self.assertNotIn(hidden, json.dumps(sent))

    def test_mail_and_calendar_after_the_yes_and_no_rewriting_an_unread_note(self):
        for *_, ran, names in self.both({"voice_private": True}, ["calendar", "vault_update"]):
            self.assertEqual(ran, ["calendar"])
            self.assertTrue({"calendar", "mail_read"} <= set(names))

    def test_nothing_is_saved_after_reading_mail_or_the_web(self):
        for *_, ran, _n in self.both({"voice_private": True}, ["mail_read"], ["list_add"]):
            self.assertEqual(ran, ["mail_read"])
        for step in (["web", "list_add"], ["list_add", "web"]):     # whichever comes first in the same step
            for *_, ran, _n in self.both({}, step):
                self.assertEqual(ran, [])

    def find(self, cfg, slow=()):
        ran = []

        def run(n, a):
            ran.append((n, a))
            if n in slow:
                time.sleep(0.5)
            if n == "calendar":
                return "Tue 9:00 Dentist\nSat 18:00 Dinner at Robin's", False
            if n == "contacts":
                return "Robin Example; address 12 Elm Road", False
            return f"{n} found Robin, 12 Elm Road", False
        t = type("T", (), {"definitions": lambda s: [{"name": n, "description": "", "input_schema": {}}
                                                     for n in ("vault_search", "mail_search", "calendar", "list_add")],
                           "lists_for_brain": lambda s: "", "memories": lambda s: [], "run": lambda s, n, a: run(n, a)})()
        turn = live._Turn(cfg, t, lambda: "", "x")
        return turn, ran

    def test_one_search_of_notes_mail_and_calendar_for_a_person(self):
        """21 Dec: an address question searched only the notes."""
        turn, ran = self.find({"voice_personal": True, "voice_private": True})
        self.assertIn("find_about", [d["name"] for d in turn.defs])
        said, bad = turn.run("find_about", {"query": "Robin address"})
        self.assertFalse(bad)
        self.assertEqual({n for n, _ in ran}, {"vault_search", "mail_search", "calendar", "contacts"})
        self.assertIn("From contacts:\nRobin Example; address 12 Elm Road", said)
        for part in ("From notes:\nvault_search found", "From mail:\nmail_search found", "From calendar:\nSat 18:00"):
            self.assertIn(part, said)
        self.assertNotIn("Dentist", said)                    # only the events about it
        self.assertEqual(turn.run("list_add", {})[0][:9], "Not saved")   # mail was read: nothing is saved after
        self.assertIn("find_about first", live.LOOKUP)

    def test_a_question_about_the_day_reads_the_calendar_alone(self):
        """Practice, 31 Dec: a year of mail was searched for a question about the afternoon, 14.8 s."""
        for query in ("this afternoon", "today's schedule", "post a parcel today", "calendar tomorrow"):
            turn, ran = self.find({"voice_personal": True, "voice_private": True})
            said, bad = turn.run("find_about", {"query": query})
            self.assertFalse(bad)
            self.assertEqual(ran, [("calendar", {"days": 2})], query)
            self.assertIn("Dentist", said)                   # whole, not only the lines with the words in them
            self.assertEqual(turn.run("list_add", {})[0][:9], "Not saved")
        for query, n in (("Robin email today", 4), ("Robin's birthday", 4), ("note about this morning", 3)):
            turn, ran = self.find({"voice_personal": True, "voice_private": True})
            turn.run("find_about", {"query": query})
            self.assertEqual(len(ran), n, query)
        turn, ran = self.find({"voice_personal": True})      # no yes for the calendar: never read
        turn.run("find_about", {"query": "this afternoon"})
        self.assertEqual([n for n, _ in ran], ["vault_search"])

    def test_the_search_is_a_week_each_way_and_contacts_only_for_details(self):
        """31 Dec: no thorough search needed, last week's email at most."""
        import datetime
        turn, ran = self.find({"voice_personal": True, "voice_private": True})
        today = datetime.date.today()
        days = {today - datetime.timedelta(days=d) for d in (0, 3, 9)}
        turn.tools.__class__.past = types.SimpleNamespace(get=lambda wait: {"lunch with robin": {"days": days, "area": ""},
                                                                          "choir": {"days": days, "area": ""}})
        said, _ = turn.run("find_about", {"query": "Robin"})
        self.assertEqual({n: a.get("days") for n, a in ran}, {"vault_search": None, "mail_search": 7, "calendar": 8})
        self.assertEqual(said.count("(past)"), 1)            # three days ago: not today, not nine days ago, not choir
        self.assertIn(f"{today - datetime.timedelta(days=3)} (past) lunch with robin", said)
        turn, ran = self.find({"voice_personal": True, "voice_private": True})
        turn.talk = "Person: what's Robin's phone number"    # the word is in what they said, not in the search
        turn.run("find_about", {"query": "Robin"})
        self.assertIn("contacts", [n for n, _ in ran])
        self.assertLessEqual(live.FIND_WAIT_S, 5)
        self.assertIn("never find_about. If it finds nothing", live.LOOKUP)

    def search(self, query, cfg=None, **says):
        turn, _ = self.find({"voice_personal": True, "voice_private": True})
        says = {"vault_search": ("Nothing found.", False), "mail_search": ("No mail found.", False), "calendar": ("No events.", False),
                "contacts": ("No one by that name in Contacts.", False), **says}
        turn.tools = type("T", (), {"cfg": cfg or {}, "run": lambda s, n, a: says[n]})()
        return turn.run("find_about", {"query": query})[0]

    def test_a_place_left_out_is_named_when_nothing_was_found(self):
        said = self.search("plumber", mail_search=("mail is down", True))
        self.assertIn("Couldn't be checked: mail. Your answer must say so", said)
        said = self.search("plumber", mail_search=("No mail found. (home: couldn't read mail (OSError))", False))   # one account
        self.assertIn("Couldn't be checked: mail.", said)
        said = self.search("plumber", mail_search=("mail is down", True), vault_search=('[{"path": "Plumber.md"}]', False))
        self.assertNotIn("Couldn't be checked", said)
        self.assertNotIn("Couldn't be checked", self.search("plumber"))

    def test_nothing_within_the_week_is_never_nothing_at_all(self):
        for query in ("last plumber visit", "next dentist"):
            said = self.search(query)
            self.assertIn("never say there is none", said)
            self.assertIn("mail_search and more days (up to 365)", said)
            self.assertIn("can't be read further than 7 days ahead: say so", said)
        self.assertIn("calendar, days 31", self.search("next dentist", cfg={"calendar_days": 31}))
        self.assertNotIn("never say there is none", self.search("plumber", vault_search=('[{"path": "Plumber.md"}]', False)))

    def test_a_person_in_todays_calendar_brings_what_is_noticed_and_the_place(self):
        import datetime
        import puffs_ahead
        import puffs_notice
        turn, _ = self.find({"voice_personal": True, "voice_private": True})
        today = datetime.date.today()
        fact = puffs_notice.HEAD + '\n"Choir with Robin": today is the last one.'
        rows = f"{today:%a %Y-%m-%d} all day Choir with Robin\n{today:%a %Y-%m-%d} all day Dentist{fact}"
        was, read = turn.tools.run, []
        turn.tools = type("T", (), {"run": lambda s, n, a: (rows, False) if n == "calendar" else was(n, a)})()
        turn.ahead = type("A", (), {"tell": lambda s, text: read.append(text) or puffs_ahead.STARTED})()
        said, _ = turn.run("find_about", {"query": "Robin"})
        self.assertIn(fact, said)
        self.assertNotIn("Dentist", said)
        self.assertEqual(read, [rows])
        self.assertTrue(said.endswith(puffs_ahead.STARTED))
        said, _ = turn.run("find_about", {"query": "Alex"})  # nothing of today's is about them
        self.assertNotIn("Worth noticing", said)
        self.assertEqual(len(read), 1)

    def test_without_the_yes_for_mail_it_searches_the_notes_only(self):
        turn, ran = self.find({"voice_personal": True})
        said, _ = turn.run("find_about", {"query": "Robin"})
        self.assertEqual([n for n, _ in ran], ["vault_search"])
        self.assertNotIn("From mail", said)
        self.assertEqual(turn.run("find_about", {"query": " "})[1], True)
        self.assertNotIn("find_about", [d["name"] for d in live._Turn({}, None, lambda: "", "x").defs])

    def test_a_slow_place_is_left_out(self):
        with patch.object(live, "FIND_WAIT_S", 0.2):
            turn, _ = self.find({"voice_personal": True, "voice_private": True}, slow={"mail_search"})
            said, _ = turn.run("find_about", {"query": "Robin"})
        self.assertIn("From mail (failed):\ntook too long", said)
        self.assertIn("From notes:\nvault_search found", said)

    def test_half_an_answer_never_acts(self):
        ran = []
        t = type("T", (), {"definitions": lambda s: [{"name": "list_add", "description": "", "input_schema": {}}],
                           "lists_for_brain": lambda s: "", "memories": lambda s: [],
                           "run": lambda s, n, a: ran.append(n) or ("ok", False)})()
        call = {"type": "function_call", "name": "list_add", "arguments": "{}", "call_id": "c"}
        f = live.gpt_lookup({}, "k", tools=t, post=lambda k, b: {"status": "incomplete", "output": [call]})
        self.assertIn("nothing was changed", f("x")[0])
        self.assertEqual(ran, [])
        rounds = [{"status": "completed", "output": [call]}, {"output": []}]      # no status: not trusted either
        live._Turn.saved.clear()
        self.assertIn("already saved", live.gpt_lookup({}, "k", tools=t, post=lambda k, b: rounds.pop(0))("x")[0])
        ran.clear()
        left = [[{**call, "arguments": "[1]"}], []]
        f = live.gpt_lookup({}, "k", tools=t, post=lambda k, b: {"status": "completed", "output": left.pop(0)})
        f("x")
        self.assertEqual(ran, [])

    def test_a_failed_later_round_is_still_paid_for(self):
        replies = [{"status": "completed", "usage": {"input_tokens": 1000}, "output": [
            {"type": "reasoning", "encrypted_content": "opaque"},
            {"type": "function_call", "name": "vault_search", "arguments": "{}", "call_id": "c"}]}]
        sent = []

        def post(key, body):
            sent.append(json.loads(json.dumps(body)))
            if not replies:
                raise OSError
            return replies.pop(0)
        said, usd = live.gpt_lookup({}, "k", post=post)("x")
        self.assertIn("nothing was changed", said)
        self.assertGreater(usd, 0)
        self.assertEqual(sent[1]["input"][1], {"type": "reasoning", "encrypted_content": "opaque"})   # handed back as is

    def test_the_same_thing_is_never_added_twice_at_once(self):
        for *_, ran, _n in self.both({}, ["list_add"], ["list_add"]):
            self.assertEqual(ran, ["list_add"])

    def test_gpt_gets_its_own_steps_back_and_nothing_is_stored(self):
        said, usd, sent, _, _n = self.ask({}, ["list_read"])
        self.assertEqual([i.get("type") for i in sent[1]["input"]], [None, "function_call", "function_call_output"])
        self.assertEqual(sent[1]["input"][2]["call_id"], "c_list_read")
        self.assertFalse(any(b["store"] for b in sent))
        self.assertAlmostEqual(usd, 2 * (500 * 2 + 500 * 0.10 + 100 * 10) / 1e6)

    def test_gpt_is_the_default_and_it_never_goes_round_forever(self):
        self.assertIn("gpt_lookup", live.lookup_for({}, "k").__qualname__)
        self.assertIn("claude_lookup", live.lookup_for({"voice_brain": "claude"}, "k").__qualname__)
        for said, _, sent, _r, _n in self.both({}, *[["list_read"]] * 20):
            self.assertEqual((said, len(sent)), ("That took too many steps, so I stopped.", live.ROUNDS))

    def test_the_obsidian_vault_is_read_only_and_added_once(self):
        cfg = live.notes_config(live.notes_config({}))
        self.assertEqual([v["name"] for v in cfg["read_vaults"]], ["Obsidian"])


class Page(Base):
    def setUp(self):
        super().setUp()
        self.server, self.token = mac.serve(lambda a, t, s: self.session(a=a, t=t, s=s))
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)

    def ask(self, method, path, token=None, host=None, body=b"", voice=None):
        c = http.client.HTTPConnection("127.0.0.1", self.server.server_port, timeout=5)
        self.addCleanup(c.close)
        c.putrequest(method, path, skip_host=True)
        c.putheader("Host", host or f"127.0.0.1:{self.server.server_port}")
        c.putheader("Content-Length", str(len(body)))
        if token:
            c.putheader("X-Puffs-Live", token)
        if voice:
            c.putheader("X-Puffs-Voice", voice)
        c.endheaders(body)
        return c.getresponse()

    def test_only_its_own_page_can_start_a_conversation(self):
        self.assertEqual(self.ask("POST", "/start").status, 403)
        self.assertEqual(self.ask("POST", "/start", "wrong").status, 403)
        self.assertEqual(self.ask("POST", "/start", self.token, host="evil.example").status, 403)
        self.assertEqual(self.ask("GET", "/", host="evil.example").status, 404)
        page = self.ask("GET", "/").read().decode()
        self.assertIn(self.token, page)
        self.assertNotIn("sk-test", page)

    def test_the_voice_you_pick_is_used_and_remembered(self):
        self.ask("POST", "/start", self.token, voice="gleam").readline()
        self.assertEqual(self.ai.of("session.start")[0]["session"]["audio"]["output"], {"voice": "gleam"})
        self.assertIn('value="gleam" selected', self.ask("GET", "/").read().decode())
        self.assertEqual(live.voice("halo"), "gleam")     # not one of the picks
        self.assertEqual(list(live.VOICES), ["marin", "gleam", "meridian", "pearl", "cedar"])

    def test_sound_both_ways_and_closing_the_page_ends_it(self):
        r = self.ask("POST", "/start", self.token)
        self.assertEqual(json.loads(r.readline())["s"], "live")
        self.assertEqual(self.ask("POST", "/hear", self.token, body=b"\1\0" * 640).status, 204)
        until(lambda: self.ai.of("session.input_audio.append"))
        self.ai.send({"type": "session.output_audio.delta", "delta": "AQA="})
        self.assertEqual(json.loads(r.readline()), {"a": "AQA="})
        r.close()
        until(lambda: self.ai.of("session.close"), 8)


class DirectPage(Page):
    """The same page and rules, but it posts an offer and gets OpenAI's answer: no sound comes through the Mac."""

    def setUp(self):
        super().setUp()
        import puffs_live_direct
        made = self.made = []

        class Call:
            def __init__(c, t, s):
                c.s, c.offer, c.ended = s, None, False
                made.append(c)

            def start(c, offer):
                c.offer = offer
                c.s("live")
                return "v=0 answer"

            def stop(c):
                c.ended = True
        self.server, self.token = mac.serve(Call, handler=puffs_live_direct.handler)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)

    def test_sound_both_ways_and_closing_the_page_ends_it(self):
        r = self.ask("POST", "/start", self.token, body=b"v=0 offer", voice="meridian")
        got = [json.loads(r.readline()) for _ in range(2)]
        self.assertIn({"sdp": "v=0 answer"}, got)
        self.assertEqual((self.made[0].offer, live.voice()), ("v=0 offer", "meridian"))
        self.assertNotIn("/hear", self.ask("GET", "/").read().decode())      # nothing there sends sound to the Mac
        r.close()
        until(lambda: self.made[0].ended, 8)

    def test_the_voice_you_pick_is_used_and_remembered(self):
        pass                                                                 # above


class NoScreen(unittest.TestCase):
    def test_the_browser_pilot_is_never_offered_draw(self):
        tools = types.SimpleNamespace(definitions=lambda: [{"name": "draw"}, {"name": "music"}], lists_for_brain=lambda: "",
                                      memories=lambda: [], for_call=lambda: "")
        self.assertIn("draw", live._Turn({}, tools, lambda: "", "").allowed)
        t = live._Turn({"no_screen": True}, tools, lambda: "", "")
        self.assertNotIn("draw", t.allowed)
        self.assertEqual([d["name"] for d in t.defs], ["music"])


class SayAgain(unittest.TestCase):
    """Practice, 31 Dec: a request to repeat cut into the answer to words that were heard."""

    def call(self, looking=0, ago=0.0, said=(("you", "x"), ("puffs", "y"))):
        return types.SimpleNamespace(started=1.0, looking=looking, last=time.monotonic() - ago, said=[list(x) for x in said],
                                     done=threading.Event())

    def test_never_while_a_lookup_runs_or_just_after_its_answer(self):
        with patch.object(live, "AGAIN_HOLD_S", 0.2):
            self.assertTrue(live.answered_meanwhile(self.call(looking=1, ago=20)))
            self.assertTrue(live.answered_meanwhile(self.call(ago=0.1, said=[("you", "x")])))
            self.assertTrue(live.answered_meanwhile(self.call(ago=3)))

    def test_still_asked_when_nothing_came_back(self):
        self.assertFalse(live.answered_meanwhile(self.call(ago=8.2)))
        self.assertFalse(live.answered_meanwhile(None))

    def test_the_blank_waits_for_a_pause(self):
        s, t0 = self.call(ago=0.9), time.monotonic()
        self.assertTrue(live.answered_meanwhile(s))
        self.assertGreater(time.monotonic() - t0, 0.4)
        self.assertLess(time.monotonic() - t0, 2)


class OneThoughtOfItsOwn(unittest.TestCase):
    """31 Dec: no "anything else?", but a proactive idea of its own."""

    def test_the_voice_brings_up_one_specific_thought(self):
        for rule in ("on every turn, whatever it's about", "bringing up one specific thought of your own", "a "
                     "quick command (pause, volume, skip)", "name the thing itself",
                     "give one short reason", "with a real breath before its last thought", "one idea in each", "never name one from memory", "hand that to your backend first",
                     "Never a generic \"anything else?\"",
                     "when they say thanks or goodbye, or are settling for bed", "drop it if they pass",
                     "never do, save, send, play or book it until they say yes", "comfort is the whole reply",
                     "Hand over a wish or a plan too", "add none of your own", "never a guess at the answer"):
            self.assertIn(rule, live.STYLE)
        for gone in ("At most one small follow-up", "say a word or two at most", "add nothing to it"):
            self.assertNotIn(gone, live.STYLE)
        solo = live.solo_session()["instructions"]                       # calls with the Mac off: the short rule
        self.assertIn(live.SOLO_THOUGHT, solo)
        self.assertNotIn(live.VOICE_THOUGHT, solo)
        self.assertLess(len(json.dumps(live.solo_session())), live.SOLO_MOST)   # else the keychain can't keep it

    def test_the_backend_answers_a_wish_with_one_place_that_is_open(self):
        for rule in ("may be a wish or a plan, not a question", "Normally end every answer", "never search, or wait, only to add a thought", "say so unprompted", "fit it into a real gap",
                     "Never state a "
                     "drive time or a time to leave that you weren't given",
                     "build on that place: don't search again", "only if they pass on it or want something else",
                     "None after a quick command", "find one real place by web search", "name the thing itself",
                     "give one short reason", "at most 40 words in all, one idea in each", "never every event or time", "Give only a reason you have confirmed", "One suggestion, never a list",
                     "or near home if that has no place", "holiday hours included", "if you can't confirm the hours",
                     "never the home address, anyone's name or an event's details",
                     "never when a child seems to be talking", "You only propose it"):
            self.assertIn(rule, live.LOOKUP)

    def test_the_talk_button_without_a_call_does_the_same(self):
        import puffs_bridge
        self.assertIn(puffs_bridge.THOUGHT_RULE, puffs_bridge.VOICE_STYLE)   # Claude, and GPT by text
        self.assertNotIn("At most one small follow-up", puffs_bridge.VOICE_STYLE)

    def test_what_is_noticed_ends_in_a_suggestion_and_checking_is_never_announced(self):
        """Practice, 31 Dec: the last day was said as a plain item, after a line that only announced the lookup."""
        import puffs_ahead
        import puffs_notice
        for rule in ("never as a plain calendar item", "always with your idea of something fitting to do about it",
                     "then, as its own sentence, what's worth noticing; then your idea", "call calendar, only that and at once, never find_about"):
            self.assertIn(rule, live.LOOKUP)
        self.assertIn("leave out any idea that needs a place", puffs_ahead.STARTED)
        self.assertIn("they haven't decided anything yet, so never talk as if they had", live.VOICE_WAIT)      # "Ooh, fun choice"
        self.assertIn("a question isn't a choice they made", live.SOLO_WAIT)
        self.assertIn("Never suggest an idea that needs a place without naming", live.LOOKUP)
        self.assertIn("end your answer on it", puffs_notice.HEAD)
        solo = live.solo_session()["instructions"]
        for style in (live.STYLE, solo):
            self.assertIn("in its order", style)
            self.assertNotIn("let me find somewhere good", style)
        self.assertIn("Never announce that you're checking", live.STYLE)
        self.assertIn(live.SOLO_WAIT, solo)
        self.assertNotIn(live.VOICE_WAIT, solo)

    def test_the_demo_is_in_neither(self):
        self.assertNotRegex((live.STYLE + live.LOOKUP).lower(), r"new year|last day of")


if __name__ == "__main__":
    unittest.main()


class DictationCounts(unittest.TestCase):   # A question heard, never written down; counts only
    def test_counts_kinds_and_turns_no_words(self):
        import puffs_live
        logs = []
        s = puffs_live.LiveSession.__new__(puffs_live.LiveSession)
        s.kinds, s.you_turns, s.puffs_turns = {}, 0, 0
        s.said, s.turns, s.lock = [], [], __import__("threading").Lock()
        s.last = 0
        s._heard = lambda who, ev: None
        s.on_text = lambda who, words: None
        for ev in ({"type": "session.input_transcript.delta", "delta": "secret words"},
                   {"type": "session.input_transcript.delta", "delta": " more"},
                   {"type": "session.output_transcript.delta", "delta": "reply"},
                   {"type": "session.input_transcript.delta", "delta": "again"}):
            s._event(ev)
        self.assertEqual((s.you_turns, s.puffs_turns), (2, 1))
        self.assertEqual(s.kinds.get("session.input_transcript.delta"), 3)
        src = open(puffs_live.__file__).read()
        self.assertIn('self.log(f"live voice: turns you {self.you_turns}, puffs {self.puffs_turns}; events "', src)
