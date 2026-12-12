// The Playoffs bracket view (Settings → Teams → Playoffs → Show Bracket, the main menu's PLAYOFFS pill, the live command
// PLAYOFF screen) and team select's PLAYOFFS label. READ-ONLY: the season drives the games; this only shows them. The
// look is the app's popups': a framed panel, navy cards, a yellow rim on what's next.
//
// It fits one screen at every size with no scrolling: all rounds side by side, a card per game (seed, code, score; the
// winner in yellow, Your Team's row tinted teal, TBD faint), the byes in a line under the tree, the champion in the
// header. Two conferences (the NFL) are mirrored: group 0's rounds run left to right, the final is in the middle and
// group 1's rounds run right to left. The cards' type shrinks with the busiest round (down to a floor that stays
// readable); team names show only when the columns are wide enough.
//
// Close: Back (□ / B / Esc), the Close button (as tall as the title block), or a tap/click outside the panel. Once the final
// is played, View Champion (bottom right) puts the champion screen up again. No hint row (it only repeated Close), and
// no Create: the season makes the bracket (Playoffs on the main menu); with none yet the view says so.
// Actions change the bracket at once (playoff.cpp); the page is built again on the next UI tick, never inside a button's
// own callback. Main thread only.
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <set>
#include <algorithm>
#include <string>
#include <vector>

#include "SDL2/SDL.h"
#include "recompui/recompui.h"
#include "core/ui_context.h"
#include "elements/ui_element.h"
#include "elements/ui_button.h"
#include "elements/ui_clickable.h"
#include "elements/ui_label.h"
#include "elements/ui_modal.h"
#include "ultramodern/ultramodern.hpp"
#include "../main/ui_kit.h"
#include "playoff.h"

namespace blitz {
    void post_status(const std::string& msg);  // notices.cpp: a toast
    bool playoff_screen_requested();           // playoff.cpp: Show Bracket, Create, the live command
    bool playoff_screen_close_requested();     // playoff.cpp: the live command's "screen close"
    uint32_t playoff_revision();               // playoff.cpp: changes when the bracket does (a live command, a result)
    void playoff_settings_visibility();        // playoff.cpp: Format and Field hide for a pak with its own field
    extern std::atomic<int64_t> playoff_team_select_ms;
    void playoff_request_screen();
    void playoff_pregame_update();
    bool playoff_pregame_shown();
    bool playoff_driving();
    void playoff_latch_buttons();
    bool autopilot_driving();                  // autopilot.cpp
    std::string hint_token_glyph(const std::string& token, bool& glyph, bool& small);  // hints.cpp
    bool playoff_show_champion_again();        // adv_engine.cpp: the champion screen of the decided bracket, again
}
extern "C" int64_t blitz_landmark_age_ms(int which);  // gfx_ext.cpp: 1 the main menu

namespace {
    using namespace recompui;
    namespace po = blitz::playoffs;

    const Color cyan{143, 239, 245, 255}, yellow{246, 212, 0, 255}, text_c{242, 242, 242, 255}, dim{184, 196, 218, 255},
        faint{120, 132, 156, 255};

    struct Screen {
        ContextId context = ContextId::null();
        Element* body = nullptr;  // everything under the title, built again after each action
        Label* eyebrow = nullptr;
        Label* title = nullptr;
        Label* champion = nullptr;  // "CHAMPION: X" in the header once decided
        Element* actions = nullptr; // the header's right end: Close
        std::string status;       // the last action's line
        std::string focus_key;    // the button to focus after a rebuild
        bool dirty = false;
        bool shown = false;
    } sc;
    std::atomic<bool> screen_up{false};  // sc.shown, for the game thread (playoff_pregame.cpp's input filter)

    void close() {
        if (!sc.shown) return;
        hide_context(sc.context);
        sc.shown = false;
        screen_up = false;
        blitz::playoff_latch_buttons();  // the □ (or A) that closed it isn't the menus' too
        fprintf(stderr, "[playoff] screen closed\n");
    }

