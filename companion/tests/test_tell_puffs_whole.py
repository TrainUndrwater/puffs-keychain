"""Tell Puffs keeps what they said, not only who: GPT's video_note passed just the name ("This is Kim"), so the note
lost the why. After the call the Mac redoes the note from their own words when those hold more."""
import json
import sys
import time
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_live_memory as mem  # noqa: E402


class FakeCameras:
    def __init__(self):
        self.taught = []
        self.recent = [{"id": "c1", "ts": time.mktime((2026, 1, 5, 15, 50, 0, 0, 0, -1))}]

    def teach(self, eid, words, fix=""):
        self.taught.append((eid, words, fix))
        return "Got it, I'll remember Kim."


def about(made=1, said="This is Kim"):
    a = mem.About({}, "")
    a.eid, a.cameras, a.notes_made, a.said = "c1", FakeCameras(), made, said
    return a


class Whole(unittest.TestCase):
    def test_the_why_is_kept_from_their_words(self):
        a = about()
        a.keep_unnoted([["you", "That's Kim going into the shed"], ["puffs", "One sec."], ["you", "to take the bins out"]])
        self.assertEqual(a.cameras.taught, [("c1", "That's Kim going into the shed to take the bins out", "This is Kim")])
        self.assertEqual(a.outcome, "noted in the call, completed from their words")
        self.assertIn("completed from their words", a.tell_line())

    def test_a_whole_note_is_left_alone(self):
        a = about(said="That's Kim going into the shed")
        a.keep_unnoted([["you", "That's Kim going into the shed"]])
        self.assertEqual(a.cameras.taught, [])
        self.assertEqual(a.outcome, "noted in the call")

    def test_no_note_in_the_call_still_keeps_their_words(self):
        a = about(made=0, said="")
        a.keep_unnoted([["you", "That's Kim going into the shed"]])
        self.assertEqual(a.cameras.taught, [("c1", "That's Kim going into the shed", "")])
        self.assertEqual(a.outcome, "kept after the call")


class EndToEnd(unittest.TestCase):
    """Made-up words: who plus why, GPT's note passes only who, Stop right after "one sec". The screen line comes from
    the Mac, and the kept note holds both parts once the call is over."""

    def test_who_and_why_both_kept_and_shown(self):
        a = about(made=0, said="")
        told = []
        tools = mem.CallTools(object(), a, {}, tell=lambda **k: told.append(k))
        out, bad = tools.run("video_note", {"words": "This is Kim"})       # GPT's short version, during the lookup
        self.assertFalse(bad)
        self.assertEqual(told, [{"saved": "Saved to the 3:50 PM alert"}])
        said = [["you", "That's Kim going into the shed"], ["puffs", "One sec."], ["you", "to take the bins out"]]
        a.keep_unnoted(said)                                                # after the call (Stop came after "one sec")
        self.assertEqual(a.cameras.taught[-1], ("c1", "That's Kim going into the shed to take the bins out", "This is Kim"))

    def test_a_question_is_never_made_a_note(self):
        cams = FakeCameras()
        cams.teach = lambda eid, words, fix="": cams.taught.append((eid, words, fix)) and None   # teach: a question
        a = about(said="This is Kim")
        a.cameras = cams
        self.assertIsNone(a.keep_unnoted([["you", "Who is that walking past the shed again today?"]]))
        self.assertEqual(a.outcome, "noted in the call")                    # the earlier note stands as it was

    def test_the_saved_line_is_on_the_device(self):
        root = Path(__file__).resolve().parents[2] / "firmware" / "main"
        live, chat = (root / "live.c").read_text(), (root / "live_chat.c").read_text()
        self.assertIn('cJSON_GetObjectItem(j, "saved")', live)
        self.assertIn("char *saved = live_saved();", chat)
        self.assertIn("nav_chat_live_line(saved);", chat)
        # Stop that sends: the bar goes at once and Sending shows (one press, 27 Dec)
        self.assertIn("nav_chat_sending(true);", chat)
        self.assertIn("if (s_on) voicechat_hang();", chat)


class Unread(unittest.TestCase):
    """If their words can't be read after the call, they're kept as said beside the note; a question never is."""

    def setUp(self):
        import tempfile
        import puffs_cameras
        self.tmp = Path(tempfile.mkdtemp())
        self.pc = puffs_cameras
        self.cams = puffs_cameras.Cameras.__new__(puffs_cameras.Cameras)
        self.cams.lock = __import__("threading").Lock()
        self.cams.recent = [{"id": "c1", "where": "2. Shed camera", "line": "Person at the shed",
                             "ts": time.mktime((2026, 1, 5, 15, 50, 0, 0, 0, -1))}]
        self.cams.notes = puffs_cameras.Notes(str(self.tmp / "notes.json"))
        self.cams.now = time.time
        self.cams.cfg = {}

    def teach_as(self, result):
        self.cams.parse = lambda *a: result

    def test_unread_words_kept_as_a_note_of_their_own(self):
        self.teach_as(None)                                   # the reader failed
        a = about(made=0, said="")
        a.cameras = self.cams
        a.keep_unnoted([["you", "That's Kim by the shed taking the bins out"]])
        self.assertEqual(a.outcome, "kept after the call as said")
        n = self.cams.notes.items[0]
        self.assertEqual((n["label"], n["note"], n["said"]), ("Unsorted, 3:50 PM", "That's Kim by the shed taking the bins out",
                                                             "That's Kim by the shed taking the bins out"))

    def test_unread_words_kept_beside_gpts_note(self):
        self.cams.notes.add({"id": "n1", "label": "Kim", "note": "This is Kim", "person": True, "skip": False,
                             "event": "c1", "where": "2. Shed camera", "ts": 1.0}, None)
        self.teach_as(None)
        a = about(said="This is Kim")
        a.cameras = self.cams
        a.keep_unnoted([["you", "That's Kim by the shed taking the bins out"]])
        self.assertEqual(a.outcome, "noted in the call, their words kept beside it")
        n = self.cams.notes.items[0]
        self.assertEqual((n["note"], n["said"]), ("This is Kim", "That's Kim by the shed taking the bins out"))

    def test_a_question_is_still_never_kept(self):
        self.teach_as({"teach": False})
        a = about(made=0, said="")
        a.cameras = self.cams
        a.keep_unnoted([["you", "Who is that by the shed?"]])
        self.assertEqual(a.outcome, "a question: nothing kept")
        self.assertEqual(self.cams.notes.items, [])


if __name__ == "__main__":
    unittest.main()
