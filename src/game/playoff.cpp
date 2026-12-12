// Playoffs (branch playoff-mode; docs/PLAYOFF_MODE.md): a bracket of any size that lives in the app, over ordinary
// Arcade games. The game itself never knows there is a bracket:
//   1. the app picks the next game from the bracket (playoff_bracket.cpp) and arms it (the bracket screen,
//      playoff_screen.cpp, or Settings → Teams → Playoffs);
//   2. at the next Arcade team select both cursors start on that game's teams and can't leave them (team_select_bar.cpp
//      jumps them, engine32.cpp's move hook keeps them: allowed() below); after the game's own picks (opponent_select.cpp's
//      hook after the CPU block, ovl_b 0x802F8BC8) the two sides' teams are made the game's in any case;
//   3. at the final whistle (checkpoint.cpp's game-over hook, ovl_a 0x80302138) the two teams and their points are read
//      back and the result goes into the bracket, which is saved and the next game named.
// A game nobody plays is simulated with the game's own odds (playoff::sim_win_percent), or watched: Autopilot plays both
// sides (autopilot.cpp, playoff_watch_game) and the score is recorded as in step 3.
// A bracket game counts in the Arcade record on the Controller Pak like any Arcade game.
//
// The field: a league pak's own (pack.json "league": {"playoff": ...}, league_rules.h), its teams found by the pak's
// team ids (scoreboard codes may repeat in a pak); without one, Settings' Format and Field, by scoreboard code.
// One bracket per league: <app folder>/playoffs/<league>.json ("nfl", "original", or the pak's id), which Save Sync
// carries (save_sync_core.cpp) and Reset Data's backup zips with the folder.
//
// Live command PLAYOFF (tools/live.sh: new <format> <TEAM,TEAM,...> [user] | pak [user] | next | sim | simall | show |
// cancel | status | user <TEAM>).
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "recomp.h"
#include "util/file.h"
#include "recompui/config.h"
#include "recompui/recompui.h"
#include "ultramodern/ultramodern.hpp"
#include "team_store.h"
#include "playoff_bracket.h"
#include "playoff.h"
#if BLITZ_MODERN
#include "league_rules.h"
#endif

namespace blitz {
    void post_notice(const std::string& msg);  // notices.cpp
    void post_status(const std::string& msg);  // notices.cpp: a toast
    uint8_t* monitor_rdram();                  // dev_monitor.cpp
    bool uniform_picker_on();                  // uniform_picker.cpp
    void uniform_season_pick(uint8_t* rdram, int side, int slot, int set);
#if BLITZ_MODERN
    bool league_active();          // content_pack_tp.cpp
    std::string active_pack_id();
    std::string league_title(const std::string& id);  // season_settings.cpp
#endif
#if BLITZ_ENGINE_ORIGINAL
    bool original_game();          // adv_mode.cpp
    bool playoffs_only_mode();     // adv_mode.cpp: the league pak's bracket is its Season (docs/PLAYOFF_MODE.md 2.9)
    std::optional<playoff::Bracket> adv_playoffs_bracket(uint8_t* rdram);  // adv_engine.cpp: that season's bracket
    std::string adv_playoffs_title();
    void league_menu_go_season();  // content_pack_tp.cpp: the main menu onto Season and into it
#endif
}
#if BLITZ_ENGINE_ORIGINAL
extern "C" int32_t blitz_v32_count();  // engine32.cpp: the teams in the list (a league pak's fewer)
#endif

namespace {
    namespace fs = std::filesystem;
    constexpr const char* tab = "playoffs";
    constexpr uint32_t game_mode = 0x8028B998;  // 0 Arcade, 1 Tournament, 2 Season, 3 Play Editor
    constexpr uint32_t phase = 0x802EA420;      // 7 = attract demo
    constexpr uint32_t humans = 0x802EA418;     // a bit per port with a human: 0-1 the left side, 2-3 the right
    constexpr uint32_t chosen = 0x802EA434;     // [side] team slot
    constexpr uint32_t points = 0x802EA43C;     // [side][7 periods]

    int32_t rd(uint8_t* rdram, uint32_t a) { return MEM_W(0, (gpr)(int32_t)a); }
    void wr(uint8_t* rdram, uint32_t a, int32_t v) { MEM_W(0, (gpr)(int32_t)a) = v; }

    std::mutex mutex;  // the bracket and the armed game: the game thread (hooks) and the UI thread (Settings, the screen)
    std::optional<playoff::Bracket> bracket;
    bool loaded = false;
    std::string loaded_key;
    struct Armed {
        bool on = false;
        std::string high, low;
        int round = 0;
        bool watch = false;  // Watch: Autopilot plays both sides (autopilot.cpp), the score is recorded as for a played game
    } armed;
    // Play on the pre-game screen (playoff_pregame.cpp): the armed game's picks. Team select then confirms itself, dresses
    // the teams and skips Pick Your Crew's panel. Cleared with the armed game (a result, another game, cancel).
    struct Ready {
        bool on = false;
        std::string high, low;
        int pick_high = -1, pick_low = -1;  // uniform_picker.cpp's set numbers, -1 game decides
        std::string you;                    // the team a lone player takes ("" Your Team, else the better seed)
    } ready_game;
    bool ready_locked() { return ready_game.on && armed.on && !armed.watch && armed.high == ready_game.high && armed.low == ready_game.low; }

    // Playoffs only (docs/PLAYOFF_MODE.md 2.9): the league pak's bracket is played as its Season, so the bracket shown is
    // the season's (read from the record) and this file's own Arcade bracket stays out of the way (its Settings rows
    // hidden; BLITZ_PLAYOFF_OVERLAY=1 brings them back, the old way, as a fallback).
    bool season_mode() {
#if BLITZ_ENGINE_ORIGINAL
        return blitz::playoffs_only_mode();
#else
        return false;
#endif
    }
    std::optional<playoff::Bracket> season_bracket() {
#if BLITZ_ENGINE_ORIGINAL
        if (season_mode()) return blitz::adv_playoffs_bracket(blitz::monitor_rdram());
#endif
        return std::nullopt;
    }
    // What the Arcade bracket's actions say in Playoffs only (the season plays its games; the screen only shows them).
    const std::string season_says = "The bracket is played in Playoffs (the main menu's Season entry).";
    bool overlay_rows() { return getenv("BLITZ_PLAYOFF_OVERLAY") != nullptr && !season_mode(); }