    class Root : public Element {
    protected:
        std::string_view get_type_name() override { return "PlayoffRoot"; }
        void process_event(const Event& e) override {
            if (e.type == EventType::MenuAction && std::get<EventMenuAction>(e.variant).action == MenuAction::Back) close();
        }
    public:
        Root(ResourceId rid, Element* parent) : Element(rid, parent, Events(EventType::MenuAction), "div", false) {}
    };

    // Behind the panel: a tap or click outside it closes the view.
    class Backdrop : public Clickable {
    protected:
        std::string_view get_type_name() override { return "PlayoffBackdrop"; }
    public:
        Backdrop(ResourceId rid, Element* parent) : Clickable(rid, parent) {}
    };

    Label* text(Element* parent, const std::string& s, theme::Typography t, float size, Color color) {
        Label* l = sc.context.create_element<Label>(parent, s, t);
        l->set_font_size(blitz::ui::px(size));
        l->set_color(color);
        return l;
    }

    Element* box(Element* parent, FlexDirection dir, float gap) {
        Element* e = sc.context.create_element<Element>(parent);
        e->set_display(Display::Flex);
        e->set_flex_direction(dir);
        e->set_gap(blitz::ui::px(gap));
        return e;
    }

    void mark(Button* b, bool chosen) {  // the app's popups' look: navy, a yellow rim on what's chosen
        b->set_background_color(chosen ? Color{58, 50, 8, 235} : Color{7, 15, 34, 235});
        b->set_border_color(chosen ? Color{246, 212, 0, 255} : Color{143, 239, 245, 70});
    }

    Button* focus_target = nullptr;
    Button* first_button = nullptr;

    Button* button(Element* parent, const std::string& label, const std::string& key, ButtonStyle style, ButtonSize size,
                   std::function<void()> pressed) {
        Button* b = sc.context.create_element<Button>(parent, label, style, size);
        b->hide_focus_ring();
        b->add_pressed_callback(std::move(pressed));
        if (first_button == nullptr) first_button = b;
        if (!key.empty() && key == sc.focus_key) focus_target = b;
        return b;
    }

    // Sizes (design px; blitz::ui::px makes them dp, 1 dp = the screen's height / 1080).
    struct Metrics {
        float font = 15, name_font = 11.5f, pad = 3, gap = 4;
        bool names = false;
    };

    // A team's name as team select lists it, whole: never cut mid-word ("WAKE FORES"). When the columns can't take every
    // name whole, no card shows names (codes only), so they all read the same way.
    std::string short_name(std::string n) {
        while (!n.empty() && n.back() == ' ') n.pop_back();
        return n;
    }

    // A team's line. Plain block layout with inline labels (the score is placed at the right edge) rather than nested flex
    // boxes: RmlUi lays a flex container's items out more than once, so a flex row inside a flex card inside two flex
    // columns inside two more made showing the bracket one 250 ms layout on the UI thread (the "skip" on opening it).
    void team_row(Element* card, const po::TeamView& t, int score, bool played, bool won, bool mine, const Metrics& m, bool second) {
        Element* row = sc.context.create_element<Element>(card);
        row->set_display(Display::Block);
        row->set_position(Position::Relative);
        if (second) row->set_margin_top(blitz::ui::px(1));
        row->set_padding_left(blitz::ui::px(3));
        row->set_padding_right(blitz::ui::px(3));
        row->set_border_radius(blitz::ui::px(2));
        if (mine) row->set_background_color(Color{18, 78, 96, 235});
        auto inl = [](Label* l, float gap) {
            l->set_white_space(WhiteSpace::Nowrap);
            l->set_display(Display::InlineBlock);
            if (gap > 0) l->set_margin_right(blitz::ui::px(gap));
            return l;
        };
        Color c = t.id.empty() ? faint : won ? yellow : mine ? cyan : played ? dim : text_c;
        float line = blitz::ui::px(m.font * 1.25f);  // the type's own line height is a menu row's
        std::string code = t.id.empty() ? "TBD" : t.code;
        const bool names = m.names && !t.name.empty();
        if (!t.id.empty())
            inl(text(row, "(" + std::to_string(t.seed) + ")", theme::Typography::Body, m.font - 2.5f, t.id.empty() || (played && !won) ? faint : dim), 5)
                ->set_line_height(line);
        inl(text(row, code, theme::Typography::Header3, m.font, c), names ? 5 : 0)->set_line_height(line);
        if (names) inl(text(row, short_name(t.name), theme::Typography::Body, m.name_font, played && !won ? faint : dim), 0)->set_line_height(line);
        if (played) {
            Label* sl = text(row, std::to_string(score), theme::Typography::Header3, m.font, c);
            sl->set_line_height(line);
            sl->set_position(Position::Absolute);
            sl->set_right(blitz::ui::px(3));
            sl->set_top(0);
        }
    }

