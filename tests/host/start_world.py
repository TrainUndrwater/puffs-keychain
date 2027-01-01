"""A made-up home for test_start_sure.py and tools/harness: speakers that are slow, lose answers, join late or never answer, Wi-Fi
that goes away in the middle, and Sonos' search. Nothing here goes anywhere: the speakers are this file."""
import ctypes
import html
import os
import pickle
import pathlib
import random
import re
import subprocess
import sys
import traceback

HERE = pathlib.Path(__file__).resolve().parent
SIM = HERE / "speakers_sim"
ROOMS = ["Attic", "Bunk Room", "Cinema", "Den", "Loft", "Pantry"]   # the Den is asked about first
GROUPS = "upstairs!Cinema"
ASK = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.POINTER(ctypes.c_char), ctypes.c_int)
CLOUD = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_int, ctypes.c_char_p)
HELD = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_char_p, ctypes.c_int, ctypes.c_int)
TOLD = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_char_p, ctypes.POINTER(ctypes.c_char), ctypes.POINTER(ctypes.c_char))


GO_ON = r"""
int go_on(void)                                         // "play", said with no music named; then what music_later_tick would do
{
    music_on_t on = music_ask_go_on();
    if (on == MUSIC_ON_AGAIN && s_waits) { s_waits = false; atomic_store(&s_later_busy, true); later_task(NULL); }
    return on;
}
void had(bool on) { snprintf(s_d->now.state, sizeof(s_d->now.state), "%s", on ? "playing" : "stopped"); }
void paused(void) { music_later_cancel(); }
#undef FAILED_KEPT_MS
"""


