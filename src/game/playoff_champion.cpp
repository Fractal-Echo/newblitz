// The champion screen (docs/PLAYOFF_MODE.md "The champion screen"): the full-screen celebration when a playoff ends.
//
// Big and loud, like the arcade game: the champion's colours behind everything, its logo on a disc over slowly turning
// rays, CHAMPIONS slammed in over it, the final score and the road to the title in a row of small cards, and Continue /
// View Bracket at the bottom. A band across the top names the challenge. When the user won, a banner says so; when a CPU
// team won after the user went out, a smaller line says where the user's run ended.
//
// The art is the game's own: the team's logo is read from the game's files (a league pak's logo is there under the NFL
// base team's file name; docs/PLAYOFF_MODE.md 2.5), decoded here, and the colours come from it unless the caller gives
// them. The rays, the disc and the background are drawn here as small textures; nothing else is an image.
//
// Cheap on purpose (the handhelds): everything moves with transforms and opacity on a few dozen elements, never a
// re-layout. The entrance runs on every frame for about two seconds; after that the rays, the confetti (28 pieces, 14
// in Potato Mode) and a small pulse on CHAMPIONS update 30 times a second.
//
// The look is the app's popups': navy bars over the art, a yellow rim on what's chosen. Positional buttons: Continue is the
// accept button (✕/A), View Bracket is Apply (△/Y; F on a keyboard), Back (□) continues too. Tapping a button works.
//
// Main thread only, except show_playoff_champion(), which queues the info for the next tick.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "SDL2/SDL.h"
#include "recompui/recompui.h"
#include "core/ui_context.h"
#include "elements/ui_element.h"
#include "elements/ui_button.h"
#include "elements/ui_image.h"
#include "elements/ui_label.h"
#include "util/file.h"
#include "playoff_champion.h"
#include "blitz_platform.h"
#include "blitz_media.h"
#include "../main/os_shell.h"

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb/stb_truetype.h"
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"

namespace blitz {
    void post_status(const std::string& msg);  // notices.cpp: a toast
    void playoff_latch_buttons();  // playoff_pregame.cpp: the press that closed a screen isn't the menus' too
#if BLITZ_MODERN
    std::optional<std::vector<uint8_t>> rom_file(const std::string& name);  // art_dropin.cpp: a game file by name, unpacked
#endif
}

namespace {
    using namespace recompui;
    using blitz::PlayoffChampionGame;
    using blitz::PlayoffChampionInfo;

    // ---- Colours ----
    struct Rgb { float r = 0, g = 0, b = 0; };
    Rgb from_u32(unsigned c) { return {((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, (c & 255) / 255.0f}; }
    Rgb mix(Rgb a, Rgb b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
    float luma(Rgb c) { return 0.299f * c.r + 0.587f * c.g + 0.114f * c.b; }
    Rgb lighten(Rgb c, float t) { return mix(c, {1, 1, 1}, t); }
    Rgb darken(Rgb c, float t) { return mix(c, {0, 0, 0}, t); }
    uint8_t u8(float v) { return (uint8_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f); }
    Color col(Rgb c, float a = 1.0f) { return Color{u8(c.r), u8(c.g), u8(c.b), u8(a)}; }
    float dist(Rgb a, Rgb b) { return std::sqrt((a.r - b.r) * (a.r - b.r) + (a.g - b.g) * (a.g - b.g) + (a.b - b.b) * (a.b - b.b)); }

    void to_hsv(Rgb c, float& h, float& s, float& v) {
        float mx = std::max({c.r, c.g, c.b}), mn = std::min({c.r, c.g, c.b}), d = mx - mn;
        v = mx;
        s = mx <= 0 ? 0 : d / mx;
        if (d <= 0) { h = 0; return; }
        if (mx == c.r) h = std::fmod((c.g - c.b) / d, 6.0f);
        else if (mx == c.g) h = (c.b - c.r) / d + 2.0f;
        else h = (c.r - c.g) / d + 4.0f;
        h *= 60.0f;
        if (h < 0) h += 360.0f;
    }

    // ---- The game's .wms images (tools/wms.py): types 0 (8-bit indices + palette), 8 and 19 (RGBA5551, + 4-bit alpha) ----
    struct Bitmap {
        int w = 0, h = 0;
        std::vector<uint8_t> rgba;
    };

    bool decode_wms(const std::vector<uint8_t>& d, Bitmap& out) {
        if (d.size() < 32 || d[0] != 'w' || d[1] != 'n') return false;
        auto be32 = [&](size_t o) { return (uint32_t)d[o] << 24 | (uint32_t)d[o + 1] << 16 | (uint32_t)d[o + 2] << 8 | d[o + 3]; };
        uint32_t type = be32(4), w = be32(8), h = be32(12);
        if (w == 0 || h == 0 || w > 1024 || h > 1024) return false;
        size_t n = (size_t)w * h, pad8 = (n + 7) & ~(size_t)7;
        auto c5551 = [&](size_t o, uint8_t* px) {
            uint16_t v = (uint16_t)(d[o] << 8 | d[o + 1]);
            px[0] = (uint8_t)(((v >> 11) & 31) * 255 / 31);
            px[1] = (uint8_t)(((v >> 6) & 31) * 255 / 31);
            px[2] = (uint8_t)(((v >> 1) & 31) * 255 / 31);
            px[3] = (v & 1) ? 255 : 0;
        };
        out.w = (int)w;
        out.h = (int)h;
        out.rgba.assign(n * 4, 0);
        if (type == 0) {
            if (d.size() < 32 + pad8 + 512) return false;
            for (size_t i = 0; i < n; i++) c5551(32 + pad8 + 2 * (size_t)d[32 + i], &out.rgba[i * 4]);
        }
        else if (type == 8 || type == 19) {
            if (d.size() < 32 + 2 * n) return false;
            for (size_t i = 0; i < n; i++) c5551(32 + 2 * i, &out.rgba[i * 4]);
            if (type == 19) {
                size_t base = 32 + ((2 * n + 7) & ~(size_t)7), row = (w + 1) / 2;
                if (d.size() < base + row * h) return false;
                for (size_t i = 0; i < n; i++) {
                    size_t x = i % w, y = i / w;
                    uint8_t a = d[base + y * row + x / 2];
                    out.rgba[i * 4 + 3] = (uint8_t)(((x % 2 == 0 ? a >> 4 : a) & 15) * 17);
                }
            }
        }
        else return false;
        return true;
    }

    // Trims the transparent border, so the logo fills the disc whatever canvas the game gave it. Only solid pixels count:
    // some logos (KC, DEN) carry a faint glow or shadow far past the mark, which kept them small in the ring.
    // A logo's scale in a ring of diameter d: its width to 84% of d, its height to 66%, and its box's diagonal to 96%
    // (so a squarish logo stays as it was, 0.78 / 0.64 before 1.1.0, and a long one like KC's or DEN's grows).
    float logo_fit(float d, float w, float h) {
        return std::min({d * 0.84f / w, d * 0.66f / h, d * 0.96f / std::sqrt(w * w + h * h)});
    }

    void crop(Bitmap& b) {
        int x0 = b.w, y0 = b.h, x1 = -1, y1 = -1;
        for (int y = 0; y < b.h; y++)
            for (int x = 0; x < b.w; x++)
                if (b.rgba[((size_t)y * b.w + x) * 4 + 3] > 160) {
                    x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x); y1 = std::max(y1, y);
                }
        if (x1 < x0) return;
        Bitmap o;
        o.w = x1 - x0 + 1;
        o.h = y1 - y0 + 1;
        o.rgba.resize((size_t)o.w * o.h * 4);
        for (int y = 0; y < o.h; y++)
            memcpy(&o.rgba[(size_t)y * o.w * 4], &b.rgba[((size_t)(y + y0) * b.w + x0) * 4], (size_t)o.w * 4);
        b = std::move(o);
    }

    // The NFL base team's large logo file in the game (a league pak replaces these by name).
    std::string logo_file_for(const std::string& code) {
        static const struct { const char* code; const char* file; } t[] = {
            {"ARI", "l_cards.wms"}, {"ATL", "l_falcons.wms"}, {"BAL", "l_ravens.wms"}, {"BUF", "l_bills.wms"},
            {"CAR", "l_panthers.wms"}, {"CHI", "l_bears.wms"}, {"CIN", "l_bengals.wms"}, {"CLE", "l_clev.wms"},
            {"DAL", "l_cowboys.wms"}, {"DEN", "l_broncos.wms"}, {"DET", "l_lions.wms"}, {"GB", "l_packers.wms"},
            {"GNB", "l_packers.wms"}, {"HOU", "hou_logo.wms"}, {"IND", "l_colts.wms"}, {"JAX", "l_jaguars.wms"},
            {"JAC", "l_jaguars.wms"}, {"KC", "l_chiefs.wms"}, {"KAN", "l_chiefs.wms"}, {"MIA", "l_dolphins.wms"},
            {"MIN", "l_vikings.wms"}, {"NE", "l_patriots.wms"}, {"NWE", "l_patriots.wms"}, {"NO", "l_saints.wms"},
            {"NOR", "l_saints.wms"}, {"NYG", "l_giants.wms"}, {"NYJ", "l_jets.wms"}, {"OAK", "l_raiders.wms"},
            {"LV", "l_raiders.wms"}, {"LVR", "l_raiders.wms"}, {"PHI", "l_eagles.wms"}, {"PIT", "l_steelers.wms"},
            {"SD", "l_chargers.wms"}, {"LAC", "l_chargers.wms"}, {"SEA", "l_seahawks.wms"}, {"SF", "l_49ers.wms"},
            {"SFO", "l_49ers.wms"}, {"STL", "l_rams.wms"}, {"LAR", "l_rams.wms"}, {"TB", "l_bucs.wms"},
            {"TAM", "l_bucs.wms"}, {"TEN", "l_titans.wms"}, {"WAS", "l_redskins.wms"}, {"WSH", "l_redskins.wms"},
        };
        std::string up;
        for (char c : code) up += (char)std::toupper((unsigned char)c);
        for (auto& e : t)
            if (up == e.code) return e.file;
        return "";
    }

    // The two colours of a logo: the most common saturated hue, then the most common one clearly apart from it (else a
    // white or a dark, whichever the logo has more of).
    void logo_colours(const Bitmap& b, Rgb& primary, Rgb& accent, bool& found) {
        constexpr int buckets = 24;
        struct B { double count = 0, weight = 0, r = 0, g = 0, b = 0; } hue[buckets];
        double opaque = 0, white = 0, dark = 0;
        for (size_t i = 0; i < (size_t)b.w * b.h; i++) {
            const uint8_t* p = &b.rgba[i * 4];
            if (p[3] < 128) continue;
            Rgb c{p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f};
            float h, s, v;
            to_hsv(c, h, s, v);
            opaque++;
            if (s > 0.26f && v > 0.25f) {
                B& k = hue[std::min(buckets - 1, (int)(h / (360.0f / buckets)))];
                k.count++;
                k.weight += 1.0 + s;
                k.r += c.r; k.g += c.g; k.b += c.b;
            }
            else if (v > 0.8f && s < 0.25f) white++;
            else if (v < 0.25f) dark++;
        }
        found = false;
        if (opaque < 16) return;
        auto at = [&](int i) -> const B& { return hue[(i + buckets) % buckets]; };
        auto strength = [&](int i) { return at(i).weight + 0.5 * (at(i + 1).weight + at(i - 1).weight); };  // a hue counts with its neighbours
        auto colour_of = [&](int i) {
            double n = 0, r = 0, g = 0, bl = 0;
            for (int d = -1; d <= 1; d++) { n += at(i + d).count; r += at(i + d).r; g += at(i + d).g; bl += at(i + d).b; }
            n = std::max(n, 1.0);
            return Rgb{(float)(r / n), (float)(g / n), (float)(bl / n)};
        };
        int best = 0;
        for (int i = 1; i < buckets; i++)
            if (strength(i) > strength(best)) best = i;
        if (hue[best].count < 0.02 * opaque) {  // no colour in it: black and white (Steelers, Raiders, Saints)
            primary = dark >= white ? Rgb{0.13f, 0.13f, 0.15f} : Rgb{0.85f, 0.85f, 0.88f};
            accent = dark >= white ? Rgb{0.85f, 0.85f, 0.88f} : Rgb{0.13f, 0.13f, 0.15f};
            found = true;
            return;
        }
        primary = colour_of(best);
        int second = -1;
        double second_n = 0;
        for (int i = 0; i < buckets; i++) {
            int apart = std::min((i - best + buckets) % buckets, (best - i + buckets) % buckets);
            if (apart < 3) continue;
            if (strength(i) > second_n) { second_n = strength(i); second = i; }
        }
        if (second >= 0 && second_n > 0.12 * strength(best)) accent = colour_of(second);
        else accent = white > dark ? Rgb{0.95f, 0.95f, 0.97f} : (luma(primary) > 0.5f ? darken(primary, 0.6f) : Rgb{0.98f, 0.82f, 0.2f});
        found = true;
    }

    // ---- The textures ----
    // Everything is queued under a name made for this showing, and released at the next one.
    int shows = 0;
    std::vector<std::string> queued;

    std::string queue(const char* what, const std::vector<uint8_t>& rgba, int w, int h) {
        std::string name = std::string("?/champion/") + what + "_" + std::to_string(shows);
        std::vector<char> bytes(rgba.begin(), rgba.end());
        recompui::queue_image_from_bytes_rgba32(name, bytes, (uint32_t)w, (uint32_t)h);
        queued.push_back(name);
        return name;
    }

    void put(std::vector<uint8_t>& px, size_t i, Rgb c, float a) {
        px[i * 4 + 0] = u8(c.r);
        px[i * 4 + 1] = u8(c.g);
        px[i * 4 + 2] = u8(c.b);
        px[i * 4 + 3] = u8(a);
    }

    // The background: the team's colour bright in the middle, dark at the corners (stretched over the screen).
    std::string make_glow(Rgb centre, Rgb edge) {
        const int n = 128;
        std::vector<uint8_t> px((size_t)n * n * 4);
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++) {
                float dx = (x + 0.5f) / n - 0.5f, dy = (y + 0.5f) / n - 0.40f;
                float r = std::min(1.0f, std::sqrt(dx * dx + dy * dy) * 1.55f);
                float t = r * r * (3 - 2 * r);
                put(px, (size_t)y * n + x, mix(centre, edge, t), 1.0f);
            }
        return queue("glow", px, n, n);
    }

    // Rays from the middle: every other wedge lit, fading out with distance.
    std::string make_rays(Rgb tint, int rays) {
        const int n = 512;
        std::vector<uint8_t> px((size_t)n * n * 4);
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++) {
                float dx = (x + 0.5f) / n * 2 - 1, dy = (y + 0.5f) / n * 2 - 1;
                float r = std::sqrt(dx * dx + dy * dy);
                float a = 0;
                if (r < 1.0f) {
                    float turn = std::atan2(dy, dx) / (2.0f * 3.14159265f) + 0.5f;  // 0..1
                    float f = turn * (float)rays;
                    f -= std::floor(f);
                    float edge = std::min(f, std::abs(f - 0.5f));          // the distance to a wedge's side
                    edge = std::min(edge, 1.0f - f);
                    float soft = std::clamp(edge / 0.035f, 0.0f, 1.0f);
                    float lit = f < 0.5f ? 1.0f : 0.0f;
                    a = lit * soft * std::pow(1.0f - r, 0.7f) * 0.30f * std::clamp(r * 6.0f, 0.0f, 1.0f);
                }
                put(px, (size_t)y * n + x, tint, a);
            }
        return queue("rays", px, n, n);
    }

