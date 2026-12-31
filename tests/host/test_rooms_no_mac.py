"""Rooms by voice with the Mac unreachable (29 Dec): "upstairs", "everywhere but the Den", "Den and Loft", and one room out
of a bigger group. The real sonos_rooms_logic.c, sonos_direct.c and Music's voice part, against made-up speakers that keep
their groups. No request here goes anywhere but to a speaker: there is no Mac to ask, and nothing plays."""
import ctypes
import html
import itertools
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
FW = ROOT / "firmware" / "main"
SIM = HERE / "speakers_sim"
ROOMS = ["Attic", "Bunk Room", "Cinema", "Den", "Den Bath", "Pantry"]
GROUPS = "upstairs!Cinema\nwork=Den|Pantry|Shed"
OK, NO_ROOM, UNCLEAR, NONE_LEFT = range(4)
COUNT = itertools.count()
ASK = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.POINTER(ctypes.c_char), ctypes.c_int)


class Pick(ctypes.Structure):
    _fields_ = [("want", ctypes.c_uint32), ("named", ctypes.c_uint32), ("one", ctypes.c_bool), ("off", ctypes.c_int), ("what", ctypes.c_char * 48)]


def cc(so, *src, inc=()):
    subprocess.run(["cc", "-shared", "-fPIC", "-g", "-O1", "-fsanitize=undefined", "-fno-sanitize-recover=all", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-function", "-Wno-unused-variable", "-Wno-unused-const-variable", "-Wno-format-truncation", "-Wno-unknown-warning-option",
                    *[x for i in inc for x in ("-I", str(i))], "-I", str(FW), "-o", str(so), *map(str, src), "-lm"], check=True)


