"""28 Dec boot-join-2: after an install (software reset) the boot line said "all-channel" with no heard list. Cause:
RTC_DATA_ATTR zero-initialised variables are in .rtc.bss, which IDF clears on every reset except a deep-sleep wake
(esp_system/port/cpu_start.c), so home's channels were 0 and boot_scan_start skipped the scan. Now: a sealed
RTC no-init copy of the channels, the full passes when none are known, and every boot pass logged."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


class Keep(ctypes.Structure):
    _fields_ = [("magic", ctypes.c_uint32), ("chans", ctypes.c_uint16), ("pad", ctypes.c_uint16), ("sum", ctypes.c_uint32)]


def lib():
    so = Path(tempfile.mkdtemp()) / "bootjoin2.so"
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "wifi_roam_logic.c")], check=True)
    L = ctypes.CDLL(str(so))
    L.roam_chans_keep_seal.argtypes = [ctypes.POINTER(Keep), ctypes.c_uint16]
    L.roam_chans_restore.argtypes = [ctypes.c_uint16, ctypes.POINTER(Keep)]
    L.roam_chans_restore.restype = ctypes.c_uint16
    L.roam_boot_first_stage.argtypes = [ctypes.c_uint16]
    L.roam_boot_pass_text.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_char_p,
                                      ctypes.POINTER(ctypes.c_uint8), ctypes.POINTER(ctypes.c_int8),
                                      ctypes.POINTER(ctypes.c_uint8), ctypes.c_int, ctypes.c_int, ctypes.c_int]
    return L


class BootJoin2(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.L = lib()

    def test_install_reset_keeps_channels_and_scans(self):
        # before the install: home heard on ch6, kept in both places
        keep = Keep()
        self.L.roam_chans_keep_seal(ctypes.byref(keep), 1 << 6)
        # the software reset clears .rtc.bss (s_home_chans = 0); no-init memory survives
        chans = self.L.roam_chans_restore(0, ctypes.byref(keep))
        self.assertEqual(chans, 1 << 6)
        self.assertEqual(self.L.roam_boot_first_stage(chans), 0)    # the quick scan, as on a nap
        # the bug: with 0 channels there was no scan at all; now the full passes
        self.assertEqual(self.L.roam_boot_first_stage(0), 1)

    def test_power_on_garbage_not_trusted(self):
        junk = Keep(0xDEADBEEF, 0x0840, 0, 1234)
        self.assertEqual(self.L.roam_chans_restore(0, ctypes.byref(junk)), 0)
        keep = Keep()
        self.L.roam_chans_keep_seal(ctypes.byref(keep), 1 << 6)
        keep.chans ^= 1 << 11
        self.assertEqual(self.L.roam_chans_restore(0, ctypes.byref(keep)), 0)
        self.assertEqual(self.L.roam_chans_restore(1 << 1, ctypes.byref(keep)), 1 << 1)   # RTC value wins when set

    def test_rtc_bss_is_cleared_on_software_reset_so_noinit_is_used(self):
        src = (FW / "sync.c").read_text()
        self.assertIn("RTC_NOINIT_ATTR static roam_chans_keep_t s_chans_keep;", src)
        start = src[src.index("static bool boot_scan_start("):src.index("static void __attribute__((noinline)) boot_scan_done(")]
        self.assertIn("s_home_chans = roam_chans_restore(s_home_chans, &s_chans_keep);", start)
        self.assertNotIn("if (!chans) return false;", start)   # never skip the scan for lack of channels
        self.assertIn("roam_boot_first_stage(chans)", start)

    def test_every_pass_logged(self):
        out = ctypes.create_string_buffer(240)
        self.L.roam_boot_pass_text(out, 240, 0, 140, b"AB", (ctypes.c_uint8 * 2)(6, 6), (ctypes.c_int8 * 2)(-70, -78),
                                   (ctypes.c_uint8 * 2)(1, 2), 2, 0, 9)
        self.assertEqual(out.value.decode(), "wifi: boot scan quick 140 ms: heard AP A ch6 -70 dBm, AP B (2 addr) ch6 -78 dBm")
        self.L.roam_boot_pass_text(out, 240, 1, 1610, b"", None, None, None, 0, 0, 3)
        self.assertEqual(out.value.decode(), "wifi: boot scan full 1 1610 ms: heard none (err 0, 3 records total)")
        src = (FW / "sync.c").read_text()
        done = src[src.index("static void __attribute__((noinline)) boot_scan_done("):src.index("static void wifi_event(")]
        self.assertIn("roam_boot_pass_text(s_evt_line, sizeof(s_evt_line), s_boot_stage,", done)
        self.assertLess(done.index("roam_boot_pass_text("), done.index("if (boot_scan(chans, dwell)) return;"))


if __name__ == "__main__":
    unittest.main()
