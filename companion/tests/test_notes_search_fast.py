"""Owner, 17 Dec 5:56 PM: make the notes search faster. vault_search answers from the notes kept in
memory (NoteIndex), with FileVault.search's rule, and a notes lookup says "Checking your notes" and
gets the longer budget."""
import sys
import tempfile
import time
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_tools  # noqa: E402


class NotesSearchFast(unittest.TestCase):
    def setUp(self):
        self.d = Path(tempfile.mkdtemp())
        (self.d / "Gifts.md").write_text("Ideas: a red scooter and a kite.\n")
        (self.d / "Trip.md").write_text("Pack the kite.\n")
        (self.d / ".obsidian").mkdir()
        (self.d / ".obsidian" / "x.md").write_text("kite\n")

    def test_same_answers_as_the_folder_walk(self):
        idx = puffs_tools.NoteIndex([("", self.d, [])])
        hits = idx.search("kite", 10)
        self.assertEqual({h["path"] for h in hits}, {h["path"] for h in puffs_tools.FileVault(self.d).search("kite")})
        self.assertEqual(idx.search("red kite", 10)[0]["path"], "Gifts.md")   # every word must be in it
        self.assertTrue(all(set(h) == {"path", "modified", "snippet"} for h in hits))
        with self.assertRaises(puffs_tools.ToolError):
            idx.search("a", 10)

    def test_a_changed_note_is_seen(self):
        idx = puffs_tools.NoteIndex([("", self.d, [])])
        self.assertEqual(idx.search("scooter", 10)[0]["path"], "Gifts.md")
        (self.d / "Trip.md").write_text("Scooter rental.\n")
        idx.scanned = time.time() - idx.RESCAN_S - 1   # the next search looks for changes
        self.assertEqual(len(idx.search("scooter", 10)), 2)

    def test_tool_uses_memory_and_says_checking(self):
        src = (Path(puffs_tools.__file__)).read_text()
        f = src[src.index("    def t_vault_search(self, query):"):]
        self.assertIn("hits = self.notes.search(query, MAX_HITS * 2)", f[:600])
        b = (Path(puffs_tools.__file__).parent / "puffs_bridge.py").read_text()
        self.assertIn('"vault_search": "Checking your notes.", "vault_read": "Checking your notes."', b)


if __name__ == "__main__":
    unittest.main()
