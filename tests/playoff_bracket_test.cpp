// Unit tests for the Playoffs overlay's brackets (src/game/playoff_bracket.cpp). Run with `make test-playoff`.
#include <cstdio>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "../src/game/playoff_bracket.h"

using namespace playoff;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            failures++;                                                          \
        }                                                                        \
    } while (0)

static bool has_game(const std::vector<Game>& games, const std::string& high, const std::string& low) {
    for (const Game& g : games)
        if (g.high == high && g.low == low) return true;
    return false;
}

// The 2026-27 College Football Playoff field (docs/PLAYOFF_MODE.md), seeds 1-12.
static const std::vector<std::string> cfp = {"UGA", "UTAH", "ND", "WAKE", "TEX", "TENN", "MIA", "BYU", "IND", "TTU", "IOWA", "BSU"};

static void test_cfp12() {
    auto f = format("cfp12");
    CHECK(f.has_value());
    Bracket b;
    CHECK(make(b, *f, cfp).empty());
    CHECK(rounds(b.fmt) == 4);
    // First round: 8v9, 5v12, 7v10, 6v11 at the better seed; 1-4 rest.
    auto r0 = round_games(b, 0);
    CHECK(r0.size() == 4);
    CHECK(has_game(r0, "BYU", "IND"));
    CHECK(has_game(r0, "TEX", "BSU"));
    CHECK(has_game(r0, "MIA", "TTU"));
    CHECK(has_game(r0, "TENN", "IOWA"));
    // Quarterfinals wait for the first round: byes known, the other side TBD.
    auto r1 = round_games(b, 1);
    CHECK(r1.size() == 4);
    for (const Game& g : r1) CHECK(!g.known());
    CHECK(next_game(b)->round == 0);
    // Upsets everywhere: 9, 12, 10, 11 win. Fixed bracket: 1 still plays the 8/9 winner, not the lowest seed left.
    CHECK(record(b, "IND", 24, "BYU", 21));
    CHECK(record(b, "TEX", 10, "BSU", 13));  // either order
    CHECK(record(b, "TTU", 30, "MIA", 27));
    CHECK(record(b, "IOWA", 17, "TENN", 14));
    CHECK(!record(b, "IOWA", 17, "TENN", 14));  // already played
    CHECK(current_round(b) == 1);
    r1 = round_games(b, 1);
    CHECK(has_game(r1, "UGA", "IND"));
    CHECK(has_game(r1, "WAKE", "BSU"));
    CHECK(has_game(r1, "UTAH", "TTU"));
    CHECK(has_game(r1, "ND", "IOWA"));
    CHECK(eliminated(b, "BYU"));
    CHECK(!eliminated(b, "UGA"));
    // A tie isn't a result.
    CHECK(!record(b, "UGA", 21, "IND", 21));
    CHECK(record(b, "UGA", 35, "IND", 7));
    CHECK(record(b, "BSU", 28, "WAKE", 24));
    CHECK(record(b, "UTAH", 31, "TTU", 3));
    CHECK(record(b, "ND", 20, "IOWA", 13));
    // Semifinals: the 1/8/9 side v the 4/5/12 side, and 2/7/10 v 3/6/11.
    auto r2 = round_games(b, 2);
    CHECK(r2.size() == 2);
    CHECK(has_game(r2, "UGA", "BSU"));
    CHECK(has_game(r2, "UTAH", "ND"));
    CHECK(next_game_for(b, "ND").has_value());
    CHECK(!next_game_for(b, "IND").has_value());
    CHECK(record(b, "BSU", 27, "UGA", 24));
    CHECK(record(b, "ND", 17, "UTAH", 14));
    auto r3 = round_games(b, 3);
    CHECK(r3.size() == 1 && r3[0].known());
    CHECK(r3[0].high == "ND" && r3[0].low == "BSU");  // the better seed first
    CHECK(champion(b).empty());
    CHECK(record(b, "BSU", 41, "ND", 38));
    CHECK(champion(b) == "BSU");
    CHECK(current_round(b) == 4);
    CHECK(!next_game(b).has_value());
    CHECK(round_name(b.fmt, 0) == "First Round" && round_name(b.fmt, 3) == "Championship");

    // A save and back.
    auto back = from_json(to_json(b));
    CHECK(back.has_value());
    CHECK(champion(*back) == "BSU");
    CHECK(to_json(*back) == to_json(b));
}

