"""platform/recomplauncher/recomplauncher.json (RecompLauncher's manifest, copied into every release archive): its setup
step (`prepare`) against the app's `--prepare`. The launcher's own schema is recomplauncher.com/schema/recomplauncher.json:
the allowed keys below are copied from it, so a misspelt one fails here before it fails in the launcher."""
import json
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MANIFEST = ROOT / "platform" / "recomplauncher" / "recomplauncher.json"

ALLOWED = {
    "top": {"inputs", "$schema", "format", "name", "repo", "game", "start", "prepare", "config", "folders", "exit_codes",
            "settings", "groups", "saves", "android_saves", "android_saves_shared", "games", "looks", "mods", "actions",
            "system", "retroachievements"},
    "prepare": {"program", "args", "label", "env", "done", "keeps_copy", "options"},
}


class RecompLauncherManifest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.m = json.loads(MANIFEST.read_text())

    def test_only_keys_the_launcher_knows(self):
        self.assertLessEqual(set(self.m), ALLOWED["top"])
        self.assertLessEqual(set(self.m["prepare"]), ALLOWED["prepare"])

    def test_prepare_and_start(self):
        m = self.m
        self.assertEqual(m["prepare"]["program"], m["start"]["program"])
        self.assertEqual(m["prepare"]["args"], ["--prepare", "{input:game}"])
        main = (ROOT / "src" / "main" / "main.cpp").read_text()
        self.assertIn('strcmp(argv[i], "--prepare")', main)
        self.assertIn("wrong-input game", main)
        self.assertIn("--import-rom", m["start"]["args"])

    def test_released_with_every_archive(self):
        make = (ROOT / "tools" / "release" / "make_release.sh").read_text()
        self.assertEqual(make.count("platform/recomplauncher/recomplauncher.json"), 3)  # Mac, Windows, Linux


if __name__ == "__main__":
    unittest.main()