    void game_card(Element* col, const po::View& v, const po::GameView& g, const Metrics& m) {
        Element* card = sc.context.create_element<Element>(col);
        card->set_display(Display::Block);
        card->set_flex_shrink(0);
        card->set_padding(blitz::ui::px(m.pad));
        card->set_border_width(blitz::ui::px(1.5f));
        card->set_border_radius(blitz::ui::px(3));
        card->set_border_color(g.armed ? Color{246, 212, 0, 255} : g.known ? Color{143, 239, 245, 110} : Color{143, 239, 245, 40});
        card->set_background_color(g.armed ? Color{40, 34, 6, 235} : Color{7, 15, 34, 225});
        // The away team (the worse seed) on top, as the game lists "away at home".
        auto mine = [&](const po::TeamView& t) { return !v.user.empty() && t.id == v.user; };
        team_row(card, g.low, g.low_score, g.played, g.played && g.low_score > g.high_score, mine(g.low), m, false);
        team_row(card, g.high, g.high_score, g.played, g.played && g.high_score > g.low_score, mine(g.high), m, true);
    }

    // One round's column: its name on top, the games spread down the height so each sits between the two it comes from.
    void round_column(Element* parent, const po::View& v, int r, const std::vector<const po::GameView*>& games, const Metrics& m,
                      float flex) {
        Element* col = box(parent, FlexDirection::Column, 3);
        col->set_flex(flex, 1.0f, 0.0f, Unit::Dp);
        col->set_min_width(0);
        Label* h = text(col, v.round_names[r], theme::Typography::LabelXS, 12.5f, r == v.current_round ? yellow : cyan);
        h->set_white_space(WhiteSpace::Nowrap);
        h->set_text_align(TextAlign::Center);
        Element* list = box(col, FlexDirection::Column, m.gap);
        list->set_flex(1.0f, 1.0f, 0.0f, Unit::Dp);
        list->set_justify_content(JustifyContent::SpaceAround);
        for (const po::GameView* g : games) game_card(list, v, *g, m);
    }

    std::vector<const po::GameView*> games_of(const po::View& v, int r, int group) {
        std::vector<const po::GameView*> out;
        for (const po::GameView& g : v.rounds[r])
            if (group == -2 || g.group == group) out.push_back(&g);
        return out;
    }

    // Close is as tall as the title block beside it (PLAYOFFS over the title: 15 + 24 design px), on every screen (team, 1.1.0
    // beta: a fingertip-sized Close on the phone was too big next to the title).
    constexpr float head_h = 39.0f;

