"""The Cameras app without the Mac (31 Dec): today's list on Puffs' card, and the mutes and the pause as Puffs' own. cam_own.c and
cam_own_logic.c run here with a made-up clock, card, flash and network, against the Mac's own code (puffs_cameras.Cameras)."""
import ctypes as C
import json
import os
import pathlib
import random
import re
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "companion"))
import puffs_cameras  # noqa: E402

read = lambda n: (FW / n).read_text()  # noqa: E731
CJSON = next(iter(sorted((FW.parent / "managed_components").glob("*cjson/cJSON/cJSON.c"))), None)
NOW = 1798740000                                          # 31 Dec 2026 in Pacific time
DEVS = {f"enterprises/e/devices/d{i}": f"{i}. Zone{i} camera" for i in range(1, 4)}
D1, D2, D3 = DEVS
K = puffs_cameras.cam_key
FOREVER = puffs_cameras.FOREVER

STUB = r'''
extern int t_night;
#define cam_quiet_now() (t_night != 0)
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define EXT_RAM_BSS_ATTR
#define MALLOC_CAP_SPIRAM 0
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_free free
#define portMAX_DELAY 0
typedef int SemaphoreHandle_t, nvs_handle_t, esp_err_t;
enum { NVS_READONLY, NVS_READWRITE };
enum { LIVE_IDLE, LIVE_CONNECTING };
#define ESP_OK 0
#define ESP_LOGW(...) ((void)0)
#define STORAGE_ROOT t_root
extern char t_root[200];
int xSemaphoreCreateMutex(void); void xSemaphoreTake(int, int), xSemaphoreGive(int);
int64_t esp_timer_get_time(void); time_t t_time(time_t *);
int nvs_open(const char *, int, int *), nvs_get_blob(int, const char *, void *, size_t *), nvs_set_blob(int, const char *, const void *, size_t), nvs_commit(int);
void nvs_close(int);
void use_log(const char *, ...);
bool storage_ready(void), sync_connected(void), mac_online(void), talk_busy(void), live_busy(void), app_screen_awake(void), nav_still(void);
int live_state(void);
int watch_request(const char *, bool, char *, int, int), watch_post(const char *, const char *, char *, int, int);
'''
HOST = r'''
#include "stub.h"
char t_root[200]; int t_night; int64_t t_up = 1000000, t_epoch; int t_online, t_card = 1, t_full, t_bad_flash, t_busy, t_still = 1, t_writes, t_taken;
char t_log[65536]; static unsigned char flash[600]; static size_t nflash;
int (*t_ask)(const char *path, const char *body, char *out, int cap);
int xSemaphoreCreateMutex(void) { return 1; }
void xSemaphoreTake(int m, int w) { if (t_taken++) abort(); }   // never twice
void xSemaphoreGive(int m) { t_taken--; }
int64_t esp_timer_get_time(void) { return t_up; }
time_t t_time(time_t *p) { return (time_t)t_epoch; }
int nvs_open(const char *n, int m, int *h) { return m == NVS_READWRITE && t_bad_flash; }
int nvs_get_blob(int h, const char *k, void *p, size_t *n) { if (!nflash || *n < nflash) return 1; memcpy(p, flash, nflash); *n = nflash; return 0; }
int nvs_set_blob(int h, const char *k, const void *p, size_t n) { if (strlen(k) > 15) abort(); memcpy(flash, p, nflash = n); t_writes++; return 0; }
int nvs_commit(int h) { return 0; }
void nvs_close(int h) {}
void t_flash(const void *p, int n) { memcpy(flash, p, nflash = n); }
int t_flash_get(void *p) { memcpy(p, flash, nflash); return (int)nflash; }
void use_log(const char *f, ...) { va_list a; va_start(a, f); size_t k = strlen(t_log); k += vsnprintf(t_log + k, sizeof(t_log) - k, f, a); strcpy(t_log + k, "\n"); va_end(a); }
bool storage_ready(void) { return t_card; } bool sync_connected(void) { return true; } bool mac_online(void) { return t_online; }
bool talk_busy(void) { return t_busy; } bool live_busy(void) { return t_busy; } bool app_screen_awake(void) { return true; } bool nav_still(void) { return t_still; }
int live_state(void) { return LIVE_IDLE; }
int watch_request(const char *p, bool post, char *o, int cap, int ms) { if (t_taken) abort(); return t_ask(p, NULL, o, cap); }
int watch_post(const char *p, const char *b, char *o, int cap, int ms) { if (t_taken) abort(); return t_ask(p, b, o, cap); }
size_t t_fwrite(const void *p, size_t a, size_t n, FILE *f) { t_writes++; return fwrite(p, a, t_full ? n / 2 : n, f); }
'''


