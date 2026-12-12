// make test-crew: Pick Your Crew's roster from a league pak's players (src/game/crew_league.h). Made-up names only.
#include <cstdio>
#include <string>
#include <vector>

#include "../src/game/crew_league.h"
#include "../src/game/league_headshots.h"

namespace {
    int failed = 0, checks = 0;
    void check(bool ok, const std::string& what) {
        checks++;
        if (!ok) {
            failed++;
            std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        }
    }
    blitz::LeagueCrewPlayer P(int slot, const char* last, int number, bool current = false) {
        blitz::LeagueCrewPlayer p;
        p.slot = slot;
        p.last = last;
        p.number = number;
        p.skin = slot % 6;
        p.heavy = slot <= 2 ? 1 : 0;
        p.current = current;
        return p;
    }
    std::vector<blitz::LeagueCrewPlayer> opening() {
        std::vector<blitz::LeagueCrewPlayer> v;
        const char* names[15] = {"Alpha", "Bravo", "Charlie", "Delta", "Echo", "Fox", "Golf", "Hotel",
                                 "India", "Juliet", "Kilo", "Lima", "Mike", "November", "Oscar"};
        for (int s = 0; s < 15; s++) v.push_back(P(s, names[s], 10 + s));
        return v;
    }
}

int main() {
    using namespace blitz::crew_league;
    // A pak with 15 players and no current lineup (the CFP pak): no bench, each slot its player.
    {
        auto r = roster("UGA", opening(), true);
        check(r.players.size() == 15, "15 players, no bench");
        check(r.laid[3] == "lg-UGA-13-Delta", "the QB laid at slot 3: " + r.laid[3]);
        check(r.players[3].pos == "QB" && r.players[3].depth == "qb1", "slot 3 is QB1");
        check(r.players[5].pos == "WR" && r.players[6].pos == "WR" && r.players[6].depth == "wr2", "slots 5-6 are WR1, WR2");
        check(r.players[0].pos == "OL" && r.players[7].pos == "DL" && r.players[12].pos == "DB", "line, D-line, backs");
        check(team_of(r.laid[3]) == "UGA", "the team from an id");
        check(team_of("4038941").empty(), "an ESPN id has no league team");
    }
    // A current lineup: a new QB and WR; League Lineups Current lays them, the opening ones become the bench.
    {
        auto all = opening();
        all.push_back(P(3, "Romeo", 7, true));
        all.push_back(P(5, "Sierra", 1, true));
        all.push_back(P(6, "Golf", 16, true));  // the same player in both: one card
        auto cur = roster("BCL", all, true);
        check(cur.laid[3] == "lg-BCL-7-Romeo", "current QB laid: " + cur.laid[3]);
        check(cur.laid[4] == "lg-BCL-14-Echo", "a slot the current lineup leaves out keeps the opening player");
        check(cur.players.size() == 17, "15 now + 2 opening on the bench (Golf once): " + std::to_string(cur.players.size()));
        int qbs = 0;
        for (const auto& p : cur.players) if (p.pos == "QB") qbs++;
        check(qbs == 2, "two QBs to pick from");
        check(cur.players.back().depth == "wr3" || cur.players[cur.players.size() - 2].depth == "qb2", "bench depth after the starters");
        auto open = roster("BCL", all, false);
        check(open.laid[3] == "lg-BCL-13-Delta", "Opening lays the opening QB");
        check(open.players.size() == 17, "the current players are Opening's bench");
    }
    // A bench (pack.json "bench"): extra players at the starters' slots they back up, never laid, offered after them.
    {
        auto all = opening();
        auto b1 = P(3, "Papa", 2), b2 = P(5, "Quebec", 88), b3 = P(5, "Tango", 81), b4 = P(12, "Uniform", 24);
        for (auto* b : {&b1, &b2, &b3, &b4}) b->bench = true;
        all.insert(all.begin() + 15, {b1, b2, b3, b4});
        auto r = roster("TEX", all, true);  // Current asked for, but no current lineup: the opening one plays
        check(r.players.size() == 19, "15 starters + 4 bench: " + std::to_string(r.players.size()));
        check(r.laid[3] == "lg-TEX-13-Delta" && r.laid[5] == "lg-TEX-15-Fox", "the bench doesn't replace a starter");
        int qbs = 0, wrs = 0, dbs = 0;
        for (const auto& p : r.players) qbs += p.pos == "QB", wrs += p.pos == "WR", dbs += p.pos == "DB";
        check(qbs == 2 && wrs == 4 && dbs == 3, "bench players take their slot's position (QB 2, WR 4, DB 3)");
        bool after = true;
        for (size_t i = 0; i < 15; i++) after = after && r.players[i].id.find("Papa") == std::string::npos;
        check(after, "the starters come first");
        for (const auto& p : r.players)
            if (p.last == "Tango") check(p.depth == "wr4", "a second WR on the bench is WR4: " + p.depth);
        // With a current lineup too: both kinds of extra players are offered.
        all.push_back(P(3, "Romeo", 7, true));
        auto c = roster("TEX", all, true);
        check(c.laid[3] == "lg-TEX-7-Romeo" && c.players.size() == 20, "current QB laid; opening QB and the bench offered");
    }
    // A player with no name (a pak's blank slot) isn't offered; a team with no players has nothing.
    {
        auto all = opening();
        all[9].last = "";
        auto r = roster("X", all, false);
        check(r.laid[9].empty() && r.players.size() == 14, "a blank slot: no card");
        check(roster("Y", {}, true).players.empty(), "no players");
    }
    // Names with punctuation stay ids of letters and digits after the team.
    check(id_of("CGY", P(4, "O'Neil-Smith", 22)) == "lg-CGY-22-ONeilSmith", "id keeps letters and digits");
    // A league pak's headshots file (made-up ids): the ESPN college source only, digits only, the right format.
    {
        namespace lh = blitz::league_headshots;
        auto m = lh::parse(R"({"format":"blitz-headshots/1","source":"espn-college-football",
            "players":{"lg-AAA-1-Alpha":"123456","lg-AAA-2-Bravo":"../x","lg-AAA-3-Charlie":"","lg-AAA-4-Delta":7}})");
        check(m.size() == 1 && m["lg-AAA-1-Alpha"] == "123456", "headshots: only a digit id is kept");
        check(lh::parse(R"({"format":"blitz-headshots/1","source":"cfl","players":{"a":"1"}})").empty(), "headshots: another source is none");
        check(lh::parse(R"({"format":"blitz-headshots/9","source":"espn-college-football","players":{"a":"1"}})").empty(), "headshots: wrong format");
        check(lh::parse("not json").empty(), "headshots: not json");
        check(lh::athlete_of_key(lh::face_key("123456")) == "123456", "headshots: key round trip");
        check(lh::athlete_of_key("123456").empty() && lh::athlete_of_key("cfb12x").empty(), "headshots: an NFL key isn't a college one");
        check(lh::url_of_key("cfb42").find("/college-football/players/full/42.png") != std::string::npos, "headshots: url");
    }
    std::printf("crew_league: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