    std::string upper(std::string s) {
        for (char& c : s) c = (char)std::toupper((unsigned char)c);
        return s;
    }

    // The league whose bracket this is: a league pak's id, else the NFL (Original 1999 its own: other teams).
    std::string league_key() {
        std::string k = "nfl";
#if BLITZ_MODERN
        if (blitz::league_active()) k = blitz::active_pack_id();
#endif
#if BLITZ_ENGINE_ORIGINAL
        if (k == "nfl" && blitz::original_game()) k = "original";
#endif
        std::string out;
        for (char c : k) out += std::isalnum((unsigned char)c) || c == '-' || c == '_' ? (char)std::tolower((unsigned char)c) : '_';
        return out.empty() ? "league" : out;
    }

    fs::path folder() { return recompui::file::get_app_folder_path() / "playoffs"; }
    fs::path save_path() { return folder() / (loaded_key + ".json"); }

    // The pak's own field, copied (a soft restart can drop the pack it points into).
    std::optional<blitz::LeaguePlayoff> pak_playoff() {
#if BLITZ_MODERN
        if (const blitz::LeaguePlayoff* p = blitz::league_playoff()) return *p;
#endif
        return std::nullopt;
    }
    // A league pak's playoff this app can't use: why ("" none, or it can).
    std::string pak_problem() {
#if BLITZ_MODERN
        std::string p = blitz::league_playoff_problem();
        if (!p.empty()) return "This league pak's playoff can't be played here (" + p + "). Arcade and Tournament play as usual.";
#endif
        return "";
    }
    std::vector<std::string> pak_team_ids() {
#if BLITZ_MODERN
        return blitz::league_team_ids();
#else
        return {};
#endif
    }

    std::atomic<uint32_t> revision{0};  // bumped on each save or league change: the bracket screen redraws

    // Before the game starts the league isn't known yet (the pack is read as the game starts, and asking earlier would
    // fix it before a League change in the launcher takes effect): no bracket until then.
    void load_locked() {
        if (!ultramodern::is_game_started()) {
            if (loaded) fprintf(stderr, "[playoff] the game isn't running: no bracket\n");
            loaded = false;
            bracket.reset();
            armed = Armed{};
            return;
        }
        std::string key = league_key();
        if (loaded && key == loaded_key) return;
        loaded = true;
        loaded_key = key;
        revision++;
        bracket.reset();
        armed = Armed{};
        std::error_code ec;
        // 1.0.12 prototype's single file: the NFL's bracket.
        fs::path old = recompui::file::get_app_folder_path() / "playoff_bracket.json";
        if (key == "nfl" && fs::exists(old, ec) && !fs::exists(save_path(), ec)) {
            fs::create_directories(folder(), ec);
            fs::rename(old, save_path(), ec);
        }
        std::ifstream f{save_path()};
        if (!f) {
            fprintf(stderr, "[playoff] league %s: no bracket yet\n", key.c_str());
            return;
        }
        std::stringstream ss;
        ss << f.rdbuf();
        bracket = playoff::from_json(ss.str());
        if (bracket && !bracket->next_high.empty()) {  // the game that was set up, if it's still to be played
            int r = playoff::current_round(*bracket);
            for (const playoff::Game& g : playoff::round_games(*bracket, r))
                if (g.known() && !g.played() && g.high == bracket->next_high && g.low == bracket->next_low)
                    armed = Armed{true, g.high, g.low, r, bracket->next_watch};
        }
        if (bracket) fprintf(stderr, "[playoff] bracket loaded (%s): %s, round %d%s\n", key.c_str(), bracket->fmt.id.c_str(),
                             playoff::current_round(*bracket), armed.on ? (", armed " + armed.high + " v " + armed.low).c_str() : "");
        else fprintf(stderr, "[playoff] %s isn't a bracket this app reads\n", save_path().string().c_str());
    }

    void save_locked() {
        revision++;
        if (!bracket) return;
        std::error_code ec;
        fs::create_directories(folder(), ec);
        fs::path path = save_path(), tmp = path;
        tmp += ".tmp";
        {
            std::ofstream f(tmp, std::ios::trunc);
            f << playoff::to_json(*bracket);
            if (!f) {
                fprintf(stderr, "[playoff] couldn't save %s\n", path.string().c_str());
                return;
            }
        }
        fs::rename(tmp, path, ec);
    }

    // The game set up next, kept in the bracket's file too (so it survives a restart).
    void set_armed_locked(const Armed& a) {
        armed = a;
        if (!ready_locked()) ready_game = Ready{};
        if (!bracket) return;
        bracket->next_high = a.on ? a.high : "";
        bracket->next_low = a.on ? a.low : "";
        bracket->next_watch = a.on && a.watch;
        save_locked();
    }

    std::vector<std::string> split_teams(const std::string& text) {
        std::vector<std::string> out;
        std::string cur;
        auto flush = [&] {
            std::string t;
            for (char c : cur) if (!std::isspace((unsigned char)c)) t += (char)std::toupper((unsigned char)c);
            if (!t.empty()) out.push_back(t);
            cur.clear();
        };
        for (char c : text) {
            if (c == ',' || c == ' ') flush();
            else cur += c;
        }
        flush();
        return out;
    }

    int team_count() {
#if BLITZ_ENGINE_ORIGINAL
        int n = blitz_v32_count();
        return n > 0 && n <= 32 ? n : 32;
#else
        return 31;
#endif
    }

