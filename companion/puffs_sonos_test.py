"""The Mac's side of the silent test of music requests (firmware/main/sonos_test.c).

Puffs mutes rooms, asks for music and puts everything back. Before the first mute it leaves here how the speakers were, and it
says every few seconds that it is still there. If it goes silent for two minutes, this puts the speakers back by itself, and
that is all it ever sends to a speaker: stop the test's own music, the groups, queues and mutes as they were saved. A room is
unmuted only once it and its leader say, asked right then, that nothing plays there or that it isn't the test's music. What is
older than two hours is never put back: then rooms are only unmuted. It never begins a test. The record is in ~/.config/puffs, which the bridge can always write (Documents may be blocked by macOS).
"""
import html
import json
import re
import threading
import time
from pathlib import Path

PATH = Path("~/.config/puffs/sonos-test.txt").expanduser()
RESULTS = Path("~/.config/puffs/sonos-test.jsonl").expanduser()
SILENT_S = 120       # no word from Puffs for that long: it isn't coming back soon
TELL_S = 120         # a room still muted after that long is said
OLD_S = 2 * 3600     # what was saved that long ago: rooms are only unmuted
GAP_S = (0, 5, 5, 10, 20, 30)   # between two tries
LATE_S = 60          # an order's music may start that long after the Stop: so long nothing is unmuted, and then once more watched
STATES = {"PLAYING": "plays", "TRANSITIONING": "changes", "STOPPED": "stands", "PAUSED_PLAYBACK": "stands", "NO_MEDIA_PRESENT": "stands"}
JOIN_S = 15          # a room may join that long after it was told
LIST = "Restored queue "
ROOMS_OWN = ("x-sonos-htastream:", "x-rincon-stream:", "x-sonos-vli:")
LEFT_S = 600         # a helper playlist that couldn't be deleted is tried again that often


def fnv(b: bytes) -> int:
    h = 2166136261
    for c in b:
        h = ((h ^ c) * 16777619) & 0xFFFFFFFF
    return h or 1


def secs(t: str) -> int:
    m = re.fullmatch(r"(\d+):(\d+):(\d+)(?:\.\d+)?", t)
    return int(m[1]) * 3600 + int(m[2]) * 60 + int(m[3]) if m else -1


def parse(text: str) -> dict | None:
    """The record as Puffs writes it; None: it isn't whole."""
    if not text.startswith("sonostest 2 ") or not text.endswith("end\n"):
        return None
    out, room = {"rooms": [], "pick": "", "began": 0, "k_name": 0, "ask": ""}, None
    try:
        for line in text.split("\n"):
            key, _, rest = line.partition(" ")
            if key == "sonostest":
                out.update(head(line))
            elif key == "pick":
                out["pick"] = rest
            elif key == "began":
                began, _, name = rest.split(" ")
                out.update(began=int(began), k_name=int(name, 16))
            elif key == "ask":
                out["ask"] = rest
            elif key == "room":
                uuid, ip, coord, vol, mute, target, first, upd, name = rest.split(" ", 8)
                room = {"uuid": uuid, "ip": ip, "coord": coord, "vol": int(vol), "mute": int(mute), "target": target == "1",
                        "first": int(first, 16), "upd": int(upd), "name": name}
                out["rooms"].append(room)
            elif key == "load":
                state, mode, track, pos, songs, first, lst = rest.split(" ")
                room["load"] = {"state": state, "mode": mode, "track": int(track), "pos": pos, "songs": int(songs), "first": int(first, 16),
                                "list": "" if lst == "-" else lst, "uri": "", "meta": ""}
            elif key in ("uri", "meta"):
                room["load"][key] = rest
    except (ValueError, KeyError, TypeError):
        return None
    return out if out["rooms"] and out.get("phase") else None


def head(line: str) -> dict:
    _, two, tid, phase, first, lead, theirs, left, moved, p_first, hushed, title, owe, was = (line.split(" ") + ["-"])[:13 + 1]
    if two != "2":
        raise ValueError("another version")
    return {"id": tid, "phase": phase, "own_first": int(first, 16), "own_lead": "" if lead == "-" else lead, "theirs": int(theirs), "left": int(left),
            "moved": int(moved), "p_first": int(p_first, 16), "hushed": hushed == "1", "title": int(title, 16), "owe": owe != "0", "lead_was": "" if was == "-" else was}   # owe: an order that may still bring or start music


