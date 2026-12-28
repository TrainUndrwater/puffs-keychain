"""Flashing over Wi-Fi (owner, 19 Dec): two app slots with settings kept in place, rollback on in
the bootloader, a signed /api/ota that only keeps the bytes whose sha256 the Mac signed, and the
Mac tool that reads a build's description and sends it."""
import csv
import hashlib
import importlib.util
import io
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware"
rd = lambda f: (FW / f).read_text()


def size(v):
    v = v.strip()
    if v.endswith("M"):
        return int(v[:-1]) << 20
    if v.endswith("K"):
        return int(v[:-1]) << 10
    return int(v, 0)


def partitions():
    rows = [r for r in csv.reader(io.StringIO(rd("partitions.csv"))) if r and not r[0].lstrip().startswith("#")]
    out, at = {}, 0x9000
    for name, typ, sub, off, sz, *_ in [[c.strip() for c in r] + [""] for r in rows]:
        align = 0x10000 if typ == "app" else 0x1000
        at = int(off, 0) if off else (at + align - 1) // align * align
        out[name] = (typ, sub, at, size(sz))
        at += size(sz)
    return out


def load_tool():
    sys.path.insert(0, str(ROOT / "tools"))
    sys.path.insert(0, str(ROOT / "companion"))
    spec = importlib.util.spec_from_file_location("puffs_ota", ROOT / "tools/puffs_ota.py")
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def fake_image(version=b"426e1f7", project=b"puffs", elf=bytes(range(32)), n=4096):
    b = bytearray(n)
    b[0] = 0xE9
    d = 0x20
    b[d:d + 4] = (0xABCD5432).to_bytes(4, "little")
    b[d + 16:d + 16 + len(version)] = version
    b[d + 48:d + 48 + len(project)] = project
    b[d + 144:d + 176] = elf
    return bytes(b)


class Layout(unittest.TestCase):
    def test_two_slots_settings_in_place(self):
        p = partitions()
        self.assertEqual(p["nvs"][2:], (0x9000, 0x6000))          # settings survive the switch
        self.assertEqual(p["ota_0"][2], 0x10000)                   # where factory was
        self.assertNotIn("factory", p)                             # else USB builds would win over OTA
        self.assertIn("otadata", p)
        self.assertEqual(p["ota_0"][3], p["ota_1"][3])
        self.assertGreaterEqual(p["ota_0"][3], 4 << 20)           # a build is ~2.8 MB
        end = max(a + s for _, _, a, s in p.values())
        self.assertLessEqual(end, 16 << 20)

    def test_rollback_on(self):
        self.assertIn("CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y", rd("sdkconfig.defaults"))
        self.assertIn('"CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE": ("y"', (ROOT / "tools/check_build_config.py").read_text())


class Keychain(unittest.TestCase):
    def test_routes_signed(self):
        s = rd("main/sync.c")
        self.assertNotIn("HTTP_PUT,  .handler = ota_put_handler", s)   # the Mac can't reach it: fetched instead
        self.assertIn('{ .uri = "/api/ota",       .method = HTTP_GET,  .handler = ota_get_handler },', s)
        o = rd("main/ota.c")
        self.assertEqual(o.count("if (!sync_authorized_signed_only(req)) return ESP_OK;"), 1)
        # an over-full handler table silently drops routes
        n = s[s.index("const httpd_uri_t uris[] = {"):s.index("for (int i = 0; i < sizeof(uris)")].count(".handler =")
        cap = int(s.split("cfg.max_uri_handlers = ")[1].split(";")[0])
        self.assertLessEqual(n, cap)

    def test_sha_checked_before_switching(self):
        o = rd("main/ota.c")
        i_cmp, i_end, i_boot = o.index("memcmp(got, s_wwant, 32)"), o.index("esp_ota_end(h) != ESP_OK"), o.index("esp_ota_set_boot_partition")
        self.assertLess(i_cmp, i_end)
        self.assertLess(i_end, i_boot)
        self.assertIn('"not a Puffs build"', o)
        self.assertIn("OTA_MIN_BATTERY", o)

    def test_marked_good_only_when_healthy(self):
        o = rd("main/ota.c")
        self.assertIn("esp_ota_mark_app_valid_cancel_rollback", o)
        self.assertIn("if (!sync_connected())", o)
        m = rd("main/main.c")
        self.assertIn("ota_boot_check();", m)
        i = m.index("if (ota_restart_wanted() && !audio_note_active())")   # a recording ends first
        self.assertLess(m.index("batlog_flush();", i), m.index("esp_restart();", i))   # battery.log saved first


