"""The Live app (owner, 21 Dec 2026): in the build, hangs up when you leave, and shares the mics and speaker with nothing."""
import re
import unittest
from pathlib import Path

M = Path(__file__).resolve().parents[2] / "firmware" / "main"
rd = lambda f: (M / f).read_text()


class LiveApp(unittest.TestCase):
    def test_in_the_build_with_its_voices(self):
        c, a = rd("CMakeLists.txt"), rd("live_app.c")
        for f in ("live.c", "live_logic.c", "live_rtc.c", "live_app.c"):
            self.assertIn(f'"{f}"', c)
            self.assertTrue((M / f).exists(), f)
        # no Live tile (owner, 21 Dec 12:53 PM): its icon stays on disk, out of the build
        self.assertTrue((M / "icon_live.c").exists())
        self.assertNotIn('"icon_live.c"', c)
        # one list on each side, same voices, same order; it fits Settings' rows, and live.c has no list of its own
        ids = re.findall(r'\{ "(\w+)", "\w+" \}', a[a.index("VOICES[] = {"):a.index("#define VOICES_N")])
        self.assertEqual(ids, ["marin", "gleam", "meridian", "pearl", "cedar"])   # saved by place: only ever add at the end
        mac = (M.parents[1] / "companion" / "puffs_live.py").read_text().split("\nVOICES = {")[1].split("}")[0]
        self.assertEqual(re.findall(r'"(\w+)": "', mac), ids)
        self.assertLessEqual(len(ids), int(re.search(r"#define VOICE_ROWS (\d+)", rd("nav.c")).group(1)))
        self.assertLess(max(map(len, ids)), int(re.search(r"s_voice\[(\d+)\]", rd("live.c")).group(1)))
        for v in ids[1:]:
            self.assertNotIn(f'"{v}"', rd("live.c"))
        self.assertIn("default y", rd("Kconfig.projbuild").split("config PUFFS_LIVE_VOICE")[1].split("help")[0])

    def test_no_live_app_panel(self):   # owner, 21 Dec 12:53 PM: Live is the AI page's OpenAI side, not a drawer app
        nav = rd("nav.c")
        for gone in ("live_open_panel", "s_livep", "icon_live", "TILE_LIVE", "liveapp_"):
            self.assertNotIn(gone, nav)
        show = nav[nav.index("static bool show_do(const char *what)"):]
        self.assertNotIn('"live"', show[:show.index("\n}\n")])   # the "live" show command went with the app
        hid = rd("live_app.c").split("void liveapp_hidden(void)")[1]
        self.assertIn("live_stop();", hid)
        for f in ("live_voice_count", "live_voice_name", "live_voice_get", "live_voice_set", "live_voice_id"):   # kept: Voice and calls use them
            self.assertIn(f, rd("live_app.h"))

    def test_nothing_else_talks_during_a_call(self):
        main = rd("main.c")
        i = main.index("if (live_busy()) {   // a live call has the mics")
        self.assertLess(i, main.index("if (ev.type == EV_PTT_START && ev.arg == 3 && take_on)"))
        self.assertIn("live_chat_again();", main[i:i + 240])
        self.assertIn("!talk_busy() && !live_busy() && !audio_incognito()", rd("watch.c"))
        self.assertIn("if (audio_incognito() || talk_busy() || atomic_exchange(&s_busy, true)) return false;", rd("live.c"))

    def test_the_key_is_never_built_in(self):
        # 21 Dec 6:59-7:00 PM the owner let Puffs keep a copy of the Mac's key for calls while the Mac is off
        # (tests/host/test_mac_off_calls.py). It comes only from the Mac at run time: never in the build or a setting,
        # and only live.c's call by itself talks to OpenAI with it
        for f in ("live.c", "live_app.c", "live_logic.c", "live_rtc.c", "live_kit.c", "live_kit_logic.c"):
            t = rd(f)
            for bad in ("sk-", "CONFIG_PUFFS_OPENAI"):  # puffs-allow-secret (names only)
                self.assertNotIn(bad, t, f)
            if f != "live.c":
                for bad in ("api.openai.com", "Bearer"):  # puffs-allow-secret (names only)
                    self.assertNotIn(bad, t, f)
        self.assertEqual(rd("live.c").count("api.openai.com"), 1)   # OPENAI_SESSIONS, the one place

    def test_everything_goes_back_after_a_call(self):
        t = rd("live.c")
        end = t[t.index("done:"):]
        for need in ("sync_http_done(&seal);", "live_rtc_close();", "esp_http_client_cleanup(c);",
                     "s_ring = (live_ring_t){ 0 };", "audio_live(NULL);"):   # its buffers are kept (test_call_ram.py)
            self.assertIn(need, end)

    def test_a_call_logs_its_memory_and_keeps_small_blocks_out_of_internal_ram(self):
        t = rd("live.c")
        task = t[t.index("static void live_task("):t.index("bool live_start(")]
        self.assertLess(task.index("mem_begin();"), task.index("psram_top_alloc("))
        self.assertLess(task.index("s_ring = (live_ring_t){ 0 };"), task.index("mem_end(in0);"))
        call = t[t.index("static bool run_link("):t.index("static void live_task(")]
        at = [call.index(s) for s in ('mem_stage("open")', 'mem_stage("connect")', 'mem_stage(again ? "again" : "talk")')]
        self.assertEqual(at, sorted(at))
        self.assertIn("heap_caps_malloc_extmem_enable(SMALL_IN_CALL);", t)
        end = t[t.index("static void mem_end("):]
        end = end[:end.index("\n}\n")]
        for need in ("minimum_free_size_stop();", "extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL);", 'use_log_keep("live mem:'):
            self.assertIn(need, end)

    def test_no_update_or_clip_fetch_starts_in_a_call(self):
        # 26 Dec: an offer in a call or a talk is turned down with the reason (ota_inuse_logic.h)
        self.assertIn('app && !strcmp(app, "Music"), live_busy(),\n                   talk_busy(), camplay_busy(), audio_note_active()))', rd("ota.c"))
        self.assertIn("!talk_busy() && !live_busy() && !app_on_battery()", rd("watch.c"))


