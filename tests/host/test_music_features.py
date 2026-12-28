"""Music: one cheap check per feature or fix the owner asked for (owner, 16 Dec 7:03 PM: "every new
light feature gets a small test to ensure that it made it into some larger branch"). Each check
fails if a merge or another thread's work drops that change. Deeper tests live in test_music.py;
where one already covers a feature fully, the line here names it. Add a line with every new
Music feature, in the same commit. Run by tools/preflash.sh."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
MUSIC = (FW / "music.c").read_text()
LOGIC = (FW / "music_logic.c").read_text()
DIRECT = (FW / "sonos_direct.c").read_text()
PARSE_H = (FW / "sonos_parse.h").read_text()
NAV = (FW / "nav.c").read_text()


def body(src, start):
    i = src.index(start)
    return src[i:src.index("\n}\n", i)]


def has(test, src, *needles):
    for n in needles:
        test.assertIn(n, src, n)


class MusicFeatures(unittest.TestCase):
    def test_home_only_when_playing_and_snooze(self):   # 12 Dec 9:47 PM (test_music: HomeOpen)
        has(self, LOGIC, 'if (snoozed) w = "you left Music";', '!strcmp(state, "playing")')
        has(self, MUSIC, "music_home_open(n->state, n->transport, others, s_snz.on, &why)",
            "music_snooze_start(&s_snz, playing_now(), w);")

    def test_recent_92_covers_lead_122(self):   # 13 Dec: bigger covers, margins both sides
        has(self, MUSIC, "#define THUMB_N 92", "#define THUMB_INSET 14", "#define THUMB_GAP 16",
            "ui_card_set_lead(c, THUMB_INSET + THUMB_N + THUMB_GAP);", 'fetch_pic(want, "92", THUMB_N, false)')

    def test_ios_now_playing_and_controls(self):   # proposed-17 / proposed-20
        has(self, MUSIC, "#define ART_N   140", "round_btn(pg, 233, NP_CTRL_Y, NP_PLAY_D, 0xFFFFFF, LV_SYMBOL_PLAY",
            "round_btn(pg, 233, CT_TRANSPORT_Y, CT_PLAY_D, 0xFFFFFF, LV_SYMBOL_PLAY", "LV_SYMBOL_SHUFFLE", "LV_SYMBOL_LOOP")

    def test_volume_panel_and_fold(self):   # the Volume panel folds out of Controls' pill
        has(self, MUSIC, "static void vp_show(bool open, float v)", "static bool s_vp_folding;",
            'glow_label(s_vp_title, &inter_semibold_24, 0xFFFFFF, "Volume");',
            "if (rg && s_d->now.nmem > 1) vp_show(true, 0);")   # a tap on the ring (Controls' volume row is gone)

    def test_volume_panel_percent_on_every_row(self):   # each speaker's own %
        has(self, MUSIC, "if (master) pill_make(s, s_vp_list, VP_COL_W, 66, 56, true, &inter_semibold_24, name, true);",
            "else pill_make(s, s_vp_list, VP_COL_W, 56, 56, false, &inter_semibold_22, name, true);",
            "if (sl >= 0 && *s->room && s_nsl > 1) vp_master_follow();")

    def test_speakers_sheet(self):   # 27 Dec: the room chip, above the cover, opens one Speakers sheet in place
        # of the room picker and the Speakers page; a name controls its group, the circle adds or removes the room
        has(self, MUSIC, "if (!s_swiped) pick_show(true); }", "label(s_chip, &lv_font_montserrat_16, 0xFFFFFF, LV_SYMBOL_DOWN);",
            's_spk_list = list_page(s_pick, "Speakers", "Tap a name to control it", NULL);',
            "pressable(c, room_pick_cb, (void *)(intptr_t)r);", "pressable(hit, room_cb, (void *)(intptr_t)r);",
            'post_job(J_ROOM, "select", name);', 'post_job(J_ROOM, "toggle", s_d->rooms[i].name);',
            "pick_build(panel);", "if (pressed && mode == D_NONE && pick_open()) { mode = D_IGNORE; return; }",
            "music_order_selected(sel, s_d->nr, ord);", "#define SHEET_DOT_HIT 58")
        pick = MUSIC[MUSIC.index("static void room_pick_cb(lv_event_t *e)"):]
        pick = pick[:pick.index("\n}\n")]
        self.assertIn("pick_show(false);", pick)                   # the name: control it, and the sheet closes
        self.assertNotIn('"toggle"', pick)                         # nothing regroups
        tog = MUSIC[MUSIC.index("static void room_cb(lv_event_t *e)"):]
        tog = tog[:tog.index("\n}\n")]
        self.assertNotIn("pick_show(", tog)                        # the circle: the sheet stays
        self.assertIn("s_d->now.nmem = on + (s_d->rooms[i].selected ? 1 : -1);", tog)   # the chip's "+ N" at once
        self.assertNotIn("PG_SPEAKERS", MUSIC)                      # no Speakers page, no dot of its own
        self.assertNotIn("s_pick_list", MUSIC)                      # no second picker
        self.assertIn('{ "Now playing", "Controls", "Recent" }', MUSIC)

    def test_chip_above_the_cover(self):   # 27 Dec: it was too easy to hit next to play / pause
        h = (FW / "music_logic.h").read_text()
        chip, art = int(re.search(r"#define NP_CHIP_Y +(\d+)", h).group(1)), int(re.search(r"#define NP_ART_Y +(\d+)", h).group(1))
        self.assertLess(chip, art)
        band = MUSIC[MUSIC.index("static bool ring_band(lv_point_t p)"):]
        self.assertIn("lv_obj_t *own[] = { s_chip,", band[:band.index("\n}\n")])   # the ring's band leaves the chip its taps

    def test_volume_ring(self):   # 270 degrees around the glass, its sweep the group's limit
        has(self, MUSIC, "ring_build(pg);", "d.start_angle = RING_START;", "d.opa = RING_TRACK_OPA * s_ring_fade / 255;",
            "#define RING_TRACK_OPA 56", "lv_obj_add_event_cb(s_ring, ring_no_hit, LV_EVENT_HIT_TEST, NULL);",
            "ring_set(s_d->now.ok ? music_vol_to_pos_cap(s_d->now.volume, VOL_CAP) : -1);",
            "int v = v_now = music_ring_hold_vol(v_begin, r_ds, VOL_CAP);",
            "int g = music_ring_gesture(p0.x, p0.y, dx, dy, ms);", "lv_obj_invalidate_area(s_ring, &a);",
            "if (rg && s_d->now.nmem > 1) vp_show(true, 0);", "s_vg_num = label(p, &inter_semibold_150_vol, 0xFFFFFF, \"0%\");")
        self.assertNotIn("lv_arc_create", MUSIC)
        self.assertNotIn("transform_scale", MUSIC[MUSIC.index("// ---- the volume ring"):MUSIC.index("// ---- the side buttons in Music")])
        h = (FW / "music_logic.h").read_text()
        has(self, h, "#define RING_R        218", "#define RING_W        8", "#define RING_W_HELD   16", "#define RING_SPAN     2700")

    def test_room_limits_fetched(self):   # the speakers answer the state, so the Mac's limits are asked for on their own
        has(self, MUSIC, 'n = request("/music/limits", HTTP_METHOD_GET, buf, MBUF, 3000);', "caps_take(j);",
            "if (lj) caps_take(lj);", "if (!limits_asked) { limits_asked = true; post_job(J_LIMITS, NULL, NULL); }")
        shown = body(MUSIC, "void music_shown(void)")
        self.assertIn("post_job(J_LIMITS, NULL, NULL);", shown)

    def test_room_limits_never_hold_up_music(self):   # asked on the music worker; opening only queues it
        shown = body(MUSIC, "void music_shown(void)")
        self.assertNotIn("request(", shown)
        self.assertNotIn("/music/limits", shown)
        self.assertIn("xQueueSend(s_q, &j, 0)", body(MUSIC, "static bool post_job("))   # never waits for room
        w = body(MUSIC, "static void worker(void *arg)")
        self.assertIn("case J_LIMITS:", w)
        self.assertIn('request("/music/limits"', w)

    def test_room_limits_quiet_when_the_mac_is_off(self):
        w = body(MUSIC, "static void worker(void *arg)")
        self.assertIn("j.k != J_RECENTS && j.k != J_LIMITS)", w)           # no "didn't answer" line
        self.assertIn("if (j.k != J_CARD && j.k != J_LIMITS) next_state", w)   # nor a later state poll
        self.assertIn("cJSON *lj = n > 0 ? cJSON_Parse(buf) : NULL;", w)    # no answer: nothing parsed

    def test_room_limits_keep_the_last_known(self):   # NVS at start; only a new line that parses replaces it
        t = body(MUSIC, "static void caps_take(const cJSON *j)")
        self.assertIn("if (!cJSON_IsString(lim) || !strcmp(lim->valuestring, s_caps_line) || !sp_caps_set(lim->valuestring)) return;", t)
        self.assertIn("nvs_set_str(h, CAPS_NVS_KEY, s_caps_line);", t)
        self.assertIn("if (nvs_get_str(h, CAPS_NVS_KEY, s_caps_line, &len) != ESP_OK || !sp_caps_set(s_caps_line)) s_caps_line[0] = 0;", MUSIC)

    def test_recent_plays_where_music_is(self):   # a Recent tap plays on the room Music controls now, both ways
        w = body(MUSIC, "static void worker(void *arg)")
        p = w[w.index("case J_PLAY: {"):w.index("case J_ROOM:")]
        has(self, p, "here_room(here, sizeof(here));", 'snprintf(henc, sizeof(henc), "&room=%s", enc);',
            'snprintf(path, sizeof(path), "/music/play?id=%s%s", j.v, henc);',
            "*here ? sd_play(s_play_uri, s_play_meta, here, NULL) : sd_play(s_play_uri, s_play_meta, s_play_room, s_play_group)",
            "!(mac_tried && s_last_status == 0)")   # the double-play guard stays
        self.assertEqual(p.count('"/music/play?id=%s%s"'), 2)   # the Mac first, and the Mac after the speakers
        self.assertNotIn("/music/play?id=%s\"", p)
        h = body(MUSIC, "static void here_room(char *out, size_t n)")
        has(self, h, 'if (sd_ready() && *sd_room()) { snprintf(out, n, "%s", sd_room()); return; }', "s_d->now.room")
        self.assertNotIn("SetVolume", p)
        # its grey line names no old room
        self.assertIn('music_rec_line(line, sizeof(line), m->kind, "", m->ago);', body(MUSIC, "static void rec_fill(void)"))

    def test_side_buttons_in_music(self):   # top +2, bottom -2, the power hold puts it back; elsewhere as before
        hv = (FW / "hw_volume.c").read_text()
        has(self, hv, "if (nav_music_on_top()) return true;", "if (!s_to) s_to = nav_music_on_top() ? 2 : 1;",
            "if (to == 2) { music_hw_volume(arg); return; }", "if (s_to == 2) { music_hw_volume(arg); return; }")
        has(self, (FW / "nav.c").read_text(), "bool nav_music_on_top(void)")
        has(self, MUSIC, "void music_hw_volume(int ev)", "for (int i = 0; i < abs(steps); i++) nv = music_btn_vol(nv, steps > 0 ? 1 : -1, VOL_CAP);",
            "if (end == 2 && s_btn_before >= 0 && s_btn_before != v) {", "if (s_btn_pending && now_ms() - s_btn_sent > 300) {",
            "btn_build(panel);", "lv_async_call(btn_cb, NULL);")
        has(self, (FW / "music_logic.h").read_text(), "#define MUSIC_BTN_STEP 2")
        lg = (FW / "hw_volume_logic.h").read_text()
        self.assertIn("HWVOL_POWER_HOLD_MS", lg)   # the top button's 3 s stop and undo is kept

    def test_volume_cap_25_every_path(self):   # 45 for every room, a room of its own up to 60
        has(self, PARSE_H, "#define SONOS_VOL_MAX  45", "#define SONOS_VOL_CEIL 60", "bool sp_caps_set(const char *line);",
            "int sp_room_cap(const char *room);", "void sp_vol_plan(const int *cur, const int *caps, int n, int target, int *out);")
        has(self, MUSIC, "v = *room ? sp_vol_clamp(v, sp_room_cap(room)) : sp_vol_clamp(v, s_vol_cap);",
            "music_pos_to_vol_cap(pos, slider_cap(s))", "static int slider_cap(const slider_t *s) { return *s->room ? sp_room_cap(s->room) : VOL_CAP; }",
            "if (v_now != v_begin) send_volume(", 'const cJSON *lim = JS(j, "volume_limits");', "#define CAPS_NVS_KEY \"sonos_caps\"")
        has(self, DIRECT, "v = sp_vol_clamp(v, group_cap(z));", "sp_vol_plan(cur, caps, n, v, nv);",
            "v = v > sp_vol_cap(cap) ? sp_vol_from(v, volume_of(z->ip), cap) : sp_vol_clamp(v, cap);", "v = v > sp_vol_cap(cap) ? sp_vol_from(v, volume_of(m->ip), cap) : sp_vol_clamp(v, cap);", 'jki(&b, "volume_max", group_cap(z));')
        self.assertNotIn('"SetGroupVolume"', DIRECT)   # each group member by its own SetVolume, within its own limit
        self.assertNotIn("s_vol_cap", DIRECT)          # every Mac-off set goes by the rooms' own limits

    def test_chat_card_fields_and_cover_retry(self):   # 16 Dec: the Spotify-style card, covers that come late
        has(self, MUSIC, "#define MC_H      120", "#define CARD_N  92", "static void cc_want(const char *id)",
            "if (!got_job) cc_fetch_due();",
            'fetch_pic(s_ccw[i].id, "92", CARD_N, true)',
            "static void mc_btn_cb(lv_event_t *e)")

    def test_now_playing_220_fallback(self):   # 13 Dec: a bridge without 176 still gives art
        has(self, MUSIC, 'if (!fetch_pic(want, "140", ART_N, false))')

    def test_long_art_links_fit(self):   # 16 Dec 6:37 PM: Sonos Radio art, "&s=176" was cut off
        n = int(re.search(r"static char url\[(\d+)\];", MUSIC).group(1))
        self.assertGreaterEqual(n, 1300)
        has(self, MUSIC, "if (w >= (int)sizeof(url))")

    def test_white_semibold_small_text(self):   # 16 Dec 5:47 PM: grey hard to read
        self.assertNotIn("inter_regular_17", MUSIC)
        has(self, MUSIC, "glow_label(l, &inter_semibold_17, 0xFFFFFF, subtitle)",
            "lv_obj_set_style_text_opa(front, LV_OPA_COVER, 0);",   # 19 Dec: the shadow's 35% no longer greys the white
            "lv_obj_set_style_text_color(ui_card_sub_label(c), lv_color_hex(0xFFFFFF), 0)")

    def test_home_page(self):   # 20 Dec: the Home page went, a pull down goes home (test_music: SonosHasNoHomeButton)
        has(self, MUSIC, "enum { PG_NOW = 0, PG_CTRL = 1,", "s_cur = PG_NOW;   // it always opens on Now playing", "void music_left_by_hand(void)")
        has(self, NAV, "music_left_by_hand();", "panel_leave(466);")
        has(self, LOGIC, "#define PAGES  3")

    def test_follow_finger_library(self):   # 17 Dec 4:37 PM (test_music: FollowFingerKeepsSwipes)
        has(self, MUSIC, "ui_page_follow(s_vp_list);", "ui_scroll_rubber(l);", "list_settle();")

    def test_recent_tap_instant(self):   # 19 Dec 7:55 AM (test_music: RecentTapFeelsInstant)
        has(self, MUSIC, "s_pend.on = i < s_d->nrec;", "xQueueSendToFront(s_q, &j, 0)", "#define MAC_DOWN_MS 30000",
            "#define FAST_POLL_EVERY 400")
        has(self, DIRECT, "#define QUEUE_ADD_MS 10000")

    def test_recent_tap_mac_first(self):   # 20 Dec 12:22 PM (test_music: RecentTapFeelsInstant)
        has(self, MUSIC, "#define MAC_FRESH_MS 60000", "if (mac_fresh()) {", "if (!played && !mac_tried) {")

    def test_covers_small_and_kept(self):   # 20 Dec 4:35 PM (test_music: CoversSmallAndKept)
        has(self, MUSIC, '"&f=jpg"', "music_ring_get(&s_jpg", "static bool jpg_decode(", "want[SP_ART_URL]")
        has(self, PARSE_H, "#define SP_ART_URL 512")

    def test_glow_on_gradient_text(self):   # text over the cover's colours keeps its soft shadow
        has(self, MUSIC, "#define SHADOW_OPA  90", "static lv_obj_t *glow_label(lv_obj_t *par",
            "glow_init(panel, 0);")


if __name__ == "__main__":
    unittest.main()
