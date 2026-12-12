// Player 1's controller gone in a game (the team's two-DualSense test of 1.1.0, 2026-12-12): before, nothing happened. Player 1
// stayed human with no input (the game has no way to drop him, and Co-op Season's hot drop never drops slot 0), and the
// play went on without him. Now the game holds, as under Settings (settings_hold.cpp), under a notice:
//
//   Player 1's controller disconnected
//   The game needs a player 1. Reconnect it to keep playing, or open Settings → Players and choose Make Player 1 on
//   another controller.                                                            [Open Settings]  [Continue]
//
// When: controllers.cpp's player1_lost_since() (port 1's controller went and no waiting controller took its port), for a
// second (a Bluetooth hiccup, or a pad that keeps coming and going, shows nothing), in a game (blitz_play_mode) where player
// 1's controller plays (blitz_port_side: in a human slot) and Autopilot isn't driving, with no other prompt or Settings up.
// Not on a phone or an Android handheld (touch_controls): there the touch controls or the handheld's own controls play as
// player 1. A phone controller (phone_pads.cpp) going isn't a lost player 1 (controllers.cpp). Outside a game, or in one
// player 1 doesn't play, a toast says it once instead ("Player 1's controller disconnected").
//
// It goes when:
//   - the controller is back, or another one takes port 1 (Settings → Players: Make Player 1, Swap): the game carries on,
//     and in the middle of a play it opens the game's own pause menu first (Start, as the app going to the background
//     does), so nobody is caught out; at play select or between plays it just carries on;
//   - Open Settings (or Select, Esc): Settings on the Players tab, the game still held under it. Closed with port 1 still
//     empty, the notice comes back;
//   - Continue (or Back): the game carries on (on a computer the keyboard is player 1); not again for this disconnect;
//   - the game ends under it (Main Menu, Quit): gone; a next game with port 1 still empty asks again.
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

#include "SDL2/SDL.h"
#include "blitz_platform.h"
#include "recompui/config.h"
#include "recompui/recompui.h"
#include "ultramodern/ultramodern.hpp"

extern "C" int blitz_play_mode(void);     // savestate.cpp: 0 menus, 1 play select, 2 the rest of a game
extern "C" int blitz_port_side(int port);  // savestate.cpp: the side a controller plays for, -1 none
extern "C" int blitz_app_in_background(void);

namespace blitz {
    uint32_t player1_lost_since();  // controllers.cpp
    bool autopilot_driving();       // autopilot.cpp
    bool replay_is_open();          // replay_screen.cpp
    void post_status(const std::string& msg);  // notices.cpp
    void ds_press(uint16_t buttons, int reads);  // ds_view.cpp: buttons for player 1's next few reads
    extern std::atomic_bool replay_pause_menu;  // replay.cpp: the game's pause menu is up
}

namespace {
    constexpr uint32_t settle_ms = 1000;  // gone this long before anything is said

    bool up = false;             // our notice is the prompt that's up
    bool answered = false;       // one of its buttons ran (else Back closed it)
    bool closing = false;        // we close it ourselves: its Continue isn't the player's
    bool dismissed = false;      // Continue, Back or the game's end: not again until the controller is back
    bool to_settings = false;    // Open Settings: Settings on the Players tab at the next tick
    bool told = false;           // this disconnect has been said (the notice or the toast)
    uint32_t lost_seen = 0;      // the disconnect being handled (its time)
    unsigned session = 0;        // our prompt's buttons act only for the prompt they were made with

    bool settings_shown() {
        try {
            recompui::ContextId s = recompui::config::get_config_context_id();
            return s != recompui::ContextId::null() && recompui::is_context_shown(s);
        }
        catch (...) {
            return false;
        }
    }

    void open_settings() {
        try {
            recompui::config::set_tab("players");
            if (!settings_shown()) recompui::config::open();
            fprintf(stderr, "[pads] player 1's notice: Settings → Players\n");
        }
        catch (...) {
        }
    }

