"""The harness's own tests: known bad days must be found, and silence must never read as fine.
    python3 -m unittest discover -s tools/harness -p "test_*.py" """
import contextlib
import datetime as dt
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
import unittest.mock
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import harness  # noqa: E402
import issues  # noqa: E402
import logwatch  # noqa: E402
import puffs_run  # noqa: E402
import tellpuffs  # noqa: E402
import voicenotes  # noqa: E402
import watch  # noqa: E402
import trends  # noqa: E402
import unit_tests  # noqa: E402

DAY = "2026-12-25 "
TICK = ("{t} +{u}s tick 100% 4032mV usb {usb} chg 0 stage dot wifi 1 rssi -62 cpu 240 bright 10 mic 0 amp 0 iram 54 low 14 "
        "blk 31 ble off psram 1004 pblk 416 nap 91 taps {taps} mstk 2112")


def tick(t, u, usb=1, taps=0):
    return TICK.format(t=DAY + t, u=u, usb=usb, taps=taps)


BOOT = DAY + "10:00:00 +5s boot (wake reason 0) build aaaaaaa"


def only(check, *lines):
    return logwatch.run([BOOT, *lines])[0][check]


class Logs(unittest.TestCase):
    def test_a_freeze_is_found(self):
        r = only("freeze", DAY + "10:08:00 +10s restarted after a freeze, 20000 ms in 'screen'")
        self.assertEqual(len(r.hits), 1)

    def test_a_missing_word_count_is_untested(self):
        self.assertEqual(only("words_shown", tick("10:01:00", 65)).seen, {})

    def test_words_that_never_showed(self):
        r = only("words_shown", DAY + "10:01:00 +65s live words: your turns heard 5, shown 3; Puffs' turns 4; pieces let go 0")
        self.assertEqual((sum(r.seen.values()), len(r.hits)), (5, 1))

    def test_what_was_asked_of_a_service_has_to_arrive(self):
        def hits(*lines):
            r = only("services", *[DAY + f"10:0{i + 1}:00 +{60 * i + 65}s {x}" for i, x in enumerate(lines)])
            return sum(r.seen.values()), [h[2] for h in r.hits]
        self.assertEqual(hits("sonos find: after the call, playing, stack left 6200 B", "mail: search 200, 3 found, 800 ms", "mail: draft 200, saved",
                              "mail: calendar, 2 of 2 answered, 5 events, 0 not placed, last 207, 900 ms", "mail: picture 200, sent, 80 KB, 900 ms",
                              "camera notes: asked after the call, 200, 0 changed, in 1990 ms"), (6, []))
        # 29 Dec: Sonos said it started, and the speaker never did
        self.assertEqual(hits("sonos find: play_playlist ran, its answer 54 B", "sonos find: listened 16747 ms, the speaker answered 0 of 4: never",
                              "sonos find: after the call, not playing, stack left 5768 B"), (1, ["Music was asked for and Sonos never started it"]))
        self.assertEqual(hits("sonos find: only try: it plays, 2 s after the first order", "sonos find: second try: left, something else was asked for, 9 s after the first order"), (2, []))
        self.assertEqual(hits("sonos find: second try: it didn't start, 40 s after the first order", "sonos find: after the call, not playing, stack left 5768 B"),
                         (1, ["Music was asked for and Sonos never started it"]))      # one order, told twice
        self.assertEqual(list(only("services", DAY + "10:02:00 +125s sonos find: second try: it plays, 31 s after the first order").numbers.values()),
                         ["1 music requests only started on the second try"])
        self.assertEqual(len(hits("mail: read 401, 300 ms", "mail: calendar, 1 of 2 answered, 5 events", "mail: picture, upload 0",
                                  "mail: picture 200, not taken, 80 KB, 900 ms", "camera notes: asked after the call, 0, 0 changed, in 9000 ms")[1]), 5)

    def test_memory_comes_back_after_a_talk(self):
        def hits(piece, free, talk="live end: gaps 0, lost 0 ms, cut-ins 0, hung up", stage="time"):
            rest = [tick(f"10:{m:02d}:00", 60 * m).replace("psram 1004 pblk 416", f"psram {free} pblk {piece}").replace("stage dot", "stage " + stage) for m in range(3, 20)]
            r = only("talk_memory", DAY + f"10:02:00 +125s {talk}", *rest)
            return sum(r.seen.values()), len(r.hits)
        self.assertEqual(hits(256, 1342), (17, 1))
        self.assertEqual(hits(928, 1411), (17, 0))
        self.assertEqual(hits(256, 700), (17, 0))                     # not much free at all is another bug
        self.assertEqual(hits(256, 1342, stage="awake"), (0, 0))
        self.assertEqual(hits(256, 1342, talk="settings"), (0, 0))    # no talk yet: untested

    def test_wifi_stays_put_in_a_talk(self):
        def hits(up, text):
            r = only("talk_wifi", DAY + f"10:03:00 +{up}s {text}", DAY + "10:05:00 +300s live call: from talk, offer 133 mac 173 answer 675 up 2232 sound 1552 ms, lasted 100 s")
            return sum(r.seen.values()), len(r.hits)
        move = "wifi: look (weak) at -79 dBm (avg -79), channel-only, 2 scans 302 ms, 305 ms, result: moved AP B→A"
        self.assertEqual(hits(250, move), (1, 1))
        self.assertEqual(hits(250, "wifi: moving from AP B (-79 dBm) to AP A (-70 dBm, channel 6), 1 in the last hour"), (1, 1))
        self.assertEqual(hits(250, move.replace("moved AP B→A", "stayed AP B")), (1, 0))
        self.assertEqual(hits(150, move), (1, 0))                     # before the talk
        self.assertEqual(hits(308, move), (1, 0))                     # and after it

    def test_cleared_alerts_reach_the_mac(self):
        def hits(*lines):
            return [h[2] for h in only("alerts_clear", *[DAY + f"10:0{i + 1}:00 +{60 * i + 65}s alerts clear: {x}" for i, x in enumerate(lines)], DAY + "10:09:00 +545s settings").hits]
        self.assertEqual(hits("6 of them, the Mac's too", "closed, nothing to send", "undo, all back"), [])
        self.assertEqual(hits("6 of them, the Mac's too", "closed, to the Mac", "the Mac has it (200)"), [])
        self.assertEqual(hits("closed, to the Mac", "the Mac didn't take it, again later (0)"), [])
        self.assertEqual(hits("closed, to the Mac #t"), ["Cleared alerts were never sent to the Mac"])      # "#t": a remote command ran just before
        self.assertEqual(hits("closed, to the Mac"), ["Cleared alerts were never sent to the Mac"])
        self.assertEqual(len(hits("no room for its undo, nothing cleared", "the Mac refused it, given up (400)")), 2)

    def test_a_face_slower_than_it_was_made_to_be(self):
        """Every new face is measured on Puffs itself."""
        def face(ms, size=100, end="profile: width=313"):
            on = DAY + f"10:01:00 +65s face bramble: art 313x337 in its 456x380 frame, shown at {size}% from y 128, {end}"
            loop = DAY + "10:01:%02d +%ds pal: bramble idle loop %d ms (target 7933), 119 frames, card read 8 ms a frame through a 32 KB stage"
            return only("face_speed", on, *(loop % (10 + i, 75 + i, t) for i, t in enumerate(ms)))
        good = face([12000, 7932, 7932, 7940])                       # a slow first loop is known and left out
        self.assertEqual((good.hits, good.numbers["aaaaaaa"]), ([], "fps, measured of made for: bramble 15.0 of 15.0"))
        self.assertEqual([h[2] for h in face([7932, 11900, 11900, 11900]).hits], ["bramble moves at 10.0 fps, and was made for 15.0"])
        self.assertIn("94% of its size", face([], size=94).hits[0][2])
        self.assertIn("without its own settings", face([], end="profile: (automatic)").hits[0][2])

    def test_a_loop_the_screen_was_dark_in_is_not_slow(self):
        """31 Dec: the loop's time went on while Puffs rested, and read as 1 fps."""
        on = DAY + "10:01:00 +65s face bramble: art 313x337 in its 456x380 frame, shown at 100% from y 128, profile: width=313"
        loop = DAY + "10:%02d:00 +%ds pal: bramble idle loop %d ms (target 7933), 119 frames, card read 8 ms a frame"
        def hits(ms):
            rest = [x for i in range(5) for x in (DAY + f"10:{9 + 5 * i:02d}:55 +{595 + 300 * i}s wake", loop % (10 + 5 * i, 600 + 300 * i, ms))]
            return only("face_speed", on, *rest).hits
        self.assertEqual(hits(282000), [])
        self.assertEqual(len(hits(2900)), 0)           # too fast to be slow, and not dark either

    def test_a_buzz_that_runs_long(self):
        """26 Dec: a very long, odd vibration: the small buzz for each word."""
        r = only("buzz", DAY + "10:01:10 +75s buzz slow: text 2/2, want 9 ms took 368 ms, str 100 ev 0x00")
        self.assertEqual([h[2] for h in r.hits], ["A buzz meant to last 9 ms ran 368 ms"])
        self.assertEqual(only("buzz", DAY + "10:01:10 +75s buzz slow: tap 2/2, want 129 ms took 160 ms, str 100 ev 0x00").hits, [])
        r = only("buzz", DAY + "10:01:10 +75s buzz held: tap stopped by the watchdog at 164 ms (this task back at 420 ms, 0 I2C retries, card read under way)")
        self.assertIn("safety timer cut it at 164 ms", r.hits[0][2])

    def test_a_start_copied_twice_is_one_start(self):
        """26 Dec: the Mac's copy held the first lines of one start five times. It read as five restarts."""
        start = [BOOT, DAY + "10:00:00 +0s reset reason sw (3)"]
        evs, _ = logwatch.parse(start * 4 + [tick("10:01:00", 65)])
        self.assertEqual(sum(e.text.startswith("boot (") for e in evs), 1)
        again = [ln.replace("10:00:00", "10:00:40") for ln in start]
        self.assertEqual(sum(e.text.startswith("boot (") for e in logwatch.parse(start + again)[0]), 2)

    def test_late_words_that_joined_a_bubble_were_shown(self):
        """26 Dec: heard 4, shown 3, and the fourth was late and joined the bubble before it."""
        line = DAY + "10:01:00 +65s live words: your turns heard 4, shown %d (1 late words joined); Puffs' turns 4; pieces let go 0"
        self.assertEqual(only("words_shown", line % 3).hits, [])
        self.assertEqual(len(only("words_shown", line % 2).hits), 1)

    def test_empty_bubbles_and_words_in_an_older_one(self):
        """26 Dec: a waveform bubble with no words, and the next words landed in it, above the answer."""
        line = DAY + "10:01:00 +65s live words: your turns heard 3, shown 3 (0 late words joined); Puffs' turns 3; pieces let go 0; bubbles left empty %d, words in an earlier turn's bubble %d"
        self.assertEqual(only("words_shown", line % (0, 0)).hits, [])
        self.assertEqual([h[2] for h in only("words_shown", line % (1, 2)).hits],
                         ["1 of your bubbles stayed empty in a call", "Your words went into an older bubble 2 times in a call"])

    def test_buzz_counts_taps_and_faults(self):
        r = only("buzz", tick("10:01:00", 65, taps=3), DAY + "10:01:10 +75s buzz cut short: click 1/3, want 40 ms took 9 ms, str 100 ev 0x00")
        self.assertEqual((sum(r.seen.values()), len(r.hits)), (3, 1))


    def test_an_animated_gallery_picture_that_stays_still(self):
        """25 Dec: an animated picture opened from Gallery didn't move."""
        still = DAY + "21:36:12 +23860s gallery: drawing 17 stays still (open at 352 px, not 464)"
        starts = DAY + "21:36:12 +23860s gallery: drawing 17 plays its frames"
        moves = [starts, DAY + "21:36:30 +23878s camera clip: 71 frames shown, 4.9 fps, the first 267 ms after its start"]
        newer = starts.replace("plays its frames", "player started")
        self.assertNotEqual(newer, starts)
        self.assertEqual([d for d, *_ in logwatch.clips(logwatch.parse([BOOT, newer, moves[1]])[0])], [True])      # its wording from 27 Dec on
        never = [starts, DAY + "21:36:30 +23878s camera clip: 0 frames shown, 0.0 fps, the first -1 ms after its start"]
        self.assertEqual(len(only("gallery_still", still).hits), 1)
        self.assertEqual((len(only("gallery_still", *moves).hits), sum(only("gallery_still", *moves).seen.values())), (0, 1))
        self.assertEqual(len(only("gallery_still", *never).hits), 1)          # 26 Dec: said it played, showed nothing
        back = DAY + "21:36:30 +23878s arena: back after {} ms (Gallery picture; still lent, holders 2)"
        self.assertEqual(len(only("gallery_still", *never, back.format(738)).hits), 0)       # 30 Dec: closed before its first picture could come
        self.assertEqual(len(only("gallery_still", *never, back.format(8000)).hits), 1)
        self.assertEqual(only("camera_clip", *never).seen, {})                # and it isn't a camera video

    def test_a_hole_in_the_log(self):
        r = only("log_trust", tick("10:01:00", 65), tick("10:02:01", 126), tick("10:04:00", 245), *(tick(f"10:{m:02}:00", m * 60 + 5) for m in range(5, 50)))
        self.assertEqual([h[2] for h in r.hits], ["119 s are missing from the log, so a problem could hide there"])
        fresh = only("log_trust", tick("10:01:00", 65), tick("10:02:01", 126), tick("10:04:00", 245))
        self.assertEqual(fresh.hits, [])

    def test_a_face_away_for_minutes(self):
        r = only("face_missing", DAY + "14:44:56 +1009s pal: back (camera player closed 195595 ms ago)",
                 DAY + "14:46:00 +1073s pal: back (camera player closed 106 ms ago)")
        self.assertEqual([h[2] for h in r.hits], ["Home had no face for 195 s after a camera video"])

    def test_a_face_that_opens_a_moment_later_is_not_missing(self):
        """29 Dec: "won't open" was its other size: it was on screen 1.1 s later."""
        def hits(*lines):
            return [h[2] for h in only("face_missing", DAY + "10:08:31 +511s pal: my-face won't open (idle: 380x380, wanted 456x380; PSRAM largest 688 KB)", *lines).hits]
        shown = "pal: my-face first frame shown 1111 ms after it was chosen (380x380; card)"
        self.assertEqual(hits(DAY + "10:08:32 +512s " + shown), [])
        self.assertEqual(hits(DAY + "10:08:33 +513s settings"), [])                                 # too soon to say
        self.assertEqual(hits(DAY + "10:08:43 +523s " + shown), ["Home had no face for 12 s: its file wouldn't open"])
        self.assertEqual(hits(DAY + "10:09:31 +571s settings"), ["Home had no face for 60 s: its file wouldn't open"])      # it never came
        self.assertEqual([h[2] for h in only("face_missing", DAY + "10:08:31 +511s pal: my-face not shown 3 s after it was chosen (hold 80)").hits],
                         ["Face not on screen 3 s after it was picked"])

    def test_a_face_held_back_under_messages_is_not_missing(self):
        def back(s):
            return only("face_missing", DAY + "14:21:10 +421s pal: coming back (camera player closed)", DAY + "14:21:10 +421s pal: return held (a call under Messages, or the Tell Puffs fold)",
                        DAY + "14:21:41 +452s pal: return goes on (home in sight, the call over or the fold settled)",
                        DAY + f"14:21:{41 + s} +{452 + s}s pal: back (camera player closed {31000 + s * 1000} ms ago)").hits
        self.assertEqual(back(2), [])
        self.assertEqual([h[2] for h in back(9)], ["Home had no face for 9 s after a camera video"])

    def test_a_line_of_an_older_start_copied_late_moves_no_clock(self):
        evs, _ = logwatch.parse([DAY + "18:00:00 +0s boot (wake reason 0) build aaaaaaa", DAY + "10:00:07 +7s settings", DAY + "04:10:00 +20000s an old line",
                                 DAY + "10:05:00 +300s settings", DAY + "10:06:00 +360s settings"])
        self.assertEqual([e.at.strftime("%H:%M:%S") for e in evs], ["10:00:00", "10:00:07", "04:10:00", "10:05:00", "10:06:00"])

    def test_a_start_with_no_clock_is_still_a_start(self):
        """29 Dec: after a loss of power the first lines carry "-" for a time. Unread, two starts became one:
        a drawing "opened twice", at a time that was hours off, and the restart itself was missed."""
        shown = "drawing 1: revealed in the call, 464 px"
        lines = [BOOT, DAY + f"10:18:11 +1096s {shown}", "- +0s boot (wake reason 0) build bbbbbbb", "- +0s reset reason poweron (1)",
                 DAY + "10:27:04 +7s mem mark: start", DAY + f"10:27:54 +57s {shown}"]
        evs, _ = logwatch.parse(lines)
        self.assertEqual([(e.at.strftime("%H:%M:%S"), e.build) for e in evs][2:], [("10:26:57", "bbbbbbb")] * 2 + [("10:27:04", "bbbbbbb"), ("10:27:54", "bbbbbbb")])
        out = logwatch.run(lines)[0]
        self.assertEqual(out["drawing_lands"].hits, [])
        self.assertEqual([h[2] for h in out["restart_loop"].hits], ["Restarted with no reason in the log"])

    def test_a_drawer_over_a_playing_video_is_not_measured(self):
        slow = [DAY + f"14:40:4{i} +75{i}s sheet drawer on v2: 5.0 fps (9 frames in 300 ms)" for i in range(3)]
        under = [DAY + "14:40:38 +750s pal: freed (camera player)", *slow]
        self.assertEqual(len(only("speed", *slow).hits), 1)
        self.assertEqual(len(only("speed", *under).hits), 0)

    def test_a_clip_cut_off_while_loading(self):
        r = only("camera_cut", DAY + "12:22:53 +2144s camera clip: 19 frames shown, 0.7 fps, the first 655 ms after its start",
                 DAY + "12:23:01 +2152s camera clip saved: 25 frames in 5533 ms, the first 1193 ms, 19 there already")
        self.assertEqual(len(r.hits), 1)
        r = only("camera_cut", DAY + "11:59:02 +714s camera clip saved: 25 frames in 15898 ms, the first 968 ms, 0 there already",
                 DAY + "11:59:12 +724s camera clip: 50 frames shown, 2.6 fps, the first 131 ms after its start")
        self.assertEqual((len(r.hits), sum(r.seen.values())), (0, 1))

    def test_only_a_video_that_was_already_loaded_counts_for_speed(self):
        opened = DAY + "09:46:44 +2715s camera player open: 23.1 fps (7 frames in 302 ms), still 464 px (decoded at full size)"
        saved = "camera clip saved: 25 frames in 13641 ms, the first 684 ms, {} there already"
        shown = DAY + "09:47:13 +2744s camera clip: {} frames shown, {} fps, the first 256 ms after its start"

        def hits(*lines):
            r = only("camera_clip", *lines)
            return len(r.hits), sum(r.seen.values()), list(r.numbers.values())
        self.assertEqual(hits(opened, DAY + "09:46:57 +2727s " + saved.format(0), shown.format(50, 2.7)), (0, 1, []))
        self.assertEqual(hits(opened, shown.format(50, 2.7)), (0, 1, []))       # its "saved" line went missing
        self.assertEqual(hits(opened, shown.format(19, 0.7), DAY + "09:47:20 +2751s " + saved.format(19)), (0, 1, []))
        self.assertEqual(hits(opened, shown.format(25, 5.6)), (0, 1, ["typical 5.6 fps over 1 plays"]))
        self.assertEqual(hits(opened, shown.format(25, 2.1))[0], 1)
        # an earlier video's loading says nothing about this one
        self.assertEqual(hits(DAY + "09:46:06 +2676s " + saved.format(0), opened, shown.format(25, 2.1))[0], 1)

    def test_a_clip_that_found_room_a_moment_later_did_play(self):
        no = DAY + "14:04:46 +8258s camera clip: no room, the still stays (PSRAM free 608 KB, largest 118 KB)"
        end = DAY + "14:05:11 +8284s pal: coming back (camera player closed)"
        opened = DAY + "14:04:44 +8256s camera player open: 9.0 fps (5 frames in 551 ms), still 352 px (352 fallback)"
        self.assertEqual(len(only("camera_clip", opened, no, end).hits), 1)
        self.assertEqual(len(only("camera_clip", opened, no, DAY + "14:04:46 +8258s camera clip: playing at 352 px", end).hits), 0)

    def test_a_gallery_drawing_with_no_room_is_not_a_camera_video(self):
        """31 Dec: our own screen pass opened a drawing in Gallery, and it was told as a camera video that never started."""
        alert = DAY + "14:04:40 +8252s camera alert abc: waking the screen, 0 ms after word of it"
        no = DAY + "14:04:46 +8258s camera clip: no room, the still stays (PSRAM free 482 KB, largest 168 KB)"
        gave_up = DAY + "14:04:50 +8262s camera clip: gave up after 6 tries, the still stays (PSRAM largest 172 KB)"
        end = DAY + "14:05:11 +8284s pal: coming back (camera player closed)"
        drawing = [DAY + "14:04:45 +8257s gallery: the screen pass opens drawing 99999998 (animated; thumbnail ready)", no,
                   DAY + "14:04:46 +8258s gallery: drawing 99999998 stays still (no room to play)"]
        for before in ([], [alert]):                      # also right after a camera alert
            r = only("camera_clip", *before, *drawing, end)
            self.assertEqual((r.hits, r.seen), ([], {}))
        self.assertEqual(len(only("gallery_still", *drawing, end).hits), 1)
        self.assertEqual(len(only("camera_clip", *drawing, alert, no, end).hits), 1)
        self.assertEqual(len(only("camera_clip", alert, gave_up, end).hits), 1)      # its "no room" lines went missing


