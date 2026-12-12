#pragma once
// A league pak's own rules (pack.json "league": {"rules": {...}}, content_pack_tp.cpp), which Settings → Rules →
// Realism takes as its starting values while the pak is the League and League Rules is on (house_rules.cpp). Every
// value is optional: one the pak leaves out stays as the player's own Realism setting. App only: Export ROM leaves
// them out. Research: build/research/CFL_RULES_PLAN.md.
#include <optional>
#include <string>
#include <vector>

namespace blitz {
    struct LeagueRules {
        std::string name = "League Rules";   // "CFL Rules": what Settings and the log call them
        std::optional<int> downs;            // 3 or 4
        std::optional<int> first_down;       // 30, 20 or 10 (Realism → First Down's choices)
        std::optional<int> two_point;        // the try's spot: 90 (from the 10), 97 (the 3) or 98 (the 2)
        std::optional<int> touchback;        // a kickoff touchback's spot: 20, 25 or 35
        std::optional<int> single;           // 0 off, 1 the 2026 CFL single, 2 the CFL single to 2025
        std::optional<bool> pat_miss;        // Extra Points Can Miss
        int single_spot = 40;                // where the scored-upon team starts after a single (or a kick out of goal)
        std::optional<int> interception_touchback;  // an interception (or fumble) downed in its own end zone: the spot
        // Realism → Overtime's choice value: 3 Blitz's (up to 3), 1 one then a tie, 0 college ("overtime": "blitz", "one",
        // "college"). New in 1.1.0 beta 1.1: older apps refuse a pak with the key (the pak needs that build as min_build).
        std::optional<int> overtime;
        std::string fingerprint;             // the "rules" object as written: a changed one is applied afresh
    };
    // Pick Your Crew with a league pak (crew.cpp): one of a team's players as its pak has him, at his slot (0-14), from the
    // opening roster (pack.json), its bench (pack.json "bench", `bench` set: the slot is the starter's he backs up) or,
    // `current` set, the current lineup (lineups/current.json). content_pack_tp.cpp.
    struct LeagueCrewPlayer {
        int slot = -1;
        std::string last;
        int number = -1, skin = -1, heavy = 0;
        bool current = false;
        bool bench = false;
    };
    std::vector<LeagueCrewPlayer> league_crew_players(const std::string& team_id);

    // The active league pak's rules, or nullptr (no league pak, or one without "rules"). content_pack_tp.cpp.
    const LeagueRules* league_rules();

    // A league pak's own playoff field (pack.json "league": {"playoff": {...}}): the bracket's format (playoff_bracket.h's
    // names: cfp12, nfl14, nfl12, single<N>, single<N>r), the seeds as the pak's team ids (1 seed first), optional round
    // names (first round first) and a title. Older apps refuse the key, so a pak with it needs the build that reads it.
    struct LeaguePlayoff {
        std::string format;
        std::vector<std::string> seeds;
        std::vector<std::string> rounds;
        std::string title;
        std::string problem;  // why this app can't use it ("" it can): the pak still loads, Playoffs is off
    };
    // The active league pak's playoff when this app can use it (a known format and a field that fits), or nullptr.
    const LeaguePlayoff* league_playoff();
    // Why the active league pak's playoff can't be used ("its format ... needs a newer New Blitz"), "" when it can or
    // there's none.
    std::string league_playoff_problem();
    // The active league pak's team ids, a team's index being its slot in the store; empty without a league pak.
    std::vector<std::string> league_team_ids();
    // The same teams' words and art for a screen (the champion screen): pak id, the NFL base whose slot and art files it
    // takes, city, nickname and scoreboard code, as the pak gives them.
    struct LeagueTeamBrief {
        std::string id, base, city, nickname, abbr;
    };
    std::vector<LeagueTeamBrief> league_team_briefs();
}
