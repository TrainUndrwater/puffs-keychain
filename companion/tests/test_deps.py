"""Package guard (owner 18 Dec: enforced natively): lock verify, OSV audit, helper refusal, sandbox."""
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import puffs_deps  # noqa: E402
import puffs_cameras  # noqa: E402


def venv(root: Path, pkgs: dict) -> Path:
    sp = root / "lib" / "python3.14" / "site-packages"
    for n, v in pkgs.items():
        d = sp / f"{n}-{v}.dist-info"
        d.mkdir(parents=True)
        (d / "METADATA").write_text(f"Metadata-Version: 2.1\nName: {n}\nVersion: {v}\n\nbody\n")
    (root / "bin").mkdir(parents=True, exist_ok=True)
    (root / "bin" / "python").write_text("")
    return root


class DepsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.lock = self.tmp / "req.txt"
        self.lock.write_text("aiortc==1.17.2 \\\n    --hash=sha256:aa\nTyping_Extensions==4.16.0\n")

    def test_exact_match_passes(self):
        v = venv(self.tmp / "v", {"aiortc": "1.17.2", "typing-extensions": "4.16.0"})
        self.assertEqual(puffs_deps.verify(v, self.lock), [])

    def test_extra_changed_or_missing_package_fails(self):
        v = venv(self.tmp / "v", {"aiortc": "1.17.3", "evil-pkg": "0.1"})
        bad = puffs_deps.verify(v, self.lock)
        self.assertTrue(any("evil-pkg" in b for b in bad))
        self.assertTrue(any("aiortc: 1.17.3" in b for b in bad))
        self.assertTrue(any("missing: typing-extensions" in b for b in bad))

    def test_installers_and_url_pins_are_not_warnings(self):
        # 18 Dec, on the keychain: "5 package warnings", all pip/setuptools or the spaCy model's URL pin
        self.lock.write_text("aiortc==1.17.2\nen_core_web_sm @ https://github.com/explosion/spacy-models/releases/"
                             "download/en_core_web_sm-3.8.0/en_core_web_sm-3.8.0-py3-none-any.whl \\\n    --hash=sha256:aa\n")
        v = venv(self.tmp / "v", {"aiortc": "1.17.2", "en-core-web-sm": "3.8.0", "pip": "26.3", "setuptools": "84.2.1"})
        self.assertEqual(puffs_deps.verify(v, self.lock), [])
        self.assertEqual(puffs_deps.pinned(self.lock)["en-core-web-sm"], "3.8.0")

    def test_audit_sends_names_and_versions_only(self):
        sent = {}

        def get(url, body):
            sent["body"] = body
            return {"results": [{"vulns": [{"id": "GHSA-x"}]}, {}]}
        out = puffs_deps.audit([self.lock], get=get)
        self.assertEqual(out, ["aiortc==1.17.2: GHSA-x"])
        self.assertEqual(json.dumps(sent["body"]).count('"version"'), 2)
        self.assertNotIn("hash", json.dumps(sent["body"]))

    def models(self, ok=True):
        d = self.tmp / "models"
        d.mkdir(exist_ok=True)
        (d / "a.onnx").write_bytes(b"model" if ok else b"swapped")
        man = self.tmp / "models.txt"
        man.write_text("# x\n" + __import__("hashlib").sha256(b"model").hexdigest() + "  a.onnx\n")
        return d, man

    def test_models_must_match_their_pins(self):
        d, man = self.models()
        self.assertEqual(puffs_deps.verify_files(d, man), [])
        (d / "extra.onnx").write_bytes(b"x")
        self.assertEqual(puffs_deps.verify_files(d, man), ["unexpected file: extra.onnx"])
        d2, man2 = self.models(ok=False)
        self.assertIn("a.onnx: checksum differs", puffs_deps.verify_files(d2, man2))

    def test_shipped_model_pins_are_the_official_buffalo_l(self):
        man = puffs_cameras.Helper.MODELS.read_text()
        self.assertIn("80ffe37d8a5940d59a7384c201a2a38d4741f2f3c51eef46ebb28218a7b0ca2f", man)
        self.assertEqual(man.count(".onnx\n"), 5)

    def test_helper_refuses_unlocked_venv(self):
        v = venv(self.tmp / "v", {"aiortc": "1.17.2", "typing-extensions": "4.16.0", "extra": "1"})
        h = puffs_cameras.Helper(v / "bin" / "python", sandbox=False)
        h.LOCK = self.lock
        h.MODELS_DIR, h.MODELS = self.models()
        self.assertFalse(h.ok)
        with self.assertRaises(puffs_cameras.CameraError):
            h.call(cmd="ping")

    def test_helper_runs_only_in_the_sandbox_on_the_mac(self):
        v = venv(self.tmp / "v", {"aiortc": "1.17.2", "typing-extensions": "4.16.0"})
        h = puffs_cameras.Helper(v / "bin" / "python", sandbox=True)
        h.LOCK = self.lock
        argv = h.argv()
        self.assertEqual(argv[:3], ["/usr/bin/sandbox-exec", "-f", str(h.PROFILE)])
        self.assertIn("-I", argv)
        params = dict(a.split("=", 1) for a in argv if "=" in a and a.split("=", 1)[0].isupper())
        self.assertTrue({"HOME", "VENV", "PYHOME", "HELPER", "MODELS", "MODELCACHE", "FACES", "CACHE"} <= set(params))
        self.assertFalse(params["HELPER"].endswith("companion"))   # the script, not the repo

    def test_profile_blocks_home_and_exec(self):
        sb = puffs_cameras.Helper.PROFILE.read_text()
        self.assertIn('(deny file-read* file-write* (subpath (param "HOME")))', sb)
        self.assertIn("(deny process-exec*)", sb)
        self.assertIn('(allow file-write* (subpath (param "CACHE"))', sb)
        self.assertNotIn('(subpath (param "MODELS")))', sb.split("allow file-write*")[1])
        self.assertNotIn(".config/puffs\"", sb)

    def test_shipped_faces_lock_exists_when_venv_does(self):
        here = Path(puffs_cameras.__file__).parent
        if (here / ".venv-faces").is_dir():
            self.assertTrue((here / "requirements-faces.txt").is_file())


if __name__ == "__main__":
    unittest.main()
