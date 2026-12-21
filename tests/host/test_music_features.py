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
        has(self, MUSIC, "#define ART_N   176", "round_btn(pg, 233, 368, 76, 0xFFFFFF, LV_SYMBOL_PLAY",
            "round_btn(pg, 233, 214, 112, 0xFFFFFF, LV_SYMBOL_PLAY", "LV_SYMBOL_SHUFFLE", "LV_SYMBOL_LOOP")

    def test_volume_panel_and_fold(self):   # the Volume panel folds out of Controls' pill
        has(self, MUSIC, "static void vp_show(bool open, float v)", "static bool s_vp_folding;",
            'glow_label(s_vp_title, &inter_semibold_24, 0xFFFFFF, "Volume");',
            "if (sl == -1 && !vp_open()) vp_show(true, 0);")

    def test_volume_cap_25_every_path(self):   # 15 Dec: "cap the volume at 25%"
        has(self, PARSE_H, "#define SONOS_VOL_MAX 25")
        has(self, MUSIC, "v = sp_vol_clamp(v, s_vol_cap);", "music_pos_to_vol_cap(pos, VOL_CAP)",
            "if (v_now != v_begin) send_volume(", "sd_set_vol_cap(s_vol_cap);")
        self.assertGreaterEqual(DIRECT.count("sp_vol_clamp(v, s_vol_cap)"), 2)   # set_volume and svol

    def test_chat_card_fields_and_cover_retry(self):   # 16 Dec: the Spotify-style card, covers that come late
        has(self, MUSIC, "#define MC_H      120", "#define CARD_N  92", "static void cc_want(const char *id)",
            "if (!got_job) cc_fetch_due();",
            'fetch_pic(s_ccw[i].id, "92", CARD_N, true)',
            "static void mc_btn_cb(lv_event_t *e)")

    def test_now_playing_220_fallback(self):   # 13 Dec: a bridge without 176 still gives art
        has(self, MUSIC, 'if (!fetch_pic(want, "176", ART_N, false))')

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
        has(self, LOGIC, "#define PAGES  4")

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
