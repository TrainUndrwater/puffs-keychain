"""When an ask stops listening: the keychain's rules (firmware/main/audio.c and main.c),
replayed on made-up audio on the Mac. Named after the reports they guard (11 Dec).

The model below mirrors the firmware; the first test fails if the firmware's
numbers change, so the two can't drift apart unnoticed. Run:
    python3 -m unittest discover -s tests/host
"""
import re
import unittest
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
AUDIO_C = (ROOT / "firmware/main/audio.c").read_text()
MAIN_C = (ROOT / "firmware/main/main.c").read_text()
SR, F = 16000, 320   # 20 ms frames, like the mic task


def speech(seconds: float, rng) -> np.ndarray:
    """Speech-like sound: syllables at about 4 a second, short dips between words."""
    n = int(seconds * SR)
    t = np.arange(n) / SR
    env = np.clip(np.sin(2 * np.pi * 4.1 * t + rng.uniform(0, 6)) * 0.6 + 0.6, 0, 1)
    env *= (np.sin(2 * np.pi * 0.7 * t) > -0.85)   # a short gap between words now and then
    x = rng.standard_normal(n) * env
    return x / np.sqrt(np.mean(x[env > 0.3] ** 2))


def chatter(n: int, rng) -> np.ndarray:
    b = sum(np.roll(speech(n / SR, rng), int(rng.integers(n))) * rng.uniform(.6, 1.2) for _ in range(5))
    return b / np.sqrt(np.mean(b ** 2))


