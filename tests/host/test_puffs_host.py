"""Where the Mac's tools find Puffs: the saved address first, the name (IPv4 only) when it doesn't answer."""
import pathlib
import socket
import sys
import tempfile
import unittest
from unittest import mock

TOOLS = pathlib.Path(__file__).resolve().parents[2] / "tools"
sys.path.insert(0, str(TOOLS))
import puffs_host as ph  # noqa: E402


class Host(unittest.TestCase):
    def setUp(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        f = pathlib.Path(d.name) / "board_ip"
        f.write_text("10.0.0.9\n")
        p = mock.patch.object(ph, "BOARD_IP_FILE", f)
        p.start()
        self.addCleanup(p.stop)

    def test_saved_address_without_a_lookup(self):
        with mock.patch.object(ph, "_answers", return_value=True), mock.patch("socket.getaddrinfo", side_effect=AssertionError):
            self.assertEqual(ph.keychain_base(), "http://10.0.0.9")
            self.assertEqual(ph.keychain_host(), "10.0.0.9")

    def test_the_name_when_the_saved_one_is_silent(self):
        with mock.patch.object(ph, "_answers", return_value=False), \
                mock.patch("socket.getaddrinfo", return_value=[(2, 1, 6, "", ("10.0.0.7", 80))]) as g:
            self.assertEqual(ph.keychain_base(), "http://10.0.0.7")
            self.assertEqual(g.call_args[0][2], socket.AF_INET)   # IPv6 costs 5 s: Puffs has none

    def test_nothing_answers(self):
        with mock.patch.object(ph, "_answers", return_value=False), mock.patch("socket.getaddrinfo", side_effect=OSError), mock.patch("builtins.print"):
            self.assertEqual(ph.keychain_base(), "http://10.0.0.9")
            ph.BOARD_IP_FILE.unlink()
            self.assertEqual(ph.keychain_base(), "http://puffs.local")

    def test_no_tool_asks_the_name_itself(self):
        for f in TOOLS.glob("*.py"):
            self.assertNotIn('default="puffs.local"', f.read_text(), f.name)


if __name__ == "__main__":
    unittest.main()
