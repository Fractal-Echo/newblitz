"""make_league_pak.py: a design handoff's vs_sets.json -> a team's "set_vs_helmets" and its files/added images."""
import json
import sys
import tempfile
import unittest
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import make_league_pak as mlp  # noqa: E402

INFO = {"w": 40, "h": 20, "flags": 4, "origin": (84, 64)}  # a VS helmet slot (the base's vs_left)


def png(path, colour):
    path.parent.mkdir(parents=True, exist_ok=True)
    Image.new("RGBA", (160, 80), colour).save(path)


class VsSets(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.art = Path(self.tmp.name) / "art"
        self.added = Path(self.tmp.name) / "pak" / "files" / "added"
        self.added.mkdir(parents=True)
        png(self.art / "UTAH/helmet.png", (200, 0, 0, 255))
        png(self.art / "UTAH/helmet_right.png", (190, 0, 0, 255))
        png(self.art / "UTAH/vs_sets/away/helmet.png", (10, 10, 10, 255))
        png(self.art / "UTAH/vs_sets/away/helmet_right.png", (20, 20, 20, 255))
        png(self.art / "UTAH/vs_sets/all_black/helmet.png", (10, 10, 10, 255))  # the same look as away
        png(self.art / "UTAH/vs_sets/all_black/helmet_right.png", (20, 20, 20, 255))
        png(self.art / "UTAH/copy/helmet.png", (200, 0, 0, 255))  # the team's own pair under another path
        png(self.art / "UTAH/copy/helmet_right.png", (190, 0, 0, 255))
        (self.art / "vs_sets.json").write_text(json.dumps({"UTAH": {
            "home": {"helmet": "UTAH/helmet.png", "helmet_right": "UTAH/helmet_right.png"},
            "away": {"helmet": "UTAH/vs_sets/away/helmet.png", "helmet_right": "UTAH/vs_sets/away/helmet_right.png"},
            "all_black": {"helmet": "UTAH/vs_sets/all_black/helmet.png", "helmet_right": "UTAH/vs_sets/all_black/helmet_right.png"},
            "throwback": {"helmet": "UTAH/copy/helmet.png", "helmet_right": "UTAH/copy/helmet_right.png"},
        }}))

    def tearDown(self):
        self.tmp.cleanup()

    def test_looks_shared_and_own_pair_skipped(self):
        (self.added / "utah_v7l.wms").write_bytes(b"old")  # an earlier import's: removed
        (self.added / "utah_vsr.wms").write_bytes(b"keep")  # the team's own right helmet: kept
        pairs = mlp.vs_set_helmets(self.art, "UTAH", INFO, self.added)
        self.assertEqual(pairs, {"away": {"left": "utah_v1l.wms", "right": "utah_v1r.wms"},
                                 "all_black": {"left": "utah_v1l.wms", "right": "utah_v1r.wms"}})
        self.assertEqual(sorted(p.name for p in self.added.iterdir()), ["utah_v1l.wms", "utah_v1r.wms", "utah_vsr.wms"])
        for name in ("utah_v1l.wms", "utah_v1r.wms"):
            data = (self.added / name).read_bytes()
            self.assertEqual(data[:2], b"wn")  # a game image, which the app registers (league_register_files)
            self.assertLessEqual(len(name), 14)

    def test_no_file_no_key(self):
        (self.art / "vs_sets.json").unlink()
        self.assertEqual(mlp.vs_set_helmets(self.art, "UTAH", INFO, self.added), {})
        team = {"id": "UTAH", "set_vs_helmets": {"away": {}}}
        mlp.set_vs_key(team, {})
        self.assertNotIn("set_vs_helmets", team)

    def test_key_only_for_sets_the_team_has(self):
        team = {"id": "UTAH", "uniform_sets": [{"id": "all_black", "name": "All Black", "files": {}}]}
        mlp.set_vs_key(team, {"away": {"left": "a.wms", "right": "b.wms"}, "all_black": {"left": "a.wms", "right": "b.wms"},
                              "red_rock": {"left": "c.wms", "right": "d.wms"}})
        self.assertEqual(sorted(team["set_vs_helmets"]), ["all_black", "away"])

    def test_both_images_needed(self):
        (self.art / "vs_sets.json").write_text(json.dumps({"UTAH": {"away": {"helmet": "UTAH/vs_sets/away/helmet.png"}}}))
        with self.assertRaises(SystemExit):
            mlp.vs_set_helmets(self.art, "UTAH", INFO, self.added)


if __name__ == "__main__":
    unittest.main()