    void build_page() {
        focus_target = nullptr;
        first_button = nullptr;
        sc.body->clear_children();
        po::View v = po::view();
        // A pak's bracket: PLAYOFFS, then its own title once ("CFP 2026 CHALLENGE"); else the league beside PLAYOFFS.
        sc.eyebrow->set_text(v.full_title.empty() ? "PLAYOFFS  \xC2\xB7  " + v.league : std::string("PLAYOFFS"));
        sc.title->set_text(!v.exists ? std::string("NO BRACKET YET") : !v.full_title.empty() ? v.full_title : v.title);
        if (!v.pak_problem.empty()) {
            Label* l = text(sc.body, v.pak_problem, theme::Typography::Body, 13, yellow);
            l->set_white_space(WhiteSpace::Normal);
        }
        if (!sc.status.empty()) {
            Label* l = text(sc.body, sc.status, theme::Typography::Body, 13, yellow);
            l->set_white_space(WhiteSpace::Normal);
        }
        sc.champion->set_text(v.exists && !v.champion.empty() ? "CHAMPION:  " + v.champion : "");
        sc.actions->clear_children();
        {
            Button* b = button(sc.actions, "Close", "back", ButtonStyle::Tertiary, ButtonSize::Small, [] { close(); });
            b->set_min_height(blitz::ui::px(head_h));
            b->set_min_width(blitz::ui::px(84));
            b->set_padding_top(0);
            b->set_padding_bottom(0);
            b->set_justify_content(JustifyContent::Center);
            b->set_align_items(AlignItems::Center);
        }
        if (!v.exists) {  // the season makes the bracket: start one from the main menu's PLAYOFFS
            std::string what = v.pak_field ? "No " + v.pak_title + " bracket yet. Start one from PLAYOFFS on the main menu: pick a "
                                                 "team and the bracket is made."
                                           : "No bracket yet.";
            Label* l = text(sc.body, what, theme::Typography::Body, 13, text_c);
            l->set_white_space(WhiteSpace::Normal);
            return;
        }

        // The columns: one group runs left to right; two are mirrored round the final in the middle.
        const int nr = (int)v.rounds.size();
        const bool two = v.groups == 2 && nr >= 2;
        const int inside = two ? nr - 1 : nr;  // rounds inside a group
        const int cols = two ? 2 * inside + 1 : nr;
        size_t most = 1, longest = 0;
        for (int r = 0; r < nr; r++) {
            if (two && r < inside) {
                most = std::max({most, games_of(v, r, 0).size(), games_of(v, r, 1).size()});
            }
            else most = std::max(most, v.rounds[r].size());
        }
        for (const po::TeamView& t : v.field) longest = std::max(longest, short_name(t.name).size());

        // Type: as big as the cards' room allows, so a small field fills the screen. Height: the busiest round's slot (the
        // tree's height / its games). Width: a column, with every team's whole name when that fits at 15 or more, else codes.
        Metrics m;
        const float tree_h = 536;  // design px left for the tree under the header (tuned on the screenshots)
        float slot = tree_h / (float)most;
        m.pad = slot > 56 ? 3.0f : 1.5f;
        m.gap = slot > 56 ? 5.0f : 2.0f;
        const float by_height = std::clamp((slot - m.gap - 2 * m.pad - 4.0f) / 2.5f, 12.0f, 30.0f);
        int sw = 0, sh = 0;
        get_window_size(sw, sh);
        float aspect = sh > 0 ? (float)sw / (float)sh : 16.0f / 9.0f;
        float width = 720.0f * aspect * 0.90f - 44.0f;  // the panel's inner width in design px
        float colw = (width - 8.0f * (float)(cols - 1)) / (float)cols;
        // A card's width at type f: seed, code, name, score, gaps and borders, scaled to what the cards measure on screen
        // (1.1.0, 4:3: 0.80 fitted a name exactly with no score, and a played game's score then overlapped it; 0.94 leaves
        // the score its room).
        auto need = [&](float f, size_t name_chars) {
            float name_f = std::max(11.0f, f - 3.0f);
            return 0.94f * (2.0f * (f - 2.5f) + 1.8f * f + (name_chars ? 0.55f * name_f * (float)name_chars + 5.0f : 0.0f) + 1.2f * f + 29.0f);
        };
        m.font = 0;
        for (float f = by_height; f >= 15.0f && longest > 0; f -= 0.5f)
            if (need(f, longest) <= colw) {
                m.font = f;
                m.names = true;
                break;
            }
        if (!m.names) {
            m.font = by_height;
            while (m.font > 12.0f && need(m.font, 0) > colw) m.font -= 0.5f;
        }
        m.name_font = std::max(11.0f, m.font - 3.0f);

        Element* tree = box(sc.body, FlexDirection::Column, 3);
        tree->set_flex(1.0f, 1.0f, 0.0f, Unit::Dp);
        tree->set_min_height(0);
        if (two) {  // the conferences' names over their halves
            Element* names = box(tree, FlexDirection::Row, 8);
            auto cap = [&](const std::string& s, float flex) {
                Label* l = text(names, s, theme::Typography::Header3, 14, cyan);
                l->set_flex(flex, 1.0f, 0.0f, Unit::Dp);
                l->set_text_align(TextAlign::Center);
                l->set_line_height(blitz::ui::px(18));
            };
            cap(v.group_names.size() > 0 ? v.group_names[0] : "", (float)inside);
            cap("", 1.0f);
            cap(v.group_names.size() > 1 ? v.group_names[1] : "", (float)inside);
        }
        Element* row = box(tree, FlexDirection::Row, 8);
        row->set_flex(1.0f, 1.0f, 0.0f, Unit::Dp);
        row->set_min_height(0);
        if (two) {
            for (int r = 0; r < inside; r++) round_column(row, v, r, games_of(v, r, 0), m, 1.0f);
            round_column(row, v, nr - 1, games_of(v, nr - 1, -2), m, 1.0f);
            for (int r = inside - 1; r >= 0; r--) round_column(row, v, r, games_of(v, r, 1), m, 1.0f);
        }
        else {
            for (int r = 0; r < nr; r++) round_column(row, v, r, games_of(v, r, -2), m, 1.0f);
        }

        // Byes: the field's teams with no game in the first round.
        std::string byes;
        int byes_group = -1;
        if (!v.rounds.empty()) {
            std::set<std::string> playing;
            for (const po::GameView& g : v.rounds[0]) {
                playing.insert(g.high.id);
                playing.insert(g.low.id);
            }
            int group = -1, last_seed = 1 << 20;
            for (const po::TeamView& t : v.field) {
                if (t.seed <= last_seed) group++;  // the field lists group 0's seeds, then group 1's
                last_seed = t.seed;
                if (playing.count(t.id) || t.id.empty()) continue;
                if (two && byes_group != group) {
                    byes += (byes.empty() ? "" : "     ") + (group < (int)v.group_names.size() ? v.group_names[group] + "  " : std::string());
                    byes_group = group;
                }
                else if (!byes.empty()) byes += "   ";
                byes += "(" + std::to_string(t.seed) + ") " + t.code;
            }
        }
        // The foot: the byes on the left; once the final is played, View Champion on the right (the champion screen again,
        // The team, 1.1.0 beta).
        const bool decided = !v.champion.empty();
        if (!byes.empty() || decided) {
            Element* foot = box(tree, FlexDirection::Row, 8);
            foot->set_align_items(AlignItems::Center);
            foot->set_flex_shrink(0);
            Label* l = text(foot, byes.empty() ? "" : "BYE  \xC2\xB7  " + byes, theme::Typography::LabelXS, 12.5f, dim);
            l->set_white_space(WhiteSpace::Normal);
            l->set_flex(1.0f, 1.0f, 0.0f, Unit::Dp);
            if (decided) {
                Button* b = button(foot, "View Champion", "champion", ButtonStyle::Tertiary, ButtonSize::Small, [] {
                    close();
                    if (!blitz::playoff_show_champion_again()) blitz::post_status("The champion screen isn't available for this bracket.");
                });
                b->set_min_height(blitz::ui::px(26));
                b->set_padding_top(0);
                b->set_padding_bottom(0);
                b->set_justify_content(JustifyContent::Center);
                b->set_align_items(AlignItems::Center);
                b->set_flex_shrink(0);
            }
        }
    }