    // The disc behind the logo: dark, with a ring in the accent colour.
    std::string make_disc(Rgb fill, Rgb ring) {
        const int n = 256;
        std::vector<uint8_t> px((size_t)n * n * 4);
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++) {
                float dx = x + 0.5f - n / 2.0f, dy = y + 0.5f - n / 2.0f, r = std::sqrt(dx * dx + dy * dy);
                float R = n / 2.0f - 1.5f;
                float inside = std::clamp(R - r + 0.5f, 0.0f, 1.0f);       // AA on the outer edge
                float ring_a = std::clamp((r - (R - 14.0f)) / 1.2f, 0.0f, 1.0f);  // ring: the outer 14 px
                Rgb c = mix(fill, ring, ring_a);
                put(px, (size_t)y * n + x, c, inside * (ring_a > 0 ? 1.0f : 0.92f));
            }
        return queue("disc", px, n, n);
    }

    // ---- The screen ----
    using Clock = std::chrono::steady_clock;

    struct Confetti {
        Element* e = nullptr;
        float x = 0, speed = 0, phase = 0, sway = 0, sway_speed = 0, spin = 0, spin0 = 0;
        float w = 0, h = 0;
    };

    struct Chip {
        Element* e = nullptr;
    };

    struct Screen {
        ContextId context = ContextId::null();
        Element* root = nullptr;
        bool shown = false;
        std::atomic<bool> up{false};
        Clock::time_point opened;
        float freeze_ms = -1.0f;   // dev: draw this moment, not the clock's
        int lean_override = -1;    // dev: 1 / 0 forces the few-pieces look
        PlayoffChampionInfo info;
        // What's animated.
        Element *band = nullptr, *rays = nullptr, *logo = nullptr, *crown = nullptr, *prefix = nullptr, *name = nullptr,
                *banner = nullptr, *score = nullptr, *bar = nullptr, *flash = nullptr, *hints_ = nullptr;
        std::vector<Element*> chips;
        std::vector<Confetti> confetti;
        bool settled = false;
        float last_loop_ms = -1000;
        float last_entrance_ms = -1000;
        // Pending actions (set in button callbacks, done on the next tick).
        int action = 0;  // 1 continue, 2 view bracket
        std::string focus_key;
    } sc;

    std::mutex pending_mutex;
    std::optional<PlayoffChampionInfo> pending;
    bool close_requested = false;
    int close_action = 1;  // the live command's: 1 Continue, 2 View Bracket

    float now_ms_since(Clock::time_point t) { return std::chrono::duration<float, std::milli>(Clock::now() - t).count(); }

    float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
    float ease_out_cubic(float t) { t = clamp01(t); return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); }
    float ease_out_back(float t, float c = 1.70158f) {
        t = clamp01(t);
        float u = t - 1.0f;
        return 1.0f + (c + 1.0f) * u * u * u + c * u * u;
    }
    // 0..1 over [start, start + dur] of the clock.
    float prog(float ms, float start, float dur) { return clamp01((ms - start) / dur); }

    std::string upper(std::string s) {
        for (char& c : s) c = (char)std::toupper((unsigned char)c);
        return s;
    }

    // Labels: Barlow Condensed (the Blitz '27 display face), italic and heavy.
    Label* text(Element* parent, const std::string& s, float size, Color color, bool display = true, float spacing = 0.0f) {
        Label* l = sc.context.create_element<Label>(parent, s, theme::Typography::LabelXS);
        l->set_font_size(size);
        l->set_line_height(size * 1.05f);
        l->set_color(color);
        l->set_pointer_events(PointerEvents::None);
        l->set_white_space(WhiteSpace::Nowrap);
        if (spacing != 0.0f) l->set_letter_spacing(spacing);
        if (display) {
            l->set_font_family("Barlow Condensed");
            l->set_font_style(FontStyle::Italic);
            l->set_font_weight(800);
        }
        return l;
    }

    Element* box(Element* parent, FlexDirection dir, float gap) {
        Element* e = sc.context.create_element<Element>(parent);
        e->set_display(Display::Flex);
        e->set_flex_direction(dir);
        e->set_gap(gap);
        return e;
    }

    Element* absolute(Element* parent) {
        Element* e = sc.context.create_element<Element>(parent);
        e->set_position(Position::Absolute);
        e->set_pointer_events(PointerEvents::None);
        return e;
    }

    void finish(int what) {  // a button or a key: the next tick closes
        if (sc.action == 0) sc.action = what;
    }

    // ---- Share: the phones' share sheet, a computer's Save Image (BLITZ_PLATFORM_*: PS5 has neither) ----
    const char* share_label() {
#if defined(BLITZ_PLATFORM_PHONE)
        return "Share";
#elif defined(BLITZ_PLATFORM_DESKTOP)
        return "Save Image";
#else
        return "";
#endif
    }

    struct Share {
        std::atomic<int> state{0};  // 0 idle, 1 asked, 2 drawing and writing, 3 done
        std::mutex mutex;
        std::filesystem::path file;
        std::string text;
        bool ok = false;
        bool saved = false;  // a computer: the image is saved, so the button opens its folder
        Button* button = nullptr;
    } share;

    void share_pressed() {
        if (share.saved) {  // a computer, after Save Image: the folder
            std::filesystem::path f;
            {
                std::lock_guard lock{share.mutex};
                f = share.file;
            }
            blitz::reveal_in_file_browser(f);
            return;
        }
        int idle = 0;
        share.state.compare_exchange_strong(idle, 1);
    }

    class Root : public Element {
    protected:
        std::string_view get_type_name() override { return "ChampionRoot"; }
        void process_event(const Event& e) override {
            if (e.type != EventType::MenuAction) return;
            MenuAction a = std::get<EventMenuAction>(e.variant).action;
            if (a == MenuAction::Back) finish(1);
            else if (a == MenuAction::Apply && sc.info.on_view_bracket) finish(2);
            else if (a == MenuAction::TabRight && share_label()[0] != 0) share_pressed();  // R1
        }
    public:
        Root(ResourceId rid, Element* parent) : Element(rid, parent, Events(EventType::MenuAction), "div", false) {}
    };

    bool lean() {
        if (sc.lean_override >= 0) return sc.lean_override != 0;
        static const bool env = getenv("BLITZ_LEAN") != nullptr || getenv("BLITZ_POTATO_CORES") != nullptr;
        return env;
    }

    unsigned hash(const std::string& s) {
        unsigned h = 2166136261u;
        for (char c : s) h = (h ^ (unsigned char)c) * 16777619u;
        return h;
    }

    float frand(unsigned& state) {  // 0..1, deterministic: the same team always rains the same way
        state = state * 1664525u + 1013904223u;
        return (float)(state >> 8) / 16777216.0f;
    }

    // The cards of the road to the title.
    void build_road(Element* parent, const PlayoffChampionInfo& in, Rgb accent, bool tiny) {
        Element* row = box(parent, FlexDirection::Row, tiny ? 10 : 14);
        row->set_justify_content(JustifyContent::Center);
        row->set_align_items(AlignItems::Stretch);
        row->set_pointer_events(PointerEvents::None);
        for (size_t i = 0; i < in.path.size(); i++) {
            const PlayoffChampionGame& g = in.path[i];
            bool last = i + 1 == in.path.size();
            Element* chip = box(row, FlexDirection::Column, 2);
            chip->set_align_items(AlignItems::Center);
            chip->set_padding_top(5.0f);
            chip->set_padding_bottom(6.0f);
            chip->set_padding_left(tiny ? 14.0f : 22.0f);
            chip->set_padding_right(tiny ? 14.0f : 22.0f);
            chip->set_min_width(tiny ? 150.0f : 190.0f);
            chip->set_background_color(Color{4, 10, 26, 168});
            chip->set_border_width(3.0f);
            chip->set_border_radius(6.0f);
            chip->set_border_color(last ? col(accent) : Color{143, 239, 245, 90});
            chip->set_pointer_events(PointerEvents::None);
            text(chip, upper(g.round), tiny ? 21.0f : 24.0f, Color{143, 239, 245, 255}, true, 2.0f);
            if (g.bye) {
                text(chip, "BYE", 36.0f, Color{184, 196, 218, 255});
            }
            else {
                char buf[64];
                snprintf(buf, sizeof buf, "W  %d-%d", g.score_for, g.score_against);
                text(chip, buf, 36.0f, last ? Color{246, 212, 0, 255} : Color{242, 242, 242, 255});
                text(chip, "vs " + upper(g.opponent), tiny ? 22.0f : 26.0f, Color{184, 196, 218, 255}, true, 1.0f);
            }
            sc.chips.push_back(chip);
        }
    }

    // The colours and the logo of a champion's screen (and of its share card).
    struct Look {
        Bitmap logo;
        bool have_logo = false, light_bg = false;
        Rgb bg_mid, bg_edge, ink, shadow, accent, name_colour;
    };

    Look make_look(const PlayoffChampionInfo& in) {
        Look lk;
        Bitmap& logo = lk.logo;
        bool& have_logo = lk.have_logo;
        bool found = false;
        Rgb primary{0.12f, 0.20f, 0.45f}, accent{0.96f, 0.82f, 0.18f};
#if BLITZ_MODERN
        {
            std::vector<std::string> files;
            if (!in.logo_file.empty()) files.push_back(in.logo_file);
            std::string f = logo_file_for(in.art_base.empty() ? in.team_id : in.art_base);
            if (!f.empty()) files.push_back(f);
            for (const std::string& name : files) {
                auto data = blitz::rom_file(name);
                if (data && decode_wms(*data, logo)) {
                    crop(logo);
                    have_logo = logo.w > 8 && logo.h > 8;
                    if (have_logo) break;
                }
            }
        }
#endif
        if (have_logo) logo_colours(logo, primary, accent, found);
        if (in.primary) primary = from_u32(in.primary);
        if (in.secondary) accent = from_u32(in.secondary);
        if (luma(primary) < 0.16f && luma(accent) > 0.35f) std::swap(primary, accent);  // navy and gold: gold behind it
        // A near-black primary reads as a hole: charcoal with the accent doing the work. A very light one gets dark text.
        Rgb bg_mid = primary, bg_edge;
        if (luma(primary) < 0.16f) bg_mid = {0.20f, 0.21f, 0.25f};
        bg_edge = darken(bg_mid, 0.72f);
        bool light_bg = luma(bg_mid) > 0.62f;
        if (light_bg) bg_edge = darken(bg_mid, 0.45f);
        Rgb ink = light_bg ? Rgb{0.05f, 0.07f, 0.14f} : Rgb{1, 1, 1};
        Rgb shadow = darken(bg_edge, 0.45f);
        if (dist(accent, bg_mid) < 0.28f) accent = luma(bg_mid) > 0.5f ? Rgb{0.05f, 0.07f, 0.14f} : Rgb{0.98f, 0.82f, 0.2f};

        // The name in the team's accent when it stands out from the background, else gold, else the ink.
        lk.name_colour = ink;
        for (Rgb c : {lighten(accent, luma(accent) < 0.45f ? 0.45f : 0.1f), Rgb{0.98f, 0.86f, 0.30f}, ink}) {
            lk.name_colour = c;
            if (std::abs(luma(c) - luma(bg_mid)) >= 0.35f) break;
        }
        lk.bg_mid = bg_mid; lk.bg_edge = bg_edge; lk.ink = ink; lk.shadow = shadow; lk.accent = accent; lk.light_bg = light_bg;
        return lk;
    }

    void build_page() {
        const PlayoffChampionInfo& in = sc.info;
        // Release the last showing's textures (the elements that used them are gone).
        for (const std::string& n : queued) recompui::release_image(n);
        queued.clear();
        shows++;
        sc.band = sc.rays = sc.logo = sc.crown = sc.prefix = sc.name = sc.banner = sc.score = sc.bar = sc.flash = nullptr;
        sc.chips.clear();
        sc.confetti.clear();

        Look lk = make_look(in);
        Bitmap& logo = lk.logo;
        const bool have_logo = lk.have_logo, light_bg = lk.light_bg;
        const Rgb bg_mid = lk.bg_mid, bg_edge = lk.bg_edge, ink = lk.ink, shadow = lk.shadow, accent = lk.accent;

        const bool tiny = false;
        const bool prefix = !in.crown_prefix.empty();
        const float logo_h = prefix ? 190.0f : 236.0f;

        Element* r = sc.root;
        r->clear_children();
        r->set_background_color(col(bg_edge));
        r->set_overflow(Overflow::Hidden);

        // 1. The background and the turning rays.
        Image* glow = sc.context.create_element<Image>(r, make_glow(lighten(bg_mid, 0.10f), bg_edge));
        glow->set_position(Position::Absolute);
        glow->set_left(0); glow->set_top(0); glow->set_width(100, Unit::Percent); glow->set_height(100, Unit::Percent);
        glow->set_pointer_events(PointerEvents::None);
        const float S = 2900.0f, ray_cy = prefix ? 420.0f : 400.0f;
        Image* rays = sc.context.create_element<Image>(r, make_rays(lighten(accent.r + accent.g + accent.b > 0 ? mix(bg_mid, accent, 0.35f) : bg_mid, 0.55f), 14));
        rays->set_position(Position::Absolute);
        rays->set_left(50, Unit::Percent);
        rays->set_margin_left(-S / 2);
        rays->set_top(ray_cy - S / 2);
        rays->set_width(S); rays->set_height(S);
        rays->set_pointer_events(PointerEvents::None);
        sc.rays = rays;

        // 2. Confetti and streamers in the team's colours (fewer in Potato Mode).
        {
            const int count = lean() ? 14 : 28;
            Rgb palette[5] = {accent, {1, 1, 1}, lighten(bg_mid, 0.55f), mix(accent, {1, 1, 1}, 0.45f), mix(bg_mid, accent, 0.5f)};
            unsigned st = hash(in.team_id + in.name) | 1u;
            for (int i = 0; i < count; i++) {
                Confetti c;
                bool streamer = i % 5 == 4;
                c.w = streamer ? 9.0f : 17.0f + frand(st) * 7.0f;
                c.h = streamer ? 70.0f + frand(st) * 30.0f : 28.0f + frand(st) * 10.0f;
                c.x = (i + frand(st) * 0.8f) / (float)count;
                c.speed = 90.0f + frand(st) * 150.0f;   // dp per second
                c.phase = frand(st);
                c.sway = 18.0f + frand(st) * 40.0f;
                c.sway_speed = 0.6f + frand(st) * 1.4f;
                c.spin = (frand(st) - 0.5f) * 260.0f;   // degrees per second
                c.spin0 = frand(st) * 360.0f;
                Element* e = absolute(r);
                e->set_left(c.x * 100.0f, Unit::Percent);
                e->set_top(0);
                e->set_width(c.w); e->set_height(c.h);
                e->set_background_color(col(palette[(size_t)(i % 5)], 0.9f));
                e->set_border_radius(streamer ? 4.0f : 2.0f);
                c.e = e;
                sc.confetti.push_back(c);
            }
        }

        // 3. The content: a column from the top band to the bar.
        Element* col_ = absolute(r);
        col_->set_left(0); col_->set_right(0); col_->set_top(0); col_->set_bottom(0);
        col_->set_display(Display::Flex);
        col_->set_flex_direction(FlexDirection::Column);
        col_->set_align_items(AlignItems::Center);
        col_->set_padding_top(102.0f);
        col_->set_padding_bottom(112.0f);
        col_->set_gap(12.0f);

        if (prefix) {
            sc.prefix = text(col_, upper(in.crown_prefix), 56.0f, col(ink), true, 14.0f);
            sc.prefix->set_flex_shrink(0);
        }

        // The logo on its disc.
        Element* disc_box = box(col_, FlexDirection::Column, 0);
        disc_box->set_flex_shrink(0);
        disc_box->set_position(Position::Relative);
        disc_box->set_width(logo_h); disc_box->set_height(logo_h);
        disc_box->set_pointer_events(PointerEvents::None);
        Image* disc = sc.context.create_element<Image>(disc_box, make_disc(darken(bg_edge, 0.35f), accent));
        disc->set_position(Position::Absolute);
        disc->set_left(0); disc->set_top(0); disc->set_width(logo_h); disc->set_height(logo_h);
        if (have_logo) {
            std::vector<uint8_t> px = logo.rgba;
            // As big as fits inside the ring: a wide logo (the NFL's) uses the width, a tall one the height
            // (logo_fit: a long, thin one like KC's arrowhead runs nearly to the ring).
            float k = logo_fit(logo_h, (float)logo.w, (float)logo.h), lw = logo.w * k, lh = logo.h * k;
            Image* im = sc.context.create_element<Image>(disc_box, queue("logo", px, logo.w, logo.h));
            im->set_position(Position::Absolute);
            im->set_left((logo_h - lw) / 2); im->set_top((logo_h - lh) / 2);
            im->set_width(lw); im->set_height(lh);
        }
        else {  // no art: the code on the disc
            std::string mono = upper(in.abbr.empty() ? in.team_id : in.abbr);
            Element* m = absolute(disc_box);
            m->set_left(0); m->set_top(0); m->set_width(logo_h); m->set_height(logo_h);
            m->set_display(Display::Flex);
            m->set_align_items(AlignItems::Center);
            m->set_justify_content(JustifyContent::Center);
            text(m, mono, mono.size() > 3 ? 70.0f : 96.0f, col(accent));
        }
        sc.logo = disc_box;

        // CHAMPIONS, with its shadow behind.
        Element* crown = box(col_, FlexDirection::Column, 0);
        crown->set_flex_shrink(0);
        crown->set_position(Position::Relative);
        crown->set_pointer_events(PointerEvents::None);
        const float cs = 166.0f;
        Label* shade = text(crown, "CHAMPIONS", cs, col(shadow), true, 4.0f);
        shade->set_position(Position::Absolute);
        shade->set_left(9); shade->set_top(11);
        Label* main = text(crown, "CHAMPIONS", cs, col(ink), true, 4.0f);
        main->set_position(Position::Relative);
        sc.crown = crown;

        // The team's name.
        std::string nm = upper(in.name.empty() ? in.short_name : in.name);
        Label* name = text(col_, nm, nm.size() > 22 ? 56.0f : 70.0f, col(lk.name_colour), true, 3.0f);
        name->set_flex_shrink(0);
        sc.name = name;

        // The line for the player.
        if (in.user_is_champion || (!in.user_team_name.empty() && !in.user_out_round.empty())) {
            Element* b = box(col_, FlexDirection::Row, 0);
            b->set_flex_shrink(0);
            b->set_align_items(AlignItems::Center);
            b->set_pointer_events(PointerEvents::None);
            if (in.user_is_champion) {
                b->set_padding_left(34.0f); b->set_padding_right(34.0f); b->set_padding_top(4.0f); b->set_padding_bottom(4.0f);
                b->set_background_color(col(luma(accent) > 0.35f ? accent : Rgb{0.96f, 0.82f, 0.18f}));
                b->set_border_radius(5.0f);
                text(b, "YOU WON THE " + upper(in.title.empty() ? std::string("PLAYOFFS") : in.title), 42.0f, Color{4, 10, 26, 255}, true, 3.0f);
            }
            else {
                b->set_padding_left(24.0f); b->set_padding_right(24.0f); b->set_padding_top(2.0f); b->set_padding_bottom(2.0f);
                b->set_background_color(Color{4, 10, 26, 150});
                b->set_border_radius(5.0f);
                text(b, "YOUR RUN WITH " + upper(in.user_team_name) + " ENDED IN THE " + upper(in.user_out_round), 34.0f, Color{242, 242, 242, 255}, true, 2.0f);
            }
            sc.banner = b;
        }

        // The final: the champion's score, then the opponent's.
        if (!in.path.empty() && !in.path.back().bye) {
            const PlayoffChampionGame& f = in.path.back();
            Element* s = box(col_, FlexDirection::Row, 18);
            s->set_flex_shrink(0);
            s->set_align_items(AlignItems::Center);
            s->set_pointer_events(PointerEvents::None);
            text(s, "FINAL", 34.0f, col(ink, 0.8f), true, 6.0f);
            std::string me = upper(in.abbr.empty() ? in.short_name : in.abbr);
            text(s, me + "  " + std::to_string(f.score_for), 56.0f, col(ink));
            text(s, "\xE2\x80\x93", 44.0f, col(ink, 0.7f));
            text(s, std::to_string(f.score_against) + "  " + upper(f.opponent), 56.0f, col(ink, 0.75f));
            sc.score = s;
        }

        // The road to the title.
        if (!in.path.empty()) {
            Element* road = box(col_, FlexDirection::Column, 6);
            road->set_flex_shrink(0);
            road->set_align_items(AlignItems::Center);
            road->set_margin_top(6.0f);
            road->set_pointer_events(PointerEvents::None);
            build_road(road, in, accent, tiny || in.path.size() > 4);
        }

        // 4. The top band and the bottom bar (bars over the art).
        Element* band = absolute(r);
        band->set_left(0); band->set_right(0); band->set_top(0); band->set_height(88.0f);
        band->set_display(Display::Flex);
        band->set_align_items(AlignItems::Center);
        band->set_justify_content(JustifyContent::Center);
        band->set_background_color(Color{4, 10, 26, 222});
        band->set_border_bottom_width(5.0f);
        band->set_border_bottom_color(col(accent));
        text(band, upper(in.title.empty() ? std::string("PLAYOFFS") : in.title), 50.0f, Color{242, 242, 242, 255}, true, 12.0f);
        sc.band = band;

        Element* bar = absolute(r);
        bar->set_left(0); bar->set_right(0); bar->set_bottom(0); bar->set_height(104.0f);
        bar->set_background_color(Color{4, 10, 26, 222});
        bar->set_border_top_width(4.0f);
        bar->set_border_top_color(Color{143, 239, 245, 80});
        bar->set_pointer_events(PointerEvents::Auto);
        Element* buttons = absolute(bar);
        buttons->set_pointer_events(PointerEvents::Auto);
        buttons->set_left(0); buttons->set_right(0); buttons->set_top(16.0f);
        buttons->set_display(Display::Flex);
        buttons->set_flex_direction(FlexDirection::Row);
        buttons->set_justify_content(JustifyContent::Center);
        buttons->set_gap(22.0f);
        buttons->set_as_navigation_container(NavigationType::Horizontal);
        Button* cont = sc.context.create_element<Button>(buttons, "Continue", ButtonStyle::Primary, ButtonSize::Card);
        cont->hide_focus_ring();
        cont->set_min_width(280.0f);
        cont->add_pressed_callback([] { finish(1); });
        if (in.on_view_bracket) {
            Button* vb = sc.context.create_element<Button>(buttons, "View Bracket", ButtonStyle::Secondary, ButtonSize::Card);
            vb->hide_focus_ring();
            vb->set_min_width(280.0f);
            vb->add_pressed_callback([] { finish(2); });
        }
        share.button = nullptr;
        share.saved = false;
        if (share_label()[0] != 0) {
            Button* sb = sc.context.create_element<Button>(buttons, share_label(), ButtonStyle::Secondary, ButtonSize::Card);
            sb->hide_focus_ring();
            sb->set_min_width(280.0f);
            sb->add_pressed_callback([] { share_pressed(); });
            share.button = sb;
        }
        sc.context.set_autofocus_element(cont);
        cont->focus();
        sc.bar = bar;

        // A white flash for the slam.
        Element* flash = absolute(r);
        flash->set_left(0); flash->set_right(0); flash->set_top(0); flash->set_bottom(0);
        flash->set_background_color(Color{255, 255, 255, 255});
        flash->set_opacity(0.0f);
        sc.flash = flash;

        // Everything starts hidden; the first tick draws the entrance.
        for (Element* e : {sc.band, sc.logo, sc.crown, sc.prefix, sc.name, sc.banner, sc.score, sc.bar})
            if (e) e->set_opacity(0.0f);
        for (Element* e : sc.chips) e->set_opacity(0.0f);
    }

    // The look at a moment (ms since it opened).
    void animate(float ms) {
        const bool entrance = ms < 2300.0f;
        const float tt = ms / 1000.0f;
        // Slow things first: the rays.
        if (sc.rays) {
            float grow = ease_out_cubic(prog(ms, 0, 900));
            sc.rays->set_rotation(tt * 5.0f);
            float s = 0.35f + 0.65f * grow;
            sc.rays->set_scale_2D(s, s);
            sc.rays->set_opacity(clamp01(ms / 400.0f));
        }
        if (entrance) {
            if (sc.band) {
                float p = ease_out_cubic(prog(ms, 0, 320));
                sc.band->set_translate_2D(0.0f, -110.0f * (1.0f - p));
                sc.band->set_opacity(p > 0 ? 1.0f : 0.0f);
            }
            if (sc.prefix) {
                float p = prog(ms, 420, 360);
                sc.prefix->set_opacity(p);
                sc.prefix->set_translate_2D(0.0f, -30.0f * (1.0f - ease_out_cubic(p)));
            }
            if (sc.logo) {
                float p = prog(ms, 150, 560);
                float s = ease_out_back(p, 2.4f);
                sc.logo->set_opacity(clamp01(p * 6.0f));
                sc.logo->set_scale_2D(std::max(s, 0.001f), std::max(s, 0.001f));
                sc.logo->set_rotation((1.0f - ease_out_cubic(p)) * -35.0f);
            }
            if (sc.crown) {  // the slam: huge and fast, lands with a shake
                float p = prog(ms, 620, 300);
                float s = 1.0f + 1.8f * (1.0f - p) * (1.0f - p);
                float shake = ms > 920 && ms < 1250 ? (1.0f - (ms - 920) / 330.0f) : 0.0f;
                sc.crown->set_opacity(clamp01(p * 5.0f));
                sc.crown->set_translate_2D(std::sin(ms * 0.11f) * 10.0f * shake, std::cos(ms * 0.13f) * 8.0f * shake);
                sc.crown->set_scale_2D(s, s);
            }
            if (sc.flash) {
                float f = ms > 900 ? clamp01(0.55f * (1.0f - (ms - 900) / 260.0f)) : 0.0f;
                sc.flash->set_opacity(f);
                sc.flash->set_display(f > 0.0f ? Display::Block : Display::None);
            }
            if (sc.name) {
                float p = prog(ms, 960, 380);
                sc.name->set_opacity(p);
                sc.name->set_translate_2D(0.0f, 70.0f * (1.0f - ease_out_cubic(p)));
            }
            if (sc.banner) {
                float p = prog(ms, 1120, 380);
                float s = ease_out_back(p, 2.0f);
                sc.banner->set_opacity(clamp01(p * 4.0f));
                sc.banner->set_scale_2D(std::max(s, 0.001f), std::max(s, 0.001f));
            }
            if (sc.score) {
                float p = prog(ms, 1240, 320);
                sc.score->set_opacity(p);
                sc.score->set_translate_2D(0.0f, 40.0f * (1.0f - ease_out_cubic(p)));
            }
            for (size_t i = 0; i < sc.chips.size(); i++) {
                float p = prog(ms, 1400 + 120.0f * (float)i, 340);
                sc.chips[i]->set_opacity(p);
                sc.chips[i]->set_translate_2D(0.0f, 60.0f * (1.0f - ease_out_cubic(p)));
            }
            if (sc.bar) {
                float p = prog(ms, 1700, 350);
                sc.bar->set_opacity(p);
                sc.bar->set_translate_2D(0.0f, 60.0f * (1.0f - ease_out_cubic(p)));
            }
        }
        else if (!sc.settled) {  // the entrance is over: everything where it ends
            sc.settled = true;
            for (Element* e : {sc.band, sc.logo, sc.prefix, sc.name, sc.banner, sc.score, sc.bar}) {
                if (!e) continue;
                e->set_opacity(1.0f);
                e->set_translate_2D(0.0f, 0.0f);
                e->set_scale_2D(1.0f, 1.0f);
                e->set_rotation(0.0f);
            }
            for (Element* e : sc.chips) {
                e->set_opacity(1.0f);
                e->set_translate_2D(0.0f, 0.0f);
            }
            if (sc.crown) sc.crown->set_opacity(1.0f);
            if (sc.flash) sc.flash->set_display(Display::None);
        }
        if (!entrance && sc.crown) {  // the loop: CHAMPIONS breathes
            float pulse = 1.0f + 0.018f * std::sin(tt * 2.6f);
            sc.crown->set_translate_2D(0.0f, 0.0f);
            sc.crown->set_scale_2D(pulse, pulse);
            if (sc.logo) {
                sc.logo->set_scale_2D(1.0f, 1.0f);
                sc.logo->set_rotation(std::sin(tt * 1.3f) * 2.0f);
            }
        }
        // Confetti: it falls from the top, sways, turns, and comes round again.
        for (const Confetti& c : sc.confetti) {
            float cycle = 1300.0f;  // dp the piece travels before it wraps (a little more than the screen)
            float y = std::fmod(c.phase * cycle + tt * c.speed, cycle) - 140.0f;
            float fade = ms < 300 ? clamp01(ms / 300.0f) : 1.0f;
            float x = std::sin(tt * c.sway_speed + c.phase * 6.28f) * c.sway;
            c.e->set_translate_2D(x, y);
            c.e->set_rotation(c.spin0 + tt * c.spin);
            c.e->set_opacity(fade);
        }
    }

    void close_screen(int what) {
        if (!sc.shown) return;
        hide_context(sc.context);
        sc.shown = false;
        sc.up = false;
        blitz::playoff_latch_buttons();
        fprintf(stderr, "[champion] closed (%s)\n", what == 2 ? "view bracket" : "continue");
        auto cont = sc.info.on_continue;
        auto bracket = sc.info.on_view_bracket;
        if (cont) cont();
        if (what == 2 && bracket) bracket();
    }

    void ensure_context() {
        if (sc.context != ContextId::null()) return;
        sc.context = create_context();
        sc.context.open();
        sc.root = sc.context.create_element<Root>(sc.context.get_root_element());
        sc.root->set_position(Position::Absolute);
        sc.root->set_top(0); sc.root->set_left(0); sc.root->set_right(0); sc.root->set_bottom(0);
        sc.context.close();
    }

    void open_screen(const PlayoffChampionInfo& info) {
        ensure_context();
        sc.info = info;
        sc.context.open();
        build_page();
        sc.context.close();
        sc.opened = Clock::now();
        sc.last_loop_ms = sc.last_entrance_ms = -1000;
        sc.settled = false;
        sc.action = 0;
        if (!sc.shown) show_context(sc.context, "");
        sc.shown = true;
        sc.up = true;
        fprintf(stderr, "[champion] shown: %s, %zu games%s\n", info.team_id.c_str(), info.path.size(), info.user_is_champion ? ", the user's" : "");
    }

    // ---- The share card: the champion screen as a still picture, drawn here in software (1600 x 900) ----
    // The RmlUi screen can't be read back on every platform (the game's screenshot is the game's picture alone), and a
    // still wants no confetti mid-air and no buttons, so the same look is drawn again: background, rays, ring and logo,
    // CHAMPIONS, the name, the final and the road, in Barlow Condensed (stb_truetype).
    struct Font {
        std::vector<uint8_t> data;
        stbtt_fontinfo info{};
        bool ok = false;
    };

    bool load_font(Font& f, const std::string& path) {
        std::ifstream in(path, std::ios::binary);
        if (!in) return false;
        f.data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        f.ok = !f.data.empty() && stbtt_InitFont(&f.info, f.data.data(), stbtt_GetFontOffsetForIndex(f.data.data(), 0)) != 0;
        return f.ok;
    }

    struct Canvas {
        int w = 0, h = 0;
        float f = 1.0f;  // pixels per dp (the screen's 1080 dp height)
        std::vector<uint8_t> px;  // RGBA, opaque
        void blend(int x, int y, Rgb c, float a) {
            if (x < 0 || y < 0 || x >= w || y >= h || a <= 0.0f) return;
            uint8_t* p = &px[((size_t)y * w + x) * 4];
            a = std::min(a, 1.0f);
            p[0] = u8((p[0] / 255.0f) * (1 - a) + c.r * a);
            p[1] = u8((p[1] / 255.0f) * (1 - a) + c.g * a);
            p[2] = u8((p[2] / 255.0f) * (1 - a) + c.b * a);
            p[3] = 255;
        }
    };

    float text_width(const Font& font, const std::string& s, float px, float spacing) {
        float scale = stbtt_ScaleForMappingEmToPixels(&font.info, px), w = 0;
        for (unsigned char ch : s) {
            int adv, lsb;
            stbtt_GetCodepointHMetrics(&font.info, ch, &adv, &lsb);
            w += adv * scale + spacing;
        }
        return w;
    }

    // top: the top of the line box (height 1.05 em, as the screen's labels).
    void draw_text(Canvas& cv, const Font& font, const std::string& s, float x, float top, float px, Rgb c, float a, float spacing) {
        float scale = stbtt_ScaleForMappingEmToPixels(&font.info, px);
        int asc, desc, gap;
        stbtt_GetFontVMetrics(&font.info, &asc, &desc, &gap);
        float baseline = top + (px * 1.05f - (asc - desc) * scale) / 2.0f + asc * scale;
        for (unsigned char ch : s) {
            int adv, lsb, x0, y0, x1, y1;
            stbtt_GetCodepointHMetrics(&font.info, ch, &adv, &lsb);
            stbtt_GetCodepointBitmapBox(&font.info, ch, scale, scale, &x0, &y0, &x1, &y1);
            int gw = x1 - x0, gh = y1 - y0;
            if (gw > 0 && gh > 0) {
                std::vector<uint8_t> bm((size_t)gw * gh);
                stbtt_MakeCodepointBitmap(&font.info, bm.data(), gw, gh, gw, scale, scale, ch);
                int ox = (int)std::lround(x) + x0, oy = (int)std::lround(baseline) + y0;
                for (int yy = 0; yy < gh; yy++)
                    for (int xx = 0; xx < gw; xx++) cv.blend(ox + xx, oy + yy, c, a * bm[(size_t)yy * gw + xx] / 255.0f);
            }
            x += adv * scale + spacing;
        }
    }

    // A rounded box with a border: pixels inside the inner shape take the fill, the rim the border.
    void rrect(Canvas& cv, float x0, float y0, float x1, float y1, float r, float bw, Rgb fill, float fa, Rgb border, float ba) {
        auto inside = [&](float px, float py, float inset) {
            float rr = std::max(0.0f, r - inset);
            float l = x0 + inset, t = y0 + inset, rt = x1 - inset, b = y1 - inset;
            if (px < l || px > rt || py < t || py > b) return false;
            float cx = std::clamp(px, l + rr, rt - rr), cy = std::clamp(py, t + rr, b - rr);
            return (px - cx) * (px - cx) + (py - cy) * (py - cy) <= rr * rr;
        };
        for (int y = (int)std::floor(y0); y <= (int)std::ceil(y1); y++)
            for (int x = (int)std::floor(x0); x <= (int)std::ceil(x1); x++) {
                float px = x + 0.5f, py = y + 0.5f;
                if (inside(px, py, bw)) cv.blend(x, y, fill, fa);
                else if (inside(px, py, 0.0f)) cv.blend(x, y, border, ba);
            }
    }

    // The still. Returns false when the font can't be read.
    bool render_card(const PlayoffChampionInfo& in, const Look& lk, const Font& font, Canvas& cv) {
        cv.w = 1600;
        cv.h = 900;
        const float f = cv.f = 900.0f / 1080.0f, W = (float)cv.w, H = (float)cv.h;
        cv.px.assign((size_t)cv.w * cv.h * 4, 255);
        const bool prefix = !in.crown_prefix.empty(), tiny = in.path.size() > 4;
        const Rgb cyan{143 / 255.0f, 239 / 255.0f, 245 / 255.0f}, navy{4 / 255.0f, 10 / 255.0f, 26 / 255.0f};
        const Rgb white{1, 1, 1}, yellow{246 / 255.0f, 212 / 255.0f, 0}, dim{184 / 255.0f, 196 / 255.0f, 218 / 255.0f};

        // The column's heights (dp), to centre it between the band and the bottom.
        const float logo_h = prefix ? 190.0f : 236.0f, gap = 12.0f;
        const std::string nm = upper(in.name.empty() ? in.short_name : in.name);
        const float name_px = nm.size() > 22 ? 56.0f : 70.0f;
        const bool banner = in.user_is_champion || (!in.user_team_name.empty() && !in.user_out_round.empty());
        const bool final_row = !in.path.empty() && !in.path.back().bye;
        const float chip_h = 6 + 5 + 24 * 1.05f + 2 + 36 * 1.05f + 2 + 26 * 1.05f + 6;
        std::vector<float> items;  // heights
        if (prefix) items.push_back(56 * 1.05f);
        items.push_back(logo_h);
        items.push_back(166 * 1.05f);
        items.push_back(name_px * 1.05f);
        if (banner) items.push_back((in.user_is_champion ? 42 : 34) * 1.05f + 8);
        if (final_row) items.push_back(56 * 1.05f);
        if (!in.path.empty()) items.push_back(chip_h + 6);
        float total = 0;
        for (float h : items) total += h + gap;
        total -= gap;
        const float band_h = 88.0f;
        float y = band_h + std::max(8.0f, (1080.0f - band_h - total) / 2.0f);
        const float top_of_column = y;
        float logo_cy = top_of_column + (prefix ? 56 * 1.05f + gap : 0.0f) + logo_h / 2.0f;

        // Background: the glow, then the rays.
        const Rgb ray_tint = lighten(mix(lk.bg_mid, lk.accent, 0.35f), 0.55f), centre = lighten(lk.bg_mid, 0.10f);
        const float R = 1450.0f * f, cx = W / 2, cy = logo_cy * f;
        for (int py = 0; py < cv.h; py++)
            for (int pxl = 0; pxl < cv.w; pxl++) {
                float dx = (pxl + 0.5f) / W - 0.5f, dy = (py + 0.5f) / H - 0.40f;
                float r = std::min(1.0f, std::sqrt(dx * dx + dy * dy) * 1.55f), t = r * r * (3 - 2 * r);
                Rgb c = mix(centre, lk.bg_edge, t);
                float rx = pxl + 0.5f - cx, ry = py + 0.5f - cy, rr = std::sqrt(rx * rx + ry * ry) / R;
                if (rr < 1.0f) {
                    float turn = std::atan2(ry, rx) / (2.0f * 3.14159265f) + 0.5f + 0.03f;
                    float fr = turn * 14.0f;
                    fr -= std::floor(fr);
                    float edge = std::min({fr, std::abs(fr - 0.5f), 1.0f - fr});
                    float a = (fr < 0.5f ? 1.0f : 0.0f) * std::clamp(edge / 0.035f, 0.0f, 1.0f) * std::pow(1.0f - rr, 0.7f) * 0.30f *
                              std::clamp(rr * 6.0f, 0.0f, 1.0f);
                    c = mix(c, ray_tint, a);
                }
                uint8_t* p = &cv.px[((size_t)py * cv.w + pxl) * 4];
                p[0] = u8(c.r); p[1] = u8(c.g); p[2] = u8(c.b);
            }

        // Confetti, frozen mid-fall (the same pieces as the screen's).
        {
            Rgb palette[5] = {lk.accent, white, lighten(lk.bg_mid, 0.55f), mix(lk.accent, white, 0.45f), mix(lk.bg_mid, lk.accent, 0.5f)};
            unsigned st = hash(in.team_id + in.name) | 1u;
            for (int i = 0; i < 28; i++) {
                bool streamer = i % 5 == 4;
                float cw = (streamer ? 9.0f : 17.0f + frand(st) * 7.0f) * f, ch = (streamer ? 70.0f + frand(st) * 30.0f : 28.0f + frand(st) * 10.0f) * f;
                float xr = (i + frand(st) * 0.8f) / 28.0f, speed = 90.0f + frand(st) * 150.0f, phase = frand(st);
                float sway = 18.0f + frand(st) * 40.0f, sway_speed = 0.6f + frand(st) * 1.4f, spin = (frand(st) - 0.5f) * 260.0f, spin0 = frand(st) * 360.0f;
                const float tt = 2.8f;
                float py0 = (std::fmod(phase * 1300.0f + tt * speed, 1300.0f) - 140.0f) * f;
                float px0 = xr * W + std::sin(tt * sway_speed + phase * 6.28f) * sway * f + cw / 2;
                float ang = (spin0 + tt * spin) * 3.14159265f / 180.0f, ca = std::cos(ang), sa = std::sin(ang);
                float mx = px0, my = py0 + ch / 2, ext = std::max(cw, ch);
                for (int yy = (int)(my - ext); yy <= (int)(my + ext); yy++)
                    for (int xx = (int)(mx - ext); xx <= (int)(mx + ext); xx++) {
                        float dx = xx + 0.5f - mx, dy = yy + 0.5f - my, u = dx * ca + dy * sa, v = -dx * sa + dy * ca;
                        if (std::abs(u) <= cw / 2 && std::abs(v) <= ch / 2) cv.blend(xx, yy, palette[i % 5], 0.9f);
                    }
            }
        }

        auto centred = [&](const std::string& s, float px, Rgb c, float a, float spacing, float top, float dx = 0.0f) {
            float w = text_width(font, s, px * f, spacing * f);
            draw_text(cv, font, s, (W - w) / 2 + dx * f, top * f, px * f, c, a, spacing * f);
        };

        if (prefix) {
            centred(upper(in.crown_prefix), 56, lk.ink, 1.0f, 14, y);
            y += 56 * 1.05f + gap;
        }
        // The ring and the logo.
        {
            float d = logo_h * f, rad = d / 2, ring = d * 14.0f / 256.0f, lcx = W / 2, lcy = (y + logo_h / 2) * f;
            Rgb fill = darken(lk.bg_edge, 0.35f);
            for (int yy = (int)(lcy - rad - 2); yy <= (int)(lcy + rad + 2); yy++)
                for (int xx = (int)(lcx - rad - 2); xx <= (int)(lcx + rad + 2); xx++) {
                    float dx = xx + 0.5f - lcx, dy = yy + 0.5f - lcy, r = std::sqrt(dx * dx + dy * dy);
                    float inside = std::clamp(rad - 1.5f - r + 0.5f, 0.0f, 1.0f);
                    if (inside <= 0) continue;
                    bool on_ring = r > rad - 1.5f - ring;
                    cv.blend(xx, yy, on_ring ? lk.accent : fill, inside * (on_ring ? 1.0f : 0.92f));
                }
            if (lk.have_logo) {
                const Bitmap& b = lk.logo;
                float k = logo_fit(d, (float)b.w, (float)b.h), lw = b.w * k, lh = b.h * k, lx = lcx - lw / 2, ly = lcy - lh / 2;
                for (int yy = (int)ly; yy < (int)(ly + lh); yy++)
                    for (int xx = (int)lx; xx < (int)(lx + lw); xx++) {
                        float u = (xx + 0.5f - lx) / k - 0.5f, v = (yy + 0.5f - ly) / k - 0.5f;
                        int u0 = (int)std::floor(u), v0 = (int)std::floor(v);
                        float fu = u - u0, fv = v - v0, rgba[4] = {0, 0, 0, 0};
                        for (int j = 0; j < 2; j++)
                            for (int i = 0; i < 2; i++) {
                                int sx = std::clamp(u0 + i, 0, b.w - 1), sy = std::clamp(v0 + j, 0, b.h - 1);
                                float wgt = (i ? fu : 1 - fu) * (j ? fv : 1 - fv);
                                const uint8_t* p = &b.rgba[((size_t)sy * b.w + sx) * 4];
                                float pa = p[3] / 255.0f * wgt;  // premultiplied while averaging
                                rgba[0] += p[0] / 255.0f * pa; rgba[1] += p[1] / 255.0f * pa; rgba[2] += p[2] / 255.0f * pa; rgba[3] += pa;
                            }
                        if (rgba[3] > 0.001f) cv.blend(xx, yy, {rgba[0] / rgba[3], rgba[1] / rgba[3], rgba[2] / rgba[3]}, rgba[3]);
                    }
            }
            else {
                std::string mono = upper(in.abbr.empty() ? in.team_id : in.abbr);
                float px = (mono.size() > 3 ? 70.0f : 96.0f), w = text_width(font, mono, px * f, 0);
                draw_text(cv, font, mono, lcx - w / 2, lcy - px * f * 1.05f / 2, px * f, lk.accent, 1.0f, 0);
            }
            y += logo_h + gap;
        }
        // CHAMPIONS, its shadow behind.
        centred("CHAMPIONS", 166, lk.shadow, 1.0f, 4, y + 11, 9);
        centred("CHAMPIONS", 166, lk.ink, 1.0f, 4, y);
        y += 166 * 1.05f + gap;
        centred(nm, name_px, lk.name_colour, 1.0f, 3, y);
        y += name_px * 1.05f + gap;
        if (banner) {
            std::string line = in.user_is_champion ? "WE WON THE " + upper(!in.crown_prefix.empty() ? in.crown_prefix : in.title.empty() ? std::string("PLAYOFFS") : in.title)
                                                   : "YOUR RUN WITH " + upper(in.user_team_name) + " ENDED IN THE " + upper(in.user_out_round);
            float px = in.user_is_champion ? 42.0f : 34.0f, spacing = in.user_is_champion ? 3.0f : 2.0f;
            float padx = in.user_is_champion ? 34.0f : 24.0f, w = text_width(font, line, px * f, spacing * f) / f, h = px * 1.05f + (in.user_is_champion ? 8.0f : 4.0f);
            float x0 = (1920.0f - w) / 2 - padx;
            if (in.user_is_champion) rrect(cv, x0 * f, y * f, (x0 + w + 2 * padx) * f, (y + h) * f, 5 * f, 0, luma(lk.accent) > 0.35f ? lk.accent : Rgb{0.96f, 0.82f, 0.18f}, 1.0f, white, 0);
            else rrect(cv, x0 * f, y * f, (x0 + w + 2 * padx) * f, (y + h) * f, 5 * f, 0, navy, 150 / 255.0f, white, 0);
            draw_text(cv, font, line, (x0 + padx) * f, (y + (in.user_is_champion ? 4.0f : 2.0f)) * f, px * f, in.user_is_champion ? navy : Rgb{0.95f, 0.95f, 0.95f}, 1.0f, spacing * f);
            y += h + gap;
        }
        if (final_row) {
            const PlayoffChampionGame& g = in.path.back();
            std::string me = upper(in.abbr.empty() ? in.short_name : in.abbr) + "  " + std::to_string(g.score_for);
            std::string them = std::to_string(g.score_against) + "  " + upper(g.opponent);
            float w0 = text_width(font, "FINAL", 34 * f, 6 * f) / f, w1 = text_width(font, me, 56 * f, 0) / f, w2 = text_width(font, "-", 44 * f, 0) / f,
                  w3 = text_width(font, them, 56 * f, 0) / f;
            float x = (1920.0f - (w0 + w1 + w2 + w3 + 3 * 18.0f)) / 2;
            draw_text(cv, font, "FINAL", x * f, (y + 10) * f, 34 * f, lk.ink, 0.8f, 6 * f); x += w0 + 18;
            draw_text(cv, font, me, x * f, y * f, 56 * f, lk.ink, 1.0f, 0); x += w1 + 18;
            draw_text(cv, font, "-", x * f, (y + 4) * f, 44 * f, lk.ink, 0.7f, 0); x += w2 + 18;
            draw_text(cv, font, them, x * f, y * f, 56 * f, lk.ink, 0.75f, 0);
            y += 56 * 1.05f + gap;
        }
        // The road.
        if (!in.path.empty()) {
            y += 6;
            const float pad = tiny ? 14.0f : 22.0f, minw = tiny ? 150.0f : 190.0f, between = tiny ? 10.0f : 14.0f;
            struct Chip { std::string round, score, vs; bool last, bye; float w; };
            std::vector<Chip> chips;
            float row_w = 0;
            for (size_t i = 0; i < in.path.size(); i++) {
                const PlayoffChampionGame& g = in.path[i];
                Chip c{upper(g.round), "", "", i + 1 == in.path.size(), g.bye, 0};
                if (g.bye) c.score = "BYE";
                else {
                    char buf[64];
                    snprintf(buf, sizeof buf, "W  %d-%d", g.score_for, g.score_against);
                    c.score = buf;
                    c.vs = "vs " + upper(g.opponent);
                }
                float w = std::max({text_width(font, c.round, (tiny ? 21.0f : 24.0f) * f, 2 * f), text_width(font, c.score, 36 * f, 0),
                                    text_width(font, c.vs, (tiny ? 22.0f : 26.0f) * f, f)}) / f;
                c.w = std::max(minw, w + 2 * pad + 6);
                row_w += c.w;
                chips.push_back(c);
            }
            row_w += between * (float)(chips.size() - 1);
            float x = (1920.0f - row_w) / 2;
            for (const Chip& c : chips) {
                rrect(cv, x * f, y * f, (x + c.w) * f, (y + chip_h) * f, 6 * f, 3 * f, navy, 168 / 255.0f, c.last ? lk.accent : cyan, c.last ? 1.0f : 90 / 255.0f);
                auto mid = [&](const std::string& s, float px, Rgb col_, float spacing, float top) {
                    float w = text_width(font, s, px * f, spacing * f);
                    draw_text(cv, font, s, (x + c.w / 2) * f - w / 2, top * f, px * f, col_, 1.0f, spacing * f);
                };
                float ty = y + 3 + 5;
                mid(c.round, tiny ? 21.0f : 24.0f, cyan, 2, ty);
                ty += 24 * 1.05f + 2;
                mid(c.score, 36.0f, c.bye ? dim : c.last ? yellow : Rgb{0.95f, 0.95f, 0.95f}, 0, ty);
                ty += 36 * 1.05f + 2;
                if (!c.bye) mid(c.vs, tiny ? 22.0f : 26.0f, dim, 1, ty);
                x += c.w + between;
            }
        }
        // The band across the top.
        for (int yy = 0; yy < (int)(band_h * f); yy++)
            for (int xx = 0; xx < cv.w; xx++) cv.blend(xx, yy, navy, 222 / 255.0f);
        for (int yy = (int)(band_h * f); yy < (int)((band_h + 5) * f); yy++)
            for (int xx = 0; xx < cv.w; xx++) cv.blend(xx, yy, lk.accent, 1.0f);
        {
            std::string t = upper(in.title.empty() ? std::string("PLAYOFFS") : in.title);
            float w = text_width(font, t, 50 * f, 12 * f);
            draw_text(cv, font, t, (W - w) / 2, (band_h - 50 * 1.05f) / 2 * f, 50 * f, Rgb{0.95f, 0.95f, 0.95f}, 1.0f, 12 * f);
        }
        return true;
    }

    // "CFP 2026 CHALLENGE" -> "CFP 2026 Challenge": short words and numbers stay as they are, the rest is capitalised.
    std::string nice(const std::string& s) {
        std::string out, word;
        auto flush = [&] {
            if (word.empty()) return;
            bool keep = word.size() <= 3 || std::any_of(word.begin(), word.end(), [](char c) { return std::isdigit((unsigned char)c) != 0; });
            for (size_t i = 0; i < word.size(); i++) out += keep ? (char)std::toupper((unsigned char)word[i]) : i == 0 ? (char)std::toupper((unsigned char)word[i]) : (char)std::tolower((unsigned char)word[i]);
            word.clear();
        };
        for (char c : s) {
            if (c == ' ') { flush(); out += c; }
            else word += c;
        }
        flush();
        return out;
    }

    // The post's words: no names but the team's.
    std::string share_text(const PlayoffChampionInfo& in) {
        std::string title = nice(in.title.empty() ? std::string("PLAYOFFS") : in.title);
        std::string team = nice(in.short_name.empty() ? in.name : in.short_name);
        if (in.user_is_champion) {
            std::string what = in.crown_prefix.empty() ? "the " + title : "the " + nice(in.crown_prefix);
            return "We won " + what + " with " + team + " in New Blitz! newblitz.com";
        }
        if (!in.user_team_name.empty() && !in.user_out_round.empty())
            return "My run with " + nice(in.user_team_name) + " ended in the " + nice(in.user_out_round) + " of the " + title + " in New Blitz. newblitz.com";
        return team + " won the " + title + " in New Blitz. newblitz.com";
    }

    std::string stamp_now() {
        time_t now = time(nullptr);
        char buf[48];
        strftime(buf, sizeof buf, "%Y-%m-%d at %H.%M.%S", localtime(&now));
        return buf;
    }

    void png_to_stream(void* context, void* data, int size) { static_cast<std::ofstream*>(context)->write(static_cast<const char*>(data), size); }

    // Main thread: the card is made on a thread of its own (the colours and the logo are read here first).
    void share_start() {
        PlayoffChampionInfo in = sc.info;
        auto look = std::make_shared<Look>(make_look(in));
        std::string font_path = recompui::file::get_asset_path("BarlowCondensed-ExtraBoldItalic.ttf").string();
        std::filesystem::path dir = blitz::screenshots_folder();
        share.state = 2;
        std::thread([in, look, font_path, dir] {
            bool ok = false;
            std::filesystem::path file;
            Font font;
            Canvas cv;
            if (load_font(font, font_path) && render_card(in, *look, font, cv)) {
                std::error_code ec;
                std::filesystem::create_directories(dir, ec);
                file = dir / ("Blitz Champions " + stamp_now() + ".png");
                for (int n = 2; std::filesystem::exists(file, ec) && n < 100; n++) file = dir / ("Blitz Champions " + stamp_now() + " (" + std::to_string(n) + ").png");
                std::ofstream out(file, std::ios::binary);
                if (out) {
                    std::vector<uint8_t> rgb((size_t)cv.w * cv.h * 3);
                    for (size_t i = 0; i < (size_t)cv.w * cv.h; i++) {
                        rgb[i * 3] = cv.px[i * 4]; rgb[i * 3 + 1] = cv.px[i * 4 + 1]; rgb[i * 3 + 2] = cv.px[i * 4 + 2];
                    }
                    ok = stbi_write_png_to_func(png_to_stream, &out, cv.w, cv.h, 3, rgb.data(), cv.w * 3) != 0;
                    out.close();
                    ok = ok && out.good();
                }
            }
            {
                std::lock_guard lock{share.mutex};
                share.file = file;
                share.text = share_text(in);
                share.ok = ok;
            }
            fprintf(stderr, "[champion] share card %s: %s\n", ok ? file.string().c_str() : "NOT made", share_text(in).c_str());
            share.state = 3;
        }).detach();
    }

    // Main thread: the card is ready.
    void share_finish() {
        std::filesystem::path file;
        std::string text;
        bool ok;
        {
            std::lock_guard lock{share.mutex};
            file = share.file;
            text = share.text;
            ok = share.ok;
        }
        share.state = 0;
        if (!ok) {
            blitz::post_status("Couldn't make the image");
            return;
        }
        blitz::media_changed();
#if defined(BLITZ_HAS_SHARE_SHEET)
        blitz::share_image(file, text);
#else
        SDL_SetClipboardText(text.c_str());
        blitz::post_status("Image saved to your Screenshots folder. The post words are copied.");
        if (share.button != nullptr) {
            sc.context.open();
            share.button->set_text("Open Folder");
            sc.context.close();
        }
        share.saved = true;
#endif
    }

    // ---- The dev trigger: made-up results (tools/live.sh: CHAMPION user|cpu|nfl [TEAM]|close|t <ms>|lean on|off) ----
    struct Sample { const char* id; const char* base; const char* name; const char* short_name; const char* abbr; };
    const Sample cfp[] = {
        {"UGA", "WAS", "GEORGIA BULLDOGS", "GEORGIA", "UGA"}, {"UTAH", "ATL", "UTAH UTES", "UTAH", "UTA"},
        {"ND", "TB", "NOTRE DAME FIGHTING IRISH", "NOTRE DAME", "ND"}, {"WAKE", "SEA", "WAKE FOREST DEMON DEACONS", "WAKE FOREST", "WF"},
        {"TEX", "DAL", "TEXAS LONGHORNS", "TEXAS", "TEX"}, {"TENN", "PIT", "TENNESSEE VOLUNTEERS", "TENNESSEE", "TEN"},
        {"MIAM", "KC", "MIAMI HURRICANES", "MIAMI", "MIA"}, {"BYU", "BUF", "BYU COUGARS", "BYU", "BYU"},
        {"IU", "NYG", "INDIANA HOOSIERS", "INDIANA", "IND"}, {"TTU", "ARI", "TEXAS TECH RED RAIDERS", "TEXAS TECH", "TTU"},
        {"IOWA", "GB", "IOWA HAWKEYES", "IOWA", "IOW"}, {"BSU", "DEN", "BOISE STATE BRONCOS", "BOISE STATE", "BSU"},
    };
    const Sample* find(const std::string& id) {
        std::string up = upper(id);
        for (const Sample& s : cfp)
            if (up == s.id) return &s;
        return nullptr;
    }

    PlayoffChampionInfo sample(const std::string& kind, const std::string& arg) {
        PlayoffChampionInfo in;
        in.title = "CFP 2026 CHALLENGE";
        auto fill_team = [&](const Sample* s) {
            in.team_id = s->id; in.art_base = s->base; in.name = s->name; in.short_name = s->short_name; in.abbr = s->abbr;
        };
        if (kind == "nfl") {
            in.title = "NFL PLAYOFFS";
            in.crown_prefix = "SUPER BOWL";
            in.team_id = in.art_base = in.abbr = arg.empty() ? "KC" : upper(arg);
            in.name = "KANSAS CITY CHIEFS"; in.short_name = "KANSAS CITY";
            if (arg.size() >= 2 && upper(arg) != "KC") { in.name = upper(arg) + " (SAMPLE)"; in.short_name = upper(arg); }
            in.path = {{"WILD CARD", "", 0, 0, true}, {"DIVISIONAL", "BUF", 27, 24, false}, {"AFC CHAMPIONSHIP", "BAL", 24, 20, false}, {"SUPER BOWL", "PHI", 31, 28, false}};
            in.user_is_champion = true;
            in.user_team_name = in.short_name;
        }
        else if (kind == "cpu") {
            fill_team(find(arg.empty() ? "UGA" : arg) ? find(arg.empty() ? "UGA" : arg) : &cfp[0]);
            bool uga = in.team_id == "UGA";
            in.path = {{"FIRST ROUND", "", 0, 0, true},
                       {"QUARTERFINALS", uga ? "TTU" : "UGA", 28, 17, false},
                       {"SEMIFINALS", "TEX", 24, 21, false},
                       {"CHAMPIONSHIP", uga ? "ND" : "UTA", 34, 27, false}};
            in.user_team_name = "TEXAS";
            in.user_out_round = "SEMIFINALS";
        }
        else {
            fill_team(find(arg.empty() ? "IU" : arg) ? find(arg.empty() ? "IU" : arg) : &cfp[8]);
            in.path = {{"FIRST ROUND", "BYU", 31, 17, false},
                       {"QUARTERFINALS", "UGA", 24, 21, false},
                       {"SEMIFINALS", "TEX", 38, 35, false},
                       {"CHAMPIONSHIP", "MIA", 27, 20, false}};
            in.user_is_champion = true;
            in.user_team_name = in.short_name;
        }
        in.on_view_bracket = [] { fprintf(stderr, "[champion] (sample) view bracket\n"); };
        in.on_continue = [] { fprintf(stderr, "[champion] (sample) continue\n"); };
        return in;
    }
}

