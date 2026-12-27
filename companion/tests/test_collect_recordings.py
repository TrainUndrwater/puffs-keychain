"""23 Dec: 3,766 recordings sat on the keychain's card for two weeks (nothing collected them since the separate sync
service stopped running) and made its start-up outlast the freeze check. The bridge now collects them every 10
minutes and warns in its log when they pile up or the keychain restarts after a freeze."""
import sys
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_sync  # noqa: E402

BRIDGE = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()


class Warnings(unittest.TestCase):
    def test_inbox_warning_at_100(self):
        self.assertIsNone(puffs_sync.inbox_warning(99))
        self.assertIsNone(puffs_sync.inbox_warning(None))
        self.assertIn("100 waiting", puffs_sync.inbox_warning(100))
        self.assertIn("500+ waiting", puffs_sync.inbox_warning(500))

    def test_freeze_lines(self):
        log = ("2026-12-23 12:57:13 +61s tick 100%\n"
               "- +8s boot: restarted after a freeze, 20000 ms in 'power' (1 in a row)\n")
        self.assertEqual(len(puffs_sync.freeze_lines(log)), 1)
        self.assertEqual(puffs_sync.freeze_lines("nothing here"), set())


class Collect(unittest.TestCase):
    def cfg(self):
        return {"device": "http://k", "token": "t" * 20, "whisper_bin": "whisper-cli", "model": "/nope"}

    def test_nothing_waiting_does_no_sync(self):
        dev = mock.Mock(); dev.status.return_value = {"files_waiting": 0}
        with mock.patch.object(puffs_sync, "Device", return_value=dev), mock.patch.object(puffs_sync, "sync_once") as so:
            self.assertEqual(puffs_sync.collect_recordings(self.cfg()), 0)
            so.assert_not_called()

    def test_without_whisper_only_copies(self):   # nothing leaves the keychain until it's transcribed
        dev = mock.Mock(); dev.status.return_value = {"files_waiting": 3}
        with mock.patch.object(puffs_sync, "Device", return_value=dev), \
                mock.patch.object(puffs_sync, "sync_once", return_value=3) as so, mock.patch.object(puffs_sync, "log"):
            self.assertEqual(puffs_sync.collect_recordings(self.cfg()), 3)
            self.assertTrue(so.call_args[0][0].get("copy_only"))

    def test_no_device_configured(self):
        self.assertEqual(puffs_sync.collect_recordings({}), 0)

    def test_bridge_waits_for_puffs_not_a_timer(self):   # a push, not a timer
        self.assertIn('threading.Thread(target=recordings, daemon=True, name="recordings").start()', BRIDGE)
        r = BRIDGE[BRIDGE.index("def recordings():"):]
        r = r[:r.index('name="recordings"')]
        self.assertIn("puffs_vnotes.WAKE.wait()\n", r)
        self.assertIn('puffs_sync.collect_recordings({**cfg, "plain": device_text})', r)
        i = BRIDGE.index('puffs_vnotes.waiting((q.get("notes")')
        self.assertGreater(i, BRIDGE.index('return self._reply(401, b"bad token")'))   # only Puffs itself can say so

    def test_a_freeze_restart_is_still_said(self):
        b = BRIDGE[BRIDGE.index("def battery_copy():"):BRIDGE.index('name="battery-log"')]
        self.assertLess(b.index("fetch_battery_log(cfg)"), b.index("new = freezes() - seen"))
        self.assertIn("WARNING keychain:", b)


class OldAlwaysOnClips(unittest.TestCase):
    """Owner, 23 Dec 2:38 PM: "Always on listening clips should be able to be removed"."""
    def test_which(self):
        f = puffs_sync.old_always_on
        self.assertTrue(f("20261210T081500Z_amb.wav"))
        self.assertTrue(f("20261217T235959Z_amb.wav"))
        self.assertFalse(f("20261218T000000Z_amb.wav"))   # after always-on ended: kept
        self.assertFalse(f("20261210T081500Z_note.wav"))   # a note: never
        self.assertFalse(f("boot12-345_amb.wav"))          # no date: kept
        self.assertFalse(f("20261210T081500Z_amb.wav.part"))

    def test_sync_removes_them_and_keeps_the_rest(self):
        dev = mock.Mock()
        dev.status.return_value = {}
        dev.files.return_value = [{"name": "20261210T081500Z_amb.wav", "size": 1},
                                  {"name": "boot3-9_amb.wav", "size": 1}]
        with mock.patch.object(puffs_sync, "log"), mock.patch.object(puffs_sync, "backup_chat"):
            n = puffs_sync.sync_once({"only_notes": True}, dev)
        self.assertEqual(n, 1)
        dev.delete.assert_called_once_with("20261210T081500Z_amb.wav")
        dev.download.assert_not_called()


class FirmwareLogsTheFreeze(unittest.TestCase):
    def test_battery_log_line(self):
        m = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "main.c").read_text()
        self.assertIn('"boot: restarted after a freeze, %lu ms in \'%s\' (%lu in a row)"', m)


if __name__ == "__main__":
    unittest.main()


class NoteLeavesTheInbox(unittest.TestCase):
    """the first voice note was fetched and its page sent every 10 minutes: with delete_after_sync off, its
    DELETE (which on Puffs only moves the sound to notes/) was never sent, so it stayed in the inbox."""
    def test_told_note_is_always_moved_on(self):
        import puffs_vnotes
        dev = mock.Mock()
        note = {"secs": 3, "text": "a b", "todos": [], "title": "t", "summary": "s"}
        with mock.patch.object(puffs_vnotes, "find", return_value=Path("/x.md")), \
                mock.patch.object(puffs_vnotes, "parse", return_value=note), \
                mock.patch.object(puffs_vnotes, "page", return_value={}), \
                mock.patch.object(puffs_vnotes, "send", return_value=True), mock.patch.object(puffs_sync, "log"):
            for keep in (True, False):
                dev.reset_mock()
                self.assertTrue(puffs_sync.finish_note({"delete_after_sync": keep}, dev, "20261226T000000Z_note.wav",
                                                       None, Path("/x.wav")))
                dev.delete.assert_called_once_with("20261226T000000Z_note.wav")

    def test_not_told_stays(self):
        import puffs_vnotes
        dev = mock.Mock()
        note = {"secs": 3, "text": "", "todos": [], "title": "", "summary": ""}
        with mock.patch.object(puffs_vnotes, "find", return_value=Path("/x.md")), \
                mock.patch.object(puffs_vnotes, "parse", return_value=note), \
                mock.patch.object(puffs_vnotes, "page", return_value={}), \
                mock.patch.object(puffs_vnotes, "send", return_value=False), mock.patch.object(puffs_sync, "log"):
            self.assertFalse(puffs_sync.finish_note({}, dev, "20261226T000000Z_note.wav", None, Path("/x.wav")))
            dev.delete.assert_not_called()
