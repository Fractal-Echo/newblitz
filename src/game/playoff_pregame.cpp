#include <SDL.h>
// Playoffs' pre-game screen (Play on the bracket screen, and Play Next Game): Season's (season_pregame.cpp) for a bracket
// game. Both teams are set, with their seeds and the round; each team's uniform from its sets (Game decides, home, away,
// its alternates, a league pak's included: uniform_picker.cpp), Pick Your Crew (crew.cpp's panel, as Season opens it),
// and, when the player isn't Your Team's, which of the two a lone player takes. □ goes back to the bracket.
//
// Play (or Start) arms the game with those picks (playoff.cpp ready()) and takes the game to the kickoff:
//   - from the title, the attract loop or the main menu the app presses its way to Arcade → Play (the main menu's cursor
//     is game mode 0x8028B998, Arcade's menu's 0x8028B99C), as Autopilot's Back to Back does;
//   - Controller Select: with one controller, player 1 goes to the left side; with more, the players choose their sides
//     (a toast says so), so two humans and controllers 1-4 work as ever;
//   - team select confirms itself on the two teams (team_select_bar.cpp's lock and auto_confirm), the uniforms are put in
//     after the game's CPU pick (playoff_force_teams), and Pick Your Crew's panel doesn't come up again (crew.cpp).
// Started anywhere else (in a game, a Season's menus), it only arms the game and says so: the next Arcade game is it, set.
// Watch games keep their own flow (the bracket's Watch arms the game; the CPU plays both sides).
//
// The screen captures the controllers; while it or the bracket is up over the menus, the game's idle countdown is kept
// from running out (the attract demo), and buttons still held as either closes are kept from the game until let go.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "recomp.h"
#include "recompui/recompui.h"
#include "recompui/config.h"
#include "core/ui_context.h"
#include "elements/ui_element.h"
#include "elements/ui_label.h"
#include "elements/ui_button.h"
#include "elements/ui_modal.h"
#include "ultramodern/ultramodern.hpp"
#include "../main/ui_kit.h"
#include "playoff.h"

namespace blitz {
    bool pregame_live_play_take();  // season_pregame.cpp: the live command's Play
    void post_status(const std::string& msg);  // notices.cpp: a toast
    uint8_t* monitor_rdram();                  // dev_monitor.cpp
    void inject_press(int port, uint16_t buttons, int ms);  // dev_input.cpp
    SDL_GameController* pad_on_port(int port);  // controllers.cpp
    bool port_connected(int port);
    bool uniform_picker_on();                  // uniform_picker.cpp
    std::vector<std::pair<int, std::string>> uniform_choices(int slot);
    bool autopilot_driving();                  // autopilot.cpp
    extern std::atomic<int64_t> playoff_team_select_ms;  // playoff.cpp: team select's last frame with a game locked
    void playoff_screen_show();                // playoff_screen.cpp: the bracket again
    bool playoff_screen_shown();
    bool playoff_menu_entry_up();              // playoff_screen.cpp: the main menu's PLAYOFFS entry is showing
    bool season_bracket_entry_up();            // season_bracket_entry.cpp: Season's View Bracket is showing
    void playoff_request_screen();             // playoff.cpp
#if BLITZ_MODERN
    bool crew_pregame_start(const std::string& mine, const std::string& cpu);  // crew.cpp
    int crew_pregame_state();
    bool crew_available();                     // crew.cpp: the 2026 rosters or a league pak's players
    std::string crew_team_of_slot(int slot);
#endif
}
extern "C" int64_t blitz_landmark_age_ms(int which);  // gfx_ext.cpp: 0 the title, 1 the main menu, 2 the Controller Pak menu