    void build() {
        blitz::ui::load();
        sc.context = create_context();
        sc.context.open();
        Element* root = sc.context.create_element<Root>(sc.context.get_root_element());
        root->set_position(Position::Absolute);
        root->set_top(0);
        root->set_left(0);
        root->set_right(0);
        root->set_bottom(0);
        root->set_background_color(Color{4, 10, 26, 235});
        Backdrop* back = sc.context.create_element<Backdrop>(root);
        back->set_position(Position::Absolute);
        back->set_top(0);
        back->set_left(0);
        back->set_right(0);
        back->set_bottom(0);
        back->add_pressed_callback([](float, float) { close(); });
        // The panel: the whole screen but a margin (a phone's notch side too) and the hint row's strip at the bottom.
        Element* card = sc.context.create_element<Element>(root);
        card->set_position(Position::Absolute);
        card->set_top(blitz::ui::px(6));
        card->set_height(1080.0f - blitz::ui::px(6 + 10));  // the UI space is always 1080 dp tall
        card->set_left(5.0f, Unit::Percent);
        card->set_width(90.0f, Unit::Percent);
        blitz::ui::PanelOptions o;
        o.corners = true;
        o.corner_out = 0.0f;  // the brackets sit on the frame's corners, not outside them
        Element* content = blitz::ui::panel(sc.context, card, o);
        content->set_display(Display::Flex);
        content->set_flex_direction(FlexDirection::Column);
        content->set_gap(blitz::ui::px(4));
        content->set_padding(blitz::ui::px(10));
        content->set_height(100.0f, Unit::Percent);
        content->set_as_navigation_container(NavigationType::GridCol);
        Element* head = box(content, FlexDirection::Row, 10);
        head->set_align_items(AlignItems::Center);
        head->set_flex_shrink(0);
        Element* names = box(head, FlexDirection::Column, 0);
        sc.eyebrow = text(names, "PLAYOFFS", theme::Typography::LabelXS, 12.5f, cyan);
        sc.eyebrow->set_line_height(blitz::ui::px(15));
        sc.title = sc.context.create_element<Label>(names, "PLAYOFFS", theme::Typography::Header2);
        sc.title->set_color(theme::color::SecondaryL);
        sc.title->set_font_size(blitz::ui::px(20));
        sc.title->set_line_height(blitz::ui::px(24));
        sc.champion = text(head, "", theme::Typography::Header3, 20, yellow);
        sc.champion->set_flex(1.0f, 1.0f, 0.0f, Unit::Dp);
        sc.champion->set_text_align(TextAlign::Center);
        sc.actions = box(head, FlexDirection::Row, 8);
        sc.actions->set_as_navigation_container(NavigationType::Horizontal);
        Element* rule = sc.context.create_element<Element>(content, 0, "div", false);
        rule->set_height(blitz::ui::px(4));
        rule->set_flex_shrink(0);
        rule->set_position(Position::Relative);
        blitz::ui::stretch(sc.context, rule, "rule_flame");
        sc.body = box(content, FlexDirection::Column, 4);
        sc.body->set_flex(1.0f, 1.0f, 0.0f, Unit::Dp);
        sc.body->set_min_height(0);
        sc.body->set_as_navigation_container(NavigationType::GridCol);
        sc.context.close();
    }