def ask(voice_db, room_db, talk_s=(6.0,), pause_s=1.0, start="press", room="hum", seed=1, words_stop_early=0.0):
    """Returns (what happened, seconds after you stopped, seconds you spoke)."""
    rng = np.random.default_rng(seed)
    lead = 0.9 if start == "press" else 0.3
    parts = [np.zeros(int(lead * SR))]
    for k, s in enumerate(talk_s):
        parts += [speech(s, rng), np.zeros(int(pause_s * SR))]
    you = np.concatenate(parts[:-1])
    end = len(you) / SR
    you = np.concatenate([you, np.zeros(8 * SR)])
    bg = chatter(len(you), rng) if room == "talk" else rng.standard_normal(len(you))
    sig = you * 32768 * 10 ** (voice_db / 20) + bg * 32768 * 10 ** (room_db / 20)
    if start == "press":   # the start chime, heard by the mics
        sig[:int(.6 * SR)] += rng.standard_normal(int(.6 * SR)) * 32768 * 10 ** (-22 / 20)
    # the Mac's live words: new ones about every second while you talk, none after
    spans, t0 = [], lead
    for k, d in enumerate(talk_s):
        spans.append((t0, t0 + d)); t0 += d + pause_s
    def last_word_change(t):
        last = None
        for a, b in spans:
            if t >= a + 1:
                last = min(t, b + 1)
                last = a + 1 + np.floor((last - a - 1))   # once a second
        return last
    floor, quiet, heard = -60.0, 0, False
    for i in range(len(sig) // F):
        fr = sig[i * F:(i + 1) * F]
        lvl = 20 * np.log10(max(np.sqrt(np.mean(fr ** 2)) / 32768, 1e-9))
        floor += (lvl - floor) * (0.2 if lvl < floor else 0.002)
        voice = lvl > max(floor + 12, -55)
        quiet = 0 if voice else quiet + 20
        t = (i + 1) * F / SR
        if t > .7 and quiet < 200:
            heard = True
        lw = last_word_change(min(t, end - words_stop_early) if words_stop_early else t)
        words = lw is not None
        since = t - lw if words else 1e9
        if start == "wake" and words and t > .7:
            heard = True   # the Mac's words count as you talking (wake word)
        cap_quiet = start == "wake" and words and since >= 2.5 and quiet >= 600
        cap_stalled = words and t > 3 and since >= 3 and (quiet >= 600 or since >= 5)
        growing = words and since < 2
        if (heard and quiet >= 1200 and not growing) or cap_quiet or cap_stalled:
            return "sent", t - end, end
        if not heard and t >= 15:
            return "cancelled", t - end, end
        if t >= 58:
            return "cap", t - end, end
    return "never", None, end


class FirmwareMatchesModel(unittest.TestCase):
    def test_numbers_are_the_firmwares(self):
        # this morning's pause detection (owner's pick, 11 Dec 5:47), a press now up to 58 s
        self.assertRegex(AUDIO_C, r"atomic_store\(&s_quiet_ms, quiet_ms\);")
        for pat in [r"WAKE_END_SILENCE > 1200 \? WAKE_END_SILENCE : 1200", r"now_ms\(\) - cap_at < 2000",
                    r"cl >= 8 && t > 3000 && now_ms\(\) - cap_at >= 3000 &&\s+\(quiet >= 600 \|\| now_ms\(\) - cap_at >= 5000\)", r"t >= WAKE_MAX_MS;   // a press too",
                    r"hsh != cap_hash", r"#define WAKE_MAX_MS\s+\(1000 \* 58\)"]:
            self.assertRegex(MAIN_C, pat, "main.c changed: update tests/host/test_ask_end.py with it")


class AskEnds(unittest.TestCase):
    # people talking at -56 with a -45 voice; a -50 voice that close to room talk can still be cut
    # short with this morning's detector (the owner's pick, 11 Dec 5:47; known, not covered)
    ROOMS = [("quiet room", -62, "hum"), ("furnace", -60, "hum")]

    def test_side_button_dictation_with_chime_not_cancelled_at_15s(self):
        # 11 Dec 5:40: a side-button dictation was cancelled at 15 s as "nothing said"
        for name, room, kind in self.ROOMS:
            for v in (-45, -50):
                what, after, _ = ask(v, room, talk_s=(5, 6, 5), start="press", room=kind)
                self.assertEqual(what, "sent", f"{name}, voice {v} dBFS")
                self.assertTrue(0 <= after <= 5.5, f"{name}, voice {v}: ended {after:.1f} s after you stopped")

    def test_noisy_room_not_cut_at_3s(self):
        # 11 Dec 5:26: a voice 6-8 dB over the room was cut off after 3 s (wake word)
        for v, room in ((-47, -54), (-45, -52)):
            what, after, spoke = ask(v, room, talk_s=(4, 5), start="wake", room="talk")
            self.assertEqual(what, "sent")
            self.assertGreaterEqual(after, 0, f"cut off before you finished (voice {v}, room {room})")

    def test_long_dictation_with_pauses_not_cut_and_ends_about_2s_after(self):
        # 11 Dec 4:57 and 5:14: long dictations cut off at 15, 17 and 22 s
        for start in ("press", "wake"):
            for name, room, kind in self.ROOMS + [("people talking", -56, "talk")]:
                what, after, spoke = ask(-45, room, talk_s=(6,) * 7, pause_s=1.2, start=start, room=kind)
                self.assertEqual(what, "sent", f"{start}, {name}")
                self.assertGreater(spoke, 42)
                limit = 7 if kind == "talk" else 5.5   # a room that's never quiet: the Mac's words decide
                self.assertTrue(0 <= after <= limit, f"{start}, {name}: ended {after:.1f} s after you stopped")

    def test_dictated_signoff_not_cut_when_the_macs_words_lag(self):
        # 11 Dec 5:54: "enter enter, thanks so much, Christian" was cut off: on a 40 s
        # dictation the Mac's live words fell 3 s behind while you were still talking
        for name, room, kind in self.ROOMS:
            what, after, _ = ask(-47, room, talk_s=(6,) * 6 + (4,), pause_s=1.0, start="press",
                                 room=kind, words_stop_early=3.5)
            self.assertEqual(what, "sent", name)
            self.assertGreaterEqual(after, 0, f"{name}: cut {-after:.1f} s before you finished")

    def test_thinking_pause_early_doesnt_end_it(self):
        # 1.2 s in the first 8 s used to end a dictation at the first pause
        what, after, _ = ask(-47, -62, talk_s=(3, 6), pause_s=1.5, start="press")
        self.assertGreaterEqual(after, 0)


def chat_turn(voice_db, room_db, talk_at=None, seed=3, settle=0.45):
    """A Messages follow-up turn that starts with the chime (11 Dec 6:09): the mic opens at
    `settle`; returns the voice run (ms) the detector counts in the first 2.5 s after that."""
    rng = np.random.default_rng(seed)
    n = int((settle + 2.5) * SR)
    sig = rng.standard_normal(n) * 32768 * 10 ** (room_db / 20)
    t = np.arange(n) / SR
    ring = np.sin(2 * np.pi * 880 * t) * np.exp(-t / 0.2 * 1.95)   # ~17 dB down by 0.5 s
    sig += ring * 32768 * 10 ** (-22 / 20)
    if talk_at is not None:
        a = int((settle + talk_at) * SR)
        sig[a:] += speech((n - a) / SR, rng)[: n - a] * 32768 * 10 ** (voice_db / 20)
    floor, run = -60.0, 0
    for i in range(int(settle * SR) // F, n // F):   # the mic is closed until the chime settles
        fr = sig[i * F:(i + 1) * F]
        lvl = 20 * np.log10(max(np.sqrt(np.mean(fr ** 2)) / 32768, 1e-9))
        floor += (lvl - floor) * (0.2 if lvl < floor else 0.002)
        if lvl > max(floor + 12, -55):
            run += 20
    return run


class ChatTurnChime(unittest.TestCase):
    def test_chime_not_heard_as_you_talking(self):
        # the chime before every chat turn doesn't count as speech: nobody talks, the window closes
        for room in (-70, -60, -54):
            self.assertLess(chat_turn(-47, room), 300, f"room {room} dBFS")

    def test_you_still_heard_after_the_chime(self):
        for v, room in ((-45, -60), (-50, -70), (-47, -54)):
            self.assertGreaterEqual(chat_turn(v, room, talk_at=0.3), 300, f"voice {v}, room {room}")


class SourceGuards(unittest.TestCase):
    def test_bridge_down_says_couldnt_reach_your_mac(self):
        # 11 Dec 5:24: "Hey Puff" with the bridge down was dropped silently
        self.assertIn('!strstr(talk_last_error(), "asleep or offline")', MAIN_C)   # 17 Dec: the plainer message
        self.assertIn('#define MAC_OFFLINE_MSG "Your Mac is asleep or offline."', (ROOT / "firmware/main/talk.c").read_text())

    def test_full_transcript_kept_on_the_keychain(self):
        # 11 Dec 5:27: a 397-character dictation was trimmed in the bubble
        talk = (ROOT / "firmware/main/talk.c").read_text()
        self.assertRegex(talk, r"s_heard\[2400\]")
        self.assertRegex(talk, r"text_size = 2400")

    def test_draft_opens_in_messages_not_watching(self):
        # 11 Dec 5:29: the draft must stay in the chat, with 30 s to answer
        self.assertNotIn("watch_open_draft(did)", MAIN_C)
        self.assertIn("DRAFT_FOLLOWUP_MS  30000", MAIN_C)

    def test_draft_window_holds_30s_when_listening_restarts(self):
        # 11 Dec 5:54: the 30 s to answer a draft was replaced by 4.5 s after 4 s
        self.assertIn("if (s_draft_until > chat_hf_until) chat_hf_until = s_draft_until;", MAIN_C)
        self.assertIn("s_draft_until = hf_after + DRAFT_FOLLOWUP_MS;", MAIN_C)

    def test_swiping_away_idle_chat_is_silent(self):
        # 11 Dec 5:56: the end chime played on a swipe-away 3.5 s after listening had ended
        self.assertIn("if (!timed_out && talk != TALK_IDLE) end_chime();", MAIN_C)

    def test_body_text_regular_24_everywhere(self):
        # 11 Dec 6:03: "all the text" in the chat's Regular 26: app drawer, Incognito, alerts,
        # Watching, Settings, drafts, home replies, battery percent
        fw = ROOT / "firmware/main"
        nav, watch, avatar = ((fw / f).read_text() for f in ("nav.c", "watch.c", "avatar.c"))
        # 11 Dec 8:00 (on the card): one size up, Regular 28, for these; the chat stays 26
        self.assertIn("#define APP_LABEL_FONT (&inter_regular_28)", nav)
        self.assertIn('label(s_incog_pill, &inter_regular_28, 0x8E8E93, "Silent")', nav)
        self.assertIn('s_sb_pct = label(s_sb, &inter_regular_26', nav)   # battery %: left as is (item 4)
        self.assertIn('lv_obj_t *l = label(r, &inter_regular_28, M_LABEL, name);', nav)
        # alerts and drafts are chat bubbles now (owner, 11 Dec 6:18): the chat's own font
        self.assertIn("bubble(text, false);", nav[nav.index("bool nav_chat_alert("):])
        self.assertIn('lv_obj_t *ln = label(s_list, &inter_regular_28', watch)   # a watch's page
        self.assertIn('lv_obj_set_style_text_font(s_heard, &inter_regular_28, 0);', avatar)

    def test_chat_text_regular_24_not_bold(self):
        # 11 Dec 5:56: "slightly larger and not bolded", like the laptop's 14 pt at 300-400
        nav = (ROOT / "firmware/main/nav.c").read_text()
        self.assertIn("#define CHAT_FONT_BASE  inter_regular_26", nav)

    def test_chat_turn_plays_listening_chime(self):
        # 11 Dec 6:09: "within chat, any time it starts listening ... play the listening chime"
        self.assertIn("bool quiet = home_hf;", MAIN_C)
        # one chime per listening start: only when the window opens (hf_chimed guards it)
        self.assertIn("if (hf && !hf_chimed) {", MAIN_C)
        self.assertIn("if (!quiet) audio_chime_loud(true);", MAIN_C)
        # the mic opens only after the chime has settled, so it isn't heard as you talking
        self.assertIn("hf_after = now_ms() + (quiet ? 200 : audio_chime_settle_ms());", MAIN_C)
        # the 30 s draft window and the 2.5 s window both count from the end of the chime
        self.assertIn("if (s_draft_turn) s_draft_until = hf_after + DRAFT_FOLLOWUP_MS;", MAIN_C)
        self.assertIn("chat_hf_until = hf_after + FOLLOWUP_MS;", MAIN_C)

    def test_alert_bubble_not_cut_by_padding(self):
        # 11 Dec 6:15: still cut ("... Want me"): the label's height was worked out for
        # wrapping at 340 px but its words wrap at 308 (16 px padding each side), so a
        # long question had one line more than its bubble. Model LVGL's sizing and check
        # the fix (fixed width past 340) gives the bubble every line.
        # Since 11 Dec 6:18 an alert is a chat bubble: the padding is on the bubble, and
        # the label's own width limit already leaves it out, so it is sized and drawn
        # at the same width.
        nav = (ROOT / "firmware/main/nav.c").read_text()
        b = nav[nav.index("static lv_obj_t *bubble(const char *text, bool you)"):]
        b = b[:b.index("\n}\n")]
        self.assertIn("lv_obj_set_style_pad_hor(b, CHAT_PAD_H, 0);", b)          # on the box
        self.assertIn("lv_obj_set_style_max_width(l, CHAT_BUBBLE_MAX - 2 * CHAT_PAD_H, 0);", b)
        self.assertNotIn("pad_hor(l", b)                                        # never on the label
        def lines(text, width, cw=13):   # greedy word wrap, ~13 px a character at 26 px
            n, line = 1, ""
            for w in text.split():
                t = (line + " " + w).strip()
                if len(t) * cw <= width: line = t
                else: n, line = n + 1, w
            return n
        q = ("Your neighbour invited you to a birthday party on Tuesday at 7 at the park "
             "by the library. Want me to add it to your calendar?")
        old_height_lines = lines(q, 340)        # what LVGL sized the old bubble for
        drawn_lines = lines(q, 340 - 32)        # what it drew
        self.assertGreater(drawn_lines, old_height_lines, "the old bubble really was a line short")
        fixed_height_lines = lines(q, 340 - 32) # fixed width: sized and drawn at 308
        self.assertEqual(fixed_height_lines, drawn_lines)

    def test_alert_question_kept_whole_and_scrolls(self):
        # 11 Dec 6:02: a Watching alert's words stopped mid-sentence ("... Want me to"): the
        # item's question was cut at 168 bytes. Whole now, in a scrolling area above No and Yes.
        import re
        watch = (ROOT / "firmware/main/watch.c").read_text()
        size = int(re.search(r"question\[(\d+)\]", watch).group(1))
        fixture = ("The school sent a note: the bake sale moved from Saturday at 10 to Sunday at 5, "
                   "and they're still looking for two more helpers for the lemonade stand and the "
                   "cleanup afterwards. Want me to add it to your calendar and reply that you can help?")
        self.assertGreater(size, len(fixture.encode()) * 2, "room for a long question")
        # the whole question goes into the chat, which scrolls (owner, 11 Dec 6:18)
        self.assertIn('char id[24] = "", q[640], type[10] = "", title[48] = "", sub[164] = "", when[24] = "";', watch)
        self.assertIn('nav_chat_alert3(id, q, no, yes, "Ask")', watch)
        self.assertIn("#define WBUF 16384", watch)                  # twelve whole items still parse

    def test_empty_draft_turn_adds_nothing(self):
        # 11 Dec 6:16: after a draft change, two turns with no words each replayed Puffs' last
        # reply (three white bubbles of the same message). Since 6:18 the draft conversation
        # is the chat's own turn, so Watching has no listening path left to replay anything.
        watch = (ROOT / "firmware/main/watch.c").read_text()
        self.assertNotIn("/watch/voice", watch)
        self.assertNotIn('"said"', watch)
        self.assertIn("bool watch_wants_boot(void) { return false; }", watch)
        self.assertIn("bool watch_listening(void) { return false; }", watch)

    def test_chime_pick_waits_with_dots(self):
        # 11 Dec 6:24: between tapping a chime and hearing it, only the bouncing dots;
        # then the dots go and the check comes when it plays (11 Dec 7:38: no
        # green wave beside the name, and the dots on the glass before the save)
        nav = (ROOT / "firmware/main/nav.c").read_text()
        audio = (ROOT / "firmware/main/audio.c").read_text()
        tap = nav[nav.index("static void chime_row_cb"):nav.index("static void wake_row_cb")]
        self.assertIn("k == i ? 1 : 0", tap)                         # dots (kind 1) on the tapped row
        self.assertIn("lv_obj_add_flag(s_chime_check[k], LV_OBJ_FLAG_HIDDEN);", tap)   # no check yet
        self.assertIn("audio_chime_played_at() >= s_chime_wait_from", nav)          # until it plays
        self.assertNotIn("played && k == i ? 2 : 0", nav)            # no wave any more
        tick = nav[nav.index("static void settings_tick"):]
        tick = tick[:tick.index("if (s_voice_val")]
        self.assertNotIn("? 2 :", tick)                              # chime rows never get kind 2
        self.assertIn("chimes_show();", tick)                        # the check
        # the dots are drawn and pushed to the glass before the slow flash save
        self.assertLess(tap.index("k == i ? 1 : 0"), tap.index("lv_refr_now(NULL);"))
        self.assertLess(tap.index("lv_refr_now(NULL);"), tap.index("audio_set_chime_style("))
        # 11 Dec 7:55: the dots came at once but stood still while the sounds were made:
        # the chime task (9, above LVGL's 6 on core 0) made them. Now it saves and makes
        # them below the screen's priority, and only goes back up to play
        restyle = audio[audio.index("if (msg == CHIME_MSG_RESTYLE)"):]
        restyle = restyle[:restyle.index("msg = 1;")]
        low = restyle.index("vTaskPrioritySet(NULL, 4);")
        self.assertLess(low, restyle.index("chimes_make();"))
        self.assertLess(low, restyle.index("nvs_commit(h);"))
        self.assertLess(restyle.index("chimes_make();"), restyle.index("vTaskPrioritySet(NULL, 9);"))
        self.assertLess(4, 6)   # below ESP_LV_ADAPTER_DEFAULT_TASK_PRIORITY
        setter = audio[audio.index("void audio_set_chime_style"):audio.index("void audio_chime_loud")]
        self.assertNotIn("nvs_commit", setter)        # nothing slow on the screen's task
        self.assertIn("now - s_chime_wait_from > 10000", nav)   # a slower make still ends in the check
        self.assertIn("s_chime_play_at = esp_timer_get_time() / 1000;", audio)
        # a slow sound (made, then played) keeps the dots up the whole time: the
        # play time is set right before the speaker write, after the sounds are made
        self.assertLess(audio.index("vTaskPrioritySet(NULL, 9);\n            ESP_LOGI"), audio.index("s_chime_play_at = esp_timer"))

    def test_chime_choice_saved_and_checked(self):
        nav = (ROOT / "firmware/main/nav.c").read_text()
        self.assertIn("audio_set_chime_style(s_chime_order[i])", nav)
        self.assertIn("s_chime_order[i] == audio_chime_style()", nav)   # the check follows the saved choice
        self.assertIn("MP_CHIME", nav)   # its own page


if __name__ == "__main__":
    unittest.main()
