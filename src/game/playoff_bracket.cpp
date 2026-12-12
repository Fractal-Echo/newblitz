// Playoff brackets (playoff_bracket.h). Every round is worked out again from the seeds and the results, so a save is
// just the field and the scores.
#include "playoff_bracket.h"

#include <algorithm>
#include <cstdlib>
#include <set>

#include "json/json.hpp"

namespace playoff {
    namespace {
        int pow2_at_least(int n) {
            int p = 1;
            while (p < n) p *= 2;
            return p;
        }

        // The standard bracket order of seeds for P = 2^k places: 1 v P, and each half's best meets the other's.
        std::vector<int> standard_order(int p) {
            std::vector<int> order{1};
            for (int size = 2; size <= p; size *= 2) {
                std::vector<int> next;
                for (int s : order) {
                    next.push_back(s);
                    next.push_back(size + 1 - s);
                }
                order = std::move(next);
            }
            return order;
        }

        struct Slot {  // a place in a round: a seed of the group, a bye (0), or not known yet (-1)
            int seed = 0;
        };

        const Result* find_result(const Bracket& b, int round, int group, int index) {
            for (const Result& r : b.results)
                if (r.round == round && r.group == group && r.index == index) return &r;
            return nullptr;
        }

        std::string team_of(const Bracket& b, int group, int seed) {
            if (group < 0 || group >= (int)b.seeds.size() || seed < 1 || seed > (int)b.seeds[group].size()) return "";
            return b.seeds[group][seed - 1];
        }

        int seed_of(const Bracket& b, int group, const std::string& team) {
            if (group < 0 || group >= (int)b.seeds.size()) return 0;
            for (size_t i = 0; i < b.seeds[group].size(); i++)
                if (b.seeds[group][i] == team) return (int)i + 1;
            return 0;
        }

        // A group's pairs, round by round. Each pair is two slots; the next round's slots are the pairs' winners.
        std::vector<std::pair<Slot, Slot>> group_pairs(const Bracket& b, int group, int round) {
            const Format& f = b.fmt;
            int n = f.per_group, p = pow2_at_least(n);
            std::vector<Slot> slots;
            if (f.pairing == Pairing::fixed) {
                for (int s : standard_order(p)) slots.push_back({s <= n ? s : 0});
            }
            else {
                for (int s = 1; s <= p; s++) slots.push_back({s <= n ? s : 0});
            }
            auto pair_up = [&](const std::vector<Slot>& in) {
                std::vector<std::pair<Slot, Slot>> out;
                if (f.pairing == Pairing::fixed) {
                    for (size_t i = 0; i + 1 < in.size(); i += 2) out.push_back({in[i], in[i + 1]});
                }
                else {
                    // Best v worst: the slots sorted best first (byes last), folded.
                    std::vector<Slot> sorted = in;
                    bool unknown = std::any_of(sorted.begin(), sorted.end(), [](Slot s) { return s.seed < 0; });
                    if (unknown) {
                        for (size_t i = 0; i + 1 < in.size(); i += 2) out.push_back({{-1}, {-1}});
                        return out;
                    }
                    std::stable_sort(sorted.begin(), sorted.end(), [](Slot a, Slot b) {
                        int ka = a.seed == 0 ? 1000 : a.seed, kb = b.seed == 0 ? 1000 : b.seed;
                        return ka < kb;
                    });
                    for (size_t i = 0; i < sorted.size() / 2; i++) out.push_back({sorted[i], sorted[sorted.size() - 1 - i]});
                }
                return out;
            };
            std::vector<std::pair<Slot, Slot>> pairs = pair_up(slots);
            for (int r = 0; r < round; r++) {
                std::vector<Slot> winners;
                int game = 0;
                for (const auto& [a, c] : pairs) {
                    if (a.seed < 0 || c.seed < 0) winners.push_back({-1});
                    else if (a.seed == 0 || c.seed == 0) winners.push_back({a.seed == 0 ? c.seed : a.seed});  // a bye
                    else {
                        const Result* res = find_result(b, r, group, game);
                        if (res == nullptr || res->high_score == res->low_score) winners.push_back({-1});
                        else winners.push_back({seed_of(b, group, res->high_score > res->low_score ? res->high : res->low)});
                        game++;
                    }
                }
                pairs = pair_up(winners);
            }
            return pairs;
        }

