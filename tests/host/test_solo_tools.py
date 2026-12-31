"""The weather and the speakers in a call with the Mac off, and covers without it (owner, 22 Dec 8:54 AM: "Let's build
1, 2, and 3 today"). The C that Puffs runs is compiled here; the forecast is checked against the Mac's own
puffs_forecast.build() on the same answer, so the card can't look different by which of the two fetched it."""
import ctypes
import datetime as dt
import json
import pathlib
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "companion"))
import puffs_forecast  # noqa: E402

read = lambda n: (FW / n).read_text()  # noqa: E731


class Place(ctypes.Structure):
    _fields_ = [("city", ctypes.c_char * 48), ("tz", ctypes.c_char * 48), ("lat", ctypes.c_double), ("lon", ctypes.c_double),
                ("ok", ctypes.c_bool)]


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


def forecast(now="2026-12-22T14:15", code=61, day=1, wind=9.4, temp=43.5, hours=None):
    """Open-Meteo's answer to Puffs' ask: 13 hours from this one, five days from today."""
    t = dt.datetime.fromisoformat(now)
    top = t.replace(minute=0)
    if hours is None:
        hours = [top + dt.timedelta(hours=i) for i in range(13)]
    n = len(hours)
    return {"latitude": 10.0, "current_units": {"time": "iso8601", "temperature_2m": "°F"},
            "current": {"time": now, "interval": 900, "temperature_2m": temp, "weather_code": code, "is_day": day, "wind_speed_10m": wind},
            "hourly_units": {"time": "iso8601"},
            "hourly": {"time": [h.isoformat(timespec="minutes") for h in hours],
                       "temperature_2m": [40.5 - i * 0.7 for i in range(n)], "weather_code": [[0, 2, 3, 71, 95][i % 5] for i in range(n)]},
            "daily": {"time": [(t.date() + dt.timedelta(days=i)).isoformat() for i in range(5)],
                      "temperature_2m_max": [48.5, 47.5, 30.1, -1.5, 55], "temperature_2m_min": [36.2, 35.5, 20.9, -12.5, 40],
                      "weather_code": [61, 3, 75, 0, 99], "wind_speed_10m_max": [12, 25, 8, 21, 30]}}


