"""Perf work, 13 Dec: TLS buffers must not come out of internal RAM (it bottoms out near 20 KB),
on every build, not only the away one."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware"


class TlsMemory(unittest.TestCase):
    def test_tls_allocates_from_psram(self):
        d = (FW / "sdkconfig.defaults").read_text()
        self.assertIn("\nCONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y\n", d)
        self.assertNotIn("CONFIG_MBEDTLS_INTERNAL_MEM_ALLOC=y", d)
        for cfg in (FW / "config").glob("*.cfg"):
            self.assertNotIn("CONFIG_MBEDTLS_INTERNAL_MEM_ALLOC=y", cfg.read_text(), cfg.name)


if __name__ == "__main__":
    unittest.main()