        Game make_game(const Bracket& b, int round, int group, int index, int seed_a, int seed_b) {
            Game g;
            g.round = round;
            g.group = group;
            g.index = index;
            // The better seed first; an unknown side after a known one.
            if (seed_a < 0 || (seed_b > 0 && seed_b < seed_a)) std::swap(seed_a, seed_b);
            g.high_seed = seed_a > 0 ? seed_a : 0;
            g.low_seed = seed_b > 0 ? seed_b : 0;
            g.high = seed_a > 0 ? team_of(b, group, seed_a) : "";
            g.low = seed_b > 0 ? team_of(b, group, seed_b) : "";
            if (const Result* r = find_result(b, round, group, index); r != nullptr && g.known()) {
                g.high_score = r->high == g.high ? r->high_score : r->low_score;
                g.low_score = r->high == g.high ? r->low_score : r->high_score;
            }
            return g;
        }

        std::string champion_of_group(const Bracket& b, int group) {
            int last = group_rounds(b.fmt) - 1;
            auto pairs = group_pairs(b, group, last);
            if (pairs.size() != 1) return "";
            const auto& [a, c] = pairs[0];
            if (a.seed == 0 || c.seed == 0) return team_of(b, group, a.seed == 0 ? c.seed : a.seed);  // a field of one
            if (a.seed < 0 || c.seed < 0) return "";
            Game g = make_game(b, last, group, 0, a.seed, c.seed);
            return g.played() && g.high_score != g.low_score ? g.winner() : "";
        }
    }

    std::optional<Format> format(const std::string& id) {
        Format f;
        f.id = id;
        if (id == "cfp12") {
            f.title = "12-Team Playoff";
            f.per_group = 12;
            f.round_names = {"First Round", "Quarterfinal", "Semifinal", "Championship"};
            return f;
        }
        if (id == "nfl14") {
            f.title = "NFL Playoffs (14 teams)";
            f.groups = 2;
            f.per_group = 7;
            f.pairing = Pairing::reseed;
            f.round_names = {"Wild Card", "Divisional", "Conference", "Super Bowl"};
            f.group_names = {"AFC", "NFC"};
            return f;
        }
        if (id == "nfl12") {
            f.title = "NFL Playoffs (12 teams)";
            f.groups = 2;
            f.per_group = 6;
            f.pairing = Pairing::reseed;
            f.round_names = {"Wild Card", "Divisional", "Conference", "Super Bowl"};
            f.group_names = {"AFC", "NFC"};
            return f;
        }
        if (id.rfind("single", 0) == 0) {
            std::string rest = id.substr(6);
            bool reseed = !rest.empty() && rest.back() == 'r';
            if (reseed) rest.pop_back();
            if (rest.empty() || rest.find_first_not_of("0123456789") != std::string::npos) return std::nullopt;
            int n = atoi(rest.c_str());
            if (n < 2 || n > 64) return std::nullopt;
            f.title = std::to_string(n) + "-Team Bracket";
            f.per_group = n;
            f.pairing = reseed ? Pairing::reseed : Pairing::fixed;
            return f;
        }
        return std::nullopt;
    }

    std::vector<std::string> format_ids() { return {"cfp12", "nfl14", "nfl12", "single8", "single16"}; }

    int group_rounds(const Format& f) {
        int r = 0;
        for (int p = 1; p < f.per_group; p *= 2) r++;
        return r;
    }

    int rounds(const Format& f) { return group_rounds(f) + (f.groups > 1 ? 1 : 0); }

    std::string round_name(const Format& f, int round) {
        int total = rounds(f);
        if (round >= 0 && round < (int)f.round_names.size() && (int)f.round_names.size() == total) return f.round_names[round];
        int left = total - round;  // games' rounds from the end
        if (left == 1) return "Final";
        if (left == 2) return "Semifinal";
        if (left == 3) return "Quarterfinal";
        return "Round " + std::to_string(round + 1);
    }

    Format named(Format f, const std::vector<std::string>& round_names, const std::string& title) {
        if ((int)round_names.size() == rounds(f)) f.round_names = round_names;
        if (!title.empty()) f.title = title;
        return f;
    }

