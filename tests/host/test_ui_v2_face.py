"""UI v2 face and status pill (owner, 19 Dec 12:43-12:49 PM): the grey clock behind the pal, glass mic and
Sonos buttons, the status pill on every screen (alerts, divider, battery; no time, Wi-Fi or percent),
and the rename to "UI v2". The glass look is computed here (ui_glass_logic.c)."""
import ctypes
import math
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"


def read(n):
    return (FW / n).read_text()


class Look(ctypes.Structure):
    _fields_ = [("fill", ctypes.c_uint32), ("a_top", ctypes.c_uint8), ("a_bot", ctypes.c_uint8), ("radial", ctypes.c_bool),
                ("rim_a", ctypes.c_uint8), ("hi_a", ctypes.c_uint8), ("shade_a", ctypes.c_uint8), ("drop_a", ctypes.c_uint8)]


class Glass(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = Path(tempfile.mkdtemp()) / "glass.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "ui_glass_logic.c"), "-lm"], check=True)
        cls.lib = ctypes.CDLL(str(so))

    def render(self, w, h, r, look):
        pw, ph = w + 12, h + 12
        rgb = (ctypes.c_uint16 * (pw * ph))()
        a = (ctypes.c_uint8 * (pw * ph))()
        self.lib.gl_render(rgb, a, w, h, r, ctypes.byref(look))
        return rgb, a, pw, ph

    def test_button_light_top_shadow_bottom(self):
        rgb, a, pw, ph = self.render(68, 68, 34, Look(0xFFFFFF, 56, 15, True, 46, 150, 80, 70))
        lum = lambda i: ((rgb[i] >> 11) * 8 + ((rgb[i] >> 5) & 63) * 4 + (rgb[i] & 31) * 8) * a[i] // 255
        cx = pw // 2
        top = lum((6 + 1) * pw + cx)          # just inside the top edge: the highlight
        mid = lum((ph // 2) * pw + cx)
        self.assertGreater(top, mid * 2)
        self.assertEqual(a[0], 0)                # the corner: nothing
        self.assertGreater(a[(ph - 3) * pw + cx], 0)   # the drop shadow under it
        self.assertLess(a[(ph // 2) * pw + cx], 64)    # faint fill: ~15-22%

    def test_pill_is_dark_tint(self):
        rgb, a, pw, ph = self.render(150, 30, 15, Look(0x1C1C1E, 140, 140, False, 46, 150, 80, 70))
        self.assertAlmostEqual(a[(ph // 2) * pw + pw // 2], 140, delta=12)


class Presence(unittest.TestCase):
    def test_clock_behind_the_pal(self):
        face, h = read("voicechat_face.c"), read("voicechat_face.h")
        self.assertIn("#define VCF_PAL_TOP   145", h)   # 3:35 PM B: over the bottom third of the digits
        self.assertIn("#define CLOCK_TOP_COL 0xD6D6DC", face)
        self.assertIn("#define CLOCK_BOT_COL 0x9E9EA8", face)
        self.assertIn("int top = pal_top_at(x, c.y2);", face)     # only above the pal's outline
        self.assertIn("clock_bake();", face[face.index("static void clock_cb"):])   # once a minute
        self.assertNotIn("lv_obj_set_style_opa(s_clock", face)  # dimmed by its own opacity: no layer

    def test_tile_buttons(self):
        hm = read("home_mic.c")
        self.assertIn("nav_open_music_locked();", hm)
        self.assertIn("&home_tile_sonos", hm)              # 1:11 PM: the drawer's tile style, not glass
        self.assertNotIn("GL_LOOK_BUTTON", hm)
        # inside the round edge with ~8 px to spare
        for cx in (380, 86):
            self.assertLessEqual(math.hypot(cx - 233, 362 - 233) + 29, 233 - 8)

    def test_mic_is_the_send_arrows_spot(self):
        vc = read("voicechat.c")
        self.assertIn("#define VC_ARROW_X   HOME_MIC_CX", vc)
        self.assertIn("s_send = circle(s_ov, HOME_BTN_D, VC_BLUE);", vc)
        self.assertIn("_Static_assert(HOME_MIC_CY == VC_Y", vc)
        self.assertIn("lv_obj_fade_in(s_send, 150, 0);", vc)

    def test_no_pal_in_messages(self):
        # 1:12 PM: no small pal in Messages; its mic sits where the pal was, centred, home's tile and size
        vc = read("voicechat.c")
        for gone in ("s_pal_small", "s_small", "VC_SMALL", "vc_pal_disc", "s_ov_disc", "VC_OPENING"):
            self.assertNotIn(gone, vc)
        self.assertIn("#define VC_MSG_MIC_X HOME_MIC_CX", vc)   # 3:25 PM: the home mic's own spot
        self.assertIn("#define VC_MSG_MIC_Y HOME_MIC_CY", vc)
        self.assertIn("s_mic = ui_frost_button(s_sheet, HOME_BTN_D, VC_MSG_MIC_X, VC_MSG_MIC_Y, &vc_icon_mic, &s_msg_frost);", vc)
        self.assertIn("app_post(EV_PTT_START, 3);", vc[vc.index("static void mic_cb"):])
        # the send arrow: one spot (the mic's) for every way in
        rb = vc[vc.index("static void rec_begin("):vc.index("static void fold_frame(")]
        self.assertNotIn("lv_obj_set_pos(s_send", rb)
        self.assertIn("lv_obj_set_pos(s_send, VC_ARROW_X - HOME_BTN_D / 2, VC_Y - HOME_BTN_D / 2);", vc)
        # the fold: only the bubble moves; the pal is gone as Messages shows
        re_ = vc[vc.index("static void rec_end("):]
        self.assertIn("hide(s_ov_pal, true);", re_[:re_.index("fold_frame(0);")])
        ff = vc[vc.index("static void fold_frame("):vc.index("static void fold_end(")]
        self.assertNotIn("pal_place", ff)

    def test_frosted_mics(self):
        # 3:15-3:16 PM Messages, 3:30 PM home: frosted glass; only drawn when what's under it moved
        vc, hm, fr = read("voicechat.c"), read("home_mic.c"), read("ui_frost.c")
        self.assertIn("#define VC_MIC_FROST      1", vc)
        self.assertIn(".tint = 0xC8C8CE, .tint_a = VC_MIC_FROST ? 60 : 90", vc)     # Messages: light, ~23%
        self.assertIn("#define HM_FROST 1", hm)
        self.assertIn(".tint = 0x232325, .tint_a = 180", hm)                          # home: dark, ~70%
        self.assertIn("ui_frost_button(lv_layer_top(), HOME_BTN_D, HOME_MIC_CX, HOME_MIC_CY, &vc_icon_mic, &s_frost);", hm)
        self.assertIn("&home_tile_sonos", hm)                                          # Sonos stays the tile
        self.assertIn("lv_obj_add_event_cb(o, frost_cb, LV_EVENT_DRAW_MAIN_BEGIN, (void *)look);", fr)
        self.assertIn("MALLOC_CAP_SPIRAM", fr)                                         # its work area in PSRAM
        self.assertNotIn("lv_obj_invalidate", fr)                                      # never asks for frames
        self.assertNotIn("lv_timer", fr)
        self.assertIn('"ui_frost.c"', read("CMakeLists.txt"))
        self.assertIn("s_send = circle(s_ov, HOME_BTN_D, VC_BLUE);", vc)               # send stays solid blue

    def test_clock_shorter_and_up(self):
        h = read("voicechat_face.h")
        self.assertIn("#define VCF_CLOCK_BASE 187", h)   # 1:13 PM 205 -> 195, 3:35 PM 8 more
        self.assertIn("#define VCF_CLOCK_PCT  90", h)    # 3:35 PM: B, 10% shorter
        face = read("voicechat_face.c")
        self.assertIn("VCF_CLOCK_PCT, s_ca, s_pmax);", face)
        self.assertIn("VCF_CLOCK_BASE - (s_lh - CLOCK_FONT.base_line) * VCF_CLOCK_PCT / 100", face)

    def test_status_pill(self):
        st = read("ui_status.c")
        self.assertIn("#define PILL_Y      16", st)
        self.assertIn("#define PILL_H      30", st)
        b = st[st.index("static bool pill_bake("):st.index("static void pill_apply(")]
        self.assertNotIn("LV_SYMBOL_WIFI", b)
        self.assertNotIn("%d%%", b)                              # no percent
        self.assertNotIn("s_time", b)                            # no time
        self.assertIn('"%d alerts"', b)
        self.assertIn("show(s_strip, hold == 0 && !pm);", st)   # the pill replaces the strip in UI v2
        self.assertIn("lv_snapshot_take(row, LV_COLOR_FORMAT_ARGB8888)", b)

    def test_rename(self):
        self.assertIn('i ? "UI v2" : "Classic"', read("nav.c"))


if __name__ == "__main__":
    unittest.main()



class LeavingChatCancels(unittest.TestCase):
    """Owner, 19 Dec 3:22 PM: "I don't ever want you to show dictations on the home screen. If I get out
    of chat, just cancel the chat engagement entirely." Leaving Messages while it listens, sends or answers
    ends the ask: nothing sent (listening), the voice stopped and the answer kept off screen (sending,
    answering), the end chime; and no words of yours on home afterwards."""

    def setUp(self):
        self.m = read("main.c")

    def test_swipe_away_mid_recording_sends_nothing(self):
        m = self.m
        blk = m[m.index("if (talk == TALK_ASKING && chat_was_open && !open && !ask_swiped) {"):][:400]
        self.assertIn("ask_swiped = true;", blk)
        ends = m[m.index("if (ask_swiped || (ask_handsfree"):][:300]
        self.assertIn("nothing = true;", ends)                     # the mic stops, nothing sent
        self.assertIn("talk_finish(nothing ? 0 : n);", m)          # 0 = cancelled quietly

    def test_swipe_away_mid_upload_or_reply_drops_it(self):
        m = self.m
        blk = m[m.index("if ((talk == TALK_SPEAKING || talk == TALK_WAITING) && chat_was_open && !open) {"):][:300]
        self.assertIn("talk_hush();", blk)                         # no more voice
        self.assertIn("ask_dismissed = true;", blk)                # and nothing back on screen
        closed = m[m.index("if (chat_was_open && !open) {"):][:600]
        self.assertIn("if (!timed_out && talk != TALK_IDLE) end_chime();", closed)

    def test_no_dictation_on_home(self):
        m = self.m
        # the Mac's transcript arriving after you left: not put back on home
        cap = m[m.index("case EV_TALK_CAPTION:"):m.index("case EV_TALK_SPEAKING:")]
        self.assertIn("!ask_dismissed && !ask_swiped && !voicechat_on()", cap)
        # what you said so far, on the pal while it waits: never in UI v2, never once the ask was closed
        for at in re_find_all(m, "avatar_talk_wait(talk_partial());"):
            guard = m[m.rfind("if (", 0, at):at]
            self.assertIn("!ask_dismissed && !voicechat_on()", guard)


def re_find_all(s, needle):
    out, i = [], s.find(needle)
    while i >= 0:
        out.append(i)
        i = s.find(needle, i + 1)
    return out


class FacePalTap(unittest.TestCase):
    def test_tap_bounces_the_face_pal(self):
        # 3:33 PM: the dog on the UI v2 face no longer reacted to taps (the bounce went to the hidden home pal)
        av, face = read("avatar.c"), read("voicechat_face.c")
        tap = av[av.index("void avatar_tap("):]
        self.assertIn("if (s_vcface && on_pal) {", tap)
        self.assertIn("vcface_bounce();", tap)
        b = face[face.index("bool vcface_bounce(void)"):face.index("static void build(void)")]
        self.assertIn("lv_anim_set_completed_cb(&a, bounce_done);", b)
        self.assertIn("* s_scale / 256", face[face.index("static void bounce_cb("):face.index("bool vcface_bounce")])


class FrostMemory(unittest.TestCase):
    def test_one_shared_work_area(self):
        # GF's memory audit (3:38 PM): no new permanent PSRAM; the home mic shares Messages' ~20 KB
        f = read("ui_frost.c")
        self.assertEqual(f.count("heap_caps_malloc"), 1)
        self.assertIn("#define UI_FROST_MAX 62", f)   # HOME_BTN_D, 3:57 PM
        self.assertNotIn("s_frost_tmp", read("voicechat.c"))
        self.assertNotIn("heap_caps_malloc", read("home_mic.c"))


class ClassicHoldsNoV2Buffers(unittest.TestCase):
    """GF's memory audit, 19 Dec: UI v2 kept ~540 KB of PSRAM after going back to Classic. In Classic the
    tick releases every UI v2 picture; UI v2 makes them again."""

    def test_classic_releases_everything(self):
        vc = read("voicechat.c")
        off = vc[vc.index("if (!s_on) {   // switched off"):][:500]
        self.assertIn("release();", off)
        rel = vc[vc.index("static void release(void)"):vc.index("static void build(void)")]
        for x in ("lv_obj_delete(s_ov);", "&s_strip_pic, &s_fold_pic, &s_big", "heap_caps_free(pics[i]->buf);",
                  "s_baked_pal[0] = 0;", "vcface_release();", "ui_frost_release();"):
            self.assertIn(x, rel)
        face = read("voicechat_face.c")
        fr = face[face.index("void vcface_release(void)"):]
        for x in ("sprites_clear_mirror(s_pal);", "lv_timer_delete(s_clock_t);", "lv_obj_delete(s_face);", "heap_caps_free(s_cmem);"):
            self.assertIn(x, fr)
        self.assertLess(fr.index("sprites_clear_mirror(s_pal);"), fr.index("lv_obj_delete(s_face);"))   # never a deleted mirror
        self.assertIn("heap_caps_free(s_tmp);", read("ui_frost.c"))

    def test_v2_sizes(self):
        h = read("voicechat_logic.h")
        self.assertIn("#define VC_BAND_H     53", h)   # 3:37 PM: ~20% taller
        self.assertIn("#define VC_FOLD_IMG_H 52", h)
        face = read("voicechat_face.c")
        self.assertIn("heap_caps_malloc((size_t)s_pmax * s_ch * 3, MALLOC_CAP_SPIRAM)", face)   # RGB565A8 at 90%, no font copy


class ClockWeightAndTint(unittest.TestCase):
    def test_font_is_weight_500(self):
        # 4:12 PM: the device clock was skinnier than the mockup (Oswald 500)
        src = read("oswald_180_clock.c")
        self.assertIn("Oswald-wght.ttf at wght 500", src)
        self.assertIn(".line_height = 150,", src)                 # same size and place as before
        self.assertTrue((ROOT / "tools" / "make_clock_font.py").exists())

    def test_two_pals_two_tints(self):

        so = Path(tempfile.mkdtemp()) / "vc.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "voicechat_logic.c"), "-lm"], check=True)
        lib = ctypes.CDLL(str(so))
        lib.vc_clock_tint.restype = ctypes.c_uint32
        lib.vc_clock_tint.argtypes = [ctypes.c_uint32, ctypes.c_uint32]
        top, bot = 0xD6D6DC, 0x9E9EA8
        fox, zip_ = lib.vc_clock_tint(top, 0xA96033), lib.vc_clock_tint(top, 0x69728C)
        self.assertNotEqual(fox, zip_)
        self.assertNotEqual(lib.vc_clock_tint(bot, 0xA96033), lib.vc_clock_tint(bot, 0x69728C))
        self.assertGreater(fox >> 16, fox & 255)                    # the fox warms it
        self.assertGreater(zip_ & 255, zip_ >> 16)                  # the blue pal cools it
        self.assertEqual(lib.vc_clock_tint(top, 0x808080), top)     # a grey pal: the greys as they were
        lum = lambda c: 0.299 * (c >> 16) + 0.587 * ((c >> 8) & 255) + 0.114 * (c & 255)
        for c in (fox, zip_):
            self.assertLess(abs(lum(c) - lum(top)), 6)              # as light as before: readable
        face = read("voicechat_face.c")
        self.assertIn("s_top = vc_clock_tint(CLOCK_TOP_COL, pal);", face)
        self.assertIn("s_shown_min = -1;", face[face.index("void vcface_bake("):])   # made again for a new pal


class BackdropIsFourColourGradient(unittest.TestCase):
    """Owner, 19 Dec 3:36 PM: "I actually like the 4 color gradient better than the blurred background ...
    roll back the blurry background". Alerts and Messages (Classic and UI v2) draw the pal's gradient bands."""

    def test_both_screens_on_the_gradient(self):
        nav, w = read("nav.c"), read("watch.c")
        cb = nav[nav.index("static void chat_backdrop(bool opening)\n{"):]
        cb = cb[:cb.index("\n}\n")]
        self.assertNotIn("voicechat_on()", cb)                     # UI v2 too, not black
        self.assertIn("ui_backdrop_set(&s_chat_bd", cb)
        sb = w[w.index("static void stack_backdrop(bool on)"):]
        self.assertIn("ui_backdrop_set(&s_stack_bd", sb[:sb.index("\n}\n")])

    def test_no_blur_buffer_allocated(self):
        for f in ("nav.c", "watch.c", "ui_backdrop.c", "ui_backdrop.h", "avatar.h"):
            src = read(f)
            for gone in ("ui_backdrop_set_picture", "avatar_pal_blur_rows", "UI_BD_PIC_ROWS"):
                self.assertNotIn(gone, src, f)


class MusicIconHidesOnTalk(unittest.TestCase):
    """Owner, 19 Dec 3:37 PM: "Whenever I press talk or the microphone, the music icon should disappear
    immediately, and then the sound experience begins.\""""

    def test_hidden_in_the_press(self):
        hm = read("home_mic.c")
        tp = hm[hm.index("static void talk_pressed(void)   // lock held"):]
        self.assertIn("lv_obj_add_flag(s_music, LV_OBJ_FLAG_HIDDEN);", tp[:tp.index("\n}\n")])
        tap = hm[hm.index("static void tap_cb("):]
        tap = tap[:tap.index("\n}\n")]
        self.assertLess(tap.index("talk_pressed();"), tap.index("app_post(EV_PTT_START, 3);"))   # before the ask
        self.assertIn("talk_listening() || pressed", hm)            # not shown again before the mic opens
        m = read("main.c")
        ev = m[m.index("            case EV_PTT_START:"):][:400]
        self.assertIn("home_mic_talk_pressed();", ev)               # the talk button too


class MessagesShowsStripWhileTalking(unittest.TestCase):
    def test_strip_over_messages(self):
        vc = read("voicechat.c")
        rb = vc[vc.index("static void rec_begin("):]
        rb = rb[:rb.index("\n}\n")]
        self.assertIn("lv_obj_set_style_bg_opa(s_ov, from_chat ? LV_OPA_TRANSP : LV_OPA_COVER, 0);", rb)   # Messages shows
        self.assertIn("hide(s_cap, !from_chat);", rb)                # the dark pill behind the strip
        self.assertIn("if (from_chat) hide(s_ov_pal, true);", rb)    # no pal over the chat
        self.assertIn("bool raw = talk_listening() || s_asking;", vc)   # the follow-up listen in Messages too
        self.assertEqual(vc.count("pic_alloc(&s_strip_pic"), 1)     # the same strip, no second copy
        self.assertIn("#define VC_BAND_H     53", read("voicechat_logic.h"))   # ~20% taller (3:37 PM)
        self.assertIn("#define VC_PILL_MAXH  44", read("voicechat_logic.h"))


class HomeButtonsShowPressed(unittest.TestCase):
    def test_pressed_style_on_both(self):
        hm = read("home_mic.c")
        pl = hm[hm.index("static void pressed_look("):]
        pl = pl[:pl.index("\n}\n")]
        self.assertIn("LV_STATE_PRESSED", pl)
        self.assertIn("lv_color_hex(0xFFFFFF)", pl)
        b = hm[hm.index("static void build(void)"):]
        self.assertIn("pressed_look(s_btn);", b[:b.index("\n}\n")])
        tb = hm[hm.index("static lv_obj_t *tile_button("):]
        self.assertIn("pressed_look(b);", tb[:tb.index("\n}\n")])


class PullDownNeverOpensMessages(unittest.TestCase):
    """Owner, 19 Dec 3:54 PM: pulling down again and again opened Messages. A quick flick that landed on a
    card as the list came in had no PRESSING to mark it a scroll, so its CLICKED opened the alert."""

    def test_card_taps_need_a_real_tap(self):
        w = read("watch.c")
        f = w[w.index("static void card_not_a_tap(lv_point_t p)"):]
        f = f[:f.index("\n}\n")]
        self.assertIn("LV_ABS(dy) > 12", f)
        self.assertIn("s_cd.in_pull", f)
        self.assertEqual(w.count("if (!s_cd.h) card_not_a_tap(p);"), 2)                 # alert cards and watch cards
        self.assertEqual(w.count("s_cd.in_pull = list_moving();"), 2)
        # 3:56 PM: pull, scroll, swipe up, pull again: a press while the swipe-up close still springs is no tap
        lm = w[w.index("static bool list_moving(void)"):][:200]
        for x in ("s_pulling", "gp_spring_running(&s_sw_y)", "s_pull_quiet_until"):
            self.assertIn(x, lm)
        for done in ("static void pull_done_open(void *o)", "static void pull_done_close(void *o)"):
            d = w[w.index(done):]
            self.assertIn("s_pull_quiet_until = now_ms() + 250;", d[:d.index("\n}\n")])

    def test_home_pull_down_is_alerts_only(self):
        nav = read("nav.c")
        cb = nav[nav.index("static void drag_cb(lv_event_t *e)"):]
        cb = cb[:cb.index("\n}\n")]
        down = cb[cb.index("else if (dy > 0) {"):cb.index("else if (nav_talking_hook")]
        self.assertIn("s_drag = DRAG_ALERTS;", down)
        self.assertNotIn("DRAG_CHAT", down)


class AlertsPullMovesOnePicture(unittest.TestCase):
    """Real use 19 Dec 15:53: the pull at 11.6 and 16.4 fps (frames up to 69 ms) redrawing the gradient and
    every card each frame. The pull and its settle now move one opaque picture made as it begins."""

    def test_one_picture(self):
        w = read("watch.c")
        b = w[w.index("void watch_pull_begin(void)"):]
        b = b[:b.index("\n}\n")]
        self.assertLess(b.index("list_open(3);"), b.index("pull_pic_take()"))
        self.assertLess(b.index("pull_pic_take()"), b.index("sw_apply(NULL, -466);"))
        t = w[w.index("static bool pull_pic_take(void)"):]
        t = t[:t.index("\n}\n")]
        self.assertIn("MALLOC_CAP_SPIRAM", t)
        self.assertIn("LV_COLOR_FORMAT_RGB565", t)   # opaque: home under it isn't drawn
        self.assertIn("if (!s_pull_px) return false;", t)   # no room: the live list moves, as before
        ap = w[w.index("static void sw_apply(void *o, int32_t v)"):][:400]
        self.assertIn("lv_obj_set_style_translate_y(s_pull_img", ap)
        for f, arg in (("static void pull_done_open(void *o)", "true"), ("static void pull_done_close(void *o)", "false"),
                       ("static void close_all(void)\n{", "false")):
            d = w[w.index(f):]
            self.assertIn("pull_pic_drop(%s);" % arg, d[:d.index("\n}\n")])


class HomeStatusHasNoBackground(unittest.TestCase):
    """Owner, 19 Dec 3:57 PM: on home the alerts and battery have no grey background and sit 5 px higher;
    every other screen keeps the grey. One picture for both: the grey is its own box under it."""

    def test_bare_on_home(self):
        s = read("ui_status.c")
        self.assertIn("#define PILL_HOME_UP 5", s)
        bake = s[s.index("static bool pill_bake("):]
        bake = bake[:bake.index("\n}\n")]
        self.assertNotIn("gl_render(", bake)           # no grey baked into the picture
        ap = s[s.index("static void pill_apply("):]
        ap = ap[:ap.index("\n}\n")]
        self.assertIn("show(s_pill_bg, on && !home);", ap)
        self.assertIn("PILL_Y - (home ? PILL_HOME_UP : 0)", ap)
        w = read("watch.c")
        self.assertIn("ui_status_home(vface && nav_on_home());", w)


class MicSendSizesMatchHome(unittest.TestCase):
    """3:57 PM: the home mic and music 58 -> 62 px; Messages' frosted mic and the blue send circle follow."""

    def test_sizes(self):
        self.assertIn("#define HOME_BTN_D    62", read("home_mic.h"))
        self.assertIn("#define UI_FROST_MAX 62", read("ui_frost.c"))
        v = read("voicechat.c")
        self.assertIn("s_send = circle(s_ov, HOME_BTN_D, VC_BLUE);", v)
        self.assertIn("ui_frost_button(s_sheet, HOME_BTN_D, VC_MSG_MIC_X, VC_MSG_MIC_Y", v)
        t = read("home_tiles.c")
        self.assertIn("62", t[:2000])


class ZzzHoldUnderAlerts(unittest.TestCase):
    """19 Dec 4:19 PM: the pull at 22 fps; the z's (~30 steps a second) kept drawing under it. They hold under Alerts."""

    def test_held(self):
        a = read("avatar.c")
        fz = a[a.index("static void fx_z(void *obj, int32_t v)"):]
        fz = fz[:fz.index("\n}\n")]
        self.assertIn("nav_chat_open() || nav_panel_open() || watch_active()", fz)
        w = read("watch.c")
        self.assertIn("list %d ms, picture %d ms", w)


class AlertsCloseLiftsOnePicture(unittest.TestCase):
    """GF 19 Dec 4:19 PM: the swipe-up close at 12.8 fps, the pal let go under it. It lifts the pull's picture, the pal held."""

    def test_close_uses_the_picture(self):
        w = read("watch.c")
        b = w[w.index("static void close_lift_begin(void)"):]
        b = b[:b.index("\n}\n")]
        self.assertIn("sprites_hold(SPRITES_HOLD_PULL, true);", b)
        self.assertIn("pull_pic_take();", b)
        for f, arg in (("static void sw_done_close(void *o)", "false"), ("static void sw_done_back(void *o)", "true")):
            d = w[w.index(f):]
            self.assertIn("close_lift_end(%s);" % arg, d[:d.index("\n}\n")])
        st = w[w.index("static void swipe_tick(void)"):]
        self.assertLess(st.index("close_lift_begin();"), st.index("avatar_cover(false);"))
        ic = w[w.index("void watch_idle_close(void)"):]
        self.assertIn("close_lift_begin();", ic[:ic.index("\n}\n")])


class AlertsWarmAtIdle(unittest.TestCase):
    """GF 19 Dec 4:35 PM: a pull spent 174 ms before its first frame. Idle on home, the list and its picture are made ahead."""

    def test_made_ahead_and_used(self):
        w = read("watch.c")
        t = w[w.index("static void warm_tick(bool home_free)"):]
        t = t[:t.index("\n}\n")]
        self.assertIn("lv_display_get_inactive_time(NULL) > WARM_IDLE_MS", t)
        self.assertIn("home_free", t)
        self.assertIn("!warm_valid()", t)
        b = w[w.index("void watch_pull_begin(void)"):]
        b = b[:b.index("\n}\n")]
        self.assertLess(b.index("warm_take()"), b.index("list_open(3);"))
        self.assertIn("if (!warm) {", b)
        self.assertIn("static bool warm_valid(void) { return s_pull_px && warm_sig() == s_warm_sig; }", w)
        self.assertIn("warm_tick(home_free);", w)
        self.assertIn('use_log("alerts warm: list %d ms, picture %d ms', w)


class AlertsWarmFreedOnAsk(unittest.TestCase):
    def test_freed(self):
        m = read("main.c")
        self.assertIn("if (ev.type == EV_PTT_START) watch_warm_free();", m)
        w = read("watch.c")
        t = w[w.index("static void warm_tick(bool home_free)"):]
        self.assertIn("talk_busy() || camplay_busy()", t[:t.index("\n}\n")])
        d = w[w.index("static void warm_drop(void)"):]
        d = d[:d.index("\n}\n")]
        self.assertIn("pull_pic_drop(false);", d)
        self.assertIn("stack_backdrop(false);", d)
        c = w[w.index("static void close_all(void)\n{"):]
        self.assertIn("s_warm = false;", c[:c.index("\n}\n")])


class AlertsWarmOncePerIdle(unittest.TestCase):
    """GF pass 5, 4:49 PM: 'alerts warm' 3-5 times in a row, ~175 ms each. Once per idle stay on home, in two steps."""

    def test_once(self):
        w = read("watch.c")
        t = w[w.index("static void warm_tick(bool home_free)"):]
        t = t[:t.index("\n}\n")]
        self.assertIn("!s_warm_tried", t)
        self.assertIn("s_warm_tried = false;   // a new stay, or a touch", t)
        self.assertIn("warm_picture();", t)   # the picture on the tick after the list
        f = w[w.index("static void warm_fill(void)"):]
        f = f[:f.index("\n}\n")]
        self.assertIn("s_poll_now = poll;", f)          # the bake doesn't ask the Mac (which marked it stale)
        self.assertNotIn("pull_pic_take", f)
        sig = w[w.index("static uint32_t warm_sig(void)"):]
        sig = sig[:sig.index("\n}\n")]
        al = w[w.index("static uint32_t alerts_sig(void)   //"):]
        self.assertIn("alert_age(", al[:al.index("\n}\n")])
        self.assertIn("alerts_sig()", sig)
        self.assertNotIn("avatar_pal_colours", sig)     # not the moving frame's colours
        self.assertIn("sprites_pal()", sig)


class AlertsPullReusesWarm(unittest.TestCase):
    def test_reused(self):
        w = read("watch.c")
        v = w[w.index("static bool warm_valid(void)"):][:120]
        self.assertNotIn("s_list_stale", v)              # a poll with nothing new doesn't spoil it
        self.assertNotIn("avatar_pal_colours", v)
        tk = w[w.index("static bool warm_take(void)"):]
        tk = tk[:tk.index("\n}\n")]
        self.assertIn("lv_obj_remove_flag(s_pull_img, LV_OBJ_FLAG_HIDDEN);", tk)


class AlertsGradientCoversHome(unittest.TestCase):
    """20 Dec: LVGL draws the active screen in full under the top layer every frame. While Alerts is open its
    gradient sits on home's own screen, in front, so home draws nothing under the scroll."""

    def test_on_screen(self):
        w = read("watch.c")
        b = w[w.index("static void backdrop_on_screen(bool on)"):]
        b = b[:b.index("\n}\n")]
        self.assertIn("lv_screen_active()", b)
        self.assertIn("lv_obj_move_foreground(s_stack_bg);", b)
        sb = w[w.index("static void stack_backdrop(bool on)"):]
        sb = sb[:sb.index("\n}\n")]
        self.assertIn("backdrop_on_screen(!nav_chat_open() && !nav_panel_open());", sb)
        self.assertIn("backdrop_on_screen(false);", sb)
        pu = w[w.index("static void push_under(int32_t x)"):]
        self.assertIn("backdrop_on_screen(false);", pu[:pu.index("\n}\n")])
        n = read("nav.c")
        self.assertEqual(n.count("watch_backdrop_lift();"), 2)   # Messages coming in, an app opening


class AlertCardsOpaque(unittest.TestCase):
    """20 Dec, Alerts scroll 17 fps: each card's 94% fill was a blend over the gradient every frame. Opaque: a plain fill."""

    def test_opaque(self):
        w = read("watch.c")
        self.assertIn("#define AW_FILL_OPA  LV_OPA_COVER", w)
        self.assertEqual(w.count("lv_obj_set_style_bg_opa(c, AW_FILL_OPA, 0);"), 2)


class AlertsScrollSplitOnlyInPass(unittest.TestCase):
    """GF 20 Dec: the split, then its robust form, logged nothing: GF's builds have no test hooks. It is built in
    and runs only while a screen pass runs (cards watched only then); real use never pays for it."""

    def test_pass_only(self):
        w = read("watch.c")
        a = w.index("static bool s_split_on;")
        self.assertNotIn("CONFIG_PUFFS_TEST_HOOKS", w[a - 400:w.index("static void alert_card(lv_obj_t *parent", a)])
        self.assertIn("if (screen_pass_running()) split_watch(c, true);", w)
        cb = w[w.index("static void split_scroll_cb(lv_event_t *e)"):]
        cb = cb[:cb.index("\n}\n")]
        self.assertIn("if (!screen_pass_running()) return;", cb)
        em = w[w.index("static void split_emit(void)"):]
        em = em[:em.index("\n}\n")]
        self.assertEqual(em.count("use_log("), 2)   # two lines per scroll: by part, by task type
        self.assertIn('use_log("as lift from y %d', w)   # which way a pass's drag went


class AlertsScrollPixelSplit(unittest.TestCase):
    """GF 20 Dec: LVGL's draw thread makes the objects' draw events time task making; a test-hooks draw unit
    times each software draw task by type while the Alerts scroll split is on, and takes nothing otherwise."""

    def test_unit(self):
        w = read("watch.c")
        a = w.index("static int32_t dt_evaluate(")
        ev = w[a:w.index("\n}\n", a)]
        self.assertIn("if (!s_split_on) return 0;", ev)
        self.assertIn("t->preference_score == 0", ev)   # ui_cache's row pictures stay its own
        self.assertIn("imgO", w)
        self.assertIn("as px ms fill", w)


class AlertsSplitLogsOnThrowAndRubberBand(unittest.TestCase):
    """GF 20 Dec: the split logged nothing (the rubber band re-sends SCROLL_BEGIN; a throw's END may not arrive).
    It counts while the list moves and logs once it is still 300 ms, or as Alerts closes; lines fit use_log."""

    def test_robust(self):
        w = read("watch.c")
        self.assertNotIn("split_scroll_cb, LV_EVENT_SCROLL_BEGIN", w)
        self.assertNotIn("split_scroll_cb, LV_EVENT_SCROLL_END", w)
        self.assertIn("lv_obj_add_event_cb(s_list, split_scroll_cb, LV_EVENT_SCROLL, NULL);", w)
        cb = w[w.index("static void split_scroll_cb(lv_event_t *e)"):]
        cb = cb[:cb.index("\n}\n")]
        self.assertIn("if (!s_split_on) { if (s_ph_due) split_phases_emit(); split_reset(); s_split_on = true; }", cb)   # a re-sent begin never resets
        self.assertIn("#define SPLIT_QUIET_MS 300", w)
        q = w[w.index("static void split_quiet_cb("):]
        self.assertIn("split_emit();", q[:q.index("\n}\n")])
        ca = w[w.index("static void close_all(void)\n{"):]
        self.assertIn("split_emit();", ca[:ca.index("\n}\n")])
        em = w[w.index("static void split_emit(void)"):]
        em = em[:em.index("\n}\n")]
        import re
        for fmt in re.findall(r'use_log\("([^"]*)"', em):   # wide values (ms under 100, counts under 10000) fit use_log's line
            wide = re.sub(r"%\.1f", "99.9", re.sub(r"%d|%lu", "9999", fmt))
            self.assertLess(len(wide), 112, fmt)


class AlertWordsBakedOnce(unittest.TestCase):
    """GF 20 Dec split: text was 7.9 ms of a 30 ms Alerts scroll frame. Each card's words are drawn once onto
    the solid card colour into an opaque RGB565 picture (PSRAM), the label's own text see-through."""

    def test_bake(self):
        w = read("watch.c")
        lf = w[w.index("static void list_fill(void)\n{"):]
        lf = lf[:lf.index("\n}\n")]
        self.assertTrue(lf.rstrip().endswith("if (s_list_page == 3) cards_bake();   // after the theme: the words in their final colours"))
        b = w[w.index("static bool bake_label("):]
        b = b[:b.index("\n}\n")]
        self.assertIn("LV_COLOR_FORMAT_RGB565", b)
        self.assertIn("MALLOC_CAP_SPIRAM", b)
        self.assertIn("lv_obj_set_style_text_opa(l, LV_OPA_TRANSP, 0);", w[w.index("static bool bake_show("):])
        self.assertIn("if (!bake_room(n))", b)
        self.assertIn("AW_BAKE_KEEP_BLOCK", w[w.index("static bool bake_room("):])   # the pull's picture always fits after
        cb = w[w.index("static void bake_step_cb("):]
        cb = cb[:cb.index("\n}\n")]
        self.assertIn("lv_obj_get_style_bg_opa(c, 0) < LV_OPA_COVER", cb)   # only on a solid card
        self.assertIn("#define AW_BAKE_MAX        (600 * 1024)", w)
        self.assertIn("#define AW_FILL_OPA  LV_OPA_COVER", w)
        fr = w[w.index("static void pic_free("):]
        self.assertIn("heap_caps_free((void *)q->d.data);", fr[:fr.index("\n}\n")])   # the bytes back


class AlertWordsHeldOnlyWhileOpen(unittest.TestCase):
    """20 Dec review: the baked words go back to PSRAM on every close and when the made-ahead Alerts is dropped."""
    def test(self):
        w = read("watch.c")
        ca = w[w.index("static void close_all(void)\n{"):]
        self.assertIn("cards_unbake();", ca[:ca.index("\n}\n")])
        wd = w[w.index("static void warm_drop(void)"):]
        wd = wd[:wd.index("\n}\n")]
        self.assertGreater(wd.index("cards_unbake();"), wd.index("if (!s_warm) return;"))   # only a real drop, not a pull's take
        ub = w[w.index("static void cards_unbake(void)"):]
        ub = ub[:ub.index("\n}\n")]
        self.assertIn("lv_obj_delete(im);", ub)
        self.assertIn("if (s_bake_t) lv_timer_pause(s_bake_t);", ub)   # the steps stop on a close or a drop
        self.assertIn("lv_obj_remove_local_style_prop(l, LV_STYLE_TEXT_OPA, 0);", ub)
        fr = w[w.index("static void bake_free_cb("):]
        self.assertIn("s_baked[i] = NULL;", fr[:fr.index("\n}\n")])


class AlertsScrollRefrPhases(unittest.TestCase):
    """GF 20 Dec: the split's 'rest' (~12 ms a frame, the close slide too). lv_refr's phases timed in a pass:
    before rendering, walk+draw, flush calls, panel wait, after; one short line a drain after the split's."""

    def test_phases(self):
        w = read("watch.c")
        for ev in ("LV_EVENT_RENDER_START", "LV_EVENT_FLUSH_START", "LV_EVENT_FLUSH_FINISH", "LV_EVENT_FLUSH_WAIT_START",
                   "LV_EVENT_FLUSH_WAIT_FINISH", "LV_EVENT_RENDER_READY"):
            self.assertIn(ev, w[w.index("static void split_disp_cb("):w.index("static void split_reset(")])
        em = w[w.index("static void split_phases_emit(void)"):]
        em = em[:em.index("\n}\n")]
        import re
        fmt = re.findall(r'use_log\("([^"]*)"', em)[0]
        self.assertLess(len(re.sub(r"%\.1f", "99.9", re.sub(r"%lu", "9999", fmt))), 112)
        q = w[w.index("static void split_quiet_cb("):]
        self.assertIn("split_phases_emit();", q[:q.index("\n}\n")])


class StatusPillSteadyThroughAlertsPull(unittest.TestCase):
    """Owner 20 Dec 10:58 AM: pull Alerts down, push it back up: the status pill jumped ~5 px. It took the grey,
    lower place whenever Alerts was open (home_free counts Alerts as off home). Alerts is over home: home's look."""

    def test_steady(self):
        w = read("watch.c")
        self.assertIn("ui_status_home(vface && nav_on_home());", w)
        self.assertNotIn("ui_status_home(vface && home_free)", w)
        self.assertNotIn("s_view", w[w.index("ui_status_home(vface"):w.index("\n", w.index("ui_status_home(vface"))])


class AlertWordsBakedInSteps(unittest.TestCase):
    """Live log 20 Dec 10:57: baking every card at once took 112-131 ms in the LVGL task on each fill (a hitch at
    a pull's start). One card a step, only while nothing moves: no finger down, no scroll, no pull/lift/spring."""

    def test_steps(self):
        w = read("watch.c")
        cb = w[w.index("static void cards_bake(void)"):]
        cb = cb[:cb.index("\n}\n")]
        self.assertNotIn("bake_in(c, lv_obj_get_style_bg_color(c, 0), &made, false)", cb)   # the fill draws nothing
        self.assertIn("&reused, true);", cb)   # it only shows pictures it already has
        self.assertIn("lv_timer_resume(s_bake_t);", cb)
        st = w[w.index("static void bake_step_cb("):]
        st = st[:st.index("\n}\n")]
        self.assertIn("if (!bake_still()) return;", st)
        self.assertIn("!made", st)   # one card a step
        bs = w[w.index("static bool bake_still(void)"):]
        bs = bs[:bs.index("\n}\n")]
        for x in ("list_moving()", "LV_INDEV_STATE_PRESSED", "lv_obj_get_scroll_y(s_list)"):
            self.assertIn(x, bs)


class AlertsNoRefillWhenUnchanged(unittest.TestCase):
    """Live log 20 Dec 10:57-10:58: every pull filled (and baked) the Alerts list again, 50-233 ms, though nothing
    on it changed: every poll answer marked it stale, and a minute's age refilled it. Same fingerprint: kept."""

    def test_kept(self):
        w = read("watch.c")
        lf = w[w.index("static void list_fill(void)\n{"):]
        self.assertIn("if (s_list_page == 3) s_filled_sig = alerts_sig();", lf[:lf.index("\n}\n")])
        self.assertIn("static bool list_same(int page) { return page == 3 && s_filled_page == 3 && alerts_sig() == s_filled_sig; }", w)
        lo = w[w.index("static void list_open(int page)\n{"):]
        lo = lo[:lo.index("\n}\n")]
        self.assertIn("bool same = list_same(page);", lo)
        self.assertIn("s_list_stale && !same", lo)
        self.assertIn("same ? 0 : now_ms() - s_filled_ms", lo)
        t = w[w.index("void watch_tick(void)"):]
        a = t.index("if (fresh && !thumbs && s_list_page == 3 && list_same(3)) fresh = false;")
        self.assertLess(a, t.index("if (fresh && s_view != W_LIST) s_list_stale = true;"))
        self.assertLess(a, t.index("if (fresh && s_view == W_LIST && !s_card_busy && !s_pulling) list_fill();"))
        ws = w[w.index("static uint32_t warm_sig(void)"):]
        self.assertIn("alerts_sig()", ws[:ws.index("\n}\n")])   # the warm picture's check keeps the pal too


class AlertsSigSeesCameraStills(unittest.TestCase):
    """20 Dec review: the list is kept while alerts_sig is unchanged, so a camera still arriving must change it."""
    def test(self):
        w = read("watch.c")
        sg = w[w.index("static uint32_t alerts_sig(void)   //"):]
        sg = sg[:sg.index("\n}\n")]
        for k in ("w->id", "w->title", "w->question", "w->source", "w->type", "alert_age(", "thumb_for(w->id)", "s_d.n"):
            self.assertIn(k, sg)


class AlertWordsReusedAcrossFills(unittest.TestCase):
    """GF 20 Dec: each word picture is kept by what it shows (text, font, colour, the card's colour, alignment,
    size) and shown again on the next fill at once, never baked twice; pictures no label shows are freed after a
    fill's steps; all freed on a close or a dropped warm, as before."""

    def test_reuse(self):
        w = read("watch.c")
        g = w[w.index("static bool bake_geom("):]
        g = g[:g.index("\n}\n")]
        for x in ("lv_label_get_text(l)", "lv_obj_get_style_text_color(l, 0)", "lv_color_to_u32(under)",
                  "(uint32_t)(uintptr_t)f", "lv_area_get_width(c)", "lv_area_get_height(c)"):
            self.assertIn(x, g)
        b = w[w.index("static bool bake_label("):]
        b = b[:b.index("\n}\n")]
        self.assertLess(b.index("bake_pic_t *have = pic_find(key);"), b.index("heap_caps_aligned_alloc"))
        self.assertIn("if (reuse_only) return false;", b)
        st = w[w.index("static void bake_step_cb("):]
        st = st[:st.index("\n}\n")]
        self.assertIn("pics_free_unused();", st)
        un = w[w.index("static void cards_unbake(void)"):]
        un = un[:un.index("\n}\n")]
        self.assertIn("pic_free(&s_pic[i]);", un)   # close / warm drop: every byte back
        fr = w[w.index("static void bake_free_cb("):]
        self.assertNotIn("heap_caps_free", fr[:fr.index("\n}\n")])   # an image going never frees a shared picture