// A league pak's own round names and title (league_rules.h LeaguePlayoff), kept in the save with the league's id.
static void test_league_names() {
    auto f = format("cfp12");
    CHECK(f.has_value());
    Format nf = named(*f, {"FIRST ROUND", "QUARTERFINALS", "SEMIFINALS", "CHAMPIONSHIP"}, "PLAYOFF 2026");
    CHECK(nf.title == "PLAYOFF 2026" && round_name(nf, 1) == "QUARTERFINALS");
    CHECK(named(*f, {"ONLY ONE"}, "").round_names == f->round_names);  // not one per round: the format's own
    Bracket b;
    CHECK(make(b, nf, cfp).empty());
    b.league = "cfp";
    // The first round: 5v12, 6v11, 7v10, 8v9.
    auto r0 = round_games(b, 0);
    CHECK(r0.size() == 4);
    CHECK(has_game(r0, "TEX", "BSU") && has_game(r0, "TENN", "IOWA") && has_game(r0, "MIA", "TTU") && has_game(r0, "BYU", "IND"));
    CHECK(record(b, "BYU", 24, "IND", 17));
    auto back = from_json(to_json(b));
    CHECK(back.has_value());
    CHECK(back->league == "cfp" && back->fmt.title == "PLAYOFF 2026" && round_name(back->fmt, 3) == "CHAMPIONSHIP");
    CHECK(to_json(*back) == to_json(b));
    // A save from before the names were kept: the format's own.
    auto old = from_json(R"({"version":1,"format":"cfp12","seeds":[["UGA","UTAH","ND","WAKE","TEX","TENN","MIA","BYU","IND","TTU","IOWA","BSU"]],"results":[]})");
    CHECK(old.has_value() && old->fmt.title == f->title && old->league.empty());
}

// Future paks' fields (a bigger college playoff, other tournaments): single<N> is any size with byes for the top seeds.
static std::vector<std::string> field_of(int n) {
    std::vector<std::string> t;
    for (int i = 0; i < n; i++) t.push_back("S" + std::to_string(i + 1));
    return t;
}
static int byes(const Bracket& b) {  // first-round teams without a game
    std::set<std::string> playing;
    for (const Game& g : round_games(b, 0)) playing.insert(g.high), playing.insert(g.low);
    int n = 0;
    for (const auto& grp : b.seeds) for (const auto& t : grp) n += playing.count(t) ? 0 : 1;
    return n;
}
static void test_future_sizes() {
    // cfp12 is single12 with the college names.
    Bracket a, c;
    CHECK(make(a, *format("cfp12"), cfp).empty() && make(c, *format("single12"), cfp).empty());
    for (int r = 0; r < 4; r++) {
        auto ga = round_games(a, r), gc = round_games(c, r);
        CHECK(ga.size() == gc.size());
        for (size_t i = 0; i < ga.size() && i < gc.size(); i++) CHECK(ga[i].high == gc[i].high && ga[i].low == gc[i].low);
    }
    // 14: 1 and 2 rest; 3v14 ... 8v9.
    Bracket b14;
    CHECK(make(b14, *format("single14"), field_of(14)).empty());
    CHECK(rounds(b14.fmt) == 4 && round_games(b14, 0).size() == 6 && byes(b14) == 2);
    CHECK(has_game(round_games(b14, 0), "S3", "S14") && has_game(round_games(b14, 0), "S8", "S9"));
    // 16: no byes, 8 games.
    Bracket b16;
    CHECK(make(b16, *format("single16"), field_of(16)).empty());
    CHECK(rounds(b16.fmt) == 4 && round_games(b16, 0).size() == 8 && byes(b16) == 0 && has_game(round_games(b16, 0), "S1", "S16"));
    // 13 (odd): 3 byes; 22, 24 and 32 (the next CFP's likely sizes and the most); re-seeded 14.
    Bracket b13, b22, b24, b32, r14;
    CHECK(make(b13, *format("single13"), field_of(13)).empty() && byes(b13) == 3 && round_games(b13, 0).size() == 5);
    CHECK(make(b22, *format("single22"), field_of(22)).empty() && byes(b22) == 10 && rounds(b22.fmt) == 5 &&
          round_games(b22, 0).size() == 6 && has_game(round_games(b22, 0), "S11", "S22"));
    CHECK(make(b24, *format("single24"), field_of(24)).empty() && byes(b24) == 8 && rounds(b24.fmt) == 5);
    CHECK(make(b32, *format("single32"), field_of(32)).empty() && byes(b32) == 0 && rounds(b32.fmt) == 5);
    CHECK(make(r14, *format("single14r"), field_of(14)).empty() && byes(r14) == 2);
    // A wrong-sized field is refused, not guessed.
    Bracket bad;
    CHECK(!make(bad, *format("single14"), field_of(12)).empty());
    CHECK(!format("cfp14").has_value() && !format("single65").has_value());
}

