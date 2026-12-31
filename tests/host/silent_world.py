"""A made-up home for the silent test (test_silent.py): start_world's, with mutes, volumes, queues, Sonos playlists, alarms and a TV,
and the Mac's real Keeper beside it. It writes down every moment in which somebody could have heard something."""
import ctypes
import html
import json
import os
import pathlib
import pickle
import random
import re
import sys
import traceback

import start_world as W

sys.path.insert(0, str(W.HERE.parents[1] / "companion"))
import puffs_sonos as ps  # noqa: E402
import puffs_sonos_test as pt  # noqa: E402

ROOMS = W.ROOMS
POST = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_char_p, ctypes.POINTER(ctypes.c_char), ctypes.c_int, ctypes.c_int)
MIDNIGHT = 1798588800         # in UTC, as test_silent.py sets the clock
NEW = [f"x-sonos-http:quiet{i}.mp4" for i in range(50)]
REQ = [f"x-sonos-http:asked{i}.mp4" for i in range(30)]   # what a person's own request on Puffs brings
STATION = "x-sonosapi-radio:quiet"
UP = "Attic|Bunk Room|Den|Loft|Pantry"


class Died(Exception):
    pass


class Home(W.World):
    def __init__(self, seed=0, lead=None, names=UP, rooms="upstairs and the den", said="play it upstairs with the den", kind=None):
        super().__init__(random.Random(seed), want=names.split("|"), lead=lead)
        self.names, self.rooms, self.said = names, rooms, said
        self.t_off = 0                              # the home's clock when this start of Puffs began
        self.mute = {r: 0 for r in ROOMS}
        self.vol = {r: 12 + 5 * i for i, r in enumerate(ROOMS)}
        for i, r in enumerate(ROOMS):
            self.q[r].update(items=[f"x-sonos-http:{r.split()[0]}{k}.mp4" for k in range(5 + i)], songs=5 + i, track=2 + i % 3, pos=30 + i, mode="NORMAL", meta="",
                             state="PAUSED_PLAYBACK", at=None)
        self.lists, self.next_list = {"SQ:3": ("Dinner", ["x-sonos-http:a.mp4"])}, 7
        self.alarms, self.tv, self.no_tv_answer = [], {}, False
        self.lift_on_join = self.no_mute = False
        self.late_out = []
        self.lost = []                              # a person's music that the test stopped, and how long it had been on
        self.old_heard, self.old_on = [], []
        self.audible, self.last_note = [], None     # [(from, to, rooms)] while the test's music could be heard
        self.bad, self.muted_ever = [], set()
        self.first_mute, self.silent_theirs, self.theirs_ms = None, [], {}
        self.step = self.die_at = None              # Puffs loses power at its so many-th command
        self.mac_on, self.mac_keeps = True, True
        self.puffs_gone = False
        self.saved_hour = 14
        self.notices, self.maclog, self.lib_n = [], [], 0
        self.keep_state = None
        self.speaks = {}                            # a person's: (after ms) things
        self.person = []
        self.new_at = None
        self.gone = {}                              # room: (from, to) without power on the network
        self.live = False
        self.began, self.why = None, ""
        self.die_file = None
        self.logs = ""
        self.todo2 = []
        self.c = None

    PLAIN = ("loads takes old_heard old_on late_play freeze names rooms said t_off mute vol lead num q lists next_list alarms tv lift_on_join no_mute audible last_note bad muted_ever mac_on mac_keeps notices maclog "
             "late_out lag stuck own off down join_ms join_no calls renumber wired gone new_at hist plays_at all_at den_at den_was sent_at first_new keep_state puffs_gone logs todo2 person live orders began why lost first_mute silent_theirs theirs_ms last_unmute moved asked_at pressed played_then request_result request_text no_save no_delete tv alarms station names_known clock_known").split()

    def now(self): return self.c.sim_now() - self.t0 + self.t_off if self.c else self.t_off

    # ---- what can be heard
    def note(self, t):
        super().note(t)
        for r in ROOMS:                             # new music in a queue: its songs
            q = self.q[r]
            if q.get("new") and q["items"] is not NEW and q["items"][:1] != NEW[:1]:
                q.update(items=NEW, track=1, pos=0, at=None, uri=f"x-rincon-queue:{self.id(r)}#0", meta="")
            if q["state"] == "PLAYING" and q.get("at") is None:
                q["at"] = t
            elif q["state"] != "PLAYING" and q.get("at") is not None:
                q["pos"] += (t - q["at"]) / 1000
                q["at"] = None
        heard = sorted(r for r in ROOMS if self.sounds(r) and not self.mute[r] and self.tests(self.q[self.lead[r]]))
        if self.first_mute is None and any(self.mute[r] for r in self.muted_ever):
            self.first_mute = t
        if self.last_note:                          # how long somebody's own music couldn't be heard, room by room
            for r in self.silent_theirs:
                self.theirs_ms[r] = self.theirs_ms.get(r, 0) + t - self.last_note[0]
        self.silent_theirs = [r for r in self.muted_ever if self.mute[r] and self.sounds(r) and self.q[self.lead[r]].get("mine")]
        if self.last_note and self.last_note[1]:
            self.audible.append((self.last_note[0], t, self.last_note[1]))
        if self.last_note and self.old_on:           # Sonos' late "play" may also start what was loaded before the test, once it is back
            self.old_heard.append((self.last_note[0], t, self.old_on))
        self.old_on = sorted(r for r in ROOMS if self.late_play and self.sounds(r) and not self.mute[r] and not self.q[self.lead[r]].get("mine") and not self.tests(self.q[self.lead[r]]))
        self.last_note = (t, heard)

    @staticmethod
    def tests(q): return q["uri"] == STATION or q["uri"].startswith("x-rincon-queue") and q["items"][:1] == NEW[:1]
    odd = None                                      # odd(room, action, args): an answer that says something else, or too little
    late_play = 0                                   # Sonos loads its list, and tells the speaker to play so many ms later
    freeze = {}                                     # room: [(from, to)] in which it answers nothing
    loads = ()                                      # order by order: ms in which the leader, told to play, says nothing (17 s and more at the real ones)
    takes = 0.                                      # how often a command that comes meanwhile is done afterwards all the same
    station = False                                 # Sonos starts a station, which has no queue

    def catch_up(self):
        t = self.now()
        for x in sorted((x for x in self.todo2 if x[0] <= t), key=lambda x: x[0]):
            self.todo2.remove(x)
            at, what, *a = x
            if what == "in":
                c = self.lead[a[0]]
                if a[2]:                            # the person's
                    self.q[c].update(items=REQ, songs=30, upd=self.q[c]["upd"] + 3, new=False, state=a[1], track=1, pos=0, at=None, mine=t, uri=f"x-rincon-queue:{self.id(c)}#0", meta="")
                elif self.station:
                    self.q[c].update(uri=STATION, new=False, state="STOPPED" if self.late_play else a[1], at=None, mine=None)
                else:
                    if self.q[c].get("mine"):
                        self.lost.append(("order", t - self.q[c]["mine"]))
                    self.q[c].update(songs=50, upd=self.q[c]["upd"] + 3, new=True, state="STOPPED" if self.late_play else a[1], mine=None)
                if self.late_play and not a[2]:
                    self.todo2.append((at + self.late_play, "play", c))
            elif what == "does":
                self.does(*a)
            elif what == "play":                    # what is loaded there by then; nothing in an empty queue
                c = self.lead[a[0]]
                if self.q[c]["state"] != "PLAYING" and (self.q[c]["songs"] or self.q[c]["uri"] == STATION):
                    self.q[c].update(state="PLAYING", at=None)
            elif what == "join":
                self.join(*a)
            self.note(at)
        while self.person and self.person[0][0] <= t:
            _, what, *a = self.person.pop(0)
            getattr(self, "do_" + what)(*a)
            self.note(t)
        self.mac_turn()

    # ---- others listen elsewhere the whole time
    outside = ()
    def listen(self, lead, *others, tv=None):
        self.outside = [r for r in ROOMS if r not in self.names.split("|")]
        for r in others: self.lead[r] = lead
        self.q[lead].update(state="PLAYING", mine=-1, at=None)
        if tv: self.do_tv(tv)
        return self
    def sent_outside(self):                         # any command, from Puffs or the Mac, to a room that isn't the test's
        return [(t, r, a) for t, r, a in self.calls if a not in READS | {"order"} and r.removeprefix("Mac/") in self.outside]

    # ---- a person
    def do_volume(self, r):                         # the button on the speaker: that unmutes it
        self.vol[r] += 2
        self.mute[r] = 0
        self.person_vol = True

    def do_music(self, r):                          # something else, in the Sonos app
        c = self.lead[r]
        self.q[c].update(items=["x-sonos-http:mine.mp4"] * 9, songs=9, new=False, upd=self.q[c]["upd"] + 5, state="PLAYING", track=1, pos=0, at=None, mine=self.now(), uri=f"x-rincon-queue:{self.id(c)}#0")

    def do_regroup(self, r, to):                    # in the Sonos app
        self.moved = (r, to)
        super().join(r, self.lead[to])

    def do_out(self, r):
        self.moved = (r, r)
        self.lead[r] = r
        self.q[r].update(state="STOPPED")

    def do_resume(self, r):                         # plays on what was loaded there
        c = self.lead[r]
        if self.q[c]["state"] == "PLAYING":           # it plays already: the press changes nothing at the speaker
            return
        self.q[c].update(state="PLAYING", mine=self.now(), at=None)

    def do_same(self, r):                           # the very playlist of the test, by hand
        c = self.lead[r]
        self.q[c].update(items=NEW[:], songs=50, new=False, upd=self.q[c]["upd"] + 5, state="PLAYING", track=1, pos=0, at=None, mine=self.now(), uri=f"x-rincon-queue:{self.id(c)}#0")

    def do_tv(self, r):
        self.lead[r] = r
        self.q[r].update(uri=f"x-sonos-htastream:{self.id(r)}:spdif", state="PLAYING", mine=self.now(), at=None)
        self.tv[r] = 33554434

    def do_app_volume(self, r):
        self.played_then = any(self.tests(self.q[x]) and self.sounds(x) for x in ROOMS)
        self.vol[r] += 3    # moved in the Sonos app: the mute stays
    def do_request(self, kind, room, query, wait):
        if not self.c:
            return
        self.asked_at = self.now()
        self.c.request(kind, room.encode(), query.encode(), wait)

    def do_pause(self, r):
        self.q[self.lead[r]]["state"] = "PAUSED_PLAYBACK"

    # (nobody can touch Puffs or talk to it while it is off)
    def do_touch(self): self.c and self.c.silent_touch()
    def do_talk(self): self.c and self.c.silent_live(True)
    def do_mac_off(self): self.mac_on = False

    # ---- speakers
    def after_the_stop(self, r, a):                # what its request still sends once the test has decided to stop: never anything
        if a not in READS and ctypes.c_int.in_dll(self.c, "sim_task").value == 3 and self.c.sonos_test_held():
            self.late_out.append((self.now(), r, a))
    opening = (0, 0)                               # ms its connections take to open, to a speaker and to Sonos: time for a stop in between

    def ask(self, url, action, body, out, cap):
        self.catch_up()
        ip = re.match(r"http://([\d.]+):1400/", url.decode())[1]
        r = next((x for x in ROOMS if self.ip(x) == ip), None)
        a = action.decode()
        args = {k: html.unescape(v) for k, v in re.findall(r"<(\w+)>([^<]*)</\1>", body.decode())}
        self.calls.append((self.now(), r, a))
        self.after_the_stop(r, a)
        if self.step is not None and a not in READS:
            self.step += 1
            if self.step == self.die_at:
                raise Died
        t = self.now()
        late = ctypes.c_int.in_dll(self.c, "sim_late")
        late.value = self.late(r, a)
        if self.takes and a not in READS and self.up(t) and r not in self.off and (busy := next((b for x, b in self.freeze.get(r, ()) if x <= t < b), 0)) \
                and random.Random(f"{r} {a} {t}").random() < self.takes:
            self.todo2.append((busy, "does", r, a, args))
        if not self.there(r, t) or not self.up(t) or not self.up(t + min(late.value, 400)):
            return -1
        lost = self.lose(r, a)
        if lost and self.r.random() < .5:
            return -1
        x = self.does(r, a, args)
        if self.odd and x is not None and ctypes.c_int.in_dll(self.c, "sim_task").value == 2:   # (only to the test itself)
            x = {k: v for k, v in {**x, **(self.odd(r, a, args) or {})}.items() if v is not None}
        self.note(t)
        if self.step is not None and a not in READS:
            self.step += 1
            if self.step == self.die_at:
                raise Died
        if x is None:
            return -2
        if lost:
            return -1
        raw = "".join(f"<{k}>{html.escape(str(v), quote=False) if k != 'ZoneGroupState' else v}</{k}>" for k, v in x.items()).encode() or b"<ok/>"
        if b"@CUT@" in raw:                         # its end never came
            raw = raw[:raw.index(b"@CUT@")]
        ctypes.memmove(out, raw, len(raw))
        return len(raw)

    def held(self, lead, i, since):                 # somebody's own request: its question stays open (start_world.held): 1 answered by now, 0 not yet, -1 no connection
        self.catch_up()
        x = lead.decode()
        r, t, since = next(r for r in ROOMS if self.ip(r) == x) if i > 1 else self.of(x), self.now(), since + 100000 - self.t0 + self.t_off
        busy = next((b for a, b in self.freeze.get(r, ()) if a <= since < b), 0)   # it takes the question, and answers once it is done
        if not (busy or self.there(r, since)) or not self.up(since):
            return -1 if t - since > 2000 else 0
        ms, lost = self.__dict__.setdefault("opened", {}).setdefault((i, since), (self.late(r, "open"), self.lose(r, "open")))
        return int(not lost and self.up(t) and self.there(r, t) and t >= since + ms) and (1 if i < 2 else 1 + bool(self.mute[r]))

    def there(self, r, t): return r not in self.off and not any(a <= t < b for a, b in self.freeze.get(r, ())) and not (r in self.gone and self.gone[r][0] <= t < self.gone[r][1])

    def pos(self, r):
        q = self.q[self.lead[r]]
        s = int(q["pos"] + ((self.now() - q["at"]) / 1000 if q.get("at") is not None else 0))
        return f"{s // 3600}:{s // 60 % 60:02}:{s % 60:02}"

    def does(self, r, a, args):
        q, me = self.q[self.lead[r]], self.q[r]
        if me.get("mine") and me["state"] == "PLAYING" and self.lead[r] == r and a in ("Pause", "Stop", "RemoveAllTracksFromQueue", "BecomeCoordinatorOfStandaloneGroup", "SetAVTransportURI"):
            self.lost.append((a, self.now() - me["mine"]))
        if a == "Enqueued":
            name = self.quiet_name if q["uri"] == STATION and self.names_known else self.called(q["items"])
            return {"dc:title": name} if name and self.lead[r] == r else None
        if a == "GetMute":
            return {"CurrentMute": self.mute[r]}
        if a == "SetMute":
            if self.no_mute == r and args["DesiredMute"] == "1":
                return {}
            self.mute[r] = int(args["DesiredMute"])
            self.muted_ever.add(r)
            self.last_unmute = self.now()
            return {}
        if a == "GetVolume":
            return {"CurrentVolume": self.vol[r]}
        if a == "SetVolume" and ctypes.c_int.in_dll(self.c, "sim_task").value == 1:   # a press on Puffs
            self.vol[r] = int(args["DesiredVolume"])
            self.pressed = self.now()
            return {}
        if a in ("SetVolume", "SetGroupVolume", "SetGroupMute", "SetRelativeGroupVolume"):
            raise AssertionError("a volume was touched")
        if a == "GetPositionInfo":
            return {"TrackURI": "x", "Track": q["track"] if q["songs"] else 0, "RelTime": self.pos(r)}
        if a == "GetTransportSettings":
            return {"PlayMode": q["mode"]}
        if a == "GetMediaInfo":
            if self.no_tv_answer == r:
                return None
            return {"CurrentURI": q["uri"], "CurrentURIMetaData": q["meta"]} if self.lead[r] == r else {"CurrentURI": "x-rincon:" + self.id(self.lead[r]), "CurrentURIMetaData": ""}
        if a == "GetZoneInfo":
            return {"HTAudioIn": self.tv.get(r, 0)}
        if a == "ListAlarms":
            if self.alarms is None:
                return None
            return {"CurrentAlarmList": "<Alarms>" + "".join(f'<Alarm ID="{i}" StartTime="{t}" Enabled="{e}"/>' for i, (t, e) in enumerate(self.alarms)) + "</Alarms>"}
        if a == "Browse":
            o, n = args["ObjectID"], int(args["RequestedCount"])
            if o == "SQ:":
                return {"Result": "<DIDL>" + "".join(f'<container id="{i}" parentID="SQ:"><dc:title>{t}</dc:title></container>' for i, (t, _) in self.lists.items()) + "</DIDL>",
                        "NumberReturned": len(self.lists), "TotalMatches": len(self.lists), "UpdateID": 1}
            items = me["items"] if o == "Q:0" else self.lists[o][1] if o in self.lists else None
            if items is None:
                return None
            got = "".join(f'<item id="Q:0/{i + 1}"><res protocolInfo="x">{u}</res><dc:title>s</dc:title></item>' for i, u in enumerate(items[:n]))
            return {"Result": f"<DIDL>{got}</DIDL>", "NumberReturned": min(n, len(items)), "TotalMatches": len(items), "UpdateID": me["upd"]}
        if a == "SaveQueue":
            if self.no_save == r:
                return None
            i = f"SQ:{self.next_list}"
            self.next_list += 1
            self.lists[i] = (args["Title"], list(q["items"]))
            return {"AssignedObjectID": i}
        if a == "DestroyObject":
            if self.no_delete:
                return None
            if args["ObjectID"] not in self.lists:      # gone already: its answer got lost
                return None
            assert self.lists[args["ObjectID"]][0].startswith("Restored queue "), "somebody's own playlist"
            del self.lists[args["ObjectID"]]
            return {}
        if a == "RemoveAllTracksFromQueue":
            if self.sounds(r):                      # only the test's own; or a person's, pressed since the question right before
                assert self.tests(me) or self.now() - me.get("mine", 0) < 150, "a queue was emptied under music"
                if me.get("mine"):
                    self.lost.append(("emptied", self.now() - me["mine"]))
                me.update(state="STOPPED")
            me.update(items=[], songs=0, upd=me["upd"] + 1, new=False, track=0, pos=0, at=None)
            return {}
        if a == "AddURIToQueue":
            assert {"EnqueuedURIMetaData", "DesiredFirstTrackNumberEnqueued", "EnqueueAsNext"} <= set(args), "cut off"
            i = "SQ:" + args["EnqueuedURI"].split("#")[1]
            assert args["EnqueuedURI"].startswith("file:///jffs/settings/savedqueues.rsq#")
            if i not in self.lists:
                return None
            me.update(items=me["items"] + self.lists[i][1], songs=me["songs"] + len(self.lists[i][1]), upd=me["upd"] + 1)
            me["track"] = me["track"] or 1
            return {"FirstTrackNumberEnqueued": 1}
        if a == "SetPlayMode":
            q["mode"] = args["NewPlayMode"]
            return {}
        if a == "Seek":
            if args["Unit"] == "TRACK_NR":
                q.update(track=int(args["Target"]), pos=0)
            else:
                h, m, s = map(int, args["Target"].split(":"))
                q["pos"] = h * 3600 + m * 60 + s
            return {}
        if a == "SetAVTransportURI":
            u = args["CurrentURI"]
            if u.startswith("x-rincon:"):
                to = self.of(u[9:])
                if self.join_no.get(r, 0) > 0:
                    self.join_no[r] -= 1
                    return None
                if self.join_ms.get(r):
                    self.todo2.append((self.now() + self.join_ms[r], "join", r, to))
                elif self.lead[r] != to:
                    self.join(r, to)
                return {}
            if self.lead[r] != r:
                return None
            me.update(uri=u, meta=args.get("CurrentURIMetaData", ""), track=1, pos=0, state="STOPPED")
            return {}
        return super().does(r, a, args)

    last_unmute = None
    no_save, no_delete = None, False                # Sonos refuses a playlist in that room, or to delete one
    moved = asked_at = pressed = played_then = None
    request_result, request_text = -1, ""

    names_known = True                              # False: the speakers don't say what they were told to play

    def called(self, items):
        first = (items or [""])[0]
        return "" if not self.names_known or not items else self.quiet_name if first == NEW[0] else "Mine" if "mine" in first else "My Songs" if "asked" in first else "Old " + first[13:18]
    quiet_name = "Quiet Piano"

    def join(self, r, to):
        super().join(r, to)
        if self.lift_on_join:
            self.mute[r] = 0

    def cloud(self, kind, group):
        self.catch_up()
        t, g = self.now(), group.decode()
        if kind == 0:
            ms = self.r.randint(*self.search)
            gone = next((a for a, b in self.down if a < t + ms and b > t), None)
            return ms if gone is None else -int(max(gone - t, 0) + 8000)
        if not self.up(t):
            return 4000 * 4 + 3
        ms = self.r.randint(*self.start)
        head = next((c for c in ROOMS if self.lead[c] == c and self.gid(c) == g), None)
        if head is None:
            return 900 * 4 + 2
        self.sent_at = self.sent_at or t
        self.calls.append((t, head, "order"))
        self.after_the_stop(head, "order")
        p = self.r.random()
        quiet, self.loads = (self.loads[0], self.loads[1:]) if self.loads else (0, ())
        if quiet:
            self.freeze = {**self.freeze, head: [*self.freeze.get(head, ()), (t + ms, t + ms + quiet)]}
        if p >= self.nothing:
            self.todo2.append((t + ms + max(self.slow_start, quiet), "in", head, "STOPPED" if p < self.nothing + self.stopped else "PLAYING", ctypes.c_int.in_dll(self.c, "sim_task").value == 1))
        return ms * 4 + (0 if self.up(t + ms) else 1)
    slow_start = 0

    # ---- the Mac
    def soap(self, ip, service, action, args=None, timeout=3):
        r = next(x for x in ROOMS if self.ip(x) == ip)
        t = self.now()
        self.calls.append((t, "Mac/" + r, action))
        if not self.there(r, t):
            raise ps.SonosError(f"{action}: speaker didn't answer")
        assert action in READS or action in MAC_MAY, action
        if action == "SetMute":
            assert str(dict(args)["DesiredMute"]) == "0" or self.sounds(r) and self.tests(self.q[self.lead[r]]), "the Mac mutes only the test's late music"
        x = self.does(r, action, {k: str(v) for k, v in (args or [])})
        self.note(t)
        if x is None:
            raise ps.SonosError(f"{action}: speaker said 500")
        return {k: str(html.unescape(v) if k == "ZoneGroupState" else v) for k, v in x.items()}

    def topology(self, fresh=False):
        t = self.now()
        r = next((x for x in ROOMS if self.there(x, t)), None)
        lag, self.lag = self.lag, {x: 0 for x in ROOMS}
        try:
            return ps.Sonos.parse_topology(self.soap(self.ip(r), "ZoneGroupTopology", "GetZoneGroupState")["ZoneGroupState"])
        finally:
            self.lag = lag

    def topology_of(self, ip):
        lag, self.lag = self.lag, {x: 0 for x in ROOMS}
        try:
            return ps.Sonos.parse_topology(self.soap(ip, "ZoneGroupTopology", "GetZoneGroupState")["ZoneGroupState"])
        finally:
            self.lag = lag

    def enqueued(self, ip, wait=2.5):
        return self.soap(ip, "AVTransport", "Enqueued").get("dc:title", "")

    def clock(self): return MIDNIGHT + self.saved_hour * 3600 + self.now() / 1000   # the time of day, on the Mac and on Puffs
    clock_known = True

    def keeper(self):
        k = pt.Keeper(self, self.maclog.append, notice=lambda a, b: self.notices.append((a, b)), path=pathlib.Path("mac.txt"), results=pathlib.Path("mac.jsonl"),
                      clock=self.clock, sleep=lambda s: None)
        if self.keep_state:
            k.__dict__.update(self.keep_state)
        return k

    def mac_turn(self):
        if self.mac_on and not self.in_mac and self.now() - self.mac_at > 5000:
            self.mac_at, self.in_mac = self.now(), True
            try:
                self.mac.tick()
            finally:
                self.in_mac = False

    limit = None                                    # Puffs is switched off then

    def post(self, body, out, cap, ms):
        self.catch_up()
        if self.limit and self.now() > self.limit:
            raise Died
        if self.step is not None:
            self.step += 1
            if self.step == self.die_at:
                raise Died
        if not self.mac_on or not self.up(self.now()):
            self.c.sim_wait(ms)
            return -1
        self.c.sim_wait(30)
        if not self.mac_keeps:
            body = b"junk"
        got = json.dumps(self.mac.take(body), separators=(",", ":")).encode()
        ctypes.memmove(out, got, len(got))
        return len(got)

    # ---- one start of Puffs, in a process of its own
    def state(self): return {k: getattr(self, k) for k in self.PLAIN}

    def begin(self, sos, msg=None, **set_):
        """msg: the signed message; None: Puffs starts again after a restart."""
        so = sos[min(self.lib_n, len(sos) - 1)]
        self.lib_n += 1
        lib = W.World.libs.get(so) or W.World.libs.setdefault(so, ctypes.CDLL(str(so)))
        rd, wr = os.pipe()
        sys.stdout.flush()
        pid = os.fork()
        if not pid:
            out = {}
            try:
                os.close(rd)
                self.pipe = wr
                try:
                    self.go(lib, msg)
                    out = {"over": True}
                except BaseException:              # noqa: BLE001
                    out = {"error": traceback.format_exc()}
                self.send(wr, out)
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
        self.c = None
        return self

    def send(self, wr, out):
        if "error" not in out:
            out["t_off"] = self.now()
            self.logs += self.c.sim_log().decode()
            self.keep_state = {k: getattr(self.mac, k) for k in ("rec", "back", "at", "began", "told", "muted_since", "next", "tries", "left_next", "kept_list")}
            out = {**self.state(), **out, "steps": self.step}
        with os.fdopen(wr, "wb") as f:
            pickle.dump(out, f)

    def go(self, c, msg):
        self.c = c
        for k, v in zip(("sim_opening", "sim_order_opening"), self.opening): ctypes.c_int.in_dll(c, k).value = v
        c.sonos_test_held.restype = ctypes.c_bool
        c.sim_now.restype = c.owner_last_ms.restype = ctypes.c_int64
        c.sim_log.restype = c.card.restype = c.request_text.restype = ctypes.c_char_p
        c.silent_set.argtypes = [POST, ctypes.c_long, ctypes.c_bool, ctypes.c_bool, ctypes.c_int64]
        self.error = None
        self.cb, self.cl, self.pf = W.ASK(self.hold(self.ask)), W.CLOUD(self.hold(self.cloud)), POST(self.hold(self.post))
        self.t0 = c.sim_now()
        self.in_mac, self.mac_at = False, -10 ** 9
        self.mac = self.keeper()
        if not self.hist:
            self.hist = [(-10 ** 9, dict(self.lead), dict(self.num))]
        self.meanwhile = []
        self.hl = W.HELD(self.hold(self.held))
        c.hears(self.hl)
        c.sim_on(self.cb)
        c.setup(self.cl)
        c.groups(W.GROUPS.encode())
        c.first(b"Den")
        c.silent_set(self.pf, MIDNIGHT + self.saved_hour * 3600 + self.t_off // 1000 - c.sim_now() // 1000 if self.clock_known else -10 ** 9, self.card, self.live, self.touched)
        for r in ROOMS:
            c.knows(self.ip(r).encode())
        if msg is None:
            c.on(3000)
            self.catch_up()
            c.sonos_test_boot()
        else:
            keep = self.late, self.lose, self.down, self.off, self.gone, self.step
            self.late, self.lose, self.down, self.off, self.gone, self.step = (lambda r, a: 30), (lambda r, a: False), [], set(), {}, None
            c.look()
            self.late, self.lose, self.down, self.off, self.gone, self.step = keep
            self.calls.clear()
            self.t0, self.t_off = c.sim_now(), 0
            self.hist = [(-10 ** 9, dict(self.lead), dict(self.num))]
            self.mac.at = self.clock()
            why = ctypes.create_string_buffer(100)
            self.began = c.sonos_test_begin(msg.encode(), why, 100)
            self.why = why.value.decode()
        c.rest(self.rest)
        self.catch_up()
        self.note(self.now())
        self.orders = c.orders()
        self.request_result, self.request_text = c.request_result(), c.request_text().decode()
        if self.error:
            raise self.error
    rest = 60000
    card, touched, orders = True, 0, 0

    def hold(self, f):
        """What goes wrong in here ends this Puffs at once: C can't be unwound, so the state is sent from right here."""
        def g(*a):
            try:
                return f(*a)
            except Died:
                self.send(self.pipe, {"over": False})
                os._exit(0)
            except BaseException:                   # noqa: BLE001
                self.send(self.pipe, {"error": traceback.format_exc()})
                os._exit(0)
        return g

    def msg(self, **more):
        d = {"id": "t1", "rooms": self.rooms, "names": self.names, "first": "Den", "said": self.said, "query": "quiet piano", **more}
        return "".join(f"{k}={v}\n" for k, v in d.items())

    def alone_for(self, s):
        """Puffs is off: only the Mac is there."""
        self.c = None
        self.in_mac, self.mac_at = False, -10 ** 9
        self.mac = self.keeper()
        end = self.t_off + s * 1000
        while self.t_off < end:
            self.t_off += 1000
            self.catch_up()
        self.note(self.now())
        self.keep_state = {k: getattr(self.mac, k) for k in ("rec", "back", "at", "began", "told", "muted_since", "next", "tries", "left_next", "kept_list")}


READS = {"Enqueued", "GetZoneGroupState", "GetTransportInfo", "GetTransportSettings", "GetPositionInfo", "GetMediaInfo", "GetZoneInfo", "GetVolume", "GetGroupVolume", "GetMute",
         "Browse", "ListAlarms"}
MAC_MAY = {"SetMute", "Pause", "Stop", "BecomeCoordinatorOfStandaloneGroup", "SetAVTransportURI", "RemoveAllTracksFromQueue", "AddURIToQueue", "SetPlayMode", "Seek",
           "DestroyObject"}