def name_hash(t: str) -> int:
    """A playlist's name as a number, as Puffs makes it (sf_name): letters and digits only, small."""
    b = bytes(c + 32 if 65 <= c <= 90 else c for c in t.encode()[:95] if c >= 0x80 or chr(c).isalnum())
    return fnv(b) if b else 0


class Keeper:
    def __init__(self, sonos, log=print, notice=None, path: Path = None, results: Path = None, clock=time.time, sleep=time.sleep):
        self.s, self.log, self.notice, self.clock, self.sleep = sonos, log, notice, clock, sleep
        self.path, self.results = path or PATH, results or RESULTS
        self.lock = threading.Lock()
        self.rec, self.back, self.at, self.began, self.told, self.muted_since = None, False, clock(), 0.0, False, 0.0
        self.working, self.next, self.tries = False, 0.0, 0
        self.left_path, self.left_next, self.kept_list = self.path.with_suffix(".left"), 0.0, False
        self.left_own = set()                          # the rooms of the run whose helper playlist is looked for
        self.leads_now = {}
        self.unread = False                            # there is a record, and it can't be read
        try:
            self.rec = parse(self.path.read_text())
            self.unread = self.rec is None
        except FileNotFoundError:
            pass
        except (OSError, UnicodeDecodeError):
            self.unread = True
        if self.unread:
            self.log("sonos test: the record of a test can't be read")

    def busy(self) -> bool:
        r = self.rec
        return bool(r) and not (self.muted_since and self.clock() - self.muted_since > TELL_S)

    # ---- what Puffs says
    def take(self, body: bytes) -> dict:
        try:
            text = body.decode()
            top = head(text.split("\n", 1)[0])
        except (ValueError, IndexError):
            return {"why": "not a record"}
        with self.lock:
            self.at = self.clock()
            if not self.began:
                self.next, self.tries = 0.0, 0
            if text.endswith("end\n"):                 # all of it: kept before Puffs goes on
                rec = parse(text)
                if rec is None or self.working or (self.rec and self.rec["id"] != rec["id"]):
                    return {"why": "another one isn't put back yet" if rec else "not a record", "busy": self.working}
                try:
                    tmp = self.path.with_suffix(".tmp")
                    tmp.write_bytes(body)
                    tmp.replace(self.path)
                    if self.path.read_bytes() != body:
                        return {"why": "couldn't be kept"}
                except OSError as e:
                    self.log(f"sonos test: couldn't keep the record ({e.__class__.__name__})")
                    return {"why": "couldn't be kept"}
                self.rec, self.back, self.told, self.muted_since, self.unread = rec, False, False, 0.0, False
                return {"kept": len(body)}
            said = {"kept": 0, "busy": self.working or bool(self.rec and self.began), "back": self.back and (not self.rec or self.rec["id"] == top["id"])}
            m = re.search(r"^result (\{.*\})$", text, re.M)
            if m:
                self._result(m[1])
            if self.rec and self.rec["id"] == top["id"]:
                if top["phase"] == "D":
                    self._drop()
                    said["kept"] = len(body)
                elif not self.working and not self.began:   # (once this side has begun, it ends it: never two at once)
                    self.rec.update({k: top[k] for k in ("phase", "own_first", "own_lead", "theirs", "moved", "p_first", "hushed", "title", "owe", "lead_was")})
                    said["kept"] = len(body) if self._save_head() else 0   # on the disk, and read back
                    self.muted_since = (self.muted_since or self.clock()) if top["left"] and top["phase"] != "S" and self.began else 0.0
            elif top["phase"] == "D":
                said["kept"] = len(body)
            else:
                said["why"] = "no record"
            return said

    def _result(self, line: str):
        try:
            json.loads(line)
            with self.results.open("a") as f:
                f.write(line + "\n")
        except (OSError, ValueError):
            pass
        self.log(f"sonos test: {line}")

    def _save_head(self) -> bool:
        r = self.rec
        try:
            rest = self.path.read_text().split("\n", 1)[1]
            tmp = self.path.with_suffix(".tmp")
            tmp.write_text(f"sonostest 2 {r['id']} {r['phase']} {r['own_first']:08x} {r['own_lead'] or '-'} {r['theirs']} 0 "
                           f"{r['moved']} {r['p_first']:08x} {int(r['hushed'])} {r['title']:08x} {int(r['owe'])} {r['lead_was'] or '-'}\n{rest}")
            tmp.replace(self.path)
            now = parse(self.path.read_text())
            return bool(now) and all(now[k] == r[k] for k in ("id", "phase", "own_first", "own_lead", "owe", "lead_was"))
        except (OSError, IndexError, UnicodeDecodeError):
            return False

    def _drop(self):
        self.rec, self.began, self.muted_since = None, 0.0, 0.0
        self.path.unlink(missing_ok=True)

    # ---- Puffs is gone
    def start(self):
        def loop():
            while True:
                try:
                    self.tick()
                except Exception as e:                 # noqa: BLE001 (never stop for good)
                    self.log(f"sonos test: {e.__class__.__name__}")
                time.sleep(1 if self.rec and self.began else 5 if self.rec else 20)
        threading.Thread(target=loop, daemon=True, name="sonos-test").start()

    def tick(self):
        self.lists_left()
        if self.unread and self.clock() - self.at > SILENT_S:
            self.look_unread()
        with self.lock:
            if not self.rec or (self.clock() - self.at < SILENT_S and not self.began) or self.clock() < self.next:
                return
            self.next = self.clock() + (0 if self.rec.get("hush_at") or self.rec.get("after") else GAP_S[min(self.tries, len(GAP_S) - 1)])
            self.tries += 1
            if not self.began:
                self.began = self.clock()
                self.log("sonos test: Puffs has been silent for two minutes: the speakers are put back from here")
            self.working = True
        left = [r["name"] for r in self.rec["rooms"]]
        done = False
        try:
            left, done = self.put_back()
            if done is True and not self.all_as_saved():   # what is said comes from the speakers, asked now
                done = "part"
        finally:
            with self.lock:
                self.working = False
                if done:
                    if self.kept_list:
                        self.kept_list = False
                        with self.left_path.open("a") as f:
                            f.write(" ".join([self.rec["id"], *(r["uuid"] for r in self.rec["rooms"])]) + "\n")
                        self.left_next = self.clock() + 60
                    self.log("sonos test: put back by the Mac" + (", all but a queue or a group" if done == "part" else ", only unmuted: it was too old" if done == "old" else ""))
                    self._result(json.dumps({"id": self.rec["id"], "ok": False, "how": "Puffs was gone, the Mac put it back", "complete": done is True}))
                    self.back = True
                    self._drop()
                elif left and self.clock() - self.began > TELL_S and not self.told:
                    self.told = True
                    self.muted_since = self.muted_since or self.began
                    self.log(f"sonos test: {len(left)} rooms may still be muted")
                    if self.notice:
                        self.notice("A speaker is still muted", f"Puffs tested the speakers and can't reach {', '.join(left)} to unmute. "
                                                                "Turn it up on the speaker or in the Sonos app; Puffs keeps trying.")

    def ask(self, r, action, service="AVTransport", args=()):
        if not action.startswith("Get") and action != "Browse":   # the last look before it goes out: only the test's own rooms, and none is put with another one
            to = str(dict(args).get("CurrentURI", ""))
            mine = {x["uuid"] for x in self.rec["rooms"]} if self.rec else self.left_own
            if r["uuid"] not in mine or (to.startswith("x-rincon:") and to[9:] not in mine):
                raise ValueError("not a room of the test")
        return self.s.soap(r["ip"], service, action, ([] if service in ("ContentDirectory", "ZoneGroupTopology") else [("InstanceID", 0)]) + list(args))

    def tried(self, r, action, service="AVTransport", args=()) -> bool:
        try:
            self.ask(r, action, service, args)
            return True
        except Exception:                              # noqa: BLE001 (SonosError: refused or silent; looked at right after)
            return False

    def where(self) -> dict:
        for ip in [r["ip"] for r in self.rec["rooms"]] + [x["ip"] for x in self.s.topology(fresh=True)]:
            try:                                       # (topology gives the old answer when nobody answers)
                z = {x["uuid"]: x for x in self.s.topology_of(ip)}
            except Exception:                          # noqa: BLE001
                continue
            if z:
                break
        else:
            raise ValueError("no speaker answered")
        for r in self.rec["rooms"]:
            if r["uuid"] in z:
                r["ip"] = z[r["uuid"]]["ip"]
        self.all_now = {u: x["coord"] for u, x in z.items()}
        self.leads_now = {r["uuid"]: z[r["uuid"]]["coord"] if r["uuid"] in z else r["uuid"] for r in self.rec["rooms"]}
        return dict(self.leads_now)

    def with_(self, lead) -> list:                     # every room of the home that plays with it
        return [u for u, c in self.all_now.items() if c == lead]

    def queue(self, r) -> tuple[int, int]:
        o = self.ask(r, "Browse", "ContentDirectory", [("ObjectID", "Q:0"), ("BrowseFlag", "BrowseDirectChildren"), ("Filter", "dc:title,res"),
                                                       ("StartingIndex", 0), ("RequestedCount", 1), ("SortCriteria", "")])
        n = int(o["TotalMatches"])
        self.upd = int(o.get("UpdateID", -1))
        m = re.search(r"<res[^>]*>(.*?)</res>", o.get("Result", ""), re.S)
        if n and not m:
            raise ValueError("no first song")
        return n, fnv(m[1].encode()) if n else 0       # (as Puffs reads it: unescaped once)

    def muted(self, r) -> int:
        return int(self.ask(r, "GetMute", "RenderingControl", [("Channel", "Master")])["CurrentMute"])

    def playing(self, r) -> bool:
        return self.truly(r) != "stands"

    def truly(self, r) -> str:
        """As state(), but a room that follows another one goes by that one's word: itself it says PLAYING also while its leader is paused."""
        me = self.state(r["ip"])
        if me == "stands":
            return me
        uri = self.ask(r, "GetMediaInfo")["CurrentURI"]
        if not uri.startswith("x-rincon:"):
            return self.state(r["ip"])               # (once more: it may have left its group between the two answers)
        return self.state(next(x["ip"] for x in [*self.rec["rooms"], *self.s.topology_of(r["ip"])] if x["uuid"] == uri[9:]))

    def state(self, ip) -> str:
        return STATES[self.s.soap(ip, "AVTransport", "GetTransportInfo", [("InstanceID", 0)])["CurrentTransportState"]]   # (another word is no answer)

    def whose(self, lead) -> str:
        """The test's music, "theirs", or "?": by what Sonos can say, which queue and which playlist (as Puffs does it: whose)."""
        rec = self.rec
        if rec["phase"] in "SMA" or (rec["hushed"] and not rec["owe"]):
            return "theirs"
        n, first, room = self.loaded(lead)
        if room:
            return "theirs"
        if not n:
            return "?"
        if first == rec["p_first"] and first != rec["own_first"]:
            return "theirs"
        own = bool(rec["own_first"]) and first == rec["own_first"]
        if rec["own_lead"] and lead["uuid"] not in (rec["own_lead"], rec["lead_was"], self.leads_now.get(rec["own_lead"])):   # (it arrives where that one's group is led by then)
            name = "" if own or not rec["owe"] else self.name_at(lead)
            return "ours" if own or self.tests_own(name) else "theirs" if name or not rec["owe"] else "?"
        if not own and self.old_queue(first) and self.upd == lead["upd"] >= 0:
            return "theirs"                            # what was loaded before, resumed
        name = self.name_at(lead)
        if name and self.tests_own(name):
            return "ours"
        if own:
            return "ours"
        if self.old_queue(first):
            return "theirs" if name else "?"
        return "theirs" if rec["own_first"] and name else "?"

    def loaded(self, r) -> tuple[int, int, bool]:
        """A queue by its first song; a station, which has none, by its address. And: the TV or a line-in, never the test's."""
        uri = self.ask(r, "GetMediaInfo")["CurrentURI"]
        if uri.startswith("x-rincon:"):
            raise ValueError("it follows another one by now")
        if not uri or uri.startswith("x-rincon-queue:"):
            return *self.queue(r), False
        self.upd = -1
        return 1, fnv(uri.encode()), uri.startswith(ROOMS_OWN)

    def old_queue(self, first: int) -> bool:           # one that was there before the test, whoever has it now
        return any(first == x["first"] or (x.get("load", {}).get("uri") and first == fnv(x["load"]["uri"].encode())) for x in self.rec["rooms"])

    def tests_own(self, name: str) -> bool:
        h, words = name_hash(name), lambda t: set(re.findall(r"\w+", t.lower()))
        return h in (self.rec["k_name"], self.rec["title"]) or bool(self.rec["ask"]) and words(name) == words(self.rec["ask"])

    def name_at(self, r) -> str:
        try:
            return self.s.enqueued(r["ip"])
        except Exception:                              # noqa: BLE001 (no word is no word)
            return ""

    def clear(self, r) -> bool:
        """May it be heard again? Asked right now, of the room itself and of its leader."""
        z = {x["uuid"]: x for x in self.s.topology_of(r["ip"])}
        lead = z.get(z[r["uuid"]]["coord"])
        if not lead:
            return False
        me = self.truly(r)
        on = me if lead["uuid"] == r["uuid"] else self.state(lead["ip"])
        if "changes" in (me, on) or (me == "plays" and on == "stands"):
            return False
        if on == "stands":
            return self.old() or self.clock() >= self.rec.get("hush_at", 0) + LATE_S or not self.rec["owe"]
        known = next((x for x in self.rec["rooms"] if x["uuid"] == lead["uuid"]), None)
        return not self.old() and (known is None or self.whose(known) == "theirs")

    def old(self) -> bool:
        return not -120 <= self.clock() - self.rec["began"] <= OLD_S

    def hush(self, r, group=()) -> bool:
        """The test's music: stopped, and its queue emptied. A room that can be heard again is muted first."""
        for m in group:
            if m.get("back") and not m["mute"]:
                self.tried(m, "SetMute", "RenderingControl", [("Channel", "Master"), ("DesiredMute", 1)])
                m["back"] = False
                self.log("sonos test: its music came after a room was unmuted: muted again and stopped")
        self.tried(r, "Stop")
        for k in range(8):
            try:
                if self.state(r["ip"]) == "stands":
                    self.rec["hush_at"] = self.clock()
                    if self.ask(r, "GetMediaInfo")["CurrentURI"].startswith("x-rincon-queue:"):
                        n, first = self.queue(r)
                        if n and not self.old_queue(first) and first == self.first_heard:
                            self.tried(r, "RemoveAllTracksFromQueue")
                            r["done"] = False
                    return True
                if k == 3 and self.whose(r) == "theirs":   # the TV came on, or somebody's music, since the Stop: that goes on
                    self.rec["hush_at"] = self.clock()
                    return True
            except Exception:                          # noqa: BLE001
                pass
            if k == 3:
                self.tried(r, "Pause")
            self.sleep(.15)
        return False

    def put_back(self):
        """(rooms that may still be muted, True / "part" when it is over). Each step looks first, so it may be done again."""
        rec, rooms = self.rec, {r["uuid"]: r for r in self.rec["rooms"]}
        names = [r["name"] for r in rec["rooms"]]
        if rec["phase"] == "S":
            self.kept_list = not self.lists_gone()
            return [], "part" if self.kept_list else True
        if self.old():                                 # no pause, no group, no queue: only what the test muted, once nothing plays there
            left = self.unmute()
            if not left:
                self.kept_list = not self.lists_gone()
            return left, "old" if not left else False
        try:
            lead = self.where()
        except Exception:                              # noqa: BLE001
            return names, False
        held, orig = set(), {r["uuid"]: r["coord"] for r in rec["rooms"]}
        for r in rec["rooms"]:                         # with one it was never with, before or in the test: somebody did that since
            c = lead[r["uuid"]]
            if c not in (orig[r["uuid"]], r["uuid"]) and (c not in rooms or (rec["own_lead"] and c not in (rec["own_lead"], rec["lead_was"]))) and orig.get(c) != orig[r["uuid"]] and not r.get("told") \
                    and not (rec["owe"] and c == lead.get(rec["own_lead"])):   # (that one leads for the one on record)
                self.stay([x for x in rec["rooms"] if lead[x["uuid"]] == c])
        for c in dict.fromkeys(lead.values()):
            group = [rooms[u] for u in rooms if lead[u] == c]
            if c not in rooms:
                continue
            try:
                if (on := self.truly(rooms[c])) != "stands":
                    who = self.whose(rooms[c])
                    if who == "ours":
                        rec["after"] = 0
                        self.first_heard = self.loaded(rooms[c])[1]
                        if self.hush(rooms[c], group):
                            rec["hushed"] = True
                            self._save_head()
                        else:
                            held |= {r["uuid"] for r in group}
                    elif who == "theirs":              # it goes on, where it was started: a room that the test brought there leaves first
                        for r in group:
                            if r["uuid"] == c or r["coord"] == rooms[c]["coord"] or self.moved(r):
                                self.leave([r])
                                continue
                            self.tried(r, "BecomeCoordinatorOfStandaloneGroup")
                            r["done"] = False
                            if self.playing(r):
                                held.add(r["uuid"])
                    elif self.clock() - self.began > LATE_S and all(r["mute"] or not (r.get("back") or self.moved(r)) for r in group) and all(u in rooms for u in self.with_(c)):
                        self.first_heard = None        # nobody can say whose it is, and nobody can hear it: stopped, so that they can all be heard again
                        self.loaded(rooms[c])          # (no answer: not now)
                        if not self.hush(rooms[c]):
                            held |= {r["uuid"] for r in group}
                        self.log("sonos test: music that nobody could hear, not known whose: stopped")
                    else:
                        held |= {r["uuid"] for r in group}
            except Exception:                          # noqa: BLE001 (no answer: it may play)
                held |= {r["uuid"] for r in group}
                if rec.get("passes", 0) > 2:           # it stays silent: the others leave it, so they can be heard again
                    for r in group:
                        if r["uuid"] != c and not self.moved(r):
                            self.tried(r, "BecomeCoordinatorOfStandaloneGroup")
                            r["done"] = False
                            try:
                                if not self.playing(r):
                                    held.discard(r["uuid"])
                            except Exception:          # noqa: BLE001
                                pass
        rec["passes"] = rec.get("passes", 0) + 1
        left = self.unmute()                       # whoever is at home hears their speakers again first
        rec["built"] = rec.get("built") and all(r.get("done") or self.alone(r) for r in rec["rooms"])   # one had to leave its group since
        if not rec["built"]:
            rec["tries"] = rec.get("tries", 0) + (not left)
            rec["built"] = self.rebuild(held)
        if left or not (rec.get("built") or (rec["tries"] >= 5 and self.clock() - self.began > 600)):   # (a room that comes back in ten minutes joins its group again)
            return left, False
        if rec["owe"]:                                 # all is back: watched for that long, and then it is over
            rec["after"] = rec.get("after") or self.clock() + LATE_S
        else:
            rec["after"] = rec.get("after") or self.clock() + JOIN_S
        if self.clock() < rec["after"]:
            for r in rec["rooms"]:                     # a room that joined only now, on an old command of the test's or of ours
                c = lead[r["uuid"]]
                if c != r["coord"] and c != r["uuid"] and not self.alone(r) and (r.get("told") or c in (rec["own_lead"], rec["lead_was"], lead.get(rec["own_lead"]))):
                    r["done"] = False
            return [], False
        if rec.get("built") and rec.get("looks", 0) < 3:   # a last look: a room that leaves late hands its queue to another one, which was done already
            for r in rec["rooms"]:
                try:
                    if not self.alone(r) and (lead[r["uuid"]] != r["coord"] or "load" in r and not self.as_saved(r)):
                        r["done"] = False
                except Exception:                      # noqa: BLE001 (no answer: not known)
                    r["done"] = False
            if not all(r.get("done") or self.alone(r) for r in rec["rooms"]):
                rec.update(built=False, looks=rec.get("looks", 0) + 1, after=0)
                return [], False
        self.kept_list = not self.lists_gone()
        return [], True if not self.kept_list and rec.get("built") and not any(r.get("unknown") for r in rec["rooms"]) else "part"

    def leave(self, rooms):                            # a person's now: a bit each, as Puffs counts them
        for r in rooms:
            self.rec["theirs"] |= 1 << self.rec["rooms"].index(r)

    def stay(self, rooms):                             # a person has grouped these: that stays
        for r in rooms:
            self.rec["moved"] |= 1 << self.rec["rooms"].index(r)
        self._save_head()

    def moved(self, r) -> bool:
        return bool(self.rec["moved"] >> self.rec["rooms"].index(r) & 1)

    def theirs(self, r) -> bool:
        return bool(self.rec["theirs"] >> self.rec["rooms"].index(r) & 1)

    def alone(self, r) -> bool:                        # that, or it was with one that is
        return self.theirs(r) or self.moved(r) or any((self.theirs(c) and not c.get("unknown")) or self.moved(c) for c in self.rec["rooms"] if c["uuid"] == r["coord"])

    def unmute(self) -> list[str]:
        left = []
        for r in self.rec["rooms"]:
            if r["mute"] or r.get("back"):
                continue
            ok = False
            for _ in range(2):
                if ok:
                    break
                try:
                    ok = not self.muted(r)
                    if not ok and not self.clear(r):
                        break
                    if not ok:
                        self.tried(r, "SetMute", "RenderingControl", [("Channel", "Master"), ("DesiredMute", 0)])
                        ok = not self.muted(r)
                except Exception:                      # noqa: BLE001
                    pass
            r["back"] = ok
            if not ok:
                left.append(r["name"])
        return left

    def all_as_saved(self) -> bool:                    # every room, a person's too; no answer: not known, so no
        if self.rec["phase"] == "S":
            return True
        for _ in range(3):
            try:
                lead = self.where()
                return all(lead[r["uuid"]] == r["coord"] and ("load" not in r or self.as_saved(r)) for r in self.rec["rooms"])
            except Exception:                          # noqa: BLE001
                self.sleep(1)
        return False

    def as_saved(self, r) -> bool:
        q = r["load"]
        return self.queue(r) == (q["songs"], q["first"]) and (not q["uri"].startswith("x-rincon-queue:" + r["uuid"]) or not q["songs"] or q["track"] < 1
                                                              or self.ask(r, "GetPositionInfo").get("Track") == str(q["track"]))

    def not_ours(self, r) -> bool:
        name = self.name_at(r)
        if not name:
            r["unsure"] = r.get("unsure", 0) + 1
            if r["unsure"] < 5:
                raise ValueError("no word whose it is")   # asked again
        r["unknown"] = not name                        # it may be the test's or a person's: said, and its group is put back all the same
        return not self.tests_own(name)

    def reload(self, r) -> bool:
        q = r["load"]
        now = self.queue(r)
        here = self.rec["phase"] not in "SMA"          # whichever room: a leader that leaves hands it on
        uri = self.ask(r, "GetMediaInfo")["CurrentURI"]
        if uri and uri != q["uri"] and not uri.startswith(("x-rincon-queue:", "x-rincon:")) and fnv(uri.encode()) != self.rec["own_first"] \
                and (not here or uri.startswith(ROOMS_OWN) or self.not_ours(r)):
            self.leave([r])                            # the TV, or a station: somebody chose that since
            return True
        own = bool(self.rec["own_first"]) and now[1] == self.rec["own_first"]
        other = now != (q["songs"], q["first"]) or (own and not r.get("fresh"))
        if other and now[0] and not own and not self.old_queue(now[1]):   # somebody chose that since: never replaced, unless it is surely the test's
            if not here or now[1] == self.rec["p_first"] or self.rec["own_first"] or self.not_ours(r):
                self.leave([r])
                return True
        if other:
            if self.playing(r):
                return False
            self.ask(r, "RemoveAllTracksFromQueue")
            if q["songs"]:
                if not q["list"].startswith("SQ:"):
                    return False
                self.ask(r, "AddURIToQueue", args=[("EnqueuedURI", "file:///jffs/settings/savedqueues.rsq#" + q["list"][3:]), ("EnqueuedURIMetaData", ""),
                                                   ("DesiredFirstTrackNumberEnqueued", 0), ("EnqueueAsNext", 0)])
                if self.queue(r) != (q["songs"], q["first"]):
                    return False
            r["fresh"] = True
        uri = self.ask(r, "GetMediaInfo")["CurrentURI"]
        if uri.startswith(ROOMS_OWN) and uri != q["uri"]:   # the TV came on just now
            self.leave([r])
            return True
        if q["uri"] and (other or uri != q["uri"]):
            self.ask(r, "SetAVTransportURI", args=[("CurrentURI", q["uri"]), ("CurrentURIMetaData", q["meta"])])
        if self.ask(r, "GetTransportSettings")["PlayMode"] != q["mode"]:
            self.ask(r, "SetPlayMode", args=[("NewPlayMode", q["mode"])])
        if not q["uri"].startswith("x-rincon-queue:" + r["uuid"]) or not q["songs"] or q["track"] < 1:
            return True
        for k in range(6):                             # looked at again: a command may be lost, and not every song can be wound
            p = self.ask(r, "GetPositionInfo")
            song = p.get("Track") == str(q["track"])
            if k == 5 or (song and (secs(q["pos"]) < 0 or abs(secs(p.get("RelTime", "")) - secs(q["pos"])) <= 2)):
                return song
            if not song:
                self.tried(r, "Seek", args=[("Unit", "TRACK_NR"), ("Target", q["track"])])
            if secs(q["pos"]) >= 0:
                self.tried(r, "Seek", args=[("Unit", "REL_TIME"), ("Target", q["pos"])])

    def rebuild(self, held) -> bool:
        rooms, ok = self.rec["rooms"], not held
        try:
            lead = self.where()
            for r in rooms:
                if self.moved(r) and lead[r["uuid"]] != r["uuid"]:   # they put it with another one: its own queue has to wait for them
                    r["done"] = True
            for r in rooms:
                if r["uuid"] not in held and not self.theirs(r) and not r.get("done") and "load" in r and lead[r["uuid"]] != r["uuid"]:
                    if self.playing(r):                # since the last look somebody has started something
                        return False
                    self.tried(r, "BecomeCoordinatorOfStandaloneGroup")
            for _ in range(10):
                lead = self.where()
                if all(r["uuid"] in held or r.get("done") or self.theirs(r) or "load" not in r or lead[r["uuid"]] == r["uuid"] for r in rooms):
                    break
                self.sleep(.3)
            for r in rooms:
                if r["uuid"] not in held and not self.theirs(r) and not r.get("done") and "load" in r:   # done: never touched again
                    try:
                        r["done"] = lead[r["uuid"]] == r["uuid"] and self.reload(r)
                        ok &= r["done"]
                    except Exception:                  # noqa: BLE001
                        ok = False
            for r in rooms:
                if r["uuid"] not in held and "load" not in r and not r.get("done") and not self.alone(r) and lead[r["uuid"]] != r["coord"]:
                    if r["coord"] in held:             # that one may still play
                        continue
                    if self.playing(r):
                        ok = False
                        continue
                    r["told"] = True
                    self.tried(r, "SetAVTransportURI", args=[("CurrentURI", "x-rincon:" + r["coord"]), ("CurrentURIMetaData", "")])
            for _ in range(10):
                lead = self.where()
                for r in rooms:
                    r["done"] = r.get("done") or ("load" not in r and lead[r["uuid"]] == r["coord"])
                if all(self.alone(r) or r["done"] or lead[r["uuid"]] == r["coord"] for r in rooms):
                    return ok
                self.sleep(.3)
        except Exception:                              # noqa: BLE001
            pass
        return False

    def look_unread(self):
        """A record that can't be read: which rooms the test had muted isn't known. So nothing is changed, and the muted ones are named."""
        muted, silent = [], 0
        zones = self.s.topology(fresh=True)
        for z in zones:
            try:
                muted += [z["name"]] * self.muted(z)
            except Exception:                          # noqa: BLE001
                silent += 1
        if not zones or silent:
            self.at = self.clock() - SILENT_S + 30     # not known yet: asked again
            return
        self.unread = False
        self.path.replace(self.path.with_suffix(".bad"))
        self.log(f"sonos test: with a record that can't be read, {len(muted)} rooms are muted; nothing was changed")
        if muted and self.notice:
            self.notice("A speaker is muted", f"Puffs may have left {', '.join(muted)} muted after a speaker test. Turn it up on the speaker or in the Sonos app if you didn't mute it.")

    def lists_left(self):
        """A run's helper playlist that couldn't be deleted: tried again now and then, till it is gone. (Puffs begins no run before.)"""
        if self.rec or not self.left_path.exists() or self.clock() < self.left_next:
            return
        self.left_next = self.clock() + LEFT_S
        zones, still = self.s.topology(fresh=True), []
        for line in self.left_path.read_text().splitlines():
            tid, *own = line.split() or [""]
            self.left_own = set(own) or {z["uuid"] for z in zones}   # (an older version's line names no rooms)
            rooms = [z for z in zones if z["uuid"] in self.left_own]
            if tid and not (rooms and self.lists_gone(tid, rooms)):
                still.append(line)
        if still:
            self.left_path.write_text("\n".join(still) + "\n")
        else:
            self.left_path.unlink()
            self.log("sonos test: the helper playlist is gone too")

    def lists_gone(self, tid="", rooms=()) -> bool:
        title, rooms = f"<dc:title>{LIST}{tid or self.rec['id']}</dc:title>", rooms or self.rec["rooms"]
        for _ in range(17):
            for r in rooms:
                try:
                    o = self.ask(r, "Browse", "ContentDirectory", [("ObjectID", "SQ:"), ("BrowseFlag", "BrowseDirectChildren"), ("Filter", "dc:title"),
                                                                    ("StartingIndex", 0), ("RequestedCount", 200), ("SortCriteria", "")])
                    got = o["Result"]
                    break
                except Exception:                      # noqa: BLE001
                    continue
            else:
                return False
            if title not in got:
                return "TotalMatches" in o and int(o["TotalMatches"]) <= int(o.get("NumberReturned", -1))   # (not seen among all of them)
            ids = re.findall(r'<container id="(SQ:\d+)"', got[:got.index(title)])
            if not ids or not any(self.tried(r, "DestroyObject", "ContentDirectory", [("ObjectID", html.escape(ids[-1]))]) for r in rooms):
                return False
        return False
