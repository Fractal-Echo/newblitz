// Playoffs only (adv_playoffs.h).
#include "adv_playoffs.h"

#include <algorithm>
#include <functional>
#include <string>
#include <set>

namespace adv {
    namespace {
        std::string id_of(int team) { return std::to_string(team); }
        int team_of(const std::string& id) { return id.empty() ? -1 : std::stoi(id); }

        // The bracket with the field's ids (team indices as text) and no results.
        playoff::Bracket empty_bracket(const PlayoffField& pf) {
            playoff::Bracket b;
            std::vector<std::string> ids;
            for (int t : pf.seeds) ids.push_back(id_of(t));
            playoff::make(b, pf.fmt, ids);
            return b;
        }
    }

    bool PlayoffField::in_field(int team) const { return std::find(seeds.begin(), seeds.end(), team) != seeds.end(); }

    std::string make_field(PlayoffField& out, const playoff::Format& f, const std::vector<int>& seeds) {
        out = PlayoffField{};
        if ((int)seeds.size() != f.groups * f.per_group)
            return f.title + " needs " + std::to_string(f.groups * f.per_group) + " teams, not " + std::to_string(seeds.size());
        std::set<int> seen;
        for (int t : seeds) {
            if (t < 0 || t >= teams) return "a seed isn't one of the teams";
            if (!seen.insert(t).second) return "a team is seeded twice";
        }
        int rounds = playoff::rounds(f);
        if (rounds < 1 || rounds > total_weeks) return "too many rounds";
        out.fmt = f;
        out.seeds = seeds;
        out.first_week = total_weeks - rounds;
        // Every round's games fit a week's 16 results (the first round is the biggest).
        playoff::Bracket b = empty_bracket(out);
        for (int r = 0; r < rounds; r++) {
            if ((int)playoff::round_games(b, r).size() > max_games) {
                out = PlayoffField{};
                return "more than " + std::to_string(max_games) + " games in a round";
            }
        }
        return "";
    }

    playoff::Bracket field_bracket(const PlayoffField& pf, const Results& r) {
        playoff::Bracket b = empty_bracket(pf);
        for (int round = 0; round < pf.rounds(); round++) {
            int week = pf.first_week + round;
            if (week < 0 || week >= total_weeks) break;
            std::vector<playoff::Game> games = playoff::round_games(b, round);
            for (size_t i = 0; i < games.size() && i < (size_t)max_games; i++) {
                const Score& s = r.score[week][i];
                const playoff::Game& g = games[i];
                if (!s.played() || !g.known() || s.home == s.away) continue;
                playoff::Result res;
                res.round = round;
                res.group = g.group;
                res.index = g.index;
                res.high = g.high;
                res.low = g.low;
                res.high_score = s.home;
                res.low_score = s.away;
                b.results.push_back(res);
            }
        }
        return b;
    }

    int field_round(const PlayoffField& pf, int week) {
        int round = week - pf.first_week;
        return round >= 0 && round < pf.rounds() ? round : -1;
    }

    std::vector<Game> field_games(const PlayoffField& pf, const Results& r, int week) {
        std::vector<Game> out;
        int round = field_round(pf, week);
        if (round < 0) return out;
        playoff::Bracket b = field_bracket(pf, r);
        for (const playoff::Game& g : playoff::round_games(b, round)) out.push_back({team_of(g.low), team_of(g.high)});
        if (out.size() > (size_t)max_games) out.resize(max_games);
        return out;
    }

    std::vector<int> field_byes(const PlayoffField& pf, int week) {
        std::vector<int> out;
        if (field_round(pf, week) != 0) return out;
        playoff::Bracket b = empty_bracket(pf);
        std::set<int> playing;
        for (const playoff::Game& g : playoff::round_games(b, 0)) {
            playing.insert(team_of(g.high));
            playing.insert(team_of(g.low));
        }
        for (int t : pf.seeds)
            if (!playing.count(t)) out.push_back(t);
        return out;
    }

