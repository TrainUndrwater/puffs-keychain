"""Chat-only Watching (owner, 11 Dec 6:18): every conversation about Watching is in
Messages. Source guards for each path, and a model of how alerts are posted into the
chat (each once, in queue order, never into a turn). Made-up alerts only."""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware/main"
WATCH = (FW / "watch.c").read_text()
NAV = (FW / "nav.c").read_text()
MAIN = (FW / "main.c").read_text()
TALK = (FW / "talk.c").read_text()


def body(src, start):
    i = src.index(start)
    return src[i:src.index("\n}\n", i)]


class OldScreensGone(unittest.TestCase):
    def test_no_card_draft_or_conversation_view(self):
        for gone in ("build_card", "build_draft", "cv_bubble", "card_mode", "s_card_q", "s_dr_body",
                     "J_VOICE", "J_ASK", "mic_listen", "/watch/draft"):
            self.assertNotIn(gone, WATCH, gone)

    def test_boot_and_mic_always_the_chats(self):
        self.assertIn("bool watch_wants_boot(void) { return false; }", WATCH)
        self.assertIn("bool watch_listening(void) { return false; }", WATCH)
        self.assertIn("bool watch_working(void) { return false; }", WATCH)


class AlertsInChat(unittest.TestCase):
    def test_badge_opens_messages(self):
        # since 11 Dec 8:13 the badge opens the alert stack; a card opens Messages (test_alert_stack)
        self.assertNotIn("badge_cb", WATCH)   # the badge has no tap (owner, 19 Dec 2:29 PM)
        self.assertIn("nav_chat_show();", body(WATCH, "static void open_alert_messages(const char *id)"))

    def test_alert_is_a_puffs_message_with_no_and_yes(self):
        a = body(NAV, "bool nav_chat_alert3(")
        self.assertIn("bubble(text, false);", a)                 # Puffs' side, the chat's font
        self.assertIn('chat_pill(row, id, no, 0xFF453A)', a)      # every no is red
        self.assertIn('chat_pill(row, id, yes, 0x30D158)', a)     # every yes green
        # never into the middle of a turn: it waits
        self.assertIn("if (s_turn != TURN_NONE || (s_live && s_live_shown < s_live_len))", a)

    def test_spoken_and_marked_shown(self):
        p = body(WATCH, "static void post_alerts(void)")
        self.assertIn('post_job(J_SAY, id, "q&chat=1");', p)    # the bridge notes it was shown
        self.assertIn("if (!*s_open_alert || !nav_chat_settled() || talk_busy()) return;", p)

    def test_tap_greys_both_pills_and_posts_once(self):
        t = body(NAV, "static void chat_pill_cb(lv_event_t *e)")
        self.assertIn("if (!p || s_tap_new) return;", t)
        self.assertIn("lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);", t)
        self.assertIn("app_post(EV_CHAT_TAP, 0);", t)

    def test_tap_is_a_typed_turn(self):
        m = MAIN[MAIN.index("case EV_CHAT_TAP: {"):]
        m = m[:m.index("break;\n            }")]
        self.assertIn("if (talk != TALK_IDLE || audio_note_active())", m)   # never over a turn
        self.assertIn("talk_start_text(word, tid)", m)
        self.assertIn("talk = TALK_WAITING;", m)
        self.assertIn("nav_chat_listen();", m)
        self.assertIn("nav_chat_released();", m)
        self.assertIn("ask_tap_started = true;", m)   # a failure says so, never a quiet false wake
        typed = TALK[TALK.index("if (*s_typed) {"):TALK.index("goto done;", TALK.index("if (*s_typed) {"))]
        self.assertIn('esp_http_client_set_header(c, "X-Puffs-Text", s_typed);', typed)
        self.assertIn('esp_http_client_set_header(c, "X-Puffs-Alert", s_typed_alert);', typed)
        self.assertIn("play_reply(c)", typed)

    def test_watch_proposal_pills_in_chat(self):
        self.assertIn('nav_chat_alert(s_prop_pending, "", "Cancel", "Watch it")', WATCH)
        i = MAIN.index("proposed while in the chat") if "proposed while in the chat" in MAIN else MAIN.index("Cancel / Watch it go under it")
        self.assertIn("watch_propose(wid, talk_heard(), talk_result_plan());", MAIN[i:i + 400])


class WatchingApp(unittest.TestCase):
    def test_rows(self):
        # iOS redesign 10 (owner approved 12 Dec): the app lists your watches only; a tap on
        # one still opens its page (alerts live in the Alerts list, opened from the badge)
        self.assertIn("s_list_page = 2;", body(WATCH, "static void wcard_cb(lv_event_t *e)"))

    def test_pause_and_delete(self):
        self.assertIn('button(br, 170, 64, COL_BTN, w->paused ? "Resume" : "Pause", pause_cb, NULL)', WATCH)
        self.assertIn('button(br, 170, 64, COL_NO, "Delete", delete_cb, NULL)', WATCH)
        self.assertIn('post_job(J_ACT, id, now_paused ? "pause" : "resume");', body(WATCH, "static void pause_cb"))
        self.assertIn('post_job(J_ACT, id, "stop");', body(WATCH, "static void delete_cb"))

    def test_new_watch_goes_to_chat(self):
        n = body(WATCH, "static void new_watch_cb(lv_event_t *e)")
        self.assertIn("nav_chat_show();", n)
        self.assertIn('nav_chat_alert("new", "What should I keep an eye on?', n)

    def test_settings_kept(self):
        for key in ('"todo"', '"drafts"'):
            self.assertIn(key, WATCH)
        self.assertNotIn("Your inboxes", WATCH)             # new mail isn't checked anymore (30 Dec)
        self.assertIn("static void every_cycle_cb", WATCH)


class PostingModel(unittest.TestCase):
    """post_alerts, one call per watch_tick: only the alert opened from the stack,
    once Messages is open and no turn is on; nav_chat_alert3 refuses mid-turn
    (then it waits, still pending)."""

    def run_ticks(self, opened, queue, ticks):
        pending, chat = opened, []
        for open_, busy, turn in ticks:
            if not pending or not open_ or busy:
                continue
            if pending not in queue:   # answered or gone meanwhile
                pending = None
                continue
            if turn:
                continue
            chat.append(pending)
            pending = None
        return chat

    def test_only_the_opened_one_once(self):
        ticks = [(False, False, False), (True, True, False), (True, False, True), (True, False, False), (True, False, False)]
        self.assertEqual(self.run_ticks("w2", ["w1", "w2", "w3"], ticks), ["w2"])

    def test_gone_meanwhile_posts_nothing(self):
        self.assertEqual(self.run_ticks("w9", ["w1"], [(True, False, False)] * 3), [])

    def test_model_matches_source(self):
        p = body(WATCH, "static void post_alerts(void)")
        self.assertIn("if (!strcmp(s_d.items[i].id, s_open_alert))", p)
        gone = p[p.index("if (!*id) {"):]
        self.assertIn("s_open_alert[0] = 0;\n        return;", gone[:gone.index("\n    }\n")])
        self.assertIn('else if (cam ? !nav_chat_camera(id, title, sub, when, true) : !nav_chat_alert3(id, q, no, yes, "Ask")) return;', p)   # refused: still pending
        self.assertLess(p.index("nav_chat_alert3("), p.index("s_open_alert[0] = 0;\n    mark_posted(id);"))

if __name__ == "__main__":
    unittest.main()