class Ev(C.Structure):
    _fields_ = [("id", C.c_char * 24), ("where", C.c_char * 32), ("line", C.c_char * 128), ("at", C.c_int64), ("pic", C.c_uint8), ("frm", C.c_uint8)]


class Cam(C.Structure):
    _fields_ = [("name", C.c_char * 32), ("key", C.c_char * 12)]


class List(C.Structure):
    _fields_ = [("ev", Ev * 8), ("cam", Cam * 4), ("family_at", C.c_int64), ("nev", C.c_int32), ("ncam", C.c_int32), ("family", C.c_int32), ("set", C.c_uint8 * 4)]


class View(C.Structure):
    _fields_ = [("l", List), ("muted", C.c_int * 4), ("paused", C.c_int), ("any", C.c_bool), ("old", C.c_bool)]


ASK = C.CFUNCTYPE(C.c_int, C.c_char_p, C.c_char_p, C.POINTER(C.c_char), C.c_int)


@unittest.skipUnless(CJSON, "needs managed_components")
class Base(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tz = os.environ.get("TZ")
        os.environ["TZ"] = "America/Los_Angeles"
        time.tzset()
        cls.dir = pathlib.Path(tempfile.mkdtemp())
        (cls.dir / "stub.h").write_text(STUB)
        (cls.dir / "host.c").write_text(HOST)
        for f in ("cam_own.c", "cam_own.h", "cam_own_logic.c", "cam_own_logic.h"):
            s = read(f)
            if f == "cam_own.c":
                for h in re.findall(r'#include "([^"]+)"', s):
                    if h != "cam_own.h":
                        s = s.replace(f'#include "{h}"\n', "")
                s = s.replace('#include "cam_own.h"', '#include "stub.h"\n#include "cam_own.h"').replace("time(NULL)", "t_time(NULL)").replace("fwrite(", "t_fwrite(")
                s = s.replace('STORAGE_ROOT "/puffs/cam_today"', 'path_of("")').replace('FILE_PATH ".part"', 'path_of(".part")').replace('STORAGE_ROOT "/puffs"', 't_root')
                s = s.replace("static const char *const P[] =", "const char *const P[] =")
                s = s.replace('#include "cam_own.h"\n', '#include "cam_own.h"\nsize_t t_fwrite(const void *, size_t, size_t, FILE *);\nstatic const char *path_of(const char *x)'
                              ' { static char b[2][240]; char *o = b[*x != 0]; snprintf(o, 240, "%s/cam_today%s", t_root, x); return o; }\n', 1)
            (cls.dir / f).write_text(s)
        subprocess.run(["cc", "-c", "-O1", "-Wall", "-Wextra", "-Werror", "-o", str(cls.dir / "l.o"), str(FW / "cam_own_logic.c")], check=True)

    @classmethod
    def tearDownClass(cls):
        os.environ.pop("TZ") if cls.tz is None else os.environ.__setitem__("TZ", cls.tz)
        time.tzset()

    def setUp(self):
        self.root = pathlib.Path(tempfile.mkdtemp())
        self.n, self.epoch, self.logs, self.asked = 0, float(NOW), "", []
        p = mock.patch.object(puffs_cameras, "CACHE_DIR", self.root / "mac")
        p.start()
        self.addCleanup(p.stop)
        p = mock.patch.object(puffs_cameras, "log", lambda s: self.maclog.append(s))
        self.maclog = []
        p.start()
        self.addCleanup(p.stop)
        self.route = True                                 # False: an older bridge
        self.new_mac()
        self.flash = b""
        self.start()

    def new_mac(self):
        g = mock.Mock()
        g._names = dict(DEVS)
        g.device_name.side_effect = lambda d: DEVS.get(d, "Camera")
        self.mac = puffs_cameras.Cameras({"cameras": {"settings_file": str(self.root / "s.json"), "notes_file": str(self.root / "n.json"),
                                                      "faces_dir": str(self.root / "f")}}, None, google=g, now=lambda: self.epoch)

    def start(self, epoch=None):
        """Puffs starts: nothing but the card and the flash comes over."""
        Base.n_so = getattr(Base, "n_so", 0) + 1
        if not hasattr(Base, "so"):
            Base.so = self.dir / "a.so"
            subprocess.run(["cc", "-shared", "-fPIC", "-g", "-O1", "-w", "-fsanitize=undefined", "-fno-sanitize-recover=undefined", f"-I{self.dir}", f"-I{CJSON.parent}",
                            "-o", str(Base.so), *(str(self.dir / f) for f in ("cam_own.c", "cam_own_logic.c", "host.c")), str(CJSON)], check=True)
        so = self.dir / f"r{Base.n_so}.so"
        so.write_bytes(Base.so.read_bytes())
        self.l = l = C.CDLL(str(so))
        so.unlink()
        l.cam_own_full.restype = l.cam_own_mute.restype = l.cam_own_quiet.restype = l.cam_own_saving.restype = l.cam_own_mac.restype = C.c_bool
        l.cam_own_seen.argtypes = [C.c_char_p, C.c_char_p, C.c_char_p, C.c_int64, C.c_bool]
        (C.c_char * 200).in_dll(l, "t_root").value = str(self.root).encode()
        self.cb = ASK(self.ask)
        C.cast(l.t_ask, C.POINTER(ASK))[0] = self.cb
        if self.flash:
            l.t_flash(self.flash, len(self.flash))
        self.up, self.wrong, self.unset = 1.0, 0, False
        self.clock()
        l.cam_own_init()
        self.buf = C.create_string_buffer(16384)

    def set(self, name, v):
        C.c_int.in_dll(self.l, name).value = v

    def get(self, name):
        return C.c_int.in_dll(self.l, name).value

    def clock(self):
        C.c_int64.in_dll(self.l, "t_up").value = int(self.up * 1e6)
        C.c_int64.in_dll(self.l, "t_epoch").value = int(self.up) if self.unset else int(self.epoch) + self.wrong

    def wait(self, s):
        self.epoch += s
        self.up += s
        self.clock()

    def log(self):
        return C.c_char_p(C.addressof(C.c_char.in_dll(self.l, "t_log"))).value.decode()

    def restart(self):
        self.save()
        self.logs += self.log()
        b = C.create_string_buffer(600)
        self.flash = b.raw[:self.l.t_flash_get(b)] if self.l.t_flash_get(b) else b""
        self.start()

    def save(self):
        if self.l.cam_own_saving():
            self.l.cam_own_save()

    def ask(self, path, body, out, cap):
        self.asked.append(path.decode())
        if path == b"/camera/app":
            o = self.mac.overview()
            if not self.route:
                o.pop("mutes")
                for c in o["cameras"]:
                    c.pop("key")
        elif path == b"/camera/mutes" and self.route:
            o = self.mac.take_mutes(json.loads(body))
        else:
            return -1
        b = json.dumps(o).encode()
        C.memmove(out, b + b"\0", len(b) + 1)
        return len(b)

    def checkin(self):
        """A check-in's answer, through the real cJSON."""
        if self.route:
            self.l.cJSON_Parse.restype = C.c_void_p
            self.l.cam_own_mac_mutes.argtypes = [C.c_void_p]
            self.l.cam_own_mac_mutes(self.l.cJSON_Parse(json.dumps(self.mac.mutes_out()).encode()))

    def tick(self, online=False, n=1):
        self.set("t_online", online)
        for _ in range(n):
            if online:
                self.checkin()
            self.l.cam_own_tick(self.buf, 16384, False)
            self.save()

    def view(self):
        v = View()
        self.l.cam_own_view(C.byref(v))
        return v

    def rows(self):
        v = self.view()
        return [(e.id.decode(), e.line.decode(), e.at) for e in v.l.ev[:v.l.nev]]

    def quiet(self, d):
        return self.l.cam_own_quiet(K(d).encode())

    def rec(self, i, ago=0, line=None, dev=D1, **kw):
        return {"id": f"c{i:010x}", "where": DEVS[dev], "device": dev, "line": line or f"SECRETLINE {i}", "skipped": "", "ts": self.epoch - ago, "frames": 1, **kw}

    def google(self, i, ago=0, line="SECRETLINE by Google", pic=True):
        self.l.cam_own_seen(f"c{i:010x}".encode(), b"Zone1", line.encode(), int(self.epoch - ago), True)

    def nothing_private(self):
        text = self.logs + self.log() + "\n".join(self.maclog)
        for word in ("SECRETLINE", "Zone", "devices", *(K(d) for d in DEVS), "c0000"):
            self.assertNotIn(word, text)
        return text


class Today(Base):
    def test_with_the_mac_then_without_it_then_back(self):
        self.mac.recent = [self.rec(2, 60), self.rec(1, 600), self.rec(9, 700, skipped="family: X")]
        self.assertTrue(self.l.cam_own_mac(json.dumps(self.mac.overview()).encode()))
        on = self.view()
        self.assertEqual([r[0] for r in self.rows()], ["c0000000002", "c0000000001"])
        self.tick(n=2)                                        # the card: read, then written
        self.restart()
        self.assertEqual(self.rows(), [])                     # not read yet
        self.assertFalse(self.view().any)
        self.tick()
        off = self.view()
        self.assertEqual(bytes(off), bytes(on))               # the same to the last byte: what is drawn from it is too
        self.assertEqual((off.l.ncam, off.l.family, list(off.l.set)), (3, 1, [1, 1, 0, 1]))
        self.google(3)                                        # the Mac is off: Puffs hears one itself
        self.assertEqual([r[0] for r in self.rows()], ["c0000000003", "c0000000002", "c0000000001"])
        self.wait(300)
        self.mac.recent = [self.rec(4, 5)] + self.mac.recent
        self.l.cam_own_mac(json.dumps(self.mac.overview()).encode())
        self.assertEqual([r[0] for r in self.rows()], ["c0000000004", "c0000000003", "c0000000002", "c0000000001"])
        self.nothing_private()

    def test_one_event_from_both_sides_is_there_once(self):
        for order in range(6):
            self.start()
            (self.root / "cam_today").unlink(missing_ok=True)
            self.mac.recent = [self.rec(5, 3, "SECRETLINE the Mac's words")]
            todo = [lambda: self.google(5, 20), lambda: self.l.cam_own_seen(b"c0000000005", b"Zone1", b"SECRETLINE alert", int(self.epoch - 20), False),
                    lambda: self.l.cam_own_mac(json.dumps(self.mac.overview()).encode())]
            random.Random(order).shuffle(todo)
            for f in todo * 3:
                f()
            self.assertEqual(self.rows(), [("c0000000005", "SECRETLINE the Mac's words", NOW - 3)])
        self.mac.recent = []                                   # the Mac took it back
        self.l.cam_own_mac(json.dumps(self.mac.overview()).encode())
        self.assertEqual(self.rows(), [])

    def test_an_alert_has_the_macs_list_asked_for_and_not_for_ever(self):
        self.tick(True)
        self.assertEqual(self.asked, [])
        alert = lambda: self.l.cam_own_seen(b"c0000000006", b"Zone2", b"SECRETLINE", NOW, False)  # noqa: E731
        alert()
        self.assertEqual(len(self.rows()), 1)                 # there at once, from the alert's own words
        for _ in range(60):                                    # its item stays in the Mac's alerts; the Mac's list doesn't have it (taken back)
            self.wait(60)
            alert()
            self.tick(True)
        self.assertEqual(self.rows(), [])
        self.assertLessEqual(self.asked.count("/camera/app"), 8)
        self.assertLessEqual(self.get("t_writes"), 8)
        self.l.cam_own_seen(b"csignin", b"Cameras", b"x", int(self.epoch), False)
        self.assertEqual(self.rows(), [])

    def test_midnight(self):
        self.epoch = NOW + 13.9 * 3600                         # 23:54
        self.clock()
        self.mac.recent = [self.rec(1, 60), self.rec(2, 50, skipped="family: X")]
        self.l.cam_own_mac(json.dumps(self.mac.overview()).encode())
        self.google(3)
        self.assertEqual((len(self.rows()), self.view().l.family), (2, 1))
        self.wait(600)
        self.assertEqual((self.rows(), self.view().l.family), ([], 0))
        self.google(4)
        self.google(3, 700)                                    # a late word about yesterday's
        self.assertEqual([r[0] for r in self.rows()], ["c0000000004"])
        self.tick(n=2)
        self.restart()
        self.tick()
        self.assertEqual([r[0] for r in self.rows()], ["c0000000004"])

    def test_never_more_than_the_app_shows(self):
        r = random.Random(3)
        want = {}
        for i in range(200):
            self.wait(r.randrange(1, 60))
            self.google(i, r.randrange(0, 100))
            want[f"c{i:010x}"] = None
            rows = self.rows()
            self.assertLessEqual(len(rows), 8)
            self.assertEqual([x[2] for x in rows], sorted((x[2] for x in rows), reverse=True))
            self.assertEqual(len({x[0] for x in rows}), len(rows))
        self.tick(n=2)
        self.assertLess((self.root / "cam_today").stat().st_size, 2048)

    def test_a_full_card_and_half_a_write(self):
        self.google(1)
        self.tick(n=2)
        good = (self.root / "cam_today").read_bytes()
        self.set("t_full", 1)
        self.google(2)
        for _ in range(20):
            self.tick()
        self.assertEqual((self.root / "cam_today").read_bytes(), good)        # the old one stays whole
        self.assertFalse((self.root / "cam_today.part").exists())
        self.assertEqual(len(self.rows()), 2)
        self.assertEqual(self.nothing_private().count("isn't on the card"), 1)
        self.set("t_full", 0)
        self.wait(61)
        self.tick()
        self.restart()
        self.tick()
        self.assertEqual(len(self.rows()), 2)
        now = (self.root / "cam_today").read_bytes()
        for bad in (b"", now[:-9], now[:40] + b"\xff" + now[41:], b"\0" * len(now)):   # torn: none, and no crash; the other name is tried
            (self.root / "cam_today").write_bytes(bad)
            self.start()
            self.tick()
            self.assertEqual(self.rows(), [])
        (self.root / "cam_today.part").write_bytes(now)
        self.start()
        self.tick()
        self.assertEqual(len(self.rows()), 2)

    def test_no_card_work_in_a_talk_or_under_a_finger_or_without_a_card(self):
        self.google(1)
        for k, v in (("t_busy", 1), ("t_still", 0), ("t_card", 0)):
            was = self.get(k)
            self.set(k, v)
            self.tick(True, n=3)
            self.set(k, was)
            self.assertFalse((self.root / "cam_today").exists(), k)
        self.tick(n=2)
        self.assertTrue((self.root / "cam_today").exists())

    def test_what_isnt_an_answer_changes_nothing(self):
        self.mac.recent = [self.rec(1)]
        good = self.mac.overview()
        self.l.cam_own_mac(json.dumps(good).encode())
        was = bytes(self.view())
        for bad in (b"", b"{}", b"null", b"[1]", b'{"today":[]}', b'{"cameras":[],"today":null}'):
            self.assertFalse(self.l.cam_own_mac(bad), bad)
        self.l.cam_own_mac(json.dumps({"cameras": [], "today": good["today"]}).encode())
        self.assertEqual(self.view().l.ncam, 3)               # no cameras in it: the ones known stay
        self.l.cam_own_mac(json.dumps(good).encode())
        self.assertEqual(bytes(self.view())[:C.sizeof(List)], was[:C.sizeof(List)])

    def test_the_picture_from_the_still(self):
        px, out = (C.c_uint16 * (352 * 352))(), (C.c_uint16 * (72 * 72))()
        for i in range(352 * 352):
            px[i] = 0xF800 if i % 352 < 176 else 0x001F
        self.l.co_thumb(px, 352, out, 72)
        mine = bytes(out)
        self.assertEqual((out[36 * 72 + 10], out[36 * 72 + 60]), (0xF800, 0x001F))
        flat = bytearray(b"\x55\xaa" * (72 * 72))
        puffs_cameras._round(flat, 0, 72, 72, 14, puffs_cameras.CARD_RGB)
        corner = flat[:2]
        self.assertEqual([mine[i:i + 2] == corner for i in range(0, len(mine), 2)], [flat[i:i + 2] == corner for i in range(0, len(flat), 2)])   # the Mac's corners


class FullScreen(Base):
    """An alert of Puffs' own fills the screen only when one of the Mac's would (31 Dec: the switch off held only the Mac's)."""
    def test_as_the_mac(self):
        self.assertTrue(self.l.cam_own_full())                 # the Mac never heard: as it always was
        for full in (True, False):
            for quiet in (True, False):
                for night in (0, 1):
                    self.mac.settings.update(fullscreen=full, quiet=quiet)
                    self.assertTrue(self.l.cam_own_mac(json.dumps(self.mac.overview()).encode()))
                    self.set("t_night", night)
                    self.assertEqual(self.l.cam_own_full(), full and not (quiet and night), (full, quiet, night))

    def test_hooked_in(self):
        w = read("watch.c")
        pop = Wired.fn(self, w, "static void cam_pop(")
        self.assertIn("if (!s_cam_practice && cam_own_full()) post_job(J_LOCAL, id, \"\");", pop)
        put, more = Wired.fn(self, w, "void watch_cam_local("), Wired.fn(self, w, "void watch_cam_local_more(")
        self.assertLess(put.index("local_put("), put.index("cam_pop("))   # in the lists either way
        self.assertIn("cam_pop(id, false);", more)
        self.assertEqual(w.count("post_job(J_LOCAL,"), 1)
        self.assertNotIn("cam_own_full", Wired.fn(self, w, "void watch_reminder("))   # a reminder keeps its card


class Mutes(Base):
    def both(self, key_dev, want):
        self.assertEqual((self.quiet(key_dev), self.mac.muted(key_dev)), (want, want))

    def test_on_puffs_at_once_without_the_mac(self):
        self.assertTrue(self.l.cam_own_mute(K(D1).encode(), 60))
        self.assertEqual((self.quiet(D1), self.quiet(D2)), (True, False))
        self.restart()                                        # kept
        self.assertTrue(self.quiet(D1))
        self.assertTrue(self.l.cam_own_mute(b"p", -1))        # all of them, until it's taken off
        self.wait(30 * 86400)
        self.restart()
        self.assertTrue(self.quiet(D2))
        self.tick(True, 2)                                     # the Mac is back
        self.assertEqual(self.mac.mutes["p"][0], FOREVER)
        self.both(D2, True)
        self.l.cam_own_mute(b"p", 0)
        self.tick(True, 2)
        self.both(D2, False)
        for bad in (b"", b"x", b"c123", b"cABCDEF0123", b"pp"):
            self.assertFalse(self.l.cam_own_mute(bad, 60))
        self.nothing_private()

    def test_from_the_mac(self):
        self.mac.pause(60)                                     # the menu bar app, or "Stop watching"
        self.mac.set_mute(0, 60)
        self.tick(True)
        self.assertEqual(self.view().paused, 60)
        self.assertNotIn("/camera/mutes", self.asked)          # nothing to tell it
        self.new_mac()                                         # the bridge starts again with nothing: Puffs gives it back
        self.tick(True)
        self.both(D2, True)
        self.assertEqual(self.asked.count("/camera/mutes"), 1)
        self.mac.pause(0)
        self.tick(True)
        self.both(D2, False)
        self.both(D1, True)

    def test_newest_wins_whatever_was_off(self):
        """Every order of changes on the two sides, with one or both off for a while, restarts, and a mute that ends meanwhile."""
        for seed in range(60):
            with self.subTest(seed=seed):
                r = random.Random(seed)
                self.epoch, self.flash = float(NOW), b""
                self.new_mac()
                self.start()
                model = {}                                     # key -> (when, until)
                for _ in range(r.randrange(3, 25)):
                    self.wait(r.choice((0, 2, 3, 30, 600, 2400, 4000)))
                    d, key = r.choice([(D1, K(D1)), (D2, K(D2)), (D3, K(D3)), (None, "p")])
                    m = r.choice((0, 1, 60, 60))
                    now, do = int(self.epoch), r.randrange(6)
                    if do < 2:
                        self.l.cam_own_mute(key.encode(), m)
                        if (now, 1) >= model.get(key, ((0, 0), 0))[0]:
                            model[key] = ((now, 1), now + m * 60 if m else 0)   # the same second: Puffs'
                    elif do < 4 and now > self.mac.mutes.get(key, (0, 0))[1]:
                        self.mac.pause(m) if d is None else self.mac.set_mute(self.mac.cams().index(d), m)
                        if (now, 0) > model.get(key, ((0, 0), 0))[0]:
                            model[key] = ((now, 0), now + m * 60 if m else 0)
                    elif do == 4:
                        self.restart()
                    else:
                        self.tick(True, 2)
                self.wait(r.choice((0, 400)))
                self.tick(True, 2)
                for d in DEVS:
                    want = any(model.get(k, (0, 0))[1] > int(self.epoch) for k in ("p", K(d)))
                    self.both(d, want)
                self.assertEqual({k: v[0] for k, v in self.mac.mutes.items()}, {k: v[1] for k, v in model.items()})
                n = len(self.asked)
                self.tick(True, 5)                             # both the same: nothing more is said
                self.assertEqual(len(self.asked), n)

    def test_over_on_both_when_one_was_off(self):
        self.l.cam_own_mute(b"p", 60)
        self.tick(True, 2)
        self.restart()
        self.wait(3601)
        self.both(D1, False)
        self.new_mac()
        self.tick(True, 2)
        self.both(D1, False)
        self.assertEqual(self.view().paused, 0)

    def test_nothing_or_nonsense_clears_nothing(self):
        self.l.cam_own_mute(K(D1).encode(), 60)
        self.l.cJSON_Parse.restype = C.c_void_p
        self.l.cam_own_mac_mutes.argtypes = [C.c_void_p]
        key = K(D1)
        for j in ("{}", "null", "[]", "3", f'{{"{key}":null}}', f'{{"{key}":[0]}}', f'{{"{key}":[0,0]}}', f'{{"{key}":[0,-5]}}', f'{{"{key}":[0,1e30]}}',
                  f'{{"{key}":["0","9"]}}', f'{{"{key}":{{"a":0,"b":9999999999}}}}', f'{{"{"c" * 40}":[1,1]}}'):
            self.l.cam_own_mac_mutes(self.l.cJSON_Parse(j.encode()))
            self.assertTrue(self.quiet(D1), j)
        self.l.cam_own_mac_mutes(None)
        self.assertTrue(self.quiet(D1))
        self.mac.pause(60)
        for got in ({}, {"p": None}, {"p": [0]}, {"p": [0, 0]}, {"p": [0, "9"]}, {"p": [0.5, NOW * 2]}, {"p": [True, True]}, {"x": [1, 2]}):
            self.mac.take_mutes(got)
            self.assertTrue(self.mac.muted(D1), got)
        for got in (None, [], 3, "p"):
            self.assertIsNone(self.mac.take_mutes(got))

    def test_the_clock_not_set_yet(self):
        self.mac.pause(0)
        self.wait(5)
        self.unset = True
        self.clock()
        self.l.cam_own_mute(b"p", 60)
        self.assertTrue(self.quiet(D1))
        self.tick(True, 2)
        self.assertNotIn("/camera/mutes", self.asked)          # when it was made isn't known yet
        self.assertTrue(self.quiet(D1))                        # and the Mac's older word doesn't undo it
        self.wait(600)
        self.unset = False
        self.clock()
        self.tick(True, 2)
        self.both(D1, True)
        self.assertEqual(self.mac.mutes["p"], (NOW + 5 + 3600, NOW + 5))
        self.wait(3001)
        self.both(D1, False)

    def test_not_set_and_started_again(self):
        self.unset = True
        self.clock()
        self.l.cam_own_mute(b"p", 60)
        self.wait(600)
        self.restart()
        self.assertTrue(self.quiet(D1))
        self.tick(True, 2)
        self.both(D1, True)
        self.wait(3700)
        self.both(D1, False)

    def test_a_clock_that_jumps(self):
        for wrong in (400 * 86400, 7200, -7200, -400 * 86400):
            with self.subTest(wrong=wrong):
                self.epoch, self.flash = float(NOW), b""
                self.new_mac()
                self.start()
                self.wrong = wrong
                self.clock()
                self.l.cam_own_mute(K(D1).encode(), 60)
                self.wait(60)
                self.assertTrue(self.quiet(D1))
                self.wrong = 0                                 # put right, before the Mac was told
                self.clock()
                self.assertTrue(self.quiet(D1))
                self.wait(60)
                self.mac.set_mute(0, 0)                        # later, on the Mac: that stands
                self.tick(True, 3)
                self.both(D1, False)

    def test_told_by_a_clock_that_was_ahead(self):
        self.wrong = 400 * 86400
        self.clock()
        self.l.cam_own_mute(K(D1).encode(), 60)
        self.tick(True, 2)
        self.both(D1, True)
        self.wrong = 0
        self.clock()
        self.tick(True, 2)
        self.both(D1, True)
        self.wait(60)
        self.mac.set_mute(0, 0)
        self.tick(True, 2)
        self.both(D1, False)                                  # a later change still stands, on either side
        self.wait(60)
        self.l.cam_own_mute(K(D1).encode(), 60)
        self.tick(True, 2)
        self.both(D1, True)
        self.wait(3601)
        self.both(D1, False)                                  # as long as it was meant for, not 400 days

    def test_flash_busy(self):
        self.set("t_bad_flash", 1)
        self.l.cam_own_mute(b"p", 60)
        for _ in range(20):
            self.save()
        self.assertTrue(self.quiet(D1))
        self.assertEqual(self.log().count("not kept"), 1)
        self.set("t_bad_flash", 0)
        self.wait(61)
        self.restart()
        self.assertTrue(self.quiet(D1))
        self.flash = self.flash[:-1] + bytes([self.flash[-1] ^ 1])   # torn: none, no crash
        self.start()
        self.assertFalse(self.quiet(D1))

    def test_an_older_bridge(self):
        self.route = False
        self.mac.pause(60)
        self.mac.set_mute(1, 30)
        self.l.cam_own_mac(self.old_answer())
        v = self.view()
        self.assertEqual((v.old, v.paused, list(v.muted)), (True, 60, [0, 30, 0, 0]))   # as it says, and its own to change (cameras_app.c)
        self.assertFalse(self.l.cam_own_mute(v.l.cam[0].key, 60))
        self.assertFalse(self.quiet(D1))                      # never taken for Puffs' own
        self.tick(True, 5)
        self.assertNotIn("/camera/mutes", self.asked)
        self.route = True                                      # the new one
        self.wait(5)
        self.l.cam_own_mute(b"p", 60)
        self.tick(True, 2)
        self.assertEqual(self.asked.count("/camera/mutes"), 1)
        self.route = False                                     # and back again: given up after three
        self.l.cam_own_mute(b"p", 0)
        for _ in range(20):
            self.wait(60)
            self.tick(True)
        self.assertEqual(self.asked.count("/camera/mutes"), 4)

    def old_answer(self):
        b = C.create_string_buffer(8192)
        self.ask(b"/camera/app", None, C.cast(b, C.POINTER(C.c_char)), 8192)
        self.asked.clear()
        return b.value

    def test_an_older_puffs(self):
        o = self.mac.overview()
        self.assertTrue(self.mac.set_mute(0, 60))             # by its place in the list, as before
        o = self.mac.overview()
        self.assertEqual((o["cameras"][0]["muted_min"], o["cameras"][0]["i"], o["paused_min"]), (60, 0, 0))

    def test_more_cameras_than_places(self):
        for i in range(12):
            self.wait(1)
            self.l.cam_own_mute(K(f"x{i}").encode(), 0 if i % 2 else 60)
        self.l.cam_own_mute(b"p", 60)
        self.assertTrue(all(self.quiet(f"x{i}") for i in range(0, 12, 2)))
        self.tick(True, 2)
        self.assertLessEqual(len(self.mac.mutes), 9)


class Wired(unittest.TestCase):
    def fn(self, src, head):
        f = src[src.index(head):]
        return f[:f.index("\n}\n") + 3]

    def test_puffs_own_alerts_obey(self):
        n = read("nest.c")
        t = self.fn(n, "static void take_events(")
        self.assertIn("!muted(&a->e)) n++;", t)              # no words, no live view, nothing asked of OpenAI
        f = self.fn(n, "static void finish(")
        self.assertLess(f.index("!muted(&a->e) && nest_may_look("), f.index("look(where"))
        self.assertIn("if (off) v = NEST_TAKE_BACK;", f)
        self.assertIn("month_asked(sent, status,", n)
        self.assertIn('nest_id(sum, key);', self.fn(n, "static bool muted("))   # K() above: the same key on the Mac
        self.assertIn('"c" + hashlib.sha1(device.encode()).hexdigest()[:10]', (ROOT / "companion/puffs_cameras.py").read_text())

    def test_the_app_draws_from_puffs_own(self):
        a = read("cameras_app.c")
        self.assertIn("cam_own_view(&s_d->v);", self.fn(a, "void camapp_shown("))
        self.assertIn("s_d->v.l.ev[i]", self.fn(a, "static void fill_today("))
        m = self.fn(a, "static void mute_cb(")
        self.assertLess(m.index("cam_own_mute("), m.index('"/camera/mute?'))
        self.assertNotIn("nvs", a)

    def test_closed_with_its_queue_full_its_worker_ends_too(self):
        w = self.fn(read("cameras_app.c"), "static void worker(void *arg)")
        self.assertIn("xQueueReceive(s_q, &j, !s_open ? 0 : s_away ? pdMS_TO_TICKS(wait) : portMAX_DELAY)", w)   # closed: only what is left
        self.assertIn("if (!s_open) j.kind = 3;", w)
        self.assertLess(w.index("j.kind = 3;"), w.index("if (j.kind == 3) {"))

    def test_hooked_in(self):
        w, m = read("watch.c"), read("main.c")
        self.assertIn("cam_own_seen(w->id", self.fn(w, "static void cams_put("))
        self.assertIn("cam_own_drop(id);", self.fn(w, "void watch_cam_local_drop("))
        self.assertIn("cam_own_init();", self.fn(w, "void watch_init("))
        self.assertIn("cam_own_tick(buf, WBUF, s_night);", self.fn(w, "static void worker(void *arg)"))
        self.assertIn("if (cam_own_saving() && !live_busy() && !talk_busy() && !s_ramp && !app_screen_fading() && (s_screen != SCREEN_AWAKE || nav_still())) cam_own_save();", m)
        self.assertIn('cam_own_mac_mutes(cJSON_GetObjectItem(root, "mutes"));', read("mac_status.c"))
        self.assertEqual(read("CMakeLists.txt").count('"cam_own.c" "cam_own_logic.c"'), 2)

    def test_log_lines_hold_counts_and_states_only(self):
        for call in re.findall(r"use_log\((.*?)\);", read("cam_own.c"), re.S):
            self.assertFalse(re.search(r"\b(name|line|where|key|id|body|buf)\b", re.sub(r'"(\\.|[^"])*"', "", call)), call)


if __name__ == "__main__":
    unittest.main()
