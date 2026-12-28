import os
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
        self.assertIn("&home_tile_sonos_on", hm)           # the gradient tile while Sonos plays; glass otherwise (27 Dec)
        self.assertNotIn("GL_LOOK_BUTTON", hm)
        # inside the round edge with 6 px to spare (84 px since 27 Dec)
        for cx in (373, 93):
            self.assertLessEqual(math.hypot(cx - 233, 354 - 233) + 42, 233 - 6 + 0.1)

    def test_mic_is_the_send_arrows_spot(self):
        vc = read("voicechat.c")
        self.assertIn("#define VC_ARROW_X   HOME_MIC_CX", vc)
        self.assertIn("s_send = circle(s_ov, VC_STOP_D, VC_STOP);", vc)   # Stop, 68 px in the bar's right end (27 Dec)
        self.assertIn("_Static_assert(HOME_MIC_CY == VC_Y", vc)
        self.assertIn("lv_obj_fade_in(s_send, 150, 0);", vc)

    def test_no_pal_in_messages(self):
        # 1:12 PM: no small pal in Messages; its mic sits where the pal was, centred, home's tile and size
        vc = read("voicechat.c")
        for gone in ("s_pal_small", "s_small", "VC_SMALL", "vc_pal_disc", "s_ov_disc", "VC_OPENING"):
            self.assertNotIn(gone, vc)
        self.assertIn("#define VC_MSG_MIC_X HOME_MIC_CX", vc)   # 3:25 PM: the home mic's own spot
        self.assertIn("#define VC_MSG_MIC_Y HOME_MIC_CY", vc)
        self.assertIn("s_mic = ui_frost_button(s_sheet, HOME_BTN_D, VC_MSG_MIC_X, VC_MSG_MIC_Y, &vc_icon_mic, &ui_frost_clear);", vc)
        self.assertIn("app_post(EV_PTT_START, 3);", vc[vc.index("static void mic_cb"):])
        # the send arrow: one spot (the mic's) for every way in
        rb = vc[vc.index("static void rec_begin("):vc.index("static void leave_begin(")]
        self.assertNotIn("lv_obj_set_pos(s_send", rb)
        self.assertIn("lv_obj_set_pos(s_send, VC_ARROW_X - VC_STOP_D / 2, VC_Y - VC_STOP_D / 2);", vc)
        # the fold: only the bubble moves; the pal is gone as Messages shows
        re_ = vc[vc.index("static void rec_end("):]
        self.assertNotIn("s_ov_pal", vc)   # (no fold since 22 Dec 9:23 PM; no big pal object at all since 28 Dec)

    def test_frosted_mics(self):
        # one clear glass for both mics, Sonos and the talking bar (27 Dec); only drawn when what's under it moved
        vc, hm, fr = read("voicechat.c"), read("home_mic.c"), read("ui_frost.c")
        self.assertIn("&vc_icon_mic, &ui_frost_clear", vc)
        self.assertIn("ui_frost_button(lv_layer_top(), HOME_BTN_D, HOME_MIC_CX, HOME_MIC_CY, &vc_icon_mic, &ui_frost_clear);", hm)
        self.assertIn("&home_tile_sonos_on", hm)                                       # Sonos playing: its tile
        self.assertIn("lv_obj_add_event_cb(o, frost_cb, LV_EVENT_DRAW_MAIN_BEGIN, s);", fr)
        self.assertIn("MALLOC_CAP_SPIRAM", fr)                                         # its work area in PSRAM
        # it asks for one frame only after what's under it stopped changing (the settle redraw), never on a still screen
        self.assertEqual(fr.count("lv_obj_invalidate(s->obj);"), 1)
        self.assertIn("if (!waiting) lv_timer_pause(t);", fr)
        self.assertIn('"ui_frost.c"', read("CMakeLists.txt"))
        self.assertIn("s_send = circle(s_ov, VC_STOP_D, VC_STOP);", vc)                # Stop stays solid orange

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
        nav = read("nav.c")   # Classic is gone: UI v2 always, no choice (owner, 21 Dec 7:13 PM)
        self.assertNotIn('"Classic"', nav)
        self.assertNotIn("vchat_pick_cb", nav)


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
        # GF's memory audit (3:38 PM): one shared area for every glass shape (~64 KB since the 84 px glass, 27 Dec)
        f = read("ui_frost.c")
        self.assertEqual(f.count("heap_caps_malloc"), 2)   # the area, and the bar's own glass block (27 Dec)
        self.assertIn("s->bar_mem = heap_caps_malloc(UI_FROST_BAR_BYTES, MALLOC_CAP_SPIRAM)", f)
        self.assertIn("#define UI_FROST_MAX_W 364", read("ui_frost.h"))
        self.assertIn("#define UI_FROST_MAX_H 84", read("ui_frost.h"))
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
        for x in ("lv_obj_delete(s_ov);", "&s_strip_pic, &s_fold_pic", "heap_caps_free(pics[i]->buf);",
                  "s_baked_pal[0] = 0;", "vcface_release();", "ui_frost_release();"):
            self.assertIn(x, rel)
        face = read("voicechat_face.c")
        fr = face[face.index("void vcface_release(void)"):]
        for x in ("sprites_clear_mirror(s_pal);", "lv_timer_delete(s_clock_t);", "lv_obj_delete(s_face);", "heap_caps_free(s_cmem);"):
            self.assertIn(x, fr)
        self.assertLess(fr.index("sprites_clear_mirror(s_pal);"), fr.index("lv_obj_delete(s_face);"))   # never a deleted mirror
        self.assertIn("heap_caps_free(s_area);", read("ui_frost.c"))

    def test_v2_sizes(self):
        h = read("voicechat_logic.h")
        self.assertIn("#define VC_BAND_H     56", h)   # the 50 px tallest bar (27 Dec)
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
        self.assertIn("nav_chat_bands_take()", cb)
        sb = w[w.index("static void stack_backdrop(bool on)"):]
        self.assertIn("nav_chat_bands_take()", sb[:sb.index("\n}\n")])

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
        ev = m[m.index("            case EV_PTT_START:"):][:3200]   # after the camera player check (20 Dec) and a live call (21 Dec)
        self.assertIn("home_mic_talk_pressed();", ev)               # the talk button too


class MessagesShowsStripWhileTalking(unittest.TestCase):
    def test_strip_over_messages(self):
        vc = read("voicechat.c")
        rb = vc[vc.index("static void rec_begin("):]
        rb = rb[:rb.index("\n}\n")]
        self.assertIn("lv_obj_set_style_bg_opa(s_ov, LV_OPA_TRANSP, 0);", rb)   # Messages (or home's face) shows: one look
        self.assertIn("hide(s_cap, false);", rb)                     # the glass bar behind the strip
        self.assertNotIn("s_ov_pal", vc)                             # no pal over the chat or home (none made, 28 Dec)
        self.assertIn("bool raw = talk_listening() || s_asking || s_take || s_demo ||", vc)
        self.assertIn("(s_call && !s_hanging && (chat || s_call_home));", vc)   # the follow-up listen in Messages too
        self.assertEqual(vc.count("pic_alloc(&s_strip_pic"), 1)     # the same strip, no second copy
        self.assertIn("#define VC_BAND_H     56", read("voicechat_logic.h"))   # the 50 px bar (27 Dec)
        self.assertIn("#define VC_PILL_MAXH  46", read("voicechat_logic.h"))


