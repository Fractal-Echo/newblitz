// Playoffs (playoff.cpp): what the bracket screen (playoff_screen.cpp) and team select read and do. Every call locks
// the bracket; the screen's run on the main thread, team select's on the game thread.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace blitz::playoffs {
    struct TeamView {
        std::string id;    // the bracket's id (a league pak's team id, else the scoreboard code); "" = not known yet
        std::string code;  // the scoreboard code shown (the id when the game isn't running)
        std::string name;  // team select's line ("GEORGIA"), or ""
        int seed = 0;
        int slot = -1;     // its game slot (team select's list), -1 when it isn't among this game's teams
    };
    struct GameView {
        int round = 0;
        int group = 0;               // the bracket (0, 1) it belongs to; -1 the final between two groups (the bracket view's mirror)
        TeamView high, low;          // high = the better seed, at home
        int high_score = -1, low_score = -1;
        bool known = false, played = false;
        bool playable = false;       // both teams known, not played, in the current round
        bool armed = false;          // the next Arcade game
        bool watch = false;          // ... set to Watch (the CPU plays both sides)
        bool mine = false;           // Your Team plays in it
    };
    struct View {
        bool exists = false;          // a bracket for this league
        std::string title;            // "PLAYOFF 2026"
        std::string league;           // "Playoff 2026", "NFL"
        std::vector<std::string> round_names;
        std::vector<std::vector<GameView>> rounds;
        int groups = 1;               // 1 bracket, or 2 whose champions meet in the last round (NFL: AFC, NFC)
        std::vector<std::string> group_names;  // "AFC", "NFC"; empty for one group
        int current_round = 0;
        std::string champion;         // code, "" until the last game is played
        std::string user;             // Your Team's id, "" any
        std::string user_code;
        std::vector<TeamView> field;  // every team, by seed (group 0 first)
        bool pak_field = false;       // the league pak has its own playoff (Create uses it)
        std::string pak_title;
        std::string full_title;       // the pak's own title ("CFP 2026 CHALLENGE"), upper case; "" without a pak
        std::string pak_problem;      // the pak's playoff can't be used here (a newer format): why
    };

    View view();
    // Arm that game (current round) as the next Arcade game; watch: the CPU plays both sides (Autopilot) and you watch.
    std::string play(const std::string& high, const std::string& low, bool watch = false);
    std::string simulate(const std::string& high, const std::string& low);  // simulate it with the game's odds
    std::string play_next();
    std::string simulate_round();          // every game of the current round but Your Team's
    std::string cycle_user(int dir);       // Your Team: the next team of the field (or Any)
    std::string create();                  // a new bracket: the pak's field, else Settings' Format and Field
    std::string reset();                   // the same field again, no games played

    // The pre-game screen (playoff_pregame.cpp, Play on the bracket screen): the game Play Next Game would set, without
    // setting it (false when none is ready).
    bool next_for_play(std::string& high, std::string& low);
    // Play on the pre-game screen: that game armed, with each team's uniform (uniform_picker.cpp's numbers: -1 game
    // decides, 0 home, 1 away, 2 + k its sets) and the team a lone player takes ("" Your Team, else the better seed).
    // Team select then picks itself (auto_confirm), dresses the two (playoff_force_teams) and has no Pick Your Crew panel
    // (the crews were picked on the screen). Not saved: after a restart the armed game is played the old way.
    std::string ready(const std::string& high, const std::string& low, int pick_high, int pick_low, const std::string& you);
    bool is_ready();                          // a game set from the pre-game screen is armed
    // Game thread: this team select is the ready game's (Arcade, not the attract demo): its sides confirm themselves.
    bool auto_confirm(uint8_t* rdram);

    // Team select (game thread): the teams this side's cursor may rest on while a bracket game is armed. 0 = no lock,
    // else 1 or 2 slots in out[] (out[0] the one to start on).
    int allowed(uint8_t* rdram, int side, int out[2]);
    // The main menu's PLAYOFFS entry (main thread): "CFP CHALLENGE · FIRST ROUND", or "" when this league has no bracket and
    // no field of its own (no entry then).
    std::string entry_line();
    // Team select's label (main thread): the armed game's round and teams, "" when none.
    std::string team_select_line();
}
