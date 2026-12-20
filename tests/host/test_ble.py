"""Bluetooth LE nudges (owner, 19 Dec 11:30 AM; docs/BLE.md): on battery the keychain rests with
Wi-Fi off while the Mac is linked over Bluetooth, and turns it on only when the Mac nudges it.
Without the link, exactly the old rules. ble_logic.c is compiled and run here; the bridge's own
frames (companion/puffs_ble.py) go through it, so both sides agree on the layout."""
import ctypes, hashlib, hmac, pathlib, re, subprocess, sys, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "companion"))

WIFI_ON, WIFI_OFF, WIFI_CHECK = 0, 1, 2
AWAKE, ZZZ, DOT = 0, 1, 2
BAD, OLD, HELLO, MERGED, WAKE = range(5)


class State(ctypes.Structure):
    _fields_ = [("last_seq", ctypes.c_uint32), ("last_wake_ms", ctypes.c_int64), ("last_hello_ms", ctypes.c_int64)]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "ble.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-I", str(FW), "-o", str(so),
                        str(FW / "ble_logic.c"), str(FW / "cam_alert_logic.c")], check=True)
        cls.lib = lib = ctypes.CDLL(str(so))
        lib.ble_nudge_accept.argtypes = [ctypes.POINTER(State), ctypes.c_char_p, ctypes.c_size_t, ctypes.c_bool,
                                         ctypes.c_int64, ctypes.c_int64, ctypes.POINTER(ctypes.c_int)]
        lib.ble_linked.argtypes = [ctypes.POINTER(State), ctypes.c_bool, ctypes.c_int64]
        lib.ble_linked.restype = ctypes.c_bool
        lib.ble_rest_wifi.argtypes = [ctypes.c_int, ctypes.c_bool, ctypes.c_int, ctypes.c_bool]
        lib.cam_rest_wifi.argtypes = [ctypes.c_bool, ctypes.c_int, ctypes.c_bool, ctypes.c_bool]
        lib.ble_check_every_ms.argtypes = [ctypes.c_bool, ctypes.c_int64]
        lib.ble_check_every_ms.restype = ctypes.c_int64

    def accept(self, st, f, now_ms=1000, unix=0, tag_ok=True):
        k = ctypes.c_int()
        return self.lib.ble_nudge_accept(ctypes.byref(st), f, len(f), tag_ok, now_ms, unix, ctypes.byref(k)), k.value

    def test_bridge_frames_are_accepted(self):
        import puffs_ble
        key = puffs_ble.ble_key("a-test-token-of-16+chars")
        st = State()
        for i, kind in enumerate(["hello", "camera", "alert", "build", "done", "check"]):
            f = puffs_ble.frame(key, kind, 1000 + i)
            self.assertEqual(len(f), 20)
            v, k = self.accept(st, f, now_ms=100000 * (i + 1))
            self.assertEqual(k, puffs_ble.KINDS[kind])
            self.assertEqual(v, HELLO if kind == "hello" else WAKE, kind)

    def test_signature_and_format(self):
        import puffs_ble
        key = puffs_ble.ble_key("a-test-token-of-16+chars")
        f = puffs_ble.frame(key, "camera", 5)
        self.assertEqual(self.accept(State(), f, tag_ok=False)[0], BAD)   # ble.c's HMAC check failed
        self.assertEqual(self.accept(State(), f[:19])[0], BAD)
        self.assertEqual(self.accept(State(), b"\x02" + f[1:])[0], BAD)   # unknown version
        self.assertEqual(self.accept(State(), f[:1] + b"\x09" + f[2:])[0], BAD)   # unknown kind
        self.assertEqual(self.accept(State(), f[:7] + b"\x01" + f[8:])[0], BAD)   # spare bytes not zero
        # the tag is HMAC-SHA-256 of the first 12 bytes, first 8 bytes, with k_ble from the home key
        import puffs_away
        k = hmac.new(puffs_away.home_key("a-test-token-of-16+chars").encode(), b"puffs-ble-v1", hashlib.sha256).digest()
        self.assertEqual(k, key)
        self.assertEqual(f[12:], hmac.new(k, f[:12], hashlib.sha256).digest()[:8])

    def test_no_replays(self):
        import puffs_ble
        key = puffs_ble.ble_key("a-test-token-of-16+chars")
        st = State()
        self.assertEqual(self.accept(st, puffs_ble.frame(key, "camera", 50))[0], WAKE)
        self.assertEqual(self.accept(st, puffs_ble.frame(key, "camera", 50), now_ms=90000)[0], OLD)
        self.assertEqual(self.accept(st, puffs_ble.frame(key, "camera", 49), now_ms=90000)[0], OLD)
        # with the keychain's clock set, a nudge from more than 10 minutes away is an old one played back
        unix = 1_800_000_000
        self.assertEqual(self.accept(State(), puffs_ble.frame(key, "alert", (unix - 700) * 10), unix=unix)[0], OLD)
        self.assertEqual(self.accept(State(), puffs_ble.frame(key, "alert", (unix - 30) * 10), unix=unix)[0], WAKE)

    def test_a_burst_shares_one_window(self):
        import puffs_ble
        key = puffs_ble.ble_key("a-test-token-of-16+chars")
        st = State()
        self.assertEqual(self.accept(st, puffs_ble.frame(key, "camera", 1), now_ms=10000)[0], WAKE)
        self.assertEqual(self.accept(st, puffs_ble.frame(key, "camera", 2), now_ms=12000)[0], MERGED)
        self.assertEqual(self.accept(st, puffs_ble.frame(key, "camera", 3), now_ms=16000)[0], WAKE)

    def test_linked_only_with_fresh_hellos(self):
        import puffs_ble
        key = puffs_ble.ble_key("a-test-token-of-16+chars")
        st = State()
        self.assertFalse(self.lib.ble_linked(ctypes.byref(st), True, 1000))   # connected, nothing signed: a stranger
        self.accept(st, puffs_ble.frame(key, "hello", 1), now_ms=1000)
        self.assertTrue(self.lib.ble_linked(ctypes.byref(st), True, 2000))
        self.assertFalse(self.lib.ble_linked(ctypes.byref(st), False, 2000))   # dropped
        self.assertFalse(self.lib.ble_linked(ctypes.byref(st), True, 1000 + 15 * 60 * 1000))   # hellos stopped
        self.lib.ble_new_link(ctypes.byref(st))
        self.assertFalse(self.lib.ble_linked(ctypes.byref(st), True, 3000))   # a new connection starts unsigned

    def test_rest_rules(self):
        lib = self.lib
        for batt in (False, True):
            for stage in (AWAKE, ZZZ, DOT):
                for quiet in (False, True):
                    base = lib.cam_rest_wifi(batt, stage, quiet, False)
                    # no link: exactly the old rules
                    self.assertEqual(lib.ble_rest_wifi(base, batt, stage, False), base)
                    got = lib.ble_rest_wifi(base, batt, stage, True)
                    if not batt or stage == AWAKE or quiet:
                        self.assertEqual(got, base)   # plugged in, awake, quiet hours: unchanged
                    else:
                        self.assertEqual(got, WIFI_CHECK)   # Z's and dot on battery: off, up for a nudge
        self.assertEqual(lib.ble_check_every_ms(True, 300000), 30 * 60 * 1000)
        self.assertEqual(lib.ble_check_every_ms(False, 300000), 300000)


