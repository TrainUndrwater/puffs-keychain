"""GPT calls while the Mac is off (21 Dec: the key may stay on the device;
no need for the Mac, so nothing about these calls goes back to the
Mac). Puffs keeps the Mac's kit (key + call settings) from GET /live/kit and starts the call with OpenAI itself when
the Mac doesn't answer. The decisions (live_kit_logic.c) run here as compiled C; the hooks are checked in the sources;
and no log line anywhere near the key can carry it."""
import pathlib
import re
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()

PROG = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "live_kit_logic.h"
int main(void) {
    /* the kit's reply: 200 keeps the new one, 204 ours, 410 erases, and no answer or anything else keeps ours */
    assert(kit_reply(200, true, true) == KIT_STORE);
    assert(kit_reply(200, true, false) == KIT_KEEP);          /* a bad body never wipes a good copy */
    assert(kit_reply(204, true, false) == KIT_KEEP);
    assert(kit_reply(410, true, false) == KIT_ERASE);
    assert(kit_reply(0, false, false) == KIT_KEEP);           /* the Mac off: the copy is what makes calls work */
    assert(kit_reply(410, false, false) == KIT_KEEP);         /* a 410 that didn't arrive whole doesn't count */
    assert(kit_reply(403, true, false) == KIT_KEEP && kit_reply(500, true, false) == KIT_KEEP && kit_reply(404, true, false) == KIT_KEEP);
    /* its fields */
    const char *key = "sk-test-not-real";   /* puffs-allow-secret (a dummy) */
    assert(kit_fields_ok("0123abcd0123abcd", key, "{\"model\":\"m\"}"));
    assert(!kit_fields_ok("", key, "{}") && !kit_fields_ok("v1", "", "{}") && !kit_fields_ok("v1", key, ""));
    assert(!kit_fields_ok(NULL, key, "{}") && !kit_fields_ok("v1", NULL, "{}") && !kit_fields_ok("v1", key, NULL));
    assert(!kit_fields_ok("v1", "sk-test not-real", "{}"));    /* puffs-allow-secret: no space in a header line */
    assert(!kit_fields_ok("v1", "sk-test-\nnot-real", "{}"));  /* puffs-allow-secret: nor a new line */
    assert(!kit_fields_ok("../x", key, "{}") && !kit_fields_ok("v1", key, "[1]"));
    static char big[KIT_SESSION_MAX + 8]; memset(big, 'a', sizeof(big) - 1); big[0] = '{'; big[sizeof(big) - 2] = '}';
    assert(!kit_fields_ok("v1", key, big));
    assert(kit_most_ms(600) == 600000 && kit_most_ms(0) == 600000 && kit_most_ms(-5) == 600000);
    assert(kit_most_ms(5) == 60000 && kit_most_ms(99999) == 3600000);
    /* which way a call goes */
    assert(live_mac_wait_ms(true) == LIVE_MAC_WAIT_MS && LIVE_MAC_WAIT_MS <= 5000);
    assert(live_mac_wait_ms(false) == LIVE_CONNECT_MS);          /* no kit: as before */
    assert(live_try_mac(false, true) && live_try_mac(true, false) && live_try_mac(false, false));
    assert(!live_try_mac(true, true));                           /* known off, kit kept: straight to OpenAI */
    assert(live_own_way(true, true, false) && !live_own_way(false, true, false) && !live_own_way(true, false, false) && !live_own_way(true, true, true));
    assert(live_go_solo(MAC_UNREACHED, true, false));
    assert(!live_go_solo(MAC_ANSWERED, true, false));            /* it answered: it may have a paid session open */
    assert(!live_go_solo(MAC_UNREACHED, false, false));          /* no kit */
    assert(!live_go_solo(MAC_UNREACHED, true, true));            /* away: the kit is the home network's */
    /* when a call by itself ends */
    assert(live_solo_check(1000, 0, 0, false, 600000) == LIVE_GO);
    assert(live_solo_check(LIVE_CONNECT_MS + 1, 0, 0, false, 600000) == LIVE_NO_ANSWER);
    assert(live_solo_check(100000, 0, 100000 - LIVE_SOLO_QUIET_MS, true, 600000) == LIVE_GO);
    assert(live_solo_check(100000, 0, 100000 - LIVE_SOLO_QUIET_MS - 1, true, 600000) == LIVE_QUIET);
    assert(live_solo_check(600001, 0, 600000, true, 600000) == LIVE_TOO_LONG);
    assert(live_solo_check(120001, 0, 120000, true, kit_most_ms(120)) == LIVE_TOO_LONG);   /* most_seconds from the Mac */
    /* OpenAI's events, the names the Mac reads */
    assert(live_solo_event("session.input_transcript.delta") == EV_YOU);
    assert(live_solo_event("session.output_transcript.delta") == EV_PUFFS);
    assert(live_solo_event("session.started") == EV_STARTED && live_solo_event("session.closed") == EV_CLOSED);
    assert(live_solo_event("error") == EV_ERROR && live_solo_event("session.usage.updated") == EV_OTHER && live_solo_event(NULL) == EV_OTHER);
    /* the session id goes in a URL */
    assert(live_sid_ok("live_abc-123") && !live_sid_ok("") && !live_sid_ok(NULL) && !live_sid_ok("a/b") && !live_sid_ok("a b"));
    static char long_id[202]; memset(long_id, 'a', 201); assert(!live_sid_ok(long_id)); long_id[200] = 0; assert(live_sid_ok(long_id));
    puts("ok");
    return 0;
}
'''


class Logic(unittest.TestCase):
    def test_decisions(self):
        with tempfile.TemporaryDirectory() as d:
            src, exe = pathlib.Path(d) / "t.c", pathlib.Path(d) / "t"
            src.write_text(PROG)
            subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", f"-I{FW}", str(src), str(FW / "live_kit_logic.c"), "-o", str(exe)],
                           check=True)
            self.assertEqual(subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.strip(), "ok")


LOG_CALL = re.compile(r"\b(ESP_LOG[EWIDV]|ESP_EARLY_LOG[EWIDV]|ESP_DRAM_LOG[EWIDV]|use_log|storage_event|printf|ets_printf|puts)\s*\(")
STRING = re.compile(r'"(?:[^"\\]|\\.)*"')
KEYISH = re.compile(r"(?i)\b\w*(key|secret|bearer|auth)\w*\b")


def log_calls(src):
    """Every log call's arguments, whole (to its closing parenthesis)."""
    for m in LOG_CALL.finditer(src):
        i, depth = m.end(), 1
        while depth:
            c = src[i]
            if c == '"':
                i = STRING.match(src, i).end()
                continue
            depth += c == "("
            depth -= c == ")"
            i += 1
        yield m.group(1), src[m.end():i - 1]


def leaks(src):
    bad = []
    for fn, args in log_calls(src):
        code = STRING.sub('""', args)
        fmt = "".join(STRING.findall(args))
        if KEYISH.search(code) or re.search(r"(?i)bearer|authorization", fmt):
            bad.append(f"{fn}({args.strip()[:80]})")
    return bad


class NoKeyInLogs(unittest.TestCase):
    FILES = ("house_notes.c", "live_tools.c", "live_kit.c", "live_kit_logic.c", "live.c", "live_rtc.c", "live_chat.c", "main.c", "nav.c", "draw.c", "draw_logic.c", "camplay.c", "cam_alert.c", "talk.c")

    def test_no_log_line_carries_the_key(self):
        for f in self.FILES:
            self.assertEqual(leaks(read(f)), [], f)

    def test_the_check_catches_one(self):
        self.assertTrue(leaks('ESP_LOGI(TAG, "kit %s", s_key);'))
        self.assertTrue(leaks('use_log("got %s", key);'))
        self.assertTrue(leaks('ESP_LOGD(TAG, "Authorization: %s", hdr);'))
        self.assertTrue(leaks('storage_event("x %s", auth_hdr);'))
        self.assertFalse(leaks('use_log("live kit: erased (the Mac has no OpenAI key now)");'))   # words, no field

    def test_key_only_where_it_must_be(self):
        lk = read("live_kit.c")
        self.assertIn("static EXT_RAM_BSS_ATTR char s_v[KIT_V_MAX + 1], s_key[KIT_KEY_MAX + 1]", lk)   # PSRAM, never a dump's stacks
        self.assertIn("if (key) memset((char *)key, 0, strlen(key));", lk)   # cJSON's copy zeroed before it's freed
        self.assertIn("memset(body, 0, BODY_MAX + 1);", lk)
        lv = read("live.c")
        self.assertIn("memset(b, 0, KIT_KEY_MAX + 8);", lv)               # the header line, zeroed at once
        self.assertIn("if (key) memset(key, 0, KIT_KEY_MAX + 1);", lv)


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class Hooks(unittest.TestCase):
    def test_kit_fetch(self):
        lk = read("live_kit.c")
        self.assertIn('"%s/live/kit?have=%s"', lk)
        self.assertIn("if (!*seal || esp_http_client_open(c, 0) != ESP_OK) return false;", lk)   # sealed or nothing
        task = body(lk, "static void kit_task(void *arg)")
        for w in ("sync_away()", "mac_online()", "live_busy()", "talk_busy()", "HOURLY_MS"):
            self.assertIn(w, task)
        self.assertIn("MALLOC_CAP_SPIRAM", body(lk, "void live_kit_start(void)"))
        # flash is written only on the main task (a PSRAM stack can't)
        tick = body(lk, "void live_kit_tick(void)")
        own = body(lk, "static void own_save(void)")
        self.assertEqual(lk.count("nvs_set_"), tick.count("nvs_set_") + own.count("nvs_set_"))
        self.assertEqual(lk.count("nvs_erase_key"), tick.count("nvs_erase_key"))
        m = read("main.c")
        self.assertIn("live_chat_tick();\n        live_kit_tick();", m)
        self.assertIn("live_kit_init(); live_kit_start();", m)
        self.assertIn("live_kit_nudge();   // after a call through the Mac", read("live.c"))

    def test_no_talk_goes_back_to_the_mac(self):   # (31 Dec: the month's sum of money alone, mac_status.c, test_month_count.py)
        for f in ("live_kit.c", "live.c", "live_kit_logic.c", "live_kit_logic.h"):
            self.assertNotIn("/live/kit/used", read(f), f)
            self.assertNotIn("kit_used", read(f), f)

    def test_fallback_in_run_call(self):
        rc = body(read("live.c"), "static bool run_link(char *sdp, int64_t began)")
        self.assertIn("if ((own || s_again_at || !live_try_mac(mac_known_offline(), kit)) && live_go_solo(MAC_UNREACHED, kit, sync_away())) {", rc)
        self.assertLess(rc.index("if ((own || "), rc.index("sync_bridge_url_call("))    # its own way: the Mac isn't even looked for
        self.assertIn(".timeout_ms = kit ? bridge_open_ms(way, live_mac_wait_ms(kit), (int)(now_ms() - m0)) : live_mac_wait_ms(kit)", rc)
        self.assertIn("if (len < 0 && seal && live_go_solo(MAC_UNREACHED, kit, sync_away())) {", rc)
        self.assertLess(rc.index("live_go_solo(MAC_UNREACHED"), rc.index("status == 404"))
        self.assertIn("esp_http_client_set_timeout_ms(c, LIVE_CONNECT_MS);", rc)   # the Mac has it: as before

    def test_the_request_is_gone_before_the_talk(self):   # 31 Dec: its ~270 pieces of fast memory stayed to the end (7 KB left)
        solo = body(read("live.c"), "static bool run_solo(const char *offer, int64_t began)")
        run, out = solo.split("again = carry_on(sid, key, began, 0,")
        shut = run.index("cJSON_Delete(req);")
        self.assertLess(run.index("body = cJSON_PrintUnformatted(req);"), shut)
        self.assertLess(shut, run.index("openai_client_as(OPENAI_SESSIONS"))             # before the handshake, which needs it
        sent = run.index("cJSON_free(body);")
        self.assertLess(run.index("esp_http_client_write(c, body + sent"), sent)
        self.assertLess(sent, run.index("esp_http_client_fetch_headers(c)"))
        used = run.index("live_rtc_answer(answer)")
        for gone, left in (("cJSON_Delete(res);", "answer|id|res"), ("heap_caps_free(got);", "got"), ("heap_caps_free(sess);", "sess")):
            self.assertLess(used, run.index(gone))
        for after, name in ((run[shut:], "req"), (run[shut:], "s"), (run[sent:], "body"), (run[used + 25:], "answer|id")):   # nothing reads them later
            left = re.sub(r"cJSON_(Delete|free)\((req|body)\);|\b(req|body) = NULL;|//[^\n]*|\"[^\"\n]*\"", "", after)
            left = re.sub(r"why\(answer \?", "", left)
            self.assertIsNone(re.search(rf"\b({name})\b", left), name)
        for p in ("body", "req", "res"):                                                # and once only
            self.assertIn(f"{p} = NULL;", run)
        self.assertIn("got = sess = NULL;", run)
        carried = read("live.c").split('s_tools_ev = carry_tools(s);')[1].split("return again;")[0]
        self.assertLess(carried.index("heap_caps_free(sess);"), carried.index("carry_on(s_sid"))
        self.assertEqual(carried.count("heap_caps_free(sess);"), 1)

    def test_the_request_is_the_macs(self):
        lv = read("live.c")
        solo = body(lv, "static bool run_solo(const char *offer, int64_t began)")
        self.assertIn('#define OPENAI_SESSIONS "https://api.openai.com/v1/live/sessions"', lv)
        self.assertIn('cJSON_AddItemToObject(req, "session", s);', solo)
        self.assertIn('cJSON_AddStringToObject(tr, "type", "webrtc");', solo)
        self.assertIn('cJSON_AddStringToObject(tr, "sdp", offer);', solo)
        self.assertIn('cJSON_AddStringToObject(output, "voice", s_voice);', solo)
        self.assertIn('cJSON_GetObjectItem(cJSON_GetObjectItem(res, "session"), "id")', solo)
        self.assertIn('cJSON_GetObjectItem(cJSON_GetObjectItem(res, "transport"), "sdp")', solo)
        cl = body(lv, "static esp_http_client_handle_t openai_client_as(")
        self.assertIn(".crt_bundle_attach = esp_crt_bundle_attach", cl)
        self.assertIn(".disable_auto_redirect = true", cl)
        self.assertIn('OPENAI_SESSIONS "/%s/hangup"', lv)
        # the end (carry_on, shared with a call carried on after the Mac is lost): silent at once, session.close,
        # up to 15 s for session.closed, else the hang-up
        self.assertIn("carry_on(sid, key, began, 0, most_ms, false, end);", solo)
        end = body(lv, "static bool carry_on(const char *sid, const char *key, int64_t began, int64_t talk_at, int most_ms, bool carry, const char *end)")
        self.assertLess(end.index("atomic_store(&s_stop, true);\n    if (!atomic_load(&s_down) && live_rtc_send"),
                        end.index("if (!atomic_load(&s_closed) && can_hang_up) hang_up(sid, key);"))
        self.assertIn('live_rtc_send("{\\"type\\":\\"session.close\\"}")', end)
        self.assertIn("LIVE_SOLO_CLOSE_MS", end)
        self.assertLess(solo.index("if (atomic_load(&s_stop)) goto out;"), solo.index("openai_client_as(OPENAI_SESSIONS"))
        self.assertIn("live_solo_check(now_ms(), talk_at || !s_again_at ? began : s_again_at, heard, talk_at != 0, most_ms)", end)

    def test_stop_stays_instant(self):
        stop = body(read("live.c"), "void live_stop(void)")
        self.assertLess(stop.index("s_mic_shut"), stop.index("atomic_store(&s_stop, true)"))
        self.assertIn("atomic_store(&s_flush, true);", stop)

    def test_words_and_the_line_in_messages(self):
        lv = read("live.c")
        ev = body(lv, "static void on_event(const char *json, size_t n)")
        self.assertIn("if (!on_puffs()) return;", ev)   # through the Mac, its frames have the words (until it's lost)
        self.assertIn("static bool on_puffs(void) { return atomic_load(&s_solo) || atomic_load(&s_carry); }", lv)
        self.assertIn("words(e == EV_YOU, d);", ev)
        rtc = read("live_rtc.c")
        self.assertIn(".on_channel_open = on_channel_open, .on_channel_close = on_channel_close, .on_data = on_data,", rtc)
        self.assertIn('.type = ESP_PEER_DATA_CHANNEL_STRING', rtc)
        lc = read("live_chat.c")
        self.assertNotIn("live_solo()", lc)   # Messages never says the Mac is off by itself (29 Dec)
        self.assertIn("void nav_chat_live_line(const char *text)", read("nav.c"))

    def test_built(self):
        self.assertIn('"live_kit.c" "live_kit_logic.c"', read("CMakeLists.txt"))



class KitFetchLogged(unittest.TestCase):
    """22 Dec: each kit fetch logs whether the Mac answered and whether home is known, never the key."""

    def test_one_line_a_fetch(self):
        import pathlib
        c = (pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main" / "live_kit.c").read_text()
        i = c.index('use_log("live kit: asked, %s %d, home %s"')
        line = c[i:c.index(";", i)]
        self.assertNotIn("key", line.replace("kit", ""))
        self.assertLess(len("live kit: asked, no answer 410, home not known"), 112)


if __name__ == "__main__":
    unittest.main()


class MacWaitIsOneWait(unittest.TestCase):   # 22 Dec: Mac closed, calls took 11 s to connect, twice
    def test_one_deadline_and_remembered(self):
        root = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
        live = (root / "live.c").read_text()
        self.assertIn("int left = live_mac_wait_ms(kit) - (int)m_sent;", live)
        self.assertIn("if (len < 0 && kit) mac_call_unreached();", live)
        self.assertIn('"live call: the Mac didn\'t take it (connect %d, sent %d, gave up at %d ms, %s)"', live)
        ms = (root / "mac_status.c").read_text()
        self.assertIn("return s_gone || s_call_unreached;", ms)
        self.assertEqual(ms.count("s_call_unreached = false"), 2)