    void rebuild() {
        sc.context.open();
        build_page();
        Button* f = focus_target ? focus_target : first_button;
        if (f) {
            sc.context.set_autofocus_element(f);
            f->focus();
        }
        sc.context.close();
        sc.dirty = false;
    }

    void open(const std::string& focus = "") {
        const auto began = std::chrono::steady_clock::now();
        if (sc.context == ContextId::null()) build();
        sc.status.clear();
        sc.focus_key = !focus.empty() ? focus : "back";
        rebuild();
        if (!sc.shown) show_context(sc.context, "");
        sc.shown = true;
        screen_up = true;
        // The log keeps how long showing it held the UI thread (RmlUi lays the whole document out inside show_context).
        fprintf(stderr, "[playoff] screen open (%.1f ms on the UI thread)\n",
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
    }

    // ---- Team select's label: the bracket game's round and teams, at the top left while the cursors are locked ----
    struct Label_ {
        ContextId context = ContextId::null();
        Label* line = nullptr;
        bool shown = false;
        std::string text;
    } tl;

    void build_label() {
        blitz::ui::load();
        tl.context = create_context();
        tl.context.open();
        tl.context.set_captures_input(false);
        tl.context.set_captures_mouse(false);
        Element* root = tl.context.create_element<Element>(tl.context.get_root_element());
        root->set_position(Position::Absolute);
        root->set_top(0);
        root->set_left(0);
        root->set_right(0);
        root->set_bottom(0);
        root->set_background_color(theme::color::Transparent);
        root->set_pointer_events(PointerEvents::None);
        Element* pill = tl.context.create_element<Element>(root);
        pill->set_position(Position::Absolute);
        pill->set_top(14.0f);
        pill->set_left(14.0f);
        pill->set_display(Display::Flex);
        pill->set_flex_direction(FlexDirection::Column);
        pill->set_padding(10.0f);
        pill->set_padding_left(16.0f);
        pill->set_padding_right(16.0f);
        pill->set_background_color(Color{4, 10, 26, 215});
        pill->set_border_width(2.0f);
        pill->set_border_color(Color{246, 212, 0, 255});
        pill->set_pointer_events(PointerEvents::None);
        Label* head = tl.context.create_element<Label>(pill, "PLAYOFFS", theme::Typography::Header3);
        head->set_color(yellow);
        head->set_font_size(30.0f);
        tl.line = tl.context.create_element<Label>(pill, "", theme::Typography::LabelSM);
        tl.line->set_color(text_c);
        tl.line->set_font_size(22.0f);
        tl.line->set_white_space(WhiteSpace::Nowrap);
        tl.context.close();
    }

    int64_t now_ms() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    void label_update() {
        bool want = ultramodern::is_game_started() && now_ms() - blitz::playoff_team_select_ms.load() < 400 &&
                    !is_context_capturing_input();
        std::string line = want ? po::team_select_line() : "";
        want = want && !line.empty();
        if (want) {
            if (tl.context == ContextId::null()) build_label();
            if (line != tl.text) {
                tl.text = line;
                tl.context.open();
                tl.line->set_text(line);
                tl.context.close();
            }
        }
        if (want == tl.shown) return;
        tl.shown = want;
        if (want) show_context(tl.context, "");
        else hide_context(tl.context);
    }
}

namespace {
    // ---- The main menu's PLAYOFFS entry: while the main menu shows and this league has a bracket (or a field of its own) ----
    // A pill under the MAIN MENU banner, at the right: the Playoffs button (mouse, touch) with player 1's glyph for N64
    // C-right (○ by default; the main menu itself ignores the C buttons) and the bracket's round. C-right from any player
    // opens the bracket (playoff_pregame.cpp's input filter takes it). It doesn't take the controllers or the keyboard: the
    // game's menu works under it as ever. Settings → Teams → Playoffs → Show Bracket is still there.
    std::atomic<bool> entry_up{false};
    struct Entry {
        ContextId context = ContextId::null();
        Label* glyph = nullptr;
        Label* line = nullptr;
        bool shown = false;
        std::string text, glyph_text;
        int64_t checked = 0;
    } me;

