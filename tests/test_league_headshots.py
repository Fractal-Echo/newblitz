"""league_headshots.py: a pack's players -> packs/<id>/headshots.json; make_season_pak.py pak --headshots. Made-up names and ids."""
import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import league_headshots as lh  # noqa: E402
import make_season_pak as msp  # noqa: E402


def research(root):
    d = Path(root) / "AAA"
    d.mkdir(parents=True)
    (d / "selected_players.json").write_text(json.dumps({"team_id": "AAA", "players": [
        {"espn_athlete_id": "111", "blitz": {"slot": 3, "last": "O'Neil-Smith", "number": 12}},
        {"espn_athlete_id": "", "blitz": {"slot": 4, "last": "Bravo", "number": 22}}],
        "bench": [{"espn_athlete_id": "333", "blitz": {"slot": 3, "last": "Charlie", "number": 7}}]}))


def pack(root):
    d = Path(root) / "pack"
    d.mkdir()
    (d / "pack.json").write_text(json.dumps({"format": "blitz-pack/2", "id": "tst", "teams": [{
        "id": "AAA", "city": "Test City",
        "players": [{"slot": 3, "last": "O'Neil-Smith", "number": 12}, {"slot": 4, "last": "Bravo", "number": 22}],
        "bench": [{"slot": 3, "last": "Charlie", "number": 7}]}]}))
    return d


class Headshots(unittest.TestCase):
    def test_crew_id_matches_the_apps(self):
        # src/game/crew_league.h id_of: tests/crew_league_test.cpp checks "lg-CGY-22-ONeilSmith" the same way.
        self.assertEqual(lh.crew_id("CGY", 22, "O'Neil-Smith"), "lg-CGY-22-ONeilSmith")

    def test_research_ids_only_for_players_with_one(self):
        with tempfile.TemporaryDirectory() as t:
            research(t)
            got = lh.research_ids(t, {"AAA"})
            self.assertEqual(got, {("AAA", 12, "O'Neil-Smith"): "111", ("AAA", 7, "Charlie"): "333"})

    def test_pack_players_lists_players_and_bench(self):
        with tempfile.TemporaryDirectory() as t:
            _, _, players = lh.pack_players(pack(t))
            self.assertEqual(sorted(p[2] for p in players), ["Bravo", "Charlie", "O'Neil-Smith"])

    def test_pak_needs_the_file_and_marks_headshots(self):
        with tempfile.TemporaryDirectory() as t:
            d = pack(t)
            args = ["pak", "--id", "tst", "--title", "T", "--version", "1", "--pack", str(d), "--out", str(Path(t) / "out"),
                    "--headshots", "on"]
            sys.argv = ["make_season_pak.py"] + args
            with self.assertRaises(SystemExit):
                msp.main()
            (d / "headshots.json").write_text(json.dumps({"format": "blitz-headshots/1", "source": "espn-college-football",
                                                          "players": {"lg-AAA-12-ONeilSmith": "111"}}))
            self.assertEqual(msp.main(), 0)
            data = next((Path(t) / "out").glob("tst-1.nbpak")).read_bytes()
            manifest = msp.check(data, "tst")
            self.assertIs(manifest["headshots"], True)
            self.assertIn("packs/tst/headshots.json", manifest["files"])

    def test_a_bad_headshots_file_is_refused(self):
        files = {"packs/tst/pack.json": json.dumps({"format": "blitz-pack/2", "id": "tst", "teams": []}).encode(),
                 "packs/tst/headshots.json": json.dumps({"format": "blitz-headshots/1", "players": {"a": "../x"}}).encode()}
        data, _ = msp.make_pak_zip(files, {"format": msp.FORMAT, "id": "tst", "title": "T", "version": "1", "min_build": 950})
        with self.assertRaises(ValueError):
            msp.check(data, "tst")


if __name__ == "__main__":
    unittest.main()