def build(fw: pathlib.Path, d: pathlib.Path, silent=False) -> pathlib.Path:
    """The real sonos_direct.c and music.c (from the voice part to later_task) of the firmware in fw, as a library in d."""
    d.mkdir(parents=True, exist_ok=True)
    for h in ("esp_http_client esp_heap_caps esp_timer esp_log esp_attr cJSON storage live bigbuf psram_top use_log sdkconfig "
              "freertos/FreeRTOS freertos/task").split():
        (d / h).parent.mkdir(exist_ok=True)
        (d / f"{h}.h").write_text('#include "shim.h"\n')
    sd = (fw / "sonos_direct.c").read_text()
    i = sd.index("static void ssdp(void)\n{")
    sd = sd[:i] + "static void ssdp(void)\n{\n" + sd[sd.index("\n}\n", i) + 1:]
    (d / "sonos_direct.c").write_text("extern int sim_port;\n" + sd.replace("htons(1400)", "htons(sim_port)"))
    m = (fw / "music.c").read_text()
    cut = lambda a, b: m[m.index(a):m.index(b, m.index(a))]  # noqa: E731
    kept = cut("#define GROUPS_PATH", "static void groups_take(") + cut("#define ASK_FIRST_PATH", "static void ask_first_take(")
    kept += "static void here_room(char *o, size_t n) { snprintf(o, n, \"%s\", sd_room()); }\n" + cut("static bool recent_uri_rooms(", "// the newest Recent entry's id")
    head = '#include "shim.h"\nstatic int s_waits_n; static bool job_waits(void) { return s_waits_n; } void waits(int n) { s_waits_n = n; }\n' + ("#define JOINS 1\n" if "sd_join_step" in sd else "") + ("#define FIRST_ROOM 1\n" if "sd_first_back" in sd else "")
    (d / "voice.c").write_text(head + '#include "music_part.h"\n#include "start_part.h"\n' + kept + cut("#define VOICE_WAIT_MS", "// ---- its card (music_ask_card.c)") + ("typedef enum { MUSIC_ON_NONE, MUSIC_ON_GOING, MUSIC_ON_AGAIN } music_on_t;\n" + cut("#define FAILED_KEPT_MS", "#else") + GO_ON if "s_careful" in m else "") + r"""
#endif
void setup(ask_later_t f) { s_cloud = f; s_mu = 1; s_voice_done = 2; s_voice_one = 3; s_d->nrec = 0; }
void groups(const char *g) { s_groups_read = true; snprintf(s_groups, sizeof(s_groups), "%s", g); }
void first(const char *l) { s_first_read = true; s_first_known = true; snprintf(s_first, sizeof(s_first), "%s", l); }
void knows(const char *ip) { sd_learn(&ip, 1); }
bool look(void) { return sd_refresh(false); }
void words(const char *said) { offer_new(said); }
void says(const char *said) { offer_new(said); take_new(); }   // as music_voice does for other music
int start(const char *room, const char *query)          // the call is over: how the request ended (music_ask_t)
{
    music_ask_t st;
    snprintf(s_later_room, sizeof(s_later_room), "%s", room);
    snprintf(s_later_query, sizeof(s_later_query), "%s", query);
    ask_new();
    later_task(NULL);
    music_ask_status(&st);
    return st;
}
static void wish_turn(void)
{
    int64_t due = atomic_load(&s_wish_due);
    if (due && now_ms() >= due && !live_busy()) { atomic_store(&s_wish_due, 0); wish_look(); }
}
void tells(told_t f) { s_told = f; s_wish_turn = wish_turn; }
void recents(const char *l)                              // "title=uri|title=uri", the newest first
{
    s_d->nrec = 0;
    memset(s_rec_uri, 0, sizeof(s_rec_uri));
    for (; *l && s_d->nrec < MAX_REC; l += *l == '|') {
        int i = s_d->nrec++, t = (int)strcspn(l, "="), u = (int)strcspn(l + t + 1, "|");
        snprintf(s_d->rec[i].id, sizeof(s_d->rec[i].id), "r%d", i + 1);
        snprintf(s_d->rec[i].title, sizeof(s_d->rec[i].title), "%.*s", t, l);
        snprintf(s_rec_uri[i], sizeof(s_rec_uri[i]), "%.*s", u, l + t + 1);
        l += t + 1 + u;
    }
}
int known(const char *q) { wi_one_t e[WI_EACH]; return wi_known(&s_wi, sf_name(q, strlen(q)), e); }
#ifdef FIRST_ROOM
void start_on(const char *r) { sd_start_on(r); }
void press_play(void) { s_in_worker = true; sd_join_stop(); sd_first_new(); first_quiet(); if (sd_act("play", NULL)) sd_first_plays(NULL); s_in_worker = false; s_step_at = 1; }   // the worker's J_ACT
int tap(const char *id)                                  // a Recent card: tap_play, then its watching task
{
    static char buf[32 * 1024];
    s_makes = pdPASS;
    s_in_worker = true;
    tap_play(id, atomic_load(&s_asked), buf);
    s_in_worker = false;
    s_step_at = 1;
    if (s_tap_on) tap_task(NULL);
    return s_play_res;
}
#endif
int asks_for(const char *room, const char *q) { return start(room, q); }
int in_talk(const char *room, const char *q, char *text, int n) { snprintf(text, n, "%s", ""); voice_any(room, q, text, n); return s_waits; }
int plain_play(const char *room, char *text, int n) { return voice_ask("play", room, "", 0, text, n); }   // no music named: what is loaded there goes on
int press(const char *room) { char t[200]; return voice_ask("louder", room, "", 0, t, sizeof(t)); }
void on(int ms) { pass(ms); }                             // life goes on, the worker too
int orders(void) { return s_orders; }
int searches(void) { return s_searches; }
void other(void) { atomic_fetch_add(&s_asked, 1); }
#ifdef JOINS
void newer(void) { atomic_fetch_add(&s_asked, 1); s_go.asks = atomic_load(&s_asked); s_go.by = (void *)2; }   // a second request, from another task, has taken over
#endif
const char *card(void) { return atomic_load(&s_ask_why); }
""".replace("ask_later_t", "cloud_t"))
    if silent:                                      # the silent test too, with its card and its Mac (test_silent.py)
        for h in ("sync", "watch", "wallclock"):
            (d / f"{h}.h").write_text('#include "test_part.h"\n')
        (d / "silent.c").write_text('#define SONOS_TEST_SIM 1\n#include "test_part.h"\n' + (fw / "sonos_test.c").read_text())
    so = d / "start.so"
    subprocess.run(["cc", "-shared", "-fPIC", "-g", "-O1", "-fsanitize=undefined", "-fno-sanitize-recover=all", "-Wall", "-Werror", "-Wno-unused",
                    "-Wno-format-truncation", "-Wno-unknown-warning-option", "-I", str(d), "-I", str(SIM), "-I", str(fw), "-o", str(so), *([str(d / "silent.c")] if silent else []),
                    str(d / "sonos_direct.c"), str(d / "voice.c"), str(SIM / "sim.c"), *(str(fw / f"{f}.c") for f in
                    "sonos_parse sonos_rooms_logic sonos_find_logic wishes_logic recents_logic music_logic music_ask_logic music_log".split()), "-lm"], check=True)
    return so


