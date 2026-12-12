#!/usr/bin/env python3
"""A league pak's player photo ids: <pack folder>/headshots.json (src/game/league_headshots.h, read by Pick Your Crew).

  python3 tools/league_headshots.py --pack <pack folder> [--research <dir>/league_pak_research/cfp]
                                    [--espn] [--teams UGA,TEX] [--report <file>]

Each player of pack.json (players and bench) and of lineups/current.json gets the ESPN college-football athlete id of
the real player he is. The id is found by, in order:
  --research: the research's own espn_athlete_id (selected_players*.json, players and bench, matched by team, jersey
              number and the "blitz" last name the pak carries);
  --espn:     ESPN's roster for the team (site.api.espn.com, found by the pack team's city name), matched by jersey
              number and last name. A number ESPN gives to someone with another name, or a name it doesn't have, is
              left without a photo (his Blitz portrait shows); nothing is guessed.
Only ESPN's college football is a source ("source": "espn-college-football"). A league ESPN doesn't carry (the CFL)
gets no file: its crew cards keep the Blitz portraits. The photos themselves are never saved here: the app fetches
them from ESPN by id when a card shows (the same way as the NFL's), and the pak.json "headshots": true
(make_season_pak.py pak --headshots on) is what lets it.

The file names real players, so it lives in the pak and the scratch folders, never in git.
"""
import argparse
import glob
import json
import os
import re
import sys
import urllib.request

API = "https://site.api.espn.com/apis/site/v2/sports/football/college-football"
FORMAT = "blitz-headshots/1"
SOURCE = "espn-college-football"


def alnum(s):
    return "".join(c for c in s if c.isalnum())


def crew_id(team, number, last):
    """src/game/crew_league.h id_of."""
    return f"lg-{team}-{number}-{alnum(last)}"


def norm(s):
    return re.sub(r"[^a-z]", "", s.lower())


def get(url):
    req = urllib.request.Request(url, headers={"User-Agent": "BlitzRecomp roster tools"})
    with urllib.request.urlopen(req, timeout=30) as r:
        return json.load(r)


def pack_players(pack_dir):
    """[(team, number, last)] of every player the pak names: opening players, bench, current lineup."""
    with open(os.path.join(pack_dir, "pack.json")) as f:
        pack = json.load(f)
    out = []
    teams = {t["id"]: t for t in pack["teams"]}
    for t in pack["teams"]:
        for key in ("players", "bench"):
            for p in t.get(key, []):
                if p.get("last") and p.get("number") is not None:
                    out.append((t["id"], p["number"], p["last"]))
    cur = os.path.join(pack_dir, "lineups", "current.json")
    if os.path.exists(cur):
        with open(cur) as f:
            for tid, t in json.load(f).get("teams", {}).items():
                for p in t.get("players", []):
                    if p.get("last") and p.get("number") is not None:
                        out.append((tid, p["number"], p["last"]))
    return pack, teams, out


def research_ids(research, wanted_teams):
    """{(team, number, last): athlete id} from the research handoff's selected_players*.json."""
    found = {}
    for path in sorted(glob.glob(os.path.join(research, "*", "selected_players*.json"))):
        with open(path) as f:
            d = json.load(f)
        team = d.get("team_id") or os.path.basename(os.path.dirname(path))
        for key in ("players", "bench"):
            for p in d.get(key, []):
                b = p.get("blitz") or {}
                aid = str(p.get("espn_athlete_id") or "")
                if aid.isdigit() and b.get("last") and b.get("number") is not None:
                    found[(team, b["number"], b["last"])] = aid
    return found


def espn_team_ids(teams):
    """{pack team id: ESPN team id}, from the pack team's city ("Boise State", "Washington St")."""
    listing = get(f"{API}/teams?limit=500")["sports"][0]["leagues"][0]["teams"]
    by_name = {}
    for t in listing:
        t = t["team"]
        by_name[norm(t["location"])] = t["id"]
    out = {}
    for tid, t in teams.items():
        name = norm(t["city"])
        for cand in (name, name + "e" if name.endswith("stat") else name, re.sub(r"st$", "state", name)):
            if cand in by_name:
                out[tid] = by_name[cand]
                break
    return out


def espn_roster(espn_id):
    """[(number, last name, athlete id)] of ESPN's roster for a team (athletes with a headshot only)."""
    out = []
    for group in get(f"{API}/teams/{espn_id}/roster")["athletes"]:
        for a in group["items"]:
            if a.get("jersey", "").isdigit() and a.get("headshot", {}).get("href") and str(a["id"]).isdigit():
                out.append((int(a["jersey"]), a.get("lastName", ""), str(a["id"])))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--pack", required=True, help="the roster pack folder (pack.json)")
    ap.add_argument("--research", help="the research handoff's folder with <TEAM>/selected_players*.json")
    ap.add_argument("--espn", action="store_true", help="match the rest against ESPN's rosters by number and last name")
    ap.add_argument("--teams", help="only these team ids")
    ap.add_argument("--out", help="default <pack>/headshots.json")
    ap.add_argument("--report", help="a text report of who has no photo")
    args = ap.parse_args()

    pack, teams, players = pack_players(args.pack)
    if args.teams:
        keep = set(args.teams.split(","))
        players = [p for p in players if p[0] in keep]
    ids, how, missing = {}, {}, []
    research = research_ids(args.research, set(teams)) if args.research else {}
    espn = {}
    if args.espn:
        tids = espn_team_ids(teams)
        for tid in sorted({p[0] for p in players}):
            if tid in tids:
                espn[tid] = espn_roster(tids[tid])
            else:
                print(f"{tid}: no ESPN team found for {teams[tid]['city']}", file=sys.stderr)
    for team, number, last in players:
        key = crew_id(team, number, last)
        if key in ids:
            continue
        aid = research.get((team, number, last))
        if aid:
            ids[key], how[key] = aid, "research"
            continue
        if team in espn:
            want = norm(last)
            hits = [r for r in espn[team] if r[0] == number and (norm(r[1]) == want or norm(r[1]).startswith(want) or want.startswith(norm(r[1])) and len(norm(r[1])) >= 3)]
            if len(hits) == 1:
                ids[key], how[key] = hits[0][2], "espn roster"
                continue
        if (team, number, last) not in missing:
            missing.append((team, number, last))
    out = args.out or os.path.join(args.pack, "headshots.json")
    if not ids:
        print("no ids found: no file written (a league ESPN doesn't carry keeps its Blitz portraits)")
        return 1
    with open(out, "w") as f:
        json.dump({"format": FORMAT, "source": SOURCE, "players": dict(sorted(ids.items()))}, f, indent=1)
        f.write("\n")
    total = len({crew_id(*p) for p in players})
    per_how = {h: sum(1 for v in how.values() if v == h) for h in set(how.values())}
    print(f"{out}: {len(ids)} of {total} players have a photo {per_how}")
    lines = [f"{t} #{n} {l}" for t, n, l in missing]
    if args.report:
        with open(args.report, "w") as f:
            f.write("\n".join(lines) + "\n")
    if lines:
        print(f"{len(lines)} without a photo (Blitz portrait): " + "; ".join(lines[:12]) + (" ..." if len(lines) > 12 else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
