"""The bridge's half of Music's feature checklist (owner, 16 Dec 7:03 PM: a small test per feature so
nothing quietly drops out of a branch). See tests/host/test_music_features.py for the keychain's.
Run by tools/preflash.sh."""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_sonos as ps  # noqa: E402

SRC = (Path(__file__).resolve().parents[1] / "puffs_sonos.py").read_text()
BRIDGE = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()


class BridgeMusicFeatures(unittest.TestCase):
    def test_volume_cap_25(self):   # 15 Dec
        self.assertEqual(ps.SONOS_VOL_MAX, 35)
        self.assertIn('"volume_max": self.vol_max()', SRC)
        self.assertIn("def speaker_volume(self, name: str, v: int) -> int:", SRC)

    def test_resume_the_loaded_group(self):   # 16 Dec: "hit play", Bedroom + 5
        self.assertEqual(ps.fast_command("can you go ahead and play some music"), "resume")
        self.assertEqual(ps.fast_command("resume"), "resume")
        self.assertIn("def resume(self, room: str = \"\") -> dict:", SRC)

    def test_chat_card_fields(self):   # 16 Dec: the chat music card
        c = ps.card({"title": "T", "artist": "A", "svc": "Spotify", "rooms_label": "Bedroom + 5",
                     "room": "Bedroom", "art": "abc", "state": "playing", "pos": 3, "dur": 9})
        for k in ("title", "artist", "svc", "rooms", "room", "art", "state", "pos", "dur"):
            self.assertIn(k, c)
        self.assertFalse(ps.wants_card("volume"))

    def test_art_ids_kept(self):   # 16 Dec 5:35 PM: covers for cards saved before a restart
        self.assertEqual(ps.ART_IDS_KEPT, 300)
        self.assertIn('kept = self.state.setdefault("art", {})', SRC)

    def test_queue_add_gets_time(self):   # 19 Dec 7:54 AM
        self.assertGreaterEqual(ps.QUEUE_ADD_TIMEOUT, 8)
        self.assertIn('t = QUEUE_ADD_TIMEOUT if action == "AddURIToQueue" else SOAP_TIMEOUT', SRC)

    def test_outside_art_links_from_the_speakers(self):   # 16 Dec 6:37 PM: Sonos Radio art
        self.assertIn("return self.art_known_link(url)", SRC)
        self.assertIn('aid = sonos.art_for_url(u) if u else arg("id")', BRIDGE)

    def test_covers_as_jpeg(self):   # 20 Dec 4:35 PM: "album art takes a long time to load"
        self.assertIn('jpg=arg("f") == "jpg"', BRIDGE)
        self.assertIn("def sips_jpeg(", SRC)
        self.assertIn("live = next((x[\"art\"] for x in self.live.values()", SRC)


if __name__ == "__main__":
    unittest.main()