class HomeButtonsShowPressed(unittest.TestCase):
    def test_pressed_style_on_both(self):
        hm = read("home_mic.c")
        pl = hm[hm.index("static void pressed_look("):]
        pl = pl[:pl.index("\n}\n")]
        self.assertIn("LV_STATE_PRESSED", pl)
        self.assertIn("lv_color_hex(0xFFFFFF)", pl)
        b = hm[hm.index("static void build(void)"):]
        self.assertIn("ui_frost_press_white(s_btn);", b[:b.index("\n}\n")])
        self.assertIn("ui_frost_press_white(s_mic);", read("voicechat.c"))   # Messages' mic too (owner 20 Dec 6:57 PM)
        fr = read("ui_frost.c")
        self.assertIn("lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_STATE_PRESSED);", fr)
        self.assertIn("press_white_cb, LV_EVENT_PRESS_LOST", fr)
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
        self.assertIn("bigbuf_get((size_t)466 * 466 * 2, false)", t)   # PSRAM, a block the pool hands on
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
        self.assertNotIn("PILL_HOME_UP", s)   # one place on every screen (owner 20 Dec 1:49 PM: it jumped)
        bake = s[s.index("static bool pill_bake("):]
        bake = bake[:bake.index("\n}\n")]
        self.assertNotIn("gl_render(", bake)           # no grey baked into the picture
        ap = s[s.index("static void pill_apply("):]
        ap = ap[:ap.index("\n}\n")]
        self.assertIn("show(s_pill_bg, on && !home);", ap)
        self.assertIn("y = PILL_Y;   // the same on home and in every app", ap)
        w = read("watch.c")
        self.assertIn("ui_status_home(vface && nav_on_home());", w)


class MicSendSizesMatchHome(unittest.TestCase):
    """The home mic and music 62 -> 84 px (27 Dec); Messages' glass mic follows, Stop is 68 px inside the bar."""

    def test_sizes(self):
        self.assertIn("#define HOME_BTN_D    84", read("home_mic.h"))
        self.assertIn("#define UI_FROST_MAX_H 84", read("ui_frost.h"))
        v = read("voicechat.c")
        self.assertIn("s_send = circle(s_ov, VC_STOP_D, VC_STOP);", v)
        self.assertIn("ui_frost_button(s_sheet, HOME_BTN_D, VC_MSG_MIC_X, VC_MSG_MIC_Y", v)
        t = read("home_tiles.c")
        self.assertIn("84 x 84", t[:2000])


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
        st = w[w.index("static void sheet_begin(void)"):]
        self.assertLess(st.index("close_lift_begin();"), st.index("avatar_cover(false);"))
        ic = w[w.index("void watch_idle_close(const char *why)"):]
        self.assertIn("close_lift_begin();", ic[:ic.index("\n}\n")])


class AlertsWarmAtIdle(unittest.TestCase):
    """GF 19 Dec 4:35 PM: a pull spent 174 ms before its first frame. Idle on home, the list and its picture are made ahead."""

    def test_made_ahead_and_used(self):
        w = read("watch.c")
        t = w[w.index("static void warm_tick(bool home_free)"):]
        t = t[:t.index("\n}\n")]
        self.assertNotIn("WARM_IDLE_MS", t)   # 27 Dec: not made at idle any more; a close's kept picture only
        self.assertNotIn("warm_fill", t)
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
        self.assertIn("warm_busy()", t[:t.index("\n}\n")])
        self.assertIn("static bool warm_busy(void) { return talk_busy() || live_busy() || camplay_busy() || cam_alert_showing(); }", w)
        d = w[w.index("static void warm_drop_ex(bool redo)   // lock held"):]
        d = d[:d.index("\n}\n")]
        self.assertIn("pull_pic_drop(false);", d)
        self.assertIn("stack_backdrop(false);", d)
        c = w[w.index("static void close_all(void)\n{"):]
        self.assertIn("s_warm = false;", c[:c.index("\n}\n")])


class AlertsReopenBuildsNothing(unittest.TestCase):
    """20 Dec: 27 of 31 pulls built the gradient and the picture first (90-100 ms), 10 of them within ~2 s of a close.
    The closing picture stays as the made-ahead one, and the bands while the pal is the same; both only on home."""

    def fn(self, w, head):
        b = w[w.index(head):]
        return b[:b.index("\n}\n")]

    def test_kept_only_when_it_is_what_the_next_pull_shows(self):
        w = read("watch.c")
        k = self.fn(w, "static bool warm_keep(void)   //")
        for s in ("!s_pull_top", "!bands_keep()", "alerts_sig() != s_pull_sig", "s_filled_sig != s_pull_sig", "s_card_busy",
                  "s_warm = true;", "sprites_hold(SPRITES_HOLD_PULL, false);", "avatar_cover(false);"):
            self.assertIn(s, k)
        self.assertIn("nav_on_home() && !warm_busy()", self.fn(w, "static bool bands_keep(void)"))
        for f in ("static void sw_done_close(void *o)", "static void pull_done_close(void *o)"):
            d = self.fn(w, f)
            self.assertLess(d.index("if (warm_keep())"), d.index("close_all();"))
        b = self.fn(w, "void watch_pull_begin(void)")     # kept: the next pull takes it, no list_open, no picture
        self.assertLess(b.index("warm_take()"), b.index("if (!warm) {"))

    def test_freed_off_home_on_an_ask_and_for_a_video(self):
        w = read("watch.c")
        t = self.fn(w, "static void warm_tick(bool home_free)")
        self.assertIn("if ((s_warm || s_warm_step) && (!home_free || warm_busy())) { warm_drop(); return; }", t)
        self.assertIn("warm_free_keep();", self.fn(w, "void watch_warm_free(void)"))
        self.assertIn("warm_drop();", self.fn(w, "static void warm_free_keep(void)   // its picture"))
        self.assertIn("if (side) warm_free_keep();", self.fn(w, "static uint16_t *camera_still(const char *id, bool *card, int *st, int *side)"))

    def test_bands_are_messages_own(self):
        # 22 Dec 12:25 PM (owner): one purple for every pal, so Alerts draws Messages' bands, made at boot and
        # kept: none of its own, nothing read off the pal, nothing given back
        w = read("watch.c")
        for gone in ("s_stack_bd", "s_bands_pal", "bands_reusable", "avatar_pal_colours", "STACK_BACK_PCT", "ui_backdrop_free("):
            self.assertNotIn(gone, w)
        self.assertIn("s_stack_bg = ui_backdrop_create(nav_chat_bands(), lv_layer_top(), 466);", self.fn(w, "static void stack_backdrop(bool on)"))
        self.assertIn("ui_backdrop_t *nav_chat_bands(void) { return &s_chat_bd; }", read("nav.c"))