    std::string make(Bracket& b, const Format& f, const std::vector<std::string>& teams) {
        if (f.groups < 1 || f.groups > 2 || f.per_group < 1) return "That bracket's shape isn't supported.";
        if ((int)teams.size() != f.groups * f.per_group)
            return f.title + " needs " + std::to_string(f.groups * f.per_group) + " teams; " + std::to_string(teams.size()) + " given.";
        std::set<std::string> seen;
        for (const std::string& t : teams) {
            if (t.empty()) return "A team is missing.";
            if (!seen.insert(t).second) return t + " is in the field twice.";
        }
        b = Bracket{};
        b.fmt = f;
        for (int g = 0; g < f.groups; g++) b.seeds.emplace_back(teams.begin() + g * f.per_group, teams.begin() + (g + 1) * f.per_group);
        return "";
    }

    std::vector<Game> round_games(const Bracket& b, int round) {
        std::vector<Game> games;
        int inside = group_rounds(b.fmt);
        if (round < 0 || round >= rounds(b.fmt)) return games;
        if (round < inside) {
            for (int g = 0; g < (int)b.seeds.size(); g++) {
                int index = 0;
                for (const auto& [a, c] : group_pairs(b, g, round)) {
                    if (a.seed == 0 || c.seed == 0) continue;  // a bye: no game
                    games.push_back(make_game(b, round, g, index++, a.seed, c.seed));
                }
            }
            return games;
        }
        // The final between the groups' champions: group 0's listed first.
        Game g;
        g.round = round;
        g.group = -1;
        g.high = champion_of_group(b, 0);
        g.low = champion_of_group(b, 1);
        g.high_seed = seed_of(b, 0, g.high);
        g.low_seed = seed_of(b, 1, g.low);
        if (const Result* r = find_result(b, round, -1, 0); r != nullptr && g.known()) {
            g.high_score = r->high == g.high ? r->high_score : r->low_score;
            g.low_score = r->high == g.high ? r->low_score : r->high_score;
        }
        games.push_back(g);
        return games;
    }

    int current_round(const Bracket& b) {
        for (int r = 0; r < rounds(b.fmt); r++) {
            for (const Game& g : round_games(b, r))
                if (!g.played() || g.high_score == g.low_score) return r;
        }
        return rounds(b.fmt);
    }

    std::optional<Game> next_game(const Bracket& b) {
        int r = current_round(b);
        for (const Game& g : round_games(b, r))
            if (g.known() && !g.played()) return g;
        return std::nullopt;
    }

    std::optional<Game> next_game_for(const Bracket& b, const std::string& team) {
        int r = current_round(b);
        for (const Game& g : round_games(b, r))
            if (g.known() && !g.played() && (g.high == team || g.low == team)) return g;
        return std::nullopt;
    }

    std::string champion(const Bracket& b) {
        int last = rounds(b.fmt) - 1;
        if (last < 0) return "";
        auto games = round_games(b, last);
        if (games.size() != 1 || !games[0].played() || games[0].high_score == games[0].low_score) return "";
        return games[0].winner();
    }

    bool eliminated(const Bracket& b, const std::string& team) {
        for (const Result& r : b.results) {
            if (r.high_score == r.low_score) continue;
            std::string loser = r.high_score > r.low_score ? r.low : r.high;
            if (loser == team) return true;
        }
        return false;
    }

    bool record(Bracket& b, const std::string& team_a, int score_a, const std::string& team_b, int score_b) {
        if (score_a == score_b || score_a < 0 || score_b < 0) return false;
        int r = current_round(b);
        for (const Game& g : round_games(b, r)) {
            if (!g.known() || g.played()) continue;
            bool same = g.high == team_a && g.low == team_b, swapped = g.high == team_b && g.low == team_a;
            if (!same && !swapped) continue;
            Result res;
            res.round = g.round;
            res.group = g.group;
            res.index = g.index;
            res.high = g.high;
            res.low = g.low;
            res.high_score = same ? score_a : score_b;
            res.low_score = same ? score_b : score_a;
            b.results.push_back(res);
            return true;
        }
        return false;
    }

