"""league_roster.py: a research file's "bench" -> pack.json teams[].bench (Pick Your Crew's extra players). Made-up names."""
import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import league_roster as lr  # noqa: E402

NAMES = ["Alpha", "Bravo", "Charlie", "Delta", "Echo", "Fox", "Golf", "Hotel", "India", "Juliet", "Kilo", "Lima",
         "Mike", "November", "Oscar"]


def wrapped(slot, last, number, **extra):
    """A research player: metadata around the "blitz" object the pak takes."""
    return {"full_name": f"Test {last}", "player_uid": f"t-{last}", "sources": ["made up"],
            "blitz": {"slot": slot, "last": last, "number": number, "skin": 2, "heavy": 1 if slot <= 2 else 0,
                      "announcer_call": "none", **extra}}


class Bench(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        root = Path(self.tmp.name)
        self.cfg = root / "league.json"
        self.cfg.write_text(json.dumps({"id": "tst", "title": "Test League", "name": "Test", "teams": [
            {"id": "AAA", "base": "DEN", "city": "Alpha City", "nickname": "Ants", "select": "Alpha", "abbr": "AAA"},
            {"id": "BBB", "base": "PIT", "city": "Bravo City", "nickname": "Bees", "select": "Bravo", "abbr": "BBB"}]}))
        self.research = root / "research"
        for tid in ("AAA", "BBB"):
            (self.research / tid).mkdir(parents=True)
            self.write(tid, [])
        self.pack = root / "pak" / "pack.json"
        # An existing pack.json: its art keys stay.
        self.pack.parent.mkdir(parents=True)
        self.pack.write_text(json.dumps({"id": "tst", "teams": [{"id": "AAA", "vs_helmet_right": "aaa_vsr.wms",
                                                                  "set_vs_helmets": {"away": {"left": "a1l.wms", "right": "a1r.wms"}},
                                                                  "uniform_sets": [{"id": "home", "name": "Home"}]}]}))

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, tid, bench, **top):
        d = {"team_id": tid, "players": [wrapped(s, NAMES[s], 10 + s) for s in range(15)],
             "ratings": {"passing": 3}, **top}
        if bench is not None:
            d["bench"] = bench
        (self.research / tid / "selected_players.json").write_text(json.dumps(d))

    def run_tool(self):
        lr.main(["--research", str(self.research), "--pack", str(self.pack), "--league", str(self.cfg)])
        return {t["id"]: t for t in json.loads(self.pack.read_text())["teams"]}

    def test_bench_written_sorted_and_art_kept(self):
        self.write("AAA", [wrapped(5, "Sierra", 88), wrapped(3, "Romeo", 2), wrapped(5, "Tango", 81)])
        teams = self.run_tool()
        bench = teams["AAA"]["bench"]
        self.assertEqual([(b["slot"], b["last"], b["number"]) for b in bench], [(3, "Romeo", 2), (5, "Sierra", 88), (5, "Tango", 81)])
        self.assertEqual(set(bench[0]), {"slot", "last", "number", "skin", "heavy", "announcer_call"})  # no research keys
        self.assertEqual(teams["AAA"]["vs_helmet_right"], "aaa_vsr.wms")
        self.assertIn("set_vs_helmets", teams["AAA"])
        self.assertNotIn("bench", teams["BBB"])  # an empty bench writes no key
        self.assertEqual(len(teams["AAA"]["players"]), 15)

    def test_bench_rules(self):
        for bad in ([wrapped(15, "Sierra", 88)],                 # not a starter's slot
                    [wrapped(5, "Sierra", 100)],                 # number
                    [wrapped(5, "Sierra9", 8)],                  # not drawable
                    [{"full_name": "x", "blitz": {"slot": 5, "number": 8}}],  # no name
                    [wrapped(5, "Sierra", 8, expect={"last": "Fox"})],        # no "expect" on the bench
                    [wrapped(5, "Sierra", 8, colour="red")],     # a key the game rejects
                    [wrapped(5, f"Bench{chr(65 + i % 26)}", i % 99) for i in range(31)]):  # too many
            self.write("AAA", bad)
            with self.assertRaises(SystemExit, msg=str(bad)[:80]):
                self.run_tool()

    def test_bench_key_known_to_the_app(self):
        src = (ROOT / "src/game/content_pack_tp.cpp").read_text()
        self.assertIn('"players", "bench"}, "league team"', src)


if __name__ == "__main__":
    unittest.main()