class AlertsWarmOncePerIdle(unittest.TestCase):
    """GF pass 5, 4:49 PM: 'alerts warm' 3-5 times in a row, ~175 ms each. Once per idle stay on home, in two steps."""

    def test_once(self):
        w = read("watch.c")
        t = w[w.index("static void warm_tick(bool home_free)"):]
        t = t[:t.index("\n}\n")]
        self.assertNotIn("s_warm_tried", t)   # 27 Dec: nothing made at idle (ALERTS_AHEAD_IDLE 0); the steps stay below for later
        self.assertNotIn("warm_picture();", t)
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
        self.assertNotIn("sprites_pal()", sig)          # nor the pal: the gradient is one purple for all (22 Dec)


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
        off = w[w.index("static void stack_backdrop_off(void)   //"):]
        self.assertIn("backdrop_on_screen(false);", off[:off.index("\n}\n")])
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
        self.assertIn('use_log("as lift: list scroll_bottom %d', w)   # which way a pass's drag went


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
        wd = w[w.index("static void warm_drop_ex(bool redo)   // lock held"):]
        wd = wd[:wd.index("\n}\n")]
        self.assertGreater(wd.index("cards_unshow(redo);"), wd.index("if (!s_warm) return;"))   # only a real drop, not a pull's take
        ub = w[w.index("static void cards_unshow(bool keep)   // LVGL task, lock held"):]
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
        un = w[w.index("static void cards_unshow(bool keep)   // LVGL task, lock held"):]
        un = un[:un.index("\n}\n")]
        self.assertIn("if (!keep) for (int i = 0; i < AW_BAKE_N; i++) pic_free(&s_pic[i]);", un)
        self.assertIn("static void cards_unbake(void) { cards_unshow(false); }", w)   # close / warm drop: every byte back
        fr = w[w.index("static void bake_free_cb("):]
        self.assertNotIn("heap_caps_free", fr[:fr.index("\n}\n")])   # an image going never frees a shared picture


class AlertCardSwipesFullyOffscreen(unittest.TestCase):
    """Owner 20 Dec 12:21 PM, a photo: a card dragged sideways was cut in a straight line. LVGL clips an
    overflow-visible slot's children to the slot plus its extra draw size (the tile's 20 px). While a card is off
    centre, its slot's extra draw size is the screen's width, so the card leaves whole; at 0, narrow again."""

    def test_wide_while_dragged(self):
        w = read("watch.c")
        cx = w[w.index("static void card_x(void *o, int32_t v)"):]
        cx = cx[:cx.index("\n}\n")]
        self.assertIn("slot_wide(slot_of(o), v != 0);", cx)
        sw = w[w.index("static void slot_wide("):]
        self.assertIn("lv_obj_refresh_ext_draw_size(slot);", sw[:sw.index("\n}\n")])
        self.assertIn("SLOT_WIDE) ? 466 : AW_OVERHANG", w)
        wc = w[w.index("static void wcard(lv_obj_t *parent, const wwatch_t *w, int i)   // s_mu held\n{"):]
        self.assertIn("lv_obj_add_event_cb(slot, aw_ext_cb, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);", wc[:wc.index("\n}\n")])   # Watching too


class AlertsStaysOpenWithoutGesture(unittest.TestCase):
    """Owner 20 Dec 12:21 PM: Alerts closed by itself while being read: the 60 s screens idle tick (nav.c) closed
    it. Alerts is out of it; it closes on a gesture, a talk press, or the screen resting; each close logs why."""

    def test_open(self):
        n = read("nav.c")
        so = n[n.index("static bool screens_open(void)"):]
        self.assertIn("(watch_active() && !watch_alerts_open())", so[:so.index("\n")])
        self.assertIn('if (watch_active() && !watch_alerts_open()) watch_idle_close("idle minute");', n)
        m = read("main.c")
        dz = m[m.index("static void screen_doze(void)"):]
        self.assertIn("watch_rest_close();", dz[:dz.index("\n}\n")])
        rn = m[m.index("static void screen_rest_now(void)"):]
        self.assertIn("watch_rest_close();", rn[:rn.index("\n}\n")])
        w = read("watch.c")
        ca = w[w.index("static void close_all(void)\n{"):]
        self.assertIn('use_log("alerts close: %s (%p)"', ca[:ca.index("\n}\n")])
        for why in ('s_close_why = "swipe up"', 'watch_close_now("rest"); }'):
            self.assertIn(why, w)
        for why in ('flick_close("flick up")', 'flick_close("sideways flick")'):   # 20 Dec: the flicks slide too
            self.assertIn(why, w)


class PullDownOpensAlertsOnlyOnHome(unittest.TestCase):
    """Owner 20 Dec 12:28 PM: a pull down on Music opened Messages; it should close Music to home. Alerts comes down
    only on home: home's drag (drag_cb) does nothing while any app panel is up, and Music's pull down closes it."""

    def test_only_home(self):
        n = read("nav.c")
        d = n[n.index("static void drag_cb(lv_event_t *e)"):]
        d = d[:d.index("\n}\n")]
        self.assertLess(d.index("if (s_panel) return;"), d.index("watch_pull_begin();"))   # every app is a panel
        for opener in ("s_music = new_screen();", "s_hlab = new_screen();", "s_guide = new_screen();", "s_cams = new_screen();"):
            self.assertIn(opener, n)
        ms = n[n.index("void nav_music_sheet(int phase, int dy, float v)"):]
        ms = ms[:ms.index("\n}\n")]
        self.assertIn("if (phase == 0 && dy > 0) s_music_sheet = MUSIC_PULL_HOME;", ms)
        self.assertNotIn("SHEET_CHAT : SHEET_TRAY", ms)   # Music never pulls Messages down
        ph = n[n.index("static void music_pull_home(int phase, int dy, float v)"):]
        ph = ph[:ph.index("\n}\n")]
        self.assertIn("panel_leave(466);", ph)
        self.assertIn("panel_slide(s_music, 0, false);", ph)
        self.assertNotIn("watch_pull", ph)


class AppTitlesClearStatusPill(unittest.TestCase):
    """Owner 20 Dec 12:33 PM, a photo: Cameras' "Today" was under the pill (16..46). Every app's first line starts at
    UI_CONTENT_TOP (52), below the pill, not at the old strip's 40 (or 36)."""

    def test_every_app(self):
        h = read("ui_status.h")
        self.assertIn("#define UI_PILL_BOTTOM 46", h)
        self.assertIn("#define UI_CONTENT_TOP (UI_PILL_BOTTOM + 6)", h)
        self.assertIn('_Static_assert(PILL_Y + PILL_H == UI_PILL_BOTTOM', read("ui_status.c"))
        for f, obj in (("cameras_app.c", "pg"), ("nav.c", "s_set_scroll"), ("nav.c", "s_set_park"),
                       ("haptic_lab.c", "s_scroll"), ("watch.c", "s_list"), ("watch.c", "s_under_in")):
            top = "UI_CONTENT_TOP" if obj == "s_list" else "UI_SHEET_TOP"   # Alerts (list_open lowers Watching's)
            self.assertIn("lv_obj_set_style_pad_top(%s, %s, 0);" % (obj, top), read(f), (f, obj))
        import re
        for f in ("cameras_app.c", "haptic_lab.c", "watch.c", "nav.c"):
            for m in re.finditer(r"lv_obj_set_style_pad_top\((s_list|s_scroll|s_set_scroll|s_set_park|pg|s_under_in), (\d+), 0\)", read(f)):
                self.assertGreaterEqual(int(m.group(2)), 52, (f, m.group(0)))
        self.assertGreaterEqual(int(re.search(r"#define CHAT_PAD_TOP\s+(\d+)", read("nav.c")).group(1)), 52)   # Messages
        g = re.search(r"#define GUIDE_QR_PAD", read("nav.c"))
        self.assertTrue(g)