class World:
    """One home and one request. Times are ms from the end of the call."""

    def __init__(self, rng: random.Random, want=("Attic", "Bunk Room", "Loft", "Pantry"), lead=None, playing=(), wired=("Loft",)):
        self.r, self.want, self.wired = rng, set(want), set(wired)
        self.lead = {**{r: r for r in ROOMS}, **(lead or {})}
        self.q = {r: {"state": "STOPPED", "songs": 29, "upd": 5, "new": False, "uri": f"x-rincon-queue:{self.id(r)}#0"} for r in ROOMS}
        for p in playing:
            self.q[p]["state"] = "PLAYING"
        self.num = {r: 7 for r in ROOMS}
        self.renumber = rng.random() < .5           # a group's number changes as rooms join (nobody promises that it stays)
        self.late = lambda room, action: rng.randint(30, 150)
        self.lose = lambda room, action: False
        self.lag = {r: rng.choice([0, 100, 200, 400]) for r in ROOMS}   # till a speaker tells of a new grouping
        self.finds = []                             # what Sonos' search finds, one after the other: (name, link)
        self.adds = []                              # list by list, sent straight to a speaker: "", "no" (refused), "mute" (no answer, never in), "late" (no answer, in after 12 s)
        self.off, self.down = set(), []             # never answers; [from, to) without Wi-Fi
        self.join_ms, self.join_no = {}, {}         # joins that long after the yes; says no that many times first
        self.stuck, self.own = set(), set()         # never leaves its group; goes on with its own old queue once out
        self.search, self.start = (4000, 5300), (1400, 2900)
        self.stopped = self.nothing = 0.0           # how often the music goes in and stands still; or never goes in
        self.down_at_order = 0                      # Wi-Fi goes for that long just as the order goes out
        self.todo, self.hist, self.calls, self.frozen = [], [], [], []
        self.plays_at = self.all_at = self.den_at = self.sent_at = None
        self.first_new = None
        self.den_was = self.sounds("Den")
        self.t0 = 0

    libs: dict = {}

    def id(self, r): return "RINCON_" + r.replace(" ", "").upper()
    def of(self, u): return next(r for r in ROOMS if self.id(r) == u)
    def ip(self, r): return f"10.7.7.{ROOMS.index(r) + 10}"
    def gid(self, c): return f"{self.id(c)}:{self.num[c]}"
    def sounds(self, r): return self.q[self.lead[r]]["state"] == "PLAYING"
    def now(self): return self.c.sim_now() - self.t0
    def up(self, t): return not any(a <= t < b for a, b in self.down)

    def note(self, t):                              # after every change: what can be heard, and by whom
        self.hist.append((t, dict(self.lead), dict(self.num)))
        if self.alone:
            r = self.alone
            if self.lead[r] != r or self.q[r]["state"] != "PLAYING":
                self.heard = None
            elif r not in self.since or self.q[r]["upd"] != self.began:   # it begins now, or something new does
                self.began = self.q[r]["upd"]
                self.heard = t if sum(c == r for c in self.lead.values()) == 1 else None
        self.since = {c: self.since.get(c, t) for c in ROOMS if self.lead[c] == c and self.q[c]["state"] == "PLAYING"}
        heads = [c for c in ROOMS if self.lead[c] == c and self.q[c]["state"] == "PLAYING" and self.q[c]["new"]]
        if heads and self.plays_at is None and any(self.lead[w] in heads for w in self.want):
            self.plays_at = t
        if heads and self.all_at is None and all(self.lead[w] in heads for w in self.want - self.off):
            self.all_at = t
        if self.sounds("Den") and not self.den_was and self.den_at is None:
            self.den_at = t
        self.den_was = self.den_was and self.sounds("Den")

    def catch_up(self):
        t = self.now()
        while getattr(self, "meanwhile", None) and self.meanwhile[0][0] <= t:
            self.meanwhile.pop(0)[1](self.c)
        for at, f in sorted((x for x in self.todo if x[0] <= t), key=lambda x: x[0]):
            self.todo.remove((at, f))
            f()
            self.note(at)

    def view(self, r):                              # the grouping as this speaker tells it now
        t = self.now() - self.lag[r]
        return next((h for h in reversed(self.hist) if h[0] <= t), self.hist[0])[1:]

    def leave_behind(self, r):                      # its group goes on without it
        rest = [x for x in ROOMS if self.lead[x] == r and x != r]
        if not rest:
            return
        for x in rest:
            self.lead[x] = rest[0]
        self.q[rest[0]], self.q[r] = dict(self.q[r]), {**self.q[r], "state": "STOPPED"}
        self.num[rest[0]] = self.num[r] + 1

    def join(self, r, to):
        if self.lead[r] == r:
            self.leave_behind(r)
        self.lead[r] = self.lead.get(to, to)
        self.q[r]["state"] = "STOPPED"
        if self.renumber:
            self.num[self.lead[r]] += 1

    def ask(self, url, action, body, out, cap):
        self.catch_up()
        t = self.now()
        ip = re.match(r"http://([\d.]+):1400/", url.decode())[1]
        r = next((x for x in ROOMS if self.ip(x) == ip), None)
        a, args = action.decode(), dict(re.findall(r"<(\w+)>([^<]*)</\1>", body.decode()))
        self.calls.append((t, r, a))
        assert self.vol or a != "SetVolume", "a volume was touched"
        assert a not in ("SetMute", "SetGroupVolume", "SetRelativeGroupVolume", "SetGroupMute"), "a volume was touched"
        late = ctypes.c_int.in_dll(self.c, "sim_late")
        late.value = self.late(r, a)
        if any(x == r and a <= t < b for x, a, b in self.frozen):
            return -1
        if r in self.off or not self.up(t) or not self.up(t + min(late.value, 400)):
            return -1
        lost = self.lose(r, a)
        if lost and self.r.random() < .5:           # the question was lost; else only its answer
            return -1
        x = self.does(r, a, args)
        if x is None:
            return -2
        if x == "lost":
            return -1
        self.note(t)
        if lost:
            return -1
        raw = "".join(f"<{k}>{v}</{k}>" for k, v in x.items()).encode() or b"<ok/>"
        ctypes.memmove(out, raw, len(raw))
        return len(raw)

    def does(self, r, a, args):
        q = self.q[self.lead[r]]
        if a == "GetZoneGroupState":
            lead, num = self.view(r)
            xml = "".join(f'<ZoneGroup Coordinator="{self.id(c)}" ID="{self.id(c)}:{num[c]}">' + "".join(
                f'<ZoneGroupMember UUID="{self.id(x)}" Location="http://{self.ip(x)}:1400/xml/device_description.xml" ZoneName="{x}" '
                f'WirelessMode="{int(x not in self.wired)}" EthLink="{int(x in self.wired)}"/>' for x in ROOMS if lead[x] == c) + "</ZoneGroup>"
                for c in dict.fromkeys(lead.values()))
            return {"ZoneGroupState": html.escape(f"<ZoneGroupState><ZoneGroups>{xml}</ZoneGroups></ZoneGroupState>")}
        if a == "GetTransportInfo":
            state = q["state"] if self.lead[r] == r or q["state"] == "TRANSITIONING" or not self.members_play else "PLAYING"
            return {"CurrentTransportState": state, "CurrentTransportStatus": q.get("status", "OK")}
        if a == "GetTransportSettings":
            return {"PlayMode": "NORMAL"}
        if a == "GetZoneInfo":
            return {"SerialNumber": "x"}
        if a == "GetPositionInfo":
            at = 10 + (int((self.now() - self.since.get(self.lead[r], 0)) / 1000) if self.first and q["state"] == "PLAYING" else 0)
            return {"TrackURI": "x-sonos-http:song.mp4", "Track": "1", "RelTime": f"0:{at // 60:02}:{at % 60:02}"}
        if a == "GetMediaInfo":
            return {"CurrentURI": q["uri"] if self.lead[r] == r else "x-rincon:" + self.id(self.lead[r])}
        if a in ("GetVolume", "GetGroupVolume"):
            of = [r] if a == "GetVolume" else [x for x in ROOMS if self.lead[x] == r]
            return {"CurrentVolume": str(round(sum(self.vol.get(x, 20) for x in of) / len(of)))}
        if a == "SetVolume":
            self.vol[r] = int(args["DesiredVolume"])
            self.turned.append((self.now(), r, self.vol[r], self.lead[r]))
            return {}
        if a == "GetMute":
            return {"CurrentMute": "0"}
        if a == "Browse":
            return {"NumberReturned": "1", "TotalMatches": str(self.q[r]["songs"]), "UpdateID": str(self.q[r]["upd"])}
        if a == "SetAVTransportURI" and args["CurrentURI"].startswith("x-rincon:"):
            to = self.of(args["CurrentURI"][9:])
            if self.join_no.get(r, 0) > 0:
                self.join_no[r] -= 1
                return None
            if self.join_ms.get(r):
                self.todo.append((self.now() + self.join_ms[r], lambda: self.join(r, to)))
            elif self.lead[r] != to:
                self.join(r, to)
            return {}
        if a == "DelegateGroupCoordinationTo":
            to = self.of(args["NewCoordinator"])
            if self.lead[r] != r or self.lead[to] != r or r in self.stuck:
                return None
            for x in ROOMS:
                if self.lead[x] == r:
                    self.lead[x] = to
            self.q[to], self.q[r] = dict(self.q[r]), {**self.q[r], "state": "STOPPED"}
            self.num[to] = self.num[r] + 1
            return {}
        if a == "BecomeCoordinatorOfStandaloneGroup":
            if r in self.stuck:
                return None
            played = self.sounds(r)
            if self.lead[r] == r:
                self.leave_behind(r)
            elif self.renumber:
                self.num[self.lead[r]] += 1
            if self.lead[r] != r:
                self.lead[r] = r
                self.q[r]["state"] = "PLAYING" if r in self.own and played else "STOPPED"
            return {}
        if a in ("Pause", "Stop"):
            if self.lead[r] != r or q["state"] != "PLAYING":
                return None
            q["state"] = "PAUSED_PLAYBACK" if a == "Pause" else "STOPPED"
            return {}
        if a == "Play":
            if self.lead[r] != r or not q["songs"]:
                return None
            q["state"] = "PLAYING"
            return {}
        if a == "AddURIToQueue":                    # a list from Recent, straight to its leader
            how = self.adds.pop(0) if self.adds else ""
            if self.lead[r] != r or how == "no":
                return None
            self.calls.append((self.now(), r, "SENT"))
            songs, told = q["songs"], next(((n, u) for n, u in self.recent if u == html.unescape(args["EnqueuedURI"])), None)

            def goes_in():
                q.update(songs=q["songs"] + 21, upd=q["upd"] + 1, list=told)
            if how == "":
                goes_in()
                return {"FirstTrackNumberEnqueued": str(songs + 1)}
            if how == "late":
                self.todo.append((self.now() + 12000, goes_in))
            return "lost"
        if a == "RemoveTrackRangeFromQueue":
            q.update(songs=q["songs"] - int(args["NumberOfTracks"]), upd=q["upd"] + 1)
            return {}
        if a == "SetAVTransportURI" and args["CurrentURI"].startswith("x-rincon-queue:"):
            q.update(uri=args["CurrentURI"], state="STOPPED", new=True, told=q.get("list"))
            return {}
        if a == "Seek":
            return {}
        raise AssertionError(a)

    recent = ()                                     # (name, link), the newest first

    def held(self, lead, i, since):                 # a question that stays open: 1 answered by now, 0 not yet, -1 no connection
        self.catch_up()
        r, t, since = self.of(lead.decode()), self.now(), since + 100000 - self.t0
        q = self.__dict__.setdefault("opened", {})
        ms, gone = q.setdefault((i, since), (self.late(r, "open"), self.lose(r, "open")))
        if r in self.off or not self.up(since):
            return -1 if t - since > 2000 else 0
        busy = [b for x, a, b in self.frozen if x == r and a <= since + ms and since < b]
        if gone or any(a < t and b > since for a, b in self.down):
            return 0
        return int(t >= max([since + ms, *busy]))

    def told(self, lead, uri, title):
        r = self.of(lead.decode())
        n, u = self.q[self.lead[r]].get("told") or ("", "")
        ctypes.memmove(uri, u.encode() + b"\0", len(u) + 1)
        ctypes.memmove(title, n.encode() + b"\0", len(n) + 1)
        return int(bool(u))

    first, since = "", {}                           # the room music starts on by itself (the setting), and since when each leader plays
    alone, heard, began = "", None, None            # a speaker (31 Dec) that is heard only while it leads what it began with nobody else in its group; since when
    how = None                                      # how it is asked for, if not by voice after a call: how(c)
    vol, turned, limits = {}, (), ""                # each room's, when a test looks at them: only then may one be set
    plain = False                                   # "play", no music named
    members_play = True                             # as the real ones (30 Dec): a group's members say PLAYING also while their leader is paused
    loads = ()                                      # order by order: ms in which the leader, told to play, says nothing
    station = None                                  # Sonos starts this station, no playlist

    def cloud(self, kind, group):
        self.catch_up()
        t, g = self.now(), group.decode()
        if kind == 0:
            ms = self.r.randint(*self.search)
            gone = next((a for a, b in self.down if a < t + ms and b > t), None)
            return ms if gone is None else -int(max(gone - t, 0) + 8000)
        if self.down_at_order:
            half = self.r.random() < .5             # the order got out before the Wi-Fi went, or it didn't
            self.down.append((t, t + self.down_at_order))
            self.down_at_order = 0
            if not half:
                return 4000 * 4 + 3
        elif not self.up(t):
            return 4000 * 4 + 3
        ms = self.r.randint(*self.start)
        head = next((c for c in ROOMS if self.lead[c] == c and self.gid(c) == g), None)
        if head is None:
            return 900 * 4 + 2
        self.sent_at = self.sent_at or t
        self.calls.append((t, head, "SENT"))
        p = self.r.random()
        found = self.finds.pop(0) if self.finds else None

        def goes_in():
            c = self.lead[head]
            if self.station:                        # its address is loaded, the queue stays as it was
                self.q[c].update(uri=self.station, new=True, state="PLAYING" if p >= self.nothing + self.stopped else "STOPPED")
                return
            self.q[c].update(told=found, songs=50, upd=self.q[c]["upd"] + 3, new=True, state="STOPPED" if p < self.nothing + self.stopped else "PLAYING")
        quiet = self.loads.pop(0) if self.loads else 0
        if quiet:                                   # as the real ones: it answers nothing till that is over (17 s and more)
            self.frozen.append((head, t + ms, t + ms + quiet))
        if p >= self.nothing:
            self.todo.append((t + ms + quiet, goes_in))
        return ms * 4 + (0 if self.up(t + ms) else 1)

    def run(self, so: pathlib.Path, room="upstairs", said="", rest=95000, meanwhile=None, after=None):
        """Plays it through in a process of its own, forked from one that loaded the firmware and never ran it: fresh memory."""
        lib = World.libs.get(so) or World.libs.setdefault(so, ctypes.CDLL(str(so)))
        rd, wr = os.pipe()
        sys.stdout.flush()
        pid = os.fork()
        if not pid:
            try:
                os.close(rd)
                try:
                    self.play(lib, room, said, rest, meanwhile)
                    self.went = after(self, lib) if after else None
                    if after:
                        self.log, self.orders = lib.sim_log().decode(), lib.orders()
                    out = {k: getattr(self, k) for k in "plays_at all_at den_at sent_at end ended log orders searches calls hist lead off den_joined went frozen vol turned q heard".split()}
                except BaseException:              # noqa: BLE001
                    out = {"error": traceback.format_exc()}
                with os.fdopen(wr, "wb") as f:
                    pickle.dump(out, f)
            finally:
                os._exit(0)
        os.close(wr)
        with os.fdopen(rd, "rb") as f:
            raw = f.read()
        os.waitpid(pid, 0)
        out = pickle.loads(raw) if raw else {"error": "the firmware's code crashed"}
        if "error" in out:
            raise AssertionError(out["error"])
        self.__dict__.update(out)
        return self

    def play(self, c, room, said, rest, meanwhile):
        self.c = c
        c.sim_now.restype = ctypes.c_int64
        c.sim_log.restype = c.card.restype = ctypes.c_char_p
        self.cb, self.cl = ASK(self.guard(self.ask)), CLOUD(self.guard(self.cloud))
        self.error = None
        self.tl = TOLD(self.guard(self.told))
        c.tells(self.tl)
        self.hl = HELD(self.guard(self.held))
        c.hears(self.hl)
        self.t0 = c.sim_now()
        self.hist = [(-10 ** 9, dict(self.lead), dict(self.num))]
        c.sim_on(self.cb)
        c.setup(self.cl)
        c.recents("|".join(f"{n}={u}" for n, u in self.recent).encode())
        c.groups(GROUPS.encode())
        c.first(b"Den")
        for r in ROOMS:
            c.knows(self.ip(r).encode())
        keep = self.late, self.lose, self.down, self.off
        self.late, self.lose, self.down, self.off = (lambda r, a: 30), (lambda r, a: False), [], set()
        c.look()                                    # the rooms are known from before
        self.late, self.lose, self.down, self.off = keep
        self.calls.clear()
        self.t0 = c.sim_now()
        c.words(said.encode())
        if hasattr(self, "before"):
            c.had(self.before)                      # what Music last heard: it plays, or not
        self.meanwhile = sorted(meanwhile or [], key=lambda x: x[0])   # [(ms, what)]: what(c) then, from whoever looks next
        c.sp_caps_set(self.limits.encode())
        if self.first:
            c.start_on(self.first.encode())
        if self.how:
            self.end = self.how(c)
        elif self.plain:
            said = ctypes.create_string_buffer(600)
            c.plain_play(room.encode(), said, 600)
            self.end = said.value.decode()
        else:
            self.end = c.start(room.encode(), b"quiet piano")
        self.ended = self.now()
        c.on(rest)                                  # rooms that join later, and anything that comes late
        self.catch_up()
        self.log = c.sim_log().decode()
        self.orders, self.searches = c.orders(), c.searches()
        self.den_joined = any(a == "SetAVTransportURI" and r == "Den" for _, r, a in self.calls)
        if self.error:
            raise self.error

    def late_rooms(self):
        return [r for r in ROOMS if r in self.want - self.off and self.lead[r] != self.lead[next(iter(self.want - self.off))]]

    def guard(self, f):
        def g(*a):
            try:
                return f(*a)
            except BaseException as e:              # noqa: BLE001 (ctypes would swallow it)
                self.error = self.error or e
                return -1
        return g


