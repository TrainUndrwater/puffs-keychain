"""The remote "home" ends on home (28 Dec): it closed panels, the drawer and Messages, never Alerts; a test's next strokes
landed on Alerts and every screen after it was drawn behind it (Faces glides 27 fps for 43)."""
import pathlib, re, unittest

NAV = (pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()


class RemoteHome(unittest.TestCase):
    def test_closes_alerts_too(self):
        body = re.search(r'if \(!strcmp\(what, "home"\)\) \{(.*?)\n    \}', NAV, re.S)[1]
        self.assertLess(body.index("bsp_display_unlock();"), body.index("nav_home();"))
        self.assertLess(body.index("nav_home();"), body.index('watch_close_now("remote home");'))


if __name__ == "__main__":
    unittest.main()
