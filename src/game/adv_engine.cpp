// Advanced mode's season engine, Stage B (docs/ADVANCED_SEASON.md): the content pack's league (8
// divisions of 4, an 18-week schedule), NFL tiebreakers and the 7-team playoff bracket, run by host
// code in place of the game's season functions. The game's own screens, sim and match code stay;
// hooks (tools/teamplus.py ADVANCED) replace these ovl_b functions when blitz_adv is set:
//   802FBBE4 week driver      plays or simulates a week, records it, seeds, runs the playoffs
//   802FDEF4 week builder     a week's games in the game's 18 x 6-byte format (screens read it)
//   802FEA74 division standings, in the game's 0x28-byte entry format (standings screen)
// and the season rating screen (80300BA4) is computed here before its display functions are called.
//
// Season record layout in Advanced (the game copies the whole 0x774 bytes in and out of saves):
//   +0 user team, +1 week (0-17 regular, 18 wild card, 19 divisional, 20 conference, 21 Super Bowl,
//   22 season over), +4 stats f32[31][7] (team 31's at +0x704), +0x368 season highs (written, never
//   shown), +0x37F results [22 weeks][16 games] {home score, away score} (0xFF = not played),
//   +0x758 seeds [2 conferences][7].
// The schedule itself comes from the pack, so a season must be loaded with the same pack (saves are
// kept per pack).
#if BLITZ_MODERN
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include "recomp.h"
#if BLITZ_MODERN
#include "team_store.h"
#endif
#include "blitz_hooks.h"
#include "blitz_savestate.h"
#include "adv_league.h"
#include "adv_playoffs.h"
#include "league_rules.h"
#include "playoff.h"
#include "playoff_champion.h"
#ifdef BLITZ_SAVESTATES
#include "ss_runtime.h"
extern "C" ss_stack* ss_current_stack(void);                       // ss_runtime.c
extern "C" uint32_t blitz_ss_site(uint32_t fn, uint32_t call_vram);  // savestate.cpp
#endif
#include "season_data.h"

extern "C" {
    int32_t blitz_v32_count();  // engine32.cpp: the teams in the list (a league pak's fewer)
    void ovl_b_func_802FD094(uint8_t* rdram, recomp_context* ctx);  // play or simulate one game
    void ovl_b_func_802FBAAC(uint8_t* rdram, recomp_context* ctx);  // CPU skill (adv_season.cpp when Advanced)
    void ovl_b_func_80300FA0(uint8_t* rdram, recomp_context* ctx);  // rating formula
    void ovl_b_func_80300858(uint8_t* rdram, recomp_context* ctx);  // rating screen
    void ovl_b_func_8030052C(uint8_t* rdram, recomp_context* ctx);  // rating screen, 90+
    void ovl_b_func_803003AC(uint8_t* rdram, recomp_context* ctx);  // message 0: bye week
    void ovl_b_func_8030040C(uint8_t* rdram, recomp_context* ctx);  // 1: missed the playoffs
    void ovl_b_func_8030046C(uint8_t* rdram, recomp_context* ctx);  // 2: won the division
    void ovl_b_func_8030048C(uint8_t* rdram, recomp_context* ctx);  // 3: advances to the second round
    void ovl_b_func_803004AC(uint8_t* rdram, recomp_context* ctx);  // 4: wild card
    void ovl_b_func_803004CC(uint8_t* rdram, recomp_context* ctx);  // 5: conference finals
    void ovl_b_func_803004EC(uint8_t* rdram, recomp_context* ctx);  // 6: Super Bowl bound
    void ovl_b_func_8030042C(uint8_t* rdram, recomp_context* ctx);  // 7: eliminated
    void ovl_b_func_8030044C(uint8_t* rdram, recomp_context* ctx);  // 8: lost the Super Bowl
    void ovl_b_func_803003DC(uint8_t* rdram, recomp_context* ctx);  // 9: first-round bye
    void ovl_b_func_8030050C(uint8_t* rdram, recomp_context* ctx);  // 10: Super Bowl challenge
    void func_8025A26C(uint8_t* rdram, recomp_context* ctx);        // options bank for the mode
    void func_8025F098(uint8_t* rdram, recomp_context* ctx);        // option word
    void func_8027BF50(uint8_t* rdram, recomp_context* ctx);        // music (rating screen)
    void func_8027BF6C(uint8_t* rdram, recomp_context* ctx);
    void func_80005718(uint8_t* rdram, recomp_context* ctx);
    void func_8027BCF4(uint8_t* rdram, recomp_context* ctx);
}

namespace blitz {
    void post_notice(const std::string& msg);                       // notices.cpp
    std::vector<std::string> team_franchises();               // content_pack_tp.cpp
    uint64_t adv_season_seed();                                       // adv_season.cpp
    bool playoffs_only_mode();                                        // adv_mode.cpp: a league pak's playoff as the season
    bool original_game();                                             // adv_mode.cpp
    int league_team_index(const std::string& id);                     // content_pack_tp.cpp
    std::string active_pack_id();
    std::vector<std::string> league_team_ids();                       // content_pack_tp.cpp
    uint64_t adv_current_season_id();                                 // adv_save.cpp: 0 until a season is started or loaded
    std::string adv_pak_playoffs_field(adv::PlayoffField& out);       // below
    void adv_playoffs_season_over(const adv::SeasonEnd& e, const std::vector<std::string>& ids,
                                  const std::vector<std::string>& names);  // below
    std::string league_title(const std::string& id);                  // season_settings.cpp: the pak's title
    void playoff_request_screen();                                    // playoff.cpp: the bracket view
    bool ot_playoff_college();                                        // house_rules.cpp: playoff games play college overtime
}

namespace {
    using namespace adv;

    constexpr uint32_t rec = 0x802EF6F0, rec_team = rec, rec_week = rec + 1;
    constexpr uint32_t rec_stats = rec + 4, rec_stats31 = rec + 0x704;
    constexpr uint32_t rec_highs = rec + 0x368, rec_high_teams = rec + 0x376;
    constexpr uint32_t rec_results = rec + 0x37F, rec_seeds = rec + 0x758;
    constexpr int season_over = total_weeks;

    constexpr uint32_t sim_slot = 0x802EA1D0;      // two 0x48-byte team blocks: home, away
    constexpr uint32_t abort_flag = 0x8028BFC4;   // the user's match ended abnormally
    constexpr uint32_t pad_store = 0x8028BFD4;    // the driver's argument, read by the match code
    constexpr uint32_t sim_week = 0x8028BFD8;     // "simulate week": no match, no messages

    // Text for the screens, in RDRAM the game never uses (0x80400000.., docs/ADVANCED_SEASON.md §2).
    constexpr uint32_t mirror = 0x80400100;
    constexpr uint32_t mirror_div_names = mirror;              // 8 pointers
    constexpr uint32_t mirror_week_names = mirror + 0x40;      // 22 pointers
    constexpr uint32_t mirror_strings = mirror + 0x100;

    League league;
    bool league_ok = false;

    // Playoffs only (adv_playoffs.h, docs/PLAYOFF_MODE.md 2.9): a league pak's bracket is the season. The field is the
    // pak's, the record's weeks are its rounds (the final in week 21).
    bool po = false;
    adv::PlayoffField field;
    std::mutex field_mutex;  // the field is set on the game thread (ovl_b loads), read by the bracket view (main thread)
    int shown_rows = division_size;  // the standings screen's rows for the division it asked for last

    gpr guest(uint32_t a) { return (gpr)(int32_t)a; }
    uint8_t rd8(uint8_t* rdram, uint32_t a) { return (uint8_t)MEM_B(0, guest(a)); }
    void wr8(uint8_t* rdram, uint32_t a, uint8_t v) { MEM_B(0, guest(a)) = (int8_t)v; }
    void wr16(uint8_t* rdram, uint32_t a, uint16_t v) { MEM_H(0, guest(a)) = (int16_t)v; }
    int32_t rd32(uint8_t* rdram, uint32_t a) { return MEM_W(0, guest(a)); }
    void wr32(uint8_t* rdram, uint32_t a, int32_t v) { MEM_W(0, guest(a)) = v; }
    float rdf(uint8_t* rdram, uint32_t a) {
        int32_t bits = rd32(rdram, a);
        float f;
        std::memcpy(&f, &bits, 4);
        return f;
    }
    void wrf(uint8_t* rdram, uint32_t a, float f) {
        int32_t bits;
        std::memcpy(&bits, &f, 4);
        wr32(rdram, a, bits);
    }

    uint32_t result_addr(int week, int game) { return rec_results + (uint32_t)(week * max_games + game) * 2; }
    uint32_t stats_addr(int team) { return team == 31 ? rec_stats31 : rec_stats + 28u * team; }

    Results read_results(uint8_t* rdram) {
        Results r;
        for (int w = 0; w < total_weeks; w++) {
            for (int g = 0; g < max_games; g++) {
                r.score[w][g].home = rd8(rdram, result_addr(w, g));
                r.score[w][g].away = rd8(rdram, result_addr(w, g) + 1);
            }
        }
        return r;
    }

