// Unit tests for the overtime rules' logic (src/game/college_ot.h): college overtime's possessions, two-point tries and
// two-point plays, ties at a period's end, the quarter word. Run with `make test-ot`.
#include <cstdio>
#include <random>

#include "../src/game/college_ot.h"

using namespace blitz::ot;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            failures++;                                                          \
        }                                                                        \
    } while (0)

static State college_state(int period, int poss, int side, int p0, int p1) {
    State s;
    s.mode = college;
    s.period = period;
    s.poss = poss;
    s.side = side;
    s.start_pts[0] = p0;
    s.start_pts[1] = p1;
    return s;
}

static void test_tied_period_end() {
    State s;
    CHECK(tied_period_end(s, 3) == 0);   // Blitz: end of regulation, the game's own rule (another period)
    CHECK(tied_period_end(s, 6) == 0);   // Blitz: OT3, the game's own rule (a tie)
    s.mode = one;
    CHECK(tied_period_end(s, 3) == 0);   // one: regulation tied, OT1 follows
    CHECK(tied_period_end(s, 4) == 1);   // one: after OT1, tied
    s.no_ties = 1;
    CHECK(tied_period_end(s, 4) == -1);  // playoffs: never tied
    CHECK(tied_period_end(s, 6) == -1);
    s = State{};
    s.mode = college;
    CHECK(tied_period_end(s, 6) == -1);  // college: never tied
    CHECK(tied_period_end(s, 3) == -1);
}

static void test_quarters() {
    CHECK(quarter_of(1) == 4);
    CHECK(quarter_of(2) == 5);
    CHECK(quarter_of(3) == 6);
    CHECK(quarter_of(9) == 6);  // clamped: scores[2][7], 7-entry label tables
}

static void test_spots() {
    State s = college_state(1, 1, 0, 0, 0);
    Spot sp = possession_spot(s, false);
    CHECK(sp.play_type == kind_play && sp.los == 75 && sp.down == 1 && sp.first_down == 100);  // 1st and goal (30 yards)
    s.first_down = 10;
    sp = possession_spot(s, false);
    CHECK(sp.first_down == 85);                                // 1st and 10 at the 25 with Realism's 10 yards
    CHECK(possession_spot(s, true).first_down == 100);         // No First Downs code
    s.period = 3;
    sp = possession_spot(s, false);
    CHECK(sp.play_type == kind_try && sp.los == 97 && sp.down == -1);  // OT3: a two-point play from the 3
}

static void test_first_side() {
    State s;
    s.mode = college;
    s.period = 1;
    CHECK(first_side(s, 0) == 1);  // the coin's kicker defends first: the other side has the ball
    CHECK(first_side(s, 1) == 0);
    s.first = 1;
    s.period = 2;
    CHECK(first_side(s, 0) == 0 && first_side(s, 1) == 0);  // flips, whatever the coin
    s.first = 0;
    s.period = 5;
    CHECK(first_side(s, 1) == 1);
}

static void test_two_point() {
    State s = college_state(1, 1, 0, 0, 0);
    CHECK(!must_go_for_two(s, kind_try));  // OT1: kick allowed
    s.period = 2;
    CHECK(must_go_for_two(s, kind_try));   // OT2: two
    CHECK(!must_go_for_two(s, kind_play));
    s.poss = 0;
    CHECK(!must_go_for_two(s, kind_try));  // not in a possession
    s = college_state(4, 2, 1, 7, 7);
    CHECK(must_go_for_two(s, kind_try));   // the two-point plays
    State b;  // Blitz's overtime: never
    b.period = 3;
    b.poss = 1;
    CHECK(!must_go_for_two(b, kind_try));
}

static void test_possessions() {
    // OT1, possession 1 by side 0, from 14-14.
    State s = college_state(1, 1, 0, 14, 14);
    CHECK(play_ended(s, {0, kind_play, {14, 14}}) == Next::keep);          // a gain: next down
    CHECK(play_ended(s, {0, kind_try, {20, 14}}) == Next::keep);           // touchdown: the try follows
    CHECK(play_ended(s, {0, kind_kickoff, {21, 14}}) == Next::other_team); // the try's done
    CHECK(play_ended(s, {0, kind_kickoff, {17, 14}}) == Next::other_team); // field goal
    CHECK(play_ended(s, {1, kind_play, {14, 14}}) == Next::other_team);    // interception, fumble, downs, missed FG
    CHECK(play_ended(s, {1, kind_try, {14, 20}}) == Next::game_over);      // pick six: the defense leads
    CHECK(play_ended(s, {1, kind_kickoff, {14, 16}}) == Next::game_over);  // safety
    // Possession 2 by side 1 after side 0 scored 7 (21-14).
    s = college_state(1, 2, 1, 21, 14);
    CHECK(play_ended(s, {1, kind_play, {21, 14}}) == Next::keep);
    CHECK(play_ended(s, {1, kind_try, {21, 20}}) == Next::keep);           // TD, one behind: the try
    CHECK(play_ended(s, {1, kind_kickoff, {21, 21}}) == Next::period_over);// kicked: tied, another period
    CHECK(play_ended(s, {1, kind_kickoff, {21, 22}}) == Next::game_over);  // two: wins
    CHECK(play_ended(s, {1, kind_kickoff, {21, 20}}) == Next::period_over);// failed try: over (side 0 leads)
    CHECK(play_ended(s, {0, kind_play, {21, 14}}) == Next::period_over);   // turnover: over
    CHECK(play_ended(s, {0, kind_try, {27, 14}}) == Next::game_over);      // defense scores
    // Possession 2 after side 0 got nothing: any score by side 1 wins at once.
    s = college_state(1, 2, 1, 14, 14);
    CHECK(play_ended(s, {1, kind_kickoff, {14, 17}}) == Next::game_over);  // walk-off field goal
    CHECK(play_ended(s, {1, kind_try, {14, 20}}) == Next::game_over);      // walk-off TD: no try
    CHECK(play_ended(s, {1, kind_play, {14, 14}}) == Next::keep);
    CHECK(play_ended(s, {0, kind_play, {14, 14}}) == Next::period_over);   // both empty: tied
    // Possession 2 after side 0 kicked a field goal: a field goal ties (period over), a TD wins.
    s = college_state(2, 2, 0, 14, 17);
    CHECK(play_ended(s, {0, kind_kickoff, {17, 17}}) == Next::period_over);
    CHECK(play_ended(s, {0, kind_try, {20, 17}}) == Next::game_over);
}