namespace blitz {
    void show_playoff_champion(const PlayoffChampionInfo& info) {
        std::lock_guard lock{pending_mutex};
        pending = info;
    }

    bool playoff_champion_shown() { return sc.up.load(); }

    void playoff_champion_update() {
        {
            std::lock_guard lock{pending_mutex};
            if (close_requested) {
                close_requested = false;
                pending.reset();
                if (sc.shown) sc.action = close_action;
                close_action = 1;
            }
            if (pending) {
                PlayoffChampionInfo info = std::move(*pending);
                pending.reset();
                open_screen(info);
            }
        }
        if (!sc.shown) return;
        if (sc.action != 0) {
            int what = sc.action;
            sc.action = 0;
            close_screen(what);
            return;
        }
        if (share.state.load() == 1) share_start();
        else if (share.state.load() == 3) share_finish();
        float ms = sc.freeze_ms >= 0.0f ? sc.freeze_ms : now_ms_since(sc.opened);
        const bool entrance = ms < 2400.0f;
        float& last = entrance ? sc.last_entrance_ms : sc.last_loop_ms;
        if (sc.freeze_ms < 0.0f && !entrance && ms - last < 33.0f) return;  // the loop: 30 times a second
        if (sc.freeze_ms >= 0.0f && last == sc.freeze_ms) return;
        last = ms;
        sc.context.open();
        animate(ms);
        sc.context.close();
    }

