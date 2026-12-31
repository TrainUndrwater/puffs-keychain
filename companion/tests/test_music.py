"""The Music app's bridge side (puffs_sonos): controls, recents logging/dedupe/replay,
service detection, room selection, album art and the voice paths. A pretend set of
Sonos speakers answers the SOAP calls; no network, made-up rooms and playlists."""
import html
import json
import re
import struct
import sys
import tempfile
import unittest
from unittest import mock
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_sonos as ps  # noqa: E402

SPOT_URI = "x-rincon-cpcontainer:1006206cspotify%3aplaylist%3a37i9dQZF1?sid=12&flags=8300&sn=1"
APPLE_URI = "x-rincon-cpcontainer:1006206cplaylist%3apl.u-abc?sid=204&flags=8300&sn=2"
ALBUM_URI = "x-rincon-cpcontainer:1004206calbum%3a1440?sid=204&flags=8300&sn=2"


def didl(title, cls="object.container.playlistContainer", art="/getaa?s=1&u=x", creator="", album="", desc=""):
    return ('<DIDL-Lite xmlns:dc="http://purl.org/dc/elements/1.1/" xmlns:upnp="urn:schemas-upnp-org:metadata-1-0/upnp/" '
            'xmlns:r="urn:schemas-rincon-com:metadata-1-0/" xmlns="urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/">'
            f'<item id="1" parentID="-1"><dc:title>{html.escape(title)}</dc:title><upnp:class>{cls}</upnp:class>'
            f'<dc:creator>{html.escape(creator)}</dc:creator><upnp:album>{html.escape(album)}</upnp:album>'
            f'<upnp:albumArtURI>{html.escape(art)}</upnp:albumArtURI><desc>{desc}</desc></item></DIDL-Lite>')


TOPOLOGY = ('<ZoneGroupState><ZoneGroups>'
            '<ZoneGroup Coordinator="RINCON_K" ID="g1"><ZoneGroupMember UUID="RINCON_K" '
            'Location="http://10.9.9.11:1400/xml/device_description.xml" ZoneName="Kitchen"/></ZoneGroup>'
            '<ZoneGroup Coordinator="RINCON_L" ID="g2"><ZoneGroupMember UUID="RINCON_L" '
            'Location="http://10.9.9.12:1400/xml/device_description.xml" ZoneName="Living Room"/>'
            '<ZoneGroupMember UUID="RINCON_S" Location="http://10.9.9.13:1400/xml/device_description.xml" '
            'ZoneName="Living Room" Invisible="1"/></ZoneGroup>'
            '</ZoneGroups></ZoneGroupState>')


class FakeSonos:
    """Answers like the speakers would; records every call."""
    def __init__(self):
        self.calls = []
        self.state = {"10.9.9.11": "STOPPED", "10.9.9.12": "PLAYING"}
        self.mode = {"10.9.9.11": "NORMAL", "10.9.9.12": "NORMAL"}
        self.vol = {"10.9.9.11": 20, "10.9.9.12": 30}
        self.favs = [("Kids Dance Party", APPLE_URI), ("Road Trip", SPOT_URI)]
        self.lead = None   # set to {uuid: coordinator uuid} once a room joins or leaves
        self.queue = {"10.9.9.11": ["old1", "old2"], "10.9.9.12": ["q1"]}
        self.refuse_containers = False
        self.lag, self.lag_left, self.reported = 0, 0, None   # reads that still show the old groups   # 11 Dec: this household's speakers won't queue Apple albums
        self.loaded = {"10.9.9.11": True, "10.9.9.12": True}   # has a transport URI to play
        self.tv = set()       # rooms whose "playing" is a TV over HDMI (x-sonos-htastream)
        self.refuse = set()   # links AddURIToQueue says 500 to (UPnP 800), as Sonos did 11 Dec
        self.media = {}       # ip -> CurrentURI override for GetMediaInfo

    UUID = {"10.9.9.11": "RINCON_K", "10.9.9.12": "RINCON_L"}
    NAME = {"RINCON_K": ("Kitchen", "10.9.9.11"), "RINCON_L": ("Living Room", "10.9.9.12")}

    def topology(self):
        lead = self.lead
        if self.lag_left:   # Sonos reports a regroup a moment late
            self.lag_left -= 1
            lead = self.reported
        if lead is None:
            return TOPOLOGY
        groups = {}
        for u, c in lead.items():
            groups.setdefault(c, []).append(u)
        xml = "".join(f'<ZoneGroup Coordinator="{c}" ID="{c}">' + "".join(
            f'<ZoneGroupMember UUID="{u}" Location="http://{self.NAME[u][1]}:1400/x.xml" ZoneName="{self.NAME[u][0]}"/>'
            for u in us) + "</ZoneGroup>" for c, us in groups.items())
        return f"<ZoneGroupState><ZoneGroups>{xml}</ZoneGroups></ZoneGroupState>"

    def __call__(self, method, url, body=None, headers=None, timeout=2.0):
        ip = re.match(r"http://([\d.]+)", url).group(1)
        if method == "GET":
            return (200, b"JPEGDATA", {}) if "getaa" in url else (404, b"", {})
        if method == "SUBSCRIBE":
            self.calls.append((ip, "SUBSCRIBE", headers))
            return 200, b"", {"SID": f"uuid:sub-{ip}"}
        action = headers["SOAPACTION"].strip('"').split("#")[1]
        args = dict(re.findall(r"<(\w+)>(.*?)</\1>", body.decode().split(f"<u:{action}", 1)[1]))
        self.calls.append((ip, action, args))
        out = {}
        def fault(code):
            return 500, (f'<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body><s:Fault>'
                         f'<faultcode>s:Client</faultcode><faultstring>UPnPError</faultstring><detail>'
                         f'<UPnPError xmlns="urn:schemas-upnp-org:control-1-0"><errorCode>{code}</errorCode>'
                         f'</UPnPError></detail></s:Fault></s:Body></s:Envelope>').encode(), {}
        member = self.lead and self.lead.get(self.UUID[ip]) != self.UUID[ip]
        if member and action in ("AddURIToQueue", "RemoveTrackRangeFromQueue", "RemoveAllTracksFromQueue",
                                 "Play", "Pause", "Next", "Previous", "Seek", "SetPlayMode"):
            return fault(800)   # a group member: only the coordinator takes these (Sonos says 800)
        if action == "AddURIToQueue":
            u = html.unescape(args["EnqueuedURI"])
            if u in self.refuse or (self.refuse_containers and u.startswith("x-rincon-cpcontainer:")):
                return fault(800)
            q = self.queue.setdefault(ip, [])
            n = 3 if u.startswith("x-rincon-cpcontainer:") else 1   # an album: 3 songs; a song: itself
            out = {"FirstTrackNumberEnqueued": str(len(q) + 1), "NumTracksAdded": str(n)}
            q += [u] * n
        elif action == "RemoveTrackRangeFromQueue":
            st, n = int(args["StartingIndex"]), int(args["NumberOfTracks"])
            del self.queue[ip][st - 1:st - 1 + n]
        elif action == "RemoveAllTracksFromQueue":
            self.queue[ip] = []
        elif action == "Browse" and args.get("ObjectID") == "Q:0":
            items = "".join(f'<item id="Q:0/{i + 1}" parentID="Q:0" restricted="true"><res protocolInfo="sonos.com-http:*:audio/mp4:*">'
                            f'{html.escape(u)}</res><dc:title>Song {i + 1}</dc:title><upnp:class>object.item.audioItem.musicTrack'
                            f'</upnp:class></item>' for i, u in enumerate(self.queue.get(ip, [])))
            out = {"Result": ps.DIDL_OPEN + items + "</DIDL-Lite>",
                   "NumberReturned": str(min(1, len(self.queue.get(ip, [])))),
                   "TotalMatches": str(len(self.queue.get(ip, [])))}
        elif action == "Play" and not (self.loaded.get(ip) and (self.queue.get(ip) or self.loaded[ip] == "stream")):
            return fault(701)
        elif action == "SetAVTransportURI" and not args["CurrentURI"].startswith("x-rincon:"):
            self.loaded[ip] = True if args["CurrentURI"].startswith("x-rincon-queue:") else "stream"
        if out or action in ("AddURIToQueue", "RemoveTrackRangeFromQueue", "RemoveAllTracksFromQueue"):
            pass
        elif action == "GetZoneGroupState":
            out = {"ZoneGroupState": self.topology()}
        elif action == "GetTransportInfo":
            out = {"CurrentTransportState": self.state[ip]}
        elif action == "GetPositionInfo":
            out = {"TrackMetaData": didl("Happy Song", "object.item.audioItem.musicTrack", creator="The Bands",
                                         album="Sunny"), "TrackURI": "x-sonos-http:t1"}
            if ip in self.tv:
                out = {"TrackMetaData": "", "TrackURI": f"x-sonos-htastream:{self.UUID[ip]}:spdif"}
        elif action == "GetMediaInfo":
            out = {"CurrentURI": "x-rincon-queue:RINCON_L#0", "CurrentURIMetaData": ""}
            if ip in self.media:   # e.g. Spotify Connect from the phone app, or nothing at all
                out = {"CurrentURI": self.media[ip], "CurrentURIMetaData": ""}
            if ip in self.tv:
                out = {"CurrentURI": f"x-sonos-htastream:{self.UUID[ip]}:spdif", "CurrentURIMetaData": ""}
        elif action == "GetTransportSettings":
            out = {"PlayMode": self.mode[ip]}
        elif action == "SetPlayMode":
            self.mode[ip] = args["NewPlayMode"]
        elif action == "SetAVTransportURI" and args["CurrentURI"].startswith("x-rincon:"):
            self.lead = self.lead or {u: u for u in self.NAME}
            self.reported, self.lag_left = dict(self.lead), self.lag
            self.lead[self.UUID[ip]] = args["CurrentURI"][9:]
        elif action == "BecomeCoordinatorOfStandaloneGroup":
            self.lead = self.lead or {u: u for u in self.NAME}
            self.reported, self.lag_left = dict(self.lead), self.lag
            me = self.UUID[ip]
            if self.lead[me] == me:   # the leader leaves: the others keep the music
                rest = [u for u, c in self.lead.items() if c == me and u != me]
                for u in rest:
                    self.lead[u] = rest[0]
            self.lead[me] = me
        elif action == "Play":
            self.state[ip] = "PLAYING"
        elif action == "Pause":
            self.state[ip] = "PAUSED_PLAYBACK"
        elif action == "GetVolume":
            out = {"CurrentVolume": str(self.vol[ip])}
        elif action == "GetGroupVolume":   # the group's: about the members' average, as Sonos reports it
            lead = self.lead or {u: u for u in self.NAME}
            me = self.UUID[ip]
            ips = [i for i, u in self.UUID.items() if lead.get(u) == me]
            out = {"CurrentVolume": str(round(sum(self.vol[i] for i in ips) / max(1, len(ips))))}
        elif action == "GetMute":
            out = {"CurrentMute": str(int(ip in getattr(self, "mute", ())))}
        elif action == "SetVolume":
            self.vol[ip] = int(args["DesiredVolume"])
        elif action == "Browse" and args.get("ObjectID") != "Q:0":
            items = "".join(
                f'<item id="FV:2/{i}"><dc:title>{t}</dc:title><res>{html.escape(u)}</res>'
                f'<r:resMD>{html.escape(didl(t))}</r:resMD><upnp:albumArtURI>/getaa?f={i}</upnp:albumArtURI></item>'
                for i, (t, u) in enumerate(self.favs))
            out = {"Result": '<DIDL-Lite xmlns:dc="http://purl.org/dc/elements/1.1/" xmlns:upnp="urn:schemas-upnp-org:'
                             'metadata-1-0/upnp/" xmlns:r="urn:schemas-rincon-com:metadata-1-0/" xmlns="urn:schemas-'
                             f'upnp-org:metadata-1-0/DIDL-Lite/">{items}</DIDL-Lite>'}
        inner = "".join(f"<{k}>{html.escape(v)}</{k}>" for k, v in out.items())
        return 200, (f'<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body>'
                     f'<u:{action}Response xmlns:u="x">{inner}</u:{action}Response></s:Body></s:Envelope>').encode(), {}

    def actions(self, ip=None):
        return [a for i, a, _ in self.calls if ip in (None, i)]


