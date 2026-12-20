"""Memory research (owner, 19 Dec 3:11 PM): the data cache at 32 KB gives 32 KB of DMA-capable internal RAM
back; tried against 64 KB, kept only if frame rates stay within ~5%."""
import pathlib, unittest

D = (pathlib.Path(__file__).resolve().parents[2] / "firmware" / "sdkconfig.defaults").read_text()


class DataCache32K(unittest.TestCase):
    def test_set(self):
        self.assertIn("\nCONFIG_ESP32S3_DATA_CACHE_32KB=y", D)
        self.assertNotIn("\nCONFIG_ESP32S3_DATA_CACHE_64KB=y", D)
        self.assertIn("\nCONFIG_ESP32S3_DATA_CACHE_LINE_64B=y", D)   # 64-byte lines still allowed at 32 KB


if __name__ == "__main__":
    unittest.main()
