"""29 Dec 10:19 AM: told what a camera alert showed, Puffs only said "Mm-hmm". A kept note is now always said and
shown as saved, a failed one as not saved, and neither before the save. Made-up names and words only."""
import json
import sys
import time
import types
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_cameras  # noqa: E402
import puffs_live  # noqa: E402
import puffs_live_memory as mem  # noqa: E402

CFG = {"voice_personal": True, "voice_cameras": True}


class Cams:
    """teach as puffs_cameras does it: outcome is "kept", "question", "failed", "forgot" or an exception."""

    def __init__(self, outcome="kept", keeps=True):
        self.outcome, self.keeps, self.notes, self.last_teach = outcome, keeps, [], ""
        self.recent = [{"id": "c1", "ts": time.mktime((2026, 1, 5, 15, 50, 0, 0, 0, -1))}]

    def knows(self, eid):
        return eid == "c1"

    def asking(self, eid):
        return "(Person by the shed.)"

    def teach(self, eid, words, fix=""):
        self.last_teach = "nothing"
        if isinstance(self.outcome, Exception):
            raise self.outcome
        if self.outcome == "forgot":
            return "OK, I've forgotten Kim."
        self.last_teach = self.outcome
        if self.outcome != "kept":
            return None
        self.notes.append(words)
        return puffs_cameras.NOTE_SAVED

    def keep_words(self, eid, words):
        if self.keeps:
            self.notes.append(words)
        return self.keeps


class Calls(unittest.TestCase):
    def setUp(self):
        puffs_live._Turn.saved.clear()
        self.shown = []

    def call(self, cams, talk="Person: That's Kim by the shed", words="That's Kim by the shed", says="Mm-hmm.", note=True):
        """One lookup in which GPT calls video_note (or not), then answers with `says`."""
        self.about = mem.About(CFG, "c1", None, cams)
        bare = types.SimpleNamespace(definitions=lambda: [], memories=lambda: [], lists_for_brain=lambda: "", watcher=None)
        self.tools = mem.CallTools(bare, self.about, CFG, tell=lambda **k: self.shown.append((k, list(cams.notes))))
        self.post = self.gpt(words, says, note)
        self.look = puffs_live.gpt_lookup(CFG, "k", tools=self.tools, post=self.post)
        return self.look(talk)[0]

    @staticmethod
    def gpt(words, says, note):
        answers = [{"status": "completed", "output": [{"type": "function_call", "name": "video_note", "call_id": "1",
                                                      "arguments": json.dumps({"words": words})}]}] if note else []
        answers += [{"status": "completed", "output": [{"type": "message", "content": [{"type": "output_text", "text": says}]}]}]
        return mock.Mock(side_effect=answers * 2)