    // CHAMPION user|cpu|nfl [TEAM]   show it with made-up results (user: Indiana wins; cpu: Georgia wins, Texas out)
    // CHAMPION t <ms>                draw the moment <ms> into the animation and hold it (-1: run again)
    // CHAMPION lean on|off           the few-pieces look
    // CHAMPION share                the Share / Save Image button
    // CHAMPION close / continue      Continue; CHAMPION bracket: View Bracket
    void playoff_champion_live(const std::string& args) {
        std::istringstream ss(args);
        std::string cmd, arg;
        ss >> cmd >> arg;
        for (char& c : cmd) c = (char)std::tolower((unsigned char)c);
        if (cmd == "t") {
            sc.freeze_ms = arg.empty() ? -1.0f : (float)atof(arg.c_str());
            if (sc.freeze_ms < 0.0f) sc.freeze_ms = -1.0f;
            sc.last_entrance_ms = sc.last_loop_ms = -1000;
            sc.settled = false;
            fprintf(stderr, "[champion] time %s\n", sc.freeze_ms < 0.0f ? "runs" : arg.c_str());
        }
        else if (cmd == "lean") {
            sc.lean_override = arg == "on" ? 1 : arg == "off" ? 0 : -1;
        }
        else if (cmd == "share") {  // the Share / Save Image button's press
            share_pressed();
        }
        else if (cmd == "close" || cmd == "continue" || cmd == "bracket") {  // as Continue / View Bracket
            std::lock_guard lock{pending_mutex};
            close_requested = true;
            close_action = cmd == "bracket" ? 2 : 1;
        }
        else if (cmd == "user" || cmd == "cpu" || cmd == "nfl") {
            std::string extra;
            ss >> extra;
            show_playoff_champion(sample(cmd, arg));
        }
        else fprintf(stderr, "[champion] CHAMPION user|cpu|nfl [TEAM] | t <ms> | lean on|off | share | close|continue | bracket\n");
    }
}