class Judge(unittest.TestCase):
    BUG = {"id": "x", "group": "g", "title": "t", "felt": "f", "dates": [], "logs": ["buzz"], "host": ["test_a"]}

    def go(self, lines, book=None):
        logs, info = logwatch.run([BOOT, *lines])
        return harness.judge(self.BUG, logs, info["build"], book or {}, None)

    def test_silence_is_untested_even_when_tests_pass(self):
        ok = {"host/test_a": {"kind": "host", "name": "test_a", "state": "passed", "tests": 3}}
        self.assertEqual(self.go([tick("10:01:00", 65)], ok)["state"], "untested")

    def test_seen_without_trouble_is_fine(self):
        self.assertEqual(self.go([tick("10:01:00", 65, taps=2)])["state"], "fine")

    def test_a_failed_test_is_a_problem(self):
        bad = {"host/test_a": {"kind": "host", "name": "test_a", "state": "failed", "tests": 3}}
        self.assertEqual(self.go([tick("10:01:00", 65, taps=2)], bad)["state"], "problem")

    def test_every_bug_names_real_checks(self):
        data = json.loads((Path(harness.HERE) / "bugs.json").read_text())
        for b in data["bugs"]:
            self.assertIn(b["group"], data["groups"])
            for c in b["logs"]:
                self.assertIn(c, [*logwatch.CHECKS, "trend", "tell_puffs", "unheard", "voice_notes", "moments"])
            self.assertTrue(b["logs"] or b.get("gap"), b["id"])
            for s in b["puffs"]:
                self.assertIn(s, list(puffs_run.PROOF) + ["sheets", "clip", "screenshot"])