class Compiled(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "t.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Wextra", "-Werror", "-o", str(so),
                        *(str(FW / f) for f in ("forecast_logic.c", "live_tools_logic.c", "vnotes_logic.c", "music_logic.c")), "-lm"], check=True)
        cls.c = ctypes.CDLL(str(so))
        for f in ("wx_place_set", "wx_place_read", "wx_place_line", "wx_town_pick", "wx_build", "wx_now", "lt_output"):
            getattr(cls.c, f).restype = ctypes.c_bool
        cls.c.wx_place_set.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_double, ctypes.c_double, ctypes.c_char_p]
        cls.c.lt_output.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_char_p]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def build(self, data, city="Springfield"):
        card, words = ctypes.create_string_buffer(640), ctypes.create_string_buffer(1000)
        js = data if isinstance(data, bytes) else json.dumps(data, ensure_ascii=False, separators=(",", ":")).encode()
        ok = self.c.wx_build(js, city.encode(), card, ctypes.c_size_t(640), words, ctypes.c_size_t(1000))
        return (json.loads(card.value), words.value.decode()) if ok else None

    # ---- Now's line (29 Dec)
    def now_line(self, at, codes=None, chance=None, temps=None, n=27, start=None, daily=None, mid=False):
        t = dt.datetime.fromisoformat(start or at).replace(minute=0)
        hours = [t + dt.timedelta(hours=i) for i in range(n)]
        d = forecast(start or at, hours=hours)
        d["hourly"].update(weather_code=(codes or []) + [1] * (n - len(codes or [])), precipitation_probability=(chance or []) + [0] * (n - len(chance or [])),
                           temperature_2m=temps or [50.0] * n, is_day=[int(7 <= h.hour < 17) for h in hours])
        if daily:
            d["daily"].update(daily)
        out = ctypes.create_string_buffer(144)
        ok = self.c.wx_now(json.dumps(d).encode(), at.encode(), out)
        cut = lambda a, b: out.raw[a:b].split(b"\0")[0].decode()  # noqa: E731
        return (cut(0, 16), cut(16, 56), cut(56, 96), cut(104, 144))[:4 if mid else 3] if ok else None

    def test_now_says_what_is_coming(self):
        at = "2026-12-29T14:05"
        self.assertEqual(self.now_line(at), ("moon", "Dry today", "Tonight 50°"))
        self.assertEqual(self.now_line(at, [1, 1, 61])[:2], ("rain", "Rain at 4 PM"))
        self.assertEqual(self.now_line(at, [3, 3, 73])[:2], ("snow", "Snow at 4 PM"))
        self.assertEqual(self.now_line(at, [3, 3], [0, 49, 50])[:2], ("rain", "Rain at 4 PM"))      # by its chance alone
        self.assertEqual(self.now_line(at, [], [0, 0, 60], [30.0] * 27)[:2], ("snow", "Snow at 4 PM"))
        self.assertEqual(self.now_line(at, [61, 61, 1, 61, 61, 61, 1, 1])[1], "Rain stops at 8 PM")  # one dry hour isn't the end
        self.assertEqual(self.now_line(at, [71] * 6)[1], "Snow stops at 8 PM")
        self.assertEqual(self.now_line(at, [61] * 27)[:2], ("rain", "Rain all day"))
        self.assertEqual(self.now_line(at, [1] * 12 + [61])[1], "Rain at 2 AM")                     # the 12th hour
        self.assertEqual(self.now_line(at, [1] * 13 + [61])[1], "Dry today")                         # the 13th
        self.assertEqual(self.now_line("2026-12-29T11:59", [1, 61])[1], "Rain at 12 PM")

    def test_now_the_night(self):
        at = "2026-12-29T14:05"
        cold = lambda v, i: [v if k == i else 60.0 for k in range(27)]  # noqa: E731
        self.assertEqual(self.now_line(at, temps=cold(38.4, 15))[2], "Cold tonight, 38°")            # 5 AM
        self.assertEqual(self.now_line(at, temps=cold(45.0, 18))[2], "Cold tonight, 45°")            # 8 AM: still the night
        self.assertEqual(self.now_line(at, temps=cold(20.0, 19))[2], "Tonight 60°")                  # 9 AM isn't
        self.assertEqual(self.now_line(at, temps=cold(20.0, 2))[2], "Tonight 60°")                   # nor this afternoon
        self.assertEqual(self.now_line("2026-12-29T17:10", start=at, temps=cold(31.0, 12))[2], "Cold tonight, 31°")   # 3 h old
        self.assertEqual(self.now_line("2026-12-29T02:10", temps=cold(33.0, 3))[2], "Cold tonight, 33°")

    def test_now_from_six_tomorrow(self):
        at = "2026-12-29T18:00"
        sunny = dict(weather_code=[3, 0, 3, 0, 0], temperature_2m_max=[40, 52.2, 1, 1, 1], temperature_2m_min=[30, 37, 1, 1, 1], wind_speed_10m_max=[1] * 5)
        self.assertEqual(self.now_line(at, daily=sunny), ("sun", "Sunny tomorrow", "Tonight 50°"))
        self.assertEqual(self.now_line(at, [1, 1, 61], daily=sunny), ("rain", "Rain at 8 PM", "Sunny tomorrow, 52°"))
        self.assertEqual(self.now_line(at, [61, 61, 1, 1], daily=sunny)[1:], ("Rain stops at 8 PM", "Sunny tomorrow, 52°"))
        self.assertEqual(self.now_line(at, [1] * 6 + [61], daily=sunny)[1], "Sunny tomorrow")        # midnight is tomorrow
        self.assertEqual(self.now_line("2026-12-29T17:59", daily=sunny)[1], "Dry today")
        wet = dict(sunny, weather_code=[3, 61, 3, 0, 0])
        self.assertEqual(self.now_line(at, daily=wet)[:2], ("rain", "Rainy tomorrow"))

    def test_now_high_and_low(self):   # 30 Dec 7:14 AM
        day = dict(weather_code=[3, 61, 3, 0, 0], temperature_2m_max=[54.2, 48, 1, 1, 1], temperature_2m_min=[41, 37, 1, 1, 1], wind_speed_10m_max=[1] * 5)
        go = lambda at, temps, **k: self.now_line(at, temps=[temps] * 27, daily=dict(day, **k), mid=True)[1:]  # noqa: E731
        self.assertEqual(go("2026-12-29T14:05", 47.0), ("Dry today", "Tonight 47°", "High 54°, low 41°"))
        self.assertEqual(go("2026-12-29T14:05", 41.3), ("Dry today", "Rainy tomorrow, 48°", "High 54°, low 41°"))     # the low once
        self.assertEqual(go("2026-12-29T19:00", 47.0), ("Rainy tomorrow", "Tonight 47°", "High 48°, low 37°"))       # tomorrow's, under its name
        self.assertEqual(go("2026-12-29T19:00", 37.0), ("Rainy tomorrow", "", "High 48°, low 37°"))
        self.assertEqual(go("2026-12-29T14:05", 41.3, temperature_2m_max=[None, 48, 1, 1, 1]), ("Dry today", "Cold tonight, 41°", ""))

    def test_now_knows_the_sky(self):   # the weather code and day or night of this hour, for the card's picture
        at, out = "2026-12-29T14:05", ctypes.create_string_buffer(144)
        t = dt.datetime.fromisoformat(at).replace(minute=0)
        d = forecast(at, hours=[t + dt.timedelta(hours=i) for i in range(27)])
        d["hourly"].update(weather_code=[73] + [1] * 26, precipitation_probability=[0] * 27, temperature_2m=[50.0] * 27, is_day=[1] * 27)
        d["current"].update(weather_code=73, is_day=1)
        self.assertTrue(self.c.wx_now(json.dumps(d).encode(), at.encode(), out))
        self.assertEqual(struct.unpack("ii", out.raw[96:104]), (73, 1))

    def test_now_without_an_answer(self):
        self.assertIsNone(self.now_line("2026-12-31T14:05", start="2026-12-29T14:05"))               # days old
        for bad in (b"", b"{}", b"[]", b'{"hourly":{"time":[]}}'):
            self.assertFalse(self.c.wx_now(bad, b"2026-12-29T14:05", ctypes.create_string_buffer(144)))
        self.assertFalse(self.c.wx_now(b"{}", b"", ctypes.create_string_buffer(144)))

    # ---- the weather
    def test_same_card_and_words_as_the_mac(self):
        cases = [dict(), dict(code=0, day=0), dict(code=2, day=0, temp=-0.5), dict(code=3, wind=20), dict(code=1, wind=19.9, temp=44.5),
                 dict(code=71, wind=40), dict(code=1234), dict(now="2026-12-31T23:45", code=95), dict(now="2027-01-01T00:00", code=45),
                 dict(now="2026-12-22T11:59", hours=[dt.datetime(2026, 12, 22) + dt.timedelta(hours=i) for i in range(48)])]
        for kw in cases:
            for sep in ((",", ":"), (", ", ": ")):
                with self.subTest(kw=kw, sep=sep):
                    data = forecast(**kw)
                    mac = puffs_forecast.build(data, "Springfield")
                    got = self.build(json.dumps(data, separators=sep).encode())
                    self.assertEqual(got[0], mac["card"])
                    self.assertEqual(got[1], mac["claude"])

    def test_not_a_forecast(self):
        whole = json.dumps(forecast()).encode()
        for bad in (b"", b"{}", b"[]", b"null", b'{"error":true,"reason":"x"}', b'{"current":{"time":"x"}}', b'{"current":'):
            self.assertIsNone(self.build(bad))
        for cut in range(0, len(whole), 7):     # cut short anywhere: no crash
            self.build(whole[:cut])

    def test_a_town_with_quotes(self):
        self.assertEqual(self.build(forecast(), 'Truth "or" C\\n')[0]["city"], 'Truth "or" C\\n')

    def pick(self, res, region=""):
        p = Place()
        ok = self.c.wx_town_pick(json.dumps({"results": res}, ensure_ascii=False).encode(), region.encode(), ctypes.byref(p))
        return p if ok else None

    def test_towns(self):
        two = [{"name": "Paris", "latitude": 48.85341, "longitude": 2.3488, "timezone": "Europe/Paris", "country_code": "FR",
                "country": "France", "admin1": "Île-de-France", "postcodes": ["75000", "75001"]},
               {"name": "Paris", "latitude": 33.66094, "longitude": -95.55551, "timezone": "America/Chicago", "country": "United States",
                "country_code": "US", "admin1": "Texas"}]
        self.assertEqual(self.pick(two).tz, b"Europe/Paris")
        self.assertEqual(self.pick(two, "texas").tz, b"America/Chicago")
        self.assertAlmostEqual(self.pick(two, "US").lon, -95.55551)
        self.assertIsNone(self.pick(two, "Peru"))
        self.assertIsNone(self.pick([]))
        for said, want in (("Paris, Texas", ("Paris", "Texas")), (" St. Louis ", ("St. Louis", "")), ("", ("", "")),
                           ("Portland, Oregon, USA", ("Portland", "Oregon")), ("Washington D.C.", ("Washington D.C", ""))):
            a, b = ctypes.create_string_buffer(64), ctypes.create_string_buffer(48)
            self.c.wx_town_split(said.encode(), a, ctypes.c_size_t(64), b, ctypes.c_size_t(48))
            self.assertEqual((a.value.decode(), b.value.decode()), want)

    def test_home_is_kept_as_one_line(self):
        p, q, line = Place(), Place(), ctypes.create_string_buffer(160)
        self.assertTrue(self.c.wx_place_set(ctypes.byref(p), b"Springfield", 12.346, -67.0, b"America/Denver"))
        self.assertTrue(self.c.wx_place_line(line, ctypes.c_size_t(160), ctypes.byref(p)))
        self.assertEqual(line.value, b"12.35|-67.00|America/Denver|Springfield")
        self.assertTrue(self.c.wx_place_read(ctypes.byref(q), line))
        self.assertEqual((q.city, q.tz, q.lon), (b"Springfield", b"America/Denver", -67.0))
        for bad in (b"", b"1|2", b"x|2|a|b", b"99|2|a|b", b"1|2||b"):
            self.assertFalse(self.c.wx_place_read(ctypes.byref(q), bad), bad)
        nan = float("nan")
        self.assertFalse(self.c.wx_place_set(ctypes.byref(p), b"a", nan, nan, b"b"))   # the kit had none
        self.assertFalse(self.c.wx_place_set(ctypes.byref(p), None, 1.0, 1.0, b"b"))

    def test_addresses(self):
        p, url = Place(), ctypes.create_string_buffer(448)
        self.c.wx_place_set(ctypes.byref(p), b"x", 12.3456, -120.98765, b"America/North_Dakota/New_Salem")
        self.assertGreater(self.c.wx_url(url, ctypes.c_size_t(448), ctypes.byref(p)), 0)
        self.assertIn(b"latitude=12.35&longitude=-120.99&", url.value)        # never more than two decimals
        self.assertIn(b"timezone=America%2FNorth_Dakota%2FNew_Salem", url.value)
        self.assertGreater(self.c.wx_town_url(url, ctypes.c_size_t(448), "São Paulo&x=1".encode()), 0)
        self.assertIn(b"name=S%C3%A3o%20Paulo%26x%3D1&", url.value)

    # ---- the tools' JSON
    def test_tools_are_json_openai_takes(self):
        with tempfile.TemporaryDirectory() as d:
            src, exe = pathlib.Path(d) / "t.c", pathlib.Path(d) / "t"
            src.write_text('#include <stdio.h>\n#include "live_tools_logic.h"\nint main(void){puts(LT_WEATHER_JSON);puts(LT_MUSIC_JSON);return 0;}')
            subprocess.run(["cc", f"-I{FW}", str(src), "-o", str(exe)], check=True)
            tools = [json.loads(x) for x in subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.splitlines()]
        self.assertEqual([t["name"] for t in tools], ["weather", "music"])
        for t in tools:
            self.assertIs(t["strict"], True)                                  # strict: every property required, nothing more
            self.assertEqual(sorted(t["parameters"]["required"]), sorted(t["parameters"]["properties"]))
            self.assertIs(t["parameters"]["additionalProperties"], False)
            self.assertNotEqual(self.c.lt_kind(t["name"].encode()), 0)
        self.assertEqual(self.c.lt_kind(b"draw"), 0)                          # draw.c's own
        for a in tools[1]["parameters"]["properties"]["action"]["enum"]:
            self.assertIn(f'"{a}"', read("music.c") + read("live_tools.c"))   # (include and leave_out: live_tools.c, to music_include)

    def test_results_are_escaped(self):
        out = ctypes.create_string_buffer(2256)
        said = 'He said "hi" \\ bye\n° ok'
        self.assertTrue(self.c.lt_output(out, 2256, b"call_1-a", said.encode()))
        ev = json.loads(out.value)
        self.assertEqual(ev["item"], {"type": "function_call_output", "call_id": "call_1-a", "output": said.replace("\n", " ")})
        self.assertFalse(self.c.lt_output(out, 2256, b'x","a":"', b"t"))
        self.assertFalse(self.c.lt_output(out, 2256, b"", b"t"))
        self.assertTrue(self.c.lt_output(out, 2256, b"c", b'"' * 1000))       # the longest result, all escaped, fits
        self.assertFalse(self.c.lt_output(out, 100, b"c", b"x" * 100))

    # ---- which one they meant
    def test_match(self):
        m = lambda a, b: self.c.music_match(a.encode(), b.encode())  # noqa: E731
        self.assertEqual(m("living room", "Living Room"), 101)
        self.assertEqual(m("the dance party playlist", "Dance Party"), 100)
        self.assertEqual(m("dance party", "Kids Dance Party Mix"), 100)
        self.assertLess(m("kids room", "Living Room"), 60)
        self.assertEqual(m("room", "Living Room"), 100)
        self.assertEqual(m("don't stop", "Dont Stop"), 101)
        self.assertLess(m("jazz", "Dance Party"), 60)
        self.assertEqual(m("", "Office"), 0)
        self.assertEqual(m("the", "Office"), 0)