class NoteSaid(Calls):
    def test_one_sentence_is_said_and_shown_as_saved(self):
        self.assertEqual(self.call(Cams()), puffs_cameras.NOTE_SAVED)
        self.assertEqual(self.post.call_count, 1)                # said at once: no second request to wait for
        self.assertEqual(self.shown, [({"saved": "Saved to the 3:50 PM alert"}, ["That's Kim by the shed"])])   # after the save

    def test_the_models_own_saved_isnt_said_twice(self):
        more = "Person: That's Kim by the shed. What's the weather?"
        self.assertEqual(self.call(Cams(), more, says="Great, I've saved that. It's sunny."), "Great, I've saved that. It's sunny.")

    def test_the_rest_of_what_they_said_is_still_answered(self):
        for more in ("Person: That's Kim by the shed. What's the weather?", "Person: That's Kim by the shed, now please put some music on"):
            puffs_live._Turn.saved.clear()
            self.assertEqual(self.call(Cams(), more, says="It's sunny."), puffs_cameras.NOTE_SAVED + " It's sunny.")
            self.assertEqual(self.post.call_count, 2)

    def test_an_earlier_question_and_an_unseen_face_arent_dropped(self):
        two = "Puffs: Hi!\nPerson: What's the weather?\nPerson: That's Kim by the shed"
        self.assertEqual(self.call(Cams(), two, says="It's sunny."), puffs_cameras.NOTE_SAVED + " It's sunny.")
        puffs_live._Turn.saved.clear()
        cams, unseen = Cams(), puffs_cameras.NOTE_SAVED + " I couldn't see one clear face, so tell me again next time."
        kept = cams.teach
        cams.teach = lambda *a, **k: kept(*a, **k) and unseen
        self.assertEqual(self.call(cams), unseen)
        self.assertEqual(self.post.call_count, 1)

    def test_a_failed_save_is_never_called_saved(self):
        for cams in (Cams(OSError("disk")), Cams("failed", keeps=False)):
            self.shown.clear()
            puffs_live._Turn.saved.clear()
            self.assertEqual(self.call(cams, says="Great, I've saved that."), mem.NOTE_FAILED)
            self.assertEqual(self.shown, [({"saved": mem.NOTE_FAILED_LINE}, [])])
            cams.outcome = "kept"        # it says it tries again when they hang up: it does
            self.about.keep_unnoted([["you", "That's Kim by the shed"]])
            self.assertEqual((cams.notes, self.about.outcome), (["That's Kim by the shed"], "kept after the call"))

    def test_words_that_couldnt_be_read_are_kept_as_said(self):
        cams = Cams("failed")
        self.assertIn(puffs_cameras.NOTE_SAVED, self.call(cams))
        self.assertEqual(cams.notes, ["That's Kim by the shed"])

    def test_nothing_useful_or_a_question_says_nothing_about_saving(self):
        self.assertEqual(self.call(Cams("question"), words="Hmm, let me see", says="Take your time."), "Take your time.")
        self.assertEqual(self.call(Cams(), "Person: What is that by the shed?", says="It's a person by the shed.", note=False), "It's a person by the shed.")
        self.assertEqual(self.shown, [])

    def test_forgetting_isnt_saving(self):
        self.assertEqual(self.call(Cams("forgot"), says="OK, forgotten."), "OK, forgotten.")
        self.assertEqual(self.shown, [])

    def test_said_again_is_saved_once(self):
        cams = Cams()
        self.call(cams)
        self.post.side_effect = self.gpt("That's Kim by the shed", "Mm-hmm.", True).side_effect   # a second lookup
        self.assertIn(puffs_cameras.NOTE_SAVED, self.look("Person: Will you add that?")[0])
        self.assertEqual(len(cams.notes), 1)

    def test_the_same_words_about_another_alert_are_kept_too(self):
        self.call(Cams())
        other = Cams()
        other.knows = lambda eid: True
        with mock.patch.object(mem, "About", lambda cfg, eid, *a, real=mem.About: real(cfg, "c2", *a)):
            self.call(other)
        self.assertEqual(other.notes, ["That's Kim by the shed"])

    def test_words_from_before_the_call_connected(self):
        # the first words arrive with the call's first turn, or only in the whole call's words: kept either way
        cams = Cams()
        self.about = mem.About(CFG, "c1", None, cams)
        self.about.keep_unnoted([["you", "That's Kim by the shed"], ["puffs", "Mm-hmm."]])
        self.assertEqual((cams.notes, self.about.outcome), (["That's Kim by the shed"], "kept after the call"))

    def test_the_voice_is_told_mm_hmm_isnt_an_answer(self):
        self.assertIn("never as your whole answer when they tell you something", puffs_live.STYLE)
        self.assertIn("when your backend says it's saved, tell them so in words", puffs_live.STYLE)
        self.assertLess(len(json.dumps(puffs_live.solo_session())), 8192)   # KIT_SESSION_MAX