    std::string field_week_name(const PlayoffField& pf, int week) {
        int round = field_round(pf, week);
        if (round < 0) round = week < pf.first_week ? 0 : pf.rounds() - 1;
        return playoff::round_name(pf.fmt, round);
    }

    int field_group(const PlayoffField& pf, int team) {
        for (size_t i = 0; i < pf.seeds.size(); i++)
            if (pf.seeds[i] == team) return pf.fmt.per_group > 0 ? (int)i / pf.fmt.per_group : 0;
        return -1;
    }

    int field_seed(const PlayoffField& pf, int team) {
        for (size_t i = 0; i < pf.seeds.size(); i++)
            if (pf.seeds[i] == team) return pf.fmt.per_group > 0 ? (int)i % pf.fmt.per_group + 1 : (int)i + 1;
        return 0;
    }

    int field_champion(const PlayoffField& pf, const Results& r) {
        std::string c = playoff::champion(field_bracket(pf, r));
        return c.empty() ? -1 : team_of(c);
    }

    bool field_eliminated(const PlayoffField& pf, const Results& r, int team) {
        return playoff::eliminated(field_bracket(pf, r), id_of(team));
    }

    namespace {
        struct Part {
            int group = 0, from = 1, to = 1;  // seeds from..to of the group
        };
        std::vector<Part> parts_of(const PlayoffField& pf) {
            std::vector<Part> out;
            for (int g = 0; g < pf.fmt.groups; g++)
                for (int s = 1; s <= pf.fmt.per_group; s += 4) out.push_back({g, s, std::min(pf.fmt.per_group, s + 3)});
            if (out.size() > (size_t)divisions) out.resize(divisions);
            return out;
        }
    }

    int field_parts(const PlayoffField& pf) { return (int)parts_of(pf).size(); }

    std::string field_part_name(const PlayoffField& pf, int part) {
        std::vector<Part> parts = parts_of(pf);
        if (part < 0 || part >= (int)parts.size()) return "";
        const Part& p = parts[(size_t)part];
        std::string head = pf.fmt.groups > 1 && p.group < (int)pf.fmt.group_names.size() ? pf.fmt.group_names[(size_t)p.group] + " "
                                                                                         : std::string(p.from == p.to ? "SEED " : "SEEDS ");
        return head + std::to_string(p.from) + (p.from == p.to ? "" : "-" + std::to_string(p.to));
    }

    std::vector<TeamLine> field_standings(const PlayoffField& pf, const Results& r, int part) {
        std::vector<TeamLine> out;
        std::vector<Part> parts = parts_of(pf);
        if (part < 0 || part >= (int)parts.size()) return out;
        const Part& p = parts[(size_t)part];
        playoff::Bracket b = field_bracket(pf, r);
        for (int s = p.from; s <= p.to; s++) {
            TeamLine l;
            l.team = pf.seeds[(size_t)(p.group * pf.fmt.per_group + s - 1)];
            const std::string id = id_of(l.team);
            for (const playoff::Result& res : b.results) {
                bool high = res.high == id, low = res.low == id;
                if (!high && !low) continue;
                int own = high ? res.high_score : res.low_score, opp = high ? res.low_score : res.high_score;
                Record& where = high ? l.home : l.away;
                if (own > opp) l.all.w++, where.w++;
                else l.all.l++, where.l++;
                l.points_for += own;
                l.points_against += opp;
            }
            out.push_back(l);
        }
        return out;
    }

    void score_tie_break(uint8_t& home, uint8_t& away) {
        if (home != away || home == unplayed) return;
        if (home < 254) home++;
        else away--;
    }