class Issues(unittest.TestCase):
    def res(self, state, build="a", what="Stuck for 20 s", hours=8):
        hit = state == "problem"
        return {"at": "2026-12-25 12:00", "build": build, "hours": hours, "bugs": [{"id": "x", "title": "t", "state": state, "hits": int(hit), "last": "2026-12-25 11:00",
                "recent": [{"what": what}] if hit else [], "tests": {"failed": []}}]}

    def test_sent_once_and_again_only_when_it_gets_worse(self):
        log = issues.update({}, self.res("problem"))
        self.assertEqual(log["x"]["status"], "new")
        issues.mark_sent(log, ["x"], "now")
        self.assertEqual(issues.update(log, self.res("problem", what="Stuck for 45 s"))["x"]["status"], "sent")
        self.assertEqual(issues.update(log, self.res("problem", what="Crashed"))["x"]["status"], "new")

    def test_a_known_issue_waits_until_it_gets_worse(self):
        log = issues.mark_sent(issues.update({}, self.res("problem")), ["x"], "now", "Waits", waiting=True)
        self.assertEqual(issues.update(log, self.res("problem"))["x"]["status"], "waiting")
        self.assertEqual(issues.update(log, self.res("problem", what="Crashed"))["x"]["status"], "new")

    def test_a_new_build_does_not_clear_an_open_bug(self):
        bad = [BOOT, DAY + "11:00:00 +3605s restarted after a freeze, 20000 ms in 'screen'"]
        with tempfile.TemporaryDirectory() as d:
            harness.report(d, bad, "m", {}, None)
            res = harness.report(d, bad + [DAY + "12:00:00 +5s boot (wake reason 0) build bbbbbbb"], "m", {}, None)
        row = next(r for r in res["bugs"] if r["id"] == "freeze")
        self.assertEqual((row["state"], row["carried"]), ("problem", True))

    def test_closes_only_on_a_newer_build_that_was_really_used(self):
        log = issues.mark_sent(issues.update({}, self.res("problem")), ["x"], "now")
        self.assertEqual(issues.update(log, self.res("quiet", "b", hours=0.1))["x"]["clean"], 0)
        for state, build in (("quiet", "a"), ("quiet", "a"), ("untested", "b"), ("untested", "b"), ("quiet", "b")):
            self.assertEqual(issues.update(log, self.res(state, build))["x"]["status"], "sent")
        self.assertEqual(issues.update(log, self.res("quiet", "b"))["x"]["status"], "closed")
        back = issues.update(log, self.res("problem", "c"))["x"]
        self.assertEqual((back["status"], back["came_back"]), ("new", 1))


    def test_another_crash_that_reads_the_same_is_new(self):
        """31 Dec: a second, different crash in the web server was taken for the one already sent."""
        def crash(t, pc, bt):
            return [DAY + f"{t} +0s boot (wake reason 0) build aaaaaaa", DAY + f"{t} +0s reset reason panic (4); last crash in task httpd at 0x{pc} {pc} 40386e45",
                    DAY + f"{t} +0s crash detail: cause 0 vaddr 0x00000000 bt {bt}"]
        first, place = crash("10:10:00", "421893b4", "420e0f09 42062212"), crash("10:30:00", "42189999", "420e0f09 42062212")
        again, abort, other = crash("10:20:00", "421893b4", "420e0f09 42062212"), crash("10:40:00", "40387199", "4037e033 4037e057 421dac56"), \
            crash("10:50:00", "40387199", "4037e033 4037e057 42101010")      # an abort stops at the same address every time
        with tempfile.TemporaryDirectory() as d:
            f, lines, minute = Path(d) / "issues.json", [BOOT], iter(range(60))

            def run(*more):
                lines.extend(more)
                res = harness.report(d, lines, "m", {}, None, dt.datetime(2026, 12, 25, 12, next(minute)))
                got = next(i for i in res["issues"] if i["id"] == "crash")
                self.assertNotIn("421893b4", json.dumps(res))                # no addresses on the page
                f.write_text(json.dumps(issues.mark_sent(issues.load(d), ["crash"], "now")))
                return got["status"], issues.ELSEWHERE in got["saw"]
            self.assertEqual(run(*first), ("new", False))
            self.assertEqual(run(), ("sent", False))
            self.assertEqual(run(*again), ("sent", False))
            for more in (place, abort, other):
                self.assertEqual(run(*more), ("new", True))
            self.assertEqual(run(), ("sent", False))
            log = issues.load(d)                                             # a log from before marks were kept: nothing opens again
            del log["crash"]["marks"]
            issues.save(d, log)
            self.assertEqual(run(), ("sent", False))
            self.assertEqual(run(*crash("11:10:00", "42155555", "1 2")), ("new", True))


