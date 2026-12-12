// Pick Your Crew with a league pak (crew.cpp): a team's players as the pak names them, made into the crew's roster.
// Header only, so tests/crew_league_test.cpp can check it without the app (make test-crew).
#pragma once
#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <string>
#include <vector>

#include "league_rules.h"
#include "rosters_live.h"

namespace blitz::crew_league {
    // A league player's position by the slot the pak gives him (the game's 15: line 0-2, QB 3, RB 4, receivers 5-6,
    // D-line 7-9, linebackers 10-11, backs 12-13, kicker 14).
    inline const char* slot_pos(int slot) {
        static const char* pos[15] = {"OL", "OL", "OL", "QB", "RB", "WR", "WR", "DL", "DL", "DL", "LB", "LB", "DB", "DB", "K"};
        return slot >= 0 && slot < 15 ? pos[slot] : "";
    }

    // "lg-<team>-<number>-<name, letters and digits only>": never an ESPN id (those are all letters and digits), so
    // no photo is fetched and the card shows his Blitz portrait.
    inline std::string id_of(const std::string& team, const LeagueCrewPlayer& p) {
        std::string name;
        for (char c : p.last) if (std::isalnum((unsigned char)c)) name += c;
        return "lg-" + team + "-" + std::to_string(p.number) + "-" + name;
    }
    // The team in an id from id_of ("" if it isn't one).
    inline std::string team_of(const std::string& id) {
        if (id.rfind("lg-", 0) != 0) return "";
        size_t b = id.find('-', 3);
        return b == std::string::npos ? "" : id.substr(3, b - 3);
    }

    struct Roster {
        std::vector<RosterPlayer> players;  // whoever plays now (slot order), then the rest
        std::array<std::string, 15> laid{};  // per slot, the id playing now ("" none)
    };

    // `all`: the pak's opening players, its bench, then its current lineup's (content_pack_tp.cpp league_crew_players).
    // Whoever plays now comes first: the current lineup where `current` (League Lineups says Current) and the team has
    // one (a slot it leaves out keeps the opening player), else the opening roster; then every other player the pak
    // names for the team: its bench (each at the position of the starter's slot he backs up, so he's offered in the
    // rows that slot's players are) and the other lineup's players. A bench player never plays unless picked. One
    // player twice (same name and number) is one. Depth "wr1", "wr2", ... by position in that order.
    inline Roster roster(const std::string& team, const std::vector<LeagueCrewPlayer>& all, bool current) {
        Roster out;
        current = current && std::any_of(all.begin(), all.end(), [](const auto& p) { return p.current; });
        std::array<const LeagueCrewPlayer*, 15> on{};
        for (const auto& p : all)
            if (!p.bench && p.slot >= 0 && p.slot < 15 && p.current == current && !p.last.empty()) on[(size_t)p.slot] = &p;
        if (current)
            for (const auto& p : all)
                if (!p.bench && !p.current && p.slot >= 0 && p.slot < 15 && !p.last.empty() && !on[(size_t)p.slot]) on[(size_t)p.slot] = &p;
        std::map<std::string, int> per_pos;
        auto add = [&](const LeagueCrewPlayer& lp) {
            std::string id = id_of(team, lp);
            for (const auto& q : out.players) if (q.id == id) return id;
            RosterPlayer p;
            p.id = id;
            p.last = lp.last;
            p.team = team;
            p.number = lp.number;
            p.pos = slot_pos(lp.slot);
            std::string lower = p.pos;
            for (char& c : lower) c = (char)std::tolower((unsigned char)c);
            p.depth = lower + std::to_string(++per_pos[p.pos]);
            p.status = "active";
            p.skin = lp.skin;
            p.heavy = lp.heavy;
            out.players.push_back(p);
            return id;
        };
        for (int s = 0; s < 15; s++)
            if (on[(size_t)s]) out.laid[(size_t)s] = add(*on[(size_t)s]);
        for (const auto& p : all)
            if (p.slot >= 0 && p.slot < 15 && !p.last.empty()) add(p);
        return out;
    }
}