class PalVisibleAfterCameraPlayer(unittest.TestCase):
    """Owner 20 Dec 12:34 PM: after the camera player, home had no pal for a while. The player frees the pal's frames
    (it needs their PSRAM); rebuilt, they were black until the pal next ran, after a cover lifted and after ~870 KB of
    quick-ask stills were read from the card. Now one frame is drawn at once after the rebuild, held or not, stills
    after; each step logs a "pal:" line."""

    def test_back_at_once(self):
        s = read("sprites.c")
        self.assertIn("s_rel_gone = false;\n            s_rebuilt_show = true;", s)
        self.assertIn("&& !g_own_back && !s_rebuilt_show && !s_face_new && !face_pending) {", s)
        self.assertIn("if (!s_rebuilt_show) load_talk_stills();", s)
        for line in ('"pal: back (camera player closed %d ms ago)"', '"pal: freed (%s)"', '"camera player"',
                     '"pal: no room to come back yet (PSRAM largest %u KB)"'):
            self.assertIn(line, s)
        show = s.index("        show_slot(slot, first);\n        bsp_display_unlock();\n        g_own_back = false;")
        self.assertLess(show, s.index("            s_rebuilt_show = false;"))


class PullDownClosesEveryApp(unittest.TestCase):
    """Owner 20 Dec 12:29-12:35 PM: every app slides up and a pull down always goes home; Alerts (from home) and the
    camera player are the top sheets. One tick in nav.c reads the pointer for every panel; the drawer and Music keep
    their own pulls. Every app now leaves downward."""

    def test_every_panel(self):
        n = read("nav.c")
        t = n[n.index("static void pull_down_tick(lv_timer_t *t)"):]
        t = t[:t.index("\n}\n")]
        for s in ("if (!s_pd.chat && !pd_panel_ok()) { s_pd.mode = -1; return; }", "if (dy <= 0 || dy <= LV_ABS(dx) || !top",
                  "lv_indev_reset(in, NULL);", "lv_indev_wait_release(in);", "ui_press_cancel();",
                  "lv_obj_set_style_translate_y(s_pd.panel, dy > 0 ? dy : 0, 0);"):
            self.assertIn(s, t)
        ok = n[n.index("static bool pd_panel_ok(void)"):]
        ok = ok[:ok.index("\n}\n")]
        for s in ("s_panel != s_apps", "s_panel != s_music", "!cam_alert_showing()"):
            self.assertIn(s, ok)
        rel = n[n.index("static void pd_release(void)"):]
        rel = rel[:rel.index("\n}\n")]
        self.assertIn("ui_drag_past_half((float)dy, v, 466)", rel)   # today's feel: past half or a flick
        self.assertIn("go(s_home, LV_SCR_LOAD_ANIM_NONE);", rel)
        self.assertIn("notes_slide_back();", rel)
        self.assertIn("ui_touch_tick_create(pull_down_tick, NULL);", n)   # 10 ms while touched (ui_touch_tick)
        g = n[n.index("static void go(lv_obj_t *target, lv_screen_load_anim_t anim)"):]
        self.assertIn("panel_leave(466);", g[:g.index("\n}\n")])
        self.assertNotIn("panel_leave(-466)", n)
        sc = n[n.index("static void pd_find_scroller(lv_point_t p)"):]
        sc = sc[:sc.index("\n}\n")]
        self.assertIn("UI_DRAG_OWN_VERTICAL", sc)      # the feel pad keeps its drags
        self.assertIn("s_pd.scroller = o;", sc)   # a scrolled list scrolls first (unless the pull began in the top strip: test_pull_top_strip)
        # every panel that opens with go() is a panel the tick sees (none is a screen of its own)
        for opener in ("s_hlab = new_screen();", "s_guide = new_screen();", "s_cams = new_screen();", "s_pals = new_screen();"):
            self.assertIn(opener, n)


class NoBottomEdgeClose(unittest.TestCase):
    """Owner 20 Dec 12:35 PM: the pull down is the only way home: the bottom edge's swipe up (19 Dec) is gone."""

    def test_gone(self):
        n = read("nav.c")
        cb = n[n.index("static void notes_drag_cb(lv_event_t *e)\n{"):]
        cb = cb[:cb.index("\n}\n")]
        self.assertNotIn("close_edge_start", cb)
        self.assertNotIn("ui_close_strip(", n)
        self.assertNotIn("UI_CLOSE_STRIP_Y", read("haptic_lab.c"))


class CameraPlayerSwipeUpCloses(unittest.TestCase):
    """Owner 20 Dec 12:35 PM: a swipe up on the camera player closes it back where you were, from anywhere on it,
    the grabber at the bottom too (it opened Messages, 19 Dec)."""

    def test_back_where_you_were(self):
        c = read("cam_alert.c")
        g = c[c.index("static void gesture_cb(lv_event_t *e)"):]
        self.assertNotIn("LV_DIR_TOP", g[:g.index("\n}\n")])   # the shared push follows the finger instead
        self.assertIn("static void push_gone(void *o) { (void)o; free_all(); }", c)


class WatchingIsABottomSheet(unittest.TestCase):
    """Owner 20 Dec 12:35 PM: Watching joins the apps: it slides up from the bottom (one picture, the pal held) and a
    pull down from its list's top takes it home. Alerts (page 3) keeps coming down from home and swiping up."""

    def test_up_and_down(self):
        w = read("watch.c")
        o = w[w.index("void watch_open_list(void)\n{"):]
        o = o[:o.index("\n}\n")]
        for s in ("list_open(0);", "close_lift_begin();", "sw_apply(NULL, 466);", "gp_spring(&s_sw_y, sw_apply, sw_done_back, 466, 0, 0, 0.40f, 0.90f);"):
            self.assertIn(s, o)
        self.assertIn("WATCHING_PULL = { UI_SHEET_DOWN, 2, watching_can, sheet_begin, sheet_move, sheet_end };", w)   # past half, as every app
        self.assertIn("return sheet_can(false) && lv_obj_get_scroll_y(s_list) <= 0; }", w)   # from the list's top
        self.assertIn("gone ? (up ? -466 : 466) : 0, v,", w)