    // The slot of a bracket team: by the league pak's team id, else by scoreboard code; -1 when it isn't here.
    int slot_of(uint8_t* rdram, const std::string& id) {
        if (id.empty()) return -1;
        std::vector<std::string> ids = pak_team_ids();
        for (size_t k = 0; k < ids.size(); k++)
            if (upper(ids[k]) == upper(id)) return (int)k;
        if (rdram == nullptr) return -1;
        int n = team_count();
        for (int t = 0; t < n; t++)
            if (upper(blitz::teamdata::live::abbr(rdram, t)) == upper(id)) return t;
        return -1;
    }

    // What a team is called on screen: its scoreboard code (the id itself when the game isn't running).
    std::string code_of(const std::string& id) {
        uint8_t* rdram = blitz::monitor_rdram();
        int s = slot_of(rdram, id);
        if (rdram == nullptr || s < 0) return id;
        std::string c = upper(blitz::teamdata::live::abbr(rdram, s));
        return c.empty() ? id : c;
    }
    std::string name_of(const std::string& id) {
        uint8_t* rdram = blitz::monitor_rdram();
        int s = slot_of(rdram, id);
        if (rdram == nullptr || s < 0) return "";
        return blitz::teamdata::live::list_name(rdram, s);
    }

    std::string seeded(const playoff::Game& g, bool high) {
        return "(" + std::to_string(high ? g.high_seed : g.low_seed) + ") " + code_of(high ? g.high : g.low);
    }

    std::string game_line(const playoff::Bracket& b, const playoff::Game& g) {
        return playoff::round_name(b.fmt, g.round) + ": " + seeded(g, false) + " at " + seeded(g, true);
    }

    bool has_user(const playoff::Game& g) { return bracket && !bracket->user.empty() && (g.high == bracket->user || g.low == bracket->user); }

    std::optional<playoff::Game> find_locked(const std::string& high, const std::string& low) {
        if (!bracket) return std::nullopt;
        int r = playoff::current_round(*bracket);
        for (const playoff::Game& g : playoff::round_games(*bracket, r))
            if (g.known() && !g.played() && g.high == high && g.low == low) return g;
        return std::nullopt;
    }

    std::string arm_locked(const playoff::Game& g, bool watch = false) {
        set_armed_locked(Armed{true, g.high, g.low, g.round, watch});
        fprintf(stderr, "[playoff] armed: %s v %s (%s)%s\n", g.high.c_str(), g.low.c_str(), playoff::round_name(bracket->fmt, g.round).c_str(),
                watch ? ", to watch" : "");
        if (watch) return game_line(*bracket, g) + ". Start an Arcade game: the CPU plays both sides, you watch.";
        return game_line(*bracket, g) + ". Start an Arcade game: the teams are set for you.";
    }

    // Arm the bracket's next game: Your Team's if it plays this round, else the first one left.
    std::string arm_next_locked() {
        if (!bracket) return "No playoff bracket yet: create one first.";
        std::optional<playoff::Game> g;
        if (!bracket->user.empty()) g = playoff::next_game_for(*bracket, bracket->user);
        if (!g) g = playoff::next_game(*bracket);
        if (!g) {
            std::string champ = playoff::champion(*bracket);
            set_armed_locked(Armed{});
            return champ.empty() ? "No game is ready to play." : "The playoffs are over: " + code_of(champ) + " won it all.";
        }
        return arm_locked(*g);
    }

    // Simulate one game, with the game's odds from the teams' CPU skill (5 when the game isn't running).
    std::string sim_one_locked(const playoff::Game& g) {
        uint8_t* rdram = blitz::monitor_rdram();
        int sk_high = 5, sk_low = 5;
        if (rdram != nullptr) {
            int a = slot_of(rdram, g.high), b = slot_of(rdram, g.low);
            if (a >= 0) sk_high = blitz::teamdata::live::cpu_skill(rdram, a);
            if (b >= 0) sk_low = blitz::teamdata::live::cpu_skill(rdram, b);
        }
        static std::mt19937 rng{std::random_device{}()};
        int p = playoff::sim_win_percent(sk_high, sk_low);
        bool high_wins = (int)(rng() % 100) < p;
        static const int scores[] = {14, 17, 20, 21, 24, 27, 28, 31, 34, 35, 38, 42};
        int win = scores[rng() % 12], lose = scores[rng() % 12];
        if (lose >= win) lose = win - 3 - (int)(rng() % 7);
        if (lose < 0) lose = 0;
        playoff::record(*bracket, g.high, high_wins ? win : lose, g.low, high_wins ? lose : win);
        fprintf(stderr, "[playoff] simulated %s %d - %s %d (skill %d v %d, %d%%)\n", g.high.c_str(), high_wins ? win : lose,
                g.low.c_str(), high_wins ? lose : win, sk_high, sk_low, p);
        if (armed.on && armed.high == g.high && armed.low == g.low) set_armed_locked(Armed{});
        else save_locked();
        std::string winner = high_wins ? g.high : g.low;
        return code_of(winner) + " " + std::to_string(win) + "-" + std::to_string(lose);
    }

    // Simulate the current round's next game if Your Team isn't in it.
    std::string sim_next_locked() {
        if (!bracket) return "No playoff bracket yet.";
        int r = playoff::current_round(*bracket);
        for (const playoff::Game& g : playoff::round_games(*bracket, r))
            if (g.known() && !g.played() && !has_user(g)) return game_line(*bracket, g) + ": " + sim_one_locked(g);
        if (playoff::next_game(*bracket)) return code_of(bracket->user) + " plays next: that one is yours to play.";
        return "No game is ready to simulate.";
    }

    std::string user_id(const std::string& text) {
        std::string u = upper(text);
        if (u.empty() || u == "ANY" || !bracket) return "";
        for (const auto& grp : bracket->seeds)
            for (const std::string& t : grp) if (upper(t) == u) return t;
        for (const auto& grp : bracket->seeds)  // a scoreboard code
            for (const std::string& t : grp) if (upper(code_of(t)) == u) return t;
        return "?";
    }