namespace {
    using namespace recompui;
    namespace po = blitz::playoffs;
    using Clock = std::chrono::steady_clock;
    int64_t now_ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }
    gpr guest(uint32_t a) { return (gpr)(int32_t)a; }

    constexpr uint32_t game_mode = 0x8028B998;    // 0 Arcade ... also the main menu's cursor
    constexpr uint32_t arcade_item = 0x8028B99C;  // Arcade's menu's cursor: 0 Play, 1 Options, 2 New, 3 Load, 4 Save
    constexpr uint32_t phase = 0x802EA420;        // 0 title, attract and main menu, 1 menus, 2+ a game, 7 attract demo
    constexpr uint32_t idle_left = 0x8028BB60;    // the menus' idle countdown (season_pregame.cpp)
    constexpr uint16_t n64_a = 0x8000, n64_b = 0x4000, n64_start = 0x1000, d_up = 0x0800, d_down = 0x0400, d_left = 0x0200;
    constexpr uint16_t c_right = 0x0001;

    const Color cyan{143, 239, 245, 255}, yellow{246, 212, 0, 255}, dim{184, 196, 218, 255};

    std::string upper(std::string s) {
        for (char& c : s) c = (char)std::toupper((unsigned char)c);
        return s;
    }

    bool crew_on() {
#if BLITZ_MODERN
        try {
            return std::get<bool>(recompui::config::get_config("rules").get_option_value("pick_crew"));
        }
        catch (...) {
            return false;
        }
#else
        return false;
#endif
    }
    // Pick Your Crew has players to pick from: the 2026 rosters, or a league pak's own.
    bool crew_here() {
#if BLITZ_MODERN
        return crew_on() && blitz::crew_available();
#else
        return false;
#endif
    }

    // Game thread reads these (playoff_input_filter).
    std::atomic<bool> pregame_up{false};
    std::atomic<uint16_t> latch[4] = {0, 0, 0, 0};

    // ---- The screen (main thread) ----
    struct Choice {
        int kind;  // 0 the high seed's uniform, 1 the low seed's, 2 the team a lone player takes (value 0 high, 1 low)
        int value;
        Button* button;
    };
    struct Pg {
        ContextId context = ContextId::null();
        Label* eyebrow = nullptr;
        Label* title = nullptr;
        Element* body = nullptr;
        Element* bar = nullptr;
        std::vector<Choice> choices;
        bool shown = false;
        bool crew_up = false;
        bool rebuild = false;
        bool back_to_bracket = false;
        std::pair<int, int> refocus{-9, -9};
        std::string high, low;         // the game (team ids)
        int slot[2] = {-1, -1};        // [0] high, [1] low
        int pick[2] = {-1, -1};        // uniforms, [0] high, [1] low
        int you = 0;                   // the lone player's team when Your Team isn't in it: 0 high, 1 low
        bool user_plays = false;       // Your Team is one of the two
        int user_side = 0;             // ... which (0 high, 1 low)
    } pg;

    void back();
    void play();

    class Root : public Element {
    protected:
        std::string_view get_type_name() override { return "PlayoffPregameRoot"; }
        void process_event(const Event& e) override {
            if (e.type == EventType::MenuAction && std::get<EventMenuAction>(e.variant).action == MenuAction::Back) back();
        }
    public:
        Root(ResourceId rid, Element* parent) : Element(rid, parent, Events(EventType::MenuAction), "div", false) {}
    };

    class Hints : public Element {
        recompinput::InputDevice shown_device = recompinput::InputDevice::COUNT;
        int shown_profile = -2;
    protected:
        std::string_view get_type_name() override { return "PlayoffPregameHints"; }
        void process_event(const Event& e) override {
            if (e.type != EventType::Update) return;
            auto [device, profile] = hint_input_info();
            if (device != shown_device || profile != shown_profile) {
                shown_device = device;
                shown_profile = profile;
                build_hint_row(get_current_context(), this, {{{MenuAction::Accept}, "Pick"}, {{MenuAction::Back}, "Back"}}, device, profile);
            }
            queue_update();
        }
    public:
        Hints(ResourceId rid, Element* parent) : Element(rid, parent, Events(EventType::Update), "div", false) {
            set_position(Position::Absolute);
            set_left(0);
            set_right(0);
            set_bottom(0);
            set_height(64.0f);
            set_display(Display::Flex);
            set_justify_content(JustifyContent::Center);
            set_align_items(AlignItems::Center);
            set_gap(45.0f);
            queue_update();
        }
    };

    void mark_chosen(Button* b, bool chosen) {  // Season's pre-game screen's look
        b->set_background_color(chosen ? Color{58, 50, 8, 235} : Color{7, 15, 34, 235});
        b->set_border_color(chosen ? Color{246, 212, 0, 255} : Color{143, 239, 245, 70});
    }

    void build_ui() {
        blitz::ui::load();
        pg.context = create_context();
        pg.context.open();
        Element* root = pg.context.create_element<Root>(pg.context.get_root_element());
        root->set_position(Position::Absolute);
        root->set_top(0);
        root->set_left(0);
        root->set_right(0);
        root->set_bottom(0);
        root->set_display(Display::Flex);
        root->set_align_items(AlignItems::Center);
        root->set_justify_content(JustifyContent::Center);
        root->set_background_color(Color{4, 10, 26, 200});
        root->set_padding_top(blitz::ui::px(12));
        root->set_padding_bottom(64.0f + blitz::ui::px(8));
        Element* card = pg.context.create_element<Element>(root);
        card->set_position(Position::Relative);
        card->set_width(blitz::ui::px(820));
        card->set_max_width(96.0f, Unit::Percent);
        card->set_max_height(100.0f, Unit::Percent);
        card->set_display(Display::Flex);
        card->set_flex_direction(FlexDirection::Column);
        blitz::ui::PanelOptions o;
        o.corners = true;
        Element* content = blitz::ui::panel(pg.context, card, o);
        content->set_display(Display::Flex);
        content->set_flex_direction(FlexDirection::Column);
        content->set_flex(0.0f, 1.0f);
        content->set_min_height(0.0f);
        content->set_gap(blitz::ui::px(10));
        content->set_padding(blitz::ui::px(18));
        content->set_as_navigation_container(NavigationType::Vertical);
        pg.eyebrow = pg.context.create_element<Label>(content, "", theme::Typography::LabelXS);
        pg.eyebrow->set_color(cyan);
        pg.title = pg.context.create_element<Label>(content, "", theme::Typography::Header2);
        pg.title->set_color(theme::color::SecondaryL);
        Element* rule = pg.context.create_element<Element>(content, 0, "div", false);
        rule->set_height(blitz::ui::px(4));
        rule->set_flex_shrink(0);
        rule->set_position(Position::Relative);
        blitz::ui::stretch(pg.context, rule, "rule_flame");
        Element* scroll = pg.context.create_element<Element>(content);
        scroll->set_flex(0.0f, 1.0f);
        scroll->set_min_height(0.0f);
        scroll->set_overflow_x(Overflow::Hidden);
        scroll->set_overflow_y(Overflow::Auto);
        pg.body = pg.context.create_element<Element>(scroll);
        pg.body->set_display(Display::Flex);
        pg.body->set_flex_direction(FlexDirection::Column);
        pg.body->set_gap(blitz::ui::px(10));
        pg.body->set_as_navigation_container(NavigationType::GridCol);
        pg.bar = pg.context.create_element<Element>(content);
        pg.bar->set_display(Display::Flex);
        pg.bar->set_flex_direction(FlexDirection::Row);
        pg.bar->set_flex_wrap(FlexWrap::Wrap);
        pg.bar->set_justify_content(JustifyContent::FlexEnd);
        pg.bar->set_gap(blitz::ui::px(8));
        pg.bar->set_margin_top(blitz::ui::px(6));
        pg.bar->set_flex_shrink(0);
        pg.bar->set_as_navigation_container(NavigationType::Horizontal);
        pg.context.create_element<Hints>(root);
        pg.context.close();
    }

    Button* bar_button(const std::string& text, std::function<void()> fn, bool primary = false) {
        Button* b = pg.context.create_element<Button>(pg.bar, text, primary ? ButtonStyle::Primary : ButtonStyle::Tertiary, ButtonSize::Card);
        b->hide_focus_ring();
        b->set_min_width(blitz::ui::px(110));
        b->add_pressed_callback(std::move(fn));
        return b;
    }

    Label* section(const std::string& text) {
        Label* l = pg.context.create_element<Label>(pg.body, text, theme::Typography::LabelSM);
        l->set_color(cyan);
        l->set_letter_spacing(blitz::ui::px(1.0f));
        return l;
    }

    Element* card_row() {
        Element* row = pg.context.create_element<Element>(pg.body);
        row->set_display(Display::Flex);
        row->set_flex_direction(FlexDirection::Row);
        row->set_flex_wrap(FlexWrap::Wrap);
        row->set_gap(blitz::ui::px(8));
        row->set_as_navigation_container(NavigationType::GridRow);
        return row;
    }

    Button* card(Element* row, const std::string& text, int kind, int value) {
        Button* b = pg.context.create_element<Button>(row, text, ButtonStyle::Secondary, ButtonSize::Card);
        b->hide_focus_ring();
        b->set_min_width(blitz::ui::px(96));
        b->add_pressed_callback([kind, value] {
            if (kind == 2) pg.you = value;
            else pg.pick[kind] = value;
            pg.refocus = {kind, value};  // built again on the next tick, focus back here (restyling in place hides it)
            pg.rebuild = true;
        });
        pg.choices.push_back({kind, value, b});
        return b;
    }

    std::string team_words(const po::TeamView& t) {
        return "(" + std::to_string(t.seed) + ") " + (t.name.empty() ? t.code : upper(t.name));
    }

    // The page, with the context open. False when the game isn't ready to play any more (a result came in meanwhile).
    bool build_page() {
        pg.choices.clear();
        pg.body->clear_children();
        pg.bar->clear_children();
        po::View v = po::view();
        const po::GameView* game = nullptr;
        for (const auto& round : v.rounds)
            for (const po::GameView& g : round)
                if (g.playable && g.high.id == pg.high && g.low.id == pg.low) game = &g;
        if (game == nullptr) return false;
        const po::GameView& g = *game;
        pg.slot[0] = g.high.slot;
        pg.slot[1] = g.low.slot;
        pg.user_plays = !v.user.empty() && (v.user == g.high.id || v.user == g.low.id);
        pg.user_side = v.user == g.low.id ? 1 : 0;
        int you = pg.user_plays ? pg.user_side : pg.you;
        std::string round = g.round < (int)v.round_names.size() ? v.round_names[(size_t)g.round] : "";
        pg.eyebrow->set_text(v.title + "  \xC2\xB7  " + round + "  \xC2\xB7  BEFORE THE GAME");
        // As the bracket lists a game: the away team (the worse seed) at the home team.
        pg.title->set_text(team_words(g.low) + " AT " + team_words(g.high));

        const po::TeamView* team[2] = {&g.high, &g.low};
        if (!pg.user_plays) {
            section("YOU PLAY (ONE PLAYER; TWO PLAYERS: THE LEFT SIDE'S)");
            Element* row = card_row();
            for (int k : {1, 0}) card(row, "(" + std::to_string(team[k]->seed) + ") " + team[k]->code, 2, k);
        }
        if (blitz::uniform_picker_on()) {
            for (int k : {1, 0}) {  // the away team first, as the title has them
                const po::TeamView& t = *team[k];
                section(team_words(t) + "  \xC2\xB7  " + (k == you ? "YOU" : "CPU / PLAYER 2") + "  \xC2\xB7  UNIFORM");
                Element* row = card_row();
                if (t.slot < 0) continue;
                for (const auto& [set, name] : blitz::uniform_choices(t.slot)) card(row, set == -1 ? "GAME DECIDES" : upper(name), k, set);
            }
            Label* note = pg.context.create_element<Label>(pg.body, "GAME DECIDES: the game's choice (Settings → Rules → Unpicked "
                                                                     "Uniforms), so the two teams don't clash.", theme::Typography::Body);
            note->set_color(dim);
            note->set_white_space(WhiteSpace::Normal);
        }
        else {
            Label* none = pg.context.create_element<Label>(pg.body, "The uniform picker is off (Settings → Rules → Uniform Picker).",
                                                           theme::Typography::Body);
            none->set_color(dim);
        }
        if (crew_on() && !crew_here()) {
            Label* l = pg.context.create_element<Label>(pg.body, "Pick Your Crew needs a roster to pick from: not with this pack.",
                                                        theme::Typography::Body);
            l->set_color(dim);
            l->set_white_space(WhiteSpace::Normal);
        }
        for (const Choice& c : pg.choices) mark_chosen(c.button, c.kind == 2 ? pg.you == c.value : pg.pick[c.kind] == c.value);

        bar_button("Back", [] { back(); });
        if (crew_here()) {
            bar_button("Pick Your Crew", [] {
#if BLITZ_MODERN
                int you = pg.user_plays ? pg.user_side : pg.you;
                std::string mine = blitz::crew_team_of_slot(pg.slot[you]), other = blitz::crew_team_of_slot(pg.slot[1 - you]);
                if (!pg.shown || !blitz::crew_pregame_start(mine, other)) return;
                hide_context(pg.context);
                pg.shown = false;
                pg.crew_up = true;
                fprintf(stderr, "[playoff] pregame: Pick Your Crew (%s, then %s)\n", mine.c_str(), other.c_str());
#endif
            });
        }
        Button* go = bar_button("Play", [] { play(); }, true);
        Button* focus = go;
        for (const Choice& c : pg.choices)
            if (pg.refocus == std::make_pair(c.kind, c.value)) focus = c.button;
        pg.refocus = {-9, -9};
        pg.context.set_autofocus_element(focus);
        focus->focus();
        return true;
    }

    void close_screen() {
        if (pg.shown) hide_context(pg.context);
        pg.shown = false;
        pg.crew_up = false;
        pregame_up = false;
        for (auto& l : latch) l = 0xFFFF;  // whatever's held as it closes stays the screen's
    }

    void back() {
        if (!pg.shown) return;
        close_screen();
        pg.back_to_bracket = true;
        fprintf(stderr, "[playoff] pregame: back to the bracket\n");
    }

    // ---- To the kickoff (main thread) ----
    enum Stage { NavOff, NavMain, NavArcade, NavSides, NavSidesA, NavTeams };
    struct Nav {
        int stage = NavOff;
        int64_t started = 0, last = 0;
        std::string line;  // the game, for the toasts
    } nav;

    void press(uint16_t b, const char* what) {
        blitz::inject_press(0, b, 120);
        nav.last = now_ms();
        fprintf(stderr, "[playoff] to the kickoff: %s\n", what);
    }

    void nav_stop(const std::string& toast) {
        nav.stage = NavOff;
        if (!toast.empty()) blitz::post_status(toast);
    }

    void nav_start(const std::string& line) {
        uint8_t* rdram = blitz::monitor_rdram();
        nav = Nav{};
        nav.line = line;
        nav.started = nav.last = now_ms();
        int p = rdram ? (int)MEM_W(0, guest(phase)) : -1;
        int mode = rdram ? (int)MEM_W(0, guest(game_mode)) : -1;
        if (now_ms() - blitz::playoff_team_select_ms.load() < 1500) {  // Settings was opened at team select: it picks itself
            blitz::post_status("Playoffs: " + line + ". Team select picks the teams.");
            return;
        }
        if (p == 0 || p == 7 || blitz_landmark_age_ms(1) < 1000) {  // the title, the attract loop, the main menu
            nav.stage = NavMain;
            blitz::post_status("Playoffs: " + line + ". To the kickoff.");
        }
        else {
            // A game, a Season's or a Tournament's menus, or somewhere in Arcade's: armed, set, nothing pressed.
            blitz::post_status("Playoffs: " + line + ". The next Arcade game is this one, set up: Arcade, then Play.");
        }
        fprintf(stderr, "[playoff] to the kickoff from phase %d, mode %d: %s\n", p, mode, nav.stage == NavMain ? "driving" : "armed only");
    }

    void nav_tick() {
        if (nav.stage == NavOff) return;
        int64_t t = now_ms();
        if (!po::is_ready()) return nav_stop("");
        if (t - blitz::playoff_team_select_ms.load() < 400) {
            fprintf(stderr, "[playoff] to the kickoff: team select (it picks itself)\n");
            return nav_stop("");
        }
        if (t - nav.started > 45000) return nav_stop("Playoffs: the game is set for the next Arcade game (Arcade, then Play).");
        if (is_context_capturing_input() || blitz::autopilot_driving()) {  // a prompt, Settings: wait (and don't count it)
            nav.last = t;
            return;
        }
        if (t - nav.last < 1200) return;
        uint8_t* rdram = blitz::monitor_rdram();
        if (rdram == nullptr) return;
        int p = MEM_W(0, guest(phase)), mode = MEM_W(0, guest(game_mode));
        // The main menu is phase 0 from the title's Start and 1 back from a menu (it's the menus' phase then too).
        bool main_menu = blitz_landmark_age_ms(1) < 1000, pak_menu = blitz_landmark_age_ms(2) < 1000;
        if (p == 0 || p == 7 || main_menu || pak_menu) {
            if (nav.stage != NavMain) {  // the main menu's A is on its way: its screen may take a moment to change
                if (t - nav.last > 4000) nav.stage = NavMain;
                return;
            }
            if (pak_menu) press(n64_b, "the Controller Pak menu: B");
            else if (main_menu) {
                if (mode != 0) press(d_up, "the main menu: Up to Arcade");
                else {
                    press(n64_a, "the main menu: Arcade");
                    nav.stage = NavArcade;
                }
            }
            else if (t - nav.last >= 2500) press(n64_start, "the title: Start");
            return;
        }
        if (p != 1 || mode != 0) {
            return nav_stop(p == 1 ? "Playoffs: the game is set for the next Arcade game (Arcade, then Play)." : "");
        }
        switch (nav.stage) {
            case NavMain:  // the menus' phase before the main menu's A: not a screen we know
                return nav_stop("Playoffs: the game is set for the next Arcade game (Arcade, then Play).");
            case NavArcade: {
                int item = MEM_W(0, guest(arcade_item));
                if (item < 0 || item > 4) return nav_stop("Playoffs: the game is set for the next Arcade game (Arcade, then Play).");
                if (item == 0) {
                    press(n64_a, "Arcade: Play");
                    nav.stage = NavSides;
                }
                else press(item >= 3 ? d_down : d_up, "Arcade: to Play");
                return;
            }
            case NavSides: {
                if (blitz_landmark_age_ms(3) > 1000) {  // not Controller Select yet
                    if (t - nav.last > 6000) return nav_stop("Playoffs: the game is set for the next Arcade game (Arcade, then Play).");
                    return;
                }
                bool more = blitz::port_connected(1) || blitz::port_connected(2) || blitz::port_connected(3);
                if (more) {
                    nav.stage = NavTeams;
                    blitz::post_status("Playoffs: choose your sides, then team select picks the teams itself.");
                    return;
                }
                press(d_left, "Controller Select: player 1 to the left");
                nav.stage = NavSidesA;
                return;
            }
            case NavSidesA:
                press(n64_a, "Controller Select: A");
                nav.stage = NavTeams;
                return;
            default:
                return;  // waiting for team select
        }
    }

    void play() {
        if (!pg.shown) return;
        std::string you;
        if (!pg.user_plays) you = pg.you == 0 ? pg.high : pg.low;
        std::string line = po::ready(pg.high, pg.low, pg.pick[0], pg.pick[1], you);
        close_screen();
        if (line.empty()) {
            blitz::post_status("Playoffs: that game isn't ready to play any more.");
            pg.back_to_bracket = true;
            return;
        }
        try {  // opened from Settings: back to the game
            if (recompui::config::get_config_modal()->is_open_now()) recompui::config::close();
        }
        catch (...) {
        }
        nav_start(line);
    }

    void show() {
        if (pg.context == ContextId::null()) build_ui();
        pg.context.open();
        bool ok = build_page();
        pg.context.close();
        if (!ok) {
            pg.back_to_bracket = true;
            return;
        }
        show_context(pg.context, "");
        pg.shown = true;
        pregame_up = true;
    }
}