PLACES = {   # where the ask-first room is as the request comes
    "apart": {}, "with one of them": {"Den": "Attic"}, "leads one of them": {"Attic": "Den"}, "with all of them": {r: "Pantry" for r in ("Attic", "Bunk Room", "Den", "Loft")},
    "leads all of them": {r: "Den" for r in ("Attic", "Bunk Room", "Loft", "Pantry")}, "with the wired one": {"Den": "Loft"}, "leads the wired one": {"Loft": "Den"},
    "with the Cinema": {"Den": "Cinema"}, "everything is one group": {r: "Cinema" for r in ROOMS}, "leads everything": {r: "Den" for r in ROOMS}}


def world(kind: str, seed: int) -> World:
    r = random.Random(f"{kind}/{seed}")
    lead = r.choice(list(PLACES.values()))
    playing = [r.choice([c for c in ROOMS if lead.get(c, c) == c])] if r.random() < .25 else []
    w = World(r, lead=lead, playing=playing)
    w.stopped, w.nothing = .04, .03
    if kind == "all is well":
        pass
    elif kind == "slow answers, 0.1 to 5 s":
        base = {x: r.choice([100, 200, 500, 1000, 1800, 2400, 3500, 5000]) for x in ROOMS}
        w.late = lambda room, a: int(base[room] * r.uniform(.6, 1.1))
    elif kind == "lost answers":
        w.lose = lambda room, a: r.random() < .2
    elif kind == "a room never answers":
        w.off = {r.choice(sorted(w.want))}
    elif kind == "rooms join late":
        for x in w.want:
            w.join_ms[x], w.join_no[x] = r.choice([0, 1000, 3000, 8000]), r.choice([0, 0, 1, 2])
        w.lag = {x: r.choice([500, 1500, 3000, 6000]) for x in ROOMS}
    elif kind == "weak Wi-Fi":
        w.late, w.lose = (lambda room, a: int(r.lognormvariate(6.0, 1.0))), (lambda room, a: r.random() < .22)
    elif kind == "Wi-Fi switches while grouping":
        a = r.randint(100, 2500)
        w.down = [(a, a + r.randint(3000, 7000))]
    elif kind == "Wi-Fi switches as the order goes out":
        w.down_at_order = r.randint(3000, 7000)
    elif kind == "this morning":                    # 30 Dec: one speaker without an answer, weak Wi-Fi, gone for 4 s at 19 s
        dumb = r.choice([x for x in sorted(w.want) if x != "Loft"])
        w.late = lambda room, a: int(r.lognormvariate(5.6, .7))
        w.lose = lambda room, a: (room == dumb and w.now() < 12000) or r.random() < .08
        w.down = [(19000, 23000)]
    else:
        raise ValueError(kind)
    return w


KINDS = ["all is well", "slow answers, 0.1 to 5 s", "lost answers", "a room never answers", "rooms join late", "weak Wi-Fi",
         "Wi-Fi switches while grouping", "Wi-Fi switches as the order goes out", "this morning"]