    std::array<std::array<int, seeds>, conferences> read_seeds(uint8_t* rdram, bool* complete = nullptr) {
        std::array<std::array<int, seeds>, conferences> s{};
        bool ok = true;
        for (int c = 0; c < conferences; c++) {
            for (int i = 0; i < seeds; i++) {
                s[c][i] = rd8(rdram, rec_seeds + c * seeds + i);
                ok = ok && s[c][i] < teams;
            }
        }
        if (complete) *complete = ok;
        return s;
    }

    // The games of a week: the schedule, or the playoff round from the seeds and earlier results.
    std::vector<Game> games_of(uint8_t* rdram, int week, const Results& r) {
        if (po) return adv::field_games(field, r, week);
        if (week < regular_weeks) {
            return week < (int)league.schedule.size() ? league.schedule[week] : std::vector<Game>{};
        }
        bool seeded = false;
        auto s = read_seeds(rdram, &seeded);
        return seeded ? playoff_games(s, r, week) : std::vector<Game>{};
    }

    void write_strings(uint8_t* rdram, const std::vector<std::string>& texts, uint32_t table, uint32_t& at) {
        for (size_t i = 0; i < texts.size(); i++) {
            wr32(rdram, table + 4 * (uint32_t)i, (int32_t)at);
            for (char c : texts[i]) wr8(rdram, at++, (uint8_t)c);
            wr8(rdram, at++, 0);
        }
    }

    // ---- calling the game ----

    void call(uint8_t* rdram, recomp_context* ctx, void (*fn)(uint8_t*, recomp_context*), int32_t a0 = 0) {
        ctx->r4 = a0;
        fn(rdram, ctx);
    }

    int quarter_length(uint8_t* rdram, recomp_context* ctx) {
        func_8025A26C(rdram, ctx);
        ctx->r4 = ctx->r2;
        ctx->r5 = 1;
        func_8025F098(rdram, ctx);
        return (int32_t)ctx->r2 >> 16;
    }

    // Save states in an Advanced Season game (docs/SAVE_STATES.md). The user's match sleeps inside 802FD094, called from
    // here, host code no restored thread can come back through. So play() leaves the vanilla driver's own call site's
    // entry for that call (802FBBE4 -> 802FD094 at 802FBD80) on the shadow stack: the chain reads as unbroken, and on a
    // restore the generated 802FBBE4 hands it to blitz_adv_week_driver (resumable.py keeps the hook ahead of its resume
    // switch), which resumes the match and finishes the week from adv_live, kept with the state.
    struct AdvLive { int32_t week = -1, game = -1, qlen = 0, pad = 0; } adv_live;
    [[maybe_unused]] const bool adv_live_registered = blitz::savestate_register_pod("adv_live", &adv_live);
    constexpr uint32_t week_driver = 0x802FBBE4, match_call = 0x802FBD80;

    // Play (the user's game) or simulate one game into sim slot 0; home is the game's team A.
    void play(uint8_t* rdram, recomp_context* ctx, const Game& g, int qlen) {
        gpr sp = ctx->r29;
        ctx->r29 = sp - 0x20;
        wr32(rdram, (uint32_t)ctx->r29 + 0x10, (int32_t)blitz::teamdata::live::cpu_skill(rdram, g.home));
        wr32(rdram, (uint32_t)ctx->r29 + 0x14, (int32_t)blitz::teamdata::live::cpu_skill(rdram, g.away));
        ctx->r4 = g.home;
        ctx->r5 = g.away;
        ctx->r6 = (int32_t)sim_slot;
        ctx->r7 = qlen;
#ifdef BLITZ_SAVESTATES
        static const uint32_t site = blitz_ss_site(week_driver, match_call);
        if (site) ss_push(ss_current_stack(), site, 0);
#endif
        ovl_b_func_802FD094(rdram, ctx);
#ifdef BLITZ_SAVESTATES
        if (site) ss_pop(ss_current_stack());
#endif
        ctx->r29 = sp;
    }

    // Store sim slot 0 as the result of (week, game); during the regular season also the teams'
    // running per-game stat averages and the season highs, as the game does (ovl_b 802FE29C).
    void record(uint8_t* rdram, int week, int game, const Game& g) {
        auto clamp = [](int32_t s) { return (uint8_t)(s < 0 ? 0 : s > 254 ? 254 : s); };
        // Test switch BLITZ_ADV_USER_WINS=1: the user's team wins its simulated games (scores swapped,
        // a tie broken by a field goal), to reach late playoff rounds and the Super Bowl quickly.
        // BLITZ_ADV_USER_WINS=0: it loses them instead (elimination, a CPU champion). With BLITZ_ADV_AUTOSIM=1 a PLAY'd
        // game counts too, so the messages and the rating / payoff pages come up with a known result.
        static const char* const user_wins_env = getenv("BLITZ_ADV_USER_WINS");
        static const bool user_wins = user_wins_env != nullptr;
        static const bool user_loses = user_wins && std::strcmp(user_wins_env, "0") == 0;
        if (user_wins && (rd32(rdram, sim_week) != 0 || blitz_adv_autosim())) {  // AUTOSIM's PLAY too (messages shown)
            int user = rd8(rdram, rec_team);
            if (g.home == user || g.away == user) {
                int32_t h = rd32(rdram, sim_slot + 0x1C), a = rd32(rdram, sim_slot + 0x48 + 0x1C);
                int32_t mine = g.home == user ? h : a, theirs = g.home == user ? a : h;
                // The side that should win: the higher score (a tie gets a field goal); the other keeps the lower.
                if (user_loses ? mine >= theirs : mine <= theirs) {
                    int32_t hi = std::max(mine, theirs) + (mine == theirs ? 3 : 0), lo = std::min(mine, theirs);
                    wr32(rdram, sim_slot + (g.home == user ? 0x1C : 0x48 + 0x1C), user_loses ? lo : hi);
                    wr32(rdram, sim_slot + (g.home == user ? 0x48 + 0x1C : 0x1C), user_loses ? hi : lo);
                }
            }
        }
        uint8_t home_pts = clamp(rd32(rdram, sim_slot + 0x1C)), away_pts = clamp(rd32(rdram, sim_slot + 0x48 + 0x1C));
        if (po && home_pts == away_pts) {
            // A bracket game always has a winner. A played one can't end tied (the game plays overtimes until someone
            // leads, house_rules.cpp); a simulated one plays the league's overtime here.
            int user = rd8(rdram, rec_team);
            bool played = (g.home == user || g.away == user) && !blitz_adv_autosim();
            uint8_t h = home_pts, a = away_pts;
            if (!played) {
                static std::mt19937 rng{std::random_device{}()};
                bool college = blitz::ot_playoff_college();
                std::string how = adv::overtime_sim(home_pts, away_pts, blitz::teamdata::live::cpu_skill(rdram, g.home),
                                                    blitz::teamdata::live::cpu_skill(rdram, g.away), college,
                                                    [](int n) { return std::uniform_int_distribution<int>(0, n - 1)(rng); });
                fprintf(stderr, "[adv] week %d game %d simulated tied %d-%d: %s overtime %s -> %d-%d\n", week, game, h, a,
                        college ? "college" : "Blitz", how.c_str(), home_pts, away_pts);
            }
            if (home_pts == away_pts) {
                adv::score_tie_break(home_pts, away_pts);  // the last resort: never expected
                fprintf(stderr, "[adv] WARNING: week %d game %d (%s) ended tied %d-%d; last resort: recorded %d-%d\n", week, game,
                        played ? "played" : "simulated", h, a, home_pts, away_pts);
            }
        }
        wr8(rdram, result_addr(week, game), home_pts);
        wr8(rdram, result_addr(week, game) + 1, away_pts);
        if (week >= regular_weeks && !po) return;
        Results r = read_results(rdram);
        for (int side = 0; side < 2; side++) {
            int team = side == 0 ? g.home : g.away;
            uint32_t block = sim_slot + 0x48 * side;
            int n = 0;
            if (po) {  // Playoffs only: the leaders count the bracket's games
                for (int w = field.first_week; w < total_weeks; w++) {
                    std::vector<Game> games = adv::field_games(field, r, w);
                    for (size_t k = 0; k < games.size(); k++)
                        if ((games[k].home == team || games[k].away == team) && r.score[w][k].played()) n++;
                }
            }
            for (int w = 0; !po && w < regular_weeks && w < (int)league.schedule.size(); w++) {
                for (size_t k = 0; k < league.schedule[w].size(); k++) {
                    const Game& o = league.schedule[w][k];
                    if ((o.home == team || o.away == team) && r.score[w][k].played()) n++;
                }
            }
            if (n == 0) continue;
            uint32_t st = stats_addr(team);
            float games_before = (float)(n - 1);
            for (int k = 0; k < 7; k++) {
                float product = rdf(rdram, st + 4 * k) * games_before;
                float sum = product + (float)rd32(rdram, block + 0x2C + 4 * k);
                float value = sum;
                if (0.0f < sum) value = sum / (float)n;
                wrf(rdram, st + 4 * k, value);
            }
            for (int k = 0; k < 7; k++) {
                int32_t x = rd32(rdram, block + 0x2C + 4 * k);
                uint16_t best = (uint16_t)((rd8(rdram, rec_highs + 2 * k) << 8) | rd8(rdram, rec_highs + 2 * k + 1));
                if ((int32_t)best < x) {
                    wr8(rdram, rec_highs + 2 * k, (uint8_t)(x >> 8));
                    wr8(rdram, rec_highs + 2 * k + 1, (uint8_t)x);
                    wr8(rdram, rec_high_teams + k, (uint8_t)team);
                }
            }
        }
    }