    void close_ours(const char* why) {
        if (!up) return;
        closing = true;
        if (recompui::is_prompt_open()) recompui::close_prompt();
        closing = false;
        up = false;
        fprintf(stderr, "[pads] player 1's notice closed: %s\n", why);
    }

    void show() {
        const unsigned s = ++session;
        up = true;
        answered = false;
        recompui::open_choice_prompt(
            "Player 1 disconnected",  // one line in the prompt's title bar (team, 12-12: the longer title ran out of it)
            "Player 1's controller disconnected, and the game needs a player 1. Reconnect it to keep playing, or open "
            "Settings \xE2\x86\x92 Players and choose Make Player 1 on another controller.",
            "Open Settings", "Continue",
            [s] {
                if (s != session) return;
                answered = true;
                to_settings = true;
            },
            [s] {
                if (s != session || closing) return;
                up = false;  // also when another prompt took its place (that runs this): it isn't ours to close then
                answered = true;
                dismissed = true;
                fprintf(stderr, "[pads] player 1's notice: Continue (the game goes on without player 1's controller)\n");
            },
            recompui::ButtonStyle::Primary, recompui::ButtonStyle::Secondary, false);
        fprintf(stderr, "[pads] player 1's controller is gone in a game: the game holds under a notice\n");
    }
}

namespace blitz {
    // settings_hold.cpp: the game held while the notice is up.
    bool player1_notice_holding() { return up; }

    // controllers.cpp: Select + Start (or anything that toggles the menu) over the notice opens Settings on the Players tab,
    // as Open Settings does. False when the notice isn't up.
    bool player1_notice_to_settings() {
        if (!up) return false;
        close_ours("to Settings");
        open_settings();
        return true;
    }

    // Main thread, every UI tick (main.cpp update_gfx), before settings_hold_update.
    void player1_notice_update() {
        if constexpr (platform::touch_controls) return;
        if (!ultramodern::is_game_started()) return;
        const uint32_t since = player1_lost_since();
        const bool in_game = blitz_play_mode() != 0;
        if (since == 0) {  // player 1 has a controller (again)
            if (up) {
                close_ours("player 1 has a controller again");
                // In the middle of a play: the game's pause menu, so the play doesn't run on the moment the notice goes.
                if (blitz_play_mode() == 2 && !replay_pause_menu.load()) ds_press(0x1000, 6);
            }
            if (lost_seen != 0) fprintf(stderr, "[pads] player 1 has a controller again\n");
            lost_seen = 0;
            told = dismissed = to_settings = false;
            return;
        }
        if (since != lost_seen) {  // a new disconnect
            lost_seen = since;
            told = dismissed = false;
        }
        if (to_settings) {  // Open Settings was pressed: the prompt has gone by now
            to_settings = false;
            up = false;
            open_settings();
            return;
        }
        if (up && !recompui::is_prompt_open()) {  // closed by its buttons (handled above) or Back
            up = false;
            if (!answered) {
                dismissed = true;
                fprintf(stderr, "[pads] player 1's notice: Back (the game goes on without player 1's controller)\n");
            }
        }
        const bool plays = in_game && blitz_port_side(0) >= 0 && !autopilot_driving();
        if (up) {
            if (!plays) close_ours("the game isn't waiting for player 1 any more");  // ended under it: the next game asks again
            else if (settings_shown()) {  // Select or Esc opened Settings over it: there, on the Players tab
                close_ours("Settings opened");
                open_settings();
            }
            return;
        }
        if (settings_shown()) return;  // Settings holds the game already; the notice comes back when it closes
        if (SDL_GetTicks() - since < settle_ms) return;
        if (!plays) {  // the menus, or a game player 1 doesn't play (watching, Autopilot): nothing to stop, a toast
            if (!told) post_status("Player 1's controller disconnected");
            told = true;
            return;
        }
        if (dismissed || replay_is_open() || blitz_app_in_background() || recompui::is_prompt_open() || recompui::is_keyboard_open()) return;
        told = true;
        show();
    }
}
