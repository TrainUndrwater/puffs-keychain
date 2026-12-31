"""Real LVGL on the Mac, for tests that need to know where things land and not only which numbers the code says
(20 Dec: the drawer's numbers were right and its pill still sat behind the grab bar). The library is built once
from the firmware's own copy, a few seconds, and kept in ~/.cache/puffs-lvgl; after that a test compiles in a second or two."""
import hashlib
import os
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
LVGL = ROOT / "firmware" / "managed_components" / "lvgl__lvgl"
CONF = """#pragma once
#define LV_COLOR_DEPTH 16
#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB
#define LV_USE_OS LV_OS_NONE
#define LV_DEF_REFR_PERIOD 20
#define LV_USE_DRAW_SW_ASM LV_DRAW_SW_ASM_NONE
#define LV_USE_SNAPSHOT 1
#define LV_USE_FLEX 1
#define LV_BUILD_EXAMPLES 0
#define LV_USE_LOG 0
#define LV_TXT_BREAK_CHARS " -"
""" + "".join(f"#define LV_FONT_MONTSERRAT_{n} 1\n" for n in (14, 16, 20, 22, 28, 36, 48))
FLAGS = ["-O1", "-w", "-DLV_CONF_INCLUDE_SIMPLE", "-DLV_LVGL_H_INCLUDE_SIMPLE"]


def available():
    return LVGL.exists()


def lib():
    """(archive, include flags)"""
    key = hashlib.sha1((CONF + (LVGL / ".component_hash").read_text() + str(FLAGS)).encode()).hexdigest()[:12]
    d = Path.home() / ".cache" / "puffs-lvgl" / key
    inc = [f"-I{d}", f"-I{LVGL}", f"-I{LVGL / 'src'}", *FLAGS]
    if (d / "lvgl.a").exists():
        return d / "lvgl.a", inc
    d.mkdir(parents=True, exist_ok=True)
    (d / "lv_conf.h").write_text(CONF)
    with tempfile.TemporaryDirectory(dir=d) as t:
        def one(k_src):
            o = f"{t}/{k_src[0]}.o"
            subprocess.run(["cc", "-c", *inc, str(k_src[1]), "-o", o], check=True)
            return o
        with ThreadPoolExecutor(max(2, (os.cpu_count() or 4) - 2)) as ex:
            objs = list(ex.map(one, enumerate(sorted((LVGL / "src").rglob("*.c")))))
        subprocess.run(["ar", "rcs", f"{t}/lvgl.a", *objs], check=True, stderr=subprocess.DEVNULL)
        os.replace(f"{t}/lvgl.a", d / "lvgl.a")
    return d / "lvgl.a", inc


def run(src, *extra, args=()):
    """Compiles src (C text) with the firmware's extra .c files, runs it, returns what it printed."""
    a, inc = lib()
    with tempfile.TemporaryDirectory() as t:
        (Path(t) / "t.c").write_text(src)
        subprocess.run(["cc", *inc, f"-I{FW}", f"{t}/t.c", *map(str, extra), str(a), "-lm", "-o", f"{t}/t"], check=True)
        return subprocess.run([f"{t}/t", *map(str, args)], check=True, capture_output=True, text=True).stdout


def func(src, head):
    """A whole function of the firmware, from its head to the closing brace in column 0."""
    i = src.index(head)
    while src[i:src.index("\n", i)].split("//")[0].rstrip().endswith(";"):   # a forward declaration: the next one
        i = src.index(head, i + 1)
    return src[i:src.index("\n}\n", i) + 3]
