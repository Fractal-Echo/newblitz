// The champion screen: the full-screen celebration at the end of a playoff (playoff_champion.cpp). One entry point,
// show_playoff_champion(), takes everything the screen says; the season code (or the bracket's) fills the struct from
// its own data. Documented in docs/PLAYOFF_MODE.md ("The champion screen").
#pragma once
#include <functional>
#include <string>
#include <vector>

namespace blitz {
    // One game of the champion's road to the title.
    struct PlayoffChampionGame {
        std::string round;      // "FIRST ROUND", "SEMIFINALS", ... as the bracket names it
        std::string opponent;   // the opponent's short code or name ("TEX"); with bye, ignored
        int score_for = 0;      // the champion's points
        int score_against = 0;
        bool bye = false;       // the champion sat this round out: drawn as "BYE" (leave the round out instead to skip it)
    };

    struct PlayoffChampionInfo {
        // What was won.
        std::string title;          // "CFP 2026 CHALLENGE", "NFL PLAYOFFS": the band across the top
        std::string crown_prefix;   // "" (CFP: just CHAMPIONS), "SUPER BOWL" for the NFL: a line above CHAMPIONS

        // Who won.
        std::string team_id;        // the bracket's id (a league pak's team id: "UGA", else the scoreboard code)
        std::string name;           // the whole name, as the lists give it: "GEORGIA BULLDOGS" (or just the city)
        std::string short_name;     // the short name: "GEORGIA" (name is used when empty)
        std::string abbr;           // the scoreboard code: "UGA"
        // The team's own art. The game draws a league pak's team in the NFL team's slot it replaces ("base" in the pak's
        // teams), so give that slot's scoreboard code: "WAS" for Georgia. For an NFL team it's the team's own code. The
        // screen reads the team's logo file from the game's files (a league pak's art is there by the base's file names)
        // and takes the colours from it. Empty or unknown: the screen draws a monogram on a neutral background.
        std::string art_base;
        std::string logo_file;      // optional: the logo's game file name ("l_redskins.wms"), when art_base can't say
        // Optional colours, 0xRRGGBB. 0 = taken from the logo.
        unsigned primary = 0;
        unsigned secondary = 0;

        // The road: every game the champion played, in order; the last is the final.
        std::vector<PlayoffChampionGame> path;

        // The player.
        bool user_is_champion = false;
        std::string user_team_name;  // "TEXAS" ("" when nobody played: a CPU-only bracket)
        std::string user_out_round;  // where the user's run ended, when not champion ("SEMIFINALS"); "" when unknown or never played

        // The two buttons. on_continue always runs when the screen closes (Continue, ✕/A, □/Back, a tap); on_view_bracket
        // runs after View Bracket (△/Y, F on a keyboard, a tap) closes it, and without one the button isn't there.
        std::function<void()> on_continue;
        std::function<void()> on_view_bracket;
    };

    // Shows the champion screen. Any thread: it's put up on the next UI tick. A second call before it closes replaces it.
    void show_playoff_champion(const PlayoffChampionInfo& info);
    bool playoff_champion_shown();   // up now (main thread)
    void playoff_champion_update();  // main thread, every frame (main.cpp)
    void playoff_champion_live(const std::string& args);  // the live command CHAMPION (dev_input.cpp, tools/live.sh)
}
