"""Files in Documents only inside the allowed folders, enforced in code (owner,
18 Dec 7:20 AM: "ensure that restriction is enforced at the code level")."""
import json, os, subprocess, sys, tempfile, textwrap, unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_paths

HERE = Path(__file__).resolve().parents[1]


class GuardRules(unittest.TestCase):
    def setUp(self):
        self.t = tempfile.TemporaryDirectory()
        h = Path(self.t.name)
        self.docs = h / "Documents"
        (self.docs / "Obsidian Vault/Claude/From Puffs").mkdir(parents=True)
        (self.docs / "Obsidian Vault/Journal").mkdir(parents=True)
        (self.docs / "Taxes").mkdir()
        (self.docs / "Taxes/2026.pdf").write_text("secret")
        (self.docs / "Obsidian Vault/Email style.md").write_text("style")
        (self.docs / "Obsidian Vault/Other.md").write_text("other")
        (self.docs / "Puffs/From Puffs").mkdir(parents=True)
        (h / "Puffs").mkdir()
        self.cfg = {"vault": str(self.docs / "Puffs"),
                    "actions_dir": str(self.docs / "Obsidian Vault/Claude/From Puffs"),
                    "read_vaults": [{"name": "Main", "path": str(self.docs / "Obsidian Vault/Journal")}],
                    "email_style_file": str(self.docs / "Obsidian Vault/Email style.md")}
        dirs, files = puffs_paths.allowed_paths(self.cfg)
        self.g = puffs_paths.Guard(dirs, files, protected=(str(self.docs),))
        self.h = h

    def tearDown(self):
        self.t.cleanup()

    def test_only_the_puffs_folder(self):
        self.assertTrue(self.g.allows(self.docs / "Puffs/Daily/x.md"))
        self.assertTrue(self.g.allows(self.docs / "Puffs/From Puffs/Brief.md"))
        self.assertTrue(self.g.allows(self.h / "Puffs/audio/a.wav"))   # outside Documents: not its business
        self.assertTrue(self.g.allows("/usr/lib/python3/os.py"))
        # configured elsewhere in Documents: refused, and named at startup
        self.assertFalse(self.g.allows(self.docs / "Obsidian Vault/Claude/From Puffs/Brief.md"))
        self.assertFalse(self.g.allows(self.docs / "Obsidian Vault/Journal/today.md"))
        self.assertFalse(self.g.allows(self.docs / "Obsidian Vault/Email style.md"))
        self.assertEqual(len(puffs_paths.outside(self.cfg, (str(self.docs),))), 3)
        cfg_in = {"vault": str(self.docs / "Puffs"), "actions_dir": str(self.docs / "Puffs/From Puffs")}
        self.assertEqual(puffs_paths.outside(cfg_in, (str(self.docs),)), [])

    def test_everything_else_in_documents_is_refused(self):
        self.assertFalse(self.g.allows(self.docs / "Taxes/2026.pdf"))
        self.assertFalse(self.g.allows(self.docs))                            # no listing Documents itself
        self.assertFalse(self.g.allows(self.docs / "Obsidian Vault"))          # nor the vault around Journal
        self.assertFalse(self.g.allows(self.docs / "Obsidian Vault/Other.md"))

    def test_dotdot_and_links_cant_step_around_it(self):
        self.assertFalse(self.g.allows(str(self.docs / "Puffs/../Taxes/2026.pdf")))
        link = self.docs / "Puffs/sneaky"
        os.symlink(self.docs / "Taxes", link)
        self.assertFalse(self.g.allows(link / "2026.pdf"))
        self.assertFalse(self.g.allows(link))

    def test_letter_case_cant_step_around_it(self):
        """Audit, 18 Dec: the Mac's disk ignores case, so ~/documents/Taxes is ~/Documents/Taxes."""
        low = str(self.docs).replace("Documents", "documents")
        up = str(self.docs).replace("Documents", "DOCUMENTS")
        self.assertFalse(self.g.allows(low + "/Taxes/2026.pdf"))
        self.assertFalse(self.g.allows(up + "/Puffs/../Taxes/2026.pdf"))
        self.assertFalse(self.g.allows(low))
        self.assertTrue(self.g.allows(low + "/puffs/Daily/x.md"))   # the Puffs folder itself, any case

    def test_mail_keys_and_cloud_folders_are_protected(self):
        for p in ("~/Library/Mail", "~/Library/Messages", "~/Library/CloudStorage", "~/.ssh"):
            self.assertIn(p, puffs_paths.PROTECTED)

    def test_same_prefix_isnt_inside(self):
        (self.docs / "Puffs-private").mkdir()
        self.assertFalse(self.g.allows(self.docs / "Puffs-private/a.md"))

    def test_hook_refuses_in_a_real_process(self):
        """The hook installed in a fresh Python: open, listdir and rename are all stopped."""
        code = textwrap.dedent(f"""
            import os, sys, json
            sys.path.insert(0, {str(HERE)!r})
            import puffs_paths
            cfg = json.loads({json.dumps(json.dumps(self.cfg))})
            dirs, files = puffs_paths.allowed_paths(cfg)
            g = puffs_paths.Guard(dirs, files, protected=({str(self.docs)!r},))
            sys.addaudithook(g.hook)
            out = []
            for name, fn in [
                ("open", lambda: open({str(self.docs / "Taxes/2026.pdf")!r}).read()),
                ("listdir", lambda: os.listdir({str(self.docs)!r})),
                ("scandir", lambda: list(os.scandir({str(self.docs / "Taxes")!r}))),
                ("rename", lambda: os.rename({str(self.docs / "Taxes/2026.pdf")!r}, {str(self.h / "x")!r})),
                ("other_vault", lambda: open({str(self.docs / "Obsidian Vault/Email style.md")!r}).read()),
                ("ok_write", lambda: open({str(self.docs / "Puffs/From Puffs/n.md")!r}, "w").write("hi")),
            ]:
                try:
                    fn(); out.append(name + ":allowed")
                except PermissionError:
                    out.append(name + ":refused")
            print(",".join(out))
        """)
        r = subprocess.run([sys.executable, "-I", "-c", code], capture_output=True, text=True)
        self.assertEqual(r.stdout.strip(), "open:refused,listdir:refused,scandir:refused,rename:refused,"
                                           "other_vault:refused,ok_write:allowed", r.stderr)
        self.assertTrue((self.docs / "Taxes/2026.pdf").exists())

    def test_note_search_skips_a_link_out_instead_of_failing(self):
        import puffs_tools
        os.symlink(self.docs / "Taxes/2026.pdf", self.docs / "Puffs/leak.md")
        (self.docs / "Puffs/ok.md").write_text("secret garden")
        code = textwrap.dedent(f"""
            import sys
            sys.path.insert(0, {str(HERE)!r})
            import puffs_paths, puffs_tools
            from pathlib import Path
            g = puffs_paths.Guard([{str(self.docs / "Puffs")!r}], [], protected=({str(self.docs)!r},))
            sys.addaudithook(g.hook)
            hits = puffs_tools.FileVault(Path({str(self.docs / "Puffs")!r})).search("secret")
            print(sorted(h["path"] for h in hits))
        """)
        r = subprocess.run([sys.executable, "-I", "-c", code], capture_output=True, text=True)
        self.assertEqual(r.stdout.strip(), "['ok.md']", r.stderr)


class Wiring(unittest.TestCase):
    def test_bridge_installs_it_before_any_tool(self):
        src = (HERE / "puffs_bridge.py").read_text()
        self.assertLess(src.index("puffs_paths.install(cfg, log)"), src.index("puffs_tools.Tools(cfg"))


if __name__ == "__main__":
    unittest.main()
