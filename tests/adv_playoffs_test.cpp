// Unit tests for Playoffs only, the season side of the bracket (src/game/adv_playoffs.cpp): a league pak's field played
// as an Advanced season's weeks. Run with `make test-playoff`.
#include <cstdio>
#include <cstring>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "../src/game/adv_playoffs.h"

using namespace adv;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            failures++;                                                          \
        }                                                                        \
    } while (0)

static Results empty_results() {
    Results r;
    for (auto& w : r.score)
        for (auto& s : w) s = Score{};
    return r;
}

static bool has(const std::vector<Game>& games, int home, int away) {
    for (const Game& g : games)
        if (g.home == home && g.away == away) return true;
    return false;
}

// Record a week the way adv_engine.cpp does: by its place in the week's games, home's score first.
static void play(Results& r, int week, int home, int home_pts, int away, int away_pts, const PlayoffField& pf) {
    auto games = field_games(pf, r, week);
    for (size_t i = 0; i < games.size(); i++) {
        if (games[i].home == home && games[i].away == away) {
            uint8_t h = (uint8_t)home_pts, a = (uint8_t)away_pts;
            score_tie_break(h, a);
            r.score[week][i] = {a, h};
            return;
        }
    }
    fprintf(stderr, "FAIL: no game %d v %d in week %d\n", home, away, week);
    failures++;
}

// The season's week as adv_engine.cpp's run_week plays it: every known game, the better seed winning unless told.
static void sim_week(Results& r, const PlayoffField& pf, int week, std::mt19937& rng) {
    auto games = field_games(pf, r, week);
    for (size_t i = 0; i < games.size(); i++) {
        if (games[i].home < 0 || games[i].away < 0 || r.score[week][i].played()) continue;
        uint8_t h = (uint8_t)(rng() % 45), a = (uint8_t)(rng() % 45);
        score_tie_break(h, a);
        r.score[week][i] = {a, h};
    }
}