class MessagesPullDown(unittest.TestCase):
    """Owner 20 Dec 12:29 PM: Messages slides up like every app and a pull down takes it home, through the same tick
    (GF: no Messages-only copy). Top edge only (owner 20 Dec 1:07 PM): a pull from the top band closes; on the bubbles a
    pull always scrolls, even at the oldest. The ask is cancelled on the way out as before (s_chat_swiped)."""

    def test_rises_and_pulls_down(self):
        n = read("nav.c")
        a = n[n.index("static void apply_sheet(int which, float v)"):]
        self.assertIn("lv_obj_set_style_translate_y(s_open_back ? s_open_back : s_chat_sheet, (int32_t)((1.0f - v) * 466), 0);", a[:a.index("\n}\n")])
        t = n[n.index("static void pull_down_tick(lv_timer_t *t)"):]
        t = t[:t.index("\n}\n")]
        self.assertIn("s_pd.chat = pd_chat_ok();", t)
        self.assertIn("if (s_pd.p0.y >= PD_CHAT_BAND) { s_pd.mode = -1; return; }", t)   # the bubbles always scroll
        self.assertIn("apply_sheet(SHEET_CHAT, 1.0f - (dy > 0 ? dy : 0) / SHEET_D);", t)
        r = n[n.index("static void pd_release(void)"):]
        r = r[:r.index("\n}\n")]
        self.assertIn("s_chat_swiped = true;", r)            # main.c cancels the ask, as the swipe up did
        self.assertIn("settle_v(SHEET_CHAT, !gone, -v);", r)  # the chat's own spring and fps lines
        self.assertIn("#define PD_CHAT_BAND 110", n)   # the pill and title area (owner 20 Dec 3:24 PM: easier)
        self.assertNotIn("lv_obj_set_pos(zone, 0, CHAT_GRAB_Y);", n)   # no bottom-edge swipe up
        self.assertIn("gp_spring(&s_pop, pop_apply, pop_done, 90, 0, 0, 0.38f, 0.55f);", n)   # a reply's pop rises

    def tick(self):
        n = read("nav.c")
        t = n[n.index("static void pull_down_tick(lv_timer_t *t)"):]
        return t[:t.index("\n}\n")]

    def test_held_after_decline(self):
        # 20 Dec 13:09 panics: a press the tick turned down (a bubble, below the top band) and held must never move
        # Messages or a panel; only mode 2 reaches apply_sheet / translate_y (GF 4fd45f1)
        t = self.tick()
        g = t.index("if (s_pd.mode != 2) return;")
        self.assertLess(t.index("if (s_pd.p0.y >= PD_CHAT_BAND) { s_pd.mode = -1; return; }"), g)
        self.assertLess(g, t.index("apply_sheet(SHEET_CHAT, 1.0f - (dy > 0 ? dy : 0) / SHEET_D);"))
        self.assertLess(g, t.index("lv_obj_set_style_translate_y(s_pd.panel"))

    def test_no_stale_chat_or_null_panel(self):
        t = self.tick()
        m0 = t[t.index("if (s_pd.mode == 0) {"):]
        # every new press decides chat afresh, before any way out: never last press's Messages
        self.assertTrue(m0.split("\n")[1].strip().startswith("s_pd.chat = pd_chat_ok();"))
        # never pulled since boot (s_pd.panel NULL) or the panel went: nothing moves
        self.assertIn("if (!s_pd.panel || s_panel != s_pd.panel) { s_pd.mode = -1; return; }", t)
        self.assertLess(t.index("if (!s_pd.panel || s_panel != s_pd.panel)"), t.index("lv_obj_set_style_translate_y(s_pd.panel"))
        # Messages taken mid-pull by something else: not dragged back
        self.assertLess(t.index("if (s_panel || gp_spring_running(&s_v[SHEET_CHAT])) {"),
                        t.index("apply_sheet(SHEET_CHAT, 1.0f - (dy > 0 ? dy : 0) / SHEET_D);"))


class CameraPlayerReservesOneFirst(unittest.TestCase):
    """20 Dec 13:36 real use: the player slid the 352 px still at 12 fps: the pair of 464 px buffers didn't fit while the
    pal's frames were still held (PSRAM free 995 KB, largest 720 KB). One buffer is enough for the slide; the second is
    taken at camplay_start, once player mode let the pal's frames go (2.4 MB back)."""

    def test_one_then_two(self):
        c = read("camplay.c")
        r = c[c.index("uint16_t *camplay_reserve(void)"):]
        r = r[:r.index("\n}\n")]
        self.assertIn("if (!camplay_fits(free_now, largest, CAM_ALERT_PX, 1)) return NULL;", r)
        self.assertNotIn("CAM_ALERT_PX, 2)", r)
        s = c[c.index("void camplay_start("):]
        s = s[:s.index("\n}\n")]
        self.assertIn("b = a;\n            a = cam_ask(bytes + 16);", s)   # the still's buffer stays on screen
        self.assertIn("s_pre[0] = b;", s)   # not yet: kept, and tried again (cam_alert's 1 s retry)
        self.assertIn("else if (s_clip_tries++ < 5) { s_clip_wait = true; s_clip_retry_at = now_ms() + 1000; }", read("cam_alert.c"))






class AlertsPullCoversHome(unittest.TestCase):
    """20 Dec 13:46 real use: the Alerts pull at 27-31 fps, ~24 ms of drawing a frame. LVGL draws the active screen
    under the top layer in full (no cover check across them), so home was drawn under the opaque picture each frame.
    An opaque twin on home's screen, top of it, moves with the picture: home draws nothing under it."""

    def test_twin_follows_the_picture(self):
        w = read("watch.c")
        c = w[w.index("static void pull_cover_sync(void)"):]
        c = c[:c.index("\n}\n")]
        for s in ("bool on = s_pull_px && s_pull_img && !lv_obj_has_flag(s_pull_img, LV_OBJ_FLAG_HIDDEN);",
                  "lv_obj_set_style_bg_opa(s_pull_cover, LV_OPA_COVER, 0);", "lv_obj_t *scr = lv_screen_active();",
                  "lv_obj_set_style_translate_y(s_pull_cover, lv_obj_get_style_translate_y(s_pull_img, 0), 0);",
                  "lv_obj_move_foreground(s_pull_cover);"):
            self.assertIn(s, c)
        a = w[w.index("static void sw_apply(void *o, int32_t v)"):]
        a = a[:a.index("\n}\n")]
        self.assertTrue(a.rstrip().endswith("pull_cover_sync();"))   # after the picture moved
        d = w[w.index("static void pull_pic_drop(bool back)"):]
        self.assertIn("if (s_pull_cover) lv_obj_add_flag(s_pull_cover, LV_OBJ_FLAG_HIDDEN);", d[:d.index("\n}\n")])
        # the reason it's needed: LVGL draws the top layer over the screen unconditionally
        lv_refr = FW.parent / "managed_components/lvgl__lvgl/src/core/lv_refr.c"
        if not lv_refr.exists() and not os.environ.get("PUFFS_NEED_LVGL"):
            self.skipTest("LVGL source not fetched in this checkout (the build checkout has it)")
        r = lv_refr.read_text()
        self.assertIn("refr_obj_and_children(layer, lv_display_get_layer_top(disp_refr));", r)


class AlertsCloseAlwaysAnimates(unittest.TestCase):
    """Owner 20 Dec 1:49 PM: dragging Alerts up "sometimes closes without animation, sometimes follows my finger".
    13:45-13:46 log: four "alerts close: flick up": LVGL's gesture, when the list could still scroll, called
    close_all() at once. Every close now slides one picture off from where it is, with the flick's speed."""

    def test_flicks_slide(self):
        w = read("watch.c")
        g = w[w.index("static void list_gesture_cb(lv_event_t *e)"):]
        g = g[:g.index("\n}\n")]
        self.assertNotIn("close_all()", g)
        self.assertIn('flick_close("flick up")', g)
        f = w[w.index("static void flick_close(const char *why)"):]
        f = f[:f.index("\n}\n")]
        for s in ("close_lift_begin();", "gp_spring(&s_sw_y, sw_apply, sw_done_close, s_sw_y, up ? -466 : 466",
                  "bool up = s_list_page == 3;"):
            self.assertIn(s, f)




class PullCoverNoStalePointer(unittest.TestCase):
    """GF review (20 Dec): the Alerts pull's opaque twin lives on whichever screen was active; deleted with it,
    its pointer is cleared (yesterday's crash class: a freed object moved by a later frame)."""

    def test_cleared_on_delete(self):
        w = read("watch.c")
        self.assertIn("static void pull_cover_gone_cb(lv_event_t *e) { (void)e; s_pull_cover = NULL; }", w)
        self.assertIn("lv_obj_add_event_cb(s_pull_cover, pull_cover_gone_cb, LV_EVENT_DELETE, NULL);", w)