class Words(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "r.so"
        cc(so, FW / "sonos_rooms_logic.c", FW / "music_logic.c")
        cls.c = ctypes.CDLL(str(so))
        cls.c.sr_groups_ok.restype = ctypes.c_bool

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def pick(self, said, groups=GROUPS, rooms=ROOMS):
        p = Pick()
        names = (ctypes.c_char_p * len(rooms))(*[r.encode() for r in rooms])
        r = self.c.sr_pick(said.encode(), names, len(rooms), groups.encode(), ctypes.byref(p))
        return r, [n for i, n in enumerate(rooms) if p.want >> i & 1], p

    def is_(self, said, want, **k):
        r, got, p = self.pick(said, **k)
        self.assertEqual((r, got), (OK, [n for n in k.get("rooms", ROOMS) if n in want]), said)
        return p

    def test_all_but_needs_no_kept_group(self):
        rest = [r for r in ROOMS if r != "Cinema"]
        for said in ("everywhere but the Cinema", "Everywhere except the cinema.", "every speaker but Cinema", "all the speakers except for the cinema",
                     "everything but cinema", "all but the cinema", "except the cinema", "everywhere but not the cinema",
                     "every room other than the cinema", "the whole house without the cinema"):
            self.is_(said, rest, groups="")
        self.is_("everywhere but the Den and the Pantry", [r for r in ROOMS if r not in ("Den", "Pantry")], groups="")

    def test_kept_groups(self):
        up = [r for r in ROOMS if r != "Cinema"]
        for said in ("upstairs", "the upstairs speakers", "all the upstairs speakers", "everywhere upstairs",
                     "upstairs speakers, that's every speaker but cinema"):
            self.is_(said, up)
        self.is_("upstairs but not the pantry", [r for r in up if r != "Pantry"])
        self.assertEqual(self.is_("work", ["Den", "Pantry"]).off, 1)       # the Shed is unplugged: said, not a failure
        self.is_("upstairs and the cinema", ROOMS)
        self.assertEqual(self.pick("upstairs", groups="")[0], NO_ROOM)     # not kept: asked

    def test_rooms(self):
        for said in ("den", "the Den", "in the den", "my den"):
            self.assertTrue(self.is_(said, ["Den"]).one, said)
        self.assertTrue(self.is_("bunk", ["Bunk Room"]).one)
        self.assertFalse(self.is_("Den and Attic", ["Den", "Attic"]).one)
        self.is_("Den, Attic, and the bunk room", ["Den", "Attic", "Bunk Room"])
        self.is_("everywhere", ROOMS)
        self.is_("Nook and Hall", ["Nook and Hall"], rooms=["Nook and Hall", "Den"])   # a room's own "and"
        self.is_("back patio sonos and den", ["Back Patio Sonos", "Den"], rooms=["Back Patio Sonos", "Den"])   # never the one alone

    def test_never_a_guess(self):
        self.assertEqual(self.pick("garage")[0], NO_ROOM)
        r, _, p = self.pick("den and garage")
        self.assertEqual((r, p.what), (NO_ROOM, b"garage"))               # not the Den alone
        self.assertEqual(self.pick("everywhere but the garage")[0], NO_ROOM)   # or it would play where they said not to
        self.assertEqual(self.pick("bed", rooms=["Bed One", "Bed Two"])[0], UNCLEAR)
        self.assertEqual(self.pick("the den except the den")[0], NONE_LEFT)
        self.assertEqual(self.pick("everywhere but the den and the attic and the bunk room and the pantry and the den bath and the "
                                   "very nice and quite long cinema"[:127])[0], NO_ROOM)   # cut on its way here
        self.assertEqual(self.pick("den " * 50)[0], NO_ROOM)              # too long: never the first part of it
        for said in ("", " ", ",", "and", "but", "not the"):
            self.assertNotEqual(self.pick(said)[0], OK, said)

    def test_named_or_only_part_of_a_group(self):
        named = lambda said: [n for i, n in enumerate(ROOMS) if self.is_named(said) >> i & 1]  # noqa: E731
        for said, want in (("upstairs", []), ("everywhere", []), ("everywhere but the den", []), ("work", []), ("the den", ["Den"]),
                           ("upstairs and the cinema", ["Cinema"]), ("den and upstairs", ["Den"]), ("den, attic and pantry", ["Attic", "Den", "Pantry"]),
                           ("den and pantry but not the den", ["Pantry"])):
            self.assertEqual(named(said), want, said)

    def is_named(self, said):
        r, _, p = self.pick(said)
        self.assertEqual(r, OK, said)
        return p.named

    def test_added_to_a_group_or_taken_out(self):   # the same words, read the same by Puffs and by the bridge
        sys.path.insert(0, str(ROOT / "companion"))
        import puffs_sonos as ps
        names = (ctypes.c_char_p * len(ROOMS))(*[r.encode() for r in ROOMS])
        for said, room, want in (
                ("play jazz upstairs including the den", "Den", 1), ("upstairs, den too", "Den", 1), ("upstairs as well as the den", "Den", 1), ("everywhere, the den as well", "Den", 1),
                ("all the upstairs speakers, even the den please", "Den", 1), ("upstairs & the den tonight", "Den", 1), ("upstairs including the attic, den", "Den", 1),
                ("everywhere except the cinema but including the den", "Den", 1), ("the whole house with the bunk", "Bunk Room", 1), ("everywhere and the bunkroom", "Bunk Room", 1),
                ("upstairs but not the den", "Den", -1), ("everywhere but the cinema and the den", "Den", -1), ("upstairs, not the den", "Den", -1), ("everywhere not including the den", "Den", -1),
                ("everywhere except the den too", "Den", -1), ("Everywhere. But not the den.", "Den", -1), ("everywhere but the den", "Cinema", 0),
                ("upstairs", "Den", 0), ("", "Den", 0), ("everywhere with the den bath", "Den", 0), ("everywhere with the den bath", "Den Bath", 1),
                ("play the den tapes upstairs", "Den", 0), ("upstairs, play songs with den in the name", "Den", 0), ("everywhere, play mice and the den", "Den", 0),   # a title
                ("upstairs and the den is asleep", "Den", 0), ("upstairs with the den off", "Den", 0), ("upstairs, the den", "Den", 0),   # not clear: asked
                ("upstairs with the den, no, upstairs without the den", "Den", -1), ("Everywhere and the den. Everywhere but the den.", "Den", 0), ("upstairs and the den " + "x " * 260, "Den", 0)):
            got = self.c.sr_with(said.encode(), names, len(ROOMS), ROOMS.index(room), GROUPS.encode())
            self.assertEqual((got, ps.where_said(said, ROOMS, room, ["upstairs", "work"])), (want, want), said)
        two = ["Bunk One", "Bunk Two"]                                    # it could be either: asked
        self.assertEqual(self.c.sr_with(b"everywhere and the bunk", (ctypes.c_char_p * 2)(*[r.encode() for r in two]), 2, 0, b""), 0)
        self.assertEqual(ps.where_said("everywhere and the bunk", two, "Bunk One"), 0)

    ONLY = {   # what their words say of the Den when it is the only room passed on
        1: ("play jazz in the den", "den", "Den, please.", "play it on the den speaker", "put jazz on in the den now", "in the den play jazz", "yes, the den",
            "not too loud in the den", "play jazz in the den but not too loud", "don't make it too loud in the den", "Don\u2019t play it so loud, in the den", "not that loud in the den",
            "not very loud, in my den", "nothing sad, play jazz in the den", "don't stop, play jazz in the den", "no, play it in the den", "Not too loud. In the den.",
            "play anything but country in the den", "play songs without words in the den", "why not play jazz in the den", "keep it going in the den", "leave it on in the den"),
        -1: ("not in the den", "not the den", "don't play it in the den", "don\u2019t play in the den", "do not play music in the den", "never in the den", "jazz, but not in the den",
             "anywhere except the den", "anywhere but the den", "every room but the den", "upstairs but the den", "without the den", "leave the den out", "leave out the den",
             "leave out the attic and the den", "not the attic or the den", "keep the den quiet", "keep it out of the den", "no music in the den", "don't wake the den", "avoid the den",
             "play jazz upstairs, not in the den", "don't include the den"),
        0: ("", "play some jazz", "play it upstairs", "in the den bath", "play the den tapes", "not the attic, the den", "no the den", "in the den, no", "in the den. Not in the den.",
            "don't play country in the den", "don't play loud music in the den", "without waking anyone in the den", "the den is asleep", "keep the den going", "don't you play in the den",
            "leave the attic alone and play in the den", "play in the den " + "x " * 260)}

    def test_only_that_room(self):   # read the same by Puffs and by the bridge
        sys.path.insert(0, str(ROOT / "companion"))
        import puffs_sonos as ps
        names = (ctypes.c_char_p * len(ROOMS))(*[r.encode() for r in ROOMS])
        self.c.sr_group_said.restype = ctypes.c_uint32
        self.c.sr_yes.restype = ctypes.c_bool
        kept, den, n = ["upstairs", "work"], ROOMS.index("Den"), len(ROOMS)
        for want, all_said in self.ONLY.items():
            for said in all_said:
                got = self.c.sr_only(said.encode(), names, n, den, GROUPS.encode())
                self.assertEqual((got, ps.only_said(said, ROOMS, "Den", kept)), (want, want), said)
        full = (1 << n) - 1
        masks = {"": 0, "everywhere": full, "upstairs": full & ~(1 << ROOMS.index("Cinema")), "work": 1 << den | 1 << ROOMS.index("Pantry")}
        for said, want in (("play jazz upstairs, not in the den", "upstairs"), ("everywhere but the den", "everywhere"), ("everywhere upstairs", "upstairs"), ("not upstairs, not the den", ""),
                           ("upstairs and at work", ""), ("leave the den out and play it upstairs", "upstairs"), ("don't play it upstairs", ""), ("keep it out of upstairs", ""), ("not in the den", ""), ("anything but everywhere", ""), ("", "")):
            self.assertEqual((self.c.sr_group_said(said.encode(), names, n, GROUPS.encode()), ps.group_heard(said, ROOMS, kept)), (masks[want], want), said)
        for said, want in (("Yes.", 1), ("yeah, go ahead", 1), ("ok", 1), ("no", 0), ("yes but not there", 0), ("yes, don't", 0), ("", 0), ("play jazz", 0), ("yes and then tell me about the weather", 0)):
            self.assertEqual((self.c.sr_yes(said.encode()), ps.said_yes(said)), (bool(want), bool(want)), said)
        import random                                                     # any words at all: never read in two ways
        rnd = random.Random(29)
        some = ("play jazz it in the den attic bunk room cinema upstairs work everywhere all speakers every anywhere but not don't except without leave out of keep quiet no and or too loud so "
                "including even also with as well is asleep music my on please just wake why other than now , . , & \u2019 Den's").split()
        for _ in range(20000):
            said = " ".join(rnd.choice(some) for _ in range(rnd.randint(1, 11)))
            c = (self.c.sr_only(said.encode(), names, n, den, GROUPS.encode()), self.c.sr_with(said.encode(), names, n, den, GROUPS.encode()),
                 self.c.sr_group_said(said.encode(), names, n, GROUPS.encode()), self.c.sr_yes(said.encode()))
            self.assertEqual(c, (ps.only_said(said, ROOMS, "Den", kept), ps.where_said(said, ROOMS, "Den", kept), masks[ps.group_heard(said, ROOMS, kept)], ps.said_yes(said)), said)

    def test_their_own_words(self):
        self.c.sr_heard.restype = ctypes.c_bool
        for said, name, yes in (("play it in the bunk room", "Bunk Room", 1), ("the bunkroom please", "Bunk Room", 1), ("play in the living room", "Bunk Room", 0),
                                ("upstairs please", "Den", 0), ("in the garden", "Den", 0), ("Den, and the attic.", "Den", 1), ("", "Den", 0)):
            self.assertEqual(self.c.sr_heard(said.encode(), name.encode()), bool(yes), said)
        out = ctypes.create_string_buffer(200)
        for given, want in (("Den", "the Den"), ("Den|Attic", "the Den and the Attic"), ("Den|Attic|Pantry", "the Den, the Attic and the Pantry"), ("", "")):
            self.c.sr_the_rooms(given.encode(), out, 200)
            self.assertEqual(out.value.decode(), want)
        for given, less, want in (("Den|Attic|Pantry", "den", "Attic|Pantry"), ("Den|Attic", "Attic", "Den"), ("Den", "Den", ""), ("Den Bath|Den", "Den", "Den Bath"), ("Den", "", "Den")):
            b = ctypes.create_string_buffer(given.encode(), 100)
            self.c.sr_without(b, less.encode())
            self.assertEqual(b.value.decode(), want)

    def test_what_the_mac_sends(self):
        for good in ("", GROUPS, "a=b"):
            self.assertTrue(self.c.sr_groups_ok(good.encode()), good)
        for bad in ("upstairs", "=Den", "work=", "x" * 50 + "=Den", "a=b\nzz", "a=" + "b" * 1100):
            self.assertFalse(self.c.sr_groups_ok(bad.encode()), bad)
        sys.path.insert(0, str(ROOT / "companion"))
        import puffs_sonos as ps
        s = ps.Sonos.__new__(ps.Sonos)
        s.state = {"groups": {"up": {"name": "Upstairs", "except": ["Cinema"]}, "w": {"name": "Work", "rooms": ["Den", "Pantry", "Shed"]},
                              "bad": {"name": "a=b", "rooms": ["Den"]}, "none": {"name": "x", "rooms": []}}}
        self.assertEqual(s.groups_line(), GROUPS)
        s.state = {}
        self.assertEqual(s.groups_line(), "")


class House:
    """name -> its group's leader"""

    def __init__(self, lead=None, off=(), playing=(), tv=(), deaf=(), rooms=ROOMS):
        self.rooms, self.lead = list(rooms), {**{r: r for r in rooms}, **(lead or {})}
        self.off, self.playing, self.tv, self.deaf = set(off), set(playing), set(tv), set(deaf)
        self.base, self.calls, self.urls = 10, [], []
        self.vol, self.no_level = {r: 20 for r in rooms}, set()
        self.mute, self.queue, self.at = set(), 59, "0:00:42"
        self.gid = {}                              # a handed-on group keeps its id, as the real ones do (29 Dec)
        self.own, self.stuck, self.deafvol = set(), set(), set()   # goes on with its own old queue once out; never leaves; takes no volume
        self.wired, self.hand = set(), "ok"        # hand: what a leader does when asked to hand the lead on

    def ip(self, r): return f"10.7.7.{self.rooms.index(r) + self.base}"
    def id(self, r): return "RINCON_" + r.replace(" ", "").upper()
    def of(self, u): return next(r for r in self.rooms if self.id(r) == u)
    def group(self, r): return sorted(x for x in self.rooms if self.lead[x] == self.lead[r])

    def ask(self, url, action, body, out, cap):
        self.urls.append(url.decode())
        ip = re.match(r"http://([\d.]+):1400/", url.decode())[1]
        r = next((x for x in self.rooms if self.ip(x) == ip), None)
        if r is None or r in self.off:
            return -1
        a, args = action.decode(), dict(re.findall(r"<(\w+)>([^<]*)</\1>", body.decode()))
        self.calls.append((r, a, args))
        d = {}
        if a == "GetZoneGroupState":
            xml = "".join(f'<ZoneGroup Coordinator="{self.id(c)}" ID="{self.gid.get(c) or self.id(c) + ":7"}">' + "".join(
                f'<ZoneGroupMember UUID="{self.id(x)}" Location="http://{self.ip(x)}:1400/xml/device_description.xml" ZoneName="{x}" '
                f'WirelessMode="{int(x not in self.wired)}" EthLink="{int(x in self.wired)}"/>'
                for x in self.rooms if self.lead[x] == c) + "</ZoneGroup>" for c in dict.fromkeys(self.lead.values()))
            d = {"ZoneGroupState": html.escape(f"<ZoneGroupState><ZoneGroups>{xml}</ZoneGroups></ZoneGroupState>")}
        elif a == "GetTransportInfo":
            d = {"CurrentTransportState": "PLAYING" if self.lead[r] in self.playing else "STOPPED"}
        elif a == "GetPositionInfo":
            d = {"TrackURI": "x-sonos-http:song.mp4", "Track": "3", "RelTime": self.at}
        elif a == "GetMediaInfo":
            d = {"CurrentURI": f"x-sonos-htastream:{self.id(r)}:spdif" if r in self.tv else f"x-rincon-queue:{self.id(r)}#0"}
        elif a == "GetZoneInfo":
            d = {"HTAudioIn": "33554434"}
        elif a == "GetVolume" and r in self.no_level:
            return -2
        elif a == "GetGroupVolume" and r in self.no_level:
            return -2
        elif a == "GetGroupVolume":                # its rooms' average, as the speakers tell it
            g = self.group(r)
            d = {"CurrentVolume": str(round(sum(self.vol[x] for x in g) / len(g)))}
        elif a == "GetVolume":
            d = {"CurrentVolume": str(self.vol[r])}
        elif a == "GetMute":
            d = {"CurrentMute": str(int(r in self.mute))}
        elif a == "Browse":
            d = {"NumberReturned": "1", "TotalMatches": "29", "UpdateID": str(self.queue)}
        elif a == "SetVolume" and r in self.deafvol:
            pass
        elif a == "SetVolume":
            self.vol[r] = int(args["DesiredVolume"])
        elif a == "AddURIToQueue":
            d = {"FirstTrackNumberEnqueued": "1"}
        elif a == "SetAVTransportURI" and args["CurrentURI"].startswith("x-rincon:"):
            if r in self.deaf:
                return -2
            rest = [x for x in self.rooms if self.lead[x] == r and x != r]
            for x in rest:
                self.lead[x] = rest[0]
            self.lead[r] = self.of(args["CurrentURI"][9:])
        elif a == "DelegateGroupCoordinationTo":
            assert self.lead[r] == r and args["RejoinGroup"] == "1"
            to = self.of(args["NewCoordinator"])
            assert self.lead[to] == r, "a room outside the group"
            if self.hand == "no":
                return -2
            self.gid[to] = self.gid.pop(r, None) or self.id(r) + ":7"
            for x in self.group(r):
                self.lead[x] = to
            if r in self.playing:
                self.playing = self.playing - {r} | {to}
            if self.hand == "drops":                                  # the old leader stays behind, alone
                self.lead[r] = r
        elif a == "BecomeCoordinatorOfStandaloneGroup" and r in self.stuck:
            return -2
        elif a == "BecomeCoordinatorOfStandaloneGroup":
            rest = [x for x in self.rooms if self.lead[x] == r and x != r]
            for x in rest:
                self.lead[x] = rest[0]
            self.lead[r] = r
            if r in self.own:
                self.playing.add(r)
        elif a == "Play" and self.lead[r] == r:
            self.playing.add(r)
        elif a == "Pause" and r in self.own and self.lead[r] == r:
            self.playing.discard(r)
        elif a == "Pause" and self.lead[r] not in self.playing:
            return -2
        raw = "".join(f"<{k}>{v}</{k}>" for k, v in d.items()).encode() or b"<ok/>"
        ctypes.memmove(out, raw, len(raw))
        return len(raw)

    def did(self, *what): return [(r, a) for r, a, _ in self.calls if a in what]


class Household(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        d = pathlib.Path(cls.tmp.name)
        for h in ("esp_http_client esp_heap_caps esp_timer esp_log esp_attr cJSON storage live bigbuf psram_top use_log sdkconfig "
                  "freertos/FreeRTOS freertos/task").split():
            (d / h).parent.mkdir(exist_ok=True)
            (d / f"{h}.h").write_text('#include "shim.h"\n')
        # (sys/socket.h and the like are the computer's own: the search for speakers is answered by the test, sim_ssdp)
        sd = (FW / "sonos_direct.c").read_text()
        i = sd.index("static void ssdp(void)\n{")
        sd = sd[:i] + "int sim_ssdp(char (*ips)[16], int max);\nstatic void ssdp(void)\n{\n    char ips[16][16];\n    int n = sim_ssdp(ips, 16);\n" \
            "    for (int i = 0; i < n; i++) SSDP_FOUND(ips[i]);\n" + sd[sd.index("\n}\n", i) + 1:]
        found = "found_host" if "static void found_host(" in sd else "add_host"
        (d / "sonos_direct.c").write_text("extern int sim_port;\n" + sd.replace("SSDP_FOUND", found).replace("htons(1400)", "htons(sim_port)"))
        m = (FW / "music.c").read_text()
        kept = m[m.index("#define GROUPS_PATH"):m.index("static void groups_take(")] + m[m.index("#define ASK_FIRST_PATH"):m.index("static void ask_first_take(")]
        kept += "static char s_play_room[40], s_play_group[256];\nstatic void here_room(char *o, size_t n) { snprintf(o, n, \"%s\", sd_room()); }\n"
        kept += m[m.index("static bool recent_uri_rooms("):m.index("// the newest Recent entry's id")]
        answer = m[m.index("// Left out by the Mac for the request"):m.index("void music_voice(const char *action")]
        answer = """static bool s_going;
static void music_ask_status(music_ask_t *s) { *s = s_going ? MUSIC_ASK_SEARCHING : MUSIC_ASK_NONE; } static atomic_bool s_hurry;
static bool voice_ask(const char *action, const char *room, const char *query, int value, char *text, size_t n)
{ (void)room; (void)query; (void)value; static char b[32 * 1024]; strcpy(s_voice.action, action); voice_job(b); snprintf(text, n, "%s", s_voice.text); return true; }
""" + answer + """
void first(const char *l) { s_first_read = true; s_first_known = l != NULL; snprintf(s_first, sizeof(s_first), "%s", l ? l : ""); }
void next(const char *left, const char *said) { music_ask_first(left, said); }
void starting(bool on) { s_going = on; }
const char *talk_group(void) { return s_talk_group; }
void request(void) { take_new(); }   // as music_voice does for new music
void ordered(void) { atomic_store(&s_take_spent, true); }                                       // as voice_once does
void answered(bool yes, bool own, const char *said, char *text) { music_include(yes, own, said, text, 600); }
int offer(void) { return atomic_load(&s_offer); }
bool recent_rooms(const char *room, const char *group) { strcpy(s_play_room, room); strcpy(s_play_group, group); return recent_uri_rooms("r1"); }
bool recent_still(void) { return recent_quiet(); }
const char *recent_room(void) { return s_play_room; }
const char *recent_group(void) { return s_play_group; }
"""
        voice = m[m.index("#define VOICE_WAIT_MS"):m.index("// false: no answer. group, where")]
        (d / "voice.c").write_text('static int job_waits(void) { return 0; }\n#include "shim.h"\n#include "music_part.h"\nenum { J_RECENTS }; static bool post_job(int k, const char *a, const char *v) { (void)k; (void)a; (void)v; return true; }\n#define TaskHandle_t int\n#define xTaskGetCurrentTaskHandle() 1\n#define ON_WORKER true\n' + kept + voice + answer + r"""
static int s_step_calls; static bool s_joins = true;
void ask(const char *action, const char *room, const char *query, int value, char *text, char *group)
{
    static char b[32 * 1024];
    snprintf(s_voice.action, sizeof(s_voice.action), "%s", action);
    snprintf(s_voice.room, sizeof(s_voice.room), "%s", room);
    snprintf(s_voice.query, sizeof(s_voice.query), "%s", query);
    s_voice.value = value;
    voice_job(b);
    strcpy(text, s_voice.text);
    strcpy(group, s_voice.group);
    s_step_calls = 0;
    sd_join_hold(0);                                       // the search is over: the worker goes on with the rooms still to join
    for (int ms; s_joins && (ms = sd_join_step()) >= 0;) { s_step_calls++; vTaskDelay(ms); }
}
void joins(bool on) { s_joins = on; }
void groups(const char *g) { s_groups_read = true; snprintf(s_groups, sizeof(s_groups), "%s", g); }
void recent(const char *t) { s_d->nrec = *t != 0; strcpy(s_d->rec[0].id, "r1"); strcpy(s_d->rec[0].title, t); }
const char *where(void) { return s_voice.room; }
const char *leader(void) { return sd_room(); }
bool silent(void) { return atomic_load(&s_silent); }
int update(int now) { const sf_mark_t *m = now ? &s_mark_is : &s_mark_was; return m->ok ? (int)m->update : -1; }
bool look(void) { return sd_refresh(false); }
void failed(const char *u) { sd_lead_failed(u); }
const char *marked_lead(void) { return s_mark_was.lead; }
void pick(const char *r) { sd_select(r); }
bool room_in(const char *r, bool in) { return sd_room_in(r, in); }
void knows(const char *ip) { sd_learn(&ip, 1); }
""")
        (d / "find.c").write_text('#include "shim.h"\nint sim_ssdp(char (*ips)[16], int max);\nstatic char s_f[16][16]; static int s_fn; int s_looked;\n'
                                  "void sim_found(const char *ip) { if (!*ip) s_fn = 0; else strcpy(s_f[s_fn++], ip); }\n"
                                  "int sim_looked(void) { return s_looked; }\n"
                                  "int sim_ssdp(char (*ips)[16], int max) { s_looked++; (void)max; memcpy(ips, s_f, sizeof(s_f)); return s_fn; }\n")
        cls.so = d / "house.so"
        cc(cls.so, d / "sonos_direct.c", d / "voice.c", d / "find.c", SIM / "sim.c", FW / "sonos_parse.c", FW / "sonos_rooms_logic.c",
           FW / "sonos_find_logic.c", FW / "wishes_logic.c", FW / "recents_logic.c", FW / "music_logic.c", FW / "music_ask_logic.c", FW / "music_log.c", inc=(d, SIM))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def start(self, house, groups=GROUPS, recent="", first=""):
        so = pathlib.Path(self.tmp.name) / f"{next(COUNT)}.so"
        so.write_bytes(self.so.read_bytes())                 # each its own copy, so its own memory
        self.c, self.h = ctypes.CDLL(str(so)), house
        self.c.leader.restype = self.c.sim_log.restype = ctypes.c_char_p
        self.c.look.restype = ctypes.c_bool
        self.cb = ASK(house.ask)
        self.c.sim_on(self.cb)
        self.c.groups(groups.encode())
        self.c.recent(recent.encode())
        self.c.first(first.encode() if first is not None else None)
        for r in house.rooms:
            self.c.knows(house.ip(r).encode())
        self.assertTrue(self.c.look())

    def ask(self, action, room="", query="", value=0):
        t, g = ctypes.create_string_buffer(700), ctypes.create_string_buffer(80)
        self.h.calls.clear()
        self.c.ask(action.encode(), room.encode(), query.encode(), value, t, g)
        self.assertEqual([c for c in self.h.calls if c[1] == "SetVolume" and action not in ("volume", "louder", "quieter")], [])
        for u in self.h.urls:
            self.assertRegex(u, r"^http://10\.7\.7\.\d+:1400/")          # a speaker, and never anything else
        return t.value.decode(), g.value.decode()

    def room(self):
        self.c.where.restype = ctypes.c_char_p
        return self.c.where().decode()

    def test_upstairs_is_grouped_and_the_search_gets_that_group(self):
        self.start(House())
        said, group = self.ask("find", "upstairs", "the playlist Quiet Lanterns")
        self.assertEqual(said, "")
        self.assertRegex(self.c.sim_log().decode(), r"music: rooms: 5 asked for: one leads them, \d+ ms")
        for r in ROOMS:
            self.assertNotIn(r, self.c.sim_log().decode())                # never a name in the log
        self.assertEqual(self.h.group("Attic"), sorted(r for r in ROOMS if r != "Cinema"))
        self.assertEqual(group, self.h.id(self.h.lead["Attic"]) + ":7")
        self.assertEqual(self.h.lead["Cinema"], "Cinema")

    def test_everywhere_but_without_a_kept_group(self):
        self.start(House(lead={"Cinema": "Den"}), groups="")
        self.assertEqual(self.ask("find", "everywhere but the Cinema", "jazz")[0], "")
        self.assertEqual(self.h.group("Den"), sorted(r for r in ROOMS if r != "Cinema"))

    def test_one_room_leaves_its_big_group(self):
        self.start(House(lead={r: "Attic" for r in ROOMS}, playing=["Attic"]))
        self.assertEqual(self.ask("find", "Den", "jazz")[0], "")
        self.assertEqual(self.h.group("Den"), ["Den"])
        self.assertEqual(len(self.h.group("Attic")), 5)                   # the others go on

    def test_exactly_them_already_sends_nothing(self):
        self.start(House(lead={"Den": "Pantry"}))
        said, group = self.ask("find", "den and pantry", "jazz")
        self.assertEqual((said, group), ("", self.h.id("Pantry") + ":7"))
        self.assertEqual(self.h.did("SetAVTransportURI", "BecomeCoordinatorOfStandaloneGroup"), [])

    def test_a_group_the_mac_made_is_never_split(self):
        lead = {r: "Pantry" for r in ROOMS if r != "Cinema"}
        self.start(House(lead=lead))
        said, group = self.ask("find", "@Pantry", "jazz")
        self.assertEqual((said, group), ("", self.h.id("Pantry") + ":7"))
        self.assertEqual(len(self.h.group("Pantry")), 5)
        self.assertEqual(self.h.did("SetAVTransportURI", "BecomeCoordinatorOfStandaloneGroup"), [])

    def test_no_room_said_leaves_the_groups(self):
        self.start(House(lead={"Den": "Attic", "Pantry": "Attic"}))
        self.assertEqual(self.ask("find", "", "jazz")[0], "")
        self.assertEqual(self.h.did("SetAVTransportURI", "BecomeCoordinatorOfStandaloneGroup"), [])

    def test_a_tv_that_is_on_is_left_out_and_said(self):
        self.start(House(tv=["Cinema"]), recent="Quiet Lanterns")
        said, _ = self.ask("play", "everywhere", "Quiet Lanterns")
        self.assertIn("Started Quiet Lanterns", said)
        self.assertIn("The TV is on in Cinema", said)
        self.assertEqual(self.h.group("Cinema"), ["Cinema"])
        self.assertEqual(self.h.did("AddURIToQueue"), [(self.h.lead["Den"], "AddURIToQueue")])
        said, _ = self.ask("find", "cinema", "jazz")
        self.assertTrue(said.startswith("Not played: the TV is on in Cinema"), said)

    # ---- music takes a room over from its TV when they name that room (27 Dec)
    def tv(self, words, room="cinema", house=None, new=True, action="find", **k):
        if house is not None:
            self.start(house, **k)
        if words is not None:
            self.c.next(None, words.encode())
        if new:
            self.c.request()
        return self.ask(action, room, "jazz")

    LEFT = "Not played: the TV is on in Cinema"

    def test_a_named_room_is_taken_from_its_tv(self):
        said, group = self.tv("play jazz in the cinema", house=House(tv=["Cinema"]))
        self.assertEqual((said, group), ("", self.h.id("Cinema") + ":7"))      # it leads itself, and the search goes on
        self.assertEqual(self.h.did("SetVolume", "SetGroupVolume", "SetMute"), [])

    def test_a_named_tv_room_never_leads_when_another_can(self):
        for lead in ({}, {"Den": "Cinema"}):                                  # apart, and the TV's room leading exactly them already
            said, group = self.tv("play jazz in the cinema and the den", "cinema and den", House(tv=["Cinema"], playing=["Cinema"], lead=lead))
            self.assertEqual((said, group), ("", self.h.id("Den") + ":7"))
            self.assertEqual(self.h.group("Den"), ["Cinema", "Den"])

    def test_a_tv_stays_unless_its_room_is_named_in_their_words(self):
        for words, room in ((None, "cinema"), ("", "cinema"), ("play some jazz", "cinema"), ("play jazz", ""), ("don't play in the cinema", "cinema")):
            h = House(tv=["Cinema"])
            self.start(h)
            self.c.pick(b"Cinema")
            said, _ = self.tv(words, room)
            self.assertTrue(said.startswith(self.LEFT), (words, room, said))
        for words, room in (("play jazz everywhere", "everywhere"), ("jazz everywhere, not too loud in the cinema", "everywhere"),
                            ("play jazz everywhere but the cinema", "everywhere but the cinema")):
            self.assertEqual(self.tv(words, room, House(tv=["Cinema"]))[0], "", words)
            self.assertEqual(self.h.group("Cinema"), ["Cinema"])

    def test_play_alone_never_takes_a_tv(self):
        self.start(House(tv=["Cinema"]))
        self.c.next(None, b"play in the cinema and the den")
        self.c.request()
        self.ask("play", "cinema and den")
        self.assertEqual(self.h.group("Cinema"), ["Cinema"])

    def test_the_choice_is_one_requests(self):
        self.tv("play jazz in the cinema", house=House(tv=["Cinema"]))
        self.assertEqual(self.tv("play", new=False)[0], "")
        self.start(House(tv=["Cinema"]))                                       # it waited for the call's end, and "play" came before its first try
        self.c.next(None, b"play jazz in the cinema")
        self.c.request()
        self.assertEqual(self.tv("play", new=False)[0], "")                    # its own next try, whatever was said since
        self.assertTrue(self.tv("play some jazz")[0].startswith(self.LEFT))    # another request

    def test_a_tv_put_on_again_stays_on(self):
        self.tv("play jazz in the cinema", house=House(tv=["Cinema"]))
        self.c.ordered()                                                       # the order went out; then the TV comes on again
        self.assertTrue(self.tv(None, new=False)[0].startswith(self.LEFT))
        self.tv("play jazz in the cinema and the den", "cinema and den", House(tv=["Cinema"]))
        self.assertEqual(self.h.group("Den"), ["Cinema", "Den"])
        self.h.lead["Cinema"] = "Cinema"                                       # before any order: it was in, and the TV took it back
        self.assertEqual(self.tv(None, "cinema and den", new=False)[0], "")
        self.assertEqual(self.h.group("Cinema"), ["Cinema"])

    def test_the_macs_choice_holds_here(self):
        self.assertTrue(self.tv(None, "@Cinema", House(tv=["Cinema"]))[0].startswith(self.LEFT))
        self.assertEqual(self.tv(None, "@!Cinema"), ("", self.h.id("Cinema") + ":7"))
        self.c.ordered()
        self.assertTrue(self.tv(None, "@!Cinema", new=False)[0].startswith(self.LEFT))

    def test_unclear_asks_and_changes_nothing(self):
        self.start(House())
        for room in ("garage", "den and garage", "everywhere but the garage"):
            said, group = self.ask("find", room, "jazz")
            self.assertIn("one short question", said)
            self.assertIn("garage", said)
            self.assertIn("upstairs, work", said)
            self.assertEqual((group, self.h.did("SetAVTransportURI", "BecomeCoordinatorOfStandaloneGroup", "Play")), ("", []))

    def test_a_room_that_wont_join_is_said(self):
        self.start(House(deaf=["Pantry"]), recent="Quiet Lanterns")
        said, _ = self.ask("play", "den, attic and pantry", "Quiet Lanterns")
        self.assertIn("Pantry hasn't joined yet", said)               # and it is asked again, five times at most
        self.assertEqual(self.c.sim_log().decode().count("rooms: done"), 1)
        self.assertEqual(self.h.group("Den"), ["Attic", "Den"])

    def test_in_a_call_nothing_is_grouped_before_its_end(self):
        self.start(House())
        self.c.sim_call(True)
        self.assertEqual(self.ask("find", "upstairs", "jazz"), ("", ""))
        self.assertEqual(self.room(), "")                                 # the pill: several rooms, none named
        self.ask("find", "the den", "jazz")
        self.assertEqual(self.room(), "Den")
        self.assertEqual(self.h.did("SetAVTransportURI", "BecomeCoordinatorOfStandaloneGroup"), [])
        self.assertIn("one short question", self.ask("find", "garage", "jazz")[0])   # asked while they can still answer
        self.c.sim_call(False)
        self.assertEqual(self.ask("find", "upstairs", "jazz")[0], "")
        self.assertEqual(len(self.h.group("Attic")), 5)

    def test_all_at_zero_or_muted_is_said_and_never_changed(self):     # 29 Dec: six rooms at 0, and nobody said
        lead = {r: "Den" for r in ROOMS if r != "Cinema"}
        self.start(House(lead=lead), recent="Quiet Lanterns")
        self.h.vol = {r: 0 for r in ROOMS}
        self.h.vol["Attic"], self.h.mute = 30, {"Attic"}
        self.assertIn("volume there is at 0", self.ask("play", "@Den", "Quiet Lanterns")[0])
        self.h.mute = set()                                               # one of them can be heard
        self.assertNotIn("volume there is", self.ask("play", "@Den", "Quiet Lanterns")[0])
        self.h.vol["Attic"], self.h.no_level = 0, {"Bunk Room"}           # one doesn't tell: nothing claimed
        self.assertNotIn("volume there is", self.ask("play", "@Den", "Quiet Lanterns")[0])
        self.h.no_level = set()
        self.c.sim_call(True)                                             # in a call: kept for the words about later
        self.c.silent.restype = ctypes.c_bool
        self.assertEqual(self.ask("find", "upstairs", "jazz")[0], "")
        self.assertTrue(self.c.silent())
        self.h.vol["Den"] = 9
        self.ask("find", "upstairs", "jazz")
        self.assertFalse(self.c.silent())

    def test_the_leader_is_read_before_an_order_and_after(self):
        self.start(House(lead={"Den": "Pantry"}))
        self.ask("find", "@Pantry", "jazz")
        self.assertIn("before: STOPPED, queue 59, 29 songs; not seen playing in", self.c.sim_log().decode())
        marks = lambda: (self.c.update(0), self.c.update(1))  # noqa: E731
        self.ask("look")
        self.assertEqual(marks(), (59, 59))
        self.h.at = ""                                                    # where it stands isn't told: not a whole reading
        self.ask("look")
        self.assertEqual(marks(), (59, -1))
        self.h.queue, self.h.at = 59, "0:00:42"
        self.h.playing = {"Pantry"}                                       # its old music goes on (someone pressed play): not ours
        self.assertEqual(self.ask("look")[0], "")
        self.h.queue = 61
        self.assertTrue(self.ask("look")[0].startswith("Playing "))
        self.c.pick(b"Attic")                                             # Music shows another room: the ordered group still counts
        self.assertEqual(self.ask("look")[0], "Playing now.")
        self.h.playing = set()
        self.ask("look")
        self.assertEqual(marks(), (59, 61))
        self.h.off = {"Pantry"}
        self.ask("look")
        self.assertEqual(marks(), (59, -1))                               # not all of it answered
        self.assertEqual(self.h.did("Play", "Pause", "Stop", "SetAVTransportURI", "Seek"), [])

    def test_pause_and_volume_in_several_rooms(self):
        self.start(House(lead={"Den": "Attic"}, playing=["Attic"]))
        self.assertIn("Paused", self.ask("pause", "den and attic and pantry")[0])
        self.assertEqual([r for r, _ in self.h.did("Pause")], ["Attic", "Pantry"])   # once a group
        self.ask("volume", "den and pantry", value=90)
        self.assertEqual({r: v for r, v in self.h.vol.items() if v != 20}, {"Den": 45, "Pantry": 45})   # each at its limit
        self.ask("quieter", "den and pantry")
        self.assertEqual((self.h.vol["Den"], self.h.vol["Attic"]), (39, 20))

    def test_a_drag_moves_a_group_in_proportion(self):      # 30 Dec: 37 to 7 left rooms at 0
        self.start(House(lead={r: "Attic" for r in ROOMS}))
        self.c.pick(b"Attic")
        self.h.vol = dict(zip(ROOMS, (40, 37, 35, 30, 28, 34)))
        began = dict(self.h.vol)
        act = lambda v: self.assertTrue(self.c.sd_act(b"vol", v.encode()))   # noqa: E731
        act("7 3 34")
        self.assertEqual(list(self.h.vol.values()), [8, 8, 7, 6, 6, 7])
        self.h.calls.clear()
        for v in (3, 0, 20, 34):                             # one drag: the levels it began at, read once
            act(f"{v} 3 34")
        self.assertEqual((self.h.vol, self.h.did("GetVolume", "GetMute", "SetMute")), (began, []))
        act("7 4 34")
        act("0 5 7")
        act("9 6 0")                                         # all at 0: they come back
        self.assertEqual(list(self.h.vol.values()), [9] * 6)
        self.h.mute, self.h.vol[ROOMS[1]] = {ROOMS[0]}, 0
        act("18 7 7")                                        # one muted, one at 0: neither wakes
        self.assertEqual([self.h.vol[r] for r in ROOMS[:2]], [9, 0])
        self.assertEqual(self.h.did("SetMute"), [])

    def test_louder_never_turns_a_loud_one_down_and_goes_from_where_it_is(self):   # 30 Dec, the look at the limits
        self.start(House(lead={"Den": "Attic"}))
        self.c.pick(b"Attic")
        was = {"Attic": 53, "Den": 53}                        # their limit is 45
        self.h.vol.update(was)
        self.assertTrue(self.c.sd_act(b"vol", f"{was['Attic'] + 6} 11 {was['Attic']}".encode()))
        self.assertEqual({r: self.h.vol[r] for r in was}, was)
        self.start(House())
        self.c.pick(b"Attic")
        self.h.vol["Attic"] = 10                              # shown at 30 still
        self.assertTrue(self.c.sd_act(b"vol", b"35 12 30"))
        self.assertEqual(self.h.vol["Attic"], 15)
        self.assertTrue(self.c.sd_act(b"vol", b"30 12 30"))   # the same drag back: as it was
        self.assertEqual(self.h.vol["Attic"], 10)

    def test_a_number_said_is_exactly_that(self):          # only louder, quieter and a finger go in proportion
        self.start(House())
        lv = {"Den": 40, "Pantry": 5, "Attic": 0}
        self.h.vol.update(lv)
        self.h.mute = {"Den"}
        self.ask("volume", "den and pantry and attic", value=20)
        self.assertEqual([self.h.vol[r] for r in lv], [20, 20, 20])
        self.h.mute = set()
        self.h.vol.update(lv)
        self.ask("quieter", "den and pantry and attic")
        self.assertEqual([self.h.vol[r] for r in lv], [24, 3, 0])
        self.start(House(lead={"Den": "Attic"}))
        self.c.pick(b"Attic")
        self.h.vol.update({"Attic": 0, "Den": 30})
        self.c.sd_act(b"vol", b"20")                         # the group's level, said: by the same amount, one at 0 too
        self.assertEqual((self.h.vol["Attic"], self.h.vol["Den"]), (5, 35))
        self.assertEqual(self.h.did("SetMute"), [])

    def test_a_room_that_doesnt_tell_its_volume_is_left_alone(self):
        self.start(House())
        self.h.no_level = {"Den"}
        for way, pantry in (("quieter", 14), ("louder", 20)):
            self.assertIn("didn't change in every room", self.ask(way, "den and pantry")[0])
            self.assertEqual((self.h.vol["Den"], self.h.vol["Pantry"]), (20, pantry))   # not 0, not 6

    # ---- speakers that got new addresses (the router's choice), the Mac off
    def moved(self, base, found=()):
        self.h.base = base
        self.c.sim_found(b"")
        for ip in found:
            self.c.sim_found(ip.encode())

    def test_moved_speakers_are_found_while_running(self):
        self.start(House())
        self.moved(100, [f"10.7.7.{100 + i}" for i in range(3)])
        self.c.sim_wait(31000)
        self.assertTrue(self.c.look())
        self.assertEqual(self.c.sim_looked(), 1)
        self.assertEqual(self.ask("find", "upstairs", "jazz")[0], "")      # and used at once
        self.assertEqual(len(self.h.group("Attic")), 5)

    def test_found_ones_go_ahead_of_a_full_list_of_old_ones(self):
        self.start(House())
        for i in range(30, 60):
            self.c.knows(f"10.7.7.{i}".encode())
        self.moved(100, ["10.7.7.104"])                                   # one answer is enough: it names the rest
        self.c.sim_wait(31000)
        self.assertTrue(self.c.look())
        self.c.sim_wait(31000)
        self.h.urls.clear()
        self.assertTrue(self.c.look())
        self.assertEqual({u.split("/")[2] for u in self.h.urls} - {f"10.7.7.{100 + i}:1400" for i in range(6)}, set())   # no old one again

    def test_silence_is_not_searched_over_and_over(self):
        self.start(House())
        self.h.off = set(ROOMS)
        for _ in range(12):                                               # asked every 5 s for a minute
            self.c.sim_wait(5000)
            self.c.look()
        self.assertLessEqual(self.c.sim_looked(), 2)
        self.h.off = set()                                                # back: heard again with no search needed
        self.c.sim_wait(31000)
        self.assertTrue(self.c.look())

    def test_no_search_while_a_talk_connects(self):
        self.start(House())
        self.moved(100, ["10.7.7.100"])
        self.c.sim_wait(31000)
        self.c.sim_call(True)
        self.c.sim_connecting(True)
        self.assertFalse(self.c.look())
        self.assertEqual(self.c.sim_looked(), 0)
        self.c.sim_connecting(False)                                      # the link is up: music asked for in the talk may look
        self.assertTrue(self.c.look())                                    # (not kept quiet for 30 s by the wait)
        self.assertEqual(self.c.sim_looked(), 1)
        self.c.sim_call(False)

    def test_one_moved_speaker_needs_no_search(self):
        self.start(House())
        self.h.off = {"Attic"}
        self.c.sim_wait(31000)
        self.assertTrue(self.c.look())
        self.assertEqual(self.c.sim_looked(), 0)

    HANDS = ("SetAVTransportURI", "BecomeCoordinatorOfStandaloneGroup", "DelegateGroupCoordinationTo")

    def test_a_new_group_gets_the_wired_leader(self):
        self.start(House())
        self.h.wired = {"Pantry", "Cinema"}                               # the Cinema isn't asked for: never the leader
        said, group = self.ask("find", "upstairs", "jazz")
        self.assertEqual((said, group), ("", self.h.id("Pantry") + ":7"))
        self.assertEqual(self.h.lead["Cinema"], "Cinema")
        self.assertEqual(self.h.did("DelegateGroupCoordinationTo"), [])

    def test_a_group_that_stays_hands_its_lead_to_the_wired_room(self):
        for said in ("den and pantry and attic", "@Den", ""):
            self.start(House(lead={"Pantry": "Den", "Attic": "Den"}))
            self.c.pick(b"Den")
            self.h.wired = {"Pantry", "Cinema"}
            out, group = self.ask("find", said, "jazz")
            self.assertEqual((out, group, self.h.lead["Den"]), ("", self.h.id("Den") + ":7", "Pantry"), said)
            self.assertEqual(self.h.group("Den"), ["Attic", "Den", "Pantry"])
            self.assertEqual(self.h.did(*self.HANDS), [("Den", "DelegateGroupCoordinationTo")])   # one order, nobody leaves
            self.c.marked_lead.restype = ctypes.c_char_p
            self.assertEqual(self.c.marked_lead().decode(), self.h.id("Pantry"))
            for r in ROOMS:
                self.assertNotIn(r, self.c.sim_log().decode())

    def test_nobody_wired_or_music_playing_leaves_the_lead(self):
        for wired, playing in ((set(), set()), ({"Pantry"}, {"Den"}), ({"Cinema"}, set()), ({"Den", "Pantry"}, set())):
            self.start(House(lead={"Pantry": "Den"}, playing=playing))
            self.h.wired = wired
            self.assertEqual(self.ask("find", "den and pantry", "jazz"), ("", self.h.id("Den") + ":7"), (wired, playing))
            self.assertEqual(self.h.did(*self.HANDS), [])

    def test_one_that_failed_is_not_the_leader(self):
        self.start(House(lead={"Pantry": "Den", "Attic": "Den"}))
        self.c.failed(self.h.id("Den").encode())
        self.assertEqual((self.ask("find", "@Den", "jazz")[0], self.h.lead["Den"]), ("", "Attic"))
        self.h.wired = {"Den"}                                            # failed counts for more than wired
        self.assertEqual((self.ask("find", "@Den", "jazz")[0], self.h.lead["Den"]), ("", "Attic"))
        self.assertEqual(self.h.did(*self.HANDS), [])
        for r in ("Attic", "Pantry"):                                     # all of them: the wired one again
            self.c.failed(self.h.id(r).encode())
        self.assertEqual((self.ask("find", "@Den", "jazz")[0], self.h.lead["Attic"]), ("", "Den"))

    def test_a_refused_hand_over_goes_on_as_it_was(self):
        self.start(House(lead={"Pantry": "Den"}))
        self.h.wired, self.h.hand = {"Pantry"}, "no"
        self.assertEqual(self.ask("find", "@Den", "jazz"), ("", self.h.id("Den") + ":7"))

    def test_a_lead_handed_on_that_drops_rooms_starts_and_asks_them_in(self):
        self.start(House(lead={"Pantry": "Den", "Attic": "Den"}))
        self.h.wired, self.h.hand = {"Pantry"}, "drops"
        said, group = self.ask("find", "@Den", "jazz")
        self.assertEqual((said, self.h.group("Pantry")), ("", ["Attic", "Den", "Pantry"]))
        self.assertEqual(self.h.lead["Den"], "Pantry")

    def test_before_the_second_order_another_room_leads(self):
        self.start(House(lead={"Pantry": "Den", "Attic": "Den"}))
        self.ask("find", "@Den", "jazz")
        self.assertEqual((self.ask("lead"), self.h.lead["Den"]), (("", self.h.id("Den") + ":7"), "Attic"))
        self.assertEqual(self.h.group("Den"), ["Attic", "Den", "Pantry"])
        self.assertEqual(self.ask("look")[0], "")
        self.assertEqual((self.c.update(0), self.c.update(1)), (59, 59))   # the new leader, read before the order and after
        self.h.playing = {"Attic"}                                        # it started late meanwhile: left alone
        self.ask("lead")
        self.assertEqual(self.h.did(*self.HANDS), [])
        self.start(House())                                               # alone: the same one once more
        self.ask("find", "den", "jazz")
        self.assertEqual(self.ask("lead"), ("", self.h.id("Den") + ":7"))
        self.assertEqual(self.h.did(*self.HANDS), [])

    def test_a_lead_lost_before_the_second_order_stops_it(self):
        self.start(House(lead={"Pantry": "Den", "Attic": "Den"}))
        self.ask("find", "@Den", "jazz")
        self.h.off = {"Attic"}                                            # it took the lead, and says nothing any more
        self.assertEqual(self.ask("lead")[1], "")
        self.assertEqual(self.c.update(0), -1)                            # no reading: sf_again_no says no

    def test_the_bridge_picks_as_puffs_does(self):
        sys.path.insert(0, str(ROOT / "companion"))
        import puffs_sonos as ps
        s = ps.Sonos.__new__(ps.Sonos)
        s.live = {}
        zone = lambda n, coord="", wired=False: {"name": n, "uuid": n, "coord": coord or n, "wired": wired}  # noqa: E731
        rooms = [zone("A", "C"), zone("B"), zone("C"), zone("D", "C", True)]
        self.assertEqual(s.pick_lead(rooms)["name"], "D")
        self.assertEqual(s.pick_lead(rooms[:3])["name"], "B")             # nobody wired: one that leads
        self.assertEqual(s.pick_lead(rooms[:1])["name"], "A")
        s.plays_music = lambda live: live.get("state") == "playing"
        s.live = {"C": {"state": "playing"}}
        self.assertEqual(s.pick_lead(rooms)["name"], "C")
        xml = ('<Z><ZoneGroup Coordinator="A">' + "".join(f'<ZoneGroupMember UUID="{n}" ZoneName="{n}" Location="http://10.7.7.1:1400/x" {k}/>' for n, k in
               (("A", 'WirelessMode="0" EthLink="1"'), ("B", 'WirelessMode="1" EthLink="0"'), ("C", 'WirelessMode="1" EthLink="1"'), ("D", ""))) + "</ZoneGroup></Z>")
        self.assertEqual([z["wired"] for z in s.parse_topology(xml)], [True, False, False, False])

    # ---- rooms asked about first (29 Dec: a group asks before it includes one). Here it is the Den
    UP = sorted(r for r in ROOMS if r not in ("Cinema", "Den"))
    ALL_UP = {r: "Attic" for r in ROOMS if r != "Cinema"}
    NONE, OPEN, YES, NO = range(4)

    def play(self, room="upstairs", left=None, said="play some jazz upstairs", action="find", query="jazz"):
        self.c.next(left.encode() if left else None, said.encode())
        self.h.urls.clear()
        return self.ask(action, room, query)

    def yes(self, yes=True, said=None, own=False):
        t = ctypes.create_string_buffer(700)
        self.h.calls.clear()
        self.c.answered(yes, own, (said if said is not None else "yes" if yes else "no").encode(), t)
        self.assertEqual([c for c in self.h.calls if c[1] == "SetMute"], [])
        return t.value.decode()

    def quiet_log(self):
        log = self.c.sim_log().decode()
        for r in ROOMS:
            self.assertNotIn(r, log)
        return log

    def test_first_a_group_starts_without_it(self):
        for lead in ({}, self.ALL_UP, {r: "Den" for r in self.ALL_UP}, {r: "Den" for r in ROOMS}):   # apart; in the group; its leader
            for playing in (set(), set(lead.values())):
                self.start(House(lead=lead, playing=playing), first="Den")
                self.h.own = {"Den"}                                      # out of a group it goes on with its own old queue
                self.assertEqual(self.play()[0], "", lead)
                self.assertEqual((self.h.group("Attic"), self.h.group("Den")), (self.UP, ["Den"]))
                self.assertNotIn("Den", self.h.playing)
                self.assertEqual(self.c.offer(), self.OPEN)
                if lead:
                    did = [a for r, a, _ in self.h.calls if r == "Den" and a in self.HANDS + ("Pause",)]
                    self.assertEqual(did[:3], (["DelegateGroupCoordinationTo"] if lead["Den"] == "Den" else []) +
                                     ["BecomeCoordinatorOfStandaloneGroup", "Pause"] + ([] if lead["Den"] == "Den" else did[2:3]))
                self.assertIn("ask first: left out", self.quiet_log())

    def test_first_it_is_out_before_anything_else_happens(self):
        self.start(House(lead=self.ALL_UP), recent="Quiet Lanterns", first="Den")
        self.assertIn("Started Quiet Lanterns", self.play(action="play", query="Quiet Lanterns")[0])
        acts = [(r, a) for r, a, _ in self.h.calls]
        self.assertLess(acts.index(("Den", "BecomeCoordinatorOfStandaloneGroup")), next(i for i, x in enumerate(acts) if x[1] == "AddURIToQueue"))
        self.assertEqual(self.h.lead["Den"], "Den")

    def test_first_its_own_music_apart_is_left_alone(self):
        self.start(House(playing=["Den"]), first="Den")
        self.assertEqual(self.play()[0], "")
        self.assertEqual([a for r, a, _ in self.h.calls if r == "Den" and a in self.HANDS + ("Pause", "Stop")], [])
        self.assertIn("Den", self.h.playing)

    def test_first_one_that_wont_leave_never_hears_it(self):
        for lead in (self.ALL_UP, {r: "Den" for r in self.ALL_UP}):
            self.start(House(lead=lead), recent="Quiet Lanterns", first="Den")
            self.h.stuck = {"Den"}
            for action, query in (("find", "jazz"), ("play", "Quiet Lanterns"), ("find", "Quiet Lanterns")):
                said, group = self.play(action=action, query=query)
                self.assertNotIn("Not played", said)                      # a leader outside its group: the others play
                self.assertNotIn("Den", self.h.group("Attic"))
                self.assertNotIn("Den", [r for r, _ in self.h.did("Play", "AddURIToQueue")])
                self.assertFalse(self.h.lead["Den"] in self.h.playing)
            self.assertIn("couldn't be taken out", self.quiet_log())
        self.start(House(lead={r: "Den" for r in self.ALL_UP}), first="Den")   # it leads and won't hand on
        self.h.hand = "no"
        self.assertNotIn("Not played", self.play()[0])
        self.assertNotIn("Den", self.h.group("Attic"))
        self.start(House(lead=self.ALL_UP), first="Den")                  # it isn't seen: it may still sit in the group
        self.c.first(b"Den|Shed")
        self.assertIn("can't be seen", self.play()[0])

    LETS_IN = {"yes": 1, "Yeah, sure.": 1, "yes please": 1, "include the den": 1, "add the den too": 1, "the den as well": 1, "the den": 1, "in the den, please": 1,
               "": 0, "no": 0, "yes, but not now": 0, "don't include the den": 0, "leave the den out": 0, "what's playing in the den": 0, "is the den asleep": 0,
               "nice song": 0, "turn it up": 0, "well, the den has a lamp": 0, "include the loft": 0, "the kids are in the den too": 0, "play jazz upstairs": 0}

    def test_first_only_their_own_words_let_it_in(self):      # the same on the Mac
        sys.path.insert(0, str(ROOT / "companion"))
        import puffs_sonos as ps
        self.start(House(), first="Den")
        self.c.sr_lets_in.restype = ctypes.c_bool
        for said, ok in self.LETS_IN.items():
            self.assertEqual((bool(self.c.sr_lets_in(said.encode(), b"Den")), ps.lets_in(said, ["Den"])), (bool(ok), bool(ok)), said)
        self.assertFalse(self.c.sr_lets_in(b"include the den", b"Den|Loft"))
        self.assertTrue(self.c.sr_lets_in(b"include the den and the loft", b"Den|Loft"))

    def test_first_a_yes_only_the_model_heard_lets_nobody_in(self):
        for said in ("", "nice song", "play some jazz upstairs"):
            self.start(House(), first="Den")
            self.play()
            self.h.playing.add(self.h.lead["Attic"])
            self.assertIn("Ask once more, exactly: Include the Den too?", self.yes(said=said))
            self.assertEqual((self.h.did(*self.HANDS), self.h.lead["Den"], self.c.offer()), ([], "Den", self.OPEN))
            self.assertIn("stays out", self.yes(said=said))
            self.assertEqual((self.h.did(*self.HANDS), self.h.lead["Den"], self.c.offer()), ([], "Den", self.NO))
            self.assertIn("so it stays out", self.quiet_log())
        for k in ({"said": "yes"}, {"said": "", "own": True}):   # asked once more, and then a clear one; or the Mac found it in their words
            self.start(House(), first="Den")
            self.play()
            self.h.playing.add(self.h.lead["Attic"])
            self.yes(said="hm")
            self.assertIn("plays along", self.yes(**k))
            self.assertEqual(self.h.lead["Den"], self.h.lead["Attic"])

    def test_first_named_or_left_out_by_name_isnt_asked(self):
        for room, said, den in (("den", "play jazz in the den", True), ("upstairs and the den", "jazz upstairs and in the den", True),
                                ("everywhere but the den", "everywhere but the den", False), ("attic and pantry", "attic and pantry", False)):
            self.start(House(), first="Den")
            self.assertEqual(self.play(room, said=said)[0], "", room)
            self.assertEqual((self.c.offer(), "Den" in self.h.group(self.c.leader().decode())), (self.NONE, den), room)

    # 29 Dec: a room named along with the group is a yes to it
    IN = ("upstairs including {}", "everywhere including the {}", "upstairs and the {}", "upstairs, {} too", "all speakers, even the {}",
          "everywhere with the {}", "upstairs but also the {}")
    OUT = ("upstairs but not the {}", "everywhere except the {}", "upstairs without the {}", "everywhere but not even the {}")

    def test_first_included_or_left_out_in_their_own_words(self):
        for phrases, den in ((self.IN, True), (self.OUT, False)):
            for said in (p.format("den") for p in phrases):
                up = said.startswith("up")
                want = sorted(set(self.UP) | ({"Den"} if den else set()) | (set() if up else {"Cinema"}))
                for room in (said, "upstairs" if up else "everywhere"):    # GPT passed all of it on, or the group only
                    for lead in ({}, self.ALL_UP, {r: "Den" for r in self.ALL_UP}):   # apart, in the group, its leader
                        self.start(House(lead=lead, playing=set(lead.values())), first="Den")
                        self.h.own = {"Den"}
                        self.assertEqual(self.play(room, said="play jazz " + said)[0], "", (said, room, lead))
                        self.assertEqual((self.h.group("Attic"), self.c.offer()), (want, self.NONE), (said, room, lead))
                        if not den:
                            self.assertNotIn("Den", self.h.playing, (said, room, lead))
                        self.quiet_log()

    def test_first_only_that_room_passed_on(self):
        rnd = {"find": "jazz", "play": "Quiet Lanterns", "resume": ""}
        for how, query in rnd.items():
            action = "play" if how == "resume" else how
            for said, why in (("", "only the Den"), ("play some jazz", "only the Den"), ("play the den tapes", "only the Den"), ("not in the den", "said no to the Den"),
                              ("don't play it in the den", "said no to the Den")):
                self.start(House(), recent="Quiet Lanterns", first="Den")
                self.assertIn(why, self.play("den", said=said, action=action, query=query)[0], (how, said))
                self.assertEqual(self.h.did(*self.HANDS, "Play", "AddURIToQueue"), [], (how, said))
                self.quiet_log()
            self.start(House(), recent="Quiet Lanterns", first="Den")
            self.assertNotIn("Not played", self.play("den", said="not too loud in the den", action=action, query=query)[0])
            for said, ok in (("yes please", True), ("yes, but not there", False)):
                self.start(House(), recent="Quiet Lanterns", first="Den")
                self.play("den", said="play some jazz", action=action, query=query)
                self.assertEqual("Not played" in self.play("den", said=said, action=action, query=query)[0], not ok, (how, said))
            self.start(House(), recent="Quiet Lanterns", first="Den")     # long after: not to that question
            self.play("den", said="play some jazz", action=action, query=query)
            self.c.sim_wait(200 * 1000)
            self.assertIn("Not played", self.play("den", said="yes", action=action, query=query)[0])

    def test_first_only_that_room_but_they_said_a_group_without_it(self):
        for said, want in (("play jazz upstairs, not in the den", self.UP), ("leave the den out and play jazz upstairs", self.UP), ("jazz everywhere but the den", sorted(self.UP + ["Cinema"]))):
            for lead in ({}, self.ALL_UP, {r: "Den" for r in self.ALL_UP}):
                self.start(House(lead=lead), first="Den")
                self.h.own = {"Den"}
                self.assertEqual(self.play("den", said=said)[0], "", (said, lead))
                self.assertEqual((self.h.group("Attic"), self.c.offer(), "Den" in self.h.playing), (want, self.NONE, False), (said, lead))

    def test_first_left_out_by_name_but_it_wont_leave_the_others_play_apart(self):
        self.start(House(lead=self.ALL_UP), first="Den")
        self.h.stuck = {"Den"}
        said, group = self.play("upstairs", said="jazz upstairs but not the den")
        self.assertEqual((said, self.h.group("Attic")), ("", sorted(r for r in ROOMS if r not in ("Den", "Cinema"))))
        self.assertEqual(group, self.h.id(self.h.lead["Attic"]) + ":7")

    def test_first_a_group_spelled_out_by_gpt_is_still_a_group(self):
        self.start(House(), first="Den")
        self.assertEqual(self.play("attic, bunk room, den, den bath and pantry", said="play jazz upstairs")[0], "")
        self.assertEqual((self.h.group("Attic"), self.c.offer()), (self.UP, self.OPEN))

    def test_first_no_list_yet_starts_no_group(self):
        self.start(House(lead=self.ALL_UP), first=None)
        for room in ("upstairs", "everywhere", "everywhere but the cinema", "work"):
            said, group = self.play(room)
            self.assertIn("doesn't have the list", said)
            self.assertIn("which rooms they mean", said)
            self.assertEqual((group, self.h.did(*self.HANDS, "Play", "Pause")), ("", []))
        self.assertEqual(self.play("den", said="in the den")[0], "")      # by its name: as before
        self.assertIn("Paused", self.ask("pause", "attic and den")[0])    # and nothing but a start is held back

    def test_first_only_that_room_in_the_group_is_asked(self):
        self.start(House(), groups="work=Den", first="Den")
        self.assertIn("only the Den", self.play("work", said="play jazz at work")[0])
        self.assertEqual(self.h.did(*self.HANDS), [])

    def test_first_the_macs_group_is_checked_too(self):
        self.start(House(lead=self.ALL_UP), first="Den")                  # the Mac took it out, and it is back
        self.assertEqual(self.play("@Attic", left="Den")[0], "")
        self.assertEqual((self.h.group("Attic"), self.h.group("Den"), self.c.offer()), (self.UP, ["Den"], self.OPEN))
        self.assertEqual(self.play("@Attic")[0], "")                      # the next request: nothing of it is left
        self.assertEqual(self.c.offer(), self.NONE)

    def started(self, **k):
        self.start(House(lead={r: "Attic" for r in self.UP}, **k), first="Den")
        self.assertEqual(self.play()[0], "")
        self.h.playing.add(self.h.lead["Attic"])

    def test_in_a_talk_only_rooms_grouped_that_way_already_are_searched_for(self):   # sonos_find_early: another group's number is no use later
        for lead, room, want in (({}, "Cinema", "Cinema"), ({"Cinema": "Attic"}, "Cinema", None), ({"Cinema": "Attic"}, "Attic and Cinema", "Attic"),
                                 ({}, "Attic and Cinema", None), ({"Cinema": "Attic", "Bunk Room": "Attic"}, "Attic and Cinema", None)):
            with self.subTest((lead, room)):
                self.start(House(lead=lead))
                self.c.talk_group.restype = ctypes.c_char_p
                self.c.sim_call(True)
                self.assertEqual(self.ask("find", room, "jazz")[0], "")
                self.assertEqual(self.c.talk_group().decode(), self.h.id(want) + ":7" if want else "")
                self.assertFalse([a for _, a, _ in self.h.calls if a[:3] not in ("Get", "Bro")])   # and nothing is changed in a talk

    # 31 Dec: a room that joins what plays comes in at the group's volume, the ring's number; it was the quietest room's, only down
    def joins(self, vol, caps=None, **k):
        self.start(House(lead={"Cinema": "Attic"}, playing=["Attic"], **k))
        self.c.pick(b"Attic")
        self.h.vol.update(vol)
        self.h.calls.clear()

    def join(self, *rooms):
        self.c.room_in.restype = ctypes.c_bool
        return [self.c.room_in(r.encode(), True) for r in rooms]

    def sets(self):
        return [(r, a["DesiredVolume"] if n == "SetVolume" else "join") for r, n, a in self.h.calls if n in ("SetVolume", "SetAVTransportURI")]

    def test_a_joining_room_takes_the_groups_volume_first(self):
        for den in (5, 20, 40):
            self.joins({"Attic": 16, "Cinema": 24, "Den": den})
            self.assertEqual(self.join("Den"), [True])
            self.assertEqual(self.sets(), ([("Den", "20")] if den != 20 else []) + [("Den", "join")])
            self.assertEqual((self.h.vol["Attic"], self.h.vol["Cinema"], self.h.vol["Den"]), (16, 24, 20))   # the others as they were
            self.assertEqual(self.h.did("SetMute", "SetGroupVolume"), [])

    def test_its_own_limit_holds(self):
        self.joins({"Attic": 80, "Cinema": 80, "Den": 5})
        self.assertEqual(self.join("Den"), [True])
        self.assertEqual(self.h.vol["Den"], 45)

    def test_several_at_once_get_what_it_was_before_the_first(self):
        self.joins({"Attic": 80, "Cinema": 10, "Den": 5, "Pantry": 60, "Bunk Room": 1})   # 45; the limit moves the average with each
        self.assertEqual(self.join("Den", "Pantry", "Bunk Room"), [True] * 3)
        self.assertEqual([self.h.vol[r] for r in ("Den", "Pantry", "Bunk Room")], [45] * 3)

    def test_a_join_that_fails_puts_its_volume_back(self):
        self.joins({"Attic": 20, "Cinema": 20, "Den": 7}, deaf=["Den"])
        self.assertEqual(self.join("Den"), [False])
        self.assertEqual(self.sets(), [("Den", "20"), ("Den", "join"), ("Den", "7")])
        self.assertEqual((self.h.vol["Den"], self.h.lead["Den"]), (7, "Den"))

    def test_a_volume_not_told_or_not_taken_is_never_louder(self):
        for own, joined in ((40, False), (7, True)):              # takes none: in only when it is quieter already
            self.joins({"Attic": 20, "Cinema": 20, "Den": own})
            self.h.deafvol = {"Den"}
            self.assertEqual((self.join("Den"), self.h.vol["Den"]), ([joined], own))
        self.joins({"Attic": 20, "Cinema": 20, "Den": 40})           # it doesn't tell its own
        self.h.no_level = {"Den"}
        self.assertEqual((self.join("Den"), self.h.lead["Den"]), ([False], "Den"))

    def test_quiet_music_leaves_the_volume(self):                  # a group put together before anything plays: as ever
        self.joins({"Attic": 20, "Cinema": 20, "Den": 40})
        self.h.playing = set()
        self.assertEqual((self.join("Den"), self.sets()), ([True], [("Den", "join")]))

    def test_first_yes_brings_it_in_at_the_groups_volume(self):
        for den, others, want in ((40, 20, 21), (12, 20, 21), (21, 20, 21), (30, 0, 1)):
            self.started()
            self.h.vol = {**{r: others for r in ROOMS}, "Pantry": others + 5, "Den": den}
            self.h.mute = {"Den"}
            self.assertIn("plays along now", self.yes())
            self.assertEqual((self.h.group("Attic"), self.h.vol["Den"], self.h.mute), (sorted(self.UP + ["Den"]), want, {"Den"}))
            acts = [(r, a) for r, a, _ in self.h.calls if a in ("SetVolume", "SetAVTransportURI")]
            self.assertEqual(acts, ([("Den", "SetVolume")] if den != want else []) + [("Den", "SetAVTransportURI")])   # its volume first
            self.assertIn("ask first: yes", self.quiet_log())

    def test_first_a_volume_that_isnt_sure_keeps_it_out(self):
        for bad in ("deafvol", "no_level"):
            for room in ("Den",):
                self.started()
                self.h.vol["Den"] = 40
                setattr(self.h, bad, {room})
                self.assertIn("couldn't be checked", self.yes())
                self.assertEqual(self.h.lead["Den"], "Den")

    def test_first_yes_when_the_music_has_stopped_does_nothing(self):
        self.started()
        self.h.playing = set()
        self.assertIn("has stopped", self.yes())
        self.assertEqual(self.h.did(*self.HANDS, "SetVolume", "Play", "Pause"), [])

    def test_first_no_and_no_answer_keep_it_out(self):
        self.started()
        self.assertIn("stays out", self.yes(False))
        self.assertIn("Nothing changed", self.yes())                      # answered once
        self.started()
        self.c.sim_wait(10 * 60 * 1000 + 1)
        self.assertIn("Nothing changed", self.yes())
        self.assertIn("ask first: no answer", self.quiet_log())
        self.started()
        self.c.next(None, b"another song")                                # another request: the last question is over
        self.assertIn("Nothing changed", self.yes())
        self.assertEqual(self.h.lead["Den"], "Den")

    def test_first_yes_while_it_starts_waits_for_the_music(self):
        self.start(House(lead=self.ALL_UP), first="Den")
        self.c.sim_call(True)                                             # in a call: nothing is touched before its end
        self.assertEqual(self.play()[0], "")
        self.assertEqual(self.h.did(*self.HANDS, "Pause"), [])
        self.c.starting(True)
        self.assertIn("as soon as the music plays", self.yes())
        self.assertEqual(self.h.calls, [])
        self.c.sim_call(False)
        self.c.starting(False)
        self.assertEqual(self.ask("find", "upstairs", "jazz")[0], "")     # after the call: still the same request
        self.assertEqual((self.h.lead["Den"], self.c.offer()), ("Den", self.YES))
        self.h.playing.add(self.h.lead["Attic"])
        self.assertIn("plays along", self.ask_include())                  # voice_try's, once it plays
        self.assertEqual(self.h.lead["Den"], self.h.lead["Attic"])

    # ---- no room said (29 Dec): the group as it is
    def test_first_no_room_and_it_plays_there_already(self):
        for lead in (self.ALL_UP, {r: "Den" for r in self.ALL_UP}):
            for action in ("find", "play"):
                self.start(House(lead=lead, playing=[lead["Attic"]]), recent="Quiet Lanterns", first="Den")
                self.c.pick(b"Attic")
                self.play("", said="play jazz", action=action, query="Quiet Lanterns" if action == "play" else "jazz")
                self.assertEqual((self.h.did("BecomeCoordinatorOfStandaloneGroup", "DelegateGroupCoordinationTo"), self.c.offer()), ([], self.NONE))
                self.assertEqual(self.h.lead["Den"], self.h.lead["Attic"])

    def test_first_no_room_and_nothing_plays(self):
        for lead in (self.ALL_UP, {r: "Den" for r in self.ALL_UP}):
            for action, query in (("find", "jazz"), ("play", "Quiet Lanterns"), ("play", "")):
                self.start(House(lead=lead), recent="Quiet Lanterns", first="Den")
                self.h.own = {"Den"}
                self.c.pick(b"Attic")
                said, _ = self.play("", said="play jazz", action=action, query=query)
                self.assertFalse(said.startswith("Not"), said)
                self.assertEqual((self.h.group("Attic"), self.h.group("Den"), self.c.offer()), (self.UP, ["Den"], self.OPEN), (lead, action))
                self.assertNotIn("Den", self.h.playing)
                self.h.playing.add(self.h.lead["Attic"])
                self.assertIn("plays along now", self.yes())

    def test_first_no_room_and_it_is_that_room_alone(self):
        for action, query in (("find", "jazz"), ("play", "Quiet Lanterns"), ("play", "")):
            self.start(House(), recent="Quiet Lanterns", first="Den")
            self.c.pick(b"Den")
            said, group = self.play("", said="play jazz", action=action, query=query)
            self.assertIn("only the Den", said)
            self.assertEqual((group, self.h.did(*self.HANDS, "Play", "AddURIToQueue")), ("", []))
        self.assertEqual(self.play("den", said="yes, the den")[0], "")

    def test_first_no_room_and_it_wont_leave_or_no_list(self):
        for stuck, first, why in (({"Den"}, "Den", "didn't confirm"), (set(), None, "doesn't have the list")):
            self.start(House(lead=self.ALL_UP), first=first)
            self.h.stuck = stuck
            self.c.pick(b"Attic")
            for action, query in (("find", "jazz"), ("play", ""))[first is not None:]:
                self.assertIn(why, self.play("", said="play", action=action, query=query)[0])
                self.assertEqual(self.h.did("Play"), [])

    def test_first_no_room_in_a_call_touches_nothing_yet(self):
        self.start(House(lead=self.ALL_UP), first="Den")
        self.c.pick(b"Attic")
        self.c.sim_call(True)
        self.assertEqual(self.play("", said="play jazz")[0], "")
        self.assertEqual((self.h.did(*self.HANDS, "Pause"), self.c.offer()), ([], self.OPEN))
        self.c.sim_call(False)
        self.ask("find", "", "jazz")
        self.assertEqual((self.h.group("Attic"), self.h.group("Den")), (self.UP, ["Den"]))

    def test_first_resume_in_one_other_room(self):   # "play" there goes on with that room's group
        for lead in (self.ALL_UP, {r: "Den" for r in self.ALL_UP}):
            self.start(House(lead=lead), first="Den")
            self.h.own = {"Den"}
            self.assertIn("Playing", self.play("pantry", said="play it in the pantry", action="play", query="")[0])
            self.assertEqual((self.h.group("Pantry"), self.h.group("Den"), self.c.offer()), (self.UP, ["Den"], self.OPEN))
            acts = [(r, a) for r, a, _ in self.h.calls if a in (*self.HANDS, "AddURIToQueue", "SetAVTransportURI", "Play")]
            hand = [("Den", "DelegateGroupCoordinationTo")] if lead["Den"] == "Den" else []      # first: the queue stays with the others
            self.assertEqual(acts, hand + [("Den", "BecomeCoordinatorOfStandaloneGroup"), (self.h.lead["Pantry"], "Play")])
            for room, said, playing in (("den", "play it in the den", []), ("pantry", "play it in the pantry", [lead["Den"]])):   # by its name; it plays already
                self.start(House(lead=lead, playing=playing), first="Den")
                self.play(room, said=said, action="play", query="")
                self.assertEqual((self.h.did(*self.HANDS), self.c.offer()), ([], self.NONE), room)
            self.start(House(lead=lead), first="Den")
            self.h.stuck = {"Den"}
            self.assertIn("Not played", self.play("pantry", said="play it in the pantry", action="play", query="")[0])
            self.assertEqual(self.h.did("Play"), [])

    def test_first_next_and_previous_in_a_quiet_group_are_a_start(self):
        for lead in (self.ALL_UP, {r: "Den" for r in self.ALL_UP}):
            for action, a in (("next", "Next"), ("previous", "Previous")):
                for room in ("", "pantry", "upstairs"):
                    self.start(House(lead=lead), first="Den")
                    self.h.own = {"Den"}
                    self.c.pick(b"Attic")
                    said, _ = self.ask(action, room)
                    self.assertRegex(said, "^(Skipped|Went back)")
                    self.assertEqual((self.h.group("Attic"), self.h.group("Den"), self.c.offer()), (self.UP, ["Den"], self.OPEN), (action, room))
                    acts = [x for _, x, _ in self.h.calls]
                    self.assertLess(max(i for i, x in enumerate(acts) if x in self.HANDS), acts.index(a))
                    self.h.playing.add(self.h.lead["Attic"])
                    self.assertIn("plays along now", self.yes())
                    self.start(House(lead=lead, playing=[lead["Den"]]), first="Den")   # it plays: only the song changes
                    self.c.pick(b"Attic")
                    self.ask(action, room)
                    self.assertEqual((self.h.did(*self.HANDS), self.h.did(a) != [], self.c.offer()), ([], True, self.NONE))
                self.start(House(lead=lead), first="Den")
                self.h.stuck = {"Den"}
                self.c.pick(b"Attic")
                self.assertIn("Not played", self.ask(action)[0])
                self.assertEqual(self.h.did(a), [])
        self.start(House(lead=self.ALL_UP), first="Den")
        self.c.sim_call(True)
        self.c.pick(b"Attic")
        self.assertIn("Include the Den too?", self.ask("next")[0])

    def test_first_the_retry_and_a_new_lead_never_bring_it_back(self):
        for wired in (set(), {"Den"}, {"Den", "Pantry"}):                 # it would be the best lead of them all
            for room in ("upstairs", ""):
                self.start(House(lead={r: "Den" for r in self.ALL_UP}), first="Den")
                self.h.wired = wired
                self.c.pick(b"Attic")
                self.assertEqual(self.play(room, said="play jazz")[0], "")
                for _ in range(3):
                    self.ask("lead")                                      # the second order's hand-over
                    self.assertEqual((self.h.group("Attic"), self.h.group("Den")), (self.UP, ["Den"]))
                    self.assertEqual(self.ask("find", room, "jazz")[0], "")   # the same request once more
                    self.assertEqual((self.h.group("Attic"), self.h.group("Den")), (self.UP, ["Den"]))
                self.yes(False)
                self.assertEqual(self.ask("find", room, "jazz")[0], "")   # and after a no
                self.assertEqual(self.h.group("Den"), ["Den"])

    def test_first_recent_with_no_room_picked(self):
        self.start(House(), first="Den")
        quiet = lambda pick, room, **k: (self.start(House(**k), first="Den"), self.c.pick(pick), self.c.recent_rooms(room, b""), self.c.recent_still())[-1]  # noqa: E731
        self.c.recent_rooms.restype = self.c.recent_still.restype = ctypes.c_bool
        self.assertTrue(quiet(b"Cinema", b"Attic", lead=self.ALL_UP))                        # quiet: it leaves
        self.assertEqual((self.h.group("Attic"), self.h.group("Den")), (self.UP, ["Den"]))
        self.assertTrue(quiet(b"Attic", b"Attic", lead=self.ALL_UP))                         # the group on screen: as it is
        self.assertEqual(self.h.lead["Den"], "Attic")
        self.assertTrue(quiet(b"Cinema", b"Attic", lead=self.ALL_UP, playing=["Attic"]))     # it plays there
        self.assertEqual(self.h.lead["Den"], "Attic")

    def ask_include(self):
        t, g = ctypes.create_string_buffer(700), ctypes.create_string_buffer(80)
        self.c.ask(b"include", b"", b"", 0, t, g)
        return t.value.decode()

    def test_first_the_question_is_asked_in_a_call(self):
        self.start(House(), recent="Quiet Lanterns", first="Den")
        self.c.sim_call(True)
        said = self.play(action="play", query="Quiet Lanterns")[0]
        self.assertIn("Include the Den too?", said)
        self.assertIn("No answer leaves it out", said)
        self.c.sim_call(False)
        self.assertNotIn("Include", self.play(action="play", query="Quiet Lanterns")[0])   # nobody is listening

    def test_first_the_second_order_never_brings_it_back(self):
        self.start(House(lead=self.ALL_UP), first="Den")
        self.play()
        self.ask("lead")
        self.assertEqual((self.h.group("Attic"), self.h.lead["Den"]), (self.UP, "Den"))

    def test_first_recent_never_brings_it_along(self):
        self.start(House(), first="Den")
        self.c.recent_room.restype = self.c.recent_group.restype = ctypes.c_char_p
        self.c.recent_rooms.restype = ctypes.c_bool
        self.c.pick(b"Pantry")
        for first, room, group, want in ((b"Den", b"Attic", b"Attic|Den|Pantry", ("Attic", "Attic|Pantry")), (b"Den", b"Den", b"", ("Pantry", "")),
                                         (None, b"Den", b"Den|Attic", ("Pantry", "")), (b"", b"Den", b"Den|Attic", ("Den", "Den|Attic"))):
            self.c.first(first)
            self.assertTrue(self.c.recent_rooms(room, group))
            self.assertEqual((self.c.recent_room().decode(), self.c.recent_group().decode()), want)

    def test_silent_speakers_say_so(self):
        self.start(House())
        self.h.off = set(ROOMS)
        self.assertIn("didn't answer", self.ask("find", "upstairs", "jazz")[0])


class InTheBuild(unittest.TestCase):
    def test_wired(self):
        read = lambda f: (FW / f).read_text()  # noqa: E731
        m, t = read("music.c"), read("live_tools.c")
        self.assertIn('"sonos_rooms_logic.c"', read("CMakeLists.txt"))
        self.assertIn('"%c%s%s", SR_AS_GROUPED, take ? SR_TAKE : "", room)', t[t.index("void live_tools_find("):t.index("static void tell_mac(")])
        self.assertIn("groups_take(lj);", m)
        self.assertIn("ask_first_take(lj);", m)                           # rooms to ask about first
        self.assertEqual(m.count("recent_uri_rooms("), 3)
        self.assertEqual(m.count("recent_quiet("), 3)
        self.assertEqual(m.count("!here_rooms("), 2)
        self.assertIn("bool s_first_read, s_first_known;", m)
        self.assertIn("voice_ask(\"include\"", m[m.index("static const char *voice_try("):m.index("// ---- asked for in a call, now that it is over")])
        self.assertIn("if (!leave_first(out, n)) return false;", m[m.index("static bool want_form("):][:300])
        self.assertIn("music_ask_first(a.mac ? a.args : NULL, a.mac ? NULL : said);", t)
        self.assertIn("lt_yes(words)", t)
        self.assertIn('live_tools_include(', read("live.c"))
        self.assertIn('"include', read("live_tools_logic.h"))
        self.assertIn('"ask_first"', (ROOT / "companion/puffs_bridge.py").read_text())
        self.assertIn("if (r == FIND_IN_CALL) { voice_wait(in, query, text, n); if (silent) strlcat(text, SILENT_LATER, n); return \"\"; }", m)
        self.assertIn("if (live_busy() || !*group) return FIND_IN_CALL;", read("sonos_find.c"))
        self.assertIn("everywhere but the Den", read("live_tools_logic.h"))
        self.assertIn('"groups"', (ROOT / "companion/puffs_bridge.py").read_text())
        form = read("sonos_direct.c")
        self.assertIn("{ found_host(ip); found++; }", form)               # the search puts them first
        self.assertIn("SEARCH_GAP_MS", form)
        self.assertIn("while (now_ms() < end && live_state() != LIVE_CONNECTING)", form)   # one under way stops for a talk
        form = form[form.index("sd_form_t sd_form("):form.index("bool sd_pause_rooms(")]
        self.assertNotIn("Volume", form)                                  # (sd_lead_better too)
        self.assertIn("sd_lead_better(const char *leader)", form)
        self.assertIn('voice_ask_at("lead"', m[m.index("static const char *order_watch("):m.index("sonos_find_if(query, group, FIND_MS")])


if __name__ == "__main__":
    unittest.main()
