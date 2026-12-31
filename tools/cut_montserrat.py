#!/usr/bin/env python3
"""Lean program B1 (27 Dec): LVGL's Montserrat 48 and 36 cut down to the glyphs Puffs draws with them.

The full fonts are 94.5 KB and 56 KB of constants (every ASCII letter plus ~60 symbols), all copied into PSRAM
at boot; Puffs uses them for a handful of symbols (music's transport, the bell) and the battery page's
percentage. This finds those glyphs in the source and writes firmware/main/montserrat_<px>_cut.c with only
them: the same pixels, metrics, line height and kerning as LVGL's own font file (copied byte for byte from
managed_components/lvgl__lvgl/src/font/lv_font_montserrat_<px>.c, nothing re-rasterised, no download).

How the glyphs are found (anything it can't read stops it, so a new use can't slip by uncounted):
  * every statement in firmware/main that names the cut font (montserrat_<px>_cut): its LV_SYMBOL_* and
    string literals;
  * the label handles those statements make ("x = label(..)", "x = round_btn(.., &x_l)"), and every later
    text those handles get (set_text, lv_label_set_text, set_if_changed, set_fmt_if_changed): LV_SYMBOL_*,
    literals, and "%d" as the digits and "-".

And (30 Dec) 28, 22 and 16: they draw symbols only, by themselves and as the fallback of the Inter fonts, which have every
letter. They keep every LV_SYMBOL_* any source in firmware/main names, and LVGL's own names (lv_font_montserrat_28): LVGL's
files of them are off, main/CMakeLists.txt declares these.

Usage: python3 -I tools/cut_montserrat.py [--check]    (--check: exit 1 if a written file is out of date)
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAIN = ROOT / "firmware" / "main"
LVF = ROOT / "firmware" / "managed_components" / "lvgl__lvgl" / "src" / "font"
SIZES = (48, 36)
SYMBOLS_ONLY = (28, 22, 16)
SETTERS = ("set_text", "lv_label_set_text", "set_if_changed", "set_fmt_if_changed", "glow_set")


def symbols():
    out = {}
    for m in re.finditer(r'#define\s+(LV_SYMBOL_\w+)\s+"((?:\\x[0-9A-Fa-f]{2})+)"',
                         (LVF / "lv_symbol_def.h").read_text()):
        out[m.group(1)] = bytes(int(h, 16) for h in re.findall(r"\\x([0-9A-Fa-f]{2})", m.group(2))).decode()
    return out


TOKENS = re.compile(r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|//[^\n]*|/\*.*?\*/', re.S)


def strip_comments(src):
    return TOKENS.sub(lambda m: " " if m.group(0)[0] == "/" else m.group(0), src)


def statements(src):
    """Statements: split on ';' outside strings and character literals, comments gone."""
    src = strip_comments(src)
    out, start = [], 0
    for m in re.finditer(r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|;', src):
        if m.group(0) == ";":
            out.append(src[start:m.end()])
            start = m.end()
    return out


def literal_chars(text, syms):
    chars = set()
    for name in re.findall(r"\bLV_SYMBOL_\w+", text):
        if name not in syms:
            raise SystemExit(f"unknown symbol {name}")
        chars.add(syms[name])
    for lit in re.findall(r'"((?:[^"\\]|\\.)*)"', text):
        lit = lit.replace("%%", "%")
        if "%d" in lit:
            chars.update("0123456789-")
            lit = lit.replace("%d", "")
        if re.search(r"%[^%]", lit) or "\\" in lit:
            raise SystemExit(f"can't read the text {lit!r}: add it to tools/cut_montserrat.py by hand")
        chars.update(lit)
    return chars


def used_chars(px, syms):
    font = f"montserrat_{px}_cut"
    chars, sites = set(), []
    for p in sorted(MAIN.glob("*.c")):
        src = p.read_text()
        if font not in src:
            continue
        sts = statements(src)
        handles = set()
        for st in sts:
            if f"&{font}" not in st:
                continue
            sites.append(p.name)
            chars |= literal_chars(st, syms)
            m = re.search(r"(\w+)\s*=\s*\w+\s*\(", st)
            if m:
                handles.add(m.group(1))
            handles.update(re.findall(r"&(\w+_l)\b", st))
            if "lv_obj_set_style_text_font" in st:   # font set on an existing label: its texts follow
                handles.add(re.search(r"lv_obj_set_style_text_font\(\s*(\w+)", st).group(1))
        for st in sts:
            for setter in SETTERS:
                for m in re.finditer(rf"\b{setter}\(\s*(\w+)\s*,(.*)", st, re.S):
                    if m.group(1) in handles:
                        arg = re.sub(r"\b(?:strcmp|strncmp|strstr|strcasecmp)\([^()]*\)", "", m.group(2))
                        if not ('"' in arg or "LV_SYMBOL_" in arg):
                            raise SystemExit(f"{p.name}: {m.group(1)} gets a text that isn't a literal: {st.strip()}")
                        chars |= literal_chars(arg, syms)
    return chars, sites


def used_symbols(syms):
    chars, sites = {" "}, []
    for p in sorted([*MAIN.glob("*.c"), *MAIN.glob("*.h"), *MAIN.glob("*.cpp")]):
        names = set(re.findall(r"\bLV_SYMBOL_\w+", strip_comments(p.read_text())))
        if names - set(syms):
            raise SystemExit(f"{p.name}: unknown symbol {names - set(syms)}")
        if names:
            sites.append(p.name)
            chars |= {syms[n] for n in names}
    return chars, sites


def parse_font(px):
    src = (LVF / f"lv_font_montserrat_{px}.c").read_text()
    body = src.split("glyph_bitmap[] = {", 1)[1].split("};", 1)[0]
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    bitmap = bytes(int(x, 16) for x in re.findall(r"0x[0-9a-fA-F]+", body))
    dsc = [tuple(int(v) for v in m) for m in re.findall(
        r"\{\.bitmap_index = (\d+), \.adv_w = (\d+), \.box_w = (\d+), \.box_h = (\d+), "
        r"\.ofs_x = (-?\d+), \.ofs_y = (-?\d+)\}", src)]
    ulist = [int(x, 16) for x in re.findall(r"0x[0-9a-fA-F]+",
                                             src.split("unicode_list_1[] = {", 1)[1].split("};", 1)[0])]
    cmap = {}
    for i in range(95):
        cmap[32 + i] = 1 + i
    for i, ofs in enumerate(ulist):
        cmap[176 + ofs] = 96 + i
    assert ".range_start = 32, .range_length = 95, .glyph_id_start = 1" in src
    assert ".range_start = 176," in src and ".glyph_id_start = 96" in src

    def arr(name, typ):
        return [int(x) for x in re.findall(r"-?\d+", src.split(f"{typ} {name}[] = {{", 1)[1].split("};", 1)[0])]
    kl, kr = arr("kern_left_class_mapping", "uint8_t"), arr("kern_right_class_mapping", "uint8_t")
    kv = arr("kern_class_values", "int8_t")
    rc = int(re.search(r"\.right_class_cnt\s*=\s*(\d+)", src).group(1))
    lh = int(re.search(r"\.line_height = (\d+)", src).group(1))
    bl = int(re.search(r"\.base_line = (\d+)", src).group(1))
    up = int(re.search(r"\.underline_position = (-?\d+)", src).group(1))
    ut = int(re.search(r"\.underline_thickness = (\d+)", src).group(1))
    return dict(bitmap=bitmap, dsc=dsc, cmap=cmap, kl=kl, kr=kr, kv=kv, rc=rc, lh=lh, bl=bl, up=up, ut=ut)


def write(px, chars, name):
    f = parse_font(px)
    cps = sorted(ord(c) for c in chars)
    missing = [hex(c) for c in cps if c not in f["cmap"]]
    if missing:
        raise SystemExit(f"Montserrat {px} has no glyph for {missing}")
    gids = [f["cmap"][c] for c in cps]
    starts = sorted(set(d[0] for d in f["dsc"][1:])) + [len(f["bitmap"])]
    data, dsc = bytearray(), []
    for g in gids:
        bi, adv, w, h, ox, oy = f["dsc"][g]
        n = (w * h * 4 + 7) // 8
        piece = f["bitmap"][bi:bi + n] if w and h else b""
        if w and h:   # each glyph's bytes run to the next glyph's start: the slice must be exactly that
            nxt = next(x for x in starts if x > bi)
            assert nxt - bi == n, (hex(g), nxt - bi, n)
        dsc.append((len(data), adv, w, h, ox, oy))
        data += piece
    # kerning: only the classes these glyphs use, renumbered
    lcls = sorted(set(f["kl"][g] for g in gids) - {0})
    rcls = sorted(set(f["kr"][g] for g in gids) - {0})
    lmap = {c: i + 1 for i, c in enumerate(lcls)}
    rmap = {c: i + 1 for i, c in enumerate(rcls)}
    kv = [f["kv"][(l - 1) * f["rc"] + (r - 1)] for l in lcls for r in rcls]
    hx = [f"0x{b:02x}" for b in data]
    rows = ",\n".join("    " + ", ".join(hx[i:i + 16]) for i in range(0, len(hx), 16))
    glyphs = " ".join(chr(c) if 0x20 < c < 0x80 else f"U+{c:04X}" for c in cps)
    out = f'''// Generated by tools/cut_montserrat.py: LVGL's Montserrat {px} (Montserrat Medium + FontAwesome 5, SIL OFL 1.1 /
// LVGL's own font file) cut to the glyphs Puffs draws with it: {glyphs}
// Pixels, metrics, line height and kerning copied from lv_font_montserrat_{px}.c; nothing re-rasterised.
#include "lvgl.h"

static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {{
{rows}
}};

static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {{
    {{.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0}} /* id = 0 reserved */,
''' + "".join(f"    {{.bitmap_index = {d[0]}, .adv_w = {d[1]}, .box_w = {d[2]}, .box_h = {d[3]}, .ofs_x = {d[4]}, "
              f".ofs_y = {d[5]}}},   /* U+{c:04X} */\n" for d, c in zip(dsc, cps)) + f'''}};

static const uint16_t unicode_list[] = {{
    {", ".join(f"0x{c - cps[0]:x}" for c in cps)}
}};

static const lv_font_fmt_txt_cmap_t cmaps[] = {{
    {{
        .range_start = {cps[0]}, .range_length = {cps[-1] - cps[0] + 1}, .glyph_id_start = 1,
        .unicode_list = unicode_list, .glyph_id_ofs_list = NULL, .list_length = {len(cps)}, .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY
    }}
}};

static const uint8_t kern_left_class_mapping[] = {{
    0, {", ".join(str(lmap.get(f["kl"][g], 0)) for g in gids)}
}};

static const uint8_t kern_right_class_mapping[] = {{
    0, {", ".join(str(rmap.get(f["kr"][g], 0)) for g in gids)}
}};

static const int8_t kern_class_values[] = {{
    {", ".join(str(v) for v in kv) if kv else "0"}
}};

static const lv_font_fmt_txt_kern_classes_t kern_classes = {{
    .class_pair_values   = kern_class_values,
    .left_class_mapping  = kern_left_class_mapping,
    .right_class_mapping = kern_right_class_mapping,
    .left_class_cnt      = {len(lcls)},
    .right_class_cnt     = {len(rcls)},
}};

static const lv_font_fmt_txt_dsc_t font_dsc = {{
    .glyph_bitmap = glyph_bitmap,
    .glyph_dsc = glyph_dsc,
    .cmaps = cmaps,
    .kern_dsc = &kern_classes,
    .kern_scale = 16,
    .cmap_num = 1,
    .bpp = 4,
    .kern_classes = 1,
    .bitmap_format = 0,
}};

const lv_font_t {name} = {{
    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,
    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,
    .line_height = {f["lh"]},
    .base_line = {f["bl"]},
    .subpx = LV_FONT_SUBPX_NONE,
    .underline_position = {f["up"]},
    .underline_thickness = {f["ut"]},
    .dsc = &font_dsc,
}};
'''
    return name, out, len(data)


def main(argv):
    syms = symbols()
    stale = 0
    for px in SIZES + SYMBOLS_ONLY:
        chars, sites = used_chars(px, syms) if px in SIZES else used_symbols(syms)
        if not sites:
            raise SystemExit(f"nothing uses montserrat_{px}_cut")
        _, out, nbytes = write(px, chars, f"montserrat_{px}_cut" if px in SIZES else f"lv_font_montserrat_{px}")
        path = MAIN / f"montserrat_{px}_cut.c"
        if "--check" in argv:
            if not path.exists() or path.read_text() != out:
                print(f"{path.name} is out of date: run tools/cut_montserrat.py")
                stale = 1
            continue
        path.write_text(out)
        print(f"{path.name}: {len(chars)} glyphs, {nbytes} bytes of pixels, from {', '.join(sorted(set(sites)))}")
    return stale


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