class Tests(unittest.TestCase):
    def test_a_file_that_needs_longer_gets_it(self):
        with unittest.mock.patch.object(unit_tests.subprocess, "run", side_effect=subprocess.TimeoutExpired("x", 1)) as ran:
            for name, secs in (("test_silent", 400), ("test_other", 150)):
                self.assertIn(f"after {secs} s", unit_tests.run_one("host", Path("."), name, "python3", 150)[0]["why"])
                self.assertEqual(ran.call_args.kwargs["timeout"], secs)

    def test_the_copy_knows_the_older_commits(self):
        """28 Dec: test_ota_tool_safe failed only in the harness's copy, which had no history."""
        def git(d, *c):
            return subprocess.run(["git", "-C", str(d), "-c", "user.name=t", "-c", "user.email=t@localhost", *c], check=True, capture_output=True, text=True).stdout.strip()
        with tempfile.TemporaryDirectory() as t:
            repo = Path(t) / "repo"
            repo.mkdir()
            git(repo, "init", "-q")
            for n in "12":
                (repo / "f").write_text(n)
                git(repo, "add", "f")
                git(repo, "commit", "-qm", n)
            old, new = git(repo, "rev-parse", "--short", "HEAD~1"), git(repo, "rev-parse", "--short", "HEAD")
            git(unit_tests.export(repo, new, Path(t) / "work"), "merge-base", "--is-ancestor", old, new)      # raises when it can't tell

    def test_no_tests_run_is_not_a_pass(self):
        self.assertEqual(unit_tests.outcome(0, "Ran 0 tests in 0.000s\n\nOK")[0], "couldn't run")

    def test_all_skipped_is_not_a_pass(self):
        self.assertEqual(unit_tests.outcome(0, "Ran 2 tests in 0.000s\n\nOK (skipped=2)")[0], "couldn't run")

    def test_a_missing_package_is_named(self):
        got = unit_tests.outcome(1, "ModuleNotFoundError: No module named 'cryptography'\nRan 1 test in 0.0s")
        self.assertEqual((got[0], "cryptography" in got[2]), ("couldn't run", True))

    def test_pass_and_fail(self):
        self.assertEqual(unit_tests.outcome(0, "Ran 2 tests in 0.000s\n\nOK")[0], "passed")
        self.assertEqual(unit_tests.outcome(1, "FAIL: test_q (x)\nRan 2 tests in 0.0s\n\nFAILED")[::2], ("failed", "test_q"))


class Puffs(unittest.TestCase):
    NOW = dt.datetime(2026, 12, 25, 12, 0)

    def evs(self, *lines):
        return logwatch.parse([BOOT, *lines])[0]

    def test_only_on_the_charger_by_day_and_heard_from(self):
        self.assertEqual(puffs_run.why_not(self.evs(tick("11:59:00", 7145)), self.NOW), "")
        self.assertIn("charger", puffs_run.why_not(self.evs(tick("11:59:00", 7145, usb=0)), self.NOW))
        self.assertIn("heard", puffs_run.why_not(self.evs(tick("11:40:00", 6005)), self.NOW))
        self.assertIn("quiet", puffs_run.why_not(self.evs(tick("11:59:00", 7145)), self.NOW.replace(hour=22)))

    def test_not_while_someone_was_just_there_or_music_is_open(self):
        """General Firmware, 27 Dec: untouched for 3 minutes, no upload under way, Music closed."""
        def why(*lines):
            return puffs_run.why_not(self.evs(*lines, tick("11:59:00", 7145)), self.NOW)
        self.assertIn("touched", puffs_run.why_not(self.evs(tick("11:59:00", 7145, taps=2)), self.NOW))
        self.assertIn("someone is using", why(DAY + "11:58:10 +7095s vchat: record screen (from Messages)"))
        self.assertIn("uploaded", why(DAY + "11:52:10 +6735s wifi: weak (-86 dBm) before a face upload: one look first"))
        opened = DAY + "11:30:00 +5405s panel: Music open"
        self.assertIn("Music", why(opened))
        self.assertEqual(why(opened, DAY + "11:31:00 +5465s pal: coming back (Music closed)"), "")
        home = DAY + "11:%s:00 +5465s pal: bramble idle loop 7924 ms (target 7933), 119 frames, card read 8 ms a frame"
        self.assertEqual(why(opened, home % 31), "")         # 28 Dec: left by a swipe, no close logged, home plays again
        self.assertIn("Music", why(home % 29, opened))       # home before it proves nothing

    def test_a_gallery_that_never_opened_has_no_proof(self):
        steps, end = puffs_run.proof(self.evs(DAY + "11:00:00 +3605s st begin", DAY + "11:00:09 +3614s sheet drawer on v2: 40 fps",
                                              DAY + "11:01:00 +3665s gallery: the screen pass opens drawing 20 (animated)", DAY + "11:02:00 +3725s st end: x"),
                                     dt.datetime(2026, 12, 25, 10, 59))
        self.assertEqual((end, steps["drawer"]["times"], steps["gallery"]["times"]), ("finished", 1, 0))

    def test_lock(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "l"
            self.assertIsNone(puffs_run.lock_held(self.NOW, p))
            p.write_text(json.dumps({"who": "GF", "ends": "2026-12-25T12:10:00", "pid": os.getpid()}))
            self.assertEqual(puffs_run.lock_held(self.NOW, p), "GF")
            self.assertIsNone(puffs_run.lock_held(self.NOW + dt.timedelta(hours=1), p))
            p.write_text(f"who GF install abc, start 11:57, end 12:17, pid {os.getpid()}")
            self.assertEqual(puffs_run.lock_held(self.NOW, p), "who GF install abc")
            p.write_text("who GF install abc, start 11:57, end 12:17, pid 99999999")
            self.assertIsNone(puffs_run.lock_held(self.NOW, p))
            p.write_text("?")
            self.assertTrue(puffs_run.lock_held(self.NOW, p))


class SentEveryTime(unittest.TestCase):
    def test_a_repeat_is_sent_again_only_when_marked(self):
        for every, status in ((True, "new"), (False, "sent")):
            bug = {"id": "x", "title": "t", "state": "problem", "hits": 1, "last": "2026-12-25 11:00", "every": every,
                   "recent": [{"what": "it broke"}], "tests": {"failed": []}}
            res = {"at": "2026-12-25 12:00", "build": "a", "hours": 1, "bugs": [bug]}
            log = issues.mark_sent(issues.update({}, res), ["x"], "2026-12-25 12:01")
            self.assertEqual(issues.update(log, res)["x"]["status"], "sent")          # the same one, seen by the next run
            bug["last"] = "2026-12-26 09:00"
            self.assertEqual(issues.update(log, res)["x"]["status"], status)


class TellPuffs(unittest.TestCase):
    """26 Dec: talked about a camera alert, saw no words and got no answer."""
    START = DAY + "10:43:18 +2600s camera player: Add context or a talk press, to Messages listening (at once)"

    def call(self, heard, shown, turns, voiced=25, up=2856, lasted=5, at="10:43:22"):
        return [DAY + f"{at} +2604s vstrip levels: 44 pills, {voiced} voiced, 19 dots, 0 over 80%", DAY + f"{at} +2604s live words: your turns heard {heard}, "
                f"shown {shown} (0 late words joined); Puffs' turns {turns}; pieces let go 0",
                DAY + f"{at} +2604s live call: from talk, offer 820 mac 863 answer 1835 up {up} sound 2579 ms, lasted {lasted} s"]

    def told(self, *lines, about=(), kept=(), later="10:50:00"):
        evs, _ = logwatch.parse([BOOT, self.START, *lines, tick(later, 3005)])
        r = tellpuffs.check(evs, list(about), list(kept), logwatch.Result())
        return [h[2] for h in r.hits], sum(r.seen.values()), r.numbers.get("aaaaaaa", "")

    def test_nothing_heard(self):
        hits, seen, _ = self.told(*self.call(0, 0, 0))
        self.assertEqual((hits, seen), (["You told Puffs about an alert and it heard nothing: the call ended 2 s after it connected"], 1))

    def test_it_worked(self):
        hits, seen, n = self.told(*self.call(1, 1, 1), kept=[dt.datetime(2026, 12, 25, 10, 43, 30)])
        self.assertEqual((hits, seen, n), ([], 1, "a note was kept 1 of 1 times (a question keeps none)"))

    def test_each_later_step(self):
        self.assertIn("never showed", self.told(*self.call(1, 0, 1))[0][0])
        self.assertIn("never answered", self.told(*self.call(1, 1, 0))[0][0])
        self.assertIn("never connected", self.told(*self.call(0, 0, 0, up=-1))[0][0])
        self.assertIn("never started listening", self.told()[0][0])

    def test_silence_is_not_a_failure(self):
        self.assertEqual(self.told(*self.call(0, 0, 0, voiced=3))[0], [])

    def test_too_fresh_to_judge(self):
        self.assertEqual(self.told(later="10:44:00")[:2], ([], 0))

    def tell(self, spoke, heard, stop="sent", unsent=2800, said="", at="10:43:22"):
        return DAY + (f"{at} +2604s tell puffs: from press, spoke {spoke}, heard {heard}, shown {heard}, answered {heard}, "
                      f"stop {stop}{said}, unsent at stop {unsent} ms")

    def test_the_line_puffs_writes_for_each_call(self):
        """Build 23aad23e: it says whether you spoke, so the strip's bars are no longer needed. Before or after the call's own line."""
        for late in (False, True):
            def told(call, line):
                return self.told(*(call + [line] if late else call[:2] + [line] + call[2:]))[0]
            self.assertEqual(told(self.call(1, 1, 1), self.tell(1, 1)), [])
            self.assertIn("heard nothing", told(self.call(0, 0, 0, voiced=2), self.tell(1, 0, said=", said it didn't get saved"))[0])
            self.assertEqual(told(self.call(0, 0, 0, voiced=25), self.tell(0, 0, "hung up", -1)), [])
            self.assertIn("cut off the last 2.8 s", told(self.call(1, 1, 1), self.tell(1, 1, "hung up"))[0])
            self.assertEqual(told(self.call(1, 1, 1), self.tell(1, 1, "hung up", -1)), [])

    def test_stop_gave_up_before_the_answer_was_over(self):
        """26 Dec: the call closed 10 s after Stop while the answer was still coming."""
        end = DAY + "10:43:24 +2606s live stop: tap to silence 13 ms, tap to closed 611 ms (%s)"
        self.assertIn("before the answer was over", self.told(*self.call(1, 1, 1), end % "no answer 10 s after Stop")[0][0])
        self.assertIn("before the answer was over", self.told(*self.call(1, 1, 1), end % "answer over 30 s after Stop")[0][0])
        self.assertEqual(self.told(*self.call(1, 1, 1), end % "answered after Stop")[0], [])

    def test_the_macs_word_on_the_note(self):
        for said, n in (("noted in the call", "1 of 1"), ("kept after the call", "1 of 1"), ("no words heard: nothing to keep", "0 of 1"), ("a question: nothing kept", None)):
            about = [(dt.datetime(2026, 12, 25, 10, 43, 23), 1, tellpuffs.outcome(said))]
            got = self.told(*self.call(1, 1, 1), about=about)[2]
            self.assertIn(f"kept {n} times", got) if n else self.assertNotIn("note", got)

    def test_ask_under_an_alert_is_known_from_the_mac(self):
        evs, _ = logwatch.parse([BOOT, *self.call(0, 0, 0), tick("10:50:00", 3005)])
        r = tellpuffs.check(evs, [(dt.datetime(2026, 12, 25, 10, 43, 23), 0)], [], logwatch.Result())
        self.assertEqual(len(r.hits), 1)
        self.assertIn("since 25 Dec, 1 of 1 calls about an alert ended with no answer", r.numbers["aaaaaaa"])

    def test_a_call_only_the_mac_wrote_down(self):
        evs, _ = logwatch.parse([BOOT, tick("10:01:00", 65), tick("10:50:00", 3005)])
        r = tellpuffs.check(evs, [(dt.datetime(2026, 12, 25, 10, 7, 14), 0)], [], logwatch.Result())
        self.assertEqual([h[2] for h in r.hits], ["You told Puffs about an alert and it never answered"])

    def test_the_macs_files_give_times_and_counts_only(self):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "live-calls.jsonl").write_text('{"at": "2026-12-26T10:43:22-08:00", "about": true, "replies": 0}\n{"at": "2026-12-26T10:50:00-08:00", "about": false, "replies": 2}\n')
            (Path(d) / "n.json").write_text('[{"ts": 1798310000, "label": "private"}]')
            about, kept = tellpuffs.mac_files(d, Path(d) / "n.json")
        self.assertEqual((about, len(kept)), ([(dt.datetime(2026, 12, 26, 10, 43, 22), 0, None)], 1))