class MessagesSheetSplit(unittest.TestCase):
    """20 Dec: Messages opened at 18-27 fps and closed at 38-42 in real use. Each open and close now also logs the
    render split (draw vs the panel's wait) and how much of the screen each frame redraws."""

    def test_split_and_redraw(self):
        n = read("nav.c")
        b = n[n.index("static void sheet_meas_begin(int which)"):]
        b = b[:b.index("\n}\n")]
        self.assertIn('if (which == SHEET_CHAT) ui_meas_begin("messages sheet");', b)
        e = n[n.index("static void sheet_meas_end(int which)"):]
        self.assertIn('if (which == SHEET_CHAT) ui_meas_end("messages sheet");', e[:e.index("\n}\n")])
        m = read("ui_meas.c")
        self.assertIn("lv_display_add_event_cb(lv_display_get_default(), inv_cb, LV_EVENT_INVALIDATE_AREA, NULL);", m)
        self.assertIn("kpx/fr", m)


class MessagesPullEasier(unittest.TestCase):
    """Owner 20 Dec 3:24 PM: "still a bit hard for me to drag down messages". Top edge only stays (their pick); the
    band is the pill and title area (y < 110), and Messages closes past a third (flick projected included); every
    other app keeps past half. Each Messages pull logs where it started, how far, how fast and what happened."""

    def test_easier(self):
        n = read("nav.c")
        self.assertIn("#define PD_CHAT_BAND 110", n)
        self.assertIn("#define PD_CHAT_CLOSE_FRAC 3", n)
        r = n[n.index("static void pd_release(void)"):]
        r = r[:r.index("\n}\n")]
        self.assertIn("ui_drag_past_half((float)dy, v, 2.0f * 466 / PD_CHAT_CLOSE_FRAC)", r)
        self.assertIn("ui_drag_past_half((float)dy, v, 466)", r)    # the other apps: past half, unchanged
        self.assertIn('"messages pull: from y %d, %d px, %.2f px/ms: %s"', r)
        # a third of the screen closes it, a quarter doesn't (no flick)
        self.assertTrue(160 > (2 * 466 / 3) / 2 > 116)


class SheetGrabBar(unittest.TestCase):
    """Owner 20 Dec 4:25-4:27 PM: two bars on a sheet, "I like the larger whiter version"; the bars at the bottom of
    Pals (the Monster) and Settings go. One shared bar at the top of every bottom sheet, none of a screen's own."""

    def test_library(self):
        h, c = read("ui_drag.h"), read("ui_drag.c")
        for d in ("GRAB_W   120", "GRAB_H   6", "GRAB_Y   48", "GRAB_RGB 0xA8A8AD"):
            self.assertIn("#define UI_SHEET_" + d, h)
        g = c[c.index("void ui_sheet_grabber(lv_obj_t *sheet, int y)"):]
        self.assertIn("LV_OBJ_FLAG_FLOATING", g)
        self.assertIn("if (lv_obj_has_flag(c, LV_OBJ_FLAG_USER_4)) g = c;", g)            # found again: never two
        self.assertEqual(g.count("lv_obj_create("), 1)
        self.assertIn("lv_obj_remove_flag(g, LV_OBJ_FLAG_CLICKABLE", g)                    # never a second touch zone
        import math
        for y in (48, 12):
            self.assertLess(60, math.sqrt(233 ** 2 - (233 - y) ** 2))
        self.assertIn("#define UI_SHEET_TOP   66", read("ui_status.h"))

    def test_every_bottom_sheet_once(self):
        n, w = read("nav.c"), read("watch.c")
        go = n[n.index("static void go(lv_obj_t *target, lv_screen_load_anim_t anim)"):]
        self.assertIn("ui_sheet_grabber(target, target == s_music ? -1 : UI_SHEET_GRAB_Y);", go[:go.index("\n}\n")])
        self.assertEqual(n.count("sheet_grabber(s_chat_sheet);"), 1)
        self.assertEqual(n.count("sheet_grabber(s_apps);"), 1)
        self.assertEqual(n.count("UI_SHEET_GRAB_BOTTOM"), 0)   # a bottom sheet's is at its top, only
        self.assertIn("ui_sheet_grabber(s_list, page != 3 ? UI_SHEET_GRAB_Y : -1);", w)
        self.assertIn("ui_sheet_grabber(s_list, s_list_page != 3 ? UI_SHEET_GRAB_Y : -1);", w)

    def test_top_sheets_mirrored(self):
        """Owner 20 Dec 6:16 PM: Alerts' and the video's bar mirrors the bottom sheets', one each, one library."""
        h, w, c = read("ui_drag.h"), read("watch.c"), read("cam_alert.c")
        self.assertIn("#define UI_SHEET_GRAB_BOTTOM (466 - UI_SHEET_GRAB_Y - UI_SHEET_GRAB_H)", h)
        self.assertEqual(w.count("ui_sheet_grabber(s_list_strip, UI_SHEET_GRAB_BOTTOM - DRAG_HOME_STRIP_Y);"), 1)
        self.assertEqual(c.count("ui_sheet_grabber(s_root, UI_SHEET_GRAB_BOTTOM);"), 1)
        self.assertNotIn("home bar", w[w.index("s_list_strip = lv_obj_create"):w.index("hide(s_list_strip, page != 3);")])
        self.assertGreater(466 - 48 - 6, 466 - 64)   # under the camera's words (CAM_WORDS_Y -64), never on them
        self.assertIn("ALERTS_PULL = { UI_SHEET_UP, 3, alerts_can, sheet_begin, sheet_move, sheet_end };", w)
        for f in ("watch.c", "cam_alert.c"):
            self.assertNotIn("lv_indev_wait_release", read(f), f)   # no drag code of their own
        p = read("ui_sheet_pull.c")
        self.assertIn("s_on->move(y * s_on->dir > 0 ? y : 0);", p)   # 1:1, both ways, never past its place
        self.assertIn("2.0f * 466 / s_on->frac", p)
        self.assertIn('"ui_sheet_pull.c"', read("CMakeLists.txt"))

    def test_no_bar_or_handler_of_its_own(self):
        n = read("nav.c")
        for f in ("nav.c", "cameras_app.c", "haptic_lab.c"):
            self.assertIsNone(__import__("re").search(r"\*(bar|grab|strip) = (box|plain)\(", read(f)), f)
        self.assertIn("hide(s_list_strip, page != 3);", read("watch.c"))                    # Alerts' alone
        self.assertEqual(n.count("notes_drag_cb, LV_EVENT_PRESSED"), 1)                     # one drag handler: the drawer's
        self.assertIn("lv_obj_t *panels[] = { s_apps };", n)


class PullFollowsFinger1to1(unittest.TestCase):
    """Owner 20 Dec 3:27 PM: the sheet follows the finger. The pull's travel is the finger's from where it landed,
    unscaled, on Messages and on every app."""

    def test_one_to_one(self):
        n = read("nav.c")
        t = n[n.index("static void pull_down_tick(lv_timer_t *t)"):]
        t = t[:t.index("\n}\n")]
        self.assertIn("int32_t dy = ui_drag_move(&s_pd.g, p.y);", t)
        self.assertIn("apply_sheet(SHEET_CHAT, 1.0f - (dy > 0 ? dy : 0) / SHEET_D);", t)
        self.assertIn("lv_obj_set_style_translate_y(s_pd.panel, dy > 0 ? dy : 0, 0);", t)
        self.assertIn("#define SHEET_D 466.0f", n)
        self.assertIn("lv_obj_set_style_translate_y(s_open_back ? s_open_back : s_chat_sheet, (int32_t)((1.0f - v) * 466), 0);", n)
        d = read("ui_drag.c")
        self.assertIn("g->d = pos - g->p0;", d)   # no damping in the library