static void test_shootout() {
    // OT3: side 1 first.
    State s = college_state(3, 1, 1, 30, 30);
    CHECK(shootout(s));
    CHECK(play_ended(s, {1, kind_kickoff, {30, 32}}) == Next::other_team);  // good
    CHECK(play_ended(s, {1, kind_kickoff, {30, 30}}) == Next::other_team);  // no good
    CHECK(play_ended(s, {0, kind_kickoff, {30, 30}}) == Next::other_team);  // intercepted, no score
    CHECK(play_ended(s, {0, kind_kickoff, {32, 30}}) == Next::game_over);   // returned for two by the defense
    s = college_state(3, 2, 0, 30, 32);  // side 1 scored
    CHECK(play_ended(s, {0, kind_kickoff, {32, 32}}) == Next::period_over); // both scored: another round
    CHECK(play_ended(s, {0, kind_kickoff, {30, 32}}) == Next::period_over); // missed: over, side 1 wins
    s = college_state(4, 2, 1, 32, 30);  // side 0 scored... order flipped: side 1 second, behind
    CHECK(play_ended(s, {1, kind_kickoff, {32, 30}}) == Next::period_over);
    s = college_state(4, 2, 1, 30, 30);  // side 0 missed
    CHECK(play_ended(s, {1, kind_kickoff, {30, 32}}) == Next::game_over);
}

// Many games end to end on the state machine alone: every college overtime ends with a winner, quarter words stay 4..6.
static void test_random_games() {
    std::mt19937 rng{7};
    auto roll = [&](int n) { return std::uniform_int_distribution<int>(0, n - 1)(rng); };
    int deepest = 0;
    for (int game = 0; game < 20000; game++) {
        State s;
        s.mode = college;
        int pts[2] = {21, 21};
        bool over = false;
        for (int period = 1; !over && period < 100; period++) {
            s.period = period;
            CHECK(quarter_of(period) >= 4 && quarter_of(period) <= 6);
            s.first = first_side(s, roll(2));
            s.poss = 1;
            s.side = s.first;
            for (;;) {
                s.start_pts[0] = pts[0];
                s.start_pts[1] = pts[1];
                Next n = Next::keep;
                while (n == Next::keep) {
                    int me = s.side, r = roll(100), off = me, kind = kind_play;
                    if (shootout(s)) {
                        if (r < 45) pts[me] += 2;
                        else if (r < 47) { pts[1 - me] += 2; off = 1 - me; }
                        kind = kind_kickoff;
                    }
                    else if (r < 15) { pts[me] += 6; kind = kind_try; }
                    else if (r < 25) { pts[me] += 3; kind = kind_kickoff; }
                    else if (r < 35) off = 1 - me;
                    else if (r < 36) { pts[1 - me] += 6; off = 1 - me; kind = kind_try; }
                    n = play_ended(s, {off, kind, {pts[0], pts[1]}});
                    if (n == Next::keep && kind == kind_try) {  // the try
                        bool two = must_go_for_two(s, kind_try);
                        pts[me] += two ? (roll(100) < 45 ? 2 : 0) : 1;
                        n = play_ended(s, {me, kind_kickoff, {pts[0], pts[1]}});
                    }
                }
                if (n == Next::other_team) {
                    CHECK(s.poss == 1);
                    s.poss = 2;
                    s.side = 1 - s.side;
                    continue;
                }
                if (n == Next::game_over) CHECK(pts[0] != pts[1]);
                over = pts[0] != pts[1];
                break;
            }
            deepest = std::max(deepest, period);
        }
        CHECK(over);
    }
    CHECK(deepest >= 4);
}

int main() {
    test_tied_period_end();
    test_quarters();
    test_spots();
    test_first_side();
    test_two_point();
    test_possessions();
    test_shootout();
    test_random_games();
    if (failures) {
        fprintf(stderr, "college_ot: %d failure(s)\n", failures);
        return 1;
    }
    printf("college_ot: all tests passed\n");
    return 0;
}