class VoiceNotes(unittest.TestCase):
    """A new feature with its checks ready before it goes on Puffs."""
    ID = "20261225T180100Z_note"
    GOOD = "rec_s=12 words=88 todos=2 title=yes summary=yes saved=yes sent=yes took_s=9"

    def note(self, mac=(GOOD,), awake=30, **change):
        d = {"id": self.ID, "from": "app", "end": "stop", "rec_s": "12.3", "pause_s": "0.0", "lost_ms": "0", "peak_db": "-14", "saved": "yes", **change}
        evs, _ = logwatch.parse([BOOT, DAY + "10:01:20 +85s vnote " + " ".join(f"{k}={v}" for k, v in d.items())])
        with tempfile.TemporaryDirectory() as t:
            f = Path(t) / "puffs-bridge.log"
            f.write_text("".join(f"[10:01:40] vnote-mac id={self.ID} {m}\n" for m in mac) + "[10:02:00] something else\n")
            at = (evs[-1].at + dt.timedelta(minutes=awake)).timestamp()
            os.utime(f, (at, at))
            r = voicenotes.check(evs, voicenotes.mac_notes(f), logwatch.Result(), dt.datetime(2026, 12, 25))
        self.assertEqual(sum(r.seen.values()), 1)
        return "; ".join(h[2] for h in r.hits)

    def test_a_good_note(self):
        self.assertEqual(self.note(), "")
        self.assertEqual(self.note(mac=("rec_s=12 words=88 title=yes saved=yes sent=no", self.GOOD)), "")      # sent on the second try
        self.assertEqual(self.note(mac=(self.GOOD, "todo=1 done=1 saved=yes")), "")
        self.assertEqual(self.note(mac=("saved=no sent=no why=ValueError took_s=3", self.GOOD)), "")      # it failed once, then worked
        self.assertEqual(self.note(mac=(self.GOOD.replace("words=88", "words=59").replace("summary=yes", "summary=no"),)), "")

    def test_what_can_go_wrong_on_puffs(self):
        for change, words in (({"id": "none", "saved": "no"}, "never started"), ({"saved": "no"}, "wasn't saved on Puffs"), ({"end": "card"}, "memory card"),
                              ({"end": "off"}, "turned off"),
                              ({"end": "restart", "peak_db": "-90"}, "restarted in the middle"), ({"end": "restart", "saved": "no"}, "nothing of it was kept"), ({"lost_ms": "1500"}, "lost 1.5 s"), ({"peak_db": "-72"}, "heard nothing")):
            self.assertIn(words, self.note(**change))
        self.assertEqual(self.note(peak_db="-72", rec_s="3.0", mac=("rec_s=3 words=0 title=no saved=yes sent=yes",)), "")      # short and silent: nothing said

    def test_what_can_go_wrong_on_the_mac(self):
        for mac, words in (((), "hasn't collected"), ((self.GOOD.replace("saved=yes", "saved=no"),), "didn't save"), ((self.GOOD.replace("rec_s=12", "rec_s=7"),), "7 s long on the Mac"),
                           ((self.GOOD.replace("words=88", "words=0"),), "no words"), ((self.GOOD.replace("title=yes", "title=no"),), "no title"),
                           ((self.GOOD.replace("summary=yes", "summary=no"),), "no summary"), (("saved=no sent=no why=ValueError took_s=3",), "didn't save"),
                           ((self.GOOD.replace("sent=yes", "sent=no"),), "never got back"), ((self.GOOD, "todo=1 done=1 saved=no"), "to-do")):
            self.assertIn(words, self.note(mac=mac))

    def test_a_finished_note_is_left_alone(self):
        """26 Dec: the first real note was done again three times."""
        self.assertIn("3 more times", self.note(mac=(self.GOOD,) * 4))

    def test_a_mac_that_was_asleep_is_not_blamed(self):
        self.assertEqual(self.note(mac=(), awake=5), "")
        self.assertIsNone(voicenotes.mac_notes("/nowhere/puffs-bridge.log"))

    def test_a_tick_the_mac_never_heard(self):
        evs, _ = logwatch.parse([BOOT, DAY + "10:01:20 +85s vnote todo: the Mac didn't hear it"])
        self.assertIn("didn't reach the Mac", voicenotes.check(evs, None, logwatch.Result()).hits[0][2])


class BetweenRuns(unittest.TestCase):
    def test_trouble_on_a_version_replaced_before_the_next_run_is_still_logged(self):
        """26 Dec: working memory fell to 7 KB after the morning run, and the next version was on before the next one."""
        low = tick("10:30:00", 1805).replace("low 14", "low 7")
        new = DAY + "11:00:00 +5s boot (wake reason 0) build bbbbbbb"
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "history.jsonl").write_text(json.dumps({"at": "2026-12-25 10:10"}) + "\n")
            r = harness.report(d, [BOOT, low, new, tick("11:01:00", 65)], "m", {}, None, dt.datetime(2026, 12, 25, 11, 5))
        i = next(i for i in r["issues"] if i["id"] == "memory_low")
        self.assertEqual((i["status"], i["saw"], i["last"]), ("new", ["Working memory down to 7 KB"], "2026-12-25 10:30"))


