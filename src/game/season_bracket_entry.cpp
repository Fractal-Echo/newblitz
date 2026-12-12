// Season's View Bracket (docs/PLAYOFF_MODE.md 2.9): while a league pak's bracket is played as its Season and Season's
// menu is up with a challenge in play, a pill at its right ("VIEW BRACKET" with C-right's glyph) opens the read-only
// bracket screen (playoff_screen.cpp), as the main menu's PLAYOFFS entry does. C-right itself is read by
// playoff_pregame.cpp's input filter (season_bracket_entry_up()). Season's menu is known by its header sprite
// (gfx_ext.cpp's landmarks 4 and 5: "SEASON", or "PLAYOFFS").
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

#include "recompui/recompui.h"
#include "core/ui_context.h"
#include "elements/ui_element.h"
#include "elements/ui_button.h"
#include "elements/ui_label.h"
#include "ultramodern/ultramodern.hpp"
#include "../main/ui_kit.h"
#include "playoff_bracket.h"

extern "C" int64_t blitz_landmark_age_ms(int which);  // gfx_ext.cpp: 4 and 5 Season's menu header

namespace blitz {
    void playoff_request_screen();             // playoff.cpp
    bool playoff_screen_shown();               // playoff_screen.cpp
    bool autopilot_driving();                  // autopilot.cpp
    std::string hint_token_glyph(const std::string& token, bool& glyph, bool& small);  // hints.cpp
#if BLITZ_ENGINE_ORIGINAL
    bool playoffs_only_mode();                 // adv_mode.cpp
    std::optional<playoff::Bracket> adv_playoffs_bracket(uint8_t* rdram);  // adv_engine.cpp
    uint8_t* monitor_rdram();                  // dev_monitor.cpp
#endif
}

namespace {
    using namespace recompui;
    std::atomic<bool> entry_up{false};
    const Color text_c{242, 242, 242, 255}, cyan{143, 239, 245, 255};

    struct {
        ContextId context = ContextId::null();
        Label* glyph = nullptr;
        bool shown = false;
        int64_t checked = 0;
        bool bracket = false;  // a challenge is in play (checked about once a second)
        std::string glyph_text;
    } se;

    int64_t now_ms() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    void build() {
        blitz::ui::load();
        se.context = create_context();
        se.context.open();
        se.context.set_captures_input(false);  // the controllers and keys stay the game's
        se.context.set_captures_mouse(true);
        Element* root = se.context.create_element<Element>(se.context.get_root_element());
        root->set_position(Position::Absolute);
        root->set_top(0);
        root->set_left(0);
        root->set_right(0);
        root->set_bottom(0);
        root->set_background_color(theme::color::Transparent);
        Element* pill = se.context.create_element<Element>(root);
        pill->set_position(Position::Absolute);
        pill->set_bottom(1.5f, Unit::Percent);  // in the footer's right corner: the menu's rows open sideways above it
        pill->set_right(2.5f, Unit::Percent);
        pill->set_display(Display::Flex);
        pill->set_flex_direction(FlexDirection::Row);
        pill->set_align_items(AlignItems::Center);
        pill->set_gap(12.0f);
        pill->set_padding(10.0f);
        pill->set_padding_left(14.0f);
        pill->set_padding_right(14.0f);
        pill->set_background_color(Color{4, 10, 26, 215});
        pill->set_border_width(2.0f);
        pill->set_border_color(Color{246, 212, 0, 255});
        pill->set_border_radius(6.0f);
        se.glyph = se.context.create_element<Label>(pill, "", theme::Typography::LabelSM);
        Button* b = se.context.create_element<Button>(pill, "View Bracket", ButtonStyle::Primary, ButtonSize::Card);
        b->hide_focus_ring();
        b->add_pressed_callback([] {
            fprintf(stderr, "[playoff] season menu: View Bracket (pressed)\n");
            blitz::playoff_request_screen();
        });
        se.context.close();
    }
}

namespace blitz {
    bool season_bracket_entry_up() { return entry_up.load(); }

    // Main thread, with the other screens' updates (main.cpp).
    void season_bracket_entry_update() {
        bool want = false;
#if BLITZ_ENGINE_ORIGINAL
        want = ultramodern::is_game_started() && playoffs_only_mode() &&
               std::min(blitz_landmark_age_ms(4), blitz_landmark_age_ms(5)) < 500 && !playoff_screen_shown() &&
               !is_context_capturing_input() && !autopilot_driving();
        if (want) {
            int64_t t = now_ms();
            if (t - se.checked > 1000 || !se.shown) {
                se.checked = t;
                se.bracket = adv_playoffs_bracket(monitor_rdram()).has_value();
            }
            want = se.bracket;
        }
        if (want && se.context == ContextId::null()) build();
        if (want) {  // player 1's glyph for C-right, or nothing on a touch screen (the pill is tapped)
            bool glyph = false, small = false;
            std::string g = blitz::ui::touch_only() ? "" : hint_token_glyph("CRIGHT", glyph, small);
            std::string key = (glyph ? "g:" : "w:") + g;
            if (key != se.glyph_text) {
                se.glyph_text = key;
                se.context.open();
                se.glyph->set_text(g);
                if (glyph) {
                    se.glyph->set_font_family("promptfont");
                    se.glyph->set_font_style(FontStyle::Normal);
                    se.glyph->set_font_weight(400);
                    se.glyph->set_font_size(small ? 56.0f : 46.0f);
                    se.glyph->set_color(text_c);
                }
                else {
                    se.glyph->set_font_size(24.0f);
                    se.glyph->set_color(cyan);
                }
                se.glyph->set_display(g.empty() ? Display::None : Display::Block);
                se.context.close();
            }
        }
#endif
        entry_up = want;
        if (want == se.shown) return;
        se.shown = want;
        if (want) show_context(se.context, "");
        else hide_context(se.context);
        fprintf(stderr, "[playoff] season menu View Bracket %s\n", want ? "shown" : "hidden");
    }
}
