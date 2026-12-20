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
        self.assertIn("ui_status_home(vface && home_free);", w)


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
