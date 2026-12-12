#pragma once
// Overtime rules beyond Blitz's own (Settings → Rules → Realism → Overtime, a league pak's "overtime" rule, and no ties
// in playoff games). Pure logic, no RDRAM: house_rules.cpp drives it from the game loop's hooks and tests/college_ot_test.cpp
// checks it. Research: build/research/COLLEGE_OT.md (hook addresses re-checked in the 1.1.0 tree, 2026-12-11).
//
// College overtime, today's NCAA FBS rules: no clock and no kickoff; in each period each team gets one possession from the
// opponent's 25, the order flipping every period; a possession ends on any score, a turnover or a failed 4th down; the
// 2nd team's go-ahead score ends the game at once (no try), and a score by the defense ends it too (the defense leads).
// From the 2nd overtime a touchdown must go for two (no kick). From the 3rd on there are no drives: each team runs one
// two-point play from the 3, and a round that one scores and the other doesn't ends it.
//
// The game's quarter word stays 4..6 (scores[2][7] and the 7-entry label tables): from the 3rd overtime on every period
// is "OT3" on the scoreboard, its points in the OT3 column; the app's toasts say which overtime it is.
#include <algorithm>
#include <cstdint>

namespace blitz::ot {
    enum Mode : int32_t { blitz = 0, one = 1, college = 2 };

    // The host side of one game's overtime. A plain struct: save states keep it with the game (house_rules.cpp).
    struct State {
        int32_t mode = blitz;      // the game's rule, fixed at its start
        int32_t no_ties = 0;       // a playoff game: a tied game keeps playing overtimes
        int32_t period = 0;        // overtime periods started (0: regulation)
        int32_t first = 0;         // college: the side with the period's first possession
        int32_t poss = 0;          // college: 1 or 2, the possession being played (0: none, the period is over)
        int32_t side = 0;          // college: the side with the ball
        int32_t start_pts[2] = {}; // college: each side's points when the possession began
        int32_t frozen = 0;        // college: the clock held through the period (game_time's format)
        int32_t clamp = 0;         // the next period would be quarter 7: keep it at 6
        int32_t first_down = 30;   // yards for a first down (Realism), for the series from the 25
        int32_t pad[3] = {};
    };

    constexpr int quarter_ot1 = 4, quarter_last = 6;  // the game's quarter words for OT1 and OT3
    constexpr int spot_25 = 75;                       // the opponent's 25, in the offense's own yards
    constexpr int spot_3 = 97;                        // the opponent's 3: college's two-point spot
    constexpr int kind_play = 0, kind_kickoff = 1, kind_try = 4;  // play_type words

    inline bool college_on(const State& s) { return s.mode == college; }
    // From the 3rd overtime: single two-point plays, no drives.
    inline bool shootout(const State& s) { return college_on(s) && s.period >= 3; }
    // A try that must be a two-point play: college, the 2nd overtime on.
    inline bool must_go_for_two(const State& s, int play_type) {
        return college_on(s) && s.period >= 2 && s.poss > 0 && play_type == kind_try;
    }
    // The quarter word for an overtime period (1-based).
    inline int quarter_of(int period) { return std::clamp(quarter_ot1 + period - 1, quarter_ot1, quarter_last); }

    // The end of the 4th quarter or an overtime with the score tied (0x80302128): 1 the game ends tied now, -1 another
    // period is played (even past the 3rd overtime), 0 the game's own rule (another period unless this was the 3rd).
    inline int tied_period_end(const State& s, int quarter) {
        if (s.no_ties || college_on(s)) return -1;
        if (s.mode == one && quarter >= quarter_ot1) return 1;
        return 0;
    }

    // Where a possession starts: the series from the 25 (1st and goal with Blitz's 30 yards), or the try from the 3.
    struct Spot {
        int play_type, los, down, first_down;
    };
    inline Spot possession_spot(const State& s, bool no_first_downs) {
        if (shootout(s)) return {kind_try, spot_3, -1, 100};
        int marker = no_first_downs ? 100 : std::min(spot_25 + s.first_down, 100);
        return {kind_play, spot_25, 1, marker};
    }

    // A college period's first possession: the side receiving the game's coin toss in the 1st overtime (the toss picks
    // the side that would kick off), then the other way round from the period before.
    inline int first_side(const State& s, int coin_kicker) {
        return s.period <= 1 ? 1 - (coin_kicker & 1) : 1 - s.first;
    }

    // The words at a play's end (0x80301E0C, every outcome joins there), or after a free extra point.
    struct Play {
        int off_side;        // the side with the ball now
        int play_type;       // the next play's kind (4 a try, 1 a kickoff: after a field goal, a safety or a try)
        int pts[2];          // each side's total
    };
    enum class Next {
        keep,         // the possession goes on (another down, or the try after a touchdown)
        other_team,   // the 1st possession is over: the other side's possession starts
        period_over,  // both possessions played: tied, another period; else the game is over
        game_over,    // decided now: the 2nd team went ahead, or the defense scored
    };
    inline Next play_ended(const State& s, const Play& p) {
        const int me = s.side & 1, them = 1 - me;
        if (p.pts[them] > s.start_pts[them]) return Next::game_over;           // the defense scored: it leads
        if (s.poss == 2 && p.pts[me] > p.pts[them]) return Next::game_over;    // the 2nd team ahead: no try, game over
        bool over = p.play_type == kind_kickoff || p.off_side != me || shootout(s);
        if (!over) return Next::keep;
        return s.poss == 1 ? Next::other_team : Next::period_over;
    }

    inline const char* next_name(Next n) {
        switch (n) {
            case Next::keep: return "keep";
            case Next::other_team: return "other team";
            case Next::period_over: return "period over";
            case Next::game_over: return "game over";
        }
        return "?";
    }
}
