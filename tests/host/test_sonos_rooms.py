"""Several rooms by voice (27 Dec): presence of the bridge's grouping, the named groups and the find on the formed
group. The behaviour itself is tested with pretend speakers in companion/tests/test_sonos_rooms.py."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
COMP = ROOT / "companion"


class SonosRooms(unittest.TestCase):
    def test_the_bridge_groups_before_it_plays(self):
        s = (COMP / "puffs_sonos.py").read_text()
        for have in ("def resolve(", "def form_group(", "def define_group(", "def closest(", "MUSIC_ROOMS",
                     'self.state["groups"]', "BecomeCoordinatorOfStandaloneGroup"):
            self.assertIn(have, s)
        self.assertNotIn("SetVolume", s[s.index("def form_group("):s.index("def closest(")].split("def act_rooms(")[0])

    def test_the_tool_takes_several_rooms_and_the_find_gets_the_formed_group(self):
        t = (COMP / "puffs_tools.py").read_text()
        for have in ('"rooms":', '"except_rooms":', '"group_name":', '"define_group"', "def music_find_room("):
            self.assertIn(have, t)
        m = (COMP / "puffs_live_memory.py").read_text()
        self.assertIn("music_find_room", m)
        self.assertIn("puffs_sonos.MUSIC_ROOMS", m)

    def test_companion_tests_exist(self):
        self.assertTrue((COMP / "tests" / "test_sonos_rooms.py").exists())


if __name__ == "__main__":
    unittest.main()