    void seed_playoffs(uint8_t* rdram) {
        Results r = read_results(rdram);
        for (int c = 0; c < conferences; c++) {
            auto s = conference_seeds(league, r, c);
            for (int i = 0; i < seeds; i++) wr8(rdram, rec_seeds + c * seeds + i, (uint8_t)s[i]);
        }
    }

    int seed_of_user(uint8_t* rdram) {
        int user = rd8(rdram, rec_team);
        auto s = read_seeds(rdram);
        for (int c = 0; c < conferences; c++) {
            for (int i = 0; i < seeds; i++) if (s[c][i] == user) return i + 1;
        }
        return 0;
    }

    // The Super Bowl winner's season rating (ovl_b 80300BA4): losses, average winning margin and
    // points allowed per week, completion percentage. The game weights points allowed by its
    // quarter length; it recovered that from a fixed-margin CPU game each week, Advanced knows it.
    void season_rating(uint8_t* rdram, recomp_context* ctx, int qlen) {
        int user = rd8(rdram, rec_team), losses = 0, margin = 0, allowed = 0, played = 0;
        Results r = read_results(rdram);
        for (int w = 0; w < total_weeks; w++) {
            std::vector<Game> games = games_of(rdram, w, r);
            for (size_t g = 0; g < games.size(); g++) {
                const Score& s = r.score[w][g];
                if (!s.played() || (games[g].home != user && games[g].away != user)) continue;
                int own = games[g].home == user ? s.home : s.away, opp = games[g].home == user ? s.away : s.home;
                float weighted = (float)opp / ((float)qlen * 0.5f);
                allowed = (int)((float)allowed + weighted);
                played++;
                if (own < opp) losses++;
                else margin += own - opp;
            }
        }
        float attempts = rdf(rdram, stats_addr(user) + 12), completions = rdf(rdram, stats_addr(user) + 8);
        int pct = attempts == 0.0f ? 0 : (int)((completions / attempts) * 100.0f);
        // The game averages over the season's weeks; Playoffs only over the bracket games played (a 4-round run isn't 22).
        int per = po ? std::max(1, played) : total_weeks;
        ctx->r4 = losses;
        ctx->r5 = margin / per;
        ctx->r6 = allowed / per;
        ctx->r7 = pct;
        ovl_b_func_80300FA0(rdram, ctx);
        int32_t rating = (int32_t)ctx->r2;
        call(rdram, ctx, func_8027BF50, (int32_t)0x80339FD8);
        gpr sp = ctx->r29;
        ctx->r29 = sp - 0x20;
        wr32(rdram, (uint32_t)ctx->r29 + 0x10, 0x8000);
        ctx->r4 = (int32_t)0x80339FD8;
        ctx->r5 = 0;
        ctx->r6 = 0xFF;
        ctx->r7 = 0x7F;
        func_8027BF6C(rdram, ctx);
        ctx->r29 = sp;
        call(rdram, ctx, rating < 900 ? ovl_b_func_80300858 : ovl_b_func_8030052C, rating);
        call(rdram, ctx, func_80005718);
        call(rdram, ctx, func_8027BCF4, (int32_t)0x80339FD8);
    }

    bool messages(uint8_t* rdram) { return rd32(rdram, sim_week) == 0; }

    // One week. `nested` weeks are the rest of the playoffs, simulated after the user is out: no
    // messages and no week++ (the caller sets the week).
    // Returns false when the user's match was aborted.
    // `resumed`: the rest of a week whose user game a save state just finished (blitz_adv_week_driver): the week's CPU
    // skills and RNG seed are already in the restored RDRAM, its quarter length in adv_live, its Super Bowl intro shown.
    bool run_week(uint8_t* rdram, recomp_context* ctx, int32_t pad, bool nested, bool resumed = false) {
        int week = rd8(rdram, rec_week);
        if (week >= season_over) return true;
        int qlen;
        if (resumed) qlen = adv_live.qlen;
        else {
            call(rdram, ctx, ovl_b_func_802FBAAC);  // CPU skill for the week (host version)
            qlen = quarter_length(rdram, ctx);
        }
        if (!nested) adv_live = AdvLive{week, -1, qlen, pad};
        int user = rd8(rdram, rec_team);
        bool show = messages(rdram) && !nested;
        Results r = read_results(rdram);
        std::vector<Game> games = games_of(rdram, week, r);
        bool user_plays = false;
        for (const Game& g : games) user_plays = user_plays || g.home == user || g.away == user;

        if (week == super_bowl && user_plays && show && !resumed) call(rdram, ctx, ovl_b_func_8030050C, pad);
        for (size_t i = 0; i < games.size(); i++) {
            if (r.score[week][i].played()) continue;  // already recorded (a week resumed after an abort)
            if (!nested) adv_live.game = (int32_t)i;
            play(rdram, ctx, games[i], qlen);
            record(rdram, week, (int)i, games[i]);
            if (rd32(rdram, abort_flag) != 0) return false;
        }
        r = read_results(rdram);

        auto finish_playoffs = [&](int from) {
            for (int w = from; w < total_weeks; w++) {
                wr8(rdram, rec_week, (uint8_t)w);
                if (!run_week(rdram, ctx, pad, true)) return false;
            }
            wr8(rdram, rec_week, (uint8_t)season_over);
            return true;
        };

        if (week < regular_weeks) {
            if (!user_plays && show) call(rdram, ctx, ovl_b_func_803003AC, pad);
            if (week == regular_weeks - 1) {
                seed_playoffs(rdram);
                int seed = seed_of_user(rdram);
                if (seed >= 1 && seed <= 4 && show) call(rdram, ctx, ovl_b_func_8030046C, pad);
                if (seed >= 5 && show) call(rdram, ctx, ovl_b_func_803004AC, pad);
                if (seed == 0) {
                    if (show) call(rdram, ctx, ovl_b_func_8030040C, pad);
                    return finish_playoffs(wildcard);
                }
            }
        }
        else if (!nested) {
            bool won = false;
            for (size_t i = 0; i < games.size(); i++) {
                if (games[i].home == user || games[i].away == user) won = winner(games[i], r.score[week][i]) == user;
            }
            if (week == super_bowl) {
                if (user_plays && show) {
                    if (won) season_rating(rdram, ctx, qlen);
                    else call(rdram, ctx, ovl_b_func_8030044C, pad);
                }
            }
            else if (!user_plays) {
                if (week == wildcard && show) call(rdram, ctx, ovl_b_func_803003DC, pad);  // the top seed rests
            }
            else if (won) {
                if (show) call(rdram, ctx, week == wildcard ? ovl_b_func_8030048C : week == divisional ? ovl_b_func_803004CC : ovl_b_func_803004EC, pad);
            }
            else {
                if (show) call(rdram, ctx, ovl_b_func_8030042C, pad);
                return finish_playoffs(week + 1);
            }
        }
        if (nested) return true;
        if (rd32(rdram, abort_flag) == 1) return false;
        wr8(rdram, rec_week, (uint8_t)(week + 1));
        return true;
    }

    // ---- Playoffs only (docs/PLAYOFF_MODE.md 2.9) ----
    // The season's words for a bracket, in RDRAM the game never uses (0x80406000-0x80408000): the messages' titles and
    // lines (0x200 a message), the champion's rating lines, the VS banner's and the headers' round names. The game's
    // tables are repointed after every ovl_b load (they're ovl_b data), so the NFL's words come back with no pak.
    constexpr uint32_t po_text = 0x80406000, po_rating = po_text + 0x1600, po_names = po_text + 0x1A00;
    constexpr uint32_t po_banner = po_text + 0x1E00, po_header = po_text + 0x1E80, po_slot = po_text + 0x1F00;
    constexpr uint32_t po_label = po_text + 0x1F80;
    constexpr uint32_t msg_titles = 0x8032EA10, msg_lines = 0x8032EA3C, rate_high = 0x8032EB28, rate_low = 0x8032EB78;

    void put_text(uint8_t* rdram, uint32_t& at, uint32_t word, const std::string& t) {
        wr32(rdram, word, (int32_t)at);
        for (char c : t) wr8(rdram, at++, (uint8_t)c);
        wr8(rdram, at++, 0);
    }
    std::string read_text(uint8_t* rdram, uint32_t a, size_t most = 200) {
        std::string t;
        for (size_t i = 0; i < most; i++) {
            char c = (char)rd8(rdram, a + (uint32_t)i);
            if (c == 0) break;
            t += c;
        }
        return t;
    }