def bmp(w, h, rgb=(255, 0, 0)):
    import struct
    row = (w * 3 + 3) & ~3
    data = b"".join(bytes([rgb[2], rgb[1], rgb[0]]) * w + b"\0" * (row - w * 3) for _ in range(h))
    return b"BM" + struct.pack("<IHHI", 54 + len(data), 0, 0, 54) + \
        struct.pack("<IiiHHIIiiII", 40, w, h, 1, 24, 0, len(data), 0, 0, 0, 0) + data


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.fake = FakeSonos()
        self.t = [1000.0]
        self.logs = []
        self.s = ps.Sonos({"sonos_hosts": ["10.9.9.11"], "sonos_ask_first": []}, self.logs.append, http=self.fake, discover=lambda: [],
                          state_path=Path(self.tmp.name) / "music.json", clock=lambda: self.t[0],
                          images=lambda data, size, via: bmp(size, size))

    def tearDown(self):
        self.tmp.cleanup()


class Rooms(Base):
    def test_topology_skips_invisible_satellites(self):
        names = [z["name"] for z in self.s.topology()]
        self.assertEqual(names, ["Kitchen", "Living Room"])
        self.assertEqual(self.s.zone("living")["ip"], "10.9.9.12")   # loosely, by part of the name

    def test_topology_is_cached(self):
        self.s.topology()
        n = self.fake.actions().count("GetZoneGroupState")
        self.s.topology()
        self.assertEqual(self.fake.actions().count("GetZoneGroupState"), n)
        self.t[0] += 31
        self.s.topology()
        self.assertEqual(self.fake.actions().count("GetZoneGroupState"), n + 1)

    def test_select_room_is_saved(self):
        self.s.select("kitchen")
        self.assertEqual(self.s.room()["name"], "Kitchen")
        saved = json.loads((Path(self.tmp.name) / "music.json").read_text())
        self.assertEqual(saved["room"], "Kitchen")
        with self.assertRaises(ps.SonosError):
            self.s.select("Garage")

    def test_room_defaults_to_one_playing(self):
        self.s.poll(self.s.zone("Living Room"))
        self.assertEqual(self.s.room()["name"], "Living Room")

    def test_everywhere_joins_the_others(self):
        self.s.select("Kitchen")
        self.s.act("everywhere")
        join = [(i, a) for i, a, a2 in self.fake.calls if a == "SetAVTransportURI"]
        self.assertIn(("10.9.9.12", "SetAVTransportURI"), join)
        args = [c[2] for c in self.fake.calls if c[1] == "SetAVTransportURI"][0]
        self.assertEqual(args["CurrentURI"], "x-rincon:RINCON_K")


class Controls(Base):
    def setUp(self):
        super().setUp()
        self.s.select("Kitchen")

    def test_play_pause_toggle_next(self):
        self.assertEqual(self.s.act("play")["state"], "playing")
        self.assertEqual(self.s.act("pause")["state"], "paused")
        self.assertEqual(self.s.act("toggle")["state"], "playing")
        self.s.act("next")
        self.assertIn("Next", self.fake.actions("10.9.9.11"))

    def test_volume_set_up_down_clamped(self):
        self.assertEqual(self.s.act("vol", "15")["volume"], 15)
        self.assertEqual(self.s.act("volume_up")["volume"], 21)
        self.assertEqual(self.s.act("volume_down", 100)["volume"], 0)
        self.assertEqual(self.s.act("vol", "300")["volume"], 45)   # the limit

    def test_shuffle_and_repeat_modes(self):
        now = self.s.act("shuffle", "1")
        self.assertTrue(now["shuffle"])
        self.assertEqual(now["repeat"], "off")
        now = self.s.act("repeat", "all")
        self.assertEqual(self.fake.mode["10.9.9.11"], "SHUFFLE")
        now = self.s.act("repeat", "one")
        self.assertEqual((now["shuffle"], now["repeat"]), (True, "one"))
        self.assertEqual(self.fake.mode["10.9.9.11"], "SHUFFLE_REPEAT_ONE")
        now = self.s.act("shuffle_off")
        self.assertEqual(self.fake.mode["10.9.9.11"], "REPEAT_ONE")
        with self.assertRaises(ps.SonosError):
            self.s.act("repeat", "twice")

    def test_now_playing_fields(self):
        now = self.s.now_playing()
        self.assertEqual((now["room"], now["title"], now["artist"], now["album"]),
                         ("Kitchen", "Happy Song", "The Bands", "Sunny"))
        self.assertTrue(now["art"])   # an id the keychain asks /music/art for
        self.assertIn(now["art"], self.s.art_urls)
        self.assertTrue(self.s.art_urls[now["art"]][0].startswith("http://10.9.9.11:1400/getaa"))

    def test_unknown_room_or_action(self):
        with self.assertRaises(ps.SonosError):
            self.s.act("play", room="Attic")
        with self.assertRaises(ps.SonosError):
            self.s.act("dance")


class Services(unittest.TestCase):
    def test_service_detection(self):
        self.assertEqual(ps.service_of(SPOT_URI), "spotify")
        self.assertEqual(ps.service_of(APPLE_URI), "apple")
        self.assertEqual(ps.service_of("x-rincon-cpcontainer:abc", "<desc>SA_RINCON52231_X_#Svc52231-0-Token</desc>"),
                         "apple")
        self.assertEqual(ps.service_of("x-rincon-cpcontainer:abc", "<desc>SA_RINCON3079_X_#Svc3079-0-Token</desc>"),
                         "spotify")
        self.assertEqual(ps.service_of("x-file-cifs://nas/x.mp3"), "other")

    def test_kind_detection(self):
        self.assertEqual(ps.kind_of(APPLE_URI, "object.container.playlistContainer"), "playlist")
        self.assertEqual(ps.kind_of(ALBUM_URI), "album")
        self.assertEqual(ps.kind_of("x-x", "object.container.album.musicAlbum"), "album")
        self.assertEqual(ps.kind_of("x-sonosapi-stream:s123?sid=254"), "station")

    def test_play_modes_round_trip(self):
        for flags, mode in ps.PLAY_MODES.items():
            self.assertEqual(ps.MODE_FLAGS[mode], flags)