    std::string make_locked(const playoff::Format& f, const std::vector<std::string>& teams, const std::string& user) {
        playoff::Bracket b;
        std::string why = playoff::make(b, f, teams);
        if (!why.empty()) return why;
        b.league = loaded_key;
        std::optional<playoff::Bracket> prev = std::move(bracket);
        bracket = std::move(b);
        std::string u = user_id(user);
        if (u == "?") {
            bracket = std::move(prev);
            return upper(user) + " isn't in the field.";
        }
        bracket->user = u;
        armed = Armed{};
        save_locked();
        fprintf(stderr, "[playoff] created %s (%s): %zu teams, user %s\n", f.id.c_str(), loaded_key.c_str(), teams.size(), u.empty() ? "-" : u.c_str());
        return bracket->fmt.title + " created: " + std::to_string(teams.size()) + " teams.";
    }

    std::string create_custom_locked(const std::string& fmt_id, const std::vector<std::string>& teams, const std::string& user) {
        auto f = playoff::format(fmt_id);
        if (!f) return "Unknown bracket: " + fmt_id;
        return make_locked(*f, teams, user);
    }

    // The league pak's own field: its format, seeds (team ids), round names and title.
    std::string create_pak_locked(const std::string& user) {
        auto lp = pak_playoff();
        if (std::string why = pak_problem(); !why.empty()) return why;
        if (!lp) return "This league has no playoff field of its own.";
        auto f = playoff::format(lp->format);
        if (!f) return "This league's playoff format (" + lp->format + ") isn't one this app knows.";
        return make_locked(playoff::named(*f, lp->rounds, lp->title), lp->seeds, user);
    }

    recomp::config::Config& config() { return recompui::config::get_config(tab); }

    const std::vector<std::string>& format_list() {
        static const std::vector<std::string> ids = playoff::format_ids();
        return ids;
    }

    // The default format: NFL 14, to match the default Field (14 NFL teams).
    uint32_t nfl14_index() {
        for (size_t i = 0; i < format_list().size(); i++)
            if (format_list()[i] == "nfl14") return (uint32_t)i;
        return 0;
    }

    std::string create_from_settings_locked() {
        recomp::config::Config& c = config();
        std::string user = std::get<std::string>(c.get_option_value("user"));
        if (pak_playoff() || !pak_problem().empty()) return create_pak_locked(user);
        uint32_t fi = std::get<uint32_t>(c.get_option_value("format"));
        std::string fmt = fi < format_list().size() ? format_list()[fi] : "cfp12";
        return create_custom_locked(fmt, split_teams(std::get<std::string>(c.get_option_value("field"))), user);
    }

    // An NFL field to start from (the 2026 regular season's 14 by seed: to be updated from the standings).
    constexpr const char* nfl_2026 = "KC, BUF, BAL, HOU, LAC, PIT, DEN, DET, PHI, TB, LAR, MIN, WAS, GB";

    std::atomic<bool> screen_request{false};
    std::atomic<bool> screen_close_request{false};  // live "PLAYOFF screen close": as its Close button (tests)
}

namespace blitz {
    bool playoff_screen_requested() { return screen_request.exchange(false); }  // playoff_screen.cpp
    bool playoff_screen_close_requested() { return screen_close_request.exchange(false); }
    // The main menu's PLAYOFFS entry. In Playoffs only with no bracket season in play, Season's own menu instead (New or
    // Load a challenge): the main menu's cursor onto it and A.
    void playoff_request_screen() {
#if BLITZ_ENGINE_ORIGINAL
        if (season_mode() && !season_bracket()) {
            blitz::league_menu_go_season();
            fprintf(stderr, "[playoff] entry: no bracket season in play, Season's menu\n");
            return;
        }
#endif
        screen_request = true;
    }
    uint32_t playoff_revision() { return revision.load(); }                    // playoff_screen.cpp

    // Settings: the Playoffs rows (drawn on Teams, settings_layout.h). With a league pak that has its own field, Format
    // and Field hide and Create starts the pak's bracket.
    void playoff_settings_visibility() {
        bool pak = pak_playoff().has_value() || !pak_problem().empty();
        bool off = !overlay_rows();  // the Arcade bracket's rows: kept, not shown (the season plays the bracket now)
        config().update_option_hidden("format", pak || off);
        config().update_option_hidden("field", pak || off);
        for (const char* row : {"show", "user", "create"}) config().update_option_hidden(row, off);
    }

    void create_playoff_tab() {
        recomp::config::Config& c = recompui::config::create_config_tab("Playoffs", tab, false);
        c.add_bool_option("show", "Show Bracket",
                          "The bracket: every round, the scores so far and the next games. Play a game (the next Arcade game "
                          "is set to it) or simulate one, choose Your Team, or start again.", false);
        c.add_option_change_callback("show", [](recomp::config::ConfigValueVariant cur, recomp::config::ConfigValueVariant,
                                                recomp::config::OptionChangeContext ctx) {
            if (ctx != recomp::config::OptionChangeContext::Permanent || !std::get<bool>(cur)) return;
            config().update_option_value("show", false);
            screen_request = true;
        });
        recompui::config::set_option_action(tab, "show", "Show");
        std::vector<recomp::config::ConfigOptionEnumOption> formats;
        for (size_t i = 0; i < format_list().size(); i++)
            formats.push_back({(uint32_t)i, format_list()[i], playoff::format(format_list()[i])->title});
        c.add_enum_option("format", "Playoff Format",
                          "NFL: two conferences of 7 (or 6), re-seeded each round, champions meet in the final. 12-Team "
                          "Playoff: seeds 1-4 rest, then a fixed bracket (the college playoff). Or a plain 8 or 16. A league "
                          "pak with its own playoff uses its own.",
                          formats, nfl14_index());
        c.add_string_option("field", "Field",
                            "The teams by seed, as their scoreboard codes, separated by commas (an NFL field: one conference's "
                            "seeds 1-7, then the other's).", nfl_2026);
        c.add_string_option("user", "Your Team", "The team you play as in a new bracket (the bracket screen changes it later). "
                            "Empty: you choose at each game's team select (one of the two), and nobody's games are simulated "
                            "for you.", "");
        c.add_bool_option("create", "Create Playoffs", "Starts a new bracket from the field (the league pak's own when it has "
                          "one). This league's old bracket is replaced.", false);
        c.add_option_change_callback("create", [](recomp::config::ConfigValueVariant cur, recomp::config::ConfigValueVariant,
                                                  recomp::config::OptionChangeContext ctx) {
            if (ctx != recomp::config::OptionChangeContext::Permanent || !std::get<bool>(cur)) return;
            config().update_option_value("create", false);
            std::string msg;
            {
                std::lock_guard lock{mutex};
                load_locked();
                msg = create_from_settings_locked();
            }
            blitz::post_status(msg);
            screen_request = true;  // the new bracket, to play from
        });
        recompui::config::set_option_action(tab, "create", "Create");
    }