    // Lines of at most `width` characters, at most `most` of them (the game's message boxes; as export_rom.cpp's).
    std::vector<std::string> wrap(const std::string& text, size_t width, size_t most) {
        std::vector<std::string> out;
        std::string line, word;
        auto flush = [&] {
            if (word.empty()) return;
            if (!line.empty() && line.size() + 1 + word.size() > width) { out.push_back(line); line.clear(); }
            line += (line.empty() ? "" : " ") + word;
            word.clear();
        };
        for (char c : text) { if (c == ' ') flush(); else word += c; }
        flush();
        if (!line.empty()) out.push_back(line);
        if (out.size() > most) out.resize(most);
        return out;
    }

    void po_message(uint8_t* rdram, int m, const std::string& title, const std::string& text) {
        uint32_t at = po_text + 0x200 * (uint32_t)m;
        put_text(rdram, at, msg_titles + 4 * (uint32_t)m, title);
        std::vector<std::string> l = wrap(text, 34, 5);
        for (int k = 0; k < 5; k++) {
            uint32_t word = msg_lines + 4 * (uint32_t)(m * 5 + k);
            if (k < (int)l.size()) put_text(rdram, at, word, l[(size_t)k]);
            else wr32(rdram, word, 0);
        }
    }

    std::string po_name(int week) { return adv::field_week_name(field, week); }
    const int final_week = total_weeks - 1;

    // Message 3 ("advances"), retitled for the round the user goes on to.
    void po_advance_message(uint8_t* rdram, int next_week) {
        const std::string next = po_name(next_week), fin = po_name(final_week);
        po_message(rdram, 3, next, "Great Victory!  Your team advances to the " + next + ".  The competition gets tougher "
                                   "the closer you get to the " + fin + ".  Good Luck!");
    }

    // Every message and rating line a bracket season shows (the cart's words, export_rom.cpp install_playoff_words).
    void po_words(uint8_t* rdram) {
        const std::string fin = po_name(final_week);
        const std::string semis = po_name(final_week - 1);
        const std::string after_bye = po_name(std::min(field.first_week + 1, final_week));
        po_message(rdram, 1, "Not In The Field", "Sorry, your team is not in the playoff field.  The other teams play "
                                                 "it out; see who wins on the bracket.");
        po_advance_message(rdram, std::min(field.first_week + 1, final_week));
        po_message(rdram, 5, semis, "Congratulations!  Your team is going to the " + semis + "!  Only four teams are "
                                    "still alive in their quest for the title.  Be prepared!");
        po_message(rdram, 6, fin, "Congratulations!  Your team is headed for the " + fin + "!  Do you have what it takes "
                                  "to bring home the trophy?  Good Luck!");
        po_message(rdram, 7, "Eliminated", "Tough luck.  You have been eliminated from the playoffs.  You need to play "
                                           "better than that to win it all.");
        po_message(rdram, 8, fin.size() <= 13 ? "Lost The " + fin : std::string("So Close"),
                   "Ouch!  You were so close!  You don't have the skills to win the Big Game!  To win the " + fin +
                   ", you had better practice harder.");
        po_message(rdram, 9, "Bye Week", "Because of your high seed, your team has been awarded a bye.  You "
                                         "automatically advance to the " + after_bye + ".");
        po_message(rdram, 10, fin, "You have proven to be a strong player.  However, to win the " + fin + " you need "
                                   "to be one of the best players of all time.  Are you ready for this challenge?");
        uint32_t at = po_rating;
        put_text(rdram, at, rate_high + 4 * 1, "You have won the " + fin + "!");
        const char* const won[] = {"you have won the", nullptr, "withstood the pressure", "of the playoffs. You",
                                   blitz::original_game() ? "are a great NFL Blitz 2000" : "are a great New Blitz 2027", "game player.", nullptr};
        for (int k = 0; k < 7; k++) {
            if (won[k]) put_text(rdram, at, rate_low + 4 * (uint32_t)(k + 1), won[k]);
            else wr32(rdram, rate_low + 4 * (uint32_t)(k + 1), 0);
        }
        put_text(rdram, at, rate_low + 4 * 2, fin + "! You");
        put_text(rdram, at, rate_low + 4 * 8, "However, your playoff");
        put_text(rdram, at, rate_low + 4 * 17, "a playoff rating of 90.0");
    }

    // The bracket is decided (the final played, whoever won it): once per season, the summary to the champion screen's
    // place (blitz::adv_playoffs_season_over below).
    void po_season_over(uint8_t* rdram);
    uint64_t po_end_shown_for = 0;  // the season id whose end the champion screen showed (once per end; reset when a bracket week is played again)

    // A bracket week: every game of the round, then the user's message (advanced, bye, out, the final's).
    bool run_week_po(uint8_t* rdram, recomp_context* ctx, int32_t pad, bool nested, bool resumed = false) {
        int week = rd8(rdram, rec_week);
        if (week >= season_over) return true;
        if (!nested) po_end_shown_for = 0;  // a week of the bracket still to play: its end, when it comes, is a new one (a save state loaded from before the final replays it)
        if (week < field.first_week) {  // a season started before the round's week was set (or an old save)
            week = field.first_week;
            wr8(rdram, rec_week, (uint8_t)week);
        }
        int qlen;
        if (resumed) qlen = adv_live.qlen;
        else {
            call(rdram, ctx, ovl_b_func_802FBAAC);
            qlen = quarter_length(rdram, ctx);
        }
        if (!nested) adv_live = AdvLive{week, -1, qlen, pad};
        int user = rd8(rdram, rec_team);
        bool show = messages(rdram) && !nested;
        Results r = read_results(rdram);
        std::vector<Game> games = games_of(rdram, week, r);
        bool user_plays = false;
        for (const Game& g : games) user_plays = user_plays || g.home == user || g.away == user;

        if (week == final_week && user_plays && show && !resumed) call(rdram, ctx, ovl_b_func_8030050C, pad);
        for (size_t i = 0; i < games.size(); i++) {
            if (games[i].home < 0 || games[i].away < 0 || r.score[week][i].played()) continue;
            if (!nested) adv_live.game = (int32_t)i;
            play(rdram, ctx, games[i], qlen);
            record(rdram, week, (int)i, games[i]);
            if (rd32(rdram, abort_flag) != 0) return false;
        }
        r = read_results(rdram);

        auto finish_playoffs = [&](int from) {
            for (int w = from; w < total_weeks; w++) {
                wr8(rdram, rec_week, (uint8_t)w);
                if (!run_week_po(rdram, ctx, pad, true)) return false;
            }
            wr8(rdram, rec_week, (uint8_t)season_over);
            po_season_over(rdram);
            return true;
        };
        if (nested) return true;

        if (!field.in_field(user)) {
            if (week == field.first_week && show) call(rdram, ctx, ovl_b_func_8030040C, pad);
            return finish_playoffs(week + 1);
        }
        if (!user_plays) {
            if (adv::field_eliminated(field, r, user)) return finish_playoffs(week + 1);
            if (week == field.first_week && show) call(rdram, ctx, ovl_b_func_803003DC, pad);  // a top seed rests
        }
        else {
            bool won = false;
            for (size_t i = 0; i < games.size(); i++)
                if (games[i].home == user || games[i].away == user) won = winner(games[i], r.score[week][i]) == user;
            if (week == final_week) {
                if (show) {
                    if (won) season_rating(rdram, ctx, qlen);
                    else call(rdram, ctx, ovl_b_func_8030044C, pad);
                }
                po_season_over(rdram);
            }
            else if (won) {
                int next = week + 1;
                if (show) {
                    if (next == final_week) call(rdram, ctx, ovl_b_func_803004EC, pad);
                    else if (next == final_week - 1 && field.rounds() >= 3) call(rdram, ctx, ovl_b_func_803004CC, pad);
                    else {
                        po_advance_message(rdram, next);
                        call(rdram, ctx, ovl_b_func_8030048C, pad);
                    }
                }
            }
            else {
                if (show) call(rdram, ctx, ovl_b_func_8030042C, pad);
                return finish_playoffs(week + 1);
            }
        }
        if (rd32(rdram, abort_flag) == 1) return false;
        wr8(rdram, rec_week, (uint8_t)(week + 1));
        return true;
    }

    void po_season_over(uint8_t* rdram) {
        uint64_t& done_for = po_end_shown_for;
        uint64_t id = blitz::adv_current_season_id();
        if (id != 0 && id == done_for) return;
        adv::SeasonEnd e = adv::season_end(field, read_results(rdram), rd8(rdram, rec_team));
        if (e.champion < 0) return;
        done_for = id;
        std::vector<std::string> ids = blitz::league_team_ids(), names;
        for (size_t t = 0; t < ids.size(); t++) names.push_back(blitz::teamdata::live::list_name(rdram, (int)t));
        blitz::adv_playoffs_season_over(e, ids, names);
    }

    bool run(uint8_t* rdram, recomp_context* ctx, int32_t pad, bool resumed = false) {
        return po ? run_week_po(rdram, ctx, pad, false, resumed) : run_week(rdram, ctx, pad, false, resumed);
    }
}