class Reader(unittest.TestCase):
    """30 Dec: the current log had a hole and only went back to the evening before: four restarts were missed."""
    NOW = dt.datetime(2026, 12, 25, 12, 0)

    def folder(self, d, days, current=()):
        log = Path(d) / "puffs-battery.log"
        (Path(d) / "battery-days").mkdir()
        for day, lines in days.items():
            (Path(d) / f"battery-days/puffs-battery-{day}.log").write_text("\n".join(lines) + "\n")
        if current:
            log.write_text("\n".join(current) + "\n")
        return log

    def test_days_and_the_current_log_are_one_log_without_repeats(self):
        old, a, b = "2026-12-24 10:00:00 +5s boot (wake reason 0) build aaaaaaa", "2026-12-24 10:01:00 +65s a", DAY + "10:01:00 +86465s b"
        with tempfile.TemporaryDirectory() as d:
            log = self.folder(d, {"2026-12-17": ["2026-12-17 10:01:00 +65s too old"], "2026-12-24": [old, a], "2026-12-25": [b]}, [b, DAY + "10:02:00 +86525s c"])
            got = puffs_run.log_lines(now=self.NOW, places=(Path(d) / "nowhere/puffs-battery.log", log))      # as in the folder VM: the first place isn't there
            self.assertEqual(got, [old, a, b, DAY + "10:02:00 +86525s c"])
            self.assertEqual(puffs_run.log_lines(log), [b, DAY + "10:02:00 +86525s c"])      # --log: only that file
            log.unlink()
            self.assertEqual(puffs_run.log_lines(now=self.NOW, places=(log,)), [old, a, b])
        self.assertIsNone(puffs_run.log_lines(places=(log,)))

    def test_a_day_that_cannot_be_read_is_left_out_and_named(self):
        said = io.StringIO()
        with tempfile.TemporaryDirectory() as d, contextlib.redirect_stdout(said):
            f = Path(d) / "puffs-battery-2026-12-29.log"
            f.write_text("a\n")
            self.assertEqual(puffs_run._read(f), ["a"])
            with unittest.mock.patch.object(Path, "read_text", side_effect=OSError(35, "Resource deadlock avoided")):
                self.assertIsNone(puffs_run._read(f))
        self.assertIn("puffs-battery-2026-12-29.log (Resource deadlock avoided)", said.getvalue())

    def test_a_late_line_goes_back_to_its_own_start(self):
        """29 Dec: drawing 21 of one start was filed behind the next start's drawing 21: "opened twice"."""
        first = ["2026-12-25 18:00:00 +0s boot (wake reason 0) build aaaaaaa", DAY + "10:01:00 +60s drawing 21: revealed in the call, 464 px #t"]
        second = ["2026-12-25 18:30:00 +0s boot (wake reason 0) build bbbbbbb", DAY + "10:31:00 +60s drawing 21: revealed in the call, 464 px"]
        filed = [first[0], DAY + "10:00:07 +7s x", *second, DAY + "10:32:00 +120s y", first[1]]
        self.assertEqual(len(logwatch.run(filed)[0]["drawing_lands"].hits), 1)       # as it was read before
        got = puffs_run.in_order([filed])
        self.assertEqual(got, [first[0], DAY + "10:00:07 +7s x", first[1], *second, DAY + "10:32:00 +120s y"])
        self.assertEqual(logwatch.run(got)[0]["drawing_lands"].hits, [])
        again = got + [DAY + "10:33:00 +180s drawing 21: revealed in the call, 464 px"]
        self.assertEqual(len(logwatch.run(puffs_run.in_order([again]))[0]["drawing_lands"].hits), 1)      # really twice is still found

    def test_lines_with_no_clock_stay_where_they_were(self):
        """After a power loss a start's first lines say "- +0s", the same words every time."""
        dark = ["- +0s boot (wake reason 0) build aaaaaaa", "- +0s reset reason poweron (1)"]
        a, b, c = DAY + "10:00:07 +7s a", DAY + "11:00:07 +7s b", DAY + "11:01:00 +60s c"
        day = [*dark, a, *dark, b, c]
        self.assertEqual(puffs_run.in_order([day, [*dark, b, c]]), day)              # from two files: once for each start
        self.assertEqual(puffs_run.in_order([[*dark, a, *dark, b, DAY + "10:05:00 +300s late", c]]), [*dark, a, DAY + "10:05:00 +300s late", *dark, b, c])
        self.assertEqual(puffs_run.in_order([day + dark, day + dark]), day + dark)   # the clock hasn't come yet
        # 30 Dec: a start's first lines, still UTC, filed again hours later and in two pieces: not a start of tomorrow
        utc = ["2026-12-26 01:00:00 +0s boot (wake reason 0) build bbbbbbb", "2026-12-26 01:00:00 +0s settings memory: 340 of 756 entries free"]
        mine, later = [DAY + "17:00:09 +7s ota: new", DAY + "17:05:00 +300s x"], [DAY + "18:30:09 +7s y", DAY + "18:35:00 +300s z"]
        got = puffs_run.in_order([[*utc, *mine, "2026-12-26 02:30:00 +0s boot (wake reason 0) build ccccccc", *later, utc[1], *later[1:], utc[0], *later]])
        self.assertEqual(got[:4], [*utc, *mine])
        self.assertEqual((len(got), got[-1]), (7, later[1]))
        self.assertEqual(puffs_run.in_order([[*dark, a, *dark, *dark, b]]), [*dark, a, *dark, *dark, b])      # one that died before it came

    def test_the_version_is_the_newest_starts(self):
        """30 Dec: "on Puffs" named a version replaced an hour before."""
        lines = [BOOT, tick("10:01:00", 65), DAY + "11:00:00 +5s boot (wake reason 0) build bbbbbbb", tick("11:01:00", 65)]
        self.assertEqual(logwatch.run(lines)[1]["build"], "bbbbbbb")
        self.assertEqual(logwatch.on_puffs([*logwatch.parse(lines)[0], logwatch.Ev(self.NOW, 9, "late", "aaaaaaa", 1)]), "bbbbbbb")

    def test_a_line_that_comes_after_a_run_is_told_by_the_next(self):
        crash = [DAY + "10:20:00 +5s boot (wake reason 0) build aaaaaaa", DAY + "10:20:00 +5s reset reason panic (4); last crash in task httpd at 0x1"]
        new = [DAY + "11:00:00 +5s boot (wake reason 0) build bbbbbbb", tick("11:01:00", 65)]
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "history.jsonl").write_text(json.dumps({"at": "2026-12-25 09:00"}) + "\n")
            status = lambda r: next((i["status"] for i in r["issues"] if i["id"] == "crash"), None)          # noqa: E731
            self.assertIsNone(status(harness.report(d, [BOOT, *new], "m", {}, None, dt.datetime(2026, 12, 25, 11, 5))))
            self.assertEqual(status(harness.report(d, [BOOT, *crash, *new], "m", {}, None, dt.datetime(2026, 12, 25, 12, 5))), "new")
            log = json.loads((Path(d) / "issues.json").read_text())
            log["crash"].update(status="closed")
            (Path(d) / "issues.json").write_text(json.dumps(log))
            self.assertEqual(status(harness.report(d, [BOOT, *crash, *new], "m", {}, None, dt.datetime(2026, 12, 25, 13, 5))), "closed")      # told once

    def test_trouble_on_a_replaced_version_isnt_hidden_by_the_one_on_puffs(self):
        row = {"id": "x", "title": "t", "state": "problem", "hits": 1, "recent": [{"what": "Crashed (panic, in httpd)"}], "fresh": ["Crashed (panic)"],
               "last": "2026-12-25 11:00", "tests": {"failed": []}}
        log = issues.update({}, {"bugs": [row], "at": "2026-12-25 12:00", "build": "b", "hours": 1})
        self.assertEqual(log["x"]["saw"], ["Crashed (panic, in httpd)", "Crashed (panic)"])