    // Live command PLAYOFF (dev_input.cpp).
    void playoff_live(const std::string& args) {
        std::istringstream ss(args);
        std::string cmd;
        ss >> cmd;
        cmd = upper(cmd);
        if (cmd == "SCREEN") {
            std::string how;
            ss >> how;
            if (upper(how) == "CLOSE") {
                screen_close_request = true;
                fprintf(stderr, "[playoff] screen close asked\n");
                return;
            }
            screen_request = true;
            fprintf(stderr, "[playoff] screen asked\n");
            return;
        }
        std::string msg;
        std::lock_guard lock{mutex};
        load_locked();
        if (cmd == "NEW") {
            std::string fmt, teams, user;
            ss >> fmt >> teams >> user;
            msg = create_custom_locked(fmt, split_teams(teams), user);
        }
        else if (cmd == "PAK") {
            std::string user;
            ss >> user;
            msg = create_pak_locked(user);
        }
        else if (cmd == "USER") {
            std::string user;
            ss >> user;
            std::string u = user_id(user);
            if (bracket && u != "?") {
                bracket->user = u;
                save_locked();
            }
            msg = "user " + (u.empty() ? std::string("any") : u);
        }
        else if (cmd == "NEXT") msg = arm_next_locked();
        else if (cmd == "SIM") msg = sim_next_locked();
        else if (cmd == "SIMALL") {  // every game of the current round but Your Team's
            int n = 0;
            while (bracket && n < 64) {
                std::string line = sim_next_locked();
                if (line.find("yours to play") != std::string::npos || line.rfind("No ", 0) == 0) break;
                n++;
            }
            msg = std::to_string(n) + " game(s) simulated";
        }
        else if (cmd == "CANCEL") {
            set_armed_locked(Armed{});
            msg = "next game cancelled";
        }
        else if (cmd == "SHOW") msg = bracket ? "\n" + playoff::describe(*bracket) : "no bracket";
        else {
            msg = "league " + loaded_key + ", armed " + (armed.on ? armed.high + " v " + armed.low : "-") + ", round " +
                  (bracket ? std::to_string(playoff::current_round(*bracket)) : "-");
        }
        fprintf(stderr, "[playoff] %s\n", msg.c_str());
    }

    // Team select, after the game's CPU pick (opponent_select.cpp blitz_opp_restore): an armed bracket game's teams.
    void playoff_force_teams(uint8_t* rdram) {
        std::lock_guard lock{mutex};
        load_locked();
        if (!armed.on || rd(rdram, game_mode) != 0 || rd(rdram, phase) == 7) return;
        int high = slot_of(rdram, armed.high), low = slot_of(rdram, armed.low);
        if (high < 0 || low < 0) {
            static bool told = false;
            if (!told) {
                told = true;
                blitz::post_notice("Playoffs: " + (high < 0 ? armed.high : armed.low) +
                                   " isn't one of this game's teams (is the right league pak on?). The game is played as picked.");
            }
            fprintf(stderr, "[playoff] can't find %s / %s among the teams\n", armed.high.c_str(), armed.low.c_str());
            return;
        }
        uint32_t h = (uint32_t)rd(rdram, humans);
        bool human[2] = {(h & 3) != 0, (h & 0xC) != 0};
        int picked[2] = {rd(rdram, chosen), rd(rdram, chosen + 4)};
        auto in_game = [&](int t) { return t == high || t == low; };
        int team[2] = {high, low};  // nobody's: the better seed on the left
        int user = bracket && !bracket->user.empty() ? slot_of(rdram, bracket->user) : -1;
        if (human[0] != human[1]) {
            int hs = human[0] ? 0 : 1;
            int mine = in_game(picked[hs]) ? picked[hs] : in_game(user) ? user : high;
            team[hs] = mine;
            team[1 - hs] = mine == high ? low : high;
        }
        else if (human[0] && human[1]) {
            // Both sides played: keep a side's pick when it's one of the two and the other side didn't take it too.
            if (in_game(picked[0]) && picked[1] != picked[0]) {
                team[0] = picked[0];
                team[1] = picked[0] == high ? low : high;
            }
            else if (in_game(picked[1])) {
                team[1] = picked[1];
                team[0] = picked[1] == high ? low : high;
            }
        }
        wr(rdram, chosen, team[0]);
        wr(rdram, chosen + 4, team[1]);
        fprintf(stderr, "[playoff] team select: left %s (picked %d), right %s (picked %d), humans %x\n",
                blitz::teamdata::live::abbr(rdram, team[0]).c_str(), picked[0], blitz::teamdata::live::abbr(rdram, team[1]).c_str(),
                picked[1], h);
        // The pre-game screen's uniforms, by team (whichever side it ended up on), as Season's pre-game screen puts its in.
        if (ready_locked() && blitz::uniform_picker_on()) {
            for (int s = 0; s < 2; s++) blitz::uniform_season_pick(rdram, s, team[s], team[s] == high ? ready_game.pick_high : ready_game.pick_low);
        }
    }

