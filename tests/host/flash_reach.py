"""Which tasks with a stack in PSRAM can reach a call that MAPS flash into memory. That freezes the cache, and with the
stack behind the cache the chip stops (30 Dec 1:55 PM and 27 Dec: GET /api/ota read the update's state in the web server).
Plain flash and NVS reads and writes are fine from any stack here: with SPIRAM_FETCH_INSTRUCTIONS and SPIRAM_RODATA on,
IDF leaves the cache on for them (SPI_FLASH_CACHE_NO_DISABLE in spi_flash_os_func_app.c).
A plain call graph over firmware/main's own C: names called in each function's body. A function only named (a callback)
doesn't count: it runs elsewhere."""
import pathlib
import re

MAIN = pathlib.Path(__file__).resolve().parents[2] / "firmware/main"
FLASH = re.compile(r"\b(esp_ota_(?:get_state_partition|get_last_invalid_partition|get_boot_partition|set_boot_partition|end|mark_app\w*|"
                   r"check_rollback\w*|erase_last\w*)|esp_(?:partition|mmu|flash)_m(?:map|ap)\w*|spi_flash_mmap\w*|esp_mmu_map\w*|"
                   r"esp_core_dump_\w+|esp_image_\w+|esp_srmodel_init|bootloader_mmap)\s*\(")
WORD = re.compile(r"\b([A-Za-z_]\w*)\s*\(")
SKIP = {"if", "for", "while", "switch", "return", "sizeof"}


def strip(s):
    s = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group().count("\n"), s, flags=re.S)
    s = re.sub(r'"(?:\\.|[^"\\\n])*"', '""', s)
    return re.sub(r"//[^\n]*", "", s)


def graph(files=None):
    """{(file, name): (calls, flash calls)}, {name: [keys]}"""
    fns, by = {}, {}
    src = files or {p.name: p.read_text(errors="replace") for p in sorted(MAIN.glob("*.c")) + sorted(MAIN.glob("*.h"))}
    for f, s in src.items():
        s = strip(s)
        for m in re.finditer(r"^(?!#|typedef|struct|enum|union|else|\})[A-Za-z_][^;{}=]*?\b([A-Za-z_]\w*)\s*\([^;{}]*\)\s*\{", s, re.M):
            i = m.end() - 1
            e = s.find("\n}", i)
            nl = s.find("\n", i)
            if "}" in s[i:nl] and s[i:nl].count("{") == s[i:nl].count("}"):
                e = nl
            b = s[i:e]
            k = (f, m.group(1))
            static = s[m.start():m.start() + 60].lstrip().startswith("static")
            old = fns.get(k, (set(), set(), static))
            fns[k] = (old[0] | (set(WORD.findall(b)) - SKIP), old[1] | set(FLASH.findall(b)), static)
            if k not in by.setdefault(m.group(1), []):
                by[m.group(1)].append(k)
    return fns, by


def paths(root, fns, by, allow=()):
    """Every way from root to a flash call, as lists of names (each function once)."""
    out, seen = [], set()

    def go(k, way):
        if k in seen or k[1] in allow:
            return
        seen.add(k)
        calls, flash, _ = fns[k]
        if flash:
            out.append(way + [k[1], sorted(flash)[0]])
        for c in sorted(calls):
            for n in by.get(c, []):
                if n[0] == k[0] or not fns[n][2]:
                    if any(x[0] == k[0] for x in by[c]) and n[0] != k[0]:
                        continue
                    go(n, way + [k[1]])
    go(root, [])
    return out


def psram_tasks(src=None):
    """(file, task function) of every task created with its stack in PSRAM, and the web server's handlers"""
    t = set()
    src = src or {p.name: p.read_text(errors="replace") for p in MAIN.glob("*.c")}
    for f, s in src.items():
        s = strip(s)
        for m in re.finditer(r"xTaskCreate(?:PinnedToCore)?WithCaps\(\s*(\w+)([^;]*);", s):
            if "SPIRAM" in m.group(2) or "INTERNAL" not in m.group(2):
                t.add((f, m.group(1)))
        for m in re.finditer(r"\.handler\s*=\s*(\w+)", s):
            t.add(("http", m.group(1)))
    return sorted(t)


if __name__ == "__main__":
    fns, by = graph()
    for f, t in psram_tasks():
        for k in by.get(t, []):
            if f in ("http", k[0]):
                for p in paths(k, fns, by):
                    print(f, " > ".join(p))
