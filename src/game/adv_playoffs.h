// Playoffs only (docs/PLAYOFF_MODE.md 2.9): an Advanced season with no regular season, whose weeks are the rounds of a
// league pak's bracket. The season record keeps its layout (adv_league.h): results by week and game, the final in week
// 21, the first round in week 22 - rounds (week 18 for 12-16 seeds, 17 for 17-32). Every round is worked out again from
// the field and the results (playoff_bracket.cpp), so a save is the record alone; the field comes from the pak.
// Pure C++ (no game memory): tests/adv_playoffs_test.cpp, make test-playoff. adv_engine.cpp connects it to the game.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "adv_league.h"
#include "playoff_bracket.h"

namespace adv {
    struct PlayoffField {
        playoff::Format fmt;     // with the pak's round names and title
        std::vector<int> seeds;  // team indices (game slots), seed order: group 0's 1..n, then group 1's
        int first_week = 0;      // the first round's week (total_weeks - rounds)
        int rounds() const { return playoff::rounds(fmt); }
        bool in_field(int team) const;
    };

    // A field the season can play: "" or why not (too many rounds or games a week, a team twice, a bad index).
    std::string make_field(PlayoffField& out, const playoff::Format& f, const std::vector<int>& seeds);

    // The bracket as recorded: the field and every played result (a result is (week, game): game = its place in
    // playoff::round_games of that round). Ties never stand (score_tie_break below); a tied entry is skipped.
    playoff::Bracket field_bracket(const PlayoffField& pf, const Results& r);

    // A week's games ({away, home}, home the better seed; -1 a side not known yet), in record order. Empty for the weeks
    // before the first round.
    std::vector<Game> field_games(const PlayoffField& pf, const Results& r, int week);
    // The teams resting in the first round (the top seeds), shown as byes that week.
    std::vector<int> field_byes(const PlayoffField& pf, int week);

    int field_round(const PlayoffField& pf, int week);  // -1 before the first round
    std::string field_week_name(const PlayoffField& pf, int week);  // the round's name (before the first round: the first's)
    int field_seed(const PlayoffField& pf, int team);    // 1-based within its group, 0 if not in the field
    int field_group(const PlayoffField& pf, int team);   // its group, -1 if not in the field
    int field_champion(const PlayoffField& pf, const Results& r);  // the team, -1 until the final is played
    bool field_eliminated(const PlayoffField& pf, const Results& r, int team);

    // The standings screen's "divisions": the field by seed in parts of at most 4 (a group's own parts with two groups),
    // at most 8. Their names ("SEEDS 1-4", "AFC 5-7") and lines (bracket games only: W/L, points for and against).
    int field_parts(const PlayoffField& pf);
    std::string field_part_name(const PlayoffField& pf, int part);
    std::vector<TeamLine> field_standings(const PlayoffField& pf, const Results& r, int part);

    // The end of a bracket season, for a champion screen (the season's one place: adv_engine.cpp adv_playoffs_season_over).
    // Teams are indices (-1 none); the engine adds the pak's ids and names.
    struct SeasonEnd {
        struct Step {               // one round of a team's run
            int round = 0;
            std::string round_name;
            bool bye = false;       // rested (a top seed's first round)
            int opponent = -1, score = 0, opponent_score = 0;
            bool won = false;
        };
        std::string title;          // the bracket's ("CFP CHALLENGE")
        int champion = -1, champion_seed = 0, runner_up = -1, runner_up_seed = 0;
        int champion_score = 0, runner_up_score = 0;  // the final
        std::vector<Step> champion_path;
        int user = -1, user_seed = 0;  // Your Team (0 seed: not in the field)
        std::vector<Step> user_path;
        std::string user_reached;   // the round it went out in, "Champion", or "" (not in the field)
        bool user_won = false;
    };
    SeasonEnd season_end(const PlayoffField& pf, const Results& r, int user);  // champion -1 until the final is played

    // A result that would be a tie (Blitz plays overtime; a simulated game can still end level): the better seed (home)
    // gets a point more, so a bracket never stalls.
    void score_tie_break(uint8_t& home, uint8_t& away);
    // A simulated bracket game that ended tied plays overtime (never a tie): `college` college periods (a possession each
    // from the 25, the 2nd team stopping once ahead; a touchdown goes for two from the 2nd overtime; two-point plays
    // from the 3rd), else Blitz's timed periods (each side 0, 3 or 7) until a period ends with one side ahead. Skills are
    // the teams' CPU skill (3-11). `roll(n)` is a random 0..n-1. Returns what happened, for the log.
    std::string overtime_sim(uint8_t& home, uint8_t& away, int skill_home, int skill_away, bool college,
                             const std::function<int(int)>& roll);
}