    // Pick Your Crew's preview of the CPU's team, and Choose CPU Opponent's starting team (opponent_select.cpp): an armed
    // game's other team.
    int playoff_preview(uint8_t* rdram, int cpu_side) {
        std::lock_guard lock{mutex};
        load_locked();
        if (!armed.on || rd(rdram, game_mode) != 0) return -1;
        int high = slot_of(rdram, armed.high), low = slot_of(rdram, armed.low);
        if (high < 0 || low < 0) return -1;
        int mine = rd(rdram, chosen + 4 * (1 - cpu_side));
        if (mine == high) return low;
        if (mine == low) return high;
        int user = bracket && !bracket->user.empty() ? slot_of(rdram, bracket->user) : -1;
        return user == low ? high : low;
    }

    // engine32.cpp's move hook (ovl_b 0x802F9B74): a locked cursor steps between the game's two teams (or stays on its
    // one). -1 when there's no lock.
    int playoff_lock_move(uint8_t* rdram, int side, int was) {
        int ok[2];
        int n = playoffs::allowed(rdram, side, ok);
        if (n == 0) return -1;
        if (n == 1) return ok[0];
        return was == ok[0] ? ok[1] : ok[0];
    }

    std::atomic<int64_t> playoff_team_select_ms{0};  // team_select_bar.cpp: the last team-select frame with a game locked

    // The VS screen (autopilot.cpp's hook): this game is the armed one, set to Watch. Autopilot then plays it.
    bool playoff_watch_game(uint8_t* rdram) {
        std::lock_guard lock{mutex};
        if (!armed.on || !armed.watch || rd(rdram, game_mode) != 0 || rd(rdram, phase) == 7) return false;
        int a = rd(rdram, chosen), b = rd(rdram, chosen + 4);
        int high = slot_of(rdram, armed.high), low = slot_of(rdram, armed.low);
        return high >= 0 && low >= 0 && ((a == high && b == low) || (a == low && b == high));
    }
}

namespace blitz::playoffs {
    int allowed(uint8_t* rdram, int side, int out[2]) {
        if (side < 0 || side > 1 || rd(rdram, game_mode) != 0 || rd(rdram, phase) == 7) return 0;
        std::lock_guard lock{mutex};
        load_locked();
        if (!armed.on) return 0;
        int high = slot_of(rdram, armed.high), low = slot_of(rdram, armed.low);
        if (high < 0 || low < 0) return 0;
        uint32_t h = (uint32_t)rd(rdram, humans);
        bool human[2] = {(h & 3) != 0, (h & 0xC) != 0};
        int other = rd(rdram, chosen + 4 * (1 - side));
        if (other == high || other == low) {  // the other side has its team: this one gets the other
            out[0] = other == high ? low : high;
            return 1;
        }
        int user = bracket && !bracket->user.empty() ? slot_of(rdram, bracket->user) : -1;
        if (ready_locked()) {  // set on the pre-game screen: the team chosen there (or Your Team), the better seed failing both
            int you = ready_game.you.empty() ? -1 : slot_of(rdram, ready_game.you);
            if (you == high || you == low) user = you;
            if (user != high && user != low) user = high;
            if (human[0] && human[1]) {  // two players: the left side takes it (player 1's side in the pre-game screen's words)
                out[0] = side == 0 ? user : user == high ? low : high;
                return 1;
            }
        }
        if (human[side] && !human[1 - side] && (user == high || user == low)) {  // Your Team plays: it's yours
            out[0] = user;
            return 1;
        }
        // Two players, or a game that isn't Your Team's: either of the two, the left side starting on the better seed.
        out[0] = side == 0 ? high : low;
        out[1] = side == 0 ? low : high;
        return 2;
    }

    std::string entry_line() {
        // A pak whose Playoffs are its season: no pill on the main menu. The game's own PLAYOFFS entry is the only way in
        // (team, 1.1.0 beta); its menu keeps View Bracket.
        if (season_mode()) return "";
        // The Arcade bracket (the NFL's, or any league's without Playoffs only) is kept but not offered: NFL fans play
        // the game's own Season and its playoffs. BLITZ_PLAYOFF_OVERLAY=1 brings it back.
        if (!overlay_rows()) return "";
        std::lock_guard lock{mutex};
        load_locked();
        if (bracket) {
            std::string champ = playoff::champion(*bracket);
            if (!champ.empty()) return upper(bracket->fmt.title) + "  \xC2\xB7  " + code_of(champ) + " WON IT";
            return upper(bracket->fmt.title) + "  \xC2\xB7  " + upper(playoff::round_name(bracket->fmt, playoff::current_round(*bracket)));
        }
        if (auto lp = pak_playoff()) return upper(lp->title.empty() ? std::string("PLAYOFFS") : lp->title) + "  \xC2\xB7  NEW BRACKET";
        return "";
    }

    std::string team_select_line() {
        std::lock_guard lock{mutex};
        if (!armed.on || !bracket) return "";
        std::string round = upper(playoff::round_name(bracket->fmt, armed.round));
        int hs = 0, ls = 0;
        for (const playoff::Game& g : playoff::round_games(*bracket, armed.round))
            if (g.high == armed.high && g.low == armed.low) hs = g.high_seed, ls = g.low_seed;
        return round + "  \xC2\xB7  (" + std::to_string(ls) + ") " + code_of(armed.low) + " AT (" + std::to_string(hs) + ") " + code_of(armed.high);
    }

