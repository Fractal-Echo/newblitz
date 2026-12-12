// Playoff brackets for the Playoffs overlay (docs/PLAYOFF_MODE.md): any field size, byes for the top seeds, one
// bracket or two that meet in a final, fixed (college) or re-seeded (NFL) pairings. Pure C++ (no game memory), so
// it's unit-tested on its own (tests/playoff_bracket_test.cpp, make test-playoff); playoff.cpp connects it to the game.
//
// How a group's bracket is laid out: P = the next power of two at or above its field. Seeds past the field are byes,
// so the top (P - field) seeds rest in the first round.
//   - Fixed: the standard bracket order (for 16: 1 16 8 9 4 13 5 12 2 15 7 10 3 14 6 11), and winners keep their
//     place. 12 teams: 8v9, 5v12, 7v10, 6v11; then 1 v the 8/9 winner, 4 v 5/12, 2 v 7/10, 3 v 6/11; the semifinals
//     1/8/9/4/5/12 and 2/7/10/3/6/11 (the College Football Playoff since 2024).
//   - Reseed: every round, the best remaining seed plays the worst, the second best the second worst, ... (the NFL:
//     7 per conference, 1 rests; 2v7, 3v6, 4v5; then 1 v the lowest left).
// With two groups each plays down to a champion, and the champions meet in a last round (group 0's listed first).
// The better seed is listed first in a game (the home team); in the final, group 0's champion.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace playoff {
    enum class Pairing { fixed, reseed };

    struct Format {
        std::string id, title;
        int groups = 1;     // 1, or 2 brackets whose champions meet in a final
        int per_group = 8;  // teams in each group
        Pairing pairing = Pairing::fixed;
        std::vector<std::string> round_names;  // one per round (rounds(format) of them); generic names if short
        std::vector<std::string> group_names;  // "AFC", "NFC"; empty for one group
    };

    // The built-in formats: "cfp12" (12 teams, 4 byes, fixed), "nfl14" (2 x 7, 1 bye each, re-seeded), "nfl12"
    // (2 x 6, 2 byes each: the NFL 1990-2019 and Blitz 2000's own season), and "single<N>" for any N from 2 to 64
    // (fixed, byes for the top seeds; "single<N>r" re-seeds). nullopt for anything else.
    std::optional<Format> format(const std::string& id);
    std::vector<std::string> format_ids();  // the named ones, for menus

    int group_rounds(const Format& f);  // rounds inside a group (to its champion)
    int rounds(const Format& f);        // all rounds, the final between groups included
    std::string round_name(const Format& f, int round);
    // A format with a league's own round names (used only when there's one per round) and title (when not empty).
    Format named(Format f, const std::vector<std::string>& round_names, const std::string& title);

    struct Game {
        int round = 0, group = 0, index = 0;  // group -1 for the final between groups
        std::string high, low;                 // high = better seed (home); "" = not known yet (TBD)
        int high_seed = 0, low_seed = 0;       // 1-based within the team's group
        int high_score = -1, low_score = -1;   // -1 = not played
        bool known() const { return !high.empty() && !low.empty(); }
        bool played() const { return high_score >= 0 && low_score >= 0; }
        std::string winner() const { return !played() ? "" : high_score >= low_score ? high : low; }
    };

    struct Result {  // what was played: kept in the save
        int round = 0, group = 0, index = 0;
        std::string high, low;
        int high_score = 0, low_score = 0;
    };

    struct Bracket {
        Format fmt;
        std::vector<std::vector<std::string>> seeds;  // [group][seed - 1] team ids (the pack's team abbreviations)
        std::vector<Result> results;
        std::string user;  // the team the player plays as ("" = any: each game's team is asked)
        std::string next_high, next_low;  // the game set up to be played next (playoff.cpp), "" for none
        bool next_watch = false;          // ... to be watched (the CPU plays both sides)
        std::string league;  // the league pak it was made from ("" the NFL): its teams are that pak's team ids
    };

    // A new bracket: `teams` in seed order (group 0's seeds 1..n, then group 1's). Empty string on success, else why not.
    std::string make(Bracket& b, const Format& f, const std::vector<std::string>& teams);

    std::vector<Game> round_games(const Bracket& b, int round);  // TBD sides "" until the earlier games are played
    int current_round(const Bracket& b);                          // first round with an unplayed game; rounds() when done
    std::optional<Game> next_game(const Bracket& b);              // the first playable game of the current round
    std::optional<Game> next_game_for(const Bracket& b, const std::string& team);  // that team's, if it's playable now
    std::string champion(const Bracket& b);                       // "" until the last game is played
    bool eliminated(const Bracket& b, const std::string& team);

    // Record a played game between these two teams in the current round (either order). Ties aren't results (Blitz
    // plays overtime; a tie after it is played again): false, as for a game that isn't in the current round.
    bool record(Bracket& b, const std::string& team_a, int score_a, const std::string& team_b, int score_b);

    // The game's own simulation odds (ovl_b 802FD094's table, docs/ADVANCED_SEASON.md): the first team wins p% of
    // the time, p from the skill gap (98% at +8 down to 10% at -8, 60% when even; the 5% upset swap folded in).
    int sim_win_percent(int skill_first, int skill_second);

    std::string describe(const Bracket& b);  // the bracket as text, round by round

    std::string to_json(const Bracket& b);
    std::optional<Bracket> from_json(const std::string& text);
}