namespace blitz {
    // The bracket screen's Play (and Play Next Game) on a game a player plays: the screen for it (main thread).
    void playoff_pregame_open(const std::string& high, const std::string& low) {
        if (pg.high != high || pg.low != low) {  // a new game: Game decides for both, the better seed for a lone player
            pg.pick[0] = pg.pick[1] = -1;
            pg.you = 0;
        }
        pg.high = high;
        pg.low = low;
        pg.refocus = {-9, -9};
        nav.stage = NavOff;
        show();
        fprintf(stderr, "[playoff] pregame: %s v %s%s\n", high.c_str(), low.c_str(), pg.shown ? "" : " (not ready)");
    }

    bool playoff_pregame_shown() { return pregame_up.load(); }
    bool playoff_driving() { return nav.stage != NavOff; }

    // Main thread, with the bracket screen's update (playoff_screen.cpp).
    void playoff_pregame_update() {
        nav_tick();
        if (pg.back_to_bracket) {
            pg.back_to_bracket = false;
            playoff_screen_show();
            return;
        }
        if (pg.crew_up) {
#if BLITZ_MODERN
            int c = crew_pregame_state();
            if (c == 1) return;
            pg.crew_up = false;
            show_context(pg.context, "");
            pg.shown = true;
            if (c == 2) play();  // Go Play on the crew panel
#endif
            return;
        }
        if (!pg.shown) return;
        if (pg.rebuild) {
            pg.rebuild = false;
            pg.context.open();
            bool ok = build_page();
            pg.context.close();
            if (!ok) {
                close_screen();
                pg.back_to_bracket = true;
            }
            return;
        }
        if (pregame_live_play_take()) {  // live PREGAME play (season_pregame.cpp)
            play();
            return;
        }
        // Start plays, without hunting for the button: any player's (as on Season's).
        static bool start_was_down = false;
        bool start_down = false;
        for (int port = 0; port < 4 && !start_down; port++) {
            SDL_GameController* pad = pad_on_port(port);
            start_down = pad != nullptr && SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_START) != 0;
        }
        if (start_down && !start_was_down && !is_keyboard_open() && !is_prompt_open()) {
            start_was_down = true;
            play();
            return;
        }
        start_was_down = start_down;
    }

    void playoff_latch_buttons() {
        for (auto& l : latch) l = 0xFFFF;
    }

    // Game thread (dev_input.cpp get_input): buttons held as the bracket or this screen closed stay theirs; the menus'
    // idle countdown is kept from running out while either is up; the main menu's PLAYOFFS entry takes C-right.
    void playoff_input_filter(int port, uint16_t* buttons) {
        if (port < 0 || port > 3) return;
        if (port == 0 && (pregame_up.load() || playoff_screen_shown())) {
            if (uint8_t* rdram = monitor_rdram()) MEM_W(0, guest(idle_left)) = 0x3C;
        }
        static uint16_t was[4] = {0, 0, 0, 0};
        uint16_t now = *buttons;
        if ((now & c_right) && !(was[port] & c_right) && (playoff_menu_entry_up() || season_bracket_entry_up())) {
            fprintf(stderr, "[playoff] %s (pad %d)\n", playoff_menu_entry_up() ? "main menu: PLAYOFFS" : "season menu: View Bracket", port + 1);
            playoff_request_screen();
            latch[port] = latch[port].load() | c_right;
        }
        was[port] = now;
        uint16_t m = latch[port].load();
        if (m == 0) return;
        uint16_t held = *buttons & m;
        *buttons &= (uint16_t)~m;
        latch[port] = held;
    }
}