    std::string overtime_sim(uint8_t& home, uint8_t& away, int skill_home, int skill_away, bool college,
                             const std::function<int(int)>& roll) {
        if (home != away || home == unplayed) return "";
        int pts[2] = {home, away};
        const int skill[2] = {std::clamp(skill_home, 3, 11), std::clamp(skill_away, 3, 11)};
        auto chance = [&](int side, int base) { return roll(100) < std::clamp(base + (skill[side] - skill[1 - side]) * 3, 5, 95); };
        std::string log;
        int first = roll(2);
        for (int period = 1; period <= 200 && pts[0] == pts[1]; period++) {
            if (!log.empty()) log += ", ";
            log += "OT" + std::to_string(period) + " ";
            if (college) {
                for (int k = 0; k < 2; k++) {
                    int side = k == 0 ? first : 1 - first;
                    int got = 0;
                    if (period >= 3) got = chance(side, 45) ? 2 : 0;  // a two-point play from the 3
                    else if (chance(side, 45)) got = 6 + (period == 1 ? 1 : chance(side, 45) ? 2 : 0);  // TD, then the try
                    else if (chance(side, 55)) got = 3;  // a field goal, else nothing
                    pts[side] += got;
                    log += (k ? "/" : "") + std::string(side ? "away " : "home ") + std::to_string(got);
                    if (k == 1 && pts[side] > pts[1 - side]) break;  // the 2nd team ahead: over at once
                }
                first = 1 - first;  // the order flips every period
            }
            else {
                for (int side = 0; side < 2; side++) {
                    int got = chance(side, 30) ? 7 : chance(side, 30) ? 3 : 0;
                    pts[side] += got;
                    log += (side ? "/" : "") + std::to_string(got);
                }
            }
        }
        if (pts[0] == pts[1]) pts[0] += 3;  // 200 tied periods: unreachable in practice
        home = (uint8_t)std::min(pts[0], 254);
        away = (uint8_t)std::min(pts[1], 254);
        if (home == away) score_tie_break(home, away);  // only at the 254 cap
        return log;
    }

    SeasonEnd season_end(const PlayoffField& pf, const Results& r, int user) {
        SeasonEnd e;
        e.title = pf.fmt.title;
        e.user = user;
        e.user_seed = field_seed(pf, user);
        playoff::Bracket b = field_bracket(pf, r);
        const int rounds = pf.rounds();
        auto path_of = [&](int team) {
            std::vector<SeasonEnd::Step> path;
            if (field_seed(pf, team) == 0) return path;
            const std::string id = id_of(team);
            for (int round = 0; round < rounds; round++) {
                SeasonEnd::Step st;
                st.round = round;
                st.round_name = playoff::round_name(pf.fmt, round);
                bool found = false;
                for (const playoff::Game& g : playoff::round_games(b, round)) {
                    if (g.high != id && g.low != id) continue;
                    found = true;
                    bool high = g.high == id;
                    st.opponent = (high ? g.low : g.high).empty() ? -1 : team_of(high ? g.low : g.high);
                    if (!g.played()) return path;  // not played yet
                    st.score = high ? g.high_score : g.low_score;
                    st.opponent_score = high ? g.low_score : g.high_score;
                    st.won = g.winner() == id;
                }
                if (!found) {
                    if (round == 0) st.bye = true;  // in the field with no first-round game: a top seed resting
                    else return path;
                }
                path.push_back(st);
                if (!st.bye && !st.won) return path;
            }
            return path;
        };
        std::string champ = playoff::champion(b);
        if (!champ.empty()) {
            e.champion = team_of(champ);
            e.champion_seed = field_seed(pf, e.champion);
            e.champion_path = path_of(e.champion);
            if (!e.champion_path.empty()) {
                const SeasonEnd::Step& fin = e.champion_path.back();
                e.runner_up = fin.opponent;
                e.runner_up_seed = field_seed(pf, fin.opponent);
                e.champion_score = fin.score;
                e.runner_up_score = fin.opponent_score;
            }
        }
        e.user_path = path_of(user);
        e.user_won = e.champion >= 0 && e.champion == user;
        if (e.user_seed == 0) e.user_reached = "";
        else if (e.user_won) e.user_reached = "Champion";
        else if (!e.user_path.empty()) e.user_reached = e.user_path.back().round_name;
        return e;
    }
}