class GptVoice(unittest.TestCase):
    """Settings > Sound & voice > Voice > GPT (owner's mock-up, 21 Dec 2026): the talk button starts a live call, in Messages."""

    def test_off_until_turned_on_and_kept(self):
        v = rd("voices.c")
        get = v[v.index("bool voices_gpt(void)"):v.index("unsigned voices_gpt_rev(")]
        self.assertIn("uint8_t v = 0;", get)          # nothing saved: off
        self.assertIn('nvs_get_u8(n, "gptvoice", &v)', get)
        self.assertIn('nvs_set_u8(n, "gptvoice", now)', v[v.index("void voices_gpt_tick("):])

    def test_gpt_off_never_starts_a_call(self):
        c = rd("live_chat.c")
        press = c[c.index("bool live_chat_press(const char *from)"):c.index("static void turn_done")]
        gate = "if (!voices_gpt() || audio_incognito() || (!sync_connected() && !sync_enabled())) return false;"
        self.assertLess(press.index(gate), press.index("live_start("))
        m = rd("main.c")
        i = m.index("live_chat_press(woke")
        self.assertIn("voices_gpt()) {", m[i - 500:i])
        starts = [f.name for f in M.glob("*.c") if "live_start(" in f.read_text() and f.name != "live.c"]
        self.assertEqual(sorted(starts), ["live_app.c", "live_chat.c"])   # nothing else can start a paid call

    def test_a_video_or_an_alert_goes_into_the_call_only_if_the_mac_allows_that_kind(self):
        c = rd("live_chat.c")
        press = c[c.index("bool live_chat_press(const char *from)"):c.index("static void turn_done")]
        gate = "if (talk_about_alert() && !(nav_chat_camera_has(talk_about_id()) ? mac_live_video() : mac_live_alerts())) return false;"
        self.assertLess(press.index(gate), press.index('live_start(live_voice_id(), from, talk_about_id())'))
        self.assertLess(press.index("live_start("), press.index("talk_ask_about(NULL);"))   # Claude still gets it if no call starts
        self.assertIn('s_live_video = cJSON_IsTrue(cJSON_GetObjectItem(cJSON_GetObjectItem(root, "live"), "video"));', rd("mac_status.c"))
        self.assertIn('s_live_alerts = cJSON_IsTrue(cJSON_GetObjectItem(cJSON_GetObjectItem(root, "live"), "alerts"));', rd("mac_status.c"))
        self.assertIn('s_about[0] ? "&about=" : ""', rd("live.c"))

    def test_words_said_while_it_connects_are_kept(self):
        t = rd("live.c")
        task = t[t.index("static void live_task("):]
        self.assertLess(task.index("s_early = big ? (live_early_t)"), task.index("audio_live(on_mic);"))
        self.assertLess(task.index("audio_live(NULL);"), task.index("s_early.buf = NULL;"))
        self.assertIn("bool up = atomic_load(&s_mic_run);", t)
        self.assertIn("live_early(&s_early, q ? hush : x, n, up, out)", t)
        press = rd("live_chat.c")
        # 27 Dec: the chime first, its cushion in the speaker's queue (100 ms at most), then the call and its mic
        self.assertLess(press.index("audio_chime(true);"), press.index("live_start("))
        self.assertLess(press.index("audio_chime_cushion("), press.index("live_start("))

    def test_the_strip_is_up_for_the_whole_call_and_lets_touches_through(self):
        c, v = rd("live_chat.c"), rd("voicechat.c")
        self.assertEqual((c.count("voicechat_live(true);"), c.count("voicechat_live(false);")), (1, 1))
        self.assertIn("(s_call && !s_hanging && (chat || s_call_home));", v)
        self.assertIn("live_puffs_level(&puffs)", v)
        off = v[v.index("static void overlay_off(void)\n{"):]
        self.assertIn("call_look(false);", off[:off.index("\n}\n")])
        self.assertIn("(voicechat_moving() && !live_busy())", rd("nav.c"))   # new bubbles still slide up

    # the owner's mock-up "Live voice in Messages", approved 21 Dec 11:14 AM
    def body(self, src, head):
        self.assertIn(head, src)
        f = src[src.index(head):]
        return f[:f.index("\n}\n")]

    def test_your_words_are_faint_then_float_up_as_a_message(self):
        n, c = rd("nav.c"), rd("live_chat.c")
        self.assertIn("if (faint) { s_faint = s_you; live_look(s_you, LV_OPA_60); }", self.body(n, "void nav_chat_live_you(const char *all, bool faint)"))
        self.assertNotIn("lv_obj_set_style_opa(", self.body(n, "static void live_look("))      # a see-through group is slow
        self.assertIn("if (live_pause(&s_turns, now_ms())) nav_chat_live_sent();", c)
        sent = self.body(n, "void nav_chat_live_sent(void)")
        self.assertLess(sent.index("live_solid();"), sent.index("follow();"))
        # nothing stays faint: an answer, the next message, and the end of the call each make it solid
        for f in ("static void start_reply(void)\n{", "void nav_chat_live_break(void)", "void nav_chat_live_done(void)", "void nav_chat_live_call(bool on)"):
            self.assertIn("live_solid();", self.body(n, f))
        self.assertIn("s_faint ? 0 : LIVE_FLOAT_PX);", n)
        # the list moves as one, so one thing animates however many messages show
        for f in ("static void live_solid(void)", "void nav_chat_live_sent(void)", "static void live_look("):
            self.assertNotIn("lv_anim", self.body(n, f))
        self.assertIn("if (t == LIVE_TURN_NEXT)", c)

    def test_the_strip_says_who_speaks_and_hangs_up_in_orange(self):
        v = rd("voicechat.c")
        self.assertIn("c565(s_call && live_speaking() ? VC_PUFFS_RGB : VC_STRIP_RGB)", v)
        self.assertIn("#define VC_PUFFS_RGB VC_STRIP_RGB", v)   # white while Puffs speaks (owner, 21 Dec 7:04 PM)
        self.assertNotIn("F2C894", v.replace("warm 0xF2C894 from", ""))
        look = self.body(v, "static void call_look(bool on)")
        self.assertIn("hide(s_send_go, true);", look)                                      # never the arrow
        self.assertIn("hide(s_send_end, false);", look)                                    # a white square
        self.assertIn("lv_obj_set_style_bg_color(s_send, lv_color_hex(VC_STOP), 0);", look)   # in every turn (22 Dec 9:23 PM)
        self.assertRegex(v, r"#define VC_STOP +0xFF9F0A")
        self.assertIn("s_send = circle(s_ov, VC_STOP_D, VC_STOP);", v)   # 68 px in the glass bar (27 Dec)
        end = self.body(v, "static void rec_end(int64_t now)")
        self.assertIn('meas_end("live call screen", now);', end)
        self.assertIn("leave_begin(now); return;", end)
        self.assertIn("if (s_phase == VC_LEAVE && (listening || now - s_t0 > VC_RISE_MS)) overlay_off();", v)

    def test_the_call_leaves_a_line_that_it_ended(self):
        n, c = rd("nav.c"), rd("live_chat.c")
        self.assertNotIn("Live • GPT", n)   # (owner, 21 Dec 11:59 AM: "get rid of GPT Live within messages")
        self.assertIn('"%sCall ended", n', c)   # no length (30 Dec)
        self.assertNotIn("Call ended •", c)
        self.assertEqual((c.count("nav_chat_live_call(true);"), c.count("nav_chat_live_call(false);")), (1, 1))
        press = self.body(c, "bool live_chat_press(const char *from)")
        self.assertLess(press.index("voicechat_live(true);"), press.index("nav_chat_live_call(true);"))   # the strip, then Messages behind it
        self.assertIn("settle(SHEET_CHAT, true);", self.body(n, "void nav_chat_live_open(void)"))        # the shared sheet
        flush = self.body(n, "static void notes_flush(void)   // display lock held\n{")
        # owner, 21 Dec 11:31 AM: more space above it, and white
        self.assertIn("chat_row(s_note_call ? KIND_CALL : KIND_LINE);", flush)
        self.assertIn("uint32_t c = s_light ? 0x000000 : 0xFFFFFF;", flush)
        self.assertIn("regroup();", flush)
        self.assertIn("k == KIND_CALL ? CHAT_GAP_CALL", n)
        self.assertIn("nav_chat_call_over(s_why);", c)             # a cancelled question can't take it away

    def test_a_weather_card_comes_in_a_call_and_the_words_go_on_under_it(self):
        self.assertIn("type == 'F' && n", rd("live.c"))
        self.assertIn("nav_chat_live_card(card); free(card);", rd("live_chat.c"))
        n = rd("nav.c")
        self.assertIn("nav_chat_weather(json);", self.body(n, "void nav_chat_live_card(const char *json)"))
        self.assertIn("if (s_turn != TURN_REPLYING || !s_live) start_reply();", self.body(n, "void nav_chat_live_say(const char *more)"))
        # but after a weather card its words are only spoken (22 Dec 9:03 AM: test_media_bubble WeatherTurnIsSpokenNotTyped)
        self.assertIn("if (s_said_by_card) { bsp_display_unlock(); return; }", self.body(n, "void nav_chat_live_say(const char *more)"))

    def test_a_call_leaves_time_for_buzzes_and_for_messages_to_move(self):
        prio = lambda f, name: int(re.search(r'"%s", [^;]*?NULL, (\d+),' % name, rd(f)).group(1))  # noqa: E731
        self.assertGreater(prio("haptic.c", "haptic"), prio("live_rtc.c", "livertc"))
        self.assertGreater(prio("haptic.c", "haptic"), prio("audio.c", "capture"))
        self.assertIn("if ((!s_call || !nav_chat_glide_off()) && !s_folding) strip_step(now, !chat && !s_in_chat);", rd("voicechat.c"))   # (27 Dec: with the face frames on home)

    def test_gpts_voice_is_as_loud_as_the_macs(self):
        c = rd("live.c")
        self.assertLess(c.index("live_level(&s_level, out, FRAME);"), c.index("audio_play(out, FRAME);        // waits"))   # (silence after a Stop that sent plays unlevelled)
        self.assertIn("live level: came at", c)

    def test_the_ways_a_call_ends_or_goes_on_match_a_question(self):
        c, l, m, v = rd("live_chat.c"), rd("live.c"), rd("main.c"), rd("voicechat.c")
        again = c[c.index("void live_chat_again(void)"):]
        self.assertIn("if (s_on && !s_sending && live_hush())", again[:again.index("\n}\n")])       # a press cuts in before it hangs up
        self.assertIn("atomic_load(&s_loud_at) <= SPEAKING_MS;", l)                      # also between two words
        self.assertIn("if (!live_speaking()) return false;", l)
        self.assertIn('live_chat_stop("the stop square");', v)              # the square: sends unanswered words (out of sight), else hangs up
        self.assertIn('if (audio_incognito()) { why("Silent is on', l)
        fail = c[c.index("nav_chat_live_fail(s_why);"):][:200]
        self.assertIn("audio_error_cue();", fail)
        self.assertIn('ui_micro_buzz("Error", false);', fail)
        self.assertIn("bool woke = ev.type == EV_WAKE_WORD && ev.arg == 0;", m)
        self.assertIn("now_ms() - s_since > WAKE_ALONE_MS) live_stop();", c)            # misheard: no call left running

    def test_what_a_lookup_did_shows_as_after_a_question(self):
        l, c, w, m, n = rd("live.c"), rd("live_chat.c"), rd("watch.c"), rd("main.c"), rd("nav.c")
        self.assertIn('if (cJSON_IsTrue(cJSON_GetObjectItem(j, "added")))', l)
        self.assertIn("if (wid && strlen(wid) < sizeof(s_prop))", l)                 # a missing field changes nothing
        self.assertIn("if (live_added()) { nav_talk_home_open(\"added\"); ui_micro_added(233, 196); }", c)
        x = c[c.index("static void extras_in(void)"):]
        self.assertLess(x.index("watch_propose_gone();"), x.index("watch_propose(s_prop,"))
        self.assertIn('post_job(J_ACT, id, yes ? "confirm" : "cancel")', w)
        i = m.index("if (live_chat_tap(tid, word)) break;")
        self.assertLess(i, m.index("talk_start_text(word, tid)"))                    # never a question on top of a call
        self.assertIn("lv_obj_has_flag(b, LV_OBJ_FLAG_CLICKABLE)) { lv_obj_delete(row);", n)
        self.assertIn("if (s_then_id[0]) nav_chat_tap_inject(s_then_id, s_then_word);", c)

    def test_each_side_keeps_its_own_voice(self):
        self.assertIn('nvs_set_u8(n, "livevoice", i)', rd("live_app.c"))
        nav = rd("nav.c")
        cb = nav[nav.index("static void voice_cb(lv_event_t *e)"):]
        cb = cb[:cb.index("\n}\n")]
        self.assertIn("else if (voices_gpt()) { live_voice_set(i); voices_gpt_hello(i); }", cb)
        self.assertLess(cb.index("live_voice_set(i)"), cb.index("voices_pick(i);"))
        for n in ("return voices_gpt() ? live_voice_count() : voices_count();",
                  "return voices_gpt() ? live_voice_get() : voices_shown_current();"):
            self.assertIn(n, nav)

    def test_a_sample_is_asked_for_once_and_never_in_silent(self):
        v = rd("voices.c")
        f = v[v.index("void voices_gpt_hello(int i)\n"):]
        self.assertIn("if (s_busy || audio_incognito() || talk_busy() || live_busy()", f[:f.index("\n}\n")])
        self.assertIn("if (s_hello >= 0) {", f[:f.index("\n}\n")])   # one at a time; the newest tap is next
        self.assertIn('"Couldn\'t play %s"', v)
        self.assertIn("/live/hello?voice=%s", v)

    def test_the_switch_is_on_the_ai_page(self):   # owner, 21 Dec 12:53 PM: two check rows on Settings > AI
        nav = rd("nav.c")
        ai = nav[nav.index('m_title(pg, "AI", true);'):nav.index("// SOUND & VOICE: Volume")]
        for n in ('"Mac + Anthropic"', '"Voices run on your Mac"', '"OpenAI"', '"Live voice, like a phone call"',
                  "lv_obj_add_event_cb(r, voice_side_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);", "s_voice_say = label(pg,"):
            self.assertIn(n, ai)
        self.assertLess(ai.index('"Mac + Anthropic"'), ai.index("s_voice_say = label(pg,"))   # the status line under them
        voice = nav[nav.index('m_title(vp, "Voice", true);'):][:300]
        self.assertIn('m_group(vp, "MAC VOICES")', voice)
        self.assertNotIn("voice_side_cb", voice)
        self.assertNotIn("m_switch(r, voices_gpt())", nav)
        self.assertNotIn("s_voice_pick", nav)
        self.assertIn('voices_gpt() ? "OPENAI VOICES" : "MAC VOICES"', nav)
        self.assertIn("ai_checks_show();", nav[nav.index("static void voices_show(void)"):])   # the check follows what's saved
        self.assertIn('set_if_changed(s_ai_val, voices_gpt() ? "OpenAI" : "Anthropic");', nav)
        f = nav[nav.index("static void voice_side_cb(lv_event_t *e)"):]
        self.assertIn("voices_ask_gpt(gpt);", f[:f.index("\n}\n")])

    # owner, 21 Dec 11:24 AM: one main switch, the Mac's; the keychain asks for a change and follows what the Mac says
    @staticmethod
    def part(s, head):
        f = s[s.index(head):]
        return f[:f.index("\n}\n")]

    def test_the_main_switch_is_the_macs_both_ways(self):
        v, s = rd("voices.c"), rd("mac_status.c")
        self.assertIn('if (model) voices_gpt_from_mac(!strcmp(model, "gpt"));', s)          # an older Mac says nothing: no change
        task = self.part(v, "static void model_task(void *arg)")
        self.assertIn('"/model?use=gpt" : "/model?use=claude"', task)
        self.assertIn("voices_gpt_rev() != s_voice_rev", rd("nav.c"))                      # the page follows while it's open
        # these run on tasks with their stacks in PSRAM: a flash read or write there crashes
        for f in (task, self.part(v, "void voices_gpt_from_mac(bool on)")):
            self.assertNotIn("nvs_", f)
            self.assertNotIn("voices_gpt()", f)
        self.assertIn("voices_gpt_tick();", rd("main.c"))

    def test_a_refused_switch_stays_put_and_says_why(self):
        task = self.part(rd("voices.c"), "static void model_task(void *arg)")
        self.assertIn('bool ok = now && !strcmp(now, want ? "gpt" : "claude");', task)
        self.assertIn("if (ok) s_gpt = want;\n    else snprintf(s_gpt_say", task)
        self.assertIn("now && say ? say :", task)

    def test_gpt_picked_before_the_mac_had_the_switch_is_handed_over_once(self):
        v = rd("voices.c")
        self.assertIn("if (!s_moved || s_gpt_want >= 0 || s_gpt == on) return;", self.part(v, "void voices_gpt_from_mac(bool on)"))
        tick = self.part(v, "void voices_gpt_tick(void)")
        self.assertIn("s_moved = kept || !voices_gpt();", tick)
        self.assertLess(tick.index("model_ask(true);"), tick.index('nvs_set_u8(m, "gptmoved", 1)'))
        self.assertIn("if (now) s_moved = true;", self.part(v, "static void model_task(void *arg)"))   # no answer: asked again

    def test_leaving_messages_hangs_up_and_it_never_closes_itself_mid_call(self):
        self.assertIn('else if (s_opened && !s_sending) { s_you_ended = true; live_stop_by("Messages put away"); }', rd("live_chat.c"))
        nav = rd("nav.c")
        for fn in ("static void chat_idle_tick(void)", "static bool screens_busy(void)"):
            body = nav[nav.index(fn):]
            self.assertIn("live_busy()", body[:body.index("\n}\n")])

    def test_a_video_ends_the_call(self):
        w = rd("watch.c")
        h = w[w.index("void watch_hush(void)"):]
        self.assertIn("live_stop_by(\"a video's sound\");", h[:h.index("\n}\n")])

    def test_turns_go_into_the_history(self):
        c = rd("live_chat.c")
        self.assertIn('nav_chat_end(s_you[0] ? s_you : "(not heard)", s_puffs)', c)
        self.assertIn("live_chat_tick();", rd("main.c"))
        self.assertIn('"live_chat.c"', rd("CMakeLists.txt"))

    def test_the_log_has_times_and_no_words(self):
        t = rd("live.c")
        for n in ('use_log_keep("live call: from %s, offer', 'use_log_keep("live end: gaps', "psram low %u"):
            self.assertIn(n, t)
        for ln in t.splitlines():
            if "use_log(" in ln:
                self.assertNotRegex(ln, r"s_words|s_piece|sdp")


if __name__ == "__main__":
    unittest.main()