    View view() {
        View v;
        std::lock_guard lock{mutex};
        load_locked();
        if (!ultramodern::is_game_started()) {
            v.league = "-";
            v.pak_problem = "The bracket opens once the game has started (its league is read then).";
            return v;
        }
        auto lp = pak_playoff();
        v.pak_field = lp.has_value();
        v.pak_problem = pak_problem();
        if (lp) v.pak_title = lp->title;
#if BLITZ_MODERN
        if (lp && blitz::league_active()) v.full_title = upper(blitz::league_title(blitz::active_pack_id()));
#endif
        v.league = loaded_key == "nfl" ? "NFL" : loaded_key == "original" ? "Original 1999" : lp && !lp->title.empty() ? lp->title : upper(loaded_key);
        std::optional<playoff::Bracket> season = season_bracket();
        const bool in_season = season_mode();
        const playoff::Bracket* shown = in_season ? (season ? &*season : nullptr) : bracket ? &*bracket : nullptr;
        if (!shown) return v;
        const playoff::Bracket& b = *shown;
        v.exists = true;
        v.title = upper(b.fmt.title);
        v.groups = b.fmt.groups;
        v.group_names = b.fmt.group_names;
        v.current_round = playoff::current_round(b);
        v.user = b.user;
        v.user_code = b.user.empty() ? "" : code_of(b.user);
        std::string champ = playoff::champion(b);
        if (!champ.empty()) {
            std::string n = name_of(champ);
            v.champion = n.empty() ? code_of(champ) : upper(n);
        }
        auto team = [&](const std::string& id, int seed) {
            TeamView t;
            t.id = id;
            t.seed = seed;
            if (!id.empty()) {
                t.code = code_of(id);
                t.name = name_of(id);
                t.slot = slot_of(blitz::monitor_rdram(), id);
            }
            return t;
        };
        for (const auto& grp : b.seeds)
            for (size_t i = 0; i < grp.size(); i++) v.field.push_back(team(grp[i], (int)i + 1));
        for (int r = 0; r < playoff::rounds(b.fmt); r++) {
            v.round_names.push_back(upper(playoff::round_name(b.fmt, r)));
            std::vector<GameView> games;
            for (const playoff::Game& g : playoff::round_games(b, r)) {
                GameView gv;
                gv.round = r;
                gv.group = g.group;
                gv.high = team(g.high, g.high_seed);
                gv.low = team(g.low, g.low_seed);
                gv.known = g.known();
                gv.played = g.played();
                gv.high_score = g.high_score;
                gv.low_score = g.low_score;
                gv.playable = !in_season && g.known() && !g.played() && r == v.current_round;  // a season's games are its own
                gv.armed = !in_season && armed.on && armed.high == g.high && armed.low == g.low;
                gv.watch = gv.armed && armed.watch;
                gv.mine = !b.user.empty() && (g.high == b.user || g.low == b.user);
                games.push_back(gv);
            }
            v.rounds.push_back(std::move(games));
        }
        return v;
    }

    std::string play(const std::string& high, const std::string& low, bool watch) {
        if (season_mode()) return season_says;
        std::lock_guard lock{mutex};
        load_locked();
        auto g = find_locked(high, low);
        if (!g) return "That game isn't ready to play.";
        return arm_locked(*g, watch);
    }

    std::string simulate(const std::string& high, const std::string& low) {
        if (season_mode()) return season_says;
        std::lock_guard lock{mutex};
        load_locked();
        auto g = find_locked(high, low);
        if (!g) return "That game isn't ready to play.";
        return game_line(*bracket, *g) + ": " + sim_one_locked(*g);
    }

    bool next_for_play(std::string& high, std::string& low) {
        if (season_mode()) return false;
        std::lock_guard lock{mutex};
        load_locked();
        if (!bracket) return false;
        std::optional<playoff::Game> g;
        if (!bracket->user.empty()) g = playoff::next_game_for(*bracket, bracket->user);
        if (!g) g = playoff::next_game(*bracket);
        if (!g) return false;
        high = g->high;
        low = g->low;
        return true;
    }

    std::string ready(const std::string& high, const std::string& low, int pick_high, int pick_low, const std::string& you) {
        if (season_mode()) return season_says;
        std::lock_guard lock{mutex};
        load_locked();
        auto g = find_locked(high, low);
        if (!g) return "";
        arm_locked(*g, false);
        ready_game = Ready{true, high, low, pick_high, pick_low, you};
        fprintf(stderr, "[playoff] ready: %s v %s, uniforms %d / %d, lone player %s\n", high.c_str(), low.c_str(), pick_high, pick_low,
                you.empty() ? "Your Team" : you.c_str());
        return game_line(*bracket, *g);
    }

    bool is_ready() {
        std::lock_guard lock{mutex};
        return ready_locked();
    }

    bool auto_confirm(uint8_t* rdram) {
        if (rd(rdram, game_mode) != 0 || rd(rdram, phase) == 7) return false;
        std::lock_guard lock{mutex};
        return ready_locked();
    }

    std::string play_next() {
        if (season_mode()) return season_says;
        std::lock_guard lock{mutex};
        load_locked();
        return arm_next_locked();
    }

    std::string simulate_round() {
        if (season_mode()) return season_says;
        std::lock_guard lock{mutex};
        load_locked();
        if (!bracket) return "No playoff bracket yet.";
        int r = playoff::current_round(*bracket), n = 0;
        for (const playoff::Game& g : playoff::round_games(*bracket, r)) {
            if (!g.known() || g.played() || has_user(g)) continue;
            sim_one_locked(g);
            n++;
        }
        if (n == 0) return bracket->user.empty() || !playoff::next_game(*bracket) ? "No game is ready to simulate." : code_of(bracket->user) + " plays next: that one is yours to play.";
        return std::to_string(n) + (n == 1 ? " game" : " games") + " simulated.";
    }

    std::string cycle_user(int dir) {
        if (season_mode()) return season_says;
        std::lock_guard lock{mutex};
        load_locked();
        if (!bracket) return "";
        std::vector<std::string> all{""};
        for (const auto& grp : bracket->seeds) all.insert(all.end(), grp.begin(), grp.end());
        size_t i = 0;
        for (size_t k = 0; k < all.size(); k++) if (all[k] == bracket->user) i = k;
        i = (i + all.size() + (size_t)(dir < 0 ? -1 : 1)) % all.size();
        bracket->user = all[i];
        save_locked();
        return bracket->user;
    }

