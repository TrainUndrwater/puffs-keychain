"""31 Dec: a bridge restart cut a talk. The restart and install tools ask the bridge themselves, in the step that does it."""
import contextlib, io, json, pathlib, signal, sys, tempfile, unittest
from unittest import mock

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import puffs_install, puffs_ota, puffs_talk  # noqa: E402,E401


def h(**t):
    return {"ok": True, "pid": 4242, "talk": t}


OPEN, JUST, LONG = h(open=True, ended_s=500), h(open=False, ended_s=12), h(open=False, ended_s=31)


class NoRestartInTalk(unittest.TestCase):
    def test_when(self):
        for state in (OPEN, JUST, None, {"ok": True, "pid": 1}):        # not known counts as a talk
            self.assertTrue(puffs_talk.refusal(state))
            self.assertIsNone(puffs_talk.refusal(state, hung=True))
        for state in (LONG, h(open=False, ended_s=None), {"talk": None}):
            self.assertIsNone(puffs_talk.refusal(state))

    def test_restart(self):
        for state, hung, stops in ((OPEN, False, 0), (JUST, False, 0), (None, False, 0), (None, True, 0), (LONG, False, 1), (OPEN, True, 1)):
            stop = mock.Mock()
            code = puffs_install.restart(hung, health=lambda: state, stop=stop, say=lambda s: None)
            self.assertEqual((stop.call_count, code), (stops, 0 if stops else 3))
            if stops:
                stop.assert_called_once_with(4242, signal.SIGTERM)

    def test_install(self):
        with tempfile.TemporaryDirectory() as d:
            (pathlib.Path(d) / "puffs.bin").write_bytes(b"x")
            for state, more, gives in ((OPEN, [], 0), (JUST, [], 0), (LONG, [], 1), (OPEN, ["--hung-talk"], 1)):
                calls = []
                with mock.patch.object(puffs_ota, "bridge_call", lambda token, data=None, **k: calls.append(data) or {}), \
                     mock.patch.object(puffs_ota, "image_info", lambda b: {"project": "puffs", "version": "abc", "elf_sha256": ""}), \
                     mock.patch.object(puffs_ota, "lineage_refusal", lambda *a: None), \
                     mock.patch.object(puffs_talk, "health", lambda: state), \
                     mock.patch.object(pathlib.Path, "read_text", lambda self, *a, **k: json.dumps({"token": "t"})), \
                     contextlib.redirect_stdout(io.StringIO()):
                    code = puffs_ota.main(["--build", d, "--no-wait", *more])
                self.assertEqual(len([c for c in calls if c]), gives)
                self.assertEqual(code, 0 if gives else 3)

    def test_a_made_up_talk_is_none(self):
        d = "2026-12-31 "
        real = [d + "13:27:35 +607s live chime: its cushion in 4 ms, then the call", d + "13:27:42 +614s talk: wave 25/s 5.0 s"]
        end = [d + "13:28:11 +643s live end: gaps 0, lost 0 ms"]
        made = [d + "14:13:17 +82s vchat: record screen (from Messages) #t", d + "14:13:27 +92s talk: wave 58/s 5.0 s #t",
                d + "14:36:32 +245s talk: wave 58/s 5.0 s"]      # (a long practice outlives the mark)
        self.assertEqual(puffs_talk.in_log(real + end + made), ("13:27:35", "13:28:11"))
        self.assertEqual(puffs_talk.in_log(made), ("", ""))
        began, ended = puffs_talk.in_log(end + made + [real[0] + " #t"])      # a real one, begun in a test's minute
        self.assertGreater("14:13:28", ended); self.assertEqual(began, "13:27:35")
        nav = (ROOT / "firmware/main/nav.c").read_text()
        test = nav[nav.index("static bool place_talk(int k)"):]
        test = test[:test.index("\n}\n")]
        for real_call in ("live_start(", "live_chat_"):     # no call, so the bridge's /health has none either
            self.assertNotIn(real_call, test)


if __name__ == "__main__":
    unittest.main()
