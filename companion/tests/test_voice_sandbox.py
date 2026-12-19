"""Voice servers start only inside voice.sb (owner 18 Dec: sandbox the voices)."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import puffs_bridge  # noqa: E402

HERE = Path(__file__).resolve().parent.parent


class VoiceSandboxTest(unittest.TestCase):
    def test_profile_denies_home_network_and_programs(self):
        sb = (HERE / "voice.sb").read_text()
        self.assertIn('(deny file-read* file-write* (subpath (param "HOME")))', sb)
        self.assertIn("(deny network-outbound)", sb)
        self.assertIn("(deny process-exec*)", sb)
        self.assertNotIn("file-write* (subpath", sb.split("(deny file-read* file-write*")[1])   # no writable folder in home

    @unittest.skipUnless(sys.platform == "darwin", "macOS sandbox")
    def test_both_voices_start_sandboxed(self):
        for venv, script in ((".venv-tts", "kokoro_server.py"), (".venv-voice", "chatterbox_server.py")):
            argv = puffs_bridge.voice_argv(HERE / venv / "bin" / "python", HERE / script, Path("/tmp/m"))
            self.assertEqual(argv[:3], ["/usr/bin/sandbox-exec", "-f", str(HERE / "voice.sb")])
            self.assertEqual(argv[-1], str(HERE / script))

    def test_bridge_uses_it_for_both(self):
        src = (HERE / "puffs_bridge.py").read_text()
        self.assertIn('voice_argv(py, here / "kokoro_server.py"', src)
        self.assertIn('voice_argv(py, here / "chatterbox_server.py"', src)
        self.assertNotIn('Popen([str(py), "-I"', src)


if __name__ == "__main__":
    unittest.main()