class Watch(unittest.TestCase):
    BAR = "talk bar: 17.5 fps, 158 kpx/fr (28 frames in 1596 ms, max 504 ms, first 87 ms; render 1229 ms: draw 1225, flush wait 4)"

    def evs(self, *lines, build="aaaaaaa"):
        return logwatch.parse([DAY + f"10:00:00 +5s boot (wake reason 0) build {build}", *[DAY + f"10:{s // 60:02d}:{s % 60:02d} +{s + 5}s {x}" for s, x in lines]])[0]

    def causes(self, *lines):
        return [c for m in watch.moments(self.evs(*lines)) for c in m["causes"]]

    def test_a_stop_hidden_by_the_average_is_found(self):
        """29 Dec: the average, 17.5 fps, hid a stop of half a second."""
        self.assertEqual(self.causes((60, self.BAR)), ["stutter: talk bar"])
        self.assertEqual(self.causes((60, "gallery page: 4.3 fps, 1695 kpx/fr (2 frames in 465 ms, max 223 ms, first 223 ms; render 447 ms: draw 447, flush wait 0)")), ["stutter: gallery page"])

    def test_a_stop_between_two_pictures_is_found(self):
        """Since 29 Dec each speed line ends with its longest wait between two pictures: "max" only says how long one took to draw."""
        line = "alerts pull: 30.1 fps, 1189 kpx/fr (27 frames in 900 ms, max 31 ms, first 25 ms; render 600 ms: draw 590, flush wait 10), gap {} ms"
        self.assertEqual((self.causes((60, line.format(149))), self.causes((60, line.format(210)))), ([], ["stutter: alerts pull"]))
        self.assertEqual(self.causes((60, line.format(400).replace("alerts pull", "camera clip"))), [])

    def test_waits_still_fingers_and_clips_are_not_stutters(self):
        for x in ("panel slide: 6.7 fps, 69 kpx/fr (3 frames in 446 ms, max 4 ms, first 4 ms; render 7 ms: draw 7, flush wait 0)",
                  "panel slide: 0.0 fps, 0 kpx/fr (0 frames in 8157 ms, max 0 ms, first -1 ms; render 0 ms: draw 0, flush wait 0)",
                  "messages sheet: 30.0 fps, 251 kpx/fr (16 frames in 464 ms, max 160 ms, first 160 ms; render 154 ms: draw 153, flush wait 1)",
                  "faces preview: 5.2 fps, 92 kpx/fr (9 frames in 1722 ms, max 50 ms, first 50 ms; render 383 ms: draw 382, flush wait 1), gap 211 ms, longest wait: IDLE1 90%",
                  "camera clip: 5.2 fps, 251 kpx/fr (16 frames in 3000 ms, max 260 ms, first 60 ms; render 2154 ms: draw 153, flush wait 1)"):
            self.assertEqual(self.causes((60, x)), [], x)

    def test_choosing_a_face_counts_too(self):
        self.assertEqual(self.causes((60, "picker: drag 50.8 fps (10 in 197 ms), drawn in 4.0 ms each"), (400, "picker: drag 6.8 fps (10 in 1470 ms), drawn in 4.0 ms each")), ["stutter: choosing a face"])

    def test_short_memory_is_found(self):
        mem = "mem alerts closed: internal free {} low 9 largest {} KB; PSRAM free 1041 largest {} KB, pooled 0 KB"
        self.assertEqual(self.causes((60, mem.format(59, 31, 336))), [])
        self.assertEqual(self.causes((60, mem.format(19, 13, 336))), ["fast memory"])
        self.assertEqual(self.causes((60, mem.format(40, 11, 336))), ["fast memory"])
        self.assertEqual(self.causes((60, mem.format(59, 31, 199))), ["slow memory"])
        ask = "psram rescue: 3 failed allocs (last {} B), reserve given, pool empty; free 1105 largest 336 KB"
        self.assertEqual((self.causes((60, ask.format(434312))), self.causes((60, ask.format(8800)))), (["slow memory"], []))
        self.assertEqual(self.causes((60, ask.format(434312).replace("largest 336", "largest 768"))), [])      # rescued: it fits now
        self.assertEqual(self.causes((60, "chime: 58 pieces, gaps 0, worst 0 ms"), (400, "chime: 58 pieces, gaps 2, worst 90 ms")), ["sound: chime"])

    def test_one_cause_is_one_investigation(self):
        now, state = dt.datetime(2026, 12, 25, 11), {}
        ask = "psram rescue: 3 failed allocs (last 434312 B), reserve given, pool empty; free 1105 largest 336 KB"
        first = [(60, ask), (75, self.BAR)]
        got = watch.look(state, self.evs(*first), now)
        self.assertEqual([m["opened"] for m in got], [["slow memory", "stutter: talk bar"]])      # one moment, both causes
        self.assertEqual(watch.look(state, self.evs(*first), now), [])                               # the same lines again
        self.assertEqual(watch.look(state, self.evs(*first, (900, self.BAR)), now), [])              # again, while it's open
        self.assertEqual(state["causes"]["stutter: talk bar"]["times"], 2)
        state["causes"]["stutter: talk bar"].update(status="fixed", fixed="2026-12-25 10:20")
        self.assertEqual(watch.look(state, self.evs(*first, (900, self.BAR)), now), [])
        back = watch.look(state, self.evs(*first, (900, self.BAR), (1800, self.BAR)), now)
        self.assertEqual(([m["opened"] for m in back], state["causes"]["stutter: talk bar"]["came_back"]), ([["stutter: talk bar"]], 1))

    def test_a_late_line_counts_once_and_an_old_one_not_again(self):
        """30 Dec: 40 minutes of the log came an hour late."""
        now, state, line = dt.datetime(2026, 12, 25, 11), {}, "chime: 58 pieces, gaps 2, worst 90 ms"
        late, seen = self.evs((600, self.BAR), (1800, line), (2400, self.BAR)), self.evs((2400, self.BAR))
        watch.look(state, seen, now)
        self.assertEqual([m["opened"] for m in watch.look(state, late, now)], [["sound: chime"]])
        bar = state["causes"]["stutter: talk bar"]
        self.assertEqual((bar["times"], bar["last"]), (2, "2026-12-25 10:40"))       # the late one is older: "last" stays
        self.assertEqual((watch.look(state, late, now), bar["times"]), ([], 2))
        self.assertEqual(watch.look({}, late, now + dt.timedelta(days=2)), [])       # only today and yesterday

    def test_what_was_counted_under_another_version_isnt_counted_again(self):
        """Until 30 Dec a line was known by its version, "unknown" where the log had lost the start."""
        e = self.evs((600, self.BAR))[-1]
        state = {"seen": {watch.sha(f"unknown {e.up} {e.text}"): "2026-12-25"}}
        self.assertEqual(watch.look(state, self.evs((600, self.BAR)), dt.datetime(2026, 12, 25, 11)), [])

    def test_a_cause_nobody_found_is_investigated_the_next_time(self):
        """The 504 ms stop: its cause isn't known, so its next time must not only be counted."""
        now, state = dt.datetime(2026, 12, 25, 11), {}
        watch.look(state, self.evs((60, self.BAR)), now)
        state["causes"]["stutter: talk bar"].update(status="again", fixed="2026-12-25 10:20")
        self.assertEqual([m["opened"] for m in watch.look(state, self.evs((60, self.BAR), (1800, self.BAR)), now)], [["stutter: talk bar"]])

    def test_something_written_into_the_chime_is_found(self):
        """29 Dec: silence was written between the chime's pieces, and the line said "gaps 0"."""
        line = "chime: 58 pieces, gaps 0, worst 0 ms, written in {} of 928 ms"
        self.assertEqual((self.causes((60, line.format(930))), self.causes((60, line.format(1200)))), ([], ["sound: chime"]))

    def test_alerts_drawn_live_is_found_and_screenshots_are_not(self):
        at = "alerts pull begins: UI v2, 11 rows, backdrop gradient, {}, list ready 1 ms"
        self.assertEqual((self.causes((60, at.format("live (no room for its picture)"))), self.causes((60, at.format("one picture in bands")))), (["alerts drawn live"], []))
        ask = "psram rescue: 2 failed allocs (last 434315 B), reserve already out, pool empty; free 1149 largest 424 KB"
        who = "psram rescue: last failed ask {}; since last line internal {} psram {} dma 0 any 0; internal free 63907 largest 31744"
        self.assertEqual((self.causes((60, ask), (60, who.format("internal", 1, 0))), self.causes((60, ask), (60, who.format("psram", 0, 2)))), ([], ["slow memory"]))

    def test_our_own_tests_open_nothing(self):
        self.assertEqual(self.causes((50, "st begin"), (60, self.BAR), (90, "st end: x")), [])
        self.assertEqual(self.causes((50, "psram map callsim end 1: U50"), (60, self.BAR)), [])


