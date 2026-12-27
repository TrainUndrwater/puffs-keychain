"""Every client event Puffs sends to GPT-Live is on OpenAI's documented list
Source: developers.openai.com
live-conversations guide and the live primary-websocket reference, as read in Dec 2026. A new event name fails here until
it is checked against the docs and added."""
import pathlib, re, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
DOCUMENTED = {
    "session.start", "session.update", "session.close", "session.input_audio.append", "session.input_audio.mute",
    "session.input_audio.unmute", "session.output_audio.fixture.play", "session.instructions.append",
    "session.thinking.append", "session.commentary.append", "decision.create", "decision.item.create",
    "decision.item.delete", "response.item.create", "response.create",
}


class EventNames(unittest.TestCase):
    def sent(self):
        out = {}
        for f in sorted((ROOT / "firmware" / "main").glob("*.[ch]")):
            for m in re.findall(r'\\"type\\":\\"([a-z_]+(?:\.[a-z_]+)+)\\"', f.read_text(errors="ignore")):
                out.setdefault(m, f.name)
        for f in sorted((ROOT / "companion").glob("puffs_*.py")):
            for m in re.findall(r'"type":\s*"([a-z_]+(?:\.[a-z_]+)+)"', f.read_text(errors="ignore")):
                out.setdefault(m, f.name)
        return out

    def test_all_documented(self):
        bad = {k: v for k, v in self.sent().items() if k not in DOCUMENTED}
        self.assertEqual(bad, {}, "client events not on GPT-Live's documented list")

    def test_finds_them(self):
        s = self.sent()
        self.assertIn("session.thinking.append", s)
        self.assertNotIn("conversation.item.create", s)