namespace blitz {
    // FNV-1a over the pack's divisions and schedule (saves record it; adv_save.cpp).
    // Playoffs only: over the field (format, seeds) and the pak's team order, which the record's team indices follow.
    uint64_t adv_schedule_fingerprint() {
        uint64_t h = 1469598103934665603ull;
        auto mix = [&](const std::string& t) {
            for (unsigned char c : t) h = (h ^ c) * 1099511628211ull;
            h = (h ^ 0xFF) * 1099511628211ull;
        };
        if (playoffs_only_mode()) {
            adv::PlayoffField pf;
            if (!adv_pak_playoffs_field(pf).empty()) return 0;
            mix("playoffs");
            mix(pf.fmt.id);
            for (int t : pf.seeds) mix(std::to_string(t));
            mix("|");
            for (const std::string& id : league_team_ids()) mix(id);
            return h;
        }
        const SeasonData* sd = pack_season();
        if (sd == nullptr) return 0;
        for (const auto& d : sd->divisions) for (const auto& f : d) mix(f);
        for (const auto& w : sd->weeks) {
            for (const auto& [away, home] : w) { mix(away); mix(home); }
            mix("|");
        }
        return h;
    }

    // The active league pak's playoff as a season's field ("" and `out` set), or why it can't be one.
    std::string adv_pak_playoffs_field(adv::PlayoffField& out) {
        const LeaguePlayoff* lp = league_playoff();
        if (lp == nullptr) {
            std::string why = league_playoff_problem();
            return why.empty() ? "the pak has no playoff" : why;
        }
        std::optional<playoff::Format> f = playoff::format(lp->format);
        if (!f) return "its playoff format " + lp->format + " isn't known";
        std::vector<int> seeds_of;
        for (const std::string& id : lp->seeds) {
            int t = league_team_index(id);
            if (t < 0 || t >= teams) return "its playoff seeds " + id + ", not one of its first 32 teams";
            seeds_of.push_back(t);
        }
        return adv::make_field(out, playoff::named(*f, lp->rounds, lp->title), seeds_of);
    }
    std::string adv_pak_playoffs_problem() {
        adv::PlayoffField pf;
        return adv_pak_playoffs_field(pf);
    }

    // Playoffs only: the season's field and words (public for playoff.cpp's bracket view and the save code).
    bool adv_playoffs_active() { return po && league_ok; }
    const adv::PlayoffField& adv_playoffs_field() { return field; }
    // The season's bracket as playoff.cpp's bracket view reads it (any thread): the pak's team ids, Your Team the
    // season's; nullopt with no bracket season started or loaded.
    std::optional<playoff::Bracket> adv_playoffs_bracket(uint8_t* rdram) {
        if (!po || !league_ok || rdram == nullptr || adv_current_season_id() == 0) return std::nullopt;
        int user = rd8(rdram, rec_team), week = rd8(rdram, rec_week);
        if (user >= teams || week > season_over) return std::nullopt;
        playoff::Bracket b;
        {
            std::lock_guard lock{field_mutex};
            b = adv::field_bracket(field, read_results(rdram));
        }
        const std::vector<std::string> ids = league_team_ids();
        auto pak_id = [&](std::string& s) {
            if (s.empty()) return;
            int t = std::atoi(s.c_str());
            if (t >= 0 && (size_t)t < ids.size()) s = ids[(size_t)t];
        };
        for (auto& grp : b.seeds) for (auto& t : grp) pak_id(t);
        for (auto& res : b.results) { pak_id(res.high); pak_id(res.low); }
        b.user = (size_t)user < ids.size() ? ids[(size_t)user] : "";
        b.league = active_pack_id();
        return b;
    }

    // THE place a bracket season ends: the final has just been played (the user's game or simulated after the user went
    // out), after the game's own last message or rating screen, on the game thread. Whoever won. The champion screen
    // (branch champion-screen, show_playoff_champion(PlayoffChampionInfo)) is called from here at merge: `e` has the
    // title, the champion and its seed, the final's score and runner-up, the champion's run round by round, Your Team's
    // run, how far it got ("Champion", the round it went out in, "" not in the field) and whether it won; teams are
    // indices into `ids` (the pak's team ids) and `names` (team select's names). Once per season.
    // The champion screen (playoff_champion.cpp) for a bracket season's end: whoever won, the champion's road (byes too),
    // the final's score, and Your Team's run. Continue leaves the season menu as it is (the season is over); View Bracket
    // opens the read-only bracket over it. Any thread (the screen goes up on the next UI tick).
    void show_season_champion(const adv::SeasonEnd& e, const std::vector<std::string>& ids, const std::vector<std::string>& names) {
        auto upper = [](std::string t) {
            for (char& c : t) c = (char)std::toupper((unsigned char)c);
            return t;
        };
        const std::vector<LeagueTeamBrief> briefs = league_team_briefs();
        auto brief = [&](int t) -> const LeagueTeamBrief* {
            return t >= 0 && (size_t)t < briefs.size() ? &briefs[(size_t)t] : nullptr;
        };
        auto id_of = [&](int t) { return t >= 0 && (size_t)t < ids.size() ? ids[(size_t)t] : std::string(); };
        auto short_of = [&](int t) {  // "GEORGIA": the pak's city, else team select's line
            const LeagueTeamBrief* b = brief(t);
            if (b && !b->city.empty()) return upper(b->city);
            return t >= 0 && (size_t)t < names.size() && !names[(size_t)t].empty() ? upper(names[(size_t)t]) : id_of(t);
        };
        auto code_of = [&](int t) {  // the scoreboard code ("WF"), else the pak id
            const LeagueTeamBrief* b = brief(t);
            return b && !b->abbr.empty() ? upper(b->abbr) : id_of(t);
        };
        PlayoffChampionInfo in;
        const std::string pak = active_pack_id();
        std::string pak_title = pak.empty() ? std::string() : league_title(pak);
        in.title = upper(!pak_title.empty() && pak_title != pak ? pak_title : e.title);
        in.team_id = id_of(e.champion);
        in.abbr = code_of(e.champion);
        in.short_name = short_of(e.champion);
        const LeagueTeamBrief* cb = brief(e.champion);
        in.name = cb && !cb->nickname.empty() ? in.short_name + " " + upper(cb->nickname) : in.short_name;
        in.art_base = cb ? cb->base : in.abbr;
        for (const adv::SeasonEnd::Step& st : e.champion_path) {
            PlayoffChampionGame g;
            g.round = upper(st.round_name);
            g.bye = st.bye;
            if (!st.bye) {
                g.opponent = code_of(st.opponent);
                g.score_for = st.score;
                g.score_against = st.opponent_score;
            }
            in.path.push_back(g);
        }
        in.user_is_champion = e.user_won;
        in.user_team_name = e.user >= 0 && e.user_seed > 0 ? short_of(e.user) : std::string();
        in.user_out_round = e.user_won || in.user_team_name.empty() ? std::string() : upper(e.user_reached);
        in.on_continue = [] { fprintf(stderr, "[adv] champion screen: continue (the season menu)\n"); };
        in.on_view_bracket = [] { playoff_request_screen(); };
        fprintf(stderr, "[adv] champion screen: %s (%s), %zu games, your team %s\n", in.name.c_str(), in.art_base.c_str(),
                in.path.size(), in.user_is_champion ? "won" : in.user_out_round.empty() ? "-" : in.user_out_round.c_str());
        show_playoff_champion(in);
    }

    std::mutex season_end_mutex;
    std::optional<adv::SeasonEnd> last_season_end;
    std::vector<std::string> last_season_ids, last_season_names;  // its `ids` and `names`, for the champion screen again
    void adv_playoffs_season_over(const adv::SeasonEnd& e, const std::vector<std::string>& ids, const std::vector<std::string>& names) {
        auto name = [&](int t) { return t >= 0 && (size_t)t < names.size() && !names[(size_t)t].empty() ? names[(size_t)t]
                                      : t >= 0 && (size_t)t < ids.size() ? ids[(size_t)t] : std::string("?"); };
        fprintf(stderr, "[adv] playoffs over: %s champion (%d) %s, %d-%d over (%d) %s; your team %s: %s\n", e.title.c_str(),
                e.champion_seed, name(e.champion).c_str(), e.champion_score, e.runner_up_score, e.runner_up_seed,
                name(e.runner_up).c_str(), name(e.user).c_str(), e.user_won ? "won it" : e.user_reached.empty() ? "not in the field" : e.user_reached.c_str());
        {
            std::lock_guard lock{season_end_mutex};
            last_season_end = e;
            last_season_ids = ids;
            last_season_names = names;
        }
        show_season_champion(e, ids, names);
    }
    // The last season's end, for a screen that shows it later (nullopt before one ends in this run).
    std::optional<adv::SeasonEnd> adv_playoffs_last_season_end() {
        std::lock_guard lock{season_end_mutex};
        return last_season_end;
    }