class Trends(unittest.TestCase):
    def version(self, build, fps, day="24", low=20):
        r = {"day": f"2026-12-{day}", "build": build, "mode": "use", "awake": 60, "rest": 120, "low": low, "free": 50, "piece": 800, "noroom": 0,
             "wifi": -60, "fps": {"messages": [fps] * 5}}
        return r

    def test_a_slower_version_is_told(self):
        kept = {"rows": [self.version("a", 30), self.version("b", 31), self.version("c", 22, "25")]}
        self.assertEqual(trends.worse(kept, "c"), ["Messages opening is slower in real use: 22 fps, was 30"])
        self.assertEqual(trends.worse(kept, "b"), [])

    def test_the_silent_run_is_kept_apart_from_real_use(self):
        evs, _ = logwatch.parse([BOOT, DAY + "10:01:00 +65s messages sheet: 37.3 fps", DAY + "10:02:00 +125s st begin", DAY + "10:02:10 +135s messages sheet: 20.0 fps",
                                 DAY + "10:03:00 +185s st end: x", DAY + "10:03:10 +195s sheet drawer: 40.0 fps"])
        self.assertEqual({r["mode"]: r["fps"] for r in trends.rows(evs)}, {"use": {"messages": [37.3], "sheet drawer": [40.0]}, "test": {"messages": [20.0]}})

    def test_two_kinds_of_drawer_opening_are_not_compared(self):
        """28 Dec: openings that redraw more in each picture run slower, so a mix of both looked like a slowdown."""
        def opened(at, fps, kpx):
            return [DAY + f"{at} +155s drawer sheet: {fps} fps, {kpx} kpx/fr (15 frames in 510 ms, max 44 ms)", DAY + f"{at} +155s tear: drawer sheet open 15 frames",
                    DAY + f"{at} +155s sheet drawer on v2: {fps} fps (15 frames in 510 ms, max 44 ms; open, settle 29.4 fps)"]
        evs, _ = logwatch.parse([BOOT, *opened("10:02:35", 29.4, 655), *opened("10:02:45", 39.4, 545), *opened("10:02:55", 0.0, 0),
                                 *(x.replace("; open", "; close") for x in opened("10:03:05", 37.3, 92))])
        self.assertEqual([(n, f) for n, f, _ in logwatch.timings(evs)], [("drawer big redraw", 29.4), ("drawer small redraw", 39.4), ("drawer closing", 37.3)])

    def test_an_alerts_pull_timed_from_its_movement_is_a_new_thing(self):
        wait = "alerts pull wait: 93 ms before it moves (gradient 0, list 64, picture 28), 3 of 11 cards made"
        evs, _ = logwatch.parse([BOOT, DAY + "10:02:35 +155s alerts pull: 30.0 fps, 900 kpx/fr (27 frames)", DAY + "10:02:45 +165s " + wait,
                                 DAY + "10:02:45 +165s alerts pull: 40.7 fps, 1189 kpx/fr (27 frames)"])
        self.assertEqual([(n, f) for n, f, _ in logwatch.timings(evs)], [("alerts pull", 30.0), ("alerts moving", 40.7)])

    def test_alerts_waits_and_late_cards_are_flagged(self):
        def hits(*lines):
            evs, _ = logwatch.parse([BOOT, *[DAY + f"10:0{i + 3}:00 +{180 + 60 * i}s {x}" for i, x in enumerate(lines)]])
            return logwatch.speed(evs, logwatch.Result()).hits
        rest = "alerts rest made: 8 cards in 78 ms, {} of them as they came into view, all 1111 ms after the list"
        self.assertEqual(len(hits("alerts pull wait: 93 ms before it moves (gradient 0)", rest.format(0), rest.format(2), rest.format(1))), 0)
        self.assertEqual(len(hits("alerts pull wait: 151 ms before it moves (gradient 0)")), 1)
        self.assertEqual(len(hits(*[rest.format(2)] * 3)), 1)

    def test_the_power_chip_says_who_turned_puffs_off(self):
        def hits(reset, off):
            t = "10:20:00 +"
            evs, _ = logwatch.parse([BOOT, DAY + "10:19:00 +1145s settings", DAY + t + "0s boot (wake reason 0) build aaaaaaa",
                                     DAY + t + f"0s reset reason {reset}", DAY + t + f"0s power chip: on by button, off by {off}, battery 4078 mV"])
            return [h[2] for h in logwatch.restart_loop(evs, logwatch.Result()).hits]
        self.assertEqual(hits("poweron (1)", "button held"), [])
        self.assertEqual(hits("poweron (1)", "0x00"), ["Lost power and restarted (power chip: its battery connection went)"])
        self.assertEqual(hits("poweron (1)", "system voltage low"), ["Lost power and restarted (power chip: system voltage low)"])
        self.assertEqual(hits("sw (3)", "button held"), ["Restarted with no reason in the log"])      # the chip's record is an old one then

    def test_the_face_cards_speeds_are_read(self):
        at = DAY + "10:0{}:00 +{}s picker: "
        opened = [at.format(i, 60 * i) + x for i, x in ((3, "open 36.1 fps (11 in 305 ms)"), (4, "live face2-v1 14.9 fps (49 in 3296 ms), drawn in 12.2 ms each"), (5, "grow 31.6 fps (8 in 253 ms)"))]
        self.assertEqual([(n, f) for n, f, _ in logwatch.timings(logwatch.parse([BOOT, *opened])[0])], [("face cards open", 36.1), ("face on a card", 14.9), ("face cards grow", 31.6)])
        slow = [at.format(i, 60 * i) + "live pip 12.4 fps (49 in 3296 ms)" for i in (3, 4, 5)]
        self.assertEqual(len(only("speed", *slow).hits), 1)
        self.assertEqual(only("speed", *[x.replace("live pip 12.4", "live drawing 5.0") for x in slow]).hits, [])      # a drawing's preview is made for 5

    def test_empty_gallery_tiles_and_full_settings_memory(self):
        def lines(ms):
            return [DAY + f"10:0{i + 3}:00 +{180 + 60 * i}s gallery: scroll showed 4 empty tiles, the longest for {ms} ms, 0 still empty" for i in range(3)]
        self.assertEqual(len(only("speed", *lines(306)).hits), 1)
        self.assertEqual(only("speed", *lines(179)).hits, [])
        room = DAY + "10:00:01 +6s settings memory: {} of 756 entries free"
        self.assertEqual((len(only("memory_low", room.format(60)).hits), only("memory_low", room.format(381)).hits), (1, []))

    def test_faults_puffs_reports_itself(self):
        at = DAY + "10:03:00 +180s "
        hits = lambda x: [h[2] for h in only("own_faults", at + x).hits]          # noqa: E731
        self.assertEqual(hits("vchat: fault: Messages is up with no talking bar and no microphone (phase 2, call 1)"), ["Messages had no talking bar and no microphone"])
        self.assertEqual(hits("notes: fault: the copy gave up (the Mac didn't answer), 3 packs new, 0 gone, 900 ms"), ["The copy of your notes on Puffs gave up partway"])
        self.assertEqual(hits("music: saved groups: not copied (the card didn't take them), 2 until the next restart"), ["Your saved speaker groups couldn't be kept on Puffs"])
        away = at + "music: saved groups: not copied (no answer from the Mac), 1 on Puffs"
        told = lambda *x: [h[2] for h in only("own_faults", away, *x).hits]       # noqa: E731
        self.assertEqual(told(), [])                                              # 30 Dec: the copy on Puffs stays, and it asks again
        self.assertEqual(told("2026-12-26 09:00:00 +82805s music: saved groups: 1 on the Mac, already on Puffs", "2026-12-27 09:00:00 +169205s x"), [])
        self.assertEqual(told("2026-12-27 09:00:00 +169205s x"), ["The Mac didn't answer for a day, so your saved speaker groups weren't refreshed (Puffs keeps its copy)"])
        self.assertEqual(hits("gallery: fault: something private"), ["Puffs reported a fault of its own"])
        for fine in ("vchat: strip back, Messages is up again", "notes: the copy is whole, 14 packs new, 0 gone, 1547 ms", "music: saved groups: 1 on the Mac, already on Puffs"):
            r = only("own_faults", at + fine)
            self.assertEqual((r.hits, sum(r.seen.values())), ([], 1))

    def test_drawings_refused_as_repeats_are_counted(self):
        with tempfile.TemporaryDirectory() as t:
            f = Path(t) / "puffs-bridge.log"
            f.write_text("10:00 other\n10:01 Drawing not made: a repeat of the last one\n")
            self.assertEqual((voicenotes.refused_drawings(f), voicenotes.refused_drawings(Path(t) / "none")), (1, 0))

    def test_a_sample_drawing_made_twice_is_not_a_paid_repeat(self):
        def lines(kb):
            return [DAY + f"10:0{i + 3}:00 +{180 + 60 * i}s drawing (animated) \"a fox\": drawn, 200 in 7059 ms, 1 try, {kb} KB" for i in range(2)]
        self.assertEqual((len(only("drawing_twice", *lines(517)).hits), only("drawing_twice", *lines(0)).hits), (1, []))

    def test_every_timed_screen_has_a_floor_and_a_name(self):
        """28 Dec: closings of the drawer had no floor, so three of them would have stopped the whole log check."""
        line = "sheet drawer on v2: 37.3 fps (9 frames in 300 ms, max 32 ms; close, settle 30.0 fps)"
        evs, _ = logwatch.parse([BOOT, *[x for i in range(3) for x in (DAY + f"10:0{i + 3}:00 +{180 + 60 * i}s drawer sheet: 37.3 fps, 92 kpx/fr (9 frames)",
                                                                       DAY + f"10:0{i + 3}:00 +{180 + 60 * i}s {line}")]])
        self.assertEqual(logwatch.speed(evs, logwatch.Result()).hits, [])
        self.assertLessEqual(set(logwatch.FPS_FLOOR), set(trends.NAMES))

    def test_a_test_image_is_left_out(self):
        kept = trends.merge({}, trends.rows(logwatch.parse([BOOT, DAY + "10:02:35 +155s messages sheet: 40.0 fps"])[0]))
        builds = {r["build"] for r in kept["rows"]}
        self.assertTrue(trends.versions(kept, "use"))
        old, trends.SKIP = trends.SKIP, builds
        try:
            self.assertEqual(trends.versions(kept, "use"), [])
        finally:
            trends.SKIP = old

    def test_a_shorter_log_never_replaces_a_fuller_row(self):
        full, short = self.version("a", 30), dict(self.version("a", 10), rest=1, fps={})
        self.assertEqual(trends.merge({"rows": [full]}, [short])["rows"], [full])

    def test_one_slow_day_is_a_note_and_two_are_a_bug(self):
        kept = {"rows": [self.version("a", 30), self.version("c", 22, "25")]}
        ev = lambda d: [logwatch.Ev(dt.datetime(2026, 12, d, 10), 5, "x", "c", 0)]          # noqa: E731
        first = trends.check(kept, ev(25), logwatch.Result())
        self.assertEqual((len(first.hits), list(first.numbers)), (0, ["c"]))
        self.assertEqual(len(trends.check(kept, ev(26), logwatch.Result()).hits), 1)

    def test_missed_days(self):
        with tempfile.TemporaryDirectory() as d:
            h = Path(d) / "h"
            h.write_text(json.dumps({"at": "2026-12-26 09:50"}) + "\n")
            self.assertEqual(harness.missed(h, dt.datetime(2026, 12, 27, 9, 50)), [])
            self.assertEqual(harness.missed(h, dt.datetime(2026, 12, 29, 9, 50)), ["2026-12-27", "2026-12-28"])

    NOW = dt.datetime(2026, 12, 25, 10, 1, 30)
    free = logwatch.parse([BOOT, tick("10:01:00", 65)])[0][1:]

    def test_nothing_is_sent_once_someone_has_puffs(self):
        """26 Dec: a test's replay was on screen when the person picked Puffs up."""
        self.assertEqual(puffs_run.used(self.free, self.NOW), "")
        for line in (tick("10:01:10", 75, usb=0), tick("10:01:10", 75, taps=2), DAY + "10:01:10 +75s vchat: record screen (from Messages)",
                     DAY + "10:01:10 +75s camera player: Add context or a talk press, to Messages listening (at once)",
                     DAY + '10:01:10 +75s remote: refused "gallery" and the rest for 2 min (the owner: button 3 s ago)'):
            self.assertTrue(puffs_run.used(logwatch.parse([BOOT, line, tick("10:01:20", 85)])[0][1:], self.NOW), line)
        self.assertIn("too old", puffs_run.used(self.free, self.NOW + dt.timedelta(minutes=3)))
        steps, sent = {"gallery": {"title": "g", "times": 0}, "alerts": {"title": "a", "times": 0}}, []
        looks = iter([self.free, logwatch.parse([BOOT, tick("10:01:10", 75, usb=0)])[0][1:]])
        with tempfile.TemporaryDirectory() as d:
            puffs_run.photos(steps, self.NOW, Path(d), lambda cmd, **_: sent.append(cmd[-1]), look=lambda: next(looks), clock=lambda: self.NOW)
        self.assertEqual((sent, steps["alerts"]["shot"]), (["gallery"], "not taken: Puffs left its charger"))

    def test_a_step_with_no_proof_gets_a_screenshot(self):
        steps = {"gallery": {"title": "g", "times": 0}, "drawer": {"title": "d", "times": 2}, "alerts": {"title": "a", "times": 0}}
        with tempfile.TemporaryDirectory() as d:
            asked = []

            def call(cmd, **_):
                asked.append(cmd[-1])
                if cmd[-1] == "gallery":
                    Path(cmd[2]).write_text("x")
            puffs_run.photos(steps, dt.datetime(2026, 12, 26, 10, 0), Path(d), call, look=lambda: self.free, clock=lambda: self.NOW)
        self.assertEqual(asked, ["gallery", "alerts"])
        self.assertEqual((steps["gallery"]["shot"], steps["alerts"]["shot"], "shot" in steps["drawer"]), ("kept", "none came", False))


if __name__ == "__main__":
    unittest.main()