    int sim_win_percent(int skill_first, int skill_second) {
        static const int table[17] = {98, 94, 90, 85, 80, 75, 70, 65, 60, 50, 40, 33, 25, 18, 15, 10, 10};
        auto p = [](int d) { return table[std::clamp(d, -8, 8) + 8]; };
        int d = skill_second - skill_first;
        // 95%: the skills as they are; 5%: swapped (the upset). rand()%100 <= p, so p + 1 chances in 100.
        double first = 0.95 * std::min(100, p(d) + 1) + 0.05 * std::min(100, p(-d) + 1);
        return (int)(first + 0.5);
    }

    std::string describe(const Bracket& b) {
        std::string out = b.fmt.title + "\n";
        for (int g = 0; g < (int)b.seeds.size(); g++) {
            if (!b.fmt.group_names.empty()) out += b.fmt.group_names[g] + ": ";
            for (size_t i = 0; i < b.seeds[g].size(); i++) out += (i ? ", " : "") + std::to_string(i + 1) + " " + b.seeds[g][i];
            out += "\n";
        }
        for (int r = 0; r < rounds(b.fmt); r++) {
            out += "\n" + round_name(b.fmt, r) + "\n";
            for (const Game& g : round_games(b, r)) {
                auto side = [&](const std::string& t, int seed) {
                    return t.empty() ? std::string("TBD") : "(" + std::to_string(seed) + ") " + t;
                };
                out += "  " + side(g.low, g.low_seed) + " at " + side(g.high, g.high_seed);
                if (g.played()) out += "   " + std::to_string(g.low_score) + "-" + std::to_string(g.high_score) + ", " + g.winner();
                out += "\n";
            }
        }
        std::string champ = champion(b);
        if (!champ.empty()) out += "\nCHAMPION: " + champ + "\n";
        return out;
    }

    std::string to_json(const Bracket& b) {
        nlohmann::json j;
        j["version"] = 1;
        j["format"] = b.fmt.id;
        j["title"] = b.fmt.title;              // a league pak's own title and round names (named() below)
        j["round_names"] = b.fmt.round_names;
        if (!b.league.empty()) j["league"] = b.league;
        j["seeds"] = b.seeds;
        j["user"] = b.user;
        if (!b.next_high.empty()) j["next"] = {b.next_high, b.next_low};
        if (!b.next_high.empty() && b.next_watch) j["next_watch"] = true;
        nlohmann::json res = nlohmann::json::array();
        for (const Result& r : b.results)
            res.push_back({{"round", r.round}, {"group", r.group}, {"index", r.index}, {"high", r.high}, {"low", r.low},
                           {"high_score", r.high_score}, {"low_score", r.low_score}});
        j["results"] = res;
        return j.dump(1);
    }

    std::optional<Bracket> from_json(const std::string& text) {
        nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
        if (j.is_discarded() || !j.is_object() || j.value("version", 0) != 1) return std::nullopt;
        auto f = format(j.value("format", std::string()));
        if (!f || !j.contains("seeds") || !j["seeds"].is_array()) return std::nullopt;
        std::vector<std::string> teams;
        for (const auto& g : j["seeds"]) {
            if (!g.is_array()) return std::nullopt;
            for (const auto& t : g) {
                if (!t.is_string()) return std::nullopt;
                teams.push_back(t.get<std::string>());
            }
        }
        std::vector<std::string> names;
        if (j.contains("round_names") && j["round_names"].is_array())
            for (const auto& n : j["round_names"]) if (n.is_string()) names.push_back(n.get<std::string>());
        Bracket b;
        if (!make(b, named(*f, names, j.value("title", std::string())), teams).empty()) return std::nullopt;
        b.league = j.value("league", std::string());
        b.user = j.value("user", std::string());
        if (j.contains("next") && j["next"].is_array() && j["next"].size() == 2 && j["next"][0].is_string() && j["next"][1].is_string()) {
            b.next_high = j["next"][0].get<std::string>();
            b.next_low = j["next"][1].get<std::string>();
            b.next_watch = j.value("next_watch", false);
        }
        if (j.contains("results") && j["results"].is_array()) {
            for (const auto& r : j["results"]) {
                if (!r.is_object()) return std::nullopt;
                Result x;
                x.round = r.value("round", -1);
                x.group = r.value("group", 0);
                x.index = r.value("index", 0);
                x.high = r.value("high", std::string());
                x.low = r.value("low", std::string());
                x.high_score = r.value("high_score", 0);
                x.low_score = r.value("low_score", 0);
                b.results.push_back(x);
            }
        }
        return b;
    }
}