class PullNotSettledMidPull(unittest.TestCase):
    """Owner 20 Dec 3:24-3:30 PM: "still really struggling to get messages down". The nav tick's half-open watchdog
    (s_drag NONE, the sheet between 0 and 1, no spring) sprang Messages back open under the finger mid-pull; the
    pull then saw a spring and let go. It skips Messages while the shared pull holds it."""

    def test_watchdog_skips_the_pull(self):
        n = read("nav.c")
        w = n[n.index("// a sheet never stays half open"):]
        w = w[:w.index("bsp_display_unlock();")]
        self.assertIn("if (s_pd.mode == 2) continue;", w)   # any sheet the shared pull holds, not a Messages case
        self.assertLess(n.index("static struct { int mode; lv_point_t p0;"), n.index("// a sheet never stays half open"))
        t = n[n.index("static void pull_down_tick(lv_timer_t *t)"):]
        self.assertIn('"messages pull: from y %d, %d px: taken over (%s)"', t[:t.index("\n}\n")])


class TalkFromCameraPlayer(unittest.TestCase):
    """Owner 20 Dec 3:25 PM: a talk press while the camera video is open only collapsed it. It goes to Messages at
    that alert and listens there (Tell Puffs' path), with Messages in place before the player goes (no home)."""

    def test_route(self):
        c = read("cam_alert.c")
        t = c[c.index("bool cam_alert_tell(void)"):]
        t = t[:t.index("\n}\n")]
        self.assertLess(t.index("nav_chat_open_over();"), t.index("free_all();"))
        self.assertIn("watch_open_alert_listen(s_fold_id);", t)
        m = read("main.c")
        p = m[m.index("case EV_PTT_START:"):]
        self.assertLess(p.index("cam_alert_tell()) break;"), p.index("listening_began();"))
        b = c[c.index("static void tell_cb("):]   # the on-screen Add context goes the same way: no home between
        self.assertIn("cam_alert_tell();", b[:b.index("\n}\n")])
        self.assertIn("bool cam_alert_tell(void);", read("cam_alert.h"))
        w = read("watch.c")
        self.assertIn("void watch_open_alert_listen(const char *id) { open_alert_messages(id); s_open_listen = true; }", w)