class MacTool(unittest.TestCase):
    def test_reads_build_description(self):
        t = load_tool()
        info = t.image_info(fake_image())
        self.assertEqual(info, {"version": "426e1f7", "project": "puffs", "elf_sha256": bytes(range(32)).hex()})
        with self.assertRaises(ValueError):
            t.image_info(b"\0" * 4096)

    def test_stages_on_the_bridge_signed(self):
        t = (ROOT / "tools/puffs_ota.py").read_text()
        self.assertIn('url = "http://127.0.0.1:%d/api/ota-relay" % BRIDGE_PORT', t)
        self.assertIn('req.remove_header("X-puffs-token")', t)
        self.assertIn('elif state == "good":', t)


if __name__ == "__main__":
    unittest.main()


class OtaSignedOnly(unittest.TestCase):
    """/api/ota (PUT and GET) refuses a request that carries only X-Puffs-Token, whatever
    CONFIG_PUFFS_HOME_SIGNED_ONLY says: flashing needs the signed, sealed home-link request."""

    def test_token_path_is_skipped_for_ota(self):
        root = Path(__file__).resolve().parents[2] / "firmware" / "main"
        sync = (root / "sync.c").read_text()
        fn = sync[sync.index("static bool authorized_how(httpd_req_t *req, bool any_time, bool signed_only)"):]
        fn = fn[:fn.index("\n}\n")]
        tok = fn.index('"X-Puffs-Token"')
        self.assertIn("if (!signed_only && httpd_req_get_hdr_value_str(req, \"X-Puffs-Token\"", fn)
        self.assertLess(fn.index("seal_verify("), tok)
        self.assertIn("bool sync_authorized_signed_only(httpd_req_t *req) { return authorized_how(req, false, true); }", sync)
        ota = (root / "ota.c").read_text()
        self.assertNotIn("sync_authorized(req)", ota)
        self.assertNotIn("X-Puffs-Token", ota)


class OtaFetched(unittest.TestCase):
    """The Mac can't open a connection to the keychain (19 Dec), so the keychain fetches a staged
    build from the bridge, offered in its sealed /status check-in, over its own signed requests."""

    def test_offer_and_camera_in_the_check_in(self):
        m = rd("main/mac_status.c")
        self.assertIn('ota_offer((long)osz->valuedouble, osha->valuestring, cJSON_IsTrue(cJSON_GetObjectItem(ota, "now")));', m)
        self.assertIn('if (cJSON_IsString(cam)) watch_camera_seen(cam->valuestring);', m)
        self.assertIn('if (ok) ota_poll();', m)
        self.assertIn('|| !app_on_battery();', m)   # every 5 s on the charger
        w = rd("main/watch.c")
        self.assertIn("if (strcmp(s_cam_last, j.id)) camnew_job(j.id, buf, WBUF);", w)

    def test_fetch_rules(self):
        o = rd("main/ota.c")
        f = o[o.index("static void pull_task(void *arg)"):o.index("void ota_offer(")]
        self.assertIn('snprintf(path, sizeof(path), "/ota/image?off=%ld&len=%d", off, len);', f)
        w = o[o.index("static void write_task(void *arg)"):o.index("static void pull_task(void *arg)")]
        self.assertLess(w.index("memcmp(got, s_wwant, 32)"), w.index("esp_ota_set_boot_partition"))
        self.assertLess(w.index("remember_fetched(s_offer);"), w.index("esp_restart();"))
        # erase up front in 64 KB blocks, not 4 KB sectors as it goes (19 Dec: first Wi-Fi flash 80 KB/s),
        # and the "got" report splits erase / fetch / write time to show where it goes
        self.assertIn("esp_ota_begin(part, (size_t)s_wsize, &h)", w)
        self.assertNotIn("OTA_WITH_SEQUENTIAL_WRITES", o)
        self.assertIn('into %.16s, e%d f%d w%d ms, %d pieces, slowest %d ms"', f)
        # fetch and write overlap (19 Dec: fetch 22.4 s + write 6.6 s ran one after the other); pieces
        # stay in order through one FIFO, and the writer is done before the hash is read
        o_all = o
        self.assertIn('xTaskCreatePinnedToCore(write_task, "ota_write", 6144, NULL, 4, NULL, 1)', f)
        self.assertLess(w.index('xQueueReceive(s_full, &pc, portMAX_DELAY);'), w.index("mbedtls_sha256_finish(&sha, got);"))
        w = o_all[o_all.index("static void write_task(void *arg)"):o_all.index("static void pull_task(void *arg)")]
        self.assertLess(w.index("mbedtls_sha256_update"), w.index("esp_ota_write"))
        self.assertIn("#define OTA_CHUNK (256 * 1024)", o_all)
        relay = (ROOT / "companion" / "puffs_ota_relay.py").read_text()
        self.assertIn("CHUNK_MAX = 256 * 1024", relay)   # a piece the bridge will hand out
        off = o[o.index("void ota_offer("):o.index("void ota_poll(")]
        self.assertIn("!strcmp(s_last, sha) || !strcmp(s_failed, sha)", off)   # never fetched twice (a lost report, a reboot)
        self.assertIn("sync_away()", off)            # home only: away is TLS, more stack than the task has
        self.assertNotIn("nvs_", off)                # its caller's stack is in PSRAM: no NVS or flash here
        boot = o[o.index("void ota_boot_check(void)"):]
        self.assertIn('nvs_get_str(n, "ota_last", s_last, &len)', boot[:600])
        self.assertIn("p.percent < OTA_MIN_BATTERY", off)
        self.assertIn("talk_busy()", off)
        # the fetch is HTTP only (PSRAM stack); flash writes run in the writer (internal stack)
        self.assertIn('xTaskCreatePinnedToCoreWithCaps(pull_task, "ota_pull", 6144, NULL, 4, NULL, 1, MALLOC_CAP_SPIRAM)', off)
        self.assertIn('report("good", "", 0);', o)
        self.assertIn('\\"elf\\":\\"%s\\"', o)   # the tool matches the running build's ELF sha256
        self.assertIn("if (seq == s_report_seq) s_report_due = false;", o)
        self.assertIn("else ota_offer(0, NULL, false);", rd("main/mac_status.c"))