class Hooks(unittest.TestCase):
    def test_in_a_call_by_itself_only(self):
        lv = read("live.c")
        self.assertIn("if (on_puffs() && type && what", body(lv, "static void on_tool(cJSON *j)"))
        run = body(lv, "static bool run_solo(const char *offer, int64_t began)")
        self.assertIn("{ DRAW_TOOL_JSON, LT_WEATHER_JSON, LT_MUSIC_JSON, LT_SHOW_TEXT_JSON, LT_SHOW_PLACE_JSON,", body(lv, "static bool puffs_tools(cJSON *rs, const char *hint)"))
        self.assertLess(run.index("puffs_tools("), run.index("body = cJSON_PrintUnformatted(req);"))
        solo = body(lv, "static bool carry_on(const char *sid, const char *key, int64_t began, int64_t talk_at, int most_ms, bool carry, const char *end)")   # run_solo's loop, shared with a carried call
        # busy is read before the result is taken, so GPT is never told to carry on with one still behind
        self.assertLess(solo.index("bool looking = live_tools_busy();"), solo.index("result = live_tools_result(&more);"))
        self.assertIn("if (owed && !result && !looking && !atomic_load(&s_tool_due) && live_rtc_send(DRAW_TOOL_CONTINUE))", solo)
        self.assertIn("if (looking || owed || deleg_waiting()) heard = now_ms();", solo)
        self.assertGreater(solo.rindex("live_tools_begin();"), solo.index("hang_up(sid, key);"))
        self.assertIn('"live_tools.c" "live_tools_logic.c" "forecast_logic.c"', read("CMakeLists.txt"))

    def test_forecast_never_through_cjson(self):   # hundreds of small blocks in internal RAM, in a call
        self.assertNotIn('#include "cJSON.h"', read("forecast_logic.c"))
        t = read("live_tools.c")
        self.assertNotIn("cJSON_Parse(buf)", t)
        self.assertIn(".crt_bundle_attach = esp_crt_bundle_attach, .disable_auto_redirect = true", t)
        self.assertNotIn("at.city", "".join(x for x in t.splitlines() if "use_log" in x))   # where is never logged

    def test_music_waits_off_the_ui(self):
        m = read("music.c")
        self.assertIn("case J_VOICE:\n                voice_job(buf);", m)
        self.assertIn('xSemaphoreTake(s_voice_done, pdMS_TO_TICKS(!strcmp(action, "heard") || !strcmp(action, "order") || !strcmp(action, "find") ? HEARD_WAIT_MS : VOICE_WAIT_MS))', m)   # never for good
        self.assertIn("sp_vol_clamp(want, s_vol_cap)", body(m, "static void voice_job(char *buf)"))   # the 25% cap (owner, 15 Dec)
        self.assertIn("live_busy() ? HEAP_FLOOR_CALL : HEAP_FLOOR", read("sonos_direct.c"))

    def test_covers_without_the_mac(self):
        f = body(read("music.c"), "static uint16_t *fetch_px(")
        self.assertLess(f.index("cover_kept(key, n, &len)"), f.index("request(path, HTTP_METHOD_GET"))   # the SD card first
        self.assertLess(f.index("request(path, HTTP_METHOD_GET"), f.index("cover_from_speaker(from, &got)"))
        s = body(read("music.c"), "static uint8_t *cover_from_speaker(")
        self.assertIn("!sp_is_ip(ip)", s)                  # the speaker itself, never an address from a song's metadata
        self.assertIn(".disable_auto_redirect = true", s)

    def test_home_comes_with_the_kit(self):
        k = read("live_kit.c")
        self.assertIn('nvs_set_str(h, "place", s_place)', body(k, "void live_kit_tick(void)"))   # flash only on the main task
        self.assertIn("s_v[0] = s_session[0] = s_place[0] = 0;", k)


if __name__ == "__main__":
    unittest.main()
