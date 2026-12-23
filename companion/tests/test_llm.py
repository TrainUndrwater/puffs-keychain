"""The main switch, Claude or GPT (puffs_llm): the same calls, answered by OpenAI. No live calls."""
import base64, io, json, re, sys, tempfile, types, unittest
from pathlib import Path
from unittest.mock import patch
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge
import puffs_budget
import puffs_cameras
import puffs_live
import puffs_llm as llm

QUIET = lambda *_: None  # noqa: E731
YES = {"voice_personal": True, "voice_cameras": True, "voice_private": True}
USE = {"input_tokens": 1000, "output_tokens": 100}


def words(text):
    return {"type": "message", "content": [{"type": "output_text", "text": text}]}


def call(name, **args):
    return {"type": "function_call", "id": "fc", "call_id": "c_" + name, "name": name, "arguments": json.dumps(args)}


def sse(*events):
    return b"".join(b"event: x\ndata: " + json.dumps(e).encode() + b"\n\n" for e in events)


class GPT(unittest.TestCase):
    def setUp(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.dir = Path(d.name)
        self.month = puffs_budget.Daily(path=self.dir / "gpt.json", log=QUIET, monthly_usd=15)
        self.cfg = {**puffs_bridge.BRIDGE_DEFAULTS, **YES, "vault": d.name, "provider": "gpt", "web_searches": 0}
        llm.use(self.cfg, self.month)
        self.addCleanup(llm.use, None)
        self.sent, self.replies = [], []

        def answer(body, timeout):
            self.sent.append(json.loads(json.dumps(body)))
            return io.BytesIO(self.replies.pop(0))
        for p in (patch.object(llm, "_open", answer), patch.object(puffs_live, "key", lambda: "k")):
            p.start()
            self.addCleanup(p.stop)

    def reply(self, *output, status="completed", **more):
        self.replies.append(json.dumps({"status": status, "output": list(output), "usage": USE, **more}).encode())

    def test_which_one_answers(self):
        mod = types.SimpleNamespace(Anthropic=lambda **k: "claude")
        with patch.dict(sys.modules, {"anthropic": mod}):
            self.assertIsInstance(llm.client(), llm.Client)
            self.assertEqual(llm.client(pictures=True), "claude")          # pictures wait for a yes of their own
            self.cfg["gpt_pictures"] = True
            self.assertIsInstance(llm.client(pictures=True), llm.Client)
            self.cfg["provider"] = "claude"
            self.assertEqual(llm.client(), "claude")
            llm.use(None)
            self.assertEqual(llm.client(), "claude")

    def test_gpt_needs_every_yes_and_a_key(self):
        self.assertTrue(llm.ready(self.cfg))
        for k in YES:
            self.assertFalse(llm.ready({**self.cfg, k: False}), k)
        with patch.object(puffs_live, "key", lambda: None):
            self.assertFalse(llm.ready(self.cfg))

    def test_a_tool_round_goes_back_word_for_word(self):
        c, think = llm.client(), {"type": "reasoning", "id": "r", "encrypted_content": "opaque"}
        self.reply(think, call("list_read", list="Shop"))
        msgs = [{"role": "user", "content": "What's on it?"}]
        kw = dict(model="claude-sonnet-5-5", max_tokens=800, system=[{"type": "text", "text": "A"}, {"type": "text", "text": "B"}],
                  tools=[{"name": "list_read", "description": "d", "input_schema": {"type": "object"}},
                         {"type": "web_search_20260318", "name": "web_search", "max_uses": 2}])
        r = c.messages.create(messages=msgs, **kw)
        b = r.content[0]
        self.assertEqual((r.stop_reason, b.type, b.name, b.input), ("tool_use", "tool_use", "list_read", {"list": "Shop"}))
        msgs += [{"role": "assistant", "content": r.content},
                 {"role": "user", "content": [{"type": "tool_result", "tool_use_id": b.id, "content": "Milk", "is_error": True}]}]
        self.reply(words("Milk."))
        r = c.beta.messages.create(messages=msgs, betas=["x"], fallbacks="default", tool_choice={"type": "none"}, **kw)
        self.assertEqual((r.stop_reason, r.content[0].text), ("end_turn", "Milk."))
        one, two = self.sent
        self.assertEqual((one["model"], one["store"], one["instructions"], one["max_tool_calls"]), (llm.SOL, False, "A\nB", 2))
        self.assertEqual([t["type"] for t in one["tools"]], ["function", "web_search"])
        self.assertNotIn("tool_choice", one)
        self.assertEqual(two["tool_choice"], "none")
        self.assertEqual(two["input"][1:], [think, call("list_read", list="Shop"),
                                            {"type": "function_call_output", "call_id": "c_list_read", "output": "This failed: Milk"}])

    def test_the_cost_goes_on_openais_month(self):
        claude = puffs_budget.Daily(path=self.dir / "c.json", log=QUIET, monthly_usd=5)
        with patch.object(puffs_budget, "ACTIVE", claude):
            self.reply(words("Hi"), {"type": "web_search_call"})
            r = llm.client().messages.create(model="claude-haiku-5-5", max_tokens=9, messages=[{"role": "user", "content": "x"}])
            puffs_budget.note(r)
        self.assertAlmostEqual(self.month.spent(), 0.0102, 4)              # 1000 in and 100 out on Luna, and one search
        self.assertEqual(claude.spent(), 0)

    def test_the_month_that_pays_decides(self):
        claude = puffs_budget.Daily(path=self.dir / "c.json", log=QUIET, monthly_usd=5)
        claude.spend(5)
        self.assertTrue(claude.take("asks"))                 # Claude's money is gone, but GPT answers
        self.month.spend(15)
        self.assertFalse(claude.take("asks"))
        with self.assertRaises(llm.OutOfMoney):
            llm.client().messages.create(model="x", max_tokens=9, messages=[])
        self.assertEqual(self.sent, [])

    def test_half_an_answer_never_acts(self):
        self.reply(words("Well"), call("list_add", x=1), status="incomplete", incomplete_details={"reason": "max_output_tokens"})
        r = llm.client().messages.create(model="x", max_tokens=9, messages=[])
        self.assertEqual((r.stop_reason, [b.type for b in r.content]), ("max_tokens", ["text"]))
        self.reply({"type": "message", "content": [{"type": "refusal", "refusal": "no"}]})
        self.assertEqual(llm.client().messages.create(model="x", max_tokens=9, messages=[]).stop_reason, "refusal")
        self.reply(status="failed")
        with self.assertRaises(llm.GPTError):
            llm.client().messages.create(model="x", max_tokens=9, messages=[])

    def test_camera_words_and_pictures(self):
        self.cfg["gpt_pictures"] = True
        self.reply(words('{"kind": "visitor"}'))
        pic = {"type": "image", "source": {"type": "base64", "media_type": "image/jpeg", "data": "QUJD"}}
        got = puffs_cameras._ask_json(model="claude-haiku-5-5", max_tokens=300, system="S",
                                      messages=[{"role": "user", "content": [pic, {"type": "text", "text": "Camera"}]}])
        self.assertEqual(got, {"kind": "visitor"})
        s = self.sent[0]
        self.assertEqual((s["model"], s["reasoning"]["effort"], s["max_output_tokens"]), (llm.LUNA, "none", 300))
        self.assertEqual(s["input"][0]["content"][0], {"type": "input_image", "image_url": "data:image/jpeg;base64,QUJD"})

    def test_what_you_taught_puffs_reaches_gpts_camera_summary(self):
        """Tell Puffs (owner, 21 Dec 11:23 AM): the same notes and example pictures as Claude gets."""
        self.cfg["gpt_pictures"] = True
        for n in ("clip.jpg", "example.jpg"):
            (self.dir / n).write_bytes(n.encode())
        notes = puffs_cameras.Notes(self.dir / "camera-notes.json")
        notes.pics.mkdir()
        (notes.pics / "n1.jpg").write_bytes(b"example")
        notes.items = [{"id": "n1", "label": "gardener", "note": "green van on Tuesdays", "pic": "n1.jpg", "skip": True}]
        self.reply(words('{"line": "The gardener is here", "kind": "visitor", "known": "gardener"}'))
        got = puffs_cameras.describe([self.dir / "clip.jpg"], self.cfg, "Driveway", ["person"], notes.for_claude(), ["Sam"])
        self.assertEqual((got["line"], got["known"]), ("The gardener is here", "gardener"))
        said = self.sent[0]["input"][0]["content"]
        self.assertEqual([c["type"] for c in said], ["input_text", "input_text", "input_image", "input_text", "input_image", "input_text"])
        self.assertEqual(said[1]["text"], "gardener: green van on Tuesdays (don't alert about it)")
        self.assertIn(base64.b64encode(b"example").decode(), said[2]["image_url"])
        self.assertIn(base64.b64encode(b"clip.jpg").decode(), said[4]["image_url"])
        self.assertIn("Recognised on the Mac: Sam", said[5]["text"])

    def test_a_spoken_ask_with_a_tool_through_the_real_talk_path(self):
        brain, ran = puffs_bridge.Brain(self.cfg), []
        brain.tools = types.SimpleNamespace(
            definitions=lambda: [{"name": "list_read", "description": "", "input_schema": {"type": "object"}}],
            run=lambda n, a: ran.append((n, a)) or ("Milk", False), context=lambda: "", music_said=None)
        c = call("list_read", list="Shop")
        said = json.dumps({"state": "idle", "show": "Milk", "done": True, "tone": "neutral", "say": "You need milk."})
        self.replies = [
            sse({"type": "response.output_item.added", "item": {**c, "arguments": ""}},
                {"type": "response.completed", "response": {"status": "completed", "output": [c], "usage": USE}}),
            sse(*[{"type": "response.output_text.delta", "delta": said[i:i + 7]} for i in range(0, len(said), 7)],
                {"type": "response.completed", "response": {"status": "completed", "output": [words(said)], "usage": USE}})]
        got = list(brain.ask_stream("What's on my list?"))
        self.assertEqual(ran, [("list_read", {"list": "Shop"})])
        self.assertEqual([v for k, v in got if k == "say"], ["You need milk."])
        self.assertEqual([v["show"] for k, v in got if k == "result"], ["Milk"])
        fmt = self.sent[0]["text"]["format"]
        self.assertTrue(fmt["strict"])
        self.assertEqual(list(fmt["schema"]["properties"])[-1], "say")     # speech starts while it is still writing
        self.assertAlmostEqual(self.month.spent(), 0.006)
        self.replies = [sse({"type": "error"})]                            # it breaks: nothing half done is kept
        before = len(brain.history)
        with self.assertRaises(llm.GPTError):
            list(brain.ask_stream("Again?"))
        self.assertEqual(len(brain.history), before)
        self.assertGreater(self.month.spent(), 0.006)                      # and what it cost is still counted

    def test_every_call_goes_through_the_one_door(self):
        here = Path(llm.__file__).parent
        direct = {p.name for p in here.glob("puffs_*.py") if re.search(r"anthropic\.Anthropic\(", p.read_text())}
        self.assertEqual(direct, {"puffs_llm.py", "puffs_live.py", "puffs_sync.py"})    # live voice's own Claude lookup; recordings


if __name__ == "__main__":
    unittest.main()