class OtaWifiStaysUp(unittest.TestCase):
    """19 Dec 11:50, 12:00 and 12:07: three Wi-Fi flashes broke off "transfer failed" when the
    keychain's rest turned Wi-Fi off mid-fetch. Wi-Fi now stays up while a build comes in."""

    def test_wifi_stays_up_while_pulling(self):
        m = (ROOT / "firmware" / "main" / "main.c").read_text()
        self.assertIn("if (ota_pulling()) want = true;", m)
        self.assertLess(m.index("if (ota_pulling()) want = true;"), m.index("sync_enable(want);"))
        self.assertIn("bool ota_pulling(void) { return s_pulling; }", (ROOT / "firmware" / "main" / "ota.c").read_text())


class NoRoomTriesAgain(unittest.TestCase):
    """19 Dec 1:13 PM: the critical pill fix failed "no room for the task" (internal RAM tight for a
    moment) and that build was never fetched again. Now no room isn't a failure: a later check-in retries."""

    def test_no_room_is_not_a_failure(self):
        o = (ROOT / "firmware" / "main" / "ota.c").read_text()
        self.assertNotIn('report("failed", "no room for the task", 0);', o)
        self.assertIn("if (!writer) why = NO_ROOM;", o)
        self.assertIn("if (!strcmp(why, NO_ROOM)) {", o)
        self.assertIn("if (esp_timer_get_time() / 1000 < s_retry_at) return;", o)
        nr = o[o.index("if (!strcmp(why, NO_ROOM)) {"):o.index("} else {", o.index("if (!strcmp(why, NO_ROOM)) {"))]
        self.assertNotIn("s_failed", nr)
        self.assertIn("s_offer[0] = 0;", nr)


class FetchStackInPsram(unittest.TestCase):
    """19 Dec 1:13 PM "no room for the task": the fetch (HTTP only) runs on a PSRAM stack, and every
    flash call (open, write, end, switch, NVS) is in the writer, whose stack is internal."""

    def _body(self, src, name):
        i = src.index("static void %s(void *arg)" % name)
        j = src.index("\n}\n", i)
        return src[i:j]

    def test_split(self):
        src = (FW / "main" / "ota.c").read_text()
        pull = self._body(src, "pull_task")
        for flash in ("esp_ota_begin", "esp_ota_write", "esp_ota_end", "esp_ota_set_boot_partition",
                      "esp_ota_get_partition_description", "esp_ota_abort", "remember_fetched", "nvs_", "esp_partition_"):
            self.assertNotIn(flash, pull, flash)
        write = self._body(src, "write_task")
        for flash in ("esp_ota_begin", "esp_ota_write", "esp_ota_end", "esp_ota_set_boot_partition", "remember_fetched"):
            self.assertIn(flash, write, flash)
        self.assertIn('xTaskCreatePinnedToCoreWithCaps(pull_task, "ota_pull", 6144, NULL, 4, NULL, 1, MALLOC_CAP_SPIRAM)', src)
        self.assertIn("vTaskDeleteWithCaps(NULL)", pull)
        self.assertNotIn("vTaskDelete(NULL)", pull.replace("vTaskDeleteWithCaps(NULL)", ""))