class Recents(Base):
    def event(self, ip, uri, title, state="PLAYING"):
        lc = ('<Event xmlns="urn:schemas-upnp-org:metadata-1-0/AVT/" xmlns:r="urn:schemas-rincon-com:metadata-1-0/">'
              f'<InstanceID val="0"><TransportState val="{state}"/>'
              f'<r:EnqueuedTransportURI val="{html.escape(uri)}"/>'
              f'<r:EnqueuedTransportURIMetaData val="{html.escape(didl(title))}"/></InstanceID></Event>')
        body = ('<e:propertyset xmlns:e="urn:schemas-upnp-org:event-1-0"><e:property><LastChange>'
                f'{html.escape(lc)}</LastChange></e:property></e:propertyset>').encode()
        self.s.on_notify(f"uuid:sub-{ip}", body)

    def setUp(self):
        super().setUp()
        self.s.event_url = "http://10.9.9.2:5000/sonos"
        for z in self.s.topology():
            self.s.subscribe(z)

    def test_subscription_has_callback(self):
        sub = [h for i, a, h in self.fake.calls if a == "SUBSCRIBE"][0]
        self.assertEqual(sub["CALLBACK"], "<http://10.9.9.2:5000/sonos>")

    def test_new_playlist_is_logged_newest_first_and_deduped(self):
        self.event("10.9.9.11", APPLE_URI, "Kids Dance Party")
        self.t[0] += 60
        self.event("10.9.9.12", SPOT_URI, "Road Trip")
        self.event("10.9.9.12", SPOT_URI, "Road Trip")     # the same event again: no new entry
        titles = [r["title"] for r in self.s.state["recents"]]
        self.assertEqual(titles, ["Road Trip", "Kids Dance Party"])
        self.t[0] += 60
        self.event("10.9.9.11", SPOT_URI, "Road Trip")     # played again elsewhere: moves to the top once
        self.event("10.9.9.12", APPLE_URI, "Kids Dance Party")
        titles = [r["title"] for r in self.s.state["recents"]]
        self.assertEqual(titles, ["Kids Dance Party", "Road Trip"])
        rec = self.s.state["recents"][0]
        self.assertEqual((rec["kind"], rec["service"]), ("playlist", "apple"))
        self.assertIn("Kids Dance Party", rec["meta"])     # enough to play it again
        saved = json.loads((Path(self.tmp.name) / "music.json").read_text())
        self.assertEqual(len(saved["recents"]), 2)

    def test_capped(self):
        for i in range(40):
            self.event("10.9.9.11", f"x-rincon-cpcontainer:1006206cplaylist{i}?sid=204", f"List {i}")
        self.assertEqual(len(self.s.state["recents"]), ps.RECENTS_MAX)
        self.assertEqual(self.s.state["recents"][0]["title"], "List 39")

    def test_unknown_sid_ignored(self):
        self.s.on_notify("uuid:someone-else", b"<x/>")
        self.assertEqual(self.s.state["recents"], [])

    def test_replay_plays_where_it_last_played(self):
        # 11 Dec: a Recent item plays where it played before
        self.event("10.9.9.12", SPOT_URI, "Road Trip")
        rid = self.s.state["recents"][0]["id"]
        self.assertEqual(self.s.state["recents"][0]["room"], "Living Room")
        self.s.select("Kitchen")
        self.fake.calls.clear()
        entry, now = self.s.play_recent(rid=rid)
        acts = self.fake.actions("10.9.9.12")
        for a in ("AddURIToQueue", "RemoveTrackRangeFromQueue", "SetAVTransportURI", "Play"):
            self.assertIn(a, acts)
        self.assertNotIn("AddURIToQueue", self.fake.actions("10.9.9.11"))
        self.assertNotIn("RemoveAllTracksFromQueue", acts)   # never cleared before the new songs are in
        self.assertEqual(self.fake.queue["10.9.9.12"], [SPOT_URI] * 3)   # the old songs went after
        add = [c[2] for c in self.fake.calls if c[1] == "AddURIToQueue"][0]
        self.assertEqual(html.unescape(add["EnqueuedURI"]), SPOT_URI)
        setu = [c[2] for c in self.fake.calls if c[1] == "SetAVTransportURI"][0]
        self.assertEqual(setu["CurrentURI"], "x-rincon-queue:RINCON_L#0")
        self.assertEqual(now["room"], "Living Room")
        self.assertEqual(self.s.room_name(), "Living Room")   # the keychain follows: chip and errors name it

    def test_replay_in_the_chosen_room(self):
        # Puffs names the room Music controls: a Recent from the Living Room plays in the Kitchen, on its own
        self.event("10.9.9.12", SPOT_URI, "Road Trip")
        rid = self.s.state["recents"][0]["id"]
        self.assertEqual(self.s.state["recents"][0]["room"], "Living Room")
        self.fake.calls.clear()
        entry, now = self.s.play_recent(rid=rid, room="Kitchen")
        self.assertIn("AddURIToQueue", self.fake.actions("10.9.9.11"))
        self.assertNotIn("AddURIToQueue", self.fake.actions("10.9.9.12"))
        self.assertEqual(now["room"], "Kitchen")
        self.assertEqual(self.s.room_name(), "Kitchen")
        self.assertIsNone(self.fake.lead)   # never regrouped: no room joined or left
        self.assertNotIn("SetVolume", self.fake.actions())
        self.assertNotIn("SetGroupVolume", self.fake.actions())

    def test_replay_room_gone_uses_the_selected_room(self):
        self.event("10.9.9.12", SPOT_URI, "Road Trip")
        r = self.s.state["recents"][0]
        r["room"], r["room_uuid"] = "Garage", "RINCON_GONE"
        self.s.select("Kitchen")
        entry, now = self.s.play_recent(rid=r["id"])
        self.assertEqual(now["room"], "Kitchen")

    def test_a_wish_sent_twice_is_the_same(self):   # 30 Dec: "toggle" sent twice undid itself
        self.s.select("Living Room")
        for want, lead in ((True, "RINCON_L"), (False, "RINCON_K")):
            for _ in range(2):
                self.s.toggle_room("Kitchen", want=want)
                self.assertEqual(self.fake.lead["RINCON_K"], lead)

    def test_recent_keeps_the_whole_group_and_replays_on_it(self):
        # 11 Dec: it played on Office and several others; Recent said only "Office"
        self.s.select("Living Room")
        self.s.toggle_room("Kitchen")
        self.event("10.9.9.12", SPOT_URI, "Road Trip")
        r = self.s.state["recents"][0]
        self.assertEqual([g["name"] for g in r["group"]], ["Living Room", "Kitchen"])
        out = self.s.recents_out(play_info=True)["items"][0]
        self.assertEqual(out["room"], "Living Room")
        self.assertEqual(out["rooms"], "Living Room, Kitchen")
        self.assertEqual(out["group"], "Living Room|Kitchen")
        self.s.toggle_room("Kitchen")                     # apart again
        self.fake.calls.clear()
        self.assertEqual(self.fake.lead["RINCON_K"], "RINCON_K")
        self.s.play_recent(rid=r["id"])
        self.assertEqual(self.fake.lead["RINCON_K"], "RINCON_L")   # back together, then played
        self.assertNotIn("SetVolume", self.fake.actions())
        self.assertNotIn("SetGroupVolume", self.fake.actions())
        self.assertEqual(self.fake.state["10.9.9.12"], "PLAYING")

    def test_group_replay_skips_rooms_that_are_gone(self):
        self.event("10.9.9.12", SPOT_URI, "Road Trip")
        r = self.s.state["recents"][0]
        r["group"] = [{"name": "Living Room", "uuid": "RINCON_L"}, {"name": "Garage", "uuid": "RINCON_GONE"}]
        self.s.play_recent(rid=r["id"])
        self.assertEqual(self.fake.state["10.9.9.12"], "PLAYING")

    def test_rooms_label(self):
        g = lambda *n: [{"name": x} for x in n]
        self.assertEqual(ps.rooms_label(g("Office")), "Office")
        self.assertEqual(ps.rooms_label(g("Office", "Bedroom")), "Office, Bedroom")
        self.assertEqual(ps.rooms_label(g("Office", "Bedroom", "Move", "Sideboard", "Den")), "Office + 4")
        self.assertEqual(ps.rooms_label(g("Living Room Speakers", "Primary Bedroom")), "Living Room Speakers + 1")
        self.assertEqual(ps.rooms_label([]), "")

    def test_recents_out_names_the_room(self):
        self.event("10.9.9.12", SPOT_URI, "Road Trip")
        self.assertEqual(self.s.recents_out()["items"][0]["room"], "Living Room")

    def test_station_plays_directly(self):
        self.s.select("Kitchen")
        self.s.play_entry({"uri": "x-sonosapi-stream:s1?sid=254", "meta": "", "title": "Radio",
                           "kind": "station", "service": "other"}, self.s.room())
        self.assertNotIn("AddURIToQueue", self.fake.actions())

    def test_seeded_from_favorites_when_empty(self):
        rec = self.s.recents()
        self.assertEqual([r["title"] for r in rec], ["Kids Dance Party", "Road Trip"])
        self.assertEqual(rec[1]["service"], "spotify")
        out = self.s.recents_out()
        self.assertEqual(out["items"][0]["ago"], "Favorite")

    def test_recents_out_puts_the_playing_one_first(self):
        # 11 Dec: the playing entry (equalizer) sat second, under an older playlist
        self.event("10.9.9.12", SPOT_URI, "Road Trip")
        self.s.select("Living Room")
        rec = self.s.recents()
        newer = dict(rec[0], id="zz", uri="x-rincon-cpcontainer:other", title="Cinema mix", t=rec[0]["t"] + 60)
        self.s.recents = lambda: [newer] + rec
        out = self.s.recents_out()["items"]
        self.assertEqual(out[0]["title"], "Road Trip")
        self.assertTrue(out[0]["playing"])
        self.assertEqual(out[1]["title"], "Cinema mix")

    def test_find_by_loose_name(self):
        self.s.recents()
        self.assertEqual(self.s.find("the dance party playlist")["title"], "Kids Dance Party")
        self.assertIsNone(self.s.find("jazz"))

    def test_recents_out_marks_the_one_playing(self):
        self.event("10.9.9.12", SPOT_URI, "Road Trip")
        self.t[0] += 7200
        self.s.select("Living Room")
        out = self.s.recents_out()
        self.assertEqual(out["room"], "Living Room")
        self.assertTrue(out["items"][0]["playing"])
        self.assertEqual(out["items"][0]["ago"], "2 h ago")