class VideoFoldsIntoMessages(unittest.TestCase):
    """Owner 20 Dec 6:19 PM: Tell Puffs on a full-screen video goes to Messages with a move of its own: the frame
    shrinks into its card, Messages rises, the voice strip comes up, then listens. From the Cameras app Messages
    never opened (nav_chat_show gives up with an app open), and an older video never listened."""

    def fn(self, src, head):
        b = src[src.index(head):]
        return b[:b.index("\n}\n")]

    def test_one_picture_moves(self):
        c = read("cam_alert.c")
        st = self.fn(c, "static void fold_step(float v, const uint16_t *still, bool drawn)")
        self.assertIn("if (!still) return;", st)
        self.assertLess(st.index("if (drawn) {"), st.index("cam_fold_px("))   # one pass: nothing painted here
        self.assertNotIn("lv_image_set_scale", st)      # never LVGL's full-screen scale
        self.assertIn("voicechat_rise();", st)
        b = self.fn(c, "static bool fold_begin(void)")
        self.assertLess(b.index("parts_hide();"), b.index("nav_chat_fold_in("))
        self.assertIn("MALLOC_CAP_SPIRAM", b)
        self.assertNotIn("player_mode(", b)             # the pal's frames come back after it lands
        self.assertIn("if (s_fold_at && (!nav_chat_fold_moving() || now_ms() - s_fold_at > 4000))", c)   # never stuck halfway, never cut short

    def test_messages_moves_as_one_picture(self):
        """20 Dec 6:42 PM, "a little janky": the live rows were drawn at every step."""
        n = read("nav.c")
        t = self.fn(n, "static void fold_shot_take(void)")
        self.assertIn("ui_shot_take(&s_fold_pic, s_chat_sheet, bands)", t)   # in bands like an open (28 Dec)
        self.assertIn("fold_cover_cb, LV_EVENT_COVER_CHECK", t)     # nothing under it is drawn
        d = self.fn(n, "static void fold_draw_cb(lv_event_t *e)")    # 6:55 PM, 22 fps: now one write a pixel
        self.assertIn("cam_fold_row(d, c.x1, c.x2, y, sheet, still, s_fold_vx, s_fold_vy, s_fold_w, s_fold_h);", d)
        self.assertLess(d.index('ui_layer_drain(layer, "sheet fold")'), d.index("cam_fold_row("))
        self.assertNotIn("static void chat_warm(", n)   # 27 Dec: no Messages warm at all (it waited out a video)
        self.assertIn("if (fold_held()) { fold_shot_place(px);", self.fn(n, "static void fold_apply(void *o, int32_t px)"))
        f = self.fn(n, "bool nav_chat_fold_in(")
        self.assertLess(f.index("lv_obj_update_layout(s_chat_sheet);"), f.index("fold_shot_take();"))
        self.assertLess(f.index("fold_shot_take();"), f.index("gp_spring(&s_v"))
        for w in ("void nav_chat_open_over(void)   //", "void nav_chat_fold_landed(void)"):   # given back both ways
            self.assertIn("fold_shot_drop();", self.fn(n, w))

    def test_video_rests_just_above_the_waveform(self):
        """Owner 20 Dec 7:34 PM: "just above the waveform, such that the distance between two message bubbles is the same"."""
        n = read("nav.c")
        self.assertIn("#define VIDEO_REST_Y (VC_CAP_TOP - CHAT_GAP_GROUP)", n)
        self.assertIn("#define VC_CAP_TOP (HOME_MIC_CY - VC_CAP_H / 2)", read("voicechat.h"))
        self.assertIn("ui_frost_bar(s_ov, VC_CAP_X, VC_CAP_TOP,", read("voicechat.c"))   # the one edge both use
        m = self.fn(n, "static bool chat_card_mid(const char *id)   //")
        self.assertIn("lv_obj_move_to_index(row, -1);", m)            # nothing newer under it
        self.assertIn("int want = lv_obj_get_height(s_chat_list) - VIDEO_REST_Y;", m)
        self.assertIn("-((a.y2 + 1 - L.y1) - VIDEO_REST_Y)", m)
        for f in ("static void start_reply(void)\n{", "void nav_chat_end(const char *you, const char *claude)"):
            self.assertIn("nav_chat_mid_end();", self.fn(n, f))         # its words come back
        li = self.fn(n, "void nav_chat_listen(void)")
        self.assertIn("if (!stay) maybe_timestamp();", li)
        self.assertLess(li.index("you_typing();"), li.index("chat_card_mid(s_fold_stay)"))
        v = read("voicechat.c")
        self.assertLess(v.index("nav_chat_mid_end();"), v.index("leave_begin(now);\n}\n\n"))   # (no fold since 22 Dec 9:23 PM)

    def test_messages_opens_as_one_picture(self):
        """20 Dec: opening drew live rows, 31-36 ms a frame; closing 8-12."""
        n = read("nav.c")
        take = self.fn(n, "static void open_shot_take(void)     //")
        self.assertIn("if (!bands) return;", take)      # no room, not even in bands (22 Dec): live, as before
        self.assertIn("< OPEN_SHOT_KB * 1024) watch_warm_free();", take)   # Alerts' made-ahead picture lets go first (20 Dec 9:52 PM)
        self.assertLess(take.index("watch_warm_free();"), take.index("if (!bands) return;"))
        self.assertIn("if (which == SHEET_CHAT && open) open_shot_take();", n)
        self.assertIn("if (s_drag == DRAG_CHAT && !s_base) open_shot_take();", n)
        stop = self.fn(n, "static void stop_settle(int which)\n")
        self.assertIn("open_shot_drop();", stop)                 # anything stopping the move gets the real sheet
        done = self.fn(n, "static void settle_done(void *obj)")
        self.assertLess(done.index("sheet_meas_end("), done.index("open_shot_drop();"))
        self.assertIn("%.1f fps, %d kpx/fr (", read("ui_meas.c"))   # first, before the log's cut-off

    def test_a_clip_that_never_started_says_why(self):
        c = read("cam_alert.c")
        self.assertIn('use_log("camera clip: %d tries in %d ms, never started', c)
        for f in ("static void free_all(void)   // display lock held", "static void parts_hide(void)"):
            b = self.fn(c, f)
            self.assertLess(b.index("clip_never();"), b.index("s_clip_wait = false;"))
        w = read("watch.c")
        kinds = w[w.index("typedef enum { J_SAY"):].split("}")[0].count("J_")
        names = w[w.index("static const char *const N[] = {"):].split("};")[0].count('"') // 2
        self.assertEqual(kinds, names)

    def test_alerts_out_of_the_way(self):
        t = self.fn(read("cam_alert.c"), "bool cam_alert_tell(void)")
        self.assertLess(t.index('watch_close_now("a video to Messages");'), t.index("fold_begin();"))

    def test_messages_side(self):
        n = read("nav.c")
        f = self.fn(n, "bool nav_chat_fold_in(")
        for s in ("panel_close_now();", "chat_card_mid(id);", "- lv_obj_get_style_translate_y(s_chat_sheet, 0);",
                  "gp_spring(&s_v[SHEET_CHAT], fold_apply, fold_end, 1, SHEET_D, 0, DRAG_SHEET_RESPONSE, DRAG_SHEET_DAMPING);"):
            self.assertIn(s, f)
        self.assertLess(f.index("lv_obj_update_layout(s_chat_sheet);"), f.index("gp_spring(&s_v"))   # laid out before, not during
        for w in ("fold_apply(void *o, int32_t px)",):
            self.assertNotIn("update_layout", self.fn(n, "static void " + w))
        self.assertIn("tell puffs fold: %.1f fps", n)
        self.assertIn("panel_close_now();", self.fn(n, "void nav_chat_open_over(void)"))
        self.assertIn('if (s_open_listen) nav_chat_tap_inject(s_open_alert, "Ask");', read("watch.c"))

    def test_strip_rises_first(self):
        v = read("voicechat.c")
        self.assertIn("(s_phase == VC_IDLE || s_phase == VC_RISE)) rec_begin(chat, now);", v)   # (it builds the strip, 28 Dec)
        self.assertIn("now - s_t0 > VC_RISE_WAIT_MS) overlay_off();", v)   # the mic never opened: gone
        self.assertIn("rise_y(s_ov, 0);", self.fn(v, "static void overlay_off(void)\n{"))

    def test_geometry(self):
        import ctypes, subprocess, tempfile, os
        d = tempfile.mkdtemp()
        so = os.path.join(d, "l.so")
        subprocess.run(["cc", "-shared", "-fPIC", "-fsanitize=undefined", "-I", str(FW), str(FW / "cam_alert_logic.c"), "-o", so, "-lm"], check=True)
        L = ctypes.CDLL(so)
        L.cam_fold_at.argtypes = [ctypes.c_float, ctypes.c_int, ctypes.c_int] + [ctypes.POINTER(ctypes.c_int)] * 3
        x, y, h, last, lasth = ctypes.c_int(), ctypes.c_int(), ctypes.c_int(), 465, 465
        for i in range(-2, 108):
            s = L.cam_fold_at(i / 100, 233, 292, x, y, h)
            self.assertTrue(379 <= s <= min(last, 464) and 274 <= h.value <= min(lasth, 464) and h.value <= s)
            last, lasth = s, h.value
            if i == 0: self.assertEqual((s, h.value, x.value, y.value), (464, 464, 1, 1))
        self.assertEqual((last, lasth, x.value, y.value), (379, 274, 233 - 189, 292 - 137))   # exactly the media bubble (22 Dec)
        still = (ctypes.c_uint16 * (352 * 352))(*[(i * 7) & 0xFFFF for i in range(352 * 352)])
        out = (ctypes.c_uint16 * (464 * 464 + 8))(*([0xBEEF] * (464 * 464 + 8)))
        for w, hh in ((464, 464), (402, 340), (352, 352)):
            L.cam_fold_px(out, still, w, hh)
        self.assertEqual(list(out[464 * 5:464 * 5 + 352]), list(still[352 * 5:352 * 6]))   # at 352 square: the still's own pixels
        self.assertEqual(list(out[464 * 464:]), [0xBEEF] * 8)
        L.cam_fold_px(out, still, 379, 274)   # the bubble with its tail: a centre crop, the still's middle rows
        self.assertEqual(out[0], still[(52 * 352 // 379) * 352])
        # the one-pass row: the same picture as the painted one, Messages (or black) round it, in any strip, no overrun
        L.cam_fold_px(out, still, 402, 340)
        sheet = (ctypes.c_uint16 * 466)(*range(1000, 1466))
        for x0, x1, y in ((0, 465, 200), (0, 465, 20), (100, 150, 200), (0, 40, 60), (440, 465, 369), (0, 465, 370)):
            for sh in (sheet, None):
                d = (ctypes.c_uint16 * 470)(*([0xBEEF] * 470))
                L.cam_fold_row(d, x0, x1, y, sh, still, 32, 30, 402, 340)
                want = [out[464 * (y - 30) + x - 32] if 30 <= y < 370 and 32 <= x < 434 else (1000 + x if sh else 0) for x in range(x0, x1 + 1)]
                self.assertEqual(list(d[:x1 - x0 + 1]), want)
                self.assertEqual(d[x1 - x0 + 1], 0xBEEF)


class AppNamedCharacters(unittest.TestCase):
    """Owner 20 Dec 5:13 PM: "App needs to be renamed". Pals reads Characters wherever it shows; code names stay."""

    def test_no_visible_pal(self):
        import re
        n = read("nav.c")
        self.assertIn('&icon_pals, "Faces");', n)   # Faces since 23 Dec (owner's card)
        self.assertIn('current ? "Current character" :', n)
        self.assertIn('m_choice(pg, "Faces", "Watch", home_watch_on(), home_pick_cb, 0)', n)   # Display's choice (21 Dec redesign)
        for f in ("nav.c", "watch.c", "music.c", "haptic_lab.c", "cameras_app.c", "cam_alert.c", "voicechat.c", "avatar.c"):
            for m in re.finditer(r'(?:label|m_row|m_link|m_title|icon_tile|set_text|title)\([^\n]*"([^"\n]*)"', read(f)):
                self.assertIsNone(re.search(r"\b[Pp]als?\b", m.group(1)), (f, m.group(0)))