    void build_entry() {
        blitz::ui::load();
        me.context = create_context();
        me.context.open();
        me.context.set_captures_input(false);  // the controllers and keys stay the game's
        me.context.set_captures_mouse(true);   // the button takes a click or a tap
        Element* root = me.context.create_element<Element>(me.context.get_root_element());
        root->set_position(Position::Absolute);
        root->set_top(0);
        root->set_left(0);
        root->set_right(0);
        root->set_bottom(0);
        root->set_background_color(theme::color::Transparent);
        Element* pill = me.context.create_element<Element>(root);
        pill->set_position(Position::Absolute);
        pill->set_top(18.0f, Unit::Percent);
        pill->set_right(2.5f, Unit::Percent);
        pill->set_display(Display::Flex);
        pill->set_flex_direction(FlexDirection::Column);
        pill->set_align_items(AlignItems::FlexEnd);
        pill->set_gap(4.0f);
        pill->set_padding(10.0f);
        pill->set_padding_left(14.0f);
        pill->set_padding_right(14.0f);
        pill->set_background_color(Color{4, 10, 26, 215});
        pill->set_border_width(2.0f);
        pill->set_border_color(Color{246, 212, 0, 255});
        pill->set_border_radius(6.0f);
        Element* row = me.context.create_element<Element>(pill);
        row->set_display(Display::Flex);
        row->set_flex_direction(FlexDirection::Row);
        row->set_align_items(AlignItems::Center);
        row->set_gap(12.0f);
        me.glyph = me.context.create_element<Label>(row, "", theme::Typography::LabelSM);
        Button* b = me.context.create_element<Button>(row, "Playoffs", ButtonStyle::Primary, ButtonSize::Card);
        b->hide_focus_ring();
        b->add_pressed_callback([] {
            fprintf(stderr, "[playoff] main menu: PLAYOFFS (pressed)\n");
            blitz::playoff_request_screen();
        });
        me.line = me.context.create_element<Label>(pill, "", theme::Typography::LabelSM);
        me.line->set_color(text_c);
        me.line->set_font_size(20.0f);
        me.line->set_white_space(WhiteSpace::Nowrap);
        me.context.close();
    }