class Art(Base):
    def test_rgb565_sizes(self):
        aid = self.s.art_id("http://10.9.9.11:1400/getaa?s=1&u=x")
        self.assertEqual(len(self.s.art(aid, "140")), 140 * 140 * 2)
        self.assertEqual(len(self.s.art(aid, "64")), 64 * 64 * 2)
        bg = self.s.art(aid, "bg")
        self.assertEqual(len(bg), 156 * 156 * 2)
        red = self.s.art(aid, "64")[:2]
        self.assertEqual(int.from_bytes(red, "little"), 0xF800)           # little-endian RGB565
        self.assertLess(int.from_bytes(bg[:2], "little") >> 11, 31)        # the backdrop is dimmed

    def test_backdrop_blurred_smooth(self):
        # 11 Dec: blurrier, no blocks: three box blurs, then dithered RGB565
        n = 40
        px = [((255, 255, 255) if x >= n // 2 else (0, 0, 0)) for y in range(n) for x in range(n)]
        b = ps.box_blur(px, n, 4)
        row = [b[20 * n + x][0] for x in range(n)]
        self.assertTrue(all(row[i] <= row[i + 1] for i in range(n - 1)))   # a soft ramp, monotonic
        self.assertGreater(row[n // 2 - 4], 10)
        self.assertLess(row[n // 2 + 3], 245)                               # the edge spread wide
        flat = ps.rgb565_dithered([(100, 100, 100)] * (n * n), n, 0.42)
        self.assertEqual(len(flat), n * n * 2)
        self.assertGreater(len(set(flat[i:i + 2] for i in range(0, 64, 2))), 1)   # dithered, not one flat value
        self.assertEqual(ps.ART_SIZES["bg"], (156, 8, 0.42))

    def test_cover_edge_cropped(self):
        # 11 Dec: a white frame baked into a cover showed under the rounded corners
        self.assertEqual(ps.art_with_margin(220), 230)   # 5 px off each side (2%, at least 4)
        self.assertEqual(ps.art_with_margin(80), 88)
        self.assertEqual(ps.art_with_margin(600), 624)   # 2%
        n = 228
        px = [((255, 255, 255) if x < 4 or y < 4 or x >= n - 4 or y >= n - 4 else (200, 100, 0))
              for y in range(n) for x in range(n)]
        out = ps.crop_center(px, n, 220)
        self.assertEqual(len(out), 220 * 220)
        self.assertNotIn((255, 255, 255), out)            # no frame left
        asked = []
        self.s.images = lambda data, size, via: asked.append(size) or bmp(size, size)
        aid = self.s.art_id("http://10.9.9.11:1400/getaa?s=1&u=frame")
        self.assertEqual(len(self.s.art(aid, "220")), 220 * 220 * 2)
        self.assertEqual(asked, [230])                    # made larger, then cropped

    def test_unknown_id_or_size(self):
        self.assertIsNone(self.s.art("nope", "140"))
        aid = self.s.art_id("http://10.9.9.11:1400/getaa?s=1")
        self.assertIsNone(self.s.art(aid, "999"))

    def test_track_art_failing_falls_back_to_the_album_or_playlist(self):
        # on the keychain (11 Dec): a track's own picture 404'd, so nothing ever showed
        aid = self.s.art_id("http://10.9.9.11:1400/nothing-here", "http://10.9.9.11:1400/getaa?s=1&u=album")
        self.assertEqual(len(self.s.art(aid, "220")), 220 * 220 * 2)

    def test_now_playing_offers_the_recent_entry_art_as_fallback(self):
        self.s.state["recents"] = [{"id": "r1", "uri": "x", "title": "Sunny", "art": "http://10.9.9.11:1400/getaa?a=1"}]
        self.s.select("Kitchen")
        now = self.s.now_playing()
        self.assertIn("http://10.9.9.11:1400/getaa?a=1", self.s.art_urls[now["art"]])

    def test_failure_is_logged_without_addresses_and_not_retried_at_once(self):
        aid = self.s.art_id("http://10.9.9.11:1400/nothing-here")
        self.assertIsNone(self.s.art(aid, "140"))
        self.assertTrue(any("no picture (HTTP 404" in l for l in self.logs))
        self.assertFalse(any("10.9.9" in l for l in self.logs if "picture" in l))
        n = len(self.fake.calls) + len(self.logs)
        self.assertIsNone(self.s.art(aid, "140"))                  # within a minute: not fetched again
        self.assertEqual(len(self.fake.calls) + len(self.logs), n)
        self.t[0] += ps.ART_RETRY + 1
        self.assertIsNone(self.s.art(aid, "140"))
        self.assertEqual(sum("no picture" in l for l in self.logs), 2)

    def test_sized_url_templates_are_filled_in(self):
        seen = []
        self.s.http = lambda m, url, *a: (seen.append(url), (200, b"JPEG", {}))[1]
        self.assertTrue(self.s.art(self.s.art_id("https://img.example/a/{w}x{h}bb.{f}"), "64"))
        self.assertEqual(seen, ["https://img.example/a/600x600bb.jpg"])

    def test_bmp_reader_top_down_and_bottom_up(self):
        w, h, px = ps.read_bmp(bmp(3, 2, (1, 2, 3)))
        self.assertEqual((w, h, px[0]), (3, 2, (1, 2, 3)))


class Voice(Base):
    def test_fast_commands(self):
        for said, act in (("Pause", "pause"), ("pause the music.", "pause"), ("Next!", "next"),
                          ("skip this song", "next"), ("Louder", "volume_up"), ("turn it down please", "volume_down"),
                          ("What's playing?", "whats_playing"), ("resume", "resume")):
            self.assertEqual(ps.fast_command(said), act, said)
        for said in ("pause my mail watch", "what's the next step", "play the dance party playlist", "louder than that?"
                     " no", "stop"):
            self.assertIsNone(ps.fast_command(said), said)

    def test_spoken_lines(self):
        now = {"room": "Kitchen", "container": "Kids Dance Party", "title": "Happy Song", "artist": "The Bands",
               "state": "playing", "volume": 40, "shuffle": True, "repeat": "one"}
        self.assertEqual(ps.spoken("play_recent", now), "Kids Dance Party, playing in the Kitchen.")
        self.assertEqual(ps.spoken("pause", now), "Paused in the Kitchen.")
        self.assertEqual(ps.spoken("volume_up", now), "Volume 40.")
        self.assertEqual(ps.spoken("whats_playing", now), "Happy Song by The Bands, in the Kitchen.")
        self.assertEqual(ps.spoken("repeat_one", now), "Repeating this song.")
        self.assertEqual(ps.spoken("whats_playing", dict(now, state="paused")), "Nothing's playing in the Kitchen.")

    def test_card(self):
        # the chat's compact card (16 Dec): the song, the artist, the service and the group
        c = ps.card({"room": "Bedroom", "container": "Kids Dance Party", "title": "Happy Song", "artist": "The Bands",
                     "art": "abc", "svc": "Spotify", "rooms_label": "Bedroom + 5", "state": "playing",
                     "pos": 61, "dur": 200})
        self.assertEqual(c, {"music": 1, "title": "Happy Song", "artist": "The Bands", "svc": "Spotify",
                             "rooms": "Bedroom + 5", "room": "Bedroom", "art": "abc", "state": "playing",
                             "pos": 61, "dur": 200})
        c = ps.card({"room": "Kitchen", "container": "Radio 1"})      # a station with no song: its name
        self.assertEqual((c["title"], c["artist"], c["rooms"]), ("Radio 1", "", "Kitchen"))

    def test_volume_answers_have_no_card(self):
        for a in ("set_volume", "volume_up", "volume_down", "vol", "louder", "quieter"):
            self.assertFalse(ps.wants_card(a), a)
        for a in ("resume", "play", "pause", "next", "whats_playing", "play_recent"):
            self.assertTrue(ps.wants_card(a), a)

    def test_tool_one_round_trip(self):
        import puffs_tools
        tools = puffs_tools.Tools.__new__(puffs_tools.Tools)
        tools.sonos = self.s
        tools.log_activity = lambda *a: None
        self.s.recents()
        out, err = tools.run("music", {"action": "play_recent", "room": "kitchen", "query": "dance party",
                                       "volume": 0})
        self.assertFalse(err, out)
        self.assertEqual(out, "Kids Dance Party, playing in the Kitchen.")
        self.assertEqual(tools.music_said, out)
        self.assertEqual(tools.music_card["room"], "Kitchen")
        out, err = tools.run("music", {"action": "play_recent", "room": "", "query": "polka", "volume": 0})
        self.assertTrue(err)
        self.assertIsNone(tools.music_said)

    def test_tool_definition(self):
        import puffs_tools
        d = next(t for t in puffs_tools.TOOL_DEFS if t["name"] == "music")
        self.assertIn("play_recent", d["input_schema"]["properties"]["action"]["enum"])


class BridgeRoutes(unittest.TestCase):
    """The keychain's routes go through the same token check as Watching."""
    SRC = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()

    def test_routes_need_the_token(self):
        i = self.SRC.index("def do_GET")
        get = self.SRC[i:self.SRC.index("def do_POST", i)]
        self.assertLess(get.index("if not self._authorized()"), get.index('path.startswith("/music")'))
        j = self.SRC.index("if self.path.partition(\"?\")[0] in MUSIC_POST")
        self.assertIn("if not self._authorized()", self.SRC[j:j + 200])

    def test_brain_ends_the_turn_after_music(self):
        self.assertIn('all(c.name == "music" for c in calls)', self.SRC)
        self.assertIn("yield \"say\", music", self.SRC)

    def test_test_bridge_has_no_sonos(self):
        self.assertIn('if cfg.get("sonos") and not TEST_ONLY:', self.SRC)


if __name__ == "__main__":
    unittest.main()


class Speakers(Base):
    """Multi-select (11 Dec): tick several rooms and they all play what's on."""
    def test_tick_adds_a_room_to_the_music_and_untick_removes_it(self):
        self.s.select("Living Room")
        self.s.toggle_room("Kitchen")
        self.assertEqual(self.fake.lead["RINCON_K"], "RINCON_L")
        sel = [r["name"] for r in self.s.rooms() if r["selected"]]
        self.assertEqual(sorted(sel), ["Kitchen", "Living Room"])
        kitchen = next(r for r in self.s.rooms() if r["name"] == "Kitchen")
        self.assertEqual(kitchen["line"], "Playing with Living Room")
        self.s.toggle_room("Kitchen")
        self.assertEqual(self.fake.lead["RINCON_K"], "RINCON_K")
        self.assertEqual([r["name"] for r in self.s.rooms() if r["selected"]], ["Living Room"])

    def test_removing_the_leader_keeps_the_music_on_the_others(self):
        self.s.select("Living Room")
        self.s.toggle_room("Kitchen")
        now = self.s.toggle_room("Living Room")
        self.assertEqual(self.fake.lead["RINCON_K"], "RINCON_K")
        self.assertEqual(now["room"], "Kitchen")          # the keychain follows the music

    # 31 Dec: a room that joins what plays comes in at the group's volume, the ring's number, set before it joins
    def sends(self):
        return [(self.fake.UUID[ip], a.get("DesiredVolume", "join")) for ip, n, a in self.fake.calls if n in ("SetVolume", "SetAVTransportURI")]

    def plays_at(self, living, kitchen):
        self.s.select("Living Room")
        self.fake.state["10.9.9.12"] = "PLAYING"
        self.fake.vol.update({"10.9.9.12": living, self.ip("RINCON_K"): kitchen})
        self.fake.calls.clear()

    def ip(self, uuid):
        return next(i for i, u in self.fake.UUID.items() if u == uuid)

    def test_a_joining_room_takes_the_groups_volume_first(self):
        for how in (lambda: self.s.toggle_room("Kitchen", want=True), lambda: self.s.act("everywhere"), lambda: self.s.bring("Kitchen", "Living Room")):
            for kitchen in (3, 40):
                self.setUp()
                self.plays_at(20, kitchen)
                how()
                self.assertEqual([x for x in self.sends() if x[0] == "RINCON_K"], [("RINCON_K", "20"), ("RINCON_K", "join")])
                self.assertEqual(self.fake.vol["10.9.9.12"], 20)
                self.assertFalse({"SetGroupVolume", "SetMute"} & set(self.fake.actions()))

    def test_its_own_limit_holds_and_quiet_music_leaves_it(self):
        self.plays_at(90, 3)
        self.s.toggle_room("Kitchen", want=True)
        self.assertEqual(self.sends()[0], ("RINCON_K", str(self.s.room_cap("Kitchen"))))
        self.setUp()
        self.plays_at(20, 40)
        self.fake.state["10.9.9.12"] = "PAUSED_PLAYBACK"
        self.s.toggle_room("Kitchen", want=True)
        self.assertEqual(self.sends(), [("RINCON_K", "join")])

    def test_a_join_that_fails_puts_its_volume_back(self):
        self.plays_at(20, 7)
        with mock.patch.object(self.s, "join", side_effect=ps.SonosError("no")), self.assertRaises(ps.SonosError):
            self.s.toggle_room("Kitchen", want=True)
        self.assertEqual(self.sends(), [("RINCON_K", "20"), ("RINCON_K", "7")])

    def test_ticks_wait_for_sonos_to_report_the_new_group(self):
        # 11 Dec: Sonos grouped it, the tick didn't move (read before Sonos reported it)
        waits = []
        self.s.sleep = waits.append
        self.s.select("Living Room")
        self.fake.lag = 2
        self.s.toggle_room("Kitchen")
        self.assertEqual(sorted(r["name"] for r in self.s.rooms() if r["selected"]), ["Kitchen", "Living Room"])
        self.assertEqual(waits, [0.25, 0.25])
        waits.clear()
        self.fake.lag = 99   # never reported: gives up after 8 reads
        self.s.toggle_room("Kitchen")
        self.assertEqual(len(waits), 8)

    def test_unticking_the_leader_waits_until_the_others_follow_someone_else(self):
        waits = []
        self.s.sleep = waits.append
        self.s.select("Living Room")
        self.s.toggle_room("Kitchen")
        self.fake.lag = 3   # the leader shows as alone at once; the others still follow it in stale reads
        now = self.s.toggle_room("Living Room")
        self.assertEqual(len(waits), 3)
        self.assertEqual(now["room"], "Kitchen")
        self.assertEqual([r["name"] for r in self.s.rooms() if r["selected"]], ["Kitchen"])

    def test_the_last_room_pauses_instead_of_leaving(self):
        self.s.select("Living Room")
        self.s.toggle_room("Living Room")
        self.assertNotIn("BecomeCoordinatorOfStandaloneGroup", self.fake.actions())
        self.assertEqual(self.fake.state["10.9.9.12"], "PAUSED_PLAYBACK")

    def test_playing_line(self):
        live = next(r for r in self.s.rooms() if r["name"] == "Living Room")
        self.assertEqual(live["line"], "Idle")             # nothing polled yet
        self.s.select("Living Room")
        self.s.now_playing()
        live = next(r for r in self.s.rooms() if r["name"] == "Living Room")
        self.assertTrue(live["line"].startswith("Playing · "))


class Volumes(Base):
    def test_members_carry_their_own_volume(self):
        self.s.select("Living Room")
        self.s.toggle_room("Kitchen")
        self.fake.vol.update({"10.9.9.11": 20, "10.9.9.12": 30})
        now = self.s.now_playing()
        self.assertEqual({m["name"]: m["volume"] for m in now["members"]}, {"Living Room": 30, "Kitchen": 20})

    def test_master_moves_every_speaker_so_the_balance_holds(self):
        # Each speaker by its own SetVolume (each keeps its own limit), in proportion; a number they said, by the same amount
        self.s.select("Living Room")
        self.s.toggle_room("Kitchen")
        self.fake.vol.update({"10.9.9.11": 20, "10.9.9.12": 30})
        self.fake.calls.clear()
        self.s.act("set_volume", 35)
        self.assertNotIn("SetGroupVolume", self.fake.actions())
        self.assertEqual(self.fake.vol, {"10.9.9.11": 30, "10.9.9.12": 40})   # 10 apart, as before
        self.fake.vol.update({"10.9.9.11": 20, "10.9.9.12": 30})
        self.s.act("vol", 35, came=25)
        self.assertEqual(self.fake.vol, {"10.9.9.11": 28, "10.9.9.12": 42})   # 2 to 3
        self.fake.vol.update({"10.9.9.11": 2, "10.9.9.12": 20})
        self.s.act("volume_down", 6)
        self.assertEqual(self.fake.vol, {"10.9.9.11": 1, "10.9.9.12": 9})     # quieter: nobody to 0

    def test_one_drag_keeps_the_balance_it_began_with(self):
        self.s.select("Living Room")
        self.s.toggle_room("Kitchen")
        self.fake.vol.update({"10.9.9.11": 20, "10.9.9.12": 30})
        for v in (7, 3, 1, 0, 2, 25):
            self.s.act("vol", v, drag=4, came=25)
        self.assertEqual(self.fake.vol, {"10.9.9.11": 20, "10.9.9.12": 30})
        self.fake.calls.clear()
        self.s.act("vol", 12, drag=4, came=25)
        self.assertEqual([a for _, a, _ in self.fake.calls if a in ("GetVolume", "GetMute")].count("GetMute"), 0)   # read once a drag

    def test_a_muted_room_stays(self):
        self.s.select("Living Room")
        self.s.toggle_room("Kitchen")
        self.fake.vol.update({"10.9.9.11": 20, "10.9.9.12": 30})
        self.fake.mute = {"10.9.9.11"}
        self.s.act("vol", 35, came=25)
        self.assertEqual(self.fake.vol, {"10.9.9.11": 20, "10.9.9.12": 42})

    def test_one_speaker_alone(self):
        self.s.select("Living Room")
        self.s.toggle_room("Kitchen")
        self.s.speaker_volume("Kitchen", 14)
        self.assertEqual(self.fake.vol, {"10.9.9.11": 14, "10.9.9.12": 30})
        with self.assertRaises(ps.SonosError):
            self.s.speaker_volume("Garage", 10)


class Discovery(Base):
    """11 Dec: the bridge under launchd couldn't use SSDP (multicast blocked), so it never
    found the speakers. It now remembers them and falls back to asking known devices."""
    def test_found_speakers_are_remembered_for_next_time(self):
        self.s.topology()
        saved = json.loads((Path(self.tmp.name) / "music.json").read_text())
        self.assertEqual(sorted(saved["hosts"]), ["10.9.9.11", "10.9.9.12"])

    def test_a_restart_uses_the_remembered_ones_without_searching(self):
        (Path(self.tmp.name) / "music.json").write_text(json.dumps({"hosts": ["10.9.9.12"], "recents": []}))
        searched = []
        s = ps.Sonos({}, self.logs.append, http=self.fake, discover=lambda: searched.append(1) or [],
                     state_path=Path(self.tmp.name) / "music.json", clock=lambda: self.t[0])
        self.assertEqual(len(s.topology()), 2)
        self.assertEqual(searched, [])

    def test_searches_when_the_remembered_ones_are_gone(self):
        (Path(self.tmp.name) / "music.json").write_text(json.dumps({"hosts": ["10.9.9.99"], "recents": []}))
        orig = self.fake
        def http(method, url, *a, **k):
            if "10.9.9.99" in url:
                raise OSError("gone")
            return orig(method, url, *a, **k)
        s = ps.Sonos({}, self.logs.append, http=http, discover=lambda: ["10.9.9.11"],
                     state_path=Path(self.tmp.name) / "music.json", clock=lambda: self.t[0])
        self.assertEqual(len(s.topology()), 2)
        self.assertNotIn("10.9.9.99", s.state["hosts"])

    def test_nobody_answering_is_logged_once(self):
        s = ps.Sonos({}, self.logs.append, http=self.fake, discover=lambda: [],
                     state_path=Path(self.tmp.name) / "music.json", clock=lambda: self.t[0])
        s.topology(); self.t[0] += 60; s.topology(fresh=True)
        self.assertEqual(sum("no Sonos speakers answered" in l for l in self.logs), 1)

    def test_default_discovery_falls_back_from_ssdp(self):
        from unittest import mock
        with mock.patch.object(ps, "ssdp_discover", return_value=[]), \
             mock.patch.object(ps, "arp_discover", return_value=["10.9.9.11"]) as arp:
            self.assertEqual(ps.discover_default(), ["10.9.9.11"])
            arp.assert_called_once()

    def test_arp_reader_skips_broadcast_and_multicast(self):
        from unittest import mock
        table = ("? (10.9.9.11) at 0:e:58:aa:bb:cc on en0 ifscope [ethernet]\n"
                 "? (10.9.9.255) at ff:ff:ff:ff:ff:ff on en0 ifscope [ethernet]\n"
                 "? (224.0.0.251) at 1:0:5e:0:0:fb on en0 ifscope permanent [ethernet]\n"
                 "? (10.9.9.40) at (incomplete) on en0 ifscope [ethernet]\n")
        asked = []
        class R:
            def __init__(self, url): asked.append(url)
            def __enter__(self): return self
            def __exit__(self, *a): return False
            def read(self, n): return b"<modelName>Sonos One</modelName>"
        with mock.patch.object(ps.subprocess, "run", return_value=mock.Mock(stdout=table)), \
             mock.patch.object(ps.urllib.request, "urlopen", lambda url, timeout: R(url)):
            self.assertEqual(ps.arp_discover(), ["10.9.9.11"])
        self.assertEqual(asked, ["http://10.9.9.11:1400/xml/device_description.xml"])

    def test_blocked_network_says_what_to_allow(self):
        (Path(self.tmp.name) / "music.json").write_text(json.dumps({"hosts": ["10.9.9.11"], "recents": []}))
        def http(*a, **k):
            raise ps.urllib.error.URLError(OSError(65, "No route to host"))
        s = ps.Sonos({}, self.logs.append, http=http, discover=lambda: [],
                     state_path=Path(self.tmp.name) / "music.json", clock=lambda: self.t[0])
        s.topology()
        text = "\n".join(self.logs)
        self.assertIn("No route to host", text)
        self.assertIn("Local Network", text)
        self.assertNotIn("10.9.9.11", text)


class DirectKeychain(Base):
    """11 Dec: the keychain talks to the speakers itself. The bridge hands it the
    speakers' addresses, the Recent list with play info, and shrinks pictures by link."""
    def test_art_by_link_only_for_known_speakers(self):
        self.s.topology()
        ok = self.s.art_for_url("http://10.9.9.11:1400/getaa?s=1&u=x")
        self.assertTrue(ok)
        self.assertEqual(len(self.s.art(ok, "220")), 220 * 220 * 2)
        for bad in ("http://10.9.9.99:1400/getaa?s=1", "http://10.9.9.11:80/x", "https://evil.example/a.jpg",
                    "http://10.9.9.11.evil.example:1400/x", "file:///etc/passwd", ""):
            self.assertEqual(self.s.art_for_url(bad), "", bad)

    def test_outside_link_only_if_the_speakers_gave_it(self):
        """16 Dec: a Sonos Radio station's art is an https link; the keychain sends that
        link and the bridge refused it. Now it's served when the bridge has that exact link."""
        u = "https://sonosradio.imgix.net/station-images/x.png?w=200&mark=https%3A%2F%2Fcdn.example%2Fc.jpg"
        self.assertEqual(self.s.art_for_url(u), "")                       # not seen: refused, no fetch
        aid = self.s.art_id(u)                                            # the speakers' metadata gave it
        self.assertEqual(self.s.art_for_url(u), aid)
        self.assertEqual(self.s.art_for_url(u + "x"), "")                 # exact link only
        self.assertEqual(self.s.art_for_url(u.replace("&", "&amp;")), aid)    # as a speaker's metadata may spell it
        self.assertEqual(self.s.art_for_url("https://evil.example/a.jpg"), "")

    def test_remembered_hosts_count_as_known(self):
        self.s.state["hosts"] = ["10.9.9.11"]
        self.assertTrue(self.s.art_for_url("http://10.9.9.11:1400/getaa?s=1"))

    def test_recents_carry_play_info_and_stop_at_16(self):
        self.s.state["recents"] = [{"id": f"r{i}", "uri": f"x-rincon-cpcontainer:{i}?sid=204", "title": f"List {i}",
                                    "meta": f"<DIDL-Lite>{i}</DIDL-Lite>", "t": 1000} for i in range(30)]
        out = self.s.recents_out(limit=16, play_info=True)
        self.assertEqual(len(out["items"]), 16)
        self.assertEqual(out["items"][0]["uri"], "x-rincon-cpcontainer:0?sid=204")
        self.assertEqual(out["items"][0]["meta"], "<DIDL-Lite>0</DIDL-Lite>")
        self.assertNotIn("uri", self.s.recents_out()["items"][0])   # the voice side doesn't need it

    def test_play_info_reaches_the_keychain_untouched(self):
        import puffs_bridge
        meta = '<DIDL-Lite><dc:title>Café — “mix”</dc:title></DIDL-Lite>'
        out = puffs_bridge.music_device({"items": [{"title": "Café — mix", "uri": "x?sid=204", "meta": meta}],
                                         "hosts": ["10.9.9.11"]})
        self.assertEqual(out["items"][0]["meta"], meta)          # exactly as Sonos wants it back
        self.assertEqual(out["items"][0]["title"], "Café — mix")  # accents and dashes: Music's fonts have them
        self.assertEqual(out["hosts"], ["10.9.9.11"])

    def test_music_text_is_what_musics_fonts_hold(self):
        # 27 Dec: a title with a curly apostrophe showed a box; the keychain's sp_device_text keeps the same letters
        import puffs_bridge
        t = "what’s “wrong” — with… é ñ ø\u00a0me \U0001F3B5 日本\u2020\u00ad"
        self.assertEqual(puffs_bridge.music_text(t), "what’s “wrong” — with… é ñ ø\u00a0me")
        self.assertEqual(puffs_bridge.music_device({"title": "Renée"})["title"], "Renée")
        kept = {cp for cp in range(0x20, 0x3000) if not 0xD800 <= cp < 0xE000 and puffs_bridge.music_text("a" + chr(cp) + "a") == "a" + chr(cp) + "a"}
        want = set(range(0x20, 0x7F)) | (set(range(0xA0, 0x100)) - {0xAD}) | {0x2013, 0x2014, 0x2022, 0x2026} | set(range(0x2018, 0x201E))
        self.assertEqual(kept, want)

    def test_summary_route_sends_hosts_and_art_route_takes_a_link(self):
        src = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
        self.assertIn("dict(sonos.summary(), hosts=sonos.hosts_known())", src)
        self.assertIn('aid = sonos.art_for_url(u) if u else arg("id")', src)
        self.assertIn("sonos.recents_out(limit=16, play_info=True)", src)


class PlayFix(Base):
    """11 Dec: a Recent replay cleared the queue, the add was refused (500), and every
    Play after it said 500 (UPnP 701: nothing loaded). Replays add first; Play recovers."""
    ALBUM = "x-rincon-cpcontainer:00040000album%3a1650183273?sid=204&flags=0&sn=1"
    META = ('<DIDL-Lite><item id="00040000album%3a1650183273" parentID="-1" restricted="true"><dc:title>Piano</dc:title>'
            '<upnp:class>object.container.album.musicAlbum</upnp:class><desc id="cdudn" nameSpace="urn:schemas-rincon-com:'
            'metadata-1-0/">SA_RINCON52231_X_#Svc52231-0-Token</desc></item></DIDL-Lite>')

    def entry(self):
        return {"id": "r1", "uri": self.ALBUM, "meta": self.META, "title": "Piano", "kind": "album", "service": "apple", "t": 999}

    def test_refused_replay_leaves_the_queue_alone(self):
        self.s.topology()
        self.fake.refuse = {self.ALBUM, "x-rincon-cpcontainer:1004206calbum%3a1650183273?sid=204&flags=0&sn=1".replace("flags=0", "flags=8300"),
                            "x-rincon-cpcontainer:1004206calbum%3a1650183273"}
        with self.assertRaises(ps.SonosError) as e:
            self.s.play_entry(self.entry(), self.s.zone("Kitchen"))
        self.assertIn("UPnP 800", str(e.exception))
        self.assertEqual(self.fake.queue["10.9.9.11"], ["old1", "old2"])
        self.assertNotIn("Play", self.fake.actions("10.9.9.11"))

    def test_refused_link_retried_in_the_queueable_form(self):
        self.s.topology()
        self.fake.refuse = {self.ALBUM}
        self.s.play_entry(self.entry(), self.s.zone("Kitchen"))
        adds = [c[2] for c in self.fake.calls if c[1] == "AddURIToQueue"]
        self.assertEqual(html.unescape(adds[1]["EnqueuedURI"]), "x-rincon-cpcontainer:1004206calbum%3a1650183273?sid=204&flags=8300&sn=1")
        self.assertIn('item id="1004206calbum%3a1650183273"', html.unescape(adds[1]["EnqueuedURIMetaData"]))
        self.assertEqual(self.fake.state["10.9.9.11"], "PLAYING")
        self.assertTrue(any("queueable form" in l for l in self.logs))

    def test_queue_alt(self):
        self.assertIsNone(ps.queue_alt("x-rincon-cpcontainer:1006206cplaylist%3apl.x?sid=204", ""))
        self.assertEqual(ps.queue_alt("x-rincon-cpcontainer:00040000playlist%3apl.x?sid=204&flags=0&sn=3", "")[0],
                         "x-rincon-cpcontainer:1006206cplaylist%3apl.x?sid=204&flags=8300&sn=3")
        self.assertEqual(len(ps.queue_alts("x-rincon-cpcontainer:00040000playlist%3apl.x?sid=204", "")), 1)   # no sn: bare only
        self.assertIsNone(ps.queue_alt("x-rincon-cpcontainer:00040000album%3a1?sid=12", ""))   # Spotify: not this
        self.assertIsNone(ps.queue_alt("x-sonosapi-stream:s1?sid=254", ""))

    def test_second_form_tried_when_the_first_is_refused_too(self):
        self.s.topology()
        self.fake.refuse = {self.ALBUM, "x-rincon-cpcontainer:1004206calbum%3a1650183273?sid=204&flags=8300&sn=1"}
        self.s.play_entry(self.entry(), self.s.zone("Kitchen"))
        adds = [html.unescape(c[2]["EnqueuedURI"]) for c in self.fake.calls if c[1] == "AddURIToQueue"]
        self.assertEqual(adds[-1], "x-rincon-cpcontainer:1004206calbum%3a1650183273")
        self.assertEqual(self.fake.state["10.9.9.11"], "PLAYING")

    def test_refused_everywhere_plays_the_matching_sonos_favorite(self):
        self.s.topology()
        self.fake.favs = [("Piano", "x-rincon-cpcontainer:1004206calbum%3a1650183273?sid=204&flags=108&sn=1")]
        self.fake.refuse = {self.ALBUM, "x-rincon-cpcontainer:1004206calbum%3a1650183273?sid=204&flags=8300&sn=1",
                            "x-rincon-cpcontainer:1004206calbum%3a1650183273"}
        self.s.play_entry(self.entry(), self.s.zone("Kitchen"))
        adds = [html.unescape(c[2]["EnqueuedURI"]) for c in self.fake.calls if c[1] == "AddURIToQueue"]
        self.assertEqual(adds[-1], "x-rincon-cpcontainer:1004206calbum%3a1650183273?sid=204&flags=108&sn=1")
        self.assertEqual(self.fake.state["10.9.9.11"], "PLAYING")
        self.assertTrue(any("Sonos Favorite" in l for l in self.logs))

    def test_the_account_in_use_now_is_tried_first(self):
        self.s.learn_account("x-sonos-http:song%3a1.mp4?sid=204&flags=8224&sn=5")
        self.assertEqual(self.s.accounts, {"204": "5"})
        alts = ps.queue_alts(self.ALBUM, self.META, self.s.accounts.get("204"))
        self.assertEqual([a for a, _ in alts], [
            "x-rincon-cpcontainer:1004206calbum%3a1650183273?sid=204&flags=8300&sn=5",
            "x-rincon-cpcontainer:1004206calbum%3a1650183273?sid=204&flags=8300&sn=1",
            "x-rincon-cpcontainer:1004206calbum%3a1650183273"])

    def test_replay_in_a_room_now_grouped_goes_to_the_group_leader(self):
        # 11 Dec: Office in a 6-room group. A room that's a member now (grouped in the Sonos
        # app since the list was read) plays on its group's leader; nothing is regrouped.
        self.s.topology()   # read while Kitchen was on its own
        self.fake.lead = {"RINCON_K": "RINCON_L", "RINCON_L": "RINCON_L"}   # then joined to Living Room
        entry = dict(self.entry(), room="Kitchen", room_uuid="RINCON_K")
        self.s.state["recents"] = [entry]
        self.fake.calls.clear()
        self.s.play_recent(rid="r1")
        self.assertNotIn("AddURIToQueue", self.fake.actions("10.9.9.11"))
        self.assertIn("AddURIToQueue", self.fake.actions("10.9.9.12"))
        self.assertEqual(self.fake.state["10.9.9.12"], "PLAYING")
        self.assertFalse({"SetAVTransportURI"} & {a for i, a, x in self.fake.calls
                                                  if i == "10.9.9.11" and str(x.get("CurrentURI", "")).startswith("x-rincon:")})
        self.assertTrue(any("group's leader: Living Room" in l for l in self.logs))

    def test_play_on_a_member_goes_to_the_leader(self):
        self.s.select("Kitchen")
        self.s.topology()
        self.fake.lead = {"RINCON_K": "RINCON_L", "RINCON_L": "RINCON_L"}
        self.fake.state["10.9.9.12"] = "PAUSED_PLAYBACK"
        self.s.act("play")
        self.assertEqual(self.fake.state["10.9.9.12"], "PLAYING")

    def test_songs_kept_and_replayed_one_by_one_when_the_album_is_refused(self):
        self.s.later = lambda secs, fn: fn()
        self.s.topology()
        song = "x-sonos-http:song%3a{}.mp4?sid=204&flags=8232&sn=1"   # as Sonos queued them, 10:42
        self.fake.queue["10.9.9.11"] = [song.format(i) for i in range(1, 4)] + ["x-file-cifs://nas/a.mp3"]
        meta = self.META.replace("<DIDL-Lite>", ps.DIDL_OPEN)
        live = {"enq_uri": self.ALBUM, "enq_meta": meta}
        self.s.note_enqueued(self.s.zone("Kitchen"), live)
        r = self.s.state["recents"][0]
        self.assertEqual([u for u, _ in r["tracks"]], [song.format(i) for i in range(1, 4)])   # streamed songs only
        self.assertIn("<dc:title>Song 1</dc:title>", r["tracks"][0][1])
        self.assertIn('<item id="-1" parentID="-1" restricted="true">', r["tracks"][0][1])
        self.assertNotIn("<desc", r["tracks"][0][1])   # Sonos's own song form has none
        self.assertTrue(r["tracks"][0][1].startswith("<DIDL-Lite"))
        self.assertNotIn("tracks", self.s.recents_out(play_info=True)["items"][0])   # never sent to the keychain
        self.fake.refuse_containers = True
        self.fake.queue["10.9.9.11"] = ["old1"]
        self.s.play_entry(r, self.s.zone("Kitchen"))
        self.assertEqual(self.fake.queue["10.9.9.11"], [song.format(i) for i in range(1, 4)])   # old song gone, all 3 in order
        self.assertEqual(self.fake.state["10.9.9.11"], "PLAYING")
        self.assertTrue(any("queueing its 3 songs" in l for l in self.logs))

    def test_tracks_from_queue_caps(self):
        res = "".join(f'<item id="Q:0/{i}"><res>x-sonos-http:s{i}.mp4?sid=204&amp;sn=1</res></item>' for i in range(80))
        self.assertEqual(len(ps.tracks_from_queue(res)), ps.TRACKS_MAX)

    def test_refused_service_link_says_sign_in_again(self):
        # 11 Dec: the Apple Music sign-in in Sonos had expired; say so
        self.s.topology()
        self.fake.refuse_containers = True
        with self.assertRaises(ps.SonosError) as cm:
            self.s.play_entry(self.entry(), self.s.zone("Kitchen"))
        self.assertEqual(ps.friendly(cm.exception, "/music/play", "", "Kitchen"),
                         "Apple Music didn't respond. Sign in again in the Sonos app")
        self.assertLessEqual(len("Apple Music didn't respond. Sign in again in the Sonos app"), 63)   # the glass's line
        self.assertEqual(ps.service_name("x-sonos-spotify:spotify%3atrack%3a1?sid=12&sn=1"), "Spotify")
        self.assertEqual(ps.service_name("x-rincon-cpcontainer:x?sid=160&sn=1"), "The music service")
        self.assertEqual(ps.service_name("x-sonosapi-stream:s1?sid=254&flags=8224"), "")   # radio
        self.assertEqual(ps.service_name("x-file-cifs://nas/a.mp3"), "")
        e = ps.SonosError("AddURIToQueue: speaker said 500 (UPnP 800)")
        self.assertEqual(ps.friendly(e, "/music/play", "", "Kitchen"), "Couldn't play that on Kitchen")   # no service known

    def test_unanswered_service_link_is_not_blamed_on_sign_in(self):
        self.s.topology()
        e = ps.SonosError("Play: speaker didn't answer (timed out)")
        self.assertEqual(ps.friendly(e, "/music/play"), "The speakers didn't answer")

    def test_friendly_lines(self):
        e = ps.SonosError("AddURIToQueue: speaker said 500 (UPnP 800)")
        self.assertEqual(ps.friendly(e, "/music/play", "", "Cinema"), "Couldn't play that on Cinema")
        self.assertEqual(ps.friendly(e, "/music/act", "toggle", "Cinema"), "Couldn't play on Cinema")
        self.assertEqual(ps.friendly(e, "/music/act", "next", ""), "Couldn't skip")
        self.assertEqual(ps.friendly(ps.SonosError("Play: speaker didn't answer (timed out)"), "/music/act", "play"),
                         "The speakers didn't answer")
        src = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
        self.assertIn('puffs_sonos.friendly(e, path, arg("a"), sonos.room_name())', src)
        self.assertNotIn('return js({"ok": False, "error": device_text(str(e))})', src)

    def test_play_with_nothing_loaded_goes_back_to_the_queue(self):
        self.s.topology()
        self.s.select("Kitchen")
        self.fake.loaded["10.9.9.11"] = False
        now = self.s.act("toggle")
        self.assertEqual(self.fake.state["10.9.9.11"], "PLAYING")
        setu = [c[2] for c in self.fake.calls if c[1] == "SetAVTransportURI"]
        self.assertEqual(setu[-1]["CurrentURI"], "x-rincon-queue:RINCON_K#0")
        self.assertTrue(now["ok"])

    def test_play_with_empty_queue_plays_the_newest_recent(self):
        self.s.topology()
        self.s.select("Kitchen")
        self.s.state["recents"] = [self.entry()]
        self.fake.queue["10.9.9.11"] = []
        self.fake.loaded["10.9.9.11"] = False
        self.s.act("play")
        self.assertEqual(self.fake.state["10.9.9.11"], "PLAYING")
        self.assertEqual(self.fake.queue["10.9.9.11"], [self.ALBUM] * 3)

    def test_play_with_nothing_anywhere_says_why(self):
        self.s.topology()
        self.s.select("Kitchen")
        self.s.state["recents"] = []
        self.fake.favs = []   # no favorites either
        self.fake.queue["10.9.9.11"] = []
        self.fake.loaded["10.9.9.11"] = False
        with self.assertRaises(ps.SonosError) as e:
            self.s.act("play")
        self.assertIn("UPnP 701", str(e.exception))

    def test_no_volume_touched_by_play(self):
        self.s.topology()
        self.fake.loaded["10.9.9.11"] = False
        self.s.select("Kitchen")
        self.s.act("toggle")
        self.assertFalse({"SetVolume", "SetGroupVolume"} & set(self.fake.actions()))


class NotMusic(Base):
    """12 Dec: in bed, no music, and Now playing kept coming up: a TV or line-in
    'plays' too, and that isn't music."""
    def test_tv_playing_is_not_music(self):
        self.fake.tv.add("10.9.9.12")    # Living Room's TV, PLAYING over HDMI
        self.s.poll(self.s.zone("Living Room"))
        self.assertFalse(self.s.any_playing())
        self.assertFalse(next(r for r in self.s.rooms() if r["name"] == "Living Room")["playing"])
        self.assertEqual(self.s.now_playing(self.s.zone("Living Room"))["state"], "stopped")

    def test_real_music_still_counts(self):
        self.s.poll(self.s.zone("Living Room"))
        self.assertTrue(self.s.any_playing())

    def test_is_music(self):
        self.assertTrue(ps.is_music("x-rincon-queue:RINCON_L#0", "x-sonos-http:t1"))
        self.assertTrue(ps.is_music("x-sonos-vli:RINCON_L:1"))         # AirPlay is music
        self.assertFalse(ps.is_music("x-rincon-stream:RINCON_L"))       # line-in
        self.assertFalse(ps.is_music("x-sonos-htastream:RINCON_L:spdif"))
        self.assertFalse(ps.is_music("", ""))


class VolumeCap(Base):
    """The Sonos volume is capped (a guest once turned it all the way up): 45 for every room, one room of its own
    up to 60. Every volume the bridge
    sends is clamped to that speaker's own limit right before the speaker call. Fake speakers only."""
    def sent(self):
        return [int(a["DesiredVolume"]) for _, act, a in self.fake.calls if act in ("SetVolume", "SetGroupVolume")]

    def test_set_volume_clamps(self):
        self.s.select("Living Room")
        self.fake.calls.clear()
        self.s.act("vol", 50)
        self.s.act("set_volume", 100)
        self.s.act("vol", 12)
        self.assertEqual(self.sent(), [45, 45, 12])

    def test_group_volume_never_scales_a_speaker_past_its_limit(self):
        self.s.select("Living Room")
        self.s.toggle_room("Kitchen")
        self.fake.calls.clear()
        self.s.act("vol", 80)
        self.assertNotIn("SetGroupVolume", self.fake.actions())   # each speaker by its own SetVolume
        self.assertEqual(sorted(self.fake.vol.values()), [45, 45])

    def test_group_members_keep_their_own_limits(self):
        self.s.cfg["sonos_volume_max_rooms"] = {"kitchen": 60}   # any case
        self.s.select("Living Room")
        self.s.toggle_room("Kitchen")
        self.assertEqual(self.s.vol_max(), 60)                     # the group's slider reaches the loudest-allowed
        self.s.act("vol", 100)
        self.assertEqual(self.fake.vol, {"10.9.9.11": 60, "10.9.9.12": 45})   # Kitchen 60, Living Room stops at 45
        self.s.act("vol", 10)                                      # quieter moves both down by the same
        self.assertEqual(self.fake.vol, {"10.9.9.11": 17, "10.9.9.12": 3})
        names = {m["name"]: m["max"] for m in self.s.now_playing()["members"]}
        self.assertEqual(names, {"Kitchen": 60, "Living Room": 45})   # the Volume panel's rows

    def test_a_group_speaker_above_its_limit_is_left_alone_by_louder(self):
        self.s.select("Living Room")
        self.s.toggle_room("Kitchen")
        self.fake.vol["10.9.9.12"] = 55   # set in the Sonos app
        self.fake.vol["10.9.9.11"] = 10
        self.fake.calls.clear()
        self.s.act("vol", 40)             # the group (avg 32) up 8: Kitchen takes it all
        self.assertEqual(self.fake.vol, {"10.9.9.11": 25, "10.9.9.12": 55})
        self.assertEqual(self.sent(), [25])

    def test_one_room_above_its_limit_goes_down_from_there(self):
        self.s.select("Living Room")
        self.fake.vol["10.9.9.12"] = 70   # set in the Sonos app, past its 45
        self.s.act("voldown", 6)
        self.assertEqual(self.fake.vol["10.9.9.12"], 64)   # down from where it was, not to 45
        self.s.act("vol", 80)
        self.assertEqual(self.fake.vol["10.9.9.12"], 64)   # louder never raises it
        self.s.act("vol", 30)
        self.assertEqual(self.fake.vol["10.9.9.12"], 30)
        self.s.act("vol", 80)
        self.assertEqual(self.fake.vol["10.9.9.12"], 45)   # below its limit again: the limit as before
        self.assertEqual([ps.vol_from(64, 70, 45), ps.vol_from(80, 70, 45), ps.vol_from(80, 30, 45)], [64, 70, 45])

    def test_one_speaker_clamps_to_its_own(self):
        self.fake.calls.clear()
        self.assertEqual(self.s.speaker_volume("Kitchen", 90), 45)
        self.s.cfg["sonos_volume_max_rooms"] = {"Kitchen": 60}
        self.assertEqual(self.s.speaker_volume("Kitchen", 90), 60)
        self.assertEqual(self.s.speaker_volume("Living Room", 90), 45)
        self.assertEqual(self.sent(), [45, 60, 45])

    def test_relative_steps_stop_at_the_cap(self):
        self.s.select("Living Room")
        self.s.act("vol", 42)
        self.fake.calls.clear()
        self.s.act("volup", 6)
        self.assertEqual(self.sent(), [45])
        self.fake.calls.clear()
        self.s.act("volup", 6)          # already at the cap: nothing sent
        self.assertEqual(self.sent(), [])

    def test_above_the_cap_is_left_alone_by_louder(self):
        self.s.select("Living Room")
        for ip in self.fake.vol:
            self.fake.vol[ip] = 58      # set in the Sonos app
        self.fake.calls.clear()
        self.s.act("louder")
        self.assertEqual(self.sent(), [])
        self.s.act("quieter")           # quieter goes down from where it is (52), not to the limit
        self.assertEqual(self.sent(), [52])

    def test_config_limits_bounded(self):
        self.assertEqual(self.s.vol_max(), 45)
        self.s.cfg["sonos_volume_max"] = 15
        self.assertEqual(self.s.vol_max(), 15)
        self.s.cfg["sonos_volume_max"] = 80
        self.assertEqual(self.s.vol_max(), 60)   # never past SONOS_VOL_CEIL
        self.s.cfg["sonos_volume_max"] = "x"
        self.assertEqual(self.s.vol_max(), 45)
        self.s.cfg["sonos_volume_max"] = 15
        self.s.cfg["sonos_volume_max_rooms"] = {"Kitchen": 99, "Office": "loud", "": 30, "Den": 0}
        self.assertEqual(self.s.room_limits(), {"Kitchen": 60})
        self.fake.vol["10.9.9.12"] = 10   # below the limit, so the limit is what stops it
        self.fake.calls.clear()
        self.s.speaker_volume("Living Room", 20)
        self.assertEqual(self.sent(), [15])

    def test_the_keychain_is_told_the_limits(self):
        self.s.cfg["sonos_volume_max"] = 18
        self.s.cfg["sonos_volume_max_rooms"] = {"Kitchen": 50, "Bad;Name": 50}
        self.s.select("Living Room")
        out = self.s.summary()
        self.assertEqual(out["volume_max"], 18)             # the controlled group's
        self.assertEqual(out["volume_limits"], "18;Kitchen=50")   # every room's, kept on Puffs for the Mac-off way

    def test_plan(self):
        P = ps.vol_plan
        self.assertEqual(P([20, 30], [45, 45], 45), [45, 45])     # the top of the slider: everyone at their limit
        self.assertEqual(P([20, 30], [60, 45], 60), [60, 45])     # a 60 room with a 45 beside it
        self.assertEqual(P([10, 55], [45, 45], 40), [25, 55])     # above its limit (the Sonos app): untouched by louder
        self.assertEqual(P([3, 50], [45, 45], 0), [0, 0])
        self.assertEqual(P([40, 40], [45, 45], 40), [40, 40])
        import random
        rnd = random.Random(2)
        for _ in range(2000):
            n = rnd.randint(2, 6)
            cur = [rnd.randint(0, 70) for _ in range(n)]
            caps = [rnd.choice((45, 60, 15)) for _ in range(n)]
            t = rnd.randint(0, 60)
            new = P(cur, caps, t)
            for a, b, c in zip(cur, new, caps):
                self.assertGreaterEqual(b, 0)
                if b > a:
                    self.assertLessEqual(b, c)                     # louder never past a speaker's own limit
            if t * n >= sum(cur):
                self.assertTrue(all(b >= a for a, b in zip(cur, new)))   # going up lowers no one

    def test_every_speaker_call_is_clamped(self):
        src = (Path(ps.__file__)).read_text()
        self.assertEqual(src.count('"SetGroupVolume"'), 0)   # never: it scales members past their own limits
        self.assertEqual(src.count('"SetVolume"'), 4)        # speaker_volume, set_volume (each member, and one room), a room that joins
        self.assertIn("want, own = self.vol_clamp(level, z[\"name\"]), self._level(z)", src)
        self.assertEqual(src.count("self.vol_clamp(v, "), 2)
        self.assertIn("caps = [self.room_cap(m[\"name\"]) for m in ms]", src)
        self.assertIn("new = vol_group(bal[\"base\"], bal[\"still\"], caps, target, came)", src)
        self.assertIn("target = top if said else max(top, avg)", src)


SPOTIFY_CONNECT = "x-sonos-vli:RINCON_K:2,spotify:e934941535d7b182815bf684e8e1b1e5"


class Resume(Base):
    """16 Dec: a request for music on Sonos started Spotify in the Bedroom; they wanted Play
    on what the Spotify app had going, on the whole group. Fake speakers only."""
    def setUp(self):
        super().setUp()
        self.fake.state = {"10.9.9.11": "PAUSED_PLAYBACK", "10.9.9.12": "PAUSED_PLAYBACK"}
        self.s.topology()

    def changed(self):
        return [a for _, a, _ in self.fake.calls if a in ("AddURIToQueue", "RemoveAllTracksFromQueue",
                "RemoveTrackRangeFromQueue", "SetAVTransportURI", "BecomeCoordinatorOfStandaloneGroup",
                "SetVolume", "SetGroupVolume")]

    def test_spotify_connect_is_resumed_not_replaced(self):
        self.fake.media = {"10.9.9.11": SPOTIFY_CONNECT, "10.9.9.12": ""}
        self.fake.calls.clear()
        now = self.s.resume()
        self.assertEqual([i for i, a, _ in self.fake.calls if a == "Play"], ["10.9.9.11"])
        self.assertEqual(self.changed(), [])                       # no new queue, source or group
        self.assertTrue(now["resumed"])
        self.assertEqual(now["room"], "Kitchen")
        self.assertEqual(ps.spoken("resume", now), "Resuming Happy Song on Kitchen.")

    def test_the_whole_group_resumes_on_its_coordinator(self):
        self.s.select("Living Room")
        self.s.toggle_room("Kitchen")                              # Kitchen plays along with Living Room
        self.fake.state = {"10.9.9.11": "PAUSED_PLAYBACK", "10.9.9.12": "PAUSED_PLAYBACK"}
        self.fake.calls.clear()
        now = self.s.resume()
        self.assertEqual([i for i, a, _ in self.fake.calls if a == "Play"], ["10.9.9.12"])
        self.assertEqual(self.changed(), [])
        self.assertEqual(now["rooms_label"], "Living Room, Kitchen")
        self.assertIn("on Living Room, Kitchen.", ps.spoken("resume", now))

    def test_the_group_that_played_last_wins(self):
        self.fake.media = {"10.9.9.11": SPOTIFY_CONNECT}           # both loaded
        self.s.state["last_group"] = "RINCON_K"
        self.s.select("Living Room")
        self.fake.calls.clear()
        self.s.resume()
        self.assertEqual([i for i, a, _ in self.fake.calls if a == "Play"], ["10.9.9.11"])
        self.assertEqual(self.s.state["room"], "Kitchen")         # the keychain follows it

    def test_one_playing_now_is_kept(self):
        self.fake.state["10.9.9.12"] = "PLAYING"
        self.s.state["last_group"] = "RINCON_K"
        self.fake.calls.clear()
        self.s.resume()
        self.assertEqual([i for i, a, _ in self.fake.calls if a == "Play"], ["10.9.9.12"])

    def test_a_named_room_resumes_its_group(self):
        self.fake.media = {"10.9.9.11": SPOTIFY_CONNECT}
        self.fake.calls.clear()
        self.s.resume(room="Living Room")
        self.assertEqual([i for i, a, _ in self.fake.calls if a == "Play"], ["10.9.9.12"])
        self.assertEqual(self.changed(), [])

    def test_an_empty_queue_or_a_tv_is_not_loaded(self):
        self.fake.queue["10.9.9.12"] = []
        self.fake.tv = {"10.9.9.11"}
        self.fake.media = {"10.9.9.11": "x-sonos-htastream:RINCON_K:spdif"}
        self.fake.calls.clear()
        now = self.s.resume()
        self.assertFalse(now["resumed"])                           # nothing loaded anywhere: as before
        self.assertTrue(ps.spoken("resume", now).startswith("Nothing was loaded"))

    def test_voice_and_quick_commands_resume(self):
        self.assertEqual(ps.fast_command("resume"), "resume")
        for said in ("play music", "Can you go ahead and play some music on my Sonos?", "play some music",
                     "hit play", "resume the music"):
            self.assertEqual(ps.fast_command(said), "resume", said)
        self.assertIsNone(ps.fast_command("play the dance party playlist"))   # a name: Claude searches
        src = (Path(ps.__file__).parent / "puffs_tools.py").read_text()
        self.assertIn('elif action in ("play", "resume"):', src)
        self.assertIn("now = sonos.resume(room=room, ", src)
        self.assertIn("never picks music", src)
        b = (Path(ps.__file__).parent / "puffs_bridge.py").read_text()
        self.assertIn('sonos.resume() if action == "resume" else sonos.act(action)', b)

    def test_named_music_still_searches(self):
        self.fake.calls.clear()
        entry, now = self.s.play_recent(query="Road Trip")
        self.assertEqual(entry["title"], "Road Trip")
        self.assertIn("AddURIToQueue", [a for _, a, _ in self.fake.calls])


class ChatCard(Resume):
    """The chat's music card from a resume, on fake speakers: the group's label, the service, the song."""
    def test_card_from_a_resume(self):
        self.fake.media = {"10.9.9.11": SPOTIFY_CONNECT}
        self.s.state["last_group"] = "RINCON_K"
        now = self.s.resume()
        c = ps.card(now)
        self.assertEqual((c["title"], c["artist"], c["room"], c["rooms"], c["state"]),
                         ("Happy Song", "The Bands", "Kitchen", "Kitchen", "playing"))

    def test_hms(self):
        self.assertEqual([ps.hms(t) for t in ("0:03:21", "1:00:00", "", "NOT_IMPLEMENTED")], [201, 3600, 0, 0])


class CardEveryPath(Base):
    """16 Dec photo: a card with only the old fields (a bridge not yet restarted). Every path that
    makes a chat card makes it from ps.card, with cover, service, group and progress."""
    def test_whats_playing_card_has_every_field(self):
        self.s.select("Living Room")
        self.s.toggle_room("Kitchen")
        c = ps.card(self.s.now_playing())
        for k in ("title", "artist", "svc", "rooms", "room", "art", "state", "pos", "dur"):
            self.assertIn(k, c)
        self.assertNotIn("line", c)
        self.assertEqual(c["rooms"], "Living Room, Kitchen")

    def test_both_paths_use_card(self):
        b = (Path(ps.__file__).parent / "puffs_bridge.py").read_text()
        self.assertIn("puffs_sonos.card(now) if now.get(\"ok\") and puffs_sonos.wants_card(action) else None", b)
        t = (Path(ps.__file__).parent / "puffs_tools.py").read_text()
        self.assertIn("puffs_sonos.card(now) if now.get(\"ok\") and puffs_sonos.wants_card(action) else None", t)


class ArtLog(Base):
    """16 Dec: cover art didn't load. Every /music/art answer says what it sent, or why not."""
    def test_why(self):
        self.assertEqual(ps.art_why(self.s, "", "92", True), "a link this bridge didn't get from the speakers")
        self.assertEqual(ps.art_why(self.s, "abc", "77", False), "a size not served")
        self.assertIn("never gave out", ps.art_why(self.s, "abc", "92", False))
        aid = self.s.art_id("http://10.9.9.11:1400/getaa?x=1")
        self.assertIn("the picture failed", ps.art_why(self.s, aid, "92", False))

    def test_logged(self):
        b = (Path(ps.__file__).parent / "puffs_bridge.py").read_text()
        self.assertIn('log(f"art: {aid or \'(a link)\'} size {s} -> "', b)


class ArtJpeg(Base):
    """20 Dec: covers as JPEGs, and a song's link the bridge has only seen in its own polls."""
    def test_jpeg_side_in_eights_and_smaller(self):
        aid = self.s.art_id("http://10.9.9.11:1400/getaa?j=1")
        for size, side in (("92", 96), ("176", 176)):
            j = self.s.art(aid, size, jpg=True)
            i = j.index(b"\xff\xc0")                       # baseline, what the keychain decodes
            self.assertEqual(struct.unpack(">HH", j[i + 5:i + 9]), (side, side))
            self.assertLess(len(j), int(size) ** 2)        # under half the raw pixels
            self.assertEqual(len(self.s.art(aid, size)), int(size) ** 2 * 2)   # an older keychain: raw as before

    def test_colours_and_way_up(self):
        n = 92
        px = [(250, 10, 10) if y < 46 else (10, 10, 250) for y in range(n) for x in range(n)]
        w, h, out = ps.read_bmp(ps.sips_bmp(ps.sips_jpeg(px, n), 96))
        self.assertGreater(out[10 * w + 10][0], 200)       # red on top
        self.assertGreater(out[90 * w + 10][2], 200)       # blue below

    def test_no_jpeg_then_raw(self):
        aid = self.s.art_id("http://10.9.9.11:1400/getaa?j=2")
        real = ps.sips_jpeg
        ps.sips_jpeg = lambda px, n: (_ for _ in ()).throw(ps.SonosError("no"))
        try:
            self.assertEqual(len(self.s.art(aid, "92", jpg=True)), 92 * 92 * 2)
        finally:
            ps.sips_jpeg = real

    def test_unseen_link_asks_the_speakers(self):
        """20 Dec: 452 of 897 covers refused: nobody asked the speakers. A long Sonos Radio link, end to end."""
        u = "http://203.0.113.5/getaa?" + "&".join(f"k{i}={'v' * 20}" for i in range(16))
        self.assertGreater(len(u), 320)
        asked = []
        def poll(c):
            asked.append(c["coord"])
            self.s.live[c["coord"]] = {"art": u.replace("&", "&amp;")}
            return self.s.live[c["coord"]]
        self.s.topology()
        real, self.s.poll = self.s.poll, poll
        try:
            aid = self.s.art_for_url(u)
            self.assertTrue(aid)
            self.assertEqual(len(asked), 1)                    # stops at the match
            self.assertTrue(self.s.art(aid, "176", jpg=True))  # and the cover comes back
            self.assertEqual(self.s.art_for_url(u + "9"), "")  # still only the exact links they give
            self.assertEqual(self.s.art_for_url("https://evil.example/a.jpg"), "")
            self.assertEqual(len(asked), 1)                    # not asked again at once
        finally:
            self.s.poll = real

    def test_link_seen_only_in_a_poll(self):
        u = "https://sonosradio.example.net/a?x=1&y=2"
        self.assertEqual(self.s.art_for_url(u), "")        # never a link the speakers didn't give
        self.s.live["RINCON_X"] = {"art": u.replace("&", "&amp;")}
        self.assertTrue(self.s.art_for_url(u))
        self.assertEqual(self.s.art_for_url(u + "9"), "")


class ArtIdsKept(Base):
    """16 Dec: a chat card from before the bridge's restart kept asking for a picture id the
    new bridge never gave out. Ids (and the last group) now survive a restart."""
    def restarted(self):
        return ps.Sonos({"sonos_hosts": ["10.9.9.11"]}, self.logs.append, http=self.fake, discover=lambda: [],
                        state_path=Path(self.tmp.name) / "music.json", clock=lambda: self.t[0],
                        images=lambda data, size, via: bmp(size, size))

    def test_an_old_card_id_still_has_its_picture(self):
        aid = self.s.art_id("http://10.9.9.11:1400/getaa?f=1")
        s2 = self.restarted()
        self.assertEqual(s2.art_urls.get(aid), ("http://10.9.9.11:1400/getaa?f=1",))
        self.assertIsNotNone(s2.art(aid, "92"))
        self.assertNotIn("never gave out", ps.art_why(s2, aid, "92", False))

    def test_kept_ids_are_bounded(self):
        for i in range(ps.ART_IDS_KEPT + 20):
            self.s.art_id(f"http://10.9.9.11:1400/getaa?f={i}")
        self.assertEqual(len(self.restarted().state["art"]), ps.ART_IDS_KEPT)

    def test_last_group_survives(self):
        self.s.state["last_group"] = "RINCON_K"
        self.s._save()
        self.assertEqual(self.restarted().state.get("last_group"), "RINCON_K")


class QueueAddTimeout(Base):
    """19 Dec: AddURIToQueue on a streaming playlist timed out at 2 s three times running,
    then the 50-song fallback did too. The add gets QUEUE_ADD_TIMEOUT; everything else stays 2 s."""
    def test_add_waits_longer(self):
        seen = []
        real = self.fake.__call__

        def spy(method, url, body=None, headers=None, timeout=2.0):
            if headers and "SOAPACTION" in headers:
                seen.append((headers["SOAPACTION"].strip('"').split("#")[1], timeout))
            return real(method, url, body, headers, timeout)
        self.s.http = spy
        z = self.s.topology()[0]
        self.s._avt(z, "AddURIToQueue", [("EnqueuedURI", "x"), ("EnqueuedURIMetaData", ""),
                                         ("DesiredFirstTrackNumberEnqueued", 0), ("EnqueueAsNext", 0)])
        self.s._avt(z, "Play", [("Speed", 1)])
        t = dict(seen)
        self.assertEqual(t["AddURIToQueue"], ps.QUEUE_ADD_TIMEOUT)
        self.assertGreaterEqual(ps.QUEUE_ADD_TIMEOUT, 8)
        self.assertEqual(t["Play"], ps.SOAP_TIMEOUT)


class Cap35(unittest.TestCase):
    """45 for every room, a room of its own up to 60. The tools say so."""
    def test_voice_fifty_sends_35(self):
        self.assertEqual((ps.SONOS_VOL_MAX, ps.SONOS_VOL_CEIL), (45, 60))
        self.assertIn("0-60 (each room has its own limit, 45% unless set", (Path(__file__).resolve().parents[1] / "puffs_tools.py").read_text())