// NFL: 7 per conference, the 1 seed rests, re-seeded: 1 plays the lowest seed left.
static void test_nfl14() {
    auto f = format("nfl14");
    CHECK(f.has_value());
    std::vector<std::string> teams = {"KC", "BUF", "BAL", "HOU", "LAC", "PIT", "DEN", "DET", "PHI", "TB", "LAR", "MIN", "WSH", "GB"};
    Bracket b;
    CHECK(make(b, *f, teams).empty());
    CHECK(rounds(b.fmt) == 4);
    auto r0 = round_games(b, 0);
    CHECK(r0.size() == 6);
    CHECK(has_game(r0, "BUF", "DEN"));  // 2v7
    CHECK(has_game(r0, "BAL", "PIT"));  // 3v6
    CHECK(has_game(r0, "HOU", "LAC"));  // 4v5
    CHECK(has_game(r0, "PHI", "GB"));
    // AFC: 7 and 6 win, 4 wins: KC (1) plays DEN (7), HOU (4) plays PIT (6). Re-seeded, not fixed.
    CHECK(record(b, "DEN", 20, "BUF", 17));
    CHECK(record(b, "PIT", 20, "BAL", 17));
    CHECK(record(b, "HOU", 20, "LAC", 17));
    // NFC: the favourites win.
    CHECK(record(b, "PHI", 30, "GB", 10));
    CHECK(record(b, "TB", 30, "WSH", 10));
    CHECK(record(b, "LAR", 30, "MIN", 10));
    auto r1 = round_games(b, 1);
    CHECK(r1.size() == 4);
    CHECK(has_game(r1, "KC", "DEN"));
    CHECK(has_game(r1, "HOU", "PIT"));
    CHECK(has_game(r1, "DET", "LAR"));  // 1 v 4
    CHECK(has_game(r1, "PHI", "TB"));   // 2 v 3
    CHECK(record(b, "KC", 1, "DEN", 0));
    CHECK(record(b, "PIT", 1, "HOU", 0));
    CHECK(record(b, "DET", 1, "LAR", 0));
    CHECK(record(b, "TB", 1, "PHI", 0));
    auto r2 = round_games(b, 2);
    CHECK(has_game(r2, "KC", "PIT"));
    CHECK(has_game(r2, "DET", "TB"));
    CHECK(record(b, "PIT", 9, "KC", 3));
    CHECK(record(b, "DET", 9, "TB", 3));
    auto r3 = round_games(b, 3);
    CHECK(r3.size() == 1 && r3[0].high == "PIT" && r3[0].low == "DET");  // the AFC's champion listed first
    CHECK(round_name(b.fmt, 3) == "Super Bowl");
    CHECK(record(b, "DET", 31, "PIT", 30));
    CHECK(champion(b) == "DET");
}

// Every size from 2 to 64, fixed and re-seeded, played out with random results: every team plays until it loses,
// one champion, n - 1 games.
static void test_any_size() {
    std::mt19937 rng(7);
    for (int n = 2; n <= 64; n++) {
        for (const char* suffix : {"", "r"}) {
            auto f = format("single" + std::to_string(n) + suffix);
            CHECK(f.has_value());
            std::vector<std::string> teams;
            for (int i = 0; i < n; i++) teams.push_back("T" + std::to_string(i + 1));
            Bracket b;
            CHECK(make(b, *f, teams).empty());
            int games = 0;
            while (auto g = next_game(b)) {
                int a = (int)(rng() % 40), c = (int)(rng() % 40);
                if (a == c) a++;
                CHECK(record(b, g->high, a, g->low, c));
                if (++games > 200) break;
            }
            CHECK(games == n - 1);
            CHECK(!champion(b).empty());
            std::set<std::string> losers;
            for (const Result& r : b.results) losers.insert(r.high_score > r.low_score ? r.low : r.high);
            CHECK((int)losers.size() == n - 1);
        }
    }
    CHECK(!format("single1").has_value());
    CHECK(!format("single65").has_value());
    CHECK(!format("nope").has_value());
}

static void test_sim_odds() {
    CHECK(sim_win_percent(5, 5) > 55 && sim_win_percent(5, 5) < 65);
    CHECK(sim_win_percent(11, 3) >= 90);
    CHECK(sim_win_percent(3, 11) <= 20);
}

int main() {
    test_cfp12();
    test_league_names();
    test_future_sizes();
    test_nfl14();
    test_any_size();
    test_sim_odds();
    if (failures) {
        fprintf(stderr, "playoff_bracket: %d failure(s)\n", failures);
        return 1;
    }
    printf("playoff_bracket: all tests passed\n");
    return 0;
}