class Firmware(unittest.TestCase):
    """Presence: the pieces that make it work on the keychain."""
    BLE = (FW / "ble.c").read_text()
    MAIN = (FW / "main.c").read_text()

    def test_uuids_match_puffsbar(self):
        swift = (ROOT / "mac/PuffsBar/Sources/PuffsBar/KeychainLink.swift").read_text()
        for name in ("SVC_UUID", "NUDGE_UUID"):
            m = re.search(name + r" = BLE_UUID128_INIT\(([^)]*)\)", self.BLE)
            le = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-f]{2})", m.group(1)))
            s = le[::-1].hex()
            u = f"{s[:8]}-{s[8:12]}-{s[12:16]}-{s[16:20]}-{s[20:]}".upper()
            self.assertIn(f'CBUUID(string: "{u}")', swift, name)

    def test_signed_with_the_home_key(self):
        self.assertIn("sync_home_key()", self.BLE)
        self.assertIn("BLE_KEY_LABEL", self.BLE)
        self.assertIn("diff |= mac[i] ^ f[BLE_NUDGE_SIGNED + i]", self.BLE)   # constant-time compare
        self.assertIn("if (!s_key_ok) {", self.BLE)   # no real token: Bluetooth stays off

    def test_battery_only_and_strangers_dropped(self):
        # on battery and resting only (owner, 19 Dec 12:05 PM): never while you use it or on the charger
        self.assertIn("ble_run(!p.usb && stage != CAM_STAGE_AWAKE);", self.MAIN)
        self.assertIn("OFF_AFTER_MS", self.BLE)
        self.assertIn("ble_gap_terminate(s_conn, BLE_ERR_REM_USER_CONN_TERM)", self.BLE)

    def test_logs_memory_for_crashes(self):
        # every start, stop, connect and drop writes internal RAM (free, low, block) and PSRAM to
        # battery.log and events.log; a reset's reason and core dump summary are already there
        self.assertIn('use_log("bluetooth %s %d iram %u low %u blk %u psram %u"', self.BLE)
        for w in ('note("starting", 0);', 'note("on", 0);', 'note("off", 0);', 'note("start failed", e);',
                  'note_gap("disconnected", ev->disconnect.reason);'):
            self.assertIn(w, self.BLE)
        self.assertIn("batlog_reset_cause();", self.MAIN)
        self.assertIn("if (card) storage_event(", self.BLE)   # no card writes from the host task

    def test_main_uses_the_link(self):
        self.assertIn("rw = ble_rest_wifi(rw, !p.usb, stage, linked);", self.MAIN)
        self.assertIn("ble_check_every_ms(linked, CAM_CHECK_MS)", self.MAIN)
        self.assertIn("cam_check_at = linked ? now_ms() + every : now_ms();", self.MAIN)   # lost it: check now
        self.assertIn('"bluetooth nudge: %s%s"', self.MAIN)

    def test_test_build_config(self):
        cfg = (ROOT / "firmware/config/ble.cfg").read_text()
        for line in ("CONFIG_PUFFS_BLE=y", "CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL=y",
                     "CONFIG_BT_CTRL_RUN_IN_FLASH_ONLY=y", "CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1"):
            self.assertIn(line, cfg)
        self.assertNotIn("PUFFS_BLE", (ROOT / "firmware/config/shipped.cfg").read_text())   # until measured

    def test_puffsbar_asks_for_bluetooth(self):
        self.assertIn("NSBluetoothAlwaysUsageDescription", (ROOT / "mac/build.sh").read_text())


if __name__ == "__main__":
    unittest.main()