    void entry_update() {
        bool want = ultramodern::is_game_started() && blitz_landmark_age_ms(1) < 500 && !sc.shown && !blitz::playoff_pregame_shown() &&
                    !blitz::playoff_driving() && !is_context_capturing_input() && !blitz::autopilot_driving();
        static const bool trace = getenv("BLITZ_PLAYOFF_TRACE") != nullptr;
        if (trace) {
            static int64_t last = 0;
            if (now_ms() - last > 2000) {
                last = now_ms();
                fprintf(stderr, "[playoff] entry: menu %lld ms, screen %d, pregame %d, driving %d, capturing %d, autopilot %d\n",
                        (long long)blitz_landmark_age_ms(1), sc.shown ? 1 : 0, blitz::playoff_pregame_shown() ? 1 : 0,
                        blitz::playoff_driving() ? 1 : 0, is_context_capturing_input() ? 1 : 0, blitz::autopilot_driving() ? 1 : 0);
            }
        }
        if (want) {
            int64_t t = now_ms();
            if (t - me.checked > 1000 || !me.shown) {  // the bracket's line, about once a second
                me.checked = t;
                std::string line = po::entry_line();
                if (line.empty()) want = false;
                else if (line != me.text || me.context == ContextId::null()) {
                    if (me.context == ContextId::null()) build_entry();
                    me.text = line;
                    me.context.open();
                    me.line->set_text(line);
                    me.context.close();
                }
            }
            if (want && me.text.empty()) want = false;
        }
        if (want) {  // player 1's glyph for C-right, or its name in words
            bool glyph = false, small = false;
            std::string g = blitz::ui::touch_only() ? "" : blitz::hint_token_glyph("CRIGHT", glyph, small);
            std::string key = (glyph ? "g:" : "w:") + g;
            if (key != me.glyph_text) {
                me.glyph_text = key;
                me.context.open();
                me.glyph->set_text(glyph ? g : g);
                if (glyph) {
                    me.glyph->set_font_family("promptfont");
                    me.glyph->set_font_style(FontStyle::Normal);
                    me.glyph->set_font_weight(400);
                    me.glyph->set_font_size(small ? 56.0f : 46.0f);
                    me.glyph->set_color(text_c);
                }
                else {
                    me.glyph->set_font_size(24.0f);
                    me.glyph->set_color(cyan);
                }
                me.glyph->set_display(g.empty() ? Display::None : Display::Block);
                me.context.close();
            }
        }
        entry_up = want;
        if (want == me.shown) return;
        me.shown = want;
        if (want) show_context(me.context, "");
        else hide_context(me.context);
        fprintf(stderr, "[playoff] main menu entry %s\n", want ? "shown" : "hidden");
    }
}

namespace blitz {
    bool playoff_menu_entry_up() { return entry_up.load(); }
    bool playoff_screen_shown() { return screen_up.load(); }
    // The pre-game screen's Back: the bracket again, on that game's Play.
    void playoff_screen_show() {
        open();
    }

    // Main thread, with the other screens' updates (main.cpp).
    void playoff_screen_update() {
        static bool rows_set = false;
        if (!rows_set && ultramodern::is_game_started()) {  // the pack is read by now
            rows_set = true;
            playoff_settings_visibility();
        }
        label_update();
        playoff_pregame_update();  // first: its Back reopens the bracket before the main menu's entry would show a tick
        entry_update();
        if (playoff_screen_requested()) open();
        if (playoff_screen_close_requested() && sc.shown) close();
        static uint32_t seen = 0;
        uint32_t rev = playoff_revision();
        if (rev != seen) {
            seen = rev;
            if (sc.shown) sc.dirty = true;
        }
        if (sc.shown && sc.dirty && !is_prompt_open()) rebuild();
    }
}