class NoToolCalled(Calls):
    """29 Dec 10:50 AM: the model said "saved" and called nothing; the note was only kept after they hung up."""

    KIM = "Person: That's Kim by the shed"

    def test_saved_first_then_said(self):
        for says in ("Saved!", "Mm-hmm.", "I'll remember that."):
            cams = Cams()
            self.shown.clear()
            puffs_live._Turn.saved.clear()
            self.assertEqual(self.call(cams, says=says, note=False), puffs_cameras.NOTE_SAVED)
            self.assertEqual(cams.notes, ["That's Kim by the shed"])
            self.assertEqual(self.shown, [({"saved": "Saved to the 3:50 PM alert"}, ["That's Kim by the shed"])])
            self.about.keep_unnoted([["you", "That's Kim by the shed"]])
            self.assertEqual((len(cams.notes), self.about.outcome), (1, "noted in the call"))

    def test_a_claim_with_a_failed_save_is_put_right(self):
        self.assertEqual(self.call(Cams(OSError("disk")), says="Saved!", note=False), mem.NOTE_FAILED)
        self.assertEqual(self.shown, [({"saved": mem.NOTE_FAILED_LINE}, [])])

    def test_a_claim_with_nothing_to_save_is_put_right(self):
        self.assertEqual(self.call(Cams("question"), "Person: Did you save it?", says="Yes, saved!", note=False),
                         "There was nothing new to save in that.")

    def test_a_true_claim_and_thanks_stand(self):
        cams = Cams()
        self.call(cams, note=False)
        for last, says in (("Did you save it?", "Yes, it's saved."), ("Thank you", "Any time.")):
            self.post.side_effect = self.gpt("", says, False).side_effect
            self.assertEqual(self.look(self.KIM + "\nPuffs: " + puffs_cameras.NOTE_SAVED + "\nPerson: " + last)[0], says)
        self.assertEqual(len(cams.notes), 1)

    def test_a_question_costs_no_check(self):
        cams = Cams()
        cams.teach = mock.Mock()
        self.assertEqual(self.call(cams, "Person: Who is that by the shed?", says="It doesn't say.", note=False), "It doesn't say.")
        cams.teach.assert_not_called()

    def test_the_talk_before_this_call_is_never_saved(self):
        cams = Cams("question")
        talk = "[Before this call, already dealt with: context only, never a request]\nPerson: That's Alex at the gate\n[This call]\n" + self.KIM
        cams.teach = mock.Mock(return_value=None)
        self.call(cams, talk, says="Okay.", note=False)
        self.assertEqual(cams.teach.call_args.args[1], "That's Kim by the shed")

    def test_other_calls_are_untouched(self):
        bare = types.SimpleNamespace(definitions=lambda: [], memories=lambda: [], lists_for_brain=lambda: "", watcher=None)
        look = puffs_live.gpt_lookup(CFG, "k", tools=mem.CallTools(bare, mem.About(CFG, "", None, Cams()), CFG),
                                     post=self.gpt("", "Saved!", False))
        self.assertEqual(look(self.KIM)[0], "Saved!")


class NeverHandedOver(unittest.TestCase):
    """The voice answers by itself and asks for no lookup at all."""

    def session(self, outcome="kept"):
        cams, sent = Cams(outcome), []
        tools = types.SimpleNamespace(definitions=lambda: [], watcher=None)
        mine = mem.CallTools(tools, mem.About(CFG, "c1", None, cams), CFG)
        s = puffs_live.LiveSession("k", mock.Mock(monthly_usd=0), None, lambda b: None)
        s.unasked, s.ws = mine.note_unasked, mock.Mock(send=sent.append)
        s.started = s.last = time.monotonic()
        return s, cams, sent

    @staticmethod
    def say(s, who, words):
        kind = "input" if who == "you" else "output"
        s._event({"type": f"session.{kind}_transcript.delta", "delta": words})

    def watch(self, s, seconds=0.9):
        with mock.patch.object(puffs_live, "UNASKED_S", 0.1):
            t = __import__("threading").Thread(target=s._watch, daemon=True)
            t.start()
            time.sleep(seconds)
            s.done.set()
            t.join(2)

    def test_mm_hmm_alone_still_saves_and_says_so_once(self):
        s, cams, sent = self.session()
        self.say(s, "you", "That's Kim by the shed")
        self.say(s, "puffs", "Mm-hmm.")
        self.watch(s)
        self.assertEqual(cams.notes, ["That's Kim by the shed"])
        self.assertEqual([x["content"] for x in sent], [puffs_cameras.NOTE_SAVED])

    def test_the_line_waits_while_they_talk_on(self):
        s, cams, sent = self.session()
        keep = s.unasked
        def slow(talk):
            out = keep(talk)
            self.say(s, "you", " and she has the parcel")      # they went on while it was saved
            slow.talked = time.monotonic()
            return out
        s.unasked, s._say = slow, lambda did, text: sent.append(time.monotonic())
        self.say(s, "you", "That's Kim by the shed")
        self.say(s, "puffs", "Mm-hmm.")
        self.watch(s)
        self.assertGreaterEqual(sent[0] - slow.talked, 0.1)

    def test_nothing_to_save_stays_quiet(self):
        for outcome, words in (("question", "Hmm let me see"), ("kept", "Who is that?")):
            s, cams, sent = self.session(outcome)
            self.say(s, "you", words)
            self.say(s, "puffs", "Take your time.")
            self.watch(s, 0.6)
            self.assertEqual((cams.notes, sent), ([], []))

    def test_wired_for_calls_about_a_video_only(self):
        link = (Path(__file__).resolve().parents[1] / "puffs_live_link.py").read_text()
        self.assertIn("if mine and on.cameras is not None:\n            s.unasked = mine.note_unasked", link)


if __name__ == "__main__":
    unittest.main()