// Pak order: the CFP pak's 12 schools are slots 0-11 (UGA UTAH ND WAKE TEX TENN MIAM BYU IU TTU IOWA BSU = seeds 1-12).
static void test_cfp12() {
    PlayoffField pf;
    std::vector<int> seeds{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    CHECK(make_field(pf, *playoff::format("cfp12"), seeds).empty());
    CHECK(pf.rounds() == 4);
    CHECK(pf.first_week == 18);  // the final in week 21, as the NFL's Super Bowl
    Results r = empty_results();
    for (int w = 0; w < 18; w++) CHECK(field_games(pf, r, w).empty());
    auto w18 = field_games(pf, r, 18);
    CHECK(w18.size() == 4);
    CHECK(has(w18, 7, 8));   // 8 v 9 at the 8
    CHECK(has(w18, 4, 11));  // 5 v 12
    CHECK(has(w18, 6, 9));   // 7 v 10
    CHECK(has(w18, 5, 10));  // 6 v 11
    auto byes = field_byes(pf, 18);
    CHECK(byes == std::vector<int>({0, 1, 2, 3}));
    CHECK(field_byes(pf, 19).empty());
    // Quarterfinals: four games, 1-4 known at home, the visitors TBD.
    auto w19 = field_games(pf, r, 19);
    CHECK(w19.size() == 4);
    for (const Game& g : w19) CHECK(g.home >= 0 && g.home <= 3 && g.away == -1);
    // Upsets: 9, 12, 10, 11 win. Fixed: 1 meets the 8/9 winner.
    play(r, 18, 7, 21, 8, 24, pf);
    play(r, 18, 4, 10, 11, 13, pf);
    play(r, 18, 6, 27, 9, 30, pf);
    play(r, 18, 5, 14, 10, 17, pf);
    w19 = field_games(pf, r, 19);
    CHECK(has(w19, 0, 8));
    CHECK(has(w19, 3, 11));
    CHECK(has(w19, 1, 9));
    CHECK(has(w19, 2, 10));
    CHECK(field_eliminated(pf, r, 7));
    CHECK(!field_eliminated(pf, r, 0));
    // A tie is broken for the better seed.
    play(r, 19, 0, 21, 8, 21, pf);
    CHECK(!field_eliminated(pf, r, 0) && field_eliminated(pf, r, 8));
    play(r, 19, 3, 24, 11, 28, pf);
    play(r, 19, 1, 31, 9, 3, pf);
    play(r, 19, 2, 20, 10, 13, pf);
    auto w20 = field_games(pf, r, 20);
    CHECK(w20.size() == 2);
    CHECK(has(w20, 0, 11));  // the 1/8/9 side v the 4/5/12 side
    CHECK(has(w20, 1, 2));   // 2/7/10 v 3/6/11
    play(r, 20, 0, 24, 11, 27, pf);
    play(r, 20, 1, 14, 2, 17, pf);
    CHECK(field_champion(pf, r) == -1);
    auto w21 = field_games(pf, r, 21);
    CHECK(w21.size() == 1 && w21[0].home == 2 && w21[0].away == 11);  // the better seed at home
    CHECK(season_end(pf, r, 0).champion == -1);  // no champion before the final
    play(r, 21, 2, 20, 11, 23, pf);
    CHECK(field_champion(pf, r) == 11);
    // The season's end (the champion screen's data): the 12 seed's run, the final, Your Team's run.
    SeasonEnd e = season_end(pf, r, 0);
    CHECK(e.champion == 11 && e.champion_seed == 12 && e.runner_up == 2 && e.runner_up_seed == 3);
    CHECK(e.champion_score == 23 && e.runner_up_score == 20);
    CHECK(e.champion_path.size() == 4);
    if (e.champion_path.size() == 4) CHECK(e.champion_path[0].opponent == 4 && e.champion_path[0].score == 13 && e.champion_path[0].won);
    if (e.champion_path.size() == 4) CHECK(e.champion_path[2].opponent == 0 && e.champion_path[2].score == 27 && e.champion_path[2].opponent_score == 24);
    CHECK(e.user_seed == 1 && !e.user_won && e.user_path.size() == 3);
    if (e.user_path.size() == 3) CHECK(e.user_path[0].bye && e.user_path[1].won && e.user_path[1].score == 22 && !e.user_path[2].won);
    CHECK(e.user_reached == playoff::round_name(pf.fmt, 2));
    SeasonEnd won = season_end(pf, r, 11);
    CHECK(won.user_won && won.user_reached == "Champion" && won.user_path.size() == 4);
    SeasonEnd first = season_end(pf, r, 7);
    CHECK(first.user_path.size() == 1 && first.user_reached == playoff::round_name(pf.fmt, 0));
    SeasonEnd out = season_end(pf, r, 20);
    CHECK(out.user_seed == 0 && out.user_reached.empty() && out.user_path.empty() && out.champion == 11);
    // Names: the pak's, before the first round its first.
    playoff::Format named = playoff::named(*playoff::format("cfp12"), {"FIRST ROUND", "QUARTERFINALS", "SEMIFINALS", "CHAMPIONSHIP"}, "CFP CHALLENGE");
    PlayoffField pn;
    CHECK(make_field(pn, named, seeds).empty());
    CHECK(field_week_name(pn, 0) == "FIRST ROUND");
    CHECK(field_week_name(pn, 18) == "FIRST ROUND");
    CHECK(field_week_name(pn, 20) == "SEMIFINALS");
    CHECK(field_week_name(pn, 21) == "CHAMPIONSHIP");
    // Standings: three parts of four seeds; bracket games only.
    CHECK(field_parts(pf) == 3);
    CHECK(field_part_name(pf, 0) == "SEEDS 1-4");
    CHECK(field_part_name(pf, 2) == "SEEDS 9-12");
    auto top = field_standings(pf, r, 0);
    CHECK(top.size() == 4 && top[0].team == 0 && top[0].all.w == 1 && top[0].all.l == 1);
    CHECK(top[0].points_for == 22 + 24 && top[0].points_against == 21 + 27);
    auto low = field_standings(pf, r, 2);
    CHECK(low[3].team == 11 && low[3].all.w == 4 && low[3].all.l == 0 && low[3].away.w == 4);
}

// 24 seeds (the CFP from 2027): 5 rounds from week 17; 9-16 host 17-24, 1-8 rest; fixed 1 meets the 16/17 winner.
static void test_24(bool reseed) {
    PlayoffField pf;
    std::vector<int> seeds;
    for (int i = 0; i < 24; i++) seeds.push_back(i);
    CHECK(make_field(pf, *playoff::format(reseed ? "single24r" : "single24"), seeds).empty());
    CHECK(pf.rounds() == 5 && pf.first_week == 17);
    Results r = empty_results();
    auto w17 = field_games(pf, r, 17);
    CHECK(w17.size() == 8);
    for (const Game& g : w17) CHECK(g.home >= 8 && g.home <= 15 && g.away >= 16 && g.home + g.away == 31);  // seeds sum 25
    CHECK(field_byes(pf, 17).size() == 8);
    // Upsets: every low seed wins (17-24).
    for (const Game& g : w17) play(r, 17, g.home, 10, g.away, 20, pf);
    auto w18 = field_games(pf, r, 18);
    CHECK(w18.size() == 8);
    if (reseed) CHECK(has(w18, 0, 23));  // the best left v the worst left (seed 24)
    else CHECK(has(w18, 0, 16));         // fixed: 1 v the 16/17 winner (seed 17)
    std::mt19937 rng(7);
    for (int w = 18; w < 22; w++) sim_week(r, pf, w, rng);
    CHECK(field_champion(pf, r) >= 0);
    int games = 0;
    for (int w = 0; w < total_weeks; w++)
        for (int i = 0; i < max_games; i++) games += r.score[w][i].played() ? 1 : 0;
    CHECK(games == 23);
    CHECK(field_parts(pf) == 6);
}

// The NFL's 14: two groups of 7 re-seeded, the champions meet (weeks 18-21 as Advanced's own).
static void test_nfl14() {
    PlayoffField pf;
    std::vector<int> seeds{0, 1, 2, 3, 4, 5, 6, 16, 17, 18, 19, 20, 21, 22};
    CHECK(make_field(pf, *playoff::format("nfl14"), seeds).empty());
    CHECK(pf.first_week == 18);
    Results r = empty_results();
    auto wc = field_games(pf, r, 18);
    CHECK(wc.size() == 6);
    CHECK(has(wc, 1, 6) && has(wc, 2, 5) && has(wc, 3, 4));
    CHECK(has(wc, 17, 22) && has(wc, 18, 21) && has(wc, 19, 20));
    CHECK(field_byes(pf, 18) == std::vector<int>({0, 16}));
    // AFC: 7 beats 2; the 1 seed then meets the 7 (re-seeded).
    play(r, 18, 1, 10, 6, 20, pf);
    play(r, 18, 2, 30, 5, 20, pf);
    play(r, 18, 3, 30, 4, 20, pf);
    std::mt19937 rng(3);
    sim_week(r, pf, 18, rng);
    auto div = field_games(pf, r, 19);
    CHECK(div.size() == 4);
    CHECK(has(div, 0, 6));
    CHECK(has(div, 2, 3));
    for (int w = 19; w < 22; w++) sim_week(r, pf, w, rng);
    int champ = field_champion(pf, r);
    CHECK(champ >= 0);
    CHECK(field_part_name(pf, 0) == "AFC 1-4" && field_part_name(pf, 3) == "NFC 5-7");
    CHECK(field_seed(pf, 18) == 3 && field_group(pf, 18) == 1);
    CHECK(field_seed(pf, 9) == 0 && field_group(pf, 9) == -1);
}

// Every size the season holds: 2-32 seeds (more than 32 would need more than 16 games a week), both pairings.
static void test_sizes() {
    std::mt19937 rng(11);
    for (int n = 2; n <= 32; n++) {
        for (bool reseed : {false, true}) {
            PlayoffField pf;
            std::vector<int> seeds;
            for (int i = 0; i < n; i++) seeds.push_back(31 - i);
            std::string fmt = "single" + std::to_string(n) + (reseed ? "r" : "");
            if (!make_field(pf, *playoff::format(fmt), seeds).empty()) {
                fprintf(stderr, "FAIL: %s refused\n", fmt.c_str());
                failures++;
                continue;
            }
            Results r = empty_results();
            for (int w = pf.first_week; w < total_weeks; w++) sim_week(r, pf, w, rng);
            int games = 0;
            for (int w = 0; w < total_weeks; w++)
                for (int i = 0; i < max_games; i++) games += r.score[w][i].played() ? 1 : 0;
            if (games != n - 1 || field_champion(pf, r) < 0) {
                fprintf(stderr, "FAIL: %s: %d games, champion %d\n", fmt.c_str(), games, field_champion(pf, r));
                failures++;
            }
        }
    }
    PlayoffField pf;
    std::vector<int> big;
    for (int i = 0; i < 33; i++) big.push_back(i % 32);
    CHECK(!make_field(pf, *playoff::format("single33"), big).empty());          // 32 slots: a team twice
    CHECK(!make_field(pf, *playoff::format("cfp12"), {0, 1, 2}).empty());       // the wrong count
    CHECK(!make_field(pf, *playoff::format("single2"), {0, 40}).empty());       // not a team index
}

// A season saved and loaded is its record: the same results give the same bracket (two challenges side by side don't
// share anything but the field).
static void test_two_challenges() {
    PlayoffField pf;
    std::vector<int> seeds{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    CHECK(make_field(pf, *playoff::format("cfp12"), seeds).empty());
    Results a = empty_results(), b = empty_results();
    std::mt19937 rng_a(1), rng_b(2);
    sim_week(a, pf, 18, rng_a);
    sim_week(b, pf, 18, rng_b);
    sim_week(b, pf, 19, rng_b);
    // A copy of the record (a save, then a load) reads back the same.
    Results a2;
    std::memcpy(&a2, &a, sizeof a);
    CHECK(playoff::describe(field_bracket(pf, a)) == playoff::describe(field_bracket(pf, a2)));
    CHECK(playoff::current_round(field_bracket(pf, a)) == 1);
    CHECK(playoff::current_round(field_bracket(pf, b)) == 2);
    for (int w = 19; w < 22; w++) sim_week(a, pf, w, rng_a);
    CHECK(field_champion(pf, a) >= 0);
    CHECK(playoff::current_round(field_bracket(pf, b)) == 2);  // b is where it was
}

// A tied simulated bracket game plays overtime (adv_engine.cpp record): never a tie, a winner by a believable margin.
static void test_overtime_sim() {
    std::mt19937 rng{12345};
    auto roll = [&](int n) { return std::uniform_int_distribution<int>(0, n - 1)(rng); };
    int home_wins = 0, long_ones = 0;
    for (int college = 0; college < 2; college++) {
        for (int i = 0; i < 20000; i++) {
            uint8_t h = (uint8_t)(i % 50), a = h;
            int sh = 3 + i % 9, sa = 3 + (i / 9) % 9;
            std::string how = overtime_sim(h, a, sh, sa, college != 0, roll);
            CHECK(h != a);
            CHECK(!how.empty());
            CHECK(h >= i % 50 && a >= i % 50);
            int margin = h > a ? h - a : a - h;
            CHECK(margin <= 8);  // one period's difference: at most a touchdown and two
            home_wins += h > a;
            long_ones += how.find("OT4") != std::string::npos;
        }
    }
    CHECK(home_wins > 15000 && home_wins < 25000);  // no side favoured by the order
    CHECK(long_ones > 0);                          // some go deep (the rule is exercised)
    uint8_t h = 30, a = 31;
    CHECK(overtime_sim(h, a, 7, 7, true, roll).empty() && h == 30 && a == 31);  // not tied: unchanged
    h = a = unplayed;
    CHECK(overtime_sim(h, a, 7, 7, true, roll).empty() && h == unplayed);       // unplayed: unchanged
}

int main() {
    test_overtime_sim();
    test_cfp12();
    test_24(false);
    test_24(true);
    test_nfl14();
    test_sizes();
    test_two_challenges();
    if (failures) {
        fprintf(stderr, "adv_playoffs: %d failure(s)\n", failures);
        return 1;
    }
    printf("adv_playoffs: all tests passed\n");
    return 0;
}
