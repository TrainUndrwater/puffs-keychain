"""Lean program (27 Dec, PSRAM work step 2): what the build leaves out so its code and constants don't take PSRAM.

The whole program is copied into PSRAM at boot in 64 KB pages (SPIRAM_XIP_FROM_PSRAM), so every page the
image sheds is 64 KB more heap. Step 2 drops the LVGL widgets nothing in Puffs creates: they were linked only
because the default theme names every enabled widget's class (code -55 KB: 38 -> 37 code pages, +64 KB heap).
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware"
DEFAULTS = (FW / "sdkconfig.defaults").read_text()
SHIPPED = (FW / "config" / "shipped.cfg").read_text()

# widget Kconfig name -> the API prefix(es) a use would show up as
DROPPED = {
    "ANIMIMG": ["lv_animimg_"], "ARCLABEL": ["lv_arclabel_"], "BUTTONMATRIX": ["lv_buttonmatrix_"],
    "CALENDAR": ["lv_calendar_"], "CHART": ["lv_chart_"], "CHECKBOX": ["lv_checkbox_"],
    "DROPDOWN": ["lv_dropdown_"], "IMAGEBUTTON": ["lv_imagebutton_"], "KEYBOARD": ["lv_keyboard_"],
    "LED": ["lv_led_"], "LIST": ["lv_list_"], "MENU": ["lv_menu_"], "MSGBOX": ["lv_msgbox_"],
    "ROLLER": ["lv_roller_"], "SCALE": ["lv_scale_"], "SLIDER": ["lv_slider_"],
    "SPAN": ["lv_spangroup_", "lv_span_"], "SPINBOX": ["lv_spinbox_"], "TEXTAREA": ["lv_textarea_"],
    "TABLE": ["lv_table_"], "TABVIEW": ["lv_tabview_"], "TILEVIEW": ["lv_tileview_"], "WIN": ["lv_win_"],
    "GRID": ["lv_obj_set_grid", "lv_grid_", "LV_GRID_"],
}
KEPT = ["IMAGE", "LABEL", "ARC", "SWITCH", "BAR", "SPINNER", "LINE", "BUTTON", "CANVAS", "FLEX",
        "SNAPSHOT", "QRCODE", "OBSERVER", "SYSMON", "PERF_MONITOR"]


def sources():
    for d in (FW / "main", FW / "components"):
        for p in d.rglob("*"):
            if p.suffix in (".c", ".cc", ".cpp", ".h") and p.is_file():
                yield p


class UnusedWidgetsOff(unittest.TestCase):
    def test_each_dropped_widget_is_off(self):
        for w in DROPPED:
            self.assertIn(f"\n# CONFIG_LV_USE_{w} is not set", DEFAULTS, w)
            self.assertNotIn(f"CONFIG_LV_USE_{w}=y", DEFAULTS + SHIPPED, w)

    def test_nothing_uses_a_dropped_widget(self):
        # (the build would fail too; this names the file at once)
        pat = re.compile("|".join(re.escape(p) for ps in DROPPED.values() for p in ps))
        for p in sources():
            m = pat.search(p.read_text(errors="ignore"))
            self.assertIsNone(m, f"{p.relative_to(FW)} uses {m and m.group(0)}: turn its widget back on")

    def test_used_ones_stay_on(self):
        for w in KEPT:   # observer: the fps monitor (sysmon) needs it; canvas: lv_qrcode builds on it
            self.assertNotIn(f"# CONFIG_LV_USE_{w} is not set", DEFAULTS + SHIPPED, w)

    def test_examples_and_demos_not_built(self):
        self.assertIn("\n# CONFIG_LV_BUILD_EXAMPLES is not set", DEFAULTS)
        self.assertIn("\n# CONFIG_LV_BUILD_DEMOS is not set", DEFAULTS)


class WakeWordNotInTheBuild(unittest.TestCase):
    """Wake words went out of use (26 Dec). The engine (WakeNet, microWakeWord, tflite-micro, micro
    front end) is already behind CONFIG_PUFFS_WAKE_WORD (off): 0 KB linked. Calls and Tell Puffs keep the
    echo canceller, which is esp-sr's audio processor, not the wake word."""

    def test_wake_word_off(self):
        self.assertNotIn("CONFIG_PUFFS_WAKE_WORD=y", DEFAULTS + SHIPPED)
        wake = (FW / "main" / "wake.c").read_text()
        self.assertIn("#else   // wake word turned off", wake)
        self.assertIn("void wake_feed(const int16_t *samples, size_t n) { (void)samples; (void)n; }", wake)

    def test_mic_path_keeps_echo_cancel_not_wake_engine(self):
        audio = (FW / "main" / "audio.c").read_text()
        self.assertIn("aec_process", audio)
        for f in ("audio.c", "live.c", "live_rtc.c", "talk.c", "voicechat.c"):
            src = (FW / "main" / f).read_text()
            for bad in ("mww.h", "esp_wn_iface", "tflite", "microfrontend"):
                self.assertNotIn(bad, src, f"{f} reaches the wake engine ({bad})")