    // The bracket's View Champion (playoff_screen.cpp): the champion screen of the decided bracket again. The same screen as
    // when the final ended while this run saw it; after a restart, made from the saved bracket (the champion's road, the
    // final's score, Your Team's run). False when the bracket isn't decided.
    bool playoff_show_champion_again() {
        namespace pv = blitz::playoffs;
        const pv::View v = pv::view();
        if (!v.exists || v.champion.empty() || v.rounds.empty() || v.rounds.back().empty()) return false;
        const pv::GameView& fin = v.rounds.back().front();
        if (!fin.played || fin.high_score == fin.low_score) return false;
        const pv::TeamView& champ = fin.high_score > fin.low_score ? fin.high : fin.low;
        {
            std::unique_lock lock{season_end_mutex};
            if (last_season_end && last_season_end->champion >= 0 && (size_t)last_season_end->champion < last_season_ids.size() &&
                last_season_ids[(size_t)last_season_end->champion] == champ.id) {
                const adv::SeasonEnd e = *last_season_end;
                const std::vector<std::string> ids = last_season_ids, names = last_season_names;
                lock.unlock();
                show_season_champion(e, ids, names);
                return true;
            }
        }
        auto upper = [](std::string t) {
            for (char& c : t) c = (char)std::toupper((unsigned char)c);
            return t;
        };
        const std::vector<LeagueTeamBrief> briefs = league_team_briefs();
        auto brief = [&](const std::string& id) -> const LeagueTeamBrief* {
            for (const LeagueTeamBrief& b : briefs)
                if (b.id == id) return &b;
            return nullptr;
        };
        auto short_of = [&](const pv::TeamView& t) {
            const LeagueTeamBrief* b = brief(t.id);
            if (b && !b->city.empty()) return upper(b->city);
            return !t.name.empty() ? upper(t.name) : t.code;
        };
        auto code_of = [&](const pv::TeamView& t) {
            const LeagueTeamBrief* b = brief(t.id);
            return b && !b->abbr.empty() ? upper(b->abbr) : t.code;
        };
        PlayoffChampionInfo in;
        in.title = !v.full_title.empty() ? v.full_title : upper(v.title);
        in.team_id = champ.id;
        in.abbr = code_of(champ);
        in.short_name = short_of(champ);
        const LeagueTeamBrief* cb = brief(champ.id);
        in.name = cb && !cb->nickname.empty() ? in.short_name + " " + upper(cb->nickname) : in.short_name;
        in.art_base = cb ? cb->base : in.abbr;
        std::string user_out;
        for (size_t r = 0; r < v.rounds.size(); r++) {
            const std::string round = r < v.round_names.size() ? upper(v.round_names[r]) : std::string();
            const pv::GameView* mine = nullptr;
            for (const pv::GameView& g : v.rounds[r]) {
                if (g.high.id == champ.id || g.low.id == champ.id) mine = &g;
                const bool user_high = !v.user.empty() && g.high.id == v.user, user_low = !v.user.empty() && g.low.id == v.user;
                if (g.played && user_out.empty() && ((user_high && g.high_score < g.low_score) || (user_low && g.low_score < g.high_score)))
                    user_out = round;
            }
            PlayoffChampionGame g;
            g.round = round;
            if (!mine) g.bye = true;
            else {
                const bool high = mine->high.id == champ.id;
                g.opponent = code_of(high ? mine->low : mine->high);
                g.score_for = high ? mine->high_score : mine->low_score;
                g.score_against = high ? mine->low_score : mine->high_score;
            }
            in.path.push_back(g);
        }
        in.user_is_champion = !v.user.empty() && v.user == champ.id;
        for (const pv::TeamView& t : v.field)
            if (!v.user.empty() && t.id == v.user) in.user_team_name = short_of(t);
        in.user_out_round = in.user_is_champion ? std::string() : user_out;
        in.on_continue = [] { fprintf(stderr, "[adv] champion screen again: continue\n"); };
        in.on_view_bracket = [] { playoff_request_screen(); };
        fprintf(stderr, "[adv] champion screen again (from the bracket): %s, %zu rounds\n", in.name.c_str(), in.path.size());
        show_playoff_champion(in);
        return true;
    }

    std::string adv_playoffs_title() { return po ? field.fmt.title : std::string{}; }
    std::string adv_playoffs_round(int week) { return po ? po_name(week) : std::string{}; }

    // Main's words for a bracket season (after every DMA; cheap once done): the main menu's Season entry reads PLAYOFFS
    // and its help "... play through the whole bracket ..." (as a playoff cart's, export_rom.cpp). Main is loaded once,
    // so the words stay put; they're only written while a league pak's playoff is the season.
    void adv_playoffs_menu_words(uint8_t* rdram) {
        {  // The season menu's PLAY WEEK reads PLAY GAME in a bracket (team, 1.1.0); main's own 12 bytes, put back for the NFL.
            constexpr uint32_t play_week = 0x802ABBF8;
            const bool po_now = playoffs_only_mode();
            const std::string have = read_text(rdram, play_week, 12);
            const char* want = have == "PLAY WEEK" && po_now ? "PLAY GAME" : have == "PLAY GAME" && !po_now ? "PLAY WEEK" : nullptr;
            if (want) for (size_t i = 0; i < 9; i++) wr8(rdram, play_week + (uint32_t)i, (uint8_t)want[i]);
        }
        {  // LOAD / SAVE's lists (main 0x8028BBB0..): their "SEASON " item reads "PLAYOFF " in a bracket. Its 8 bytes have
           // no room for the gap after it, so the lists' three pointers to it move to a copy between PLAYOFFS and
           // blitz_adv_text's words (po_label + 0x10..0x18), and back for the NFL.
            constexpr uint32_t season_item = 0x802ABFF0, playoff_item = po_label + 0x10;
            constexpr uint32_t ptrs[] = {0x8028BBBC, 0x8028BBCC, 0x8028BBDC};
            const bool po_now = playoffs_only_mode();
            if (po_now && read_text(rdram, season_item, 8) == "SEASON ") {
                const char* t = "PLAYOFF ";
                for (uint32_t i = 0; i <= 8; i++) wr8(rdram, playoff_item + i, i < 8 ? (uint8_t)t[i] : 0);
            }
            for (uint32_t p : ptrs) {
                const uint32_t have = (uint32_t)rd32(rdram, p);
                if (po_now && have == season_item) wr32(rdram, p, (int32_t)playoff_item);
                else if (!po_now && have == playoff_item) wr32(rdram, p, (int32_t)season_item);
            }
        }
        static bool done = false;
        if (done || !playoffs_only_mode()) return;
        constexpr uint32_t season_label = 0x8028B980, season_text = 0x802ABA0C;
        if ((uint32_t)rd32(rdram, season_label) != season_text || read_text(rdram, season_text) != "SEASON") return;  // main not in yet
        uint32_t at = po_label;
        put_text(rdram, at, season_label, "PLAYOFFS");
        const struct { uint32_t at; const char* from; const char* to; } texts[] = {
            {0x802ABC3C, "through an", "through the"}, {0x802ABC34, "entire", "whole"}, {0x802ABC28, "NFL season", "bracket"}};
        for (const auto& t : texts) {
            if (read_text(rdram, t.at) != t.from) continue;
            size_t room = strlen(t.from) + 1;
            while (room < 16 && rd8(rdram, t.at + (uint32_t)room) == 0) room++;
            if (strlen(t.to) + 1 > room) continue;
            for (size_t i = 0; i < room; i++) wr8(rdram, t.at + (uint32_t)i, i < strlen(t.to) ? (uint8_t)t.to[i] : 0);
        }
        done = true;
        fprintf(stderr, "[adv] playoffs: main menu words\n");
    }

    // After every ovl_b load (content_pack_tp.cpp): the league from the pack and the screens' text.
    void adv_on_ovl_b(uint8_t* rdram, const std::vector<std::string>& franchise_of_slot) {
        league_ok = false;
        po = playoffs_only_mode();
        if (po) {
            adv::PlayoffField pf;
            std::string why = adv_pak_playoffs_field(pf);
            {
                std::lock_guard lock{field_mutex};
                field = std::move(pf);
            }
            if (!why.empty()) {
                static bool told = false;
                if (!told) {
                    told = true;
                    post_notice("This league pak's Playoffs can't run: " + why + ".");
                }
                return;
            }
            league = League{};
            league.seed = adv_season_seed();
            league_ok = true;
            std::vector<std::string> part_names, week_names;
            for (int p = 0; p < adv::field_parts(field) && p < divisions; p++) part_names.push_back(adv::field_part_name(field, p));
            for (int w = 0; w < total_weeks; w++) week_names.push_back(po_name(w));
            uint32_t at = mirror_strings;
            write_strings(rdram, part_names, mirror_div_names, at);
            write_strings(rdram, week_names, mirror_week_names, at);
            po_words(rdram);
            return;
        }
        const SeasonData* sd = pack_season();
        if (sd == nullptr || franchise_of_slot.size() != teams) {
            static bool told = false;
            if (!told) {
                told = true;
                post_notice(sd == nullptr ? "Advanced mode needs a season (divisions and schedule); the content pack has none."
                                          : "Advanced mode's Season needs the 32 current teams.");
            }
            return;
        }
        auto index_of = [&](const std::string& f) {
            for (int t = 0; t < teams; t++) if (franchise_of_slot[t] == f) return t;
            return -1;
        };
        League lg;
        lg.members.assign(divisions, std::vector<int>(division_size));
        for (int d = 0; d < divisions; d++) lg.conference.push_back(d / 4);
        for (int d = 0; d < divisions; d++) {
            for (int k = 0; k < division_size; k++) {
                int t = index_of(sd->divisions[d][k]);
                if (t < 0) return;
                lg.members[d][k] = t;
                lg.division[t] = d;
            }
        }
        for (const auto& week : sd->weeks) {
            auto& games = lg.schedule.emplace_back();
            for (const auto& [away, home] : week) games.push_back({index_of(away), index_of(home)});
        }
        lg.seed = adv_season_seed();
        league = std::move(lg);
        league_ok = true;

        std::vector<std::string> div_names, week_names;
        for (const std::string& n : sd->division_names) {
            std::string word = n.substr(n.find(' ') == std::string::npos ? 0 : n.find(' ') + 1);
            for (char& c : word) c = (char)std::toupper((unsigned char)c);
            div_names.push_back(word);
        }
        for (int w = 0; w < regular_weeks; w++) week_names.push_back("Week " + std::to_string(w + 1));
        for (const char* n : {"Wildcard", "Divisional", "Championship", "SuperBowl"}) week_names.push_back(n);
        uint32_t at = mirror_strings;
        write_strings(rdram, div_names, mirror_div_names, at);
        write_strings(rdram, week_names, mirror_week_names, at);
    }

}