    std::string create() {
        if (season_mode()) return season_says;
        std::lock_guard lock{mutex};
        load_locked();
        return create_from_settings_locked();
    }

    std::string reset() {
        if (season_mode()) return season_says;
        std::lock_guard lock{mutex};
        load_locked();
        if (!bracket) return create_from_settings_locked();
        std::vector<std::string> teams;
        for (const auto& grp : bracket->seeds) teams.insert(teams.end(), grp.begin(), grp.end());
        playoff::Format f = bracket->fmt;
        std::string user = bracket->user;
        return make_locked(f, teams, user);
    }
}

extern "C" {
    // Game over (checkpoint.cpp's hook, ovl_a 0x80302138): an armed bracket game's result.
    void blitz_playoff_game_over(uint8_t* rdram) {
        std::string msg;
        {
            std::lock_guard lock{mutex};
            if (!armed.on || !bracket || rd(rdram, game_mode) != 0) return;
            int slot[2] = {rd(rdram, chosen), rd(rdram, chosen + 4)};
            int score[2] = {0, 0};
            for (int s = 0; s < 2; s++)
                for (int q = 0; q < 7; q++) score[s] += rd(rdram, points + 4 * (uint32_t)(7 * s + q));
            int high = slot_of(rdram, armed.high), low = slot_of(rdram, armed.low);
            fprintf(stderr, "[playoff] final whistle: %s %d - %s %d\n", blitz::teamdata::live::abbr(rdram, slot[0]).c_str(), score[0],
                    blitz::teamdata::live::abbr(rdram, slot[1]).c_str(), score[1]);
            bool ours = high >= 0 && low >= 0 && ((slot[0] == high && slot[1] == low) || (slot[0] == low && slot[1] == high));
            if (!ours) {
                fprintf(stderr, "[playoff] not the bracket's game (%s v %s): not recorded\n", armed.high.c_str(), armed.low.c_str());
                return;
            }
            std::string team[2] = {slot[0] == high ? armed.high : armed.low, slot[1] == high ? armed.high : armed.low};
            if (score[0] == score[1]) {
                msg = "Playoffs: a tie doesn't settle it. The same game is set for the next Arcade game.";
            }
            else if (playoff::record(*bracket, team[0], score[0], team[1], score[1])) {
                int w = score[0] > score[1] ? 0 : 1;
                std::string round = playoff::round_name(bracket->fmt, armed.round);
                set_armed_locked(Armed{});  // saves
                std::string champ = playoff::champion(*bracket);
                msg = round + ": " + code_of(team[w]) + " beat " + code_of(team[1 - w]) + " " + std::to_string(score[w]) + "-" +
                      std::to_string(score[1 - w]) + ".";
                if (!champ.empty()) {
                    std::string n = name_of(champ);  // "IOWA", not the scoreboard code "IOW"
                    msg += " " + (n.empty() ? code_of(champ) : upper(n)) + " are the champions!";
                }
                else if (auto next = playoff::next_game(*bracket)) msg += " Next: " + game_line(*bracket, *next) + ".";
                fprintf(stderr, "[playoff] recorded: %s\n", msg.c_str());
            }
        }
        if (!msg.empty()) blitz::post_status(msg);
    }
}

extern "C" {
    void func_80279670(uint8_t* rdram, recomp_context* ctx);  // text position
    void func_8027A374(uint8_t* rdram, recomp_context* ctx);  // text create (format, args)

    // VS screen (checkpoint.cpp's hook, main func_8024C264 before 0x8024C8E4; font, group 0x59 and depth still set from
    // the stadium line): the bracket game's round under the helmets, where Season shows its week. 1 when drawn.
    int blitz_playoff_vs(uint8_t* rdram, recomp_context* ctx) {
        std::string line, head = "PLAYOFFS";
        {
            std::lock_guard lock{mutex};
            if (!armed.on || !bracket || rd(rdram, game_mode) != 0) return 0;
            int a = rd(rdram, chosen), b = rd(rdram, chosen + 4);
            int high = slot_of(rdram, armed.high), low = slot_of(rdram, armed.low);
            if (high < 0 || low < 0 || !((a == high && b == low) || (a == low && b == high))) return 0;
            line = upper(playoff::round_name(bracket->fmt, armed.round));
            if (!bracket->league.empty() && bracket->league != "nfl" && bracket->league != "original") head = upper(bracket->fmt.title);
            if (bracket->fmt.groups > 1 && armed.round < playoff::group_rounds(bracket->fmt)) {
                // The conference in front ("AFC DIVISIONAL").
                for (int g = 0; g < (int)bracket->seeds.size() && g < (int)bracket->fmt.group_names.size(); g++)
                    for (const std::string& t : bracket->seeds[g])
                        if (t == armed.high) line = bracket->fmt.group_names[g] + " " + line;
            }
        }
        char msg[64];
        snprintf(msg, sizeof(msg), "\x1b%%dj\x1b%%dc%s  %s", head.substr(0, 16).c_str(), line.substr(0, 24).c_str());
        constexpr uint32_t str = 0x80404180;  // free RDRAM after the checkpoint's line (0x80404100) and the opponent label
        for (size_t i = 0; i <= strlen(msg); i++) MEM_B(0, (gpr)(int32_t)(str + i)) = (int8_t)msg[i];
        gpr regs[5] = {ctx->r2, ctx->r4, ctx->r5, ctx->r6, ctx->r7};
        ctx->r4 = 256;
        ctx->r5 = 120;  // under the helmets (Season's week line's place)
        ctx->r6 = 0x3FC00000;
        func_80279670(rdram, ctx);
        ctx->r4 = (int32_t)str;
        ctx->r5 = 0xA;                  // centred
        ctx->r6 = (int32_t)0xFFFFFF00;  // yellow
        func_8027A374(rdram, ctx);
        ctx->r2 = regs[0]; ctx->r4 = regs[1]; ctx->r5 = regs[2]; ctx->r6 = regs[3]; ctx->r7 = regs[4];
        return 1;
    }
}