LVF = FW / "managed_components" / "lvgl__lvgl" / "src" / "font"


def _cut_font(path):
    """(codepoint -> (dsc tuple, pixel bytes), kern lookup) from a montserrat_*_cut.c"""
    src = path.read_text()
    body = src.split("glyph_bitmap[] = {", 1)[1].split("};", 1)[0]
    bm = bytes(int(x, 16) for x in re.findall(r"0x[0-9a-fA-F]+", body))
    dsc = [tuple(int(v) for v in m) for m in re.findall(
        r"\{\.bitmap_index = (\d+), \.adv_w = (\d+), \.box_w = (\d+), \.box_h = (\d+), "
        r"\.ofs_x = (-?\d+), \.ofs_y = (-?\d+)\}", src)]
    start = int(re.search(r"\.range_start = (\d+)", src).group(1))
    ofs = [int(x, 16) for x in re.findall(r"0x[0-9a-f]+", src.split("unicode_list[] = {", 1)[1].split("};", 1)[0])]
    out = {}
    for i, o in enumerate(ofs):
        bi, adv, w, h, ox, oy = dsc[i + 1]
        out[start + o] = ((adv, w, h, ox, oy), bm[bi:bi + (w * h * 4 + 7) // 8])
    return out


@unittest.skipUnless(LVF.is_dir(), "LVGL not downloaded (managed_components)")
class MontserratCut(unittest.TestCase):
    """B1: LVGL's Montserrat 48/36 (150 KB of constants) are off; main/montserrat_{48,36}_cut.c keep only the
    glyphs Puffs draws with them, found in the source by tools/cut_montserrat.py."""

    def setUp(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location("cut_montserrat", ROOT / "tools" / "cut_montserrat.py")
        self.cut = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.cut)

    def test_full_fonts_off_and_cut_ones_built(self):
        for px in (16, 22, 28, 36, 48):
            self.assertIn(f"\n# CONFIG_LV_FONT_MONTSERRAT_{px} is not set", DEFAULTS)
            self.assertNotIn(f"CONFIG_LV_FONT_MONTSERRAT_{px}=y", DEFAULTS + SHIPPED)
            self.assertIn(f'"montserrat_{px}_cut.c"', (FW / "main" / "CMakeLists.txt").read_text())
        for p in sources():   # nothing reaches for the full fonts any more
            self.assertIsNone(re.search(r"lv_font_montserrat_(36|48)\b(?!\.c)", p.read_text(errors="ignore")), p.name)

    def test_every_used_glyph_is_in_the_cut_font_and_files_are_current(self):
        syms = self.cut.symbols()
        for px in (48, 36):
            used, sites = self.cut.used_chars(px, syms)
            self.assertTrue(sites, px)
            have = _cut_font(FW / "main" / f"montserrat_{px}_cut.c")
            for ch in used:
                self.assertIn(ord(ch), have, f"montserrat {px}: {ch!r} is drawn but not in the cut font")
        used, _ = self.cut.used_symbols(syms)
        self.assertGreater(len(used), 38)
        for px in (28, 22, 16):
            have = _cut_font(FW / "main" / f"montserrat_{px}_cut.c")
            for ch in used:
                self.assertIn(ord(ch), have, f"montserrat {px}: {ch!r} is drawn but not in the cut font")
        self.assertEqual(self.cut.main(["--check"]), 0, "run tools/cut_montserrat.py")

    def test_28_22_and_16_are_asked_for_symbols_only(self):
        for p in sources():
            src = p.read_text(errors="ignore")
            if p.name.startswith("inter_") and re.search(r"\.fallback = &lv_font_montserrat_(28|22|16)\b", src):   # an Inter font: it has every letter itself
                r = [(int(a), int(b)) for a, b in re.findall(r"range_start = (\d+), \.range_length = (\d+)", src)]
                for cp in [*range(32, 127), 0xB0, 0x2022]:   # (all that's in Montserrat besides its symbols)
                    self.assertTrue(any(a <= cp < a + n for a, n in r), (p.name, hex(cp)))
                continue
            for st in self.cut.statements(src) if p.suffix == ".c" else []:
                if re.search(r"&lv_font_montserrat_(28|22|16)\b", st):
                    self.assertEqual("".join(re.findall(r'"([^"]*)"', st)), "", (p.name, st))
        cm = (FW / "main" / "CMakeLists.txt").read_text()
        for px in (28, 22, 16):
            self.assertIn(f"LV_FONT_DECLARE(lv_font_montserrat_{px})", cm)

    def test_known_texts_found(self):
        syms = self.cut.symbols()
        used48, _ = self.cut.used_chars(48, syms)
        for name in ("LV_SYMBOL_PLAY", "LV_SYMBOL_PAUSE", "LV_SYMBOL_PREV", "LV_SYMBOL_NEXT", "LV_SYMBOL_AUDIO"):
            self.assertIn(syms[name], used48, name)
        for ch in "0123456789-%":   # the battery page's "85%" and "--"
            self.assertIn(ch, used48)
        used36, _ = self.cut.used_chars(36, syms)
        for name in ("LV_SYMBOL_PLAY", "LV_SYMBOL_PAUSE", "LV_SYMBOL_PREV", "LV_SYMBOL_NEXT"):
            self.assertIn(syms[name], used36, name)

    def test_same_pixels_metrics_and_kerning_as_lvgl(self):
        for px in (48, 36, 28, 22, 16):
            full = self.cut.parse_font(px)
            have = _cut_font(FW / "main" / f"montserrat_{px}_cut.c")
            for cp, (d, pix) in have.items():
                bi, adv, w, h, ox, oy = full["dsc"][full["cmap"][cp]]
                self.assertEqual(d, (adv, w, h, ox, oy), hex(cp))
                self.assertEqual(pix, full["bitmap"][bi:bi + (w * h * 4 + 7) // 8], hex(cp))
            src = (FW / "main" / f"montserrat_{px}_cut.c").read_text()
            self.assertIn(f".line_height = {full['lh']},", src)
            self.assertIn(f".base_line = {full['bl']},", src)
            # kerning between every pair kept equals LVGL's
            def arr(name, typ):
                return [int(x) for x in re.findall(r"-?\d+", src.split(f"{typ} {name}[] = {{", 1)[1].split("};", 1)[0])]
            kl, kr, kv = arr("kern_left_class_mapping", "uint8_t"), arr("kern_right_class_mapping", "uint8_t"), \
                arr("kern_class_values", "int8_t")
            rc = int(re.search(r"\.right_class_cnt\s*=\s*(\d+)", src).group(1))
            cps = sorted(have)
            for i, a in enumerate(cps):
                for j, b in enumerate(cps):
                    ga, gb = full["cmap"][a], full["cmap"][b]
                    want = 0 if not (full["kl"][ga] and full["kr"][gb]) else \
                        full["kv"][(full["kl"][ga] - 1) * full["rc"] + full["kr"][gb] - 1]
                    got = 0 if not (kl[i + 1] and kr[j + 1]) else kv[(kl[i + 1] - 1) * rc + kr[j + 1] - 1]
                    self.assertEqual(got, want, (hex(a), hex(b)))


class BuiltSmall(unittest.TestCase):
    """30 Dec: the program's copy in slow memory had grown by 0.5 MB in two days."""

    def small(self):
        cm = (FW / "main" / "CMakeLists.txt").read_text()
        block = cm.split('PROPERTIES COMPILE_OPTIONS "-Os;-Wno-format-truncation")')[0].rsplit("set_source_files_properties(", 1)[1]
        return re.findall(r'"([\w.]+)"', block)

    def test_what_only_talks_to_the_network_is_built_small(self):
        for f in ("sonos_test.c", "sonos_direct.c", "sync.c", "mailcal_logic.c", "power.cpp", "main.c"):
            self.assertIn(f, self.small())

    def test_what_draws_sounds_or_touches_stays_fast(self):
        for f in self.small():
            src = (FW / "main" / f).read_text()
            for no in ("lv_draw_sw", "lv_draw_image", "lv_canvas", "i2s_channel_write", "LV_EVENT_PRESSING", "jpeg_dec_", "opus"):
                self.assertNotIn(no, src, f)
            self.assertFalse(re.match(r"(ui_|nav|sprites|avatar|gallery|watch|audio|haptic|touch|live\.|live_logic|live_rtc|voicechat|camplay|h264|music\.|draw\.|now)", f), f)

    def test_the_usb_logs_info_lines_are_out(self):
        self.assertIn("\nCONFIG_LOG_DEFAULT_LEVEL_WARN=y\n", (FW / "sdkconfig.defaults").read_text())
        self.assertNotIn("ESP_LOG", (FW / "main" / "use_log.c").read_text())   # the card's log is its own


if __name__ == "__main__":
    unittest.main()