extern "C" {
    // ovl_b 802FBBE4 (a0 = pointer to the controller/pad value).
    void blitz_adv_week_driver(uint8_t* rdram, recomp_context* ctx) {
#ifdef BLITZ_SAVESTATES
        // A restored thread coming back into the user's match (see AdvLive). ctx is the restored one: r4 isn't the
        // pad's address any more, so nothing is read through it here.
        if (ss_stack* st = ss_current_stack(); st->resuming) {
            static const uint32_t site = blitz_ss_site(week_driver, match_call);
            const int week = rd8(rdram, rec_week);
            if (!league_ok || site == 0 || ss_resume_site(st) != site || week != adv_live.week || adv_live.game < 0) {
                fprintf(stderr, "[adv] can't resume the week (league %d, site %u, week %d vs %d, game %d)\n", league_ok, site, week,
                        adv_live.week, adv_live.game);
                ss_resume_fail(ctx, week_driver, site);
            }
            league.seed = blitz::adv_season_seed();
            ovl_b_func_802FD094(rdram, ctx);  // the match, from where it slept
            ctx->r29 += 0x20;                 // back to the host frame play() made below the driver's sp
            ss_pop(st);
            Results r = read_results(rdram);
            std::vector<Game> games = games_of(rdram, week, r);
            if ((size_t)adv_live.game < games.size()) record(rdram, week, adv_live.game, games[(size_t)adv_live.game]);
            fprintf(stderr, "[adv] resumed week %d game %d from a save state\n", week, adv_live.game);
            if (rd32(rdram, abort_flag) == 0) run(rdram, ctx, adv_live.pad, true);
            return;
        }
#endif
        int32_t pad = rd32(rdram, (uint32_t)ctx->r4);
        wr32(rdram, pad_store, pad);
        if (!league_ok) return;
        league.seed = blitz::adv_season_seed();
        run(rdram, ctx, pad);
    }

    // ovl_b 802FDEF4 (week, out): 18 entries {home, away, home score, away score, u16 flags}; games
    // first, then byes (flag 0x80), then empty entries. Undecided playoff games are {-1, -1, .., 0x400}
    // (the week screen shows "TBD"). Returns 0 for a week past the season.
    int32_t blitz_adv_build_week(uint8_t* rdram, int32_t week, int32_t out) {
        if (week < 0 || week >= total_weeks) return 0;
        Results r = read_results(rdram);
        std::vector<std::array<uint8_t, 4>> entries;
        std::vector<uint16_t> flags;
        std::vector<Game> games = league_ok ? games_of(rdram, week, r) : std::vector<Game>{};
        std::array<bool, teams> busy{};
        if (po) {  // a round: its games (TBD sides 0xFF), then the first round's byes
            for (size_t g = 0; g < games.size() && entries.size() < 18; g++) {
                const Game& gm = games[g];
                const Score& s = r.score[week][g];
                bool known = gm.home >= 0 && gm.away >= 0;
                entries.push_back({known ? (uint8_t)gm.home : (uint8_t)0xFF, known ? (uint8_t)gm.away : (uint8_t)0xFF,
                                   known ? s.home : (uint8_t)0xFF, known ? s.away : (uint8_t)0xFF});
                flags.push_back(0x401);
            }
            if (league_ok)
                for (int t : adv::field_byes(field, week)) {
                    if (entries.size() >= 18) break;
                    entries.push_back({(uint8_t)t, 0xFF, 0xFF, 0xFF});
                    flags.push_back(0x80);
                }
            games.clear();
            week = -1;  // nothing more below
        }
        for (size_t g = 0; g < games.size() && entries.size() < 18; g++) {
            const Game& gm = games[g];
            const Score& s = r.score[week][g];
            entries.push_back({(uint8_t)gm.home, (uint8_t)gm.away, s.home, s.away});
            uint16_t f = 1;
            if (league.division[gm.home] == league.division[gm.away]) f |= 0x600;
            else if (league.conference_of(gm.home) == league.conference_of(gm.away)) f |= 0x400;
            flags.push_back(f);
            busy[gm.home] = busy[gm.away] = true;
        }
        if (week < 0) {}
        else if (week >= regular_weeks) {
            static constexpr int round_games[] = {6, 4, 2, 1};
            while ((int)entries.size() < round_games[week - regular_weeks]) {
                entries.push_back({0xFF, 0xFF, 0xFF, 0xFF});
                flags.push_back(0x401);
            }
            bool seeded = false;
            auto s = read_seeds(rdram, &seeded);
            if (week == wildcard && seeded) {
                for (int c = 0; c < conferences; c++) {
                    entries.push_back({(uint8_t)s[c][0], 0xFF, 0xFF, 0xFF});
                    flags.push_back(0x80);
                }
            }
        }
        else if (league_ok) {
            for (int t = 0; t < teams && entries.size() < 18; t++) {
                if (busy[t]) continue;
                entries.push_back({(uint8_t)t, 0xFF, 0xFF, 0xFF});
                flags.push_back(0x80);
            }
        }
        for (uint32_t i = 0; i < 18; i++) {
            uint32_t e = (uint32_t)out + 6 * i;
            if (i < entries.size()) {
                for (int k = 0; k < 4; k++) wr8(rdram, e + k, entries[i][k]);
                wr16(rdram, e + 4, flags[i]);
            }
            else {
                for (int k = 0; k < 4; k++) wr8(rdram, e + k, 0xFF);
                wr16(rdram, e + 4, 0);
            }
        }
        return 1;
    }

    // ovl_b 802FEA74 (out, div): the division's 4 teams in standings order, 0x28 bytes each:
    // team, W, L, home W/L, away W/L, division W/L, conference W/L, pad, s32 points for/against,
    // f32 win %, home %, away %, division %, conference %.
    void blitz_adv_standings(uint8_t* rdram, int32_t out, int32_t div) {
        if (!league_ok || div < 0 || div >= divisions) return;
        league.seed = blitz::adv_season_seed();
        auto lines = po ? adv::field_standings(field, read_results(rdram), div) : division_standings(league, read_results(rdram), div);
        shown_rows = (int)std::min<size_t>(lines.size(), division_size);
        if (lines.size() > (size_t)division_size) lines.resize(division_size);
        for (size_t i = 0; i < lines.size(); i++) {
            const TeamLine& l = lines[i];
            uint32_t e = (uint32_t)out + 0x28 * (uint32_t)i;
            const Record* recs[] = {&l.all, &l.home, &l.away, &l.division, &l.conf};
            wr8(rdram, e, (uint8_t)l.team);
            for (int k = 0; k < 5; k++) {
                wr8(rdram, e + 1 + 2 * k, (uint8_t)recs[k]->w);
                wr8(rdram, e + 2 + 2 * k, (uint8_t)recs[k]->l);
                wrf(rdram, e + 0x14 + 4 * k, (float)recs[k]->pct());
            }
            wr8(rdram, e + 0xB, 0);
            wr32(rdram, e + 0xC, l.points_for);
            wr32(rdram, e + 0x10, l.points_against);
        }
    }

    // Screen helpers (hooks in tools/teamplus.py).
    int32_t blitz_adv_div_count(void) { return po ? std::max(1, std::min(adv::field_parts(field), (int)divisions)) : divisions; }
    int32_t blitz_adv_div_rows(void) { return po ? shown_rows : division_size; }
    int32_t blitz_adv_first_week(void) { return po ? field.first_week : 0; }
    // The weeks the VS banner calls "Week n" (none in a bracket), and the team schedule's weeks with a name or a BYE.
    int32_t blitz_adv_regular_weeks(void) { return po ? 0 : regular_weeks; }
    int32_t blitz_adv_named_weeks(void) { return po ? field.first_week + 1 : regular_weeks; }
    // The schedule browser's last team (BY TEAM, Up / Down): a league pak's own teams, not the 32 slots they repeat
    // through, whose repeats have no games ("BYE GAME" for a team that played; 1.1.0).
    int32_t blitz_adv_last_team(void) {
#if BLITZ_ENGINE_ORIGINAL
        if (po) return std::clamp<int32_t>(blitz_v32_count() - 1, 1, 31);
#endif
        return 31;
    }

    // VS banner (main 0x8024B850, a0 = "Playoffs" or "SuperBowl" with its colour codes): the round's name.
    int32_t blitz_adv_banner(uint8_t* rdram, int32_t fmt, int32_t week) {
        if (!po || !league_ok) return fmt;
        std::string t = read_text(rdram, (uint32_t)fmt);
        size_t c = t.rfind("%dc");
        if (c == std::string::npos) return fmt;
        uint32_t at = po_banner;
        put_text(rdram, at, po_banner + 0x7C, t.substr(0, c + 3) + po_name(week));
        return (int32_t)po_banner;
    }

    // Season menu header (main 0x80259A08: a0 "<team> in week %d", t0 the week + 1): "<team> in the <round>".
    void blitz_adv_header(uint8_t* rdram, recomp_context* ctx) {
        if (!po || !league_ok) return;
        std::string t = read_text(rdram, (uint32_t)ctx->r4);
        size_t k = t.rfind("week %d");
        if (k == std::string::npos) return;
        int week = std::clamp((int)ctx->r8 - 1, field.first_week, final_week);
        uint32_t at = po_header;
        uint32_t fmt_at = at;
        // Your Team resting this round (a top seed's bye): "<team>: first-round bye" in place of "in the First Round".
        const int user = rd8(rdram, rec_team);
        bool bye = false;
        if (field.in_field(user)) {
            Results r = read_results(rdram);
            bye = !adv::field_eliminated(field, r, user);
            for (const Game& g : games_of(rdram, week, r)) bye = bye && g.home != user && g.away != user;
        }
        if (bye) {
            std::string head = t.substr(0, k);  // "...%s %s in "
            if (head.size() >= 4 && head.compare(head.size() - 4, 4, " in ") == 0) head.resize(head.size() - 4);
            std::string round = po_name(week);
            for (char& c : round) c = c == ' ' ? '-' : (char)std::tolower((unsigned char)c);
            for (char c : head + ": " + round + " bye") wr8(rdram, at++, (uint8_t)c);
            wr8(rdram, at++, 0);
            ctx->r4 = (int32_t)fmt_at;
            return;
        }
        for (char c : t.substr(0, k) + "the %s") wr8(rdram, at++, (uint8_t)c);
        wr8(rdram, at++, 0);
        uint32_t name_at = at;
        for (char c : po_name(week)) wr8(rdram, at++, (uint8_t)c);
        wr8(rdram, at++, 0);
        ctx->r4 = (int32_t)fmt_at;
        ctx->r8 = (int32_t)name_at;
    }

    // A save slot's line (main 0x80268480: a0 "%s %s in week %d", v0 the week + 1): the round, or "(done)".
    void blitz_adv_slot_line(uint8_t* rdram, recomp_context* ctx) {
        if (!po || !league_ok) return;
        std::string t = read_text(rdram, (uint32_t)ctx->r4);
        size_t k = t.rfind("in week %d");
        if (k == std::string::npos) return;
        int week = (int)ctx->r2 - 1;
        uint32_t at = po_slot;
        uint32_t fmt_at = at;
        for (char c : t.substr(0, k) + "%s") wr8(rdram, at++, (uint8_t)c);
        wr8(rdram, at++, 0);
        uint32_t name_at = at;
        std::string name = week >= season_over ? std::string("(bracket done)") : "in the " + po_name(std::max(week, field.first_week));
        for (char c : name) wr8(rdram, at++, (uint8_t)c);
        wr8(rdram, at++, 0);
        ctx->r4 = (int32_t)fmt_at;
        ctx->r2 = (int32_t)name_at;
    }

    // New Season (main 0x80263BC0, just after the game set week 0): a bracket starts at its first round.
    void blitz_adv_week_start(uint8_t* rdram) {
        if (po && league_ok) wr8(rdram, rec_week, (uint8_t)field.first_week);
    }

    // Standings screen's conference headers: none for a one-bracket field (off the screen).
    int32_t blitz_adv_header_y(int32_t y_bits) {
        if (!po || field.fmt.groups > 1) return y_bits;
        float y = -400.0f;
        int32_t bits;
        std::memcpy(&bits, &y, 4);
        return bits;
    }

    int32_t blitz_adv_week_name(int32_t week) {
        if (week < 0) week = 0;
        if (week >= total_weeks) week = total_weeks - 1;
        return (int32_t)(mirror_week_names + 4 * week);
    }
    int32_t blitz_adv_div_names(void) { return (int32_t)mirror_div_names; }

    // The season menu's words for a bracket (team, 1.1.0): LOAD / SAVE PLAYOFF (main 0x802674B0), the header's "(playoff
    // over)" (0x80259A58) and "no playoff loaded" (0x80259A7C), from beside PLAYOFFS in the unused RDRAM (the game's own
    // have no room to grow). Any other text, or the NFL's season, goes through as it is.
    int32_t blitz_adv_text(uint8_t* rdram, int32_t text) {
        if (!blitz::playoffs_only_mode()) return text;
        static const struct { uint32_t at; const char* from; const char* to; } words[] = {
            {0x802AC888, "\x1b%dj\x1b%dcLOAD SEASON", "\x1b%dj\x1b%dcLOAD PLAYOFF"},
            {0x802AC8B4, "\x1b%dj\x1b%dcSAVE SEASON", "\x1b%dj\x1b%dcSAVE PLAYOFF"},
            {0x802ABC9C, "\x1b%dj\x1b%dc%s %s (season over)", "\x1b%dj\x1b%dc%s %s (playoff over)"},
            {0x802ABCB8, "no season loaded", "no playoff loaded"},
        };
        uint32_t at = po_label + 0x20;  // after PLAYOFFS (+0) and LOAD / SAVE's "PLAYOFF " (+0x10): 89 bytes, to po_text's end
        for (const auto& w : words) {
            const uint32_t mine = at;
            at += (uint32_t)strlen(w.to) + 1;
            if ((uint32_t)text != w.at) continue;
            if (read_text(rdram, w.at) != w.from) return text;  // not the words this was made for
            const size_t n = strlen(w.to);
            for (size_t i = 0; i <= n; i++) wr8(rdram, mine + (uint32_t)i, i < n ? (uint8_t)w.to[i] : 0);
            return (int32_t)mine;
        }
        return text;
    }
}

