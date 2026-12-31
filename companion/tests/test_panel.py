"""The refreshed Mac panel (puffs_panel.py, 26 Dec): battery, last alert, voice notes, what needs a person, and what
OpenAI may see. Made-up data only."""
import http.client
import json
import os
import sys
import tempfile
import threading
import time
import types
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge  # noqa: E402
import puffs_llm  # noqa: E402
import puffs_model_switch  # noqa: E402
import puffs_panel  # noqa: E402
import puffs_sync  # noqa: E402
import puffs_vnotes  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
APP = ROOT / "mac/PuffsBar/Sources/PuffsBar"
LOG = ("2026-12-26 13:52:01 +2s boot (wake reason 0) build aaa1111\n"
       "2026-12-26 14:01:00 +60s tick 80% 4010mV usb 0 chg 0 stage on\n"
       "2026-12-26 14:05:01 +2s boot (wake reason 0) build bbb2222\n"
       "2026-12-26 14:06:00 +60s tick 78% 3990mV usb 1 chg 1 stage on\n"
       "2026-12-26 14:06:01 +61s light dot: 0% asleep\n")


class Base(unittest.TestCase):
    def setUp(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.tmp = Path(d.name)
        self.cfg = {**puffs_bridge.BRIDGE_DEFAULTS, "vault": d.name, "folder": "", "token": "t" * 32}
        for keep in (puffs_panel._since, puffs_panel._cache, puffs_vnotes.FAILED):
            keep.clear()
            self.addCleanup(keep.clear)
        for obj, name, value in ((puffs_sync, "BATTERY_LOG", self.tmp / "puffs-battery.log"), (puffs_vnotes, "on_puffs", None)):
            p = mock.patch.object(obj, name, value)
            p.start()
            self.addCleanup(p.stop)
        self.addCleanup(puffs_vnotes.WAKE.clear)


class Device(Base):
    def test_the_last_line_counts_and_the_file_is_read_once(self):
        self.assertIsNone(puffs_panel.device())
        puffs_sync.BATTERY_LOG.write_text(LOG)
        d = puffs_panel.device()
        self.assertEqual((d["battery"], d["charging"], d["usb"], d["build"]), (78, True, True, "bbb2222"))
        self.assertEqual(time.strftime("%H:%M", time.localtime(d["at"])), "14:06")
        with mock.patch.object(puffs_panel, "_device", side_effect=AssertionError("read again")):
            self.assertEqual(puffs_panel.device(), d)
        with puffs_sync.BATTERY_LOG.open("a") as f:
            f.write("2026-12-26 14:07:00 +120s tick 77% 3980mV usb 0 chg 0 stage on\n")
        self.assertEqual(puffs_panel.device()["battery"], 77)


class Warnings(Base):
    def keys(self, **kw):
        return [w["key"] for w in puffs_panel.warnings(self.cfg, **kw)]

    def test_mail_that_cant_be_read_is_no_warning_anymore(self):
        self.assertFalse(hasattr(puffs_panel, "_mail_down"))   # nothing on the Mac reads new mail (30 Dec)

    def test_cameras_and_the_months_limit(self):
        self.assertEqual(self.keys(cameras=types.SimpleNamespace(signin_told=True)), ["cameras"])
        month = {"claude": [1.0, 5.0], "openai": [15.01, 15.0]}
        self.assertEqual(self.keys(month=month), [])        # OpenAI's is used up, but Anthropic answers
        self.cfg["provider"] = "gpt"
        self.assertEqual(self.keys(month=month), ["limit"])
        self.assertEqual(self.keys(month={"openai": [15.01, 0]}), [])   # no limit set

    def test_a_note_that_failed_twice_until_it_is_written_or_gone(self):
        puffs_vnotes.FAILED["x"] = 1
        self.assertEqual(self.keys(), [])
        puffs_vnotes.FAILED["x"] = 2
        self.assertEqual(self.keys(), ["vnotes"])
        puffs_vnotes.waiting("0")
        self.assertEqual(self.keys(), [])

    def test_finish_note_counts_its_failures(self):
        dest = self.tmp / "20261226T220000Z_note.wav"
        dev = types.SimpleNamespace(post_json=lambda *a: None)
        import datetime as dt
        with mock.patch.object(puffs_sync, "repair_wav", side_effect=OSError("cut short")), mock.patch.object(puffs_sync, "log"):
            for n in (1, 2):
                self.assertFalse(puffs_sync.finish_note(self.cfg, dev, dest.name, dt.datetime.now().astimezone(), dest))
                self.assertEqual(puffs_vnotes.FAILED, {"20261226T220000Z_note": n})


class VoiceNotes(Base):
    def test_newest_waiting_and_folder(self):
        self.assertEqual(puffs_panel.voice_notes(self.cfg), {"last": 0, "waiting": None, "failed": 0, "folder": None})
        folder = puffs_vnotes.folder(self.cfg)
        folder.mkdir(parents=True)
        (folder / "2026-12-26 142600 Shelf.md").write_text(
            "---\ntype: puffs-note\nid: 20261226T222600Z_note\nrecorded: 2026-12-26T14:26:00-08:00\nduration_s: 120\n---\n# Shelf\n\nPine.\n")
        puffs_vnotes._fetch["busy"] = True
        self.addCleanup(puffs_vnotes._fetch.update, {"busy": False})
        puffs_vnotes.waiting("2")
        v = puffs_panel.voice_notes(self.cfg)
        self.assertEqual((v["last"], v["waiting"], v["folder"]), (1798324080, 2, str(folder)))

    def test_try_again_doesnt_wait_out_the_rest(self):
        puffs_vnotes._fetch["next"] = time.time() + 300
        self.assertEqual(puffs_vnotes.heard(self.cfg, "/vnote/retry", {}), (200, b"ok"))
        self.assertTrue(puffs_vnotes.WAKE.is_set())
        self.assertEqual(puffs_vnotes._fetch["next"], 0.0)


class Consent(Base):
    def test_a_yes_taken_back_stops_openai_at_the_next_start(self):
        choice = self.tmp / "brain.json"
        choice.write_text(json.dumps({"brain": "openai"}))
        for off in puffs_llm.CONSENT + (None,):
            cfg = {**self.cfg, **{k: k != off for k in puffs_llm.CONSENT}}
            puffs_model_switch.ModelSwitch(cfg, None, {"openai": lambda: True}, choice, log=lambda *_: None,
                                           allowed=lambda: puffs_llm.allowed(cfg))
            self.assertEqual(cfg.get("provider") == "gpt", off is None, off)
        self.assertEqual(json.loads(choice.read_text()), {"brain": "openai"})   # back when the yes is back
        self.assertIn("allowed=lambda: puffs_llm.allowed(cfg)", Path(puffs_bridge.__file__).read_text())


class Health(Base):
    def test_extras_only_for_an_open_panel(self):
        cams = types.SimpleNamespace(signin_told=False, muted_until=0, recent=[
            {"ts": 300, "skipped": "family"}, {"ts": 200, "skipped": ""}, {"ts": 100, "skipped": ""}])
        self.cfg["voice_personal"] = True
        srv = puffs_bridge.http.server.ThreadingHTTPServer(
            ("127.0.0.1", 0), puffs_bridge.make_handler(self.cfg, puffs_bridge.Brain(self.cfg), cameras=cams))
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        self.addCleanup(srv.server_close)
        self.addCleanup(srv.shutdown)

        def ask(path, method="GET"):
            c = http.client.HTTPConnection("127.0.0.1", srv.server_port, timeout=5)
            c.request(method, path)
            r = c.getresponse()
            got = r.status, r.read()
            c.close()
            return got
        plain, full = (json.loads(ask(p)[1]) for p in ("/health", "/health?panel=1"))
        self.assertNotIn("panel", plain)
        self.assertEqual(plain["warnings"], [])
        self.assertEqual(plain["openai_sees"], {"live_voice": False, "voice_personal": True, "voice_private": False,
                                                "voice_cameras": False, "gpt_pictures": False})
        self.assertEqual(full["panel"]["last_alert"], 200)
        self.assertEqual(full["panel"]["needs"], ["voice_cameras", "voice_private"])
        self.assertNotIn(self.cfg["token"], json.dumps(full))
        self.assertEqual(ask("/vnote/retry", "POST")[0], 401)   # a web page can't press the button


class AppSide(unittest.TestCase):
    def test_snapshot_sample_has_what_the_bridge_sends(self):
        sys.path.insert(0, str(ROOT / "mac"))
        sys.path.insert(0, str(ROOT / "tools"))
        import puffs_config
        import snapshot
        for s, _ in snapshot.states(1e9).values():
            h = s["health"]
            self.assertEqual(set(h["panel"]), set(puffs_panel.panel({"vault": "/nowhere"})))
            self.assertEqual(set(h["panel"]["notes"]), set(puffs_panel.voice_notes({"vault": "/nowhere"})))
            self.assertEqual(set(h["features"]), set(puffs_bridge.features({})))
            self.assertEqual(set(h["openai_sees"]), set(puffs_panel.consents({})))
            self.assertEqual(set(s["switches"]), set(puffs_config.get({})))
        self.assertIn("Snapshot.runIfAsked()", (APP / "PuffsBarApp.swift").read_text())

    def test_the_slimmer_panel(self):
        """Music, Mac jobs, and mail and to-dos left the panel (30 Dec); nor does the app read them, so the
        bridge can drop them later. An app from before that reads long_jobs: /health and the switches keep it, off."""
        b, p = (APP / "Bridge.swift").read_text(), (APP / "PanelView.swift").read_text()
        for gone in ("Mac jobs", "Mail and to-dos", "Sonos", "long_jobs", '"watch"', '"sonos"'):
            self.assertNotIn(gone, p)
        for gone in ("let watch:", "let sonos:", "long_jobs", "var watch:", "var sonos:"):
            self.assertNotIn(gone, b)
        for stays in ("Camera alerts", "Voice notes", "What OpenAI can see", "This month"):
            self.assertIn(stays, p)
        sys.path.insert(0, str(ROOT / "tools"))
        import puffs_config
        self.assertIs(puffs_bridge.features({})["long_jobs"], False)
        self.assertIs(puffs_config.get({"long_jobs": True})["long_jobs"], False)

    def test_panel_presence(self):
        b, p = (APP / "Bridge.swift").read_text(), (APP / "PanelView.swift").read_text()
        self.assertIn('/health\\(panelIsOpen ? "?panel=1" : "")', b)
        self.assertIn('bridgePost("/vnote/retry")', b)
        for k in puffs_panel.SWITCHES:
            self.assertIn(f'"{k}"', p)
        self.assertNotIn("keychain", "".join(x for x in p.splitlines(True) if "Text(" in x).lower())


if __name__ == "__main__":
    unittest.main()