// Standings screen division menu: AFC East..West under the AFC header, NFC under the NFC header.
extern "C" void blitz_adv_div_menu_pos(recomp_context* ctx) {
    int i = (int32_t)ctx->r17;
    int top = po ? (field.fmt.groups > 1 ? (blitz_adv_div_count() + 1) / 2 : 8) : 4;  // entries under the first header
    float y = i < top ? 220.0f - 14.0f * i : 98.0f - 14.0f * (i - top);  // as the game: 220 down, and below the NFC header
    float z = 97.0f - 1.0f;
    int32_t zbits;
    std::memcpy(&zbits, &z, 4);
    ctx->r4 = 70;
    ctx->r5 = (int32_t)y;
    ctx->r6 = zbits;
}

extern "C" int32_t blitz_adv_nfc_header_y(void) {
    float y = po && field.fmt.groups == 1 ? -400.0f : 165.0f;
    int32_t bits;
    std::memcpy(&bits, &y, 4);
    return bits;
}

// Team schedule screen: weeks 1-11 in the left column, 12-22 on the right. s6 (r22) is the opponent's x (its "AT" at
// s6 - 25), fp (r30) the week name's, t1 (r9) the row's drop from the first (15 a row, as the game's own weeks).
extern "C" void blitz_adv_schedule_column(recomp_context* ctx) {
    int w = (int32_t)ctx->r20 - blitz_adv_first_week();  // a bracket's rounds from the top of the left column
    bool left = w < 11;
    ctx->r22 = left ? 0x87 : 0x18B;
    ctx->r30 = left ? 0x1E : 0x10C;
    ctx->r9 = 15 * (left ? w : w - 11);
    if (po && left) {
        // A bracket's rounds are one column at the NFL's first (week names at x 30, the same rows), but its round
        // names are longer than "WEEK 10": "FIRST ROUND" ran into the "AT" at 110 ("FIRST ROUNDT TEXAS", the team, 1.1.0).
        // The opponents move right past the longest name this bracket has (the list font: 8 or 9 units a letter),
        // so every row's AT and team line up under each other.
        static std::string for_title;
        static int32_t opp_x = 0x87;
        if (for_title != field.fmt.title + "|" + po_name(final_week)) {
            for_title = field.fmt.title + "|" + po_name(final_week);
            size_t longest = 0;
            for (int k = field.first_week; k <= final_week; k++) longest = std::max(longest, po_name(k).size());
            opp_x = std::clamp<int32_t>(0x1E + (int32_t)(longest * 17 + 1) / 2 + 10 + 0x19, 0x87, 0x150);
        }
        ctx->r22 = opp_x;
    }
}
#endif
